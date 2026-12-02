// GymClock: full-screen Direct2D workout clock and interval timer for an old Windows 8.1 tablet, read from across the
// room. Drawn in a fixed 1366x768 design space scaled to the window, like the bike console.
//   --window             run in a 1366x768 window instead of full screen
//   --data DIR           keep data in DIR instead of Data\ next to the exe
//   --lang CODE          start in this language (en, zh-Hans, ...) instead of the saved one
//   --shot NAME FILE     draw one screen to a PNG and exit; NAME is one of the names in shot() below
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <mmsystem.h>
#include <d2d1.h>
#include <dwrite.h>
#include <wincodec.h>
#include <sapi.h>
#include <wrl/client.h>
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <map>
#include <string>
#include <vector>
#include "audio.h"
#include "engine.h"
#include "i18n.h"
#include "store.h"
#include "update.h"
#include "version.h"  // written by build.cmd from VERSION
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dwrite.lib")
#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "winmm.lib")
#pragma comment(lib, "sapi.lib")

using Microsoft::WRL::ComPtr;
using std::wstring;
namespace fs = std::filesystem;

// ---- palette: black background; red work (hard), green rest (easy), amber warm-up
enum : UINT32 { BG = 0x000000, PANEL = 0x15191C, LINE = 0x2A3136, FG = 0xF2F5F6, MUTE = 0x8C979D, INK = 0x101010,
                RED = 0xFF5A52, GREEN = 0x3DDC84, WORK = RED, REST = GREEN, WARM = 0xFFB547, ACC = 0xFFB547 };
static const UINT32 kDigit[6] = { 0xFFFFFF, 0xFFB547, 0x3DDC84, 0x4FC3F7, 0xFF5A52, 0xFFEB3B };
static const float W = 1366, H = 768, BAR = 96, TOP = BAR + 20;
static const DWRITE_FONT_WEIGHT REG = DWRITE_FONT_WEIGHT_NORMAL, SEMI = DWRITE_FONT_WEIGHT_SEMI_BOLD, BOLD = DWRITE_FONT_WEIGHT_BOLD;

// ---- Direct2D state
static ComPtr<ID2D1Factory> g_d2d;
static ComPtr<IDWriteFactory> g_dw;
static ComPtr<IDWriteFontCollection> g_fonts;  // bundled fonts, or null
static ComPtr<ID2D1HwndRenderTarget> g_hwndRt;
static ID2D1RenderTarget* R;
static ComPtr<ID2D1SolidColorBrush> g_br;
static std::map<unsigned long long, ComPtr<IDWriteTextFormat>> g_fmts;
static float g_alpha = 1, g_scale = 1, g_ox = 0, g_oy = 0;

// ---- app state
enum Screen { HOME, SETUP, RUN, DONE, PRESETS, SETTINGS, LIFT_SETUP, LIFT, LIFT_SUMMARY };
enum Btn { B_NONE, B_EXIT, B_EXIT_YES, B_NO, B_SETTINGS, B_PRESETS, B_BACK, B_HOME, B_START, B_SAVE, B_DELETE, B_DEL_YES,
           B_PAUSE, B_RESUME, B_SKIP, B_RESTART, B_END, B_LAP, B_ROUND, B_H24, B_H12, B_SPEECH, B_SPEECH_OFF, B_ADD_WORK, B_ADD_REST,
           B_SETDONE, B_REST_SKIP, B_REST_ADD, B_NEXT_LIFT, B_FINISH, B_END_SESSION, B_END_YES, B_UPD_YES, B_UPD_NO, B_UPD_CHECK,
           B_REPS_DEC, B_REPS_INC, B_KG_DEC, B_KG_INC,
           B_MODE = 100,   // + Mode; + kModes is Strength
           B_FIELD = 200,  // + field * 2 (+1 for up)
           B_LANG = 300, B_COLOR = 340, B_VOL = 360, B_SPOKEN = 370, B_QUICK = 380, B_VOICE = 390,
           B_SKIND = 400, B_SNAME = 420, B_SDEC = 440, B_SINC = 460, B_SDEL = 480,  // + custom step
           B_PROF = 500, B_RECENT = 600,
           B_PROW = 1000, B_PSTART = 3000 };  // + preset
enum Field { F_WARMUP, F_WORK, F_REST, F_ROUNDS, F_SETS, F_SETREST, F_LSETS, F_LREST };
enum Dialog { D_NONE, D_EXIT, D_DELETE, D_END_SESSION };
enum Sound { S_BEEP, S_ROUND, S_BUZZ };
struct Hit { D2D1_RECT_F r; int id; };
static std::vector<Hit> g_hits;
static int g_pressed = B_NONE;
static Screen g_screen = HOME;
static Dialog g_dialog = D_NONE;
static HWND g_hwnd;
static bool g_shot;  // drawing to a PNG: no clock, no windows
static long long g_fakeNow = -1, g_fakeWall = -1;

static Settings g_set;
static wstring g_exeDir, g_langDir;
static std::vector<Lang> g_langs;
static Running g_run;
static int g_lastSec = -1;  // the countdown second last beeped for
static bool g_half;         // halfway already announced for this step

static Plan g_plan;         // the setup screen's plan
static int g_presetIdx = -1;  // the preset it came from, or -1
static int g_selStep = -1;  // custom step whose name is being edited
static std::vector<Plan> g_presets;
static wstring g_note;      // one line under a screen's buttons: saved, or what's wrong
static float g_scroll, g_scrollMax, g_dragY, g_dragScroll;
static bool g_dragging;

static wstring g_liftProfile, g_liftName;
static int g_liftSets = 4, g_liftRest = 60;
static std::vector<wstring> g_profiles, g_recent;
static bool g_liftSaved = true;
static bool g_updateIgnored;  // Ignore hides the update offer until the next start, or Check for updates
static bool g_installed;      // an installed copy, which can update itself

static long long nowMs() { return g_fakeNow >= 0 ? g_fakeNow : (long long)GetTickCount64(); }
static long long wallMs() {
    if (g_fakeWall >= 0) return g_fakeWall;
    FILETIME f;
    GetSystemTimeAsFileTime(&f);
    return (long long)(((unsigned long long)f.dwHighDateTime << 32 | f.dwLowDateTime) / 10000);
}
static void saveRun() { if (!g_shot) saveRunning(g_run, nowMs(), wallMs()); }

// ---- bundled fonts: fonts\*.otf/ttf next to the exe, as a private DirectWrite collection, and private GDI fonts for
// the text boxes. Windows 8.1 has no font set builder, so this is the loader/enumerator pair DirectWrite asks for.
static std::vector<wstring> g_fontFiles;
class FontFiles : public IDWriteFontFileEnumerator {
    LONG ref_ = 1;
    size_t i_ = 0;
    ComPtr<IDWriteFontFile> cur_;
public:
    virtual ~FontFiles() {}
    IFACEMETHODIMP QueryInterface(REFIID id, void** p) override {
        if (id == __uuidof(IUnknown) || id == __uuidof(IDWriteFontFileEnumerator)) { *p = this; AddRef(); return S_OK; }
        *p = nullptr;
        return E_NOINTERFACE;
    }
    IFACEMETHODIMP_(ULONG) AddRef() override { return InterlockedIncrement(&ref_); }
    IFACEMETHODIMP_(ULONG) Release() override { ULONG r = InterlockedDecrement(&ref_); if (!r) delete this; return r; }
    IFACEMETHODIMP MoveNext(BOOL* has) override {
        *has = FALSE;
        while (!*has && i_ < g_fontFiles.size()) {
            cur_.Reset();
            *has = SUCCEEDED(g_dw->CreateFontFileReference(g_fontFiles[i_++].c_str(), nullptr, &cur_));
        }
        return S_OK;
    }
    IFACEMETHODIMP GetCurrentFontFile(IDWriteFontFile** f) override { *f = cur_.Get(); if (*f) (*f)->AddRef(); return *f ? S_OK : E_FAIL; }
};
class FontLoader : public IDWriteFontCollectionLoader {
public:
    IFACEMETHODIMP QueryInterface(REFIID id, void** p) override {
        if (id == __uuidof(IUnknown) || id == __uuidof(IDWriteFontCollectionLoader)) { *p = this; return S_OK; }
        *p = nullptr;
        return E_NOINTERFACE;
    }
    IFACEMETHODIMP_(ULONG) AddRef() override { return 1; }  // a static object
    IFACEMETHODIMP_(ULONG) Release() override { return 1; }
    IFACEMETHODIMP CreateEnumeratorFromKey(IDWriteFactory*, void const*, UINT32, IDWriteFontFileEnumerator** e) override { *e = new FontFiles; return S_OK; }
};
static FontLoader g_fontLoader;
static void loadFonts() {
    std::error_code ec;
    for (auto& e : fs::directory_iterator(g_exeDir + L"\\fonts", ec)) {
        auto x = e.path().extension().wstring();
        if (_wcsicmp(x.c_str(), L".otf") && _wcsicmp(x.c_str(), L".ttf")) continue;
        g_fontFiles.push_back(e.path().wstring());
        AddFontResourceExW(e.path().c_str(), FR_PRIVATE, nullptr);
    }
    if (g_fontFiles.empty() || FAILED(g_dw->RegisterFontCollectionLoader(&g_fontLoader))) return;
    g_dw->CreateCustomFontCollection(&g_fontLoader, "gc", 2, &g_fonts);
}

// ---- drawing helpers
static D2D1_RECT_F rc(float l, float t, float r, float b) { return D2D1::RectF(l, t, r, b); }
static D2D1_RECT_F inset(D2D1_RECT_F r, float d) { return rc(r.left + d, r.top + d, r.right - d, r.bottom - d); }
static ID2D1SolidColorBrush* br(UINT32 c) { g_br->SetColor(D2D1::ColorF(c, g_alpha)); return g_br.Get(); }
static void fill(D2D1_RECT_F r, UINT32 c, float rad = 0) { R->FillRoundedRectangle(D2D1::RoundedRect(r, rad, rad), br(c)); }
static void outline(D2D1_RECT_F r, UINT32 c, float rad, float w) { R->DrawRoundedRectangle(D2D1::RoundedRect(inset(r, w / 2), rad, rad), br(c), w); }

// UI text uses the language's font (bundled if present); timer digits always use Segoe UI, so they look the same in
// every language.
static IDWriteTextFormat* fmt(float size, DWRITE_FONT_WEIGHT w, int align, int valign, bool digits = false) {
    auto& f = g_fmts[((unsigned long long)(size * 10) << 20) | ((unsigned)w << 5) | (digits << 4) | (align << 2) | valign];
    if (!f) {
        wstring family = digits ? L"Segoe UI" : tr(L"font");
        IDWriteFontCollection* coll = nullptr;
        UINT32 i;
        BOOL found = FALSE;
        if (!digits && g_fonts && SUCCEEDED(g_fonts->FindFamilyName(family.c_str(), &i, &found)) && found) coll = g_fonts.Get();
        g_dw->CreateTextFormat(family.c_str(), coll, w, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, size, tr(L"locale").c_str(), &f);
        f->SetTextAlignment(align == 0 ? DWRITE_TEXT_ALIGNMENT_LEADING : align == 1 ? DWRITE_TEXT_ALIGNMENT_CENTER : DWRITE_TEXT_ALIGNMENT_TRAILING);
        f->SetParagraphAlignment(valign == 0 ? DWRITE_PARAGRAPH_ALIGNMENT_NEAR : valign == 1 ? DWRITE_PARAGRAPH_ALIGNMENT_CENTER : DWRITE_PARAGRAPH_ALIGNMENT_FAR);
        f->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        DWRITE_TRIMMING trim = { DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0 };  // too long ends in "…", never clipped mid-glyph
        ComPtr<IDWriteInlineObject> dots;
        g_dw->CreateEllipsisTrimmingSign(f.Get(), &dots);
        f->SetTrimming(&trim, dots.Get());
    }
    return f.Get();
}
// align: 0 left, 1 centre, 2 right; valign: 0 top, 1 centre, 2 bottom
static void text(const wstring& s, D2D1_RECT_F r, float size, UINT32 c, DWRITE_FONT_WEIGHT w = REG, int align = 0, int valign = 1) {
    R->DrawText(s.c_str(), (UINT32)s.size(), fmt(size, w, align, valign), r, br(c));
}
// A short paragraph, wrapped to `r`'s width from its top.
static void para(const wstring& s, D2D1_RECT_F r, float size, UINT32 c) {
    ComPtr<IDWriteTextLayout> l;
    if (FAILED(g_dw->CreateTextLayout(s.c_str(), (UINT32)s.size(), fmt(size, REG, 0, 0), r.right - r.left, r.bottom - r.top, &l))) return;
    l->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
    R->DrawTextLayout(D2D1::Point2F(r.left, r.top), l.Get(), br(c));
}
static float textWidth(const wstring& s, float size, DWRITE_FONT_WEIGHT w, bool digits = false) {
    ComPtr<IDWriteTextLayout> l;
    g_dw->CreateTextLayout(s.c_str(), (UINT32)s.size(), fmt(size, w, 0, 1, digits), 8000, 1000, &l);
    DWRITE_TEXT_METRICS m;
    l->GetMetrics(&m);
    return m.widthIncludingTrailingWhitespace;
}
// Width of each character of a time: every digit gets a cell as wide as the widest one, so the time doesn't shift as
// the digits change (Segoe UI's digits aren't all the same width).
static float charWidth(wchar_t ch, float size) {
    static float cell = 0;  // widest digit at size 100; widths scale with size
    if (!cell)
        for (wchar_t d = L'0'; d <= L'9'; d++) cell = std::max(cell, textWidth(wstring(1, d), 100, SEMI, true));
    return ch >= L'0' && ch <= L'9' ? cell * size / 100 : textWidth(wstring(1, ch), size, SEMI, true);
}
static float digitsWidth(const wstring& s, float size) { float w = 0; for (wchar_t ch : s) w += charWidth(ch, size); return w; }
// Big timer digits, shrunk to fit the width. Their box is the cap height, so the digits sit centred in `r`.
static void digits(const wstring& s, D2D1_RECT_F r, float size, UINT32 c, int align = 1) {
    float tw = digitsWidth(s, size), avail = r.right - r.left;
    if (tw > avail) { size *= avail / tw; tw = avail; }
    float cy = (r.top + r.bottom) / 2, half = size * 0.62f;  // Segoe UI's line box is taller than its digits
    float x = align == 0 ? r.left : align == 1 ? (r.left + r.right - tw) / 2 : r.right - tw;
    for (wchar_t ch : s) {
        float w = charWidth(ch, size);
        float pad = size * 0.1f;  // centred, so the slack only stops rounding from trimming the glyph to "…"
        R->DrawText(&ch, 1, fmt(size, SEMI, 1, 1, true), rc(x - pad, cy - half, x + w + pad, cy + half + size * 0.06f), br(c));
        x += w;
    }
}
static wstring clock(long long ms) {  // whole seconds as m:ss or h:mm:ss
    long long t = ms / 1000;
    wchar_t b[32];
    if (t >= 3600) swprintf(b, 32, L"%lld:%02lld:%02lld", t / 3600, t / 60 % 60, t % 60);
    else swprintf(b, 32, L"%lld:%02lld", t / 60, t % 60);
    return b;
}
static wstring secsText(int s) { return clock(s * 1000LL); }
// shortcut: both shipped languages write 62.5 with a dot; use GetNumberFormatEx if a comma-decimal language is added
static wstring kgText(double kg) { wchar_t b[16]; swprintf(b, 16, L"%g", kg); return b; }

static void hit(int id, D2D1_RECT_F r, float rad) {
    g_hits.push_back({ r, id });
    if (g_pressed == id) { g_br->SetColor(D2D1::ColorF(0xFFFFFF, 0.12f)); R->FillRoundedRectangle(D2D1::RoundedRect(r, rad, rad), g_br.Get()); }
}
enum { ST_NORMAL, ST_ACCENT, ST_GHOST, ST_DANGER, ST_GO };
static void button(int id, D2D1_RECT_F r, const wstring& label, int style, bool enabled = true, float size = 28) {
    float a = g_alpha;
    if (!enabled) g_alpha = a * 0.35f;
    if (style == ST_GHOST) outline(r, LINE, 12, 2);
    else fill(r, style == ST_ACCENT ? ACC : style == ST_DANGER ? RED : style == ST_GO ? GREEN : LINE, 12);
    if (enabled) hit(id, r, 12);
    // Shrink a label that doesn't fit rather than clip it: a translation may be longer.
    float tw = textWidth(label, size, SEMI), room = r.right - r.left - 24;
    if (tw > room) size *= room / tw;
    text(label, r, size, style == ST_NORMAL || style == ST_GHOST ? FG : INK, SEMI, 1, 1);
    g_alpha = a;
}
// Button sized to its label, ending at `right`; returns where the next one should end.
static float barButton(int id, const wstring& s, float right, int style = ST_GHOST, bool enabled = true) {
    float w = textWidth(s, 28, SEMI) + 56;
    button(id, rc(right - w, BAR / 2 - 32, right, BAR / 2 + 32), s, style, enabled);
    return right - w - 16;
}
static void title(const wstring& s, float right) {
    fill(rc(0, BAR - 1, W, BAR), LINE);
    text(s, rc(27, 0, right - 16, BAR), 38, FG, SEMI);
}
static void label(const wstring& s, D2D1_RECT_F r, UINT32 c = MUTE, float size = 22) { text(s, r, size, c, SEMI, 0, 1); }
// [-] value [+] in `r`, the buttons square.
static void stepper(int decId, int incId, D2D1_RECT_F r, const wstring& v, bool canDec = true, bool canInc = true, float size = 34) {
    float h = r.bottom - r.top;
    button(decId, rc(r.left, r.top, r.left + h, r.bottom), L"−", ST_NORMAL, canDec, 40);
    button(incId, rc(r.right - h, r.top, r.right, r.bottom), L"+", ST_NORMAL, canInc, 40);
    text(v, rc(r.left + h, r.top, r.right - h, r.bottom), size, FG, SEMI, 1, 1);
}
// A chip sized to its text at (x, y); returns its right edge.
static float chip(int id, float x, float y, const wstring& s, bool on, float maxRight) {
    float w = std::min(textWidth(s, 24, SEMI) + 40, maxRight - x);
    D2D1_RECT_F r = rc(x, y, x + w, y + 56);
    if (on) fill(r, ACC, 28); else outline(r, LINE, 28, 2);
    hit(id, r, 28);
    text(s, inset(r, 14), 24, on ? INK : FG, SEMI, 1, 1);
    return r.right;
}
static void modalShade() {
    g_hits.clear();
    float a = g_alpha;
    g_alpha = 0.85f;
    fill(rc(0, 0, W, H), BG);
    g_alpha = a;
}
// A modal dialog over the dimmed screen. noId B_NONE: no buttons, for a wait.
static void dialog(const wstring& t, const wstring& body, int yesId, const wstring& yes, int yesStyle, int noId = B_NO, const wstring& no = L"") {
    modalShade();
    D2D1_RECT_F d = rc(W / 2 - 360, 200, W / 2 + 360, 500);
    fill(d, PANEL, 16);
    outline(d, LINE, 16, 2);
    text(t, rc(d.left + 40, d.top + 30, d.right - 40, d.top + 90), 36, FG, SEMI);
    text(body, rc(d.left + 40, d.top + 96, d.right - 40, d.top + 140), 24, MUTE);
    if (noId == B_NONE) return;
    button(noId, rc(d.left + 40, d.bottom - 116, d.left + 330, d.bottom - 36), no.empty() ? tr(L"btn.cancel") : no, ST_NORMAL);
    button(yesId, rc(d.right - 330, d.bottom - 116, d.right - 40, d.bottom - 36), yes, yesStyle);
}

// ---- names
static const wchar_t* kModeKey[kModes + 1] = { L"mode.stopwatch", L"mode.countdown", L"mode.amrap", L"mode.emom", L"mode.tabata",
                                              L"mode.custom", L"mode.rest", L"mode.strength" };
// What each timer is good for ("hint.tabata" for "mode.tabata"), shown where it's set up.
static wstring modeHint(int m) { return tr((L"hint." + wstring(kModeKey[m] + 5)).c_str()); }
static wstring planName(const Plan& p) { return p.key.empty() ? p.name : tr(p.key.c_str()); }
static wstring kindName(Kind k) { return tr(k == Kind::Warmup ? L"phase.warmup" : k == Kind::Rest ? L"phase.rest" : L"phase.work"); }
static wstring stepName(const Step& s) { return s.name.empty() ? kindName(s.kind) : s.name; }
static UINT32 kindColor(Kind k) { return k == Kind::Warmup ? WARM : k == Kind::Rest ? REST : WORK; }
static wstring planSummary(const Plan& p) {
    int t = totalSecs(expand(p));
    return tr(kModeKey[(int)p.mode]) + L" · " + (t ? secsText(t) : tr(L"setup.countsup"));
}

// ---- sound: tones made at start, so each has its own volume and they mix with the user's music
static std::vector<char> g_wav[3];
static void makeSound(Sound s, int vol) {
    const int rate = 22050;
    std::vector<short> pcm;
    auto tone = [&](double hz, double secs, bool square) {
        int n = (int)(secs * rate), fade = rate / 200;
        double amp = 30000 * std::pow(vol / 10.0, 2);  // squared: volume steps sound even
        for (int i = 0; i < n; i++) {
            double v = std::sin(2 * 3.14159265358979 * hz * i / rate);
            if (square) v = v > 0 ? 0.6 : -0.6;
            double env = std::min({ 1.0, i / (double)fade, (n - i) / (double)fade });
            pcm.push_back((short)(v * amp * env));
        }
    };
    if (s == S_BEEP) tone(1000, 0.15, false);
    else if (s == S_ROUND) { tone(660, 0.16, false); tone(990, 0.28, false); }
    else tone(330, 1.1, true);
    auto& w = g_wav[s];
    DWORD data = (DWORD)pcm.size() * 2, riff = 36 + data, fmtLen = 16, srate = rate, bps = rate * 2;
    WORD pcmTag = 1, ch = 1, align = 2, bits = 16;
    w.clear();
    auto put = [&](const void* p, size_t n) { w.insert(w.end(), (const char*)p, (const char*)p + n); };
    put("RIFF", 4); put(&riff, 4); put("WAVEfmt ", 8); put(&fmtLen, 4); put(&pcmTag, 2); put(&ch, 2); put(&srate, 4);
    put(&bps, 4); put(&align, 2); put(&bits, 2); put("data", 4); put(&data, 4); put(pcm.data(), data);
}
static void makeSounds() { makeSound(S_BEEP, g_set.volBeep); makeSound(S_ROUND, g_set.volRound); makeSound(S_BUZZ, g_set.volBuzz); }
// Spoken instead of the tone when chosen and there's a voice to say it. The voice already says the step name (or
// "Start set N") and "Workout complete", so for those the tone just stays quiet; the countdown says the number.
static bool g_voiceOk;
static bool spoken(Sound s) { return g_set.spoken[s] && g_set.speech && g_voiceOk; }
static void play(Sound s) {
    if (spoken(s)) return;
    int vol = s == S_BEEP ? g_set.volBeep : s == S_ROUND ? g_set.volRound : g_set.volBuzz;
    if (!g_shot && vol > 0) PlaySoundW((LPCWSTR)g_wav[s].data(), nullptr, SND_MEMORY | SND_ASYNC | SND_NODEFAULT);
}

// ---- speech: the installed voices for the language (its "tts" key, a SAPI language id; any voice with the same main
// language counts, so a UK voice is an English one). The one chosen in Settings, else the first. None -> beeps only.
struct Voice { wstring name; ComPtr<ISpObjectToken> tok; };
static ComPtr<ISpVoice> g_voice;
static std::vector<Voice> g_voices;
static int g_voiceIdx = -1;
static wstring tokenValue(ISpDataKey* k, const wchar_t* name) {
    wchar_t* v = nullptr;
    wstring s = SUCCEEDED(k->GetStringValue(name, &v)) && v ? v : L"";
    CoTaskMemFree(v);
    return s;
}
static void useVoice(int i) {
    g_voiceIdx = i;
    g_voiceOk = i >= 0 && i < (int)g_voices.size() && SUCCEEDED(g_voice->SetVoice(g_voices[i].tok.Get()));
}
static void pickVoice() {
    g_voices.clear();
    g_voiceOk = false;
    g_voiceIdx = -1;
    if (!g_voice && FAILED(CoCreateInstance(CLSID_SpVoice, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&g_voice)))) return;
    LANGID want = (LANGID)wcstoul(tr(L"tts").c_str(), nullptr, 16);
    ComPtr<ISpObjectTokenCategory> cat;
    ComPtr<IEnumSpObjectTokens> e;
    if (FAILED(CoCreateInstance(CLSID_SpObjectTokenCategory, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&cat))) ||
        FAILED(cat->SetId(SPCAT_VOICES, FALSE)) || FAILED(cat->EnumTokens(nullptr, nullptr, &e)))
        return;
    ComPtr<ISpObjectToken> tok;
    while (g_voices.size() < 9 && e->Next(1, tok.ReleaseAndGetAddressOf(), nullptr) == S_OK) {
        ComPtr<ISpDataKey> attrs;
        if (FAILED(tok->OpenKey(L"Attributes", &attrs))) continue;
        wstring langs = tokenValue(attrs.Get(), L"Language"), name = tokenValue(attrs.Get(), L"Name");
        bool match = false;
        for (size_t a = 0; a <= langs.size();) {  // e.g. "409;9"
            size_t b = std::min(langs.find(L';', a), langs.size());
            LANGID id = (LANGID)wcstoul(langs.substr(a, b - a).c_str(), nullptr, 16);
            match |= id && PRIMARYLANGID(id) == PRIMARYLANGID(want);
            a = b + 1;
        }
        if (match && !name.empty()) g_voices.push_back({ name, tok });
    }
    int pick = g_voices.empty() ? -1 : 0;
    for (int i = 0; i < (int)g_voices.size(); i++)
        if (g_voices[i].name == g_set.voice[langCode()]) pick = i;
    useVoice(pick);
}
// "Microsoft Zira Desktop" -> "Zira"
static wstring voiceLabel(wstring n) {
    if (n.compare(0, 10, L"Microsoft ") == 0) n.erase(0, 10);
    if (n.size() > 8 && n.compare(n.size() - 8, 8, L" Desktop") == 0) n.resize(n.size() - 8);
    return n;
}
// The voice speaks into memory, not the speakers: SAPI can't go past its own 100%, so speechTick() makes it louder
// (Voice volume) and plays it on its own wave device, where it mixes with the tones.
static const WAVEFORMATEX kSpeechFmt = { WAVE_FORMAT_PCM, 1, 22050, 44100, 2, 16, 0 };
static ComPtr<IStream> g_speechBuf;  // speech being made; null once played
static HWAVEOUT g_wo;
static WAVEHDR g_woHdr;
static std::vector<short> g_woPcm;
static void stopSpeech() {
    if (g_wo) { waveOutReset(g_wo); waveOutUnprepareHeader(g_wo, &g_woHdr, sizeof g_woHdr); }
}
static void say(const wstring& s, bool first = true) {
    if (!g_set.speech || !g_voiceOk || g_shot) return;
    if (first) { g_voice->Speak(nullptr, SPF_PURGEBEFORESPEAK, nullptr); stopSpeech(); }
    if (first || !g_speechBuf) {
        ComPtr<ISpStream> st;
        g_speechBuf.Reset();
        if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &g_speechBuf)) || FAILED(CoCreateInstance(CLSID_SpStream, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&st))) ||
            FAILED(st->SetBaseStream(g_speechBuf.Get(), SPDFID_WaveFormatEx, &kSpeechFmt)) || FAILED(g_voice->SetOutput(st.Get(), TRUE))) {
            g_speechBuf.Reset();
            g_voice->SetOutput(nullptr, TRUE);  // straight to the speakers, at the voice's own volume
        }
    }
    g_voice->Speak(s.c_str(), SPF_ASYNC | SPF_IS_NOT_XML, nullptr);
}
static void speechTick() {
    if (!g_speechBuf || g_voice->WaitUntilDone(0) != S_OK) return;
    STATSTG st = {};
    HGLOBAL h = nullptr;
    stopSpeech();
    if (SUCCEEDED(g_speechBuf->Stat(&st, STATFLAG_NONAME)) && SUCCEEDED(GetHGlobalFromStream(g_speechBuf.Get(), &h))) {
        auto p = (const short*)GlobalLock(h);
        g_woPcm.assign(p, p + st.cbSize.QuadPart / 2);
        GlobalUnlock(h);
    }
    g_speechBuf.Reset();
    if (g_woPcm.empty() || (!g_wo && waveOutOpen(&g_wo, WAVE_MAPPER, &kSpeechFmt, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR)) { g_wo = nullptr; return; }
    louder(g_woPcm, voiceGain(g_set.volVoice), kSpeechFmt.nSamplesPerSec);
    g_woHdr = {};
    g_woHdr.lpData = (LPSTR)g_woPcm.data();
    g_woHdr.dwBufferLength = (DWORD)g_woPcm.size() * 2;
    if (waveOutPrepareHeader(g_wo, &g_woHdr, sizeof g_woHdr) == MMSYSERR_NOERROR) waveOutWrite(g_wo, &g_woHdr, sizeof g_woHdr);
}

// ---- text boxes (Win32 EDIT controls over the drawing; the touch keyboard opens when one gets focus)
enum { E_PLAN = 1, E_STEP, E_PROFILE, E_LIFT };
enum { T_TICK = 1, T_REFOCUS };  // timers
struct Edit { HWND h; int id; D2D1_RECT_F r; };
static std::vector<Edit> g_edits;
static HFONT g_editFont;
static HBRUSH g_panelBrush;
static const D2D1_RECT_F kPlanBox = { 41, TOP + 34, 640, TOP + 98 }, kProfileBox = { 41, TOP + 34, 660, TOP + 98 },
                         kLiftBox = { 41, TOP + 250, 660, TOP + 314 }, kSteps = { 680, TOP, W - 27, H - 24 };
static D2D1_RECT_F stepRow(int i) { return rc(kSteps.left + 16, kSteps.top + 16 + i * 64.f, kSteps.right - 16, kSteps.top + 72 + i * 64.f); }
static D2D1_RECT_F stepNameBox(int i) { D2D1_RECT_F r = stepRow(i); return rc(r.left + 132, r.top, r.left + 352, r.bottom); }

// Windows 8.1 doesn't raise the touch keyboard for desktop apps by itself, so it's started when a box gets focus. Starting
// it can take the foreground, and the focus out of the box (it took a second tap), so it's only started when it isn't up,
// and T_REFOCUS gives the box its focus back.
static HWND g_typing;  // the box the keyboard was raised for
static bool touchKeyboardUp() {
    HWND k = FindWindowW(L"IPTip_Main_Window", nullptr);
    return k && (GetWindowLongW(k, GWL_STYLE) & (WS_VISIBLE | WS_DISABLED)) == WS_VISIBLE;
}
static void showTouchKeyboard() {
    if (touchKeyboardUp()) return;
    wchar_t dir[MAX_PATH];
    if (!GetEnvironmentVariableW(L"CommonProgramW6432", dir, MAX_PATH)) GetEnvironmentVariableW(L"CommonProgramFiles", dir, MAX_PATH);
    ShellExecuteW(nullptr, L"open", (wstring(dir) + L"\\microsoft shared\\ink\\TabTip.exe").c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}
static void hideTouchKeyboard() { if (HWND k = FindWindowW(L"IPTip_Main_Window", nullptr)) PostMessageW(k, WM_SYSCOMMAND, SC_CLOSE, 0); }
static COLORREF cref(UINT32 c) { return RGB(c >> 16, (c >> 8) & 255, c & 255); }
static void placeEdits() {
    if (g_edits.empty()) return;
    HFONT f = CreateFontW(-(int)(26 * g_scale + 0.5f), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, tr(L"font").c_str());
    for (auto& e : g_edits) {
        D2D1_RECT_F b = rc(e.r.left + 14, e.r.top + 12, e.r.right - 14, e.r.bottom - 12);
        MoveWindow(e.h, (int)(g_ox + b.left * g_scale), (int)(g_oy + b.top * g_scale), (int)((b.right - b.left) * g_scale),
                   (int)((b.bottom - b.top) * g_scale), TRUE);
        SendMessageW(e.h, WM_SETFONT, (WPARAM)f, TRUE);
    }
    if (g_editFont) DeleteObject(g_editFont);
    g_editFont = f;
}
static void addEdit(int id, D2D1_RECT_F r, const wstring& s, int limit) {
    if (g_shot) return;
    HWND h = CreateWindowExW(0, L"EDIT", s.c_str(), WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, 0, 0, 0, 0, g_hwnd, (HMENU)(INT_PTR)id,
                             GetModuleHandleW(nullptr), nullptr);
    SendMessageW(h, EM_SETLIMITTEXT, limit, 0);
    g_edits.push_back({ h, id, r });
    placeEdits();
}
static void dropEdit(int id) {
    for (size_t i = 0; i < g_edits.size(); i++)
        if (g_edits[i].id == id) { DestroyWindow(g_edits[i].h); g_edits.erase(g_edits.begin() + i); return; }
}
static void dropEdits() {
    bool had = !g_edits.empty();
    for (auto& e : g_edits) DestroyWindow(e.h);
    g_edits.clear();
    if (had) { hideTouchKeyboard(); SetFocus(g_hwnd); }
}
static void setEditText(int id, const wstring& s) { for (auto& e : g_edits) if (e.id == id) SetWindowTextW(e.h, s.c_str()); }
// The box behind a text box. When drawing to a PNG there are no windows, so it draws the text itself.
static void editBox(D2D1_RECT_F r, const wstring& s) {
    fill(r, PANEL, 10);
    outline(r, LINE, 10, 2);
    if (g_shot) text(s, rc(r.left + 16, r.top, r.right - 16, r.bottom), 26, FG);
}
static wstring trimmed(wstring s) {
    s.erase(0, s.find_first_not_of(L' '));
    s.erase(s.find_last_not_of(L' ') + 1);
    return s;
}

// ---- screens
static void setScreen(Screen s);
static void openSetup(const Plan& p, int presetIdx);

static void clockParts(wstring* hm, wstring* ampm) {
    SYSTEMTIME t;
    GetLocalTime(&t);
    if (g_shot) { t.wHour = 18; t.wMinute = 25; t.wYear = 2026; t.wMonth = 11; t.wDay = 29; t.wDayOfWeek = 0; }
    wchar_t b[16];
    if (g_set.h24) { swprintf(b, 16, L"%02d:%02d", t.wHour, t.wMinute); ampm->clear(); }
    else {
        swprintf(b, 16, L"%d:%02d", (t.wHour + 11) % 12 + 1, t.wMinute);
        wchar_t a[16] = {};
        GetTimeFormatEx(tr(L"locale").c_str(), 0, &t, L"tt", a, 16);
        *ampm = a;
    }
    *hm = b;
}
static wstring longDate() {
    SYSTEMTIME t;
    GetLocalTime(&t);
    if (g_shot) { t.wYear = 2026; t.wMonth = 11; t.wDay = 29; t.wDayOfWeek = 0; }
    wchar_t b[80] = {};
    GetDateFormatEx(tr(L"locale").c_str(), DATE_LONGDATE, &t, nullptr, b, 80, nullptr);
    return b;
}

static void drawHome() {
    float x = barButton(B_EXIT, tr(L"btn.exit"), W - 27);
    x = barButton(B_SETTINGS, tr(L"home.settings"), x);
    x = barButton(B_PRESETS, tr(L"home.presets"), x);
    text(longDate(), rc(27, 0, x - 16, BAR), 30, MUTE, SEMI);
    wstring hm, ampm;
    clockParts(&hm, &ampm);
    float size = 300, tw = digitsWidth(hm, size), aw = ampm.empty() ? 0 : textWidth(ampm, 56, SEMI) + 24;
    float left = (W - tw - aw) / 2;
    digits(hm, rc(left, BAR + 20, left + tw, 540), size, kDigit[g_set.digit], 0);
    if (!ampm.empty()) text(ampm, rc(left + tw + 24, 300, left + tw + aw, 460), 56, MUTE, SEMI, 0, 2);
    if (g_set.speech && !g_voiceOk) text(tr(L"speech.novoice"), rc(41, 540, W - 41, 580), 22, MUTE, REG, 1);
    // Mode tiles
    const int n = kModes + 1;
    const float gap = 12, tw2 = (W - 54 - gap * (n - 1)) / n;
    for (int i = 0; i < n; i++) {
        D2D1_RECT_F r = rc(27 + i * (tw2 + gap), 600, 27 + i * (tw2 + gap) + tw2, H - 27);
        fill(r, PANEL, 14);
        hit(B_MODE + i, r, 14);
        float s = 28, room = tw2 - 20, w = textWidth(tr(kModeKey[i]), s, SEMI);
        if (w > room) s *= room / w;
        text(tr(kModeKey[i]), r, s, FG, SEMI, 1, 1);
    }
}

// Setup screen fields for each mode.
static std::vector<Field> fieldsFor(Mode m) {
    switch (m) {
    case Mode::Stopwatch: return { F_WARMUP };
    case Mode::Countdown: case Mode::Amrap: return { F_WARMUP, F_WORK };
    case Mode::Emom: return { F_WARMUP, F_WORK, F_ROUNDS };
    case Mode::Tabata: return { F_WARMUP, F_WORK, F_REST, F_ROUNDS };
    case Mode::Custom: return { F_WARMUP, F_ROUNDS, F_SETS, F_SETREST };
    default: return {};
    }
}
static int& fieldRef(Field f) {
    switch (f) {
    case F_WARMUP: return g_plan.warmup;
    case F_WORK: return g_plan.work;
    case F_REST: return g_plan.rest;
    case F_ROUNDS: return g_plan.rounds;
    case F_SETS: return g_plan.sets;
    case F_SETREST: return g_plan.setRest;
    case F_LSETS: return g_liftSets;
    default: return g_liftRest;
    }
}
static bool isTime(Field f) { return f != F_ROUNDS && f != F_SETS && f != F_LSETS; }
static void fieldRange(Field f, int* lo, int* hi) {
    *lo = 0; *hi = 600;
    if (f == F_WARMUP) *hi = 60;
    else if (f == F_WORK) { *lo = g_plan.mode == Mode::Emom ? 10 : 5; *hi = 99 * 60; }
    else if (f == F_ROUNDS) { *lo = 1; *hi = 99; }
    else if (f == F_SETS || f == F_LSETS) { *lo = 1; *hi = 20; }
}
static int timeStep(int v, bool up) { return up ? (v < 60 ? 5 : v < 300 ? 15 : 60) : (v <= 60 ? 5 : v <= 300 ? 15 : 60); }
static wstring fieldValue(Field f) {
    int v = fieldRef(f);
    if (!isTime(f)) return std::to_wstring(v);
    return v == 0 && (f == F_WARMUP || f == F_REST || f == F_SETREST || f == F_LREST) ? tr(L"setup.off") : secsText(v);
}
static const wchar_t* fieldKey(Field f) {
    switch (f) {
    case F_WARMUP: return L"field.warmup";
    case F_WORK: return g_plan.mode == Mode::Emom ? L"field.interval" : g_plan.mode == Mode::Tabata ? L"field.work" : L"field.time";
    case F_REST: return L"field.rest";
    case F_ROUNDS: return L"field.rounds";
    case F_SETS: return L"field.sets";
    case F_SETREST: return L"field.setrest";
    case F_LSETS: return L"field.sets";
    default: return L"field.rest";
    }
}
static void fieldRow(Field f, D2D1_RECT_F r) {
    int lo, hi, v = fieldRef(f);
    fieldRange(f, &lo, &hi);
    label(tr(fieldKey(f)), rc(r.left, r.top, r.right - 300, r.bottom), FG, 28);
    stepper(B_FIELD + f * 2, B_FIELD + f * 2 + 1, rc(r.right - 300, r.top + 6, r.right, r.bottom - 6), fieldValue(f), v > lo, v < hi);
}

static void drawSetup() {
    bool rest = g_plan.mode == Mode::Rest;
    float x = barButton(B_BACK, tr(L"btn.back"), W - 27);
    if (!rest) {
        int steps = (int)expand(g_plan).size() - (g_plan.warmup > 0);
        x = barButton(B_START, tr(L"btn.start"), x, ST_ACCENT, steps > 0);
        x = barButton(B_SAVE, tr(L"setup.save"), x);
        if (g_presetIdx >= 0) x = barButton(B_DELETE, tr(L"btn.delete"), x);
    }
    title(g_presetIdx >= 0 ? planName(g_plan) : tr(kModeKey[(int)g_plan.mode]), x);
    if (rest) {  // quick rest: one tap starts it
        static const int q[4] = { 30, 60, 90, 120 };
        label(tr(L"rest.pick"), rc(41, TOP + 20, W - 41, TOP + 70), MUTE, 28);
        for (int i = 0; i < 4; i++) {
            float w = (W - 82 - 3 * 24) / 4, l = 41 + i * (w + 24);
            button(B_QUICK + i, rc(l, TOP + 110, l + w, TOP + 430), secsText(q[i]), ST_NORMAL, true, 96);
        }
        para(modeHint((int)Mode::Rest), rc(41, TOP + 470, W - 41, H - 24), 26, MUTE);
        return;
    }
    label(tr(L"setup.name"), rc(41, TOP, 640, TOP + 30));
    editBox(kPlanBox, planName(g_plan));
    float y = TOP + 124;
    for (Field f : fieldsFor(g_plan.mode)) { fieldRow(f, rc(41, y, 640, y + 84)); y += 92; }
    para(modeHint((int)g_plan.mode), rc(41, y + 12, 640, H - 76), 24, MUTE);
    if (!g_note.empty()) text(g_note, rc(41, H - 70, 640, H - 24), 24, WARM, SEMI);

    std::vector<Step> v = expand(g_plan);
    if (g_plan.mode == Mode::Custom) {  // step editor
        fill(kSteps, PANEL, 14);
        int n = (int)g_plan.custom.size();
        for (int i = 0; i < n; i++) {
            Step& s = g_plan.custom[i];
            D2D1_RECT_F r = stepRow(i);
            D2D1_RECT_F k = rc(r.left, r.top, r.left + 120, r.bottom);
            fill(k, kindColor(s.kind), 10);
            hit(B_SKIND + i, k, 10);
            text(kindName(s.kind), inset(k, 8), 24, INK, SEMI, 1, 1);
            D2D1_RECT_F nb = stepNameBox(i);
            if (i == g_selStep) editBox(nb, s.name);
            else {
                hit(B_SNAME + i, nb, 10);
                outline(nb, LINE, 10, 2);
                text(s.name.empty() ? tr(L"setup.stepname") : s.name, rc(nb.left + 16, nb.top, nb.right - 12, nb.bottom), 24, s.name.empty() ? MUTE : FG);
            }
            stepper(B_SDEC + i, B_SINC + i, rc(nb.right + 12, r.top, r.right - 68, r.bottom), secsText(s.secs), s.secs > 5, s.secs < 99 * 60, 28);
            button(B_SDEL + i, rc(r.right - 56, r.top, r.right, r.bottom), L"×", ST_GHOST, true, 32);
        }
        float by = stepRow(n).top + 8, bw = 200;
        bool room = n < kMaxCustomSteps;
        button(B_ADD_WORK, rc(kSteps.left + 16, by, kSteps.left + 16 + bw, by + 56), tr(L"setup.addwork"), ST_NORMAL, room, 24);
        button(B_ADD_REST, rc(kSteps.left + 32 + bw, by, kSteps.left + 32 + 2 * bw, by + 56), tr(L"setup.addrest"), ST_NORMAL, room, 24);
        int t = totalSecs(v);
        text(tr(L"setup.total", { t ? secsText(t) : L"–" }), rc(kSteps.left + 24, kSteps.bottom - 60, kSteps.right - 24, kSteps.bottom - 12), 28, FG, SEMI, 2);
        return;
    }
    // preview of the steps
    D2D1_RECT_F p = kSteps;
    fill(p, PANEL, 14);
    int t = totalSecs(v);
    label(tr(L"setup.total", { t ? secsText(t) : tr(L"setup.countsup") }), rc(p.left + 28, p.top + 16, p.right - 28, p.top + 70), FG, 34);
    float yy = p.top + 86;
    for (size_t i = 0; i < v.size() && i < 8; i++, yy += 54) {
        const Step& s = v[i];
        R->FillEllipse(D2D1::Ellipse(D2D1::Point2F(p.left + 40, yy + 24), 9, 9), br(kindColor(s.kind)));
        wstring r = s.rounds ? tr(L"run.round", { std::to_wstring(s.round), std::to_wstring(s.rounds) }) : L"";
        text(stepName(s), rc(p.left + 64, yy, p.left + 330, yy + 48), 26, FG);
        text(r, rc(p.left + 330, yy, p.right - 150, yy + 48), 24, MUTE);
        text(s.secs ? secsText(s.secs) : tr(L"setup.countsup"), rc(p.right - 200, yy, p.right - 28, yy + 48), 26, FG, SEMI, 2);
    }
    if (v.size() > 8) text(trn(L"setup.more", (long long)v.size() - 8), rc(p.left + 64, yy, p.right - 28, yy + 48), 24, MUTE);
}

static void drawRun() {
    long long now = nowMs();
    const Timer& t = g_run.timer;
    const Step* s = t.cur();
    if (!s) return;
    UINT32 pc = kindColor(s->kind);
    // phase band: name as text as well as colour
    D2D1_RECT_F band = rc(0, 0, W, 120);
    fill(band, pc);
    wstring ph = kindName(s->kind);
    if (!s->name.empty()) ph += L" · " + s->name;
    wstring info;
    if (s->sets) info = tr(L"run.set", { std::to_wstring(s->set), std::to_wstring(s->sets) }) + L"   ";
    if (s->rounds) info += tr(L"run.round", { std::to_wstring(s->round), std::to_wstring(s->rounds) });
    if (g_run.plan.mode == Mode::Amrap && s->kind == Kind::Work) info = trn(L"run.rounds", g_run.amrapRounds);
    float iw = info.empty() ? 0 : textWidth(info, 52, BOLD) + 40;
    text(ph, rc(36, 0, W - 36 - iw, 120), 64, INK, BOLD);
    text(info, rc(W - 36 - iw, 0, W - 36, 120), 52, INK, BOLD, 2);
    // digits: count down for timed steps, up for open ones
    long long shown = s->secs ? (t.left(now) + 999) : t.inStep(now);
    digits(clock(shown), rc(20, 130, W - 20, 560), 430, t.paused() ? MUTE : kDigit[g_set.digit]);
    if (s->secs) {
        double f = std::clamp(t.inStep(now) / (s->secs * 1000.0), 0.0, 1.0);
        fill(rc(41, 572, W - 41, 588), LINE, 8);
        fill(rc(41, 572, 41 + (float)f * (W - 82), 588), pc, 8);
    }
    // next step, or laps
    wstring next;
    if (g_run.plan.mode == Mode::Stopwatch && !g_run.laps.empty()) {
        long long prev = g_run.laps.size() > 1 ? g_run.laps[g_run.laps.size() - 2] : 0;
        next = tr(L"run.lap", { std::to_wstring(g_run.laps.size()), clock(g_run.laps.back() - prev) });
    } else if (const Step* n = t.next()) next = tr(L"run.next", { stepName(*n), n->secs ? secsText(n->secs) : L"" });
    else if (s->secs) next = tr(L"run.last");
    text(next, rc(41, 596, W - 41, 646), 32, MUTE, SEMI);
    // controls
    D2D1_RECT_F row = rc(41, 656, W - 41, H - 20);
    float bw = 300;
    button(B_PAUSE, rc(row.left, row.top, row.left + bw, row.bottom), tr(L"btn.pause"), ST_NORMAL);
    bool open = !s->secs;
    button(B_SKIP, rc(row.left + bw + 20, row.top, row.left + 2 * bw + 20, row.bottom), tr(open ? L"btn.finish" : L"btn.skip"), ST_NORMAL);
    if (g_run.plan.mode == Mode::Amrap && s->kind == Kind::Work)
        button(B_ROUND, rc(row.right - 460, row.top, row.right, row.bottom), tr(L"run.addround"), ST_ACCENT, true, 34);
    if (g_run.plan.mode == Mode::Stopwatch && s->kind == Kind::Work)
        button(B_LAP, rc(row.right - 460, row.top, row.right, row.bottom), tr(L"run.lapbtn"), ST_ACCENT, true, 34);
    if (t.paused()) {
        modalShade();
        digits(clock(shown), rc(20, 60, W - 20, 300), 200, MUTE);
        text(tr(L"run.paused"), rc(0, 320, W, 400), 48, FG, SEMI, 1);
        float w = 340, l = (W - 3 * w - 48) / 2;
        button(B_RESUME, rc(l, 460, l + w, 580), tr(L"btn.resume"), ST_ACCENT, true, 36);
        button(B_RESTART, rc(l + w + 24, 460, l + 2 * w + 24, 580), tr(L"btn.restart"), ST_NORMAL, true, 36);
        button(B_END, rc(l + 2 * w + 48, 460, l + 3 * w + 48, 580), tr(L"btn.end"), ST_NORMAL, true, 36);
    }
}

static void bigStat(D2D1_RECT_F r, const wstring& name, const wstring& v) {
    fill(r, PANEL, 14);
    label(name, rc(r.left + 28, r.top + 16, r.right - 28, r.top + 50));
    digits(v, rc(r.left + 28, r.top + 60, r.right - 28, r.bottom - 20), 120, FG, 0);
}
static void drawDone() {
    float x = barButton(B_HOME, tr(L"btn.home"), W - 27, ST_ACCENT);
    x = barButton(B_RESTART, tr(L"btn.restart"), x);
    title(tr(L"done.title"), x);
    const Plan& p = g_run.plan;
    text(planName(p).empty() ? tr(kModeKey[(int)p.mode]) : planName(p), rc(41, TOP, W - 41, TOP + 60), 36, FG, SEMI);
    bigStat(rc(41, TOP + 90, 660, TOP + 340), tr(L"done.time"), clock(g_run.timer.stepStart));
    wstring n;
    if (p.mode == Mode::Amrap) n = trn(L"run.rounds", g_run.amrapRounds);
    else if (p.mode == Mode::Stopwatch && !g_run.laps.empty()) n = trn(L"done.laps", (long long)g_run.laps.size());
    else if (p.mode == Mode::Emom || p.mode == Mode::Tabata || p.mode == Mode::Custom) n = trn(L"done.rounds", (long long)p.rounds * p.sets);
    if (!n.empty()) {
        D2D1_RECT_F r = rc(700, TOP + 90, W - 41, TOP + 340);
        fill(r, PANEL, 14);
        text(n, inset(r, 28), 64, FG, SEMI, 1, 1);
    }
}

static void drawPresets() {
    float x = barButton(B_BACK, tr(L"btn.back"), W - 27);
    title(tr(L"home.presets"), x);
    const float rowH = 96, top = TOP;
    D2D1_RECT_F list = rc(27, top, W - 27, H - 20);
    g_scrollMax = std::max(0.f, g_presets.size() * (rowH + 12) - (list.bottom - list.top));
    g_scroll = std::clamp(g_scroll, 0.f, g_scrollMax);
    R->PushAxisAlignedClip(list, D2D1_ANTIALIAS_MODE_ALIASED);
    for (size_t i = 0; i < g_presets.size(); i++) {
        float y = top + i * (rowH + 12) - g_scroll;
        if (y > list.bottom || y + rowH < list.top) continue;
        D2D1_RECT_F r = rc(list.left, y, list.right, y + rowH);
        fill(r, PANEL, 14);
        hit(B_PROW + (int)i, rc(r.left, r.top, r.right - 260, r.bottom), 14);
        text(planName(g_presets[i]), rc(r.left + 28, r.top + 8, r.right - 280, r.top + 56), 32, FG, SEMI);
        text(planSummary(g_presets[i]), rc(r.left + 28, r.top + 54, r.right - 280, r.bottom - 8), 22, MUTE);
        button(B_PSTART + (int)i, rc(r.right - 240, r.top + 16, r.right - 20, r.bottom - 16), tr(L"btn.start"), ST_ACCENT);
    }
    R->PopAxisAlignedClip();
    if (g_presets.empty()) text(tr(L"presets.none"), list, 28, MUTE, REG, 1, 1);
}

static void drawSettings() {
    float x = barButton(B_BACK, tr(L"btn.back"), W - 27, ST_ACCENT);
    title(tr(L"home.settings"), x);
    float y = TOP, rh = 74, cx = 460;
    auto row = [&](const wchar_t* key) { label(tr(key), rc(41, y, cx - 20, y + rh - 12), FG, 28); };
    row(L"set.language");
    float cxx = cx;
    for (size_t i = 0; i < g_langs.size(); i++)
        cxx = chip(B_LANG + (int)i, cxx, y + 8, g_langs[i].name, g_langs[i].code == langCode(), W - 41) + 12;
    y += rh;
    row(L"set.clock");
    cxx = chip(B_H24, cx, y + 8, tr(L"set.h24"), g_set.h24, W - 41) + 12;
    chip(B_H12, cxx, y + 8, tr(L"set.h12"), !g_set.h24, W - 41);
    y += rh;
    row(L"set.digits");
    for (int i = 0; i < 6; i++) {
        D2D1_RECT_F r = rc(cx + i * 76.f, y + 6, cx + i * 76.f + 60, y + 66);
        fill(r, kDigit[i], 30);
        if (i == g_set.digit) outline(inset(r, -6), FG, 36, 3);
        hit(B_COLOR + i, r, 30);
    }
    y += rh;
    const wchar_t* vols[3] = { L"set.volbeep", L"set.volround", L"set.volbuzz" };
    int* vv[3] = { &g_set.volBeep, &g_set.volRound, &g_set.volBuzz };
    for (int k = 0; k < 3; k++, y += rh) {
        row(vols[k]);
        stepper(B_VOL + k * 2, B_VOL + k * 2 + 1, rc(cx, y + 6, cx + 300, y + 64), *vv[k] ? std::to_wstring(*vv[k]) : tr(L"setup.off"), *vv[k] > 0, *vv[k] < 10);
        if (!g_voices.empty()) {  // the tone, or the voice
            cxx = chip(B_SPOKEN + k * 2, cx + 340, y + 8, tr(L"set.tone"), !spoken((Sound)k), W - 41) + 12;
            chip(B_SPOKEN + k * 2 + 1, cxx, y + 8, tr(L"set.voice"), spoken((Sound)k), W - 41);
        }
    }
    row(L"set.speech");
    if (g_voices.empty()) {  // nothing to choose: On/Off, and why it's beeps only
        cxx = chip(B_SPEECH, cx, y + 8, tr(g_set.speech ? L"set.on" : L"set.off"), g_set.speech, W - 41) + 24;
        if (g_set.speech) text(tr(L"speech.novoice"), rc(cxx, y, W - 41, y + 72), 22, MUTE);
    } else {  // Off, or one of the voices
        cxx = chip(B_SPEECH_OFF, cx, y + 8, tr(L"set.off"), !g_set.speech, W - 41) + 12;
        for (int i = 0; i < (int)g_voices.size(); i++)
            cxx = chip(B_VOICE + i, cxx, y + 8, voiceLabel(g_voices[i].name), g_set.speech && i == g_voiceIdx, W - 41) + 12;
        y += rh;
        row(L"set.volvoice");
        stepper(B_VOL + 6, B_VOL + 7, rc(cx, y + 6, cx + 300, y + 64), std::to_wstring(g_set.volVoice), g_set.volVoice > 1, g_set.volVoice < 10);
    }
    wstring ver = tr(L"set.version", { L"" APP_VERSION });
    text(ver, rc(41, H - 56, W - 41, H - 16), 22, MUTE);
    if (g_installed) {  // a copy run from build\ doesn't update
        Update u = updateState();
        float bx = 41 + textWidth(ver, 22, REG) + 24, bw = textWidth(tr(L"set.checkupdate"), 22, SEMI) + 48;
        button(B_UPD_CHECK, rc(bx, H - 62, bx + bw, H - 10), tr(L"set.checkupdate"), ST_NORMAL, u != Update::Checking && u != Update::Downloading, 22);
        const wchar_t* k = u == Update::Checking ? L"update.checking" : u == Update::UpToDate ? L"update.latest" : u == Update::CheckFailed ? L"update.checkfail" : nullptr;
        if (k) text(tr(k), rc(bx + bw + 20, H - 56, W - 41, H - 16), 22, u == Update::CheckFailed ? RED : MUTE);
    }
}

static void drawLiftSetup() {
    bool active = g_run.kind == Running::STRENGTH;
    float x = barButton(B_BACK, tr(L"btn.back"), W - 27);
    x = barButton(B_START, tr(L"btn.start"), x, ST_ACCENT);
    title(tr(L"mode.strength"), x);
    label(tr(L"lift.profile"), rc(41, TOP, 660, TOP + 30));
    if (active) text(g_run.session.profile, kProfileBox, 34, FG, SEMI);
    else {
        editBox(kProfileBox, g_liftProfile);
        float cx = 41, cy = TOP + 110;
        for (size_t i = 0; i < g_profiles.size() && cy < TOP + 200; i++) {
            float w = textWidth(g_profiles[i], 24, SEMI) + 40;
            if (cx + w > 660 && cx > 41) { cx = 41; cy += 66; }
            if (cy >= TOP + 200) break;
            cx = chip(B_PROF + (int)i, cx, cy, g_profiles[i], g_profiles[i] == trimmed(g_liftProfile), 660) + 12;
        }
    }
    label(tr(L"lift.exercise"), rc(41, TOP + 216, 660, TOP + 246));
    editBox(kLiftBox, g_liftName);
    float cx = 41, cy = TOP + 326;
    for (size_t i = 0; i < g_recent.size(); i++) {
        float w = textWidth(g_recent[i], 24, SEMI) + 40;
        if (cx + w > 660 && cx > 41) { cx = 41; cy += 66; }
        if (cy > TOP + 400) break;
        cx = chip(B_RECENT + (int)i, cx, cy, g_recent[i], g_recent[i] == trimmed(g_liftName), 660) + 12;
    }
    fieldRow(F_LSETS, rc(720, TOP + 20, W - 41, TOP + 104));
    fieldRow(F_LREST, rc(720, TOP + 112, W - 41, TOP + 196));
    if (active) {  // what's done so far this session
        float y = TOP + 230;
        label(tr(L"lift.sofar"), rc(720, y, W - 41, y + 30));
        for (int i = 0; i < (int)g_run.session.lifts.size() && i < 6; i++)
            text(g_run.session.lifts[i].name + L" · " + trn(L"lift.sets", g_run.session.setsDone(i)), rc(720, y + 40 + i * 44.f, W - 41, y + 80 + i * 44.f), 26, FG);
    } else para(modeHint(kModes), rc(720, TOP + 230, W - 41, H - 80), 24, MUTE);
    if (!g_note.empty()) text(g_note, rc(41, H - 70, W - 41, H - 24), 24, WARM, SEMI);
}

static wstring setText(const SetLog& s) {
    wstring r = s.reps ? std::to_wstring(s.reps) : L"–";
    return s.kg > 0 ? tr(L"lift.setval", { r, kgText(s.kg) }) : tr(L"lift.repsonly", { r });
}
static void drawLift() {
    long long now = nowMs();
    Session& se = g_run.session;
    const Lift& l = se.lifts.back();
    int done = se.setsDone(se.curLift());
    float x = barButton(B_END_SESSION, tr(L"lift.end"), W - 27);
    title(se.profile + L" · " + l.name, x);
    D2D1_RECT_F main = rc(27, TOP, 900, 620);
    if (se.liftDone()) {
        text(tr(L"lift.complete", { l.name }), rc(main.left + 20, main.top + 40, main.right, main.top + 120), 52, GREEN, SEMI);
        text(trn(L"lift.sets", done), rc(main.left + 20, main.top + 130, main.right, main.top + 190), 36, FG);
        text(g_liftSaved ? tr(L"lift.saved", { se.profile }) : tr(L"lift.saveerr"), rc(main.left + 20, main.top + 200, main.right, main.top + 250), 26, g_liftSaved ? MUTE : RED);
        button(B_NEXT_LIFT, rc(27, 640, 680, H - 20), tr(L"lift.next"), ST_ACCENT, true, 36);
        button(B_FINISH, rc(700, 640, W - 27, H - 20), tr(L"lift.finish"), ST_NORMAL, true, 36);
        return;
    }
    const Timer& t = g_run.timer;
    wstring setOf = tr(L"lift.setof", { std::to_wstring(done + 1), std::to_wstring(l.sets) });
    if (se.resting && t.cur()) {
        fill(rc(main.left, main.top, main.left + 16, main.bottom), REST, 8);
        text(tr(L"phase.rest"), rc(main.left + 40, main.top, main.right, main.top + 70), 48, REST, BOLD);
        digits(clock(t.left(now) + 999), rc(main.left + 40, main.top + 70, main.right, main.top + 400), 330, kDigit[g_set.digit], 0);
        double f = std::clamp(t.inStep(now) / (t.cur()->secs * 1000.0), 0.0, 1.0);
        fill(rc(main.left + 40, main.top + 420, main.right - 20, main.top + 436), LINE, 8);
        fill(rc(main.left + 40, main.top + 420, main.left + 40 + (float)f * (main.right - 60 - main.left), main.top + 436), REST, 8);
        text(tr(L"run.next", { setOf, L"" }), rc(main.left + 40, main.top + 450, main.right, main.top + 500), 34, MUTE, SEMI);
        button(B_REST_SKIP, rc(27, 640, 680, H - 20), tr(L"lift.skiprest"), ST_NORMAL, true, 36);
        button(B_REST_ADD, rc(700, 640, W - 27, H - 20), tr(L"lift.addrest"), ST_NORMAL, true, 36);
    } else {
        fill(rc(main.left, main.top, main.left + 16, main.bottom), WORK, 8);
        text(tr(L"lift.setnow", { std::to_wstring(done + 1) }), rc(main.left + 40, main.top + 20, main.right, main.top + 300), 200, WORK, BOLD, 0, 1);
        text(tr(L"lift.of", { std::to_wstring(l.sets) }), rc(main.left + 40, main.top + 300, main.right, main.top + 370), 44, FG, SEMI);
        float y = main.top + 400;
        for (int i = 0, k = 0; i < (int)se.log.size(); i++)
            if (se.log[i].lift == se.curLift()) {
                text(tr(L"lift.prev", { std::to_wstring(++k), setText(se.log[i]) }), rc(main.left + 40, y, main.right, y + 40), 26, MUTE);
                y += 40;
            }
        button(B_SETDONE, rc(27, 640, W - 27, H - 20), tr(L"lift.setdone"), ST_GO, true, 48);
    }
    // this set's reps and weight
    D2D1_RECT_F p = rc(930, TOP, W - 27, 620);
    fill(p, PANEL, 14);
    label(tr(L"lift.reps"), rc(p.left + 28, p.top + 20, p.right - 28, p.top + 56));
    stepper(B_REPS_DEC, B_REPS_INC, rc(p.left + 28, p.top + 66, p.right - 28, p.top + 186), se.reps ? std::to_wstring(se.reps) : L"–", se.reps > 0, se.reps < 999, 64);
    label(tr(L"lift.weight"), rc(p.left + 28, p.top + 236, p.right - 28, p.top + 272));
    stepper(B_KG_DEC, B_KG_INC, rc(p.left + 28, p.top + 282, p.right - 28, p.top + 402), se.kg > 0 ? kgText(se.kg) : L"–", se.kg > 0, se.kg < 999, 56);
}

static void drawLiftSummary() {
    float x = barButton(B_HOME, tr(L"btn.home"), W - 27, ST_ACCENT);
    const Session& se = g_run.session;
    title(tr(L"lift.summary", { se.profile }), x);
    float y = TOP + 10;
    for (int i = 0; i < (int)se.lifts.size() && y < H - 120; i++) {
        int n = se.setsDone(i);
        if (!n) continue;
        wstring sets;
        for (auto& s : se.log) if (s.lift == i) sets += (sets.empty() ? L"" : L"   ") + setText(s);
        D2D1_RECT_F r = rc(41, y, W - 41, y + 100);
        fill(r, PANEL, 14);
        text(se.lifts[i].name, rc(r.left + 28, r.top + 8, r.left + 560, r.top + 56), 32, FG, SEMI);
        text(trn(L"lift.sets", n), rc(r.left + 28, r.top + 54, r.left + 560, r.bottom - 8), 24, MUTE);
        text(sets, rc(r.left + 580, r.top, r.right - 28, r.bottom), 26, FG);
        y += 112;
    }
    text(g_liftSaved ? tr(L"lift.saved", { se.profile }) : tr(L"lift.saveerr"), rc(41, H - 70, W - 41, H - 24), 24, g_liftSaved ? MUTE : RED);
}

static void layout(float w, float h) {
    // shortcut: non-16:9 screens get plain bars; add a second layout if a 4:3 screen ever matters
    g_scale = std::min(w / W, h / H);
    g_ox = (w - W * g_scale) / 2;
    g_oy = (h - H * g_scale) / 2;
}
static void draw(float w, float h) {
    g_hits.clear();
    R->SetTransform(D2D1::Matrix3x2F::Identity());
    R->Clear(D2D1::ColorF(BG));
    layout(w, h);
    R->SetTransform(D2D1::Matrix3x2F::Scale(g_scale, g_scale) * D2D1::Matrix3x2F::Translation(g_ox, g_oy));
    switch (g_screen) {
    case HOME: drawHome(); break;
    case SETUP: drawSetup(); break;
    case RUN: drawRun(); break;
    case DONE: drawDone(); break;
    case PRESETS: drawPresets(); break;
    case SETTINGS: drawSettings(); break;
    case LIFT_SETUP: drawLiftSetup(); break;
    case LIFT: drawLift(); break;
    case LIFT_SUMMARY: drawLiftSummary(); break;
    }
    if (g_dialog == D_EXIT) dialog(tr(L"dlg.exit"), tr(L"dlg.exitbody"), B_EXIT_YES, tr(L"btn.exit"), ST_DANGER);
    if (g_dialog == D_DELETE) dialog(tr(L"dlg.delete", { planName(g_plan) }), tr(L"dlg.deletebody"), B_DEL_YES, tr(L"btn.delete"), ST_DANGER);
    if (g_dialog == D_END_SESSION) dialog(tr(L"dlg.endsession"), tr(L"dlg.endsessionbody"), B_END_YES, tr(L"lift.end"), ST_ACCENT);
    // An update is only offered on the home and settings screens, so it never interrupts a workout.
    Update u = (g_screen == HOME || g_screen == SETTINGS) && g_dialog == D_NONE ? updateState() : Update::None;
    if (u == Update::Available && !g_updateIgnored)
        dialog(tr(L"update.title"), tr(L"update.body", { updateVersion(), L"" APP_VERSION }), B_UPD_YES, tr(L"update.install"), ST_ACCENT, B_UPD_NO, tr(L"update.ignore"));
    else if (u == Update::Failed && !g_updateIgnored)
        dialog(tr(L"update.failed"), tr(updateError().c_str()), B_UPD_YES, tr(L"update.retry"), ST_ACCENT, B_UPD_NO, tr(L"update.ignore"));
    else if (u == Update::Downloading || u == Update::Installing)
        dialog(tr(L"update.busy", { updateVersion() }), tr(L"update.busybody"), B_NONE, L"", 0, B_NONE);
}

// ---- timer control
static void stepChanged() {
    long long now = nowMs();
    const Step* s = g_run.timer.cur();
    g_lastSec = -1;
    g_half = s && s->secs && g_run.timer.inStep(now) >= s->secs * 500LL;
}
// Says the new step's name, and "last round" when the last round starts.
static void announce() {
    const Timer& t = g_run.timer;
    const Step* s = t.cur();
    if (!s) return;
    say(stepName(*s));
    if (s->rounds > 1 && s->round == s->rounds && (t.idx == 0 || t.steps[t.idx - 1].round != s->round)) say(tr(L"cue.lastround"), false);
}
static void startWorkout(const Plan& p) {
    g_run = Running();
    g_run.kind = Running::WORKOUT;
    g_run.plan = p;
    g_run.timer.start(expand(p), nowMs());
    stepChanged();
    announce();
    saveRun();
    setScreen(RUN);
}
static void startRest(int secs) {  // a strength rest
    Plan p = defaultPlan(Mode::Rest);
    p.work = secs;
    g_run.plan = p;
    g_run.timer.start(expand(p), nowMs());
    g_run.session.resting = true;
    stepChanged();
}
static void restEnded() {
    g_run.session.resting = false;
    Session& se = g_run.session;
    say(tr(L"cue.startset", { std::to_wstring(se.setsDone(se.curLift()) + 1) }));
}
// After the timer moved to a new step (by itself or Skip).
static void advanced() {
    stepChanged();
    if (g_run.kind == Running::STRENGTH) {
        play(S_ROUND);
        restEnded();
    } else if (g_run.timer.done()) {
        play(S_BUZZ);
        say(tr(L"cue.done"));
        clearRunning();
        if (g_run.plan.mode == Mode::Rest) { g_run.kind = Running::NONE; openSetup(defaultPlan(Mode::Rest), -1); }
        else setScreen(DONE);
        return;
    } else {
        play(S_ROUND);
        announce();
    }
    saveRun();
}
static void timerTick() {
    long long now = nowMs();
    Timer& t = g_run.timer;
    bool timing = (g_screen == RUN) || (g_screen == LIFT && g_run.session.resting);
    if (!timing || t.done() || t.paused()) return;
    if (t.update(now)) { advanced(); return; }
    const Step* s = t.cur();
    if (!s->secs) return;
    int sec = (int)((t.left(now) + 999) / 1000);
    if (sec != g_lastSec) {
        if (sec >= 1 && sec <= 3) { if (spoken(S_BEEP)) say(std::to_wstring(sec)); else play(S_BEEP); }
        g_lastSec = sec;
    }
    if (!g_half && s->kind == Kind::Work && s->secs >= 30 && t.inStep(now) >= s->secs * 500LL) {
        g_half = true;
        say(tr(L"cue.halfway"));
    }
}
static void keepAwake(bool on) { SetThreadExecutionState(ES_CONTINUOUS | (on ? ES_DISPLAY_REQUIRED | ES_SYSTEM_REQUIRED : 0)); }

// ---- screen changes
static void setScreen(Screen s) {
    dropEdits();
    g_screen = s;
    g_dialog = D_NONE;
    g_note.clear();
    g_selStep = -1;
    g_scroll = 0;
    if (s == SETUP && g_plan.mode != Mode::Rest) addEdit(E_PLAN, kPlanBox, planName(g_plan), 40);
    if (s == PRESETS) g_presets = loadPresets();
    if (s == LIFT_SETUP) {
        g_profiles = listProfiles();
        if (g_run.kind == Running::STRENGTH) g_liftProfile = g_run.session.profile;
        else addEdit(E_PROFILE, kProfileBox, g_liftProfile, 24);
        g_recent = recentLifts(trimmed(g_liftProfile), 8);
        g_liftName.clear();
        addEdit(E_LIFT, kLiftBox, g_liftName, 40);
    }
}
static void openSetup(const Plan& p, int presetIdx) {
    g_plan = p;
    g_presetIdx = presetIdx;
    setScreen(SETUP);
}
static void selectStep(int i) {
    dropEdit(E_STEP);
    g_selStep = i;
    if (i >= 0) addEdit(E_STEP, stepNameBox(i), g_plan.custom[i].name, 24);
}
static void savePreset() {
    if (trimmed(planName(g_plan)).empty()) { g_note = tr(L"setup.needname"); return; }
    g_presets = loadPresets();
    if (g_presetIdx >= 0 && g_presetIdx < (int)g_presets.size()) g_presets[g_presetIdx] = g_plan;
    else { g_presets.push_back(g_plan); g_presetIdx = (int)g_presets.size() - 1; }
    g_note = savePresets(g_presets) ? tr(L"setup.saved") : tr(L"setup.saveerr");
}
static void startLift() {
    wstring prof = trimmed(g_liftProfile), name = trimmed(g_liftName);
    if (!validProfile(prof)) { g_note = tr(L"lift.badprofile"); return; }
    if (name.empty()) { g_note = tr(L"lift.needexercise"); return; }
    if (g_run.kind != Running::STRENGTH) {
        if (!addProfile(prof)) { g_note = tr(L"lift.saveerr"); return; }
        g_run = Running();
        g_run.kind = Running::STRENGTH;
        g_run.session.profile = prof;
        g_run.session.startWall = wallMs();
    }
    g_run.session.lifts.push_back({ name, g_liftSets, g_liftRest });
    g_run.session.resting = false;
    g_run.timer = Timer();
    saveRun();
    setScreen(LIFT);
}
// Saves the current lift's sets (when it's done, or the session ends part way).
static void saveCurLift() {
    Session& se = g_run.session;
    std::vector<SetLog> sets;
    for (auto& s : se.log) if (s.lift == se.curLift()) sets.push_back(s);
    if (!sets.empty()) g_liftSaved = saveLift(se.profile, se.startWall, se.lifts.back(), sets) && g_liftSaved;
}
static void setDone() {
    Session& se = g_run.session;
    se.log.push_back({ se.curLift(), se.reps, se.kg });
    if (se.liftDone()) { saveCurLift(); se.resting = false; }
    else if (se.lifts.back().rest > 0) startRest(se.lifts.back().rest);
    saveRun();
}
static void endSession() {
    if (!g_run.session.liftDone()) saveCurLift();
    g_run.session.resting = false;
    clearRunning();
    setScreen(LIFT_SUMMARY);
    g_run.kind = Running::NONE;
}
static void applyLanguage() {
    wstring code = g_set.lang.empty() ? langMatch(g_langs, [] { wchar_t b[LOCALE_NAME_MAX_LENGTH] = L"en"; GetUserDefaultLocaleName(b, LOCALE_NAME_MAX_LENGTH); return wstring(b); }()) : g_set.lang;
    langLoad(g_langDir, code, dataDir() + L"\\log.txt");
    g_fmts.clear();
    pickVoice();
    placeEdits();
    if (g_hwnd) SetWindowTextW(g_hwnd, tr(L"app.name").c_str());
}

static void onButton(int id) {
    long long now = nowMs();
    Timer& t = g_run.timer;
    if (id >= B_PSTART) { if (id - B_PSTART < (int)g_presets.size()) startWorkout(g_presets[id - B_PSTART]); return; }
    if (id >= B_PROW) { if (id - B_PROW < (int)g_presets.size()) openSetup(g_presets[id - B_PROW], id - B_PROW); return; }
    if (id >= B_RECENT) { if (id - B_RECENT < (int)g_recent.size()) setEditText(E_LIFT, g_recent[id - B_RECENT]); return; }
    if (id >= B_PROF) { if (id - B_PROF < (int)g_profiles.size()) setEditText(E_PROFILE, g_profiles[id - B_PROF]); return; }
    if (id >= B_SKIND && id < B_PROF) {
        int k = (id - B_SKIND) % 20, op = (id - B_SKIND) / 20;
        auto& steps = g_plan.custom;
        if (k >= (int)steps.size()) return;
        if (op == 0) steps[k].kind = steps[k].kind == Kind::Work ? Kind::Rest : Kind::Work;
        else if (op == 1) selectStep(k);
        else if (op == 2 || op == 3) steps[k].secs = std::clamp(steps[k].secs + (op == 3 ? timeStep(steps[k].secs, true) : -timeStep(steps[k].secs, false)), 5, 99 * 60);
        else { selectStep(-1); steps.erase(steps.begin() + k); }
        return;
    }
    if (id >= B_VOICE) {  // choose a voice, turn cues on, and let it speak
        int i = id - B_VOICE;
        if (i >= (int)g_voices.size()) return;
        g_set.speech = true;
        g_set.voice[langCode()] = g_voices[i].name;
        saveSettings(g_set);
        useVoice(i);
        say(tr(L"cue.startset", { L"2" }));
        return;
    }
    if (id >= B_QUICK) { static const int q[4] = { 30, 60, 90, 120 }; Plan p = g_plan; p.work = q[id - B_QUICK]; startWorkout(p); return; }
    if (id >= B_SPOKEN) {  // tone or voice, and hear it
        int k = (id - B_SPOKEN) / 2;
        bool voice = (id - B_SPOKEN) % 2;
        g_set.spoken[k] = voice;
        if (voice) g_set.speech = true;
        saveSettings(g_set);
        static const wchar_t* sample[3] = { nullptr, L"phase.work", L"cue.done" };
        if (voice) say(k == 0 ? L"3" : tr(sample[k]));
        else play((Sound)k);
        return;
    }
    if (id >= B_VOL) {
        int k = (id - B_VOL) / 2, d = (id - B_VOL) % 2 ? 1 : -1;
        if (k == 3) {  // voice: 1-10, and hear it
            g_set.volVoice = std::clamp(g_set.volVoice + d, 1, 10);
            saveSettings(g_set);
            say(tr(L"cue.startset", { L"2" }));
            return;
        }
        int* v = k == 0 ? &g_set.volBeep : k == 1 ? &g_set.volRound : &g_set.volBuzz;
        *v = std::clamp(*v + d, 0, 10);
        saveSettings(g_set);
        makeSounds();
        play((Sound)k);  // hear the new level
        return;
    }
    if (id >= B_COLOR) { g_set.digit = id - B_COLOR; saveSettings(g_set); return; }
    if (id >= B_LANG) { g_set.lang = g_langs[id - B_LANG].code; saveSettings(g_set); applyLanguage(); return; }
    if (id >= B_FIELD) {
        Field f = (Field)((id - B_FIELD) / 2);
        bool up = (id - B_FIELD) % 2;
        int lo, hi, &v = fieldRef(f);
        fieldRange(f, &lo, &hi);
        v = std::clamp(v + (isTime(f) ? (up ? timeStep(v, true) : -timeStep(v, false)) : (up ? 1 : -1)), lo, hi);
        return;
    }
    if (id >= B_MODE) {
        int m = id - B_MODE;
        if (m == kModes) setScreen(LIFT_SETUP);
        else openSetup(defaultPlan((Mode)m), -1);
        return;
    }
    Session& se = g_run.session;
    switch (id) {
    case B_EXIT: g_dialog = D_EXIT; dropEdits(); return;
    case B_NO: g_dialog = D_NONE; return;
    case B_UPD_YES: updateInstall(); return;
    case B_UPD_NO: g_updateIgnored = true; return;
    case B_UPD_CHECK: g_updateIgnored = false; updateCheck(g_exeDir, false); return;
    case B_EXIT_YES: PostQuitMessage(0); return;
    case B_SETTINGS: setScreen(SETTINGS); return;
    case B_PRESETS: setScreen(PRESETS); return;
    case B_BACK:
        if (g_screen == SETUP && g_presetIdx >= 0) setScreen(PRESETS);
        else if (g_screen == LIFT_SETUP && g_run.kind == Running::STRENGTH) setScreen(LIFT);
        else setScreen(HOME);
        return;
    case B_HOME: g_run.kind = Running::NONE; setScreen(HOME); return;
    case B_START: if (g_screen == LIFT_SETUP) startLift(); else startWorkout(g_plan); return;
    case B_SAVE: savePreset(); return;
    case B_DELETE: g_dialog = D_DELETE; dropEdits(); return;
    case B_DEL_YES:
        g_presets = loadPresets();
        if (g_presetIdx >= 0 && g_presetIdx < (int)g_presets.size()) g_presets.erase(g_presets.begin() + g_presetIdx);
        savePresets(g_presets);
        setScreen(PRESETS);
        return;
    case B_ADD_WORK: case B_ADD_REST:
        if (g_plan.custom.size() < kMaxCustomSteps) g_plan.custom.push_back({ id == B_ADD_REST ? Kind::Rest : Kind::Work, id == B_ADD_REST ? 20 : 40 });
        return;
    case B_PAUSE: t.pause(now); saveRun(); return;
    case B_RESUME: t.resume(now); stepChanged(); saveRun(); return;
    case B_SKIP: t.skip(now); advanced(); return;
    case B_RESTART: startWorkout(g_run.plan); return;
    case B_END:
        g_run.kind = Running::NONE;
        clearRunning();
        if (g_run.plan.mode == Mode::Rest) openSetup(defaultPlan(Mode::Rest), -1); else setScreen(HOME);
        return;
    case B_ROUND: g_run.amrapRounds++; saveRun(); return;
    case B_LAP: g_run.laps.push_back(t.inStep(now)); saveRun(); return;
    case B_H24: case B_H12: g_set.h24 = id == B_H24; saveSettings(g_set); return;
    case B_SPEECH: g_set.speech = !g_set.speech; saveSettings(g_set); return;
    case B_SPEECH_OFF: g_set.speech = false; saveSettings(g_set); return;
    case B_SETDONE: setDone(); return;
    case B_REST_SKIP: t.skip(now); advanced(); return;
    case B_REST_ADD: if (auto* s = t.cur()) { t.steps[t.idx].secs = s->secs + 30; g_run.plan.work = t.steps[t.idx].secs; stepChanged(); saveRun(); } return;
    case B_REPS_DEC: case B_REPS_INC: se.reps = std::clamp(se.reps + (id == B_REPS_INC ? 1 : -1), 0, 999); saveRun(); return;
    case B_KG_DEC: case B_KG_INC: se.kg = std::clamp(se.kg + (id == B_KG_INC ? 2.5 : -2.5), 0.0, 999.0); saveRun(); return;
    case B_NEXT_LIFT: g_liftSets = se.lifts.back().sets; g_liftRest = se.lifts.back().rest; setScreen(LIFT_SETUP); return;
    case B_FINISH: endSession(); return;
    case B_END_SESSION: g_dialog = D_END_SESSION; return;
    case B_END_YES: endSession(); return;
    }
}
static void onEditChange(int id, const wstring& s) {
    if (id == E_PLAN && s != planName(g_plan)) { g_plan.name = s; g_plan.key.clear(); }
    else if (id == E_STEP && g_selStep >= 0 && g_selStep < (int)g_plan.custom.size()) g_plan.custom[g_selStep].name = s;
    else if (id == E_PROFILE) { g_liftProfile = s; g_recent = recentLifts(trimmed(s), 8); }
    else if (id == E_LIFT) g_liftName = s;
}

// ---- window
static void makeBrushes(ID2D1RenderTarget* rt) {
    R = rt;
    rt->CreateSolidColorBrush(D2D1::ColorF(FG), g_br.ReleaseAndGetAddressOf());
}
static void paint(HWND hwnd) {
    RECT c;
    GetClientRect(hwnd, &c);
    if (!g_hwndRt) {
        g_d2d->CreateHwndRenderTarget(D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT, D2D1::PixelFormat(), 96, 96),
                                      D2D1::HwndRenderTargetProperties(hwnd, D2D1::SizeU(c.right, c.bottom)), &g_hwndRt);
        makeBrushes(g_hwndRt.Get());
    }
    R = g_hwndRt.Get();
    R->BeginDraw();
    draw((float)c.right, (float)c.bottom);
    if (R->EndDraw() == D2DERR_RECREATE_TARGET) g_hwndRt.Reset();
}
static LRESULT CALLBACK wndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    static int ticks;
    switch (msg) {
    case WM_PAINT: paint(hwnd); ValidateRect(hwnd, nullptr); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_SIZE:
        if (g_hwndRt) g_hwndRt->Resize(D2D1::SizeU(LOWORD(lp), HIWORD(lp)));
        layout(LOWORD(lp), HIWORD(lp));
        placeEdits();
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    case WM_ACTIVATE: keepAwake(LOWORD(wp) != WA_INACTIVE); return 0;  // the screen stays on while the app is in front
    case WM_TIMER: {
        if (wp == T_REFOCUS) {
            KillTimer(hwnd, T_REFOCUS);
            if (GetForegroundWindow() != hwnd && IsWindow(g_typing)) { SetForegroundWindow(hwnd); SetFocus(g_typing); }
            return 0;
        }
        timerTick();
        speechTick();
        bool live = g_screen == RUN || (g_screen == LIFT && g_run.session.resting);
        if (live || ++ticks % 10 == 0) InvalidateRect(hwnd, nullptr, FALSE);  // the clock screens only change once a second
        if (updateState() == Update::Installing) PostQuitMessage(0);  // install.cmd /update is waiting for us to go
        return 0;
    }
    case WM_POINTERDOWN:
    case WM_POINTERUPDATE:
    case WM_POINTERUP: {
        if (!IS_POINTER_PRIMARY_WPARAM(wp)) return 0;
        POINT p = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        ScreenToClient(hwnd, &p);
        float x = (p.x - g_ox) / g_scale, y = (p.y - g_oy) / g_scale;
        if (msg == WM_POINTERUPDATE) {  // drag to scroll the presets list; a drag is never a tap
            if (!g_dragging) return 0;
            if (std::fabs(y - g_dragY) > 12) g_pressed = B_NONE;
            if (g_pressed == B_NONE) g_scroll = std::clamp(g_dragScroll - (y - g_dragY), 0.f, g_scrollMax);
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        int id = B_NONE;
        for (auto& h : g_hits)
            if (x >= h.r.left && x <= h.r.right && y >= h.r.top && y <= h.r.bottom) id = h.id;
        if (msg == WM_POINTERDOWN) {
            g_pressed = id;
            g_dragging = g_screen == PRESETS && g_dialog == D_NONE;
            g_dragY = y;
            g_dragScroll = g_scroll;
            if (!g_edits.empty()) SetFocus(hwnd);  // a tap outside the text boxes ends typing
        } else {
            int pressed = g_pressed;
            g_pressed = B_NONE;
            g_dragging = false;
            if (id != B_NONE && id == pressed) onButton(id);
        }
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    case WM_COMMAND:
        if (HIWORD(wp) == EN_SETFOCUS) { g_typing = (HWND)lp; showTouchKeyboard(); SetTimer(hwnd, T_REFOCUS, 500, nullptr); }
        if (HIWORD(wp) == EN_CHANGE) {
            wchar_t b[64] = {};
            GetWindowTextW((HWND)lp, b, 64);
            onEditChange(LOWORD(wp), b);
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    case WM_CTLCOLOREDIT: SetTextColor((HDC)wp, cref(FG)); SetBkColor((HDC)wp, cref(PANEL)); return (LRESULT)g_panelBrush;
    case 0x02CC: return 0x00010001;  // WM_TABLET_QUERYSYSTEMGESTURESTATUS: no press-and-hold right-click or flicks
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// ---- --shot: draw a screen to a PNG, for checking layouts in each language without the tablet
static int shot(const wstring& name, const wchar_t* file) {
    g_shot = true;
    g_fakeNow = 1000000;
    g_fakeWall = 13410000000000LL;
    auto at = [](double secs) { g_fakeNow = 1000000 + (long long)(secs * 1000); timerTick(); };
    auto lifting = [](int sets) {
        g_liftProfile = L"Jack";
        g_liftName = tr(L"shot.bench");
        g_liftSets = 4;
        startLift();
        g_run.session.reps = 8;
        g_run.session.kg = 60;
        for (int i = 0; i < sets; i++) { setDone(); g_run.timer.skip(nowMs()); advanced(); }
    };
    if (name == L"home") setScreen(HOME);
    else if (name == L"setup-tabata") openSetup(defaultPlan(Mode::Tabata), -1);
    else if (name == L"setup-custom") { openSetup(builtinPresets()[3], 3); g_selStep = 1; }
    else if (name == L"setup-rest") openSetup(defaultPlan(Mode::Rest), -1);
    else if (name == L"run-warmup") { startWorkout(defaultPlan(Mode::Tabata)); at(7.4); }
    else if (name == L"run-tabata") { startWorkout(defaultPlan(Mode::Tabata)); at(10 + 30 * 7 + 12.3); }
    else if (name == L"run-rest") { startWorkout(defaultPlan(Mode::Tabata)); at(10 + 30 * 2 + 24); }
    else if (name == L"run-paused") { startWorkout(defaultPlan(Mode::Emom)); at(200); g_run.timer.pause(nowMs()); }
    else if (name == L"run-amrap") { startWorkout(defaultPlan(Mode::Amrap)); at(500); g_run.amrapRounds = 6; }
    else if (name == L"run-stopwatch") {
        startWorkout(defaultPlan(Mode::Stopwatch));
        at(10 + 62.4); g_run.laps.push_back(g_run.timer.inStep(nowMs()));
        at(10 + 131); g_run.laps.push_back(g_run.timer.inStep(nowMs()));
        at(10 + 150);
    } else if (name == L"run-custom") { startWorkout(builtinPresets()[3]); at(10 + 30 + 30 + 20); }
    else if (name == L"done") { startWorkout(defaultPlan(Mode::Tabata)); at(10 + 240 + 1); }
    else if (name == L"presets") setScreen(PRESETS);
    else if (name == L"settings") { g_installed = true; setScreen(SETTINGS); }  // as installed, with Check for updates
    else if (name == L"lift-setup") { addProfile(L"Jack"); addProfile(L"Mei"); g_liftProfile = L"Jack"; setScreen(LIFT_SETUP); g_liftName = tr(L"shot.bench"); }
    else if (name == L"lift") lifting(1);
    else if (name == L"lift-rest") { lifting(1); setDone(); at(22); }
    else if (name == L"lift-done") lifting(4);
    else if (name == L"lift-summary") {
        lifting(4);
        g_liftName = tr(L"shot.squat");
        startLift();
        g_run.session.kg = 80;
        for (int i = 0; i < 3; i++) { setDone(); g_run.timer.skip(nowMs()); advanced(); }
        endSession();
    } else if (name == L"exit") { setScreen(HOME); g_dialog = D_EXIT; }
    else return 2;
    UINT w = 1366, h = 768;
    ComPtr<IWICImagingFactory> wic;
    ComPtr<IWICBitmap> bmp;
    ComPtr<ID2D1RenderTarget> rt;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic)))) return 1;
    wic->CreateBitmap(w, h, GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, &bmp);
    g_d2d->CreateWicBitmapRenderTarget(bmp.Get(), D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96, 96), &rt);
    makeBrushes(rt.Get());
    rt->BeginDraw();
    draw((float)w, (float)h);
    if (FAILED(rt->EndDraw())) return 1;
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapEncoder> enc;
    ComPtr<IWICBitmapFrameEncode> frame;
    wic->CreateStream(&stream);
    if (FAILED(stream->InitializeFromFilename(file, GENERIC_WRITE))) return 1;
    wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc);
    enc->Initialize(stream.Get(), WICBitmapEncoderNoCache);
    enc->CreateNewFrame(&frame, nullptr);
    frame->Initialize(nullptr);
    frame->WriteSource(bmp.Get(), nullptr);
    frame->Commit();
    return FAILED(enc->Commit()) ? 1 : 0;
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int) {
    SetProcessDPIAware();
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, g_d2d.GetAddressOf());
    DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), (IUnknown**)g_dw.GetAddressOf());
    g_panelBrush = CreateSolidBrush(cref(PANEL));

    wchar_t exe[MAX_PATH];
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    g_exeDir = wstring(exe).substr(0, wstring(exe).find_last_of(L'\\'));
    g_langDir = g_exeDir + L"\\lang";
    wstring data = g_exeDir + L"\\Data", forceLang;
    int argc = 0;
    wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    bool windowed = false;
    int shotArg = 0;
    for (int i = 1; i < argc; i++) {
        wstring a = argv[i];
        if (a == L"--window") windowed = true;
        else if (a == L"--data" && i + 1 < argc) data = argv[++i];
        else if (a == L"--lang" && i + 1 < argc) forceLang = argv[++i];
        else if (a == L"--shot" && i + 2 < argc) { shotArg = i; i += 2; }
    }
    g_shot = shotArg != 0;
    storeInit(data);
    loadFonts();
    g_langs = langList(g_langDir);
    g_set = loadSettings();
    g_set.digit = std::clamp(g_set.digit, 0, 5);
    if (!forceLang.empty()) g_set.lang = forceLang;
    applyLanguage();
    if (shotArg) return shot(argv[shotArg + 1], argv[shotArg + 2]);
    if (langCode().empty() || tr(L"app.name") == L"app.name") {
        MessageBoxW(nullptr, L"lang\\en.txt is missing next to the exe.", L"GymClock", MB_ICONERROR);
        return 1;
    }
    makeSounds();
    g_installed = updateCheck(g_exeDir);  // only an installed copy checks; silent without Wi-Fi

    // One copy only: bring the first one forward.
    CreateMutexW(nullptr, TRUE, L"GymClock.single");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        if (HWND other = FindWindowW(L"GymClock", nullptr)) { ShowWindow(other, SW_RESTORE); SetForegroundWindow(other); }
        return 0;
    }
    WNDCLASSW wc = {};
    wc.lpfnWndProc = wndProc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.lpszClassName = L"GymClock";
    RegisterClassW(&wc);
    RECT r = { 0, 0, 1366, 768 };
    DWORD style = WS_OVERLAPPEDWINDOW | WS_VISIBLE | WS_CLIPCHILDREN;
    if (windowed) AdjustWindowRect(&r, style, FALSE);
    else { style = WS_POPUP | WS_VISIBLE | WS_CLIPCHILDREN; r = { 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN) }; }
    g_hwnd = CreateWindowExW(0, wc.lpszClassName, tr(L"app.name").c_str(), style, windowed ? CW_USEDEFAULT : 0, windowed ? CW_USEDEFAULT : 0,
                             r.right - r.left, r.bottom - r.top, nullptr, nullptr, inst, nullptr);
    EnableMouseInPointer(TRUE);
    keepAwake(true);

    // A workout that was running when the app stopped carries on where the clock says it should be.
    if (loadRunning(g_run, nowMs(), wallMs())) {
        if (g_run.kind == Running::WORKOUT) {
            stepChanged();
            if (g_run.timer.done()) { clearRunning(); setScreen(g_run.plan.mode == Mode::Rest ? HOME : DONE); }
            else setScreen(RUN);
        } else {
            if (g_run.session.resting && g_run.timer.done()) g_run.session.resting = false;
            stepChanged();
            setScreen(LIFT);
        }
    }
    SetTimer(g_hwnd, T_TICK, 100, nullptr);
    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0)) { TranslateMessage(&m); DispatchMessageW(&m); }
    return 0;
}

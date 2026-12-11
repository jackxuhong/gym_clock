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
enum Screen { HOME, SETUP, RUN, DONE, PRESETS, SETTINGS, LIFT_SETUP, LIFT, LIFT_SUMMARY, HISTORY, ENTRY, PROGRESS, PROFILES,
             EXERCISES, EX_EDIT, EQUIPMENT };
enum Btn { B_NONE, B_EXIT, B_EXIT_YES, B_NO, B_SETTINGS, B_PRESETS, B_BACK, B_HOME, B_START, B_SAVE, B_DELETE, B_DEL_YES,
           B_PAUSE, B_RESUME, B_SKIP, B_RESTART, B_END, B_LAP, B_ROUND, B_H24, B_H12, B_KG, B_LB, B_SPEECH, B_SPEECH_OFF, B_ADD_WORK, B_ADD_REST,
           B_SETDONE, B_REST_SKIP, B_REST_ADD, B_NEXT_LIFT, B_FINISH, B_ONE_MORE, B_END_SESSION, B_END_YES, B_UPD_YES, B_UPD_NO, B_UPD_CHECK,
           B_REPS_DEC, B_REPS_INC, B_KG_DEC, B_KG_INC, B_HISTORY, B_PROFILE, B_PROFILES, B_PROGRESS, B_ADD_PROF, B_REN_SAVE,
           B_REN_CANCEL, B_DEL_ENTRY, B_DEL_ENTRY_YES, B_DEL_PROF_YES, B_EXERCISES, B_EQUIPMENT,
           B_PICK_UP, B_PICK_ADD, B_EX_SAVE, B_SECS_DEC, B_SECS_INC, B_DEL_EX_YES,
           B_MODE = 100,   // + Mode; + kModes is Strength
           B_FIELD = 200,  // + field * 2 (+1 for up)
           B_LANG = 300, B_COLOR = 340, B_VOL = 360, B_SPOKEN = 370, B_QUICK = 380, B_VOICE = 390,
           B_SKIND = 400, B_SNAME = 420, B_SDEC = 440, B_SINC = 460, B_SDEL = 480,  // + custom step
           B_PROF = 500, B_RECENT = 600, B_EX = 700, B_PREN = 800, B_PDEL = 900,
           B_PROW = 1000, B_PSTART = 3000,  // + preset
           B_PART = 4000, B_PICKEX = 4100, B_EXROW = 4300, B_EXDEL = 4500,  // + body part; + exercise in the list shown
           B_EQUIP = 4700, B_EXKIND = 4720, B_EXPART = 4740,  // + equipment, kind, body part
           B_HROW = 5000 };                 // + history entry
enum Field { F_WARMUP, F_WORK, F_REST, F_ROUNDS, F_SETS, F_SETREST, F_LSETS, F_LREST };
enum Dialog { D_NONE, D_EXIT, D_DELETE, D_END_SESSION, D_PROFILE, D_DEL_ENTRY, D_DEL_PROFILE, D_DEL_EX };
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
// Scrolling lists: each registers its area as it's drawn (beginScroll), and keeps its offset until the screen changes.
enum { SC_LIST = 1, SC_TOP, SC_PROFILES, SC_PICK, SC_SOFAR };  // scrolling areas; ids only need to differ on a screen
struct ScrollArea { int id; D2D1_RECT_F r; float max; };
static std::vector<ScrollArea> g_areas;   // drawn this frame
static std::map<int, float> g_offs;        // offset by area id
static int g_dragArea = -1;                // the area a press began in, or -1
static float g_dragY, g_dragOff;
static const D2D1_RECT_F* g_clip;          // the area being drawn: taps only land in it

static std::vector<Exercise> g_exList;  // every exercise: the built-ins, then your own
static wstring g_liftEx;                 // the one picked on Strength's setup (an id), or none
static int g_liftSets = 4, g_liftRest = 60;  // its sets and rest
static int g_pickLevel, g_pickPart;      // picking: 0 recent ones and body parts; 1 g_pickPart's exercises
static std::vector<int> g_shownEx;       // exercises listed on screen, as indexes into g_exList
static int g_manPart;                    // the Exercises screen's body part
static Exercise g_exEdit;                // the exercise being added or edited
static Screen g_exFrom = EXERCISES;      // where it goes back to
static std::vector<wstring> g_profiles, g_recent;  // g_recent: exercise ids, newest first
static bool g_saved = true;   // the last workout or set reached the history
static std::vector<Entry> g_hist;  // the profile's history, newest first
static int g_entry;           // the one being looked at
static std::vector<wstring> g_exercises;  // with progress to show
static int g_exercise;
static std::vector<wstring> g_newNames, g_renameNames;  // typed, one per g_langs
static std::map<wstring, Names> g_profNames;              // profile id -> its name in each language
static int g_renameIdx = -1, g_delIdx = -1;  // into g_profiles
static Screen g_profilesFrom = SETTINGS;    // where Back goes from Profiles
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
static wstring numText(double v) { wchar_t b[16]; swprintf(b, 16, L"%g", v); return b; }
static wstring kgText(double kg) { return numText(shownWeight(kg, g_set.lb)); }  // in the unit chosen in Settings
// A string with a weight unit in it: its `.lb` version when weights are in lb.
static wstring wtr(const wchar_t* key, std::initializer_list<wstring> args = {}) {
    return tr((wstring(key) + (g_set.lb ? L".lb" : L"")).c_str(), args);
}
static wstring kindName(int k) {
    return k == (int)ExKind::Weighted ? wtr(L"kind.weighted") : tr((L"kind." + wstring(kExKindId[k])).c_str());
}

static void hit(int id, D2D1_RECT_F r, float rad) {
    D2D1_RECT_F t = r;  // in a list, only the part that shows can be tapped
    if (g_clip) t = rc(std::max(r.left, g_clip->left), std::max(r.top, g_clip->top), std::min(r.right, g_clip->right), std::min(r.bottom, g_clip->bottom));
    if (t.right <= t.left || t.bottom <= t.top) return;
    g_hits.push_back({ t, id });
    if (g_pressed == id) { g_br->SetColor(D2D1::ColorF(0xFFFFFF, 0.12f)); R->FillRoundedRectangle(D2D1::RoundedRect(r, rad, rad), g_br.Get()); }
}
enum { ST_NORMAL, ST_ACCENT, ST_GHOST, ST_DANGER, ST_GO };
// A body part's icon in `box`: a little figure with that part in `hi`, the rest in `base`; Other is a dumbbell.
static void partIcon(int p, D2D1_RECT_F box, UINT32 base, UINT32 hi) {
    float u = (box.bottom - box.top) / 16, cx = (box.left + box.right) / 2, t = box.top;
    auto bar = [&](float l, float tp, float r, float b, UINT32 c, float rad) {
        R->FillRoundedRectangle(D2D1::RoundedRect(rc(cx + l * u, t + tp * u, cx + r * u, t + b * u), rad * u, rad * u), br(c));
    };
    if (p == P_OTHER) {
        bar(-4.5f, 7.3f, 4.5f, 8.7f, hi, 0.5f);
        for (int s = -1; s <= 1; s += 2) {  // a big plate and a small one each side
            bar(s * 3.8f - 0.9f, 4.5f, s * 3.8f + 0.9f, 11.5f, hi, 0.6f);
            bar(s * 2.4f - 0.6f, 5.5f, s * 2.4f + 0.6f, 10.5f, hi, 0.5f);
        }
        return;
    }
    R->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, t + 1.8f * u), 1.6f * u, 1.6f * u), br(base));
    bar(-2.6f, 4.2f, 2.6f, 9.8f, p == P_BACK ? hi : base, 1);
    for (int s = -1; s <= 1; s += 2) {
        bar(std::min(s * 3.2f, s * 4.4f), 4.4f, std::max(s * 3.2f, s * 4.4f), 10, p == P_ARMS ? hi : base, 0.6f);
        bar(std::min(s * 0.3f, s * 2.3f), 10.2f, std::max(s * 0.3f, s * 2.3f), 16, p == P_LEGS ? hi : base, 0.8f);
        if (p == P_SHOULDERS) R->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx + s * 3.1f * u, t + 4.9f * u), 1.3f * u, 1.3f * u), br(hi));
        if (p == P_CHEST) bar(std::min(s * 0.2f, s * 2.4f), 4.6f, std::max(s * 0.2f, s * 2.4f), 7.4f, hi, 0.8f);
        if (p == P_CORE) for (int k = 0; k < 3; k++) bar(std::min(s * 0.15f, s * 1.9f), 6.4f + k * 1.1f, std::max(s * 0.15f, s * 1.9f), 7.3f + k * 1.1f, hi, 0.25f);
    }
    if (p == P_BACK) bar(-0.25f, 4.6f, 0.25f, 9.4f, base, 0.25f);  // the spine, so it reads as a back, not a chest
}
static void button(int id, D2D1_RECT_F r, const wstring& label, int style, bool enabled = true, float size = 28, int icon = -1) {
    float a = g_alpha;
    if (!enabled) g_alpha = a * 0.35f;
    if (style == ST_GHOST) outline(r, LINE, 12, 2);
    else fill(r, style == ST_ACCENT ? ACC : style == ST_DANGER ? RED : style == ST_GO ? GREEN : LINE, 12);
    if (enabled) hit(id, r, 12);
    D2D1_RECT_F lr = r;
    if (icon >= 0) {  // a body part's icon on the left, the label beside it
        partIcon(icon, rc(r.left + 14, r.top + 8, r.left + 58, r.bottom - 8), MUTE, ACC);
        lr.left += 52;
    }
    // Shrink a label that doesn't fit rather than clip it: a translation may be longer.
    float tw = textWidth(label, size, SEMI), room = lr.right - lr.left - 24;
    if (tw > room) size *= room / tw;
    text(label, lr, size, style == ST_NORMAL || style == ST_GHOST ? FG : INK, SEMI, 1, 1);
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
    float avail = r.right - r.left - 2 * h - 12, tw = textWidth(v, size, SEMI);
    if (tw > avail) size = std::floor(size * avail / tw);  // shrink a long value to fit, not "1…"; whole sizes keep fmt's cache small
    text(v, rc(r.left + h, r.top, r.right - h, r.bottom), size, FG, SEMI, 1, 1);
}
// A list in `r`, `h` tall: clips drawing to r and returns how far it's scrolled, to subtract from each row's y.
// endScroll() ends it, with a thin bar just right of r when there's more than fits.
static float beginScroll(int id, D2D1_RECT_F r, float h) {
    float max = std::max(0.f, h - (r.bottom - r.top));
    float& off = g_offs[id];
    off = std::clamp(off, 0.f, max);
    g_areas.push_back({ id, r, max });
    g_clip = &g_areas.back().r;
    R->PushAxisAlignedClip(r, D2D1_ANTIALIAS_MODE_ALIASED);
    return off;
}
static void endScroll() {
    R->PopAxisAlignedClip();
    g_clip = nullptr;
    const ScrollArea& a = g_areas.back();
    if (a.max <= 0) return;
    float view = a.r.bottom - a.r.top, bar = std::max(48.f, view * view / (view + a.max));
    float y = a.r.top + (view - bar) * g_offs[a.id] / a.max;
    fill(rc(a.r.right + 6, y, a.r.right + 12, y + bar), MUTE, 3);
}
// A chip sized to its text at (x, y), with a body part's icon before it if `icon` isn't -1; returns its right edge.
static float chip(int id, float x, float y, const wstring& s, bool on, float maxRight, int icon = -1) {
    float w = std::min(textWidth(s, 24, SEMI) + 40 + (icon >= 0 ? 32 : 0), maxRight - x);
    D2D1_RECT_F r = rc(x, y, x + w, y + 56);
    if (on) fill(r, ACC, 28); else outline(r, LINE, 28, 2);
    hit(id, r, 28);
    D2D1_RECT_F t = inset(r, 14);
    if (icon >= 0) {
        partIcon(icon, rc(r.left + 14, r.top + 7, r.left + 42, r.bottom - 7), on ? 0x9A6A1E : MUTE, on ? INK : ACC);
        t.left += 32;
    }
    text(s, t, 24, on ? INK : FG, SEMI, 1, 1);
    return r.right;
}
static void modalShade() {
    g_areas.clear();  // the lists under it don't scroll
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
static Names namesOf(const wstring& p) {
    auto it = g_profNames.find(p);
    if (it != g_profNames.end()) return it->second;
    Names n;  // from before names per language: its id in every one
    for (auto& l : g_langs) n[l.code] = p;
    return n;
}
static wstring profileName(const wstring& p) {
    if (isGuest(p)) return tr(L"profile.guest");
    std::vector<wstring> order;
    for (auto& l : g_langs) order.push_back(l.code);
    wstring n = nameIn(namesOf(p), langCode(), order);
    return n.empty() ? p : n;
}
static wstring workoutName(const Plan& p) { return planName(p).empty() ? tr(kModeKey[(int)p.mode]) : planName(p); }
static wstring entryName(const Entry& e) { return e.strength ? tr(kModeKey[kModes]) : workoutName(e.plan); }
static const Exercise* findEx(const wstring& id) { for (auto& e : g_exList) if (e.id == id) return &e; return nullptr; }
static wstring exName(const Exercise& e) { return e.own ? e.name : tr((L"ex." + e.id).c_str()); }
static wstring exName(const wstring& id) { const Exercise* e = findEx(id); return e ? exName(*e) : id; }
static wstring liftName(const Lift& l) { const Exercise* e = l.id.empty() ? nullptr : findEx(l.id); return e ? exName(*e) : l.name; }
static bool onLists(const Exercise& e) { return !e.hidden && available(e, g_set.equipMissing); }
// Indexes into g_exList of the exercises in `part`: all of them, or only those on the lists.
static std::vector<int> exercisesIn(int part, bool all) {
    std::vector<int> v;
    for (int i = 0; i < (int)g_exList.size(); i++)
        if (g_exList[i].part == part && (all || onLists(g_exList[i]))) v.push_back(i);
    return v;
}
// Rounds or laps done, for the done screen and the history.
static wstring resultText(const Plan& p, int rounds, size_t laps) {
    if (p.mode == Mode::Amrap) return trn(L"run.rounds", rounds);
    if (p.mode == Mode::Stopwatch) return laps ? trn(L"done.laps", (long long)laps) : L"";
    if (p.mode == Mode::Emom || p.mode == Mode::Tabata || p.mode == Mode::Custom) return trn(L"done.rounds", rounds);
    return L"";
}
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
enum { E_PLAN = 1, E_STEP, E_EXNAME, E_PROFILE = 10, E_RENAME = 20 };  // E_PROFILE, E_RENAME: + language, up to 10
enum { T_TICK = 1, T_REFOCUS };  // timers
struct Edit { HWND h; int id; D2D1_RECT_F r; };
static std::vector<Edit> g_edits;
static HFONT g_editFont;
static HBRUSH g_panelBrush;
static const D2D1_RECT_F kPlanBox = { 41, TOP + 34, 640, TOP + 98 }, kProfileBox = { 41, TOP + 34, 660, TOP + 98 },
                         kSteps = { 680, TOP, W - 27, H - 24 };
static D2D1_RECT_F stepRow(int i) { return rc(kSteps.left + 16, kSteps.top + 16 + i * 64.f, kSteps.right - 16, kSteps.top + 72 + i * 64.f); }
static D2D1_RECT_F stepNameBox(int i) { D2D1_RECT_F r = stepRow(i); return rc(r.left + 132, r.top, r.left + 352, r.bottom); }
static const D2D1_RECT_F kProfileList = { 27, TOP + 130, W - 27, H - 72 };
static D2D1_RECT_F profileRow(int i) { float y = kProfileList.top + i * 76.f - g_offs[SC_PROFILES]; return rc(27, y, W - 27, y + 68); }
static D2D1_RECT_F profileNameBoxes(int i) { D2D1_RECT_F r = profileRow(i); return rc(r.left + 16, r.top + 4, r.right - 448, r.bottom - 4); }
static const D2D1_RECT_F kNewNames = { 41, TOP + 34, 1100, TOP + 98 };
static const float kLangTag = 150;  // room at a name box's right for the name of its language
// Box `i` of the boxes for a name in each language, side by side across `area`.
static D2D1_RECT_F nameBox(D2D1_RECT_F area, size_t i) {
    float w = (area.right - area.left - 16 * (g_langs.size() - 1)) / g_langs.size(), l = area.left + i * (w + 16);
    return rc(l, area.top, l + w, area.bottom);
}
static D2D1_RECT_F nameEditBox(D2D1_RECT_F area, size_t i) { D2D1_RECT_F b = nameBox(area, i); b.right -= kLangTag; return b; }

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
// A profile's name in each language: a box each across `area`, from text box `base` + the language's index.
static void addNameEdits(int base, D2D1_RECT_F area, const std::vector<wstring>& names) {
    for (size_t i = 0; i < g_langs.size(); i++) addEdit(base + (int)i, nameEditBox(area, i), names[i], 24);
}
static void dropNameEdits(int base) { for (size_t i = 0; i < g_langs.size(); i++) dropEdit(base + (int)i); }
static void nameBoxes(D2D1_RECT_F area, const std::vector<wstring>& names) {
    for (size_t i = 0; i < g_langs.size(); i++) {
        D2D1_RECT_F b = nameBox(area, i);
        editBox(b, names[i]);
        text(g_langs[i].name, rc(b.right - kLangTag, b.top, b.right - 16, b.bottom), 20, MUTE, REG, 2);
    }
}

// ---- screens
static void setScreen(Screen s);
static void openSetup(const Plan& p, int presetIdx);

static wstring hoursMins(const SYSTEMTIME& t, wstring* ampm) {
    wchar_t b[16];
    if (g_set.h24) { swprintf(b, 16, L"%02d:%02d", t.wHour, t.wMinute); ampm->clear(); }
    else {
        swprintf(b, 16, L"%d:%02d", (t.wHour + 11) % 12 + 1, t.wMinute);
        wchar_t a[16] = {};
        GetTimeFormatEx(tr(L"locale").c_str(), 0, &t, L"tt", a, 16);
        *ampm = a;
    }
    return b;
}
static void clockParts(wstring* hm, wstring* ampm) {
    SYSTEMTIME t;
    GetLocalTime(&t);
    if (g_shot) { t.wHour = 18; t.wMinute = 25; t.wYear = 2026; t.wMonth = 11; t.wDay = 29; t.wDayOfWeek = 0; }
    *hm = hoursMins(t, ampm);
}
// fmt: a GetDateFormatEx picture, or null for the long date
static wstring dateText(const SYSTEMTIME& t, const wchar_t* fmt) {
    wchar_t b[80] = {};
    GetDateFormatEx(tr(L"locale").c_str(), fmt ? 0 : DATE_LONGDATE, &t, fmt, b, 80, nullptr);
    return b;
}
static wstring longDate() {
    SYSTEMTIME t;
    GetLocalTime(&t);
    if (g_shot) { t.wYear = 2026; t.wMonth = 11; t.wDay = 29; t.wDayOfWeek = 0; }
    return dateText(t, nullptr);
}
static SYSTEMTIME localTime(long long wall) {
    ULARGE_INTEGER x;
    x.QuadPart = (unsigned long long)wall * 10000;
    FILETIME u = { x.LowPart, x.HighPart }, l;
    SYSTEMTIME t = {};
    FileTimeToLocalFileTime(&u, &l);
    FileTimeToSystemTime(&l, &t);
    return t;
}
static SYSTEMTIME dayTime(long long day) {  // a localDay() as a date
    ULARGE_INTEGER x;
    x.QuadPart = (unsigned long long)day * 864000000000ULL;
    FILETIME f = { x.LowPart, x.HighPart };
    SYSTEMTIME t = {};
    FileTimeToSystemTime(&f, &t);
    return t;
}
// "Sun 29 Nov 18:25", or with the long date
static wstring whenText(long long wall, bool longForm) {
    SYSTEMTIME t = localTime(wall);
    wstring ampm, hm = hoursMins(t, &ampm);
    return dateText(t, longForm ? nullptr : tr(L"history.datefmt").c_str()) + L"  " + hm + (ampm.empty() ? L"" : L" " + ampm);
}

static void drawHome() {
    float x = barButton(B_EXIT, tr(L"btn.exit"), W - 27);
    x = barButton(B_SETTINGS, tr(L"home.settings"), x);
    x = barButton(B_PRESETS, tr(L"home.presets"), x);
    x = barButton(B_HISTORY, tr(L"home.history"), x);
    // Who's training: the name and a down chevron, so it reads as a menu. Drawn, as not every font has a ▾.
    wstring who = profileName(g_set.profile);
    D2D1_RECT_F pr = rc(x - textWidth(who, 28, SEMI) - 104, BAR / 2 - 32, x, BAR / 2 + 32);
    button(B_PROFILE, pr, L"", ST_NORMAL);
    text(who, rc(pr.left + 28, pr.top, pr.right - 64, pr.bottom), 28, FG, SEMI, 0, 1);  // 12px slack: rounding mustn't trim it
    float cx = pr.right - 38, cy = (pr.top + pr.bottom) / 2 + 1;
    R->DrawLine(D2D1::Point2F(cx - 9, cy - 5), D2D1::Point2F(cx, cy + 4), br(FG), 3);
    R->DrawLine(D2D1::Point2F(cx, cy + 4), D2D1::Point2F(cx + 9, cy - 5), br(FG), 3);
    x = pr.left - 16;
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

// The steps a plan runs, listed in `p`, as many as fit.
static void stepPreview(const Plan& plan, D2D1_RECT_F p) {
    std::vector<Step> v = expand(plan);
    fill(p, PANEL, 14);
    int t = totalSecs(v);
    label(tr(L"setup.total", { t ? secsText(t) : tr(L"setup.countsup") }), rc(p.left + 28, p.top + 16, p.right - 28, p.top + 70), FG, 34);
    size_t rows = (size_t)std::max(1.f, (p.bottom - p.top - 86 - 70) / 54);
    float yy = p.top + 86;
    for (size_t i = 0; i < v.size() && i < rows; i++, yy += 54) {
        const Step& s = v[i];
        R->FillEllipse(D2D1::Ellipse(D2D1::Point2F(p.left + 40, yy + 24), 9, 9), br(kindColor(s.kind)));
        wstring r = s.rounds ? tr(L"run.round", { std::to_wstring(s.round), std::to_wstring(s.rounds) }) : L"";
        text(stepName(s), rc(p.left + 64, yy, p.left + 330, yy + 48), 26, FG);
        text(r, rc(p.left + 330, yy, p.right - 150, yy + 48), 24, MUTE);
        text(s.secs ? secsText(s.secs) : tr(L"setup.countsup"), rc(p.right - 200, yy, p.right - 28, yy + 48), 26, FG, SEMI, 2);
    }
    if (v.size() > rows) text(trn(L"setup.more", (long long)(v.size() - rows)), rc(p.left + 64, yy, p.right - 28, yy + 48), 24, MUTE);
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
    stepPreview(g_plan, kSteps);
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

static void savedLine(const wstring& profile, D2D1_RECT_F r) {
    text(g_saved ? tr(L"history.saved", { profileName(profile) }) : tr(L"history.saveerr"), r, 24, g_saved ? MUTE : RED);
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
    text(workoutName(p), rc(41, TOP, W - 41, TOP + 60), 36, FG, SEMI);
    bigStat(rc(41, TOP + 90, 660, TOP + 340), tr(L"done.time"), clock(g_run.timer.stepStart));
    wstring n = resultText(p, p.mode == Mode::Amrap ? g_run.amrapRounds : p.rounds * p.sets, g_run.laps.size());
    if (!n.empty()) {
        D2D1_RECT_F r = rc(700, TOP + 90, W - 41, TOP + 340);
        fill(r, PANEL, 14);
        text(n, inset(r, 28), 64, FG, SEMI, 1, 1);
    }
    savedLine(g_run.session.profile, rc(41, H - 70, W - 41, H - 24));
}

static void drawPresets() {
    float x = barButton(B_BACK, tr(L"btn.back"), W - 27);
    title(tr(L"home.presets"), x);
    const float rowH = 96, top = TOP;
    D2D1_RECT_F list = rc(27, top, W - 27, H - 20);
    float off = beginScroll(SC_LIST, list, g_presets.size() * (rowH + 12) - 12);
    for (size_t i = 0; i < g_presets.size(); i++) {
        float y = top + i * (rowH + 12) - off;
        if (y > list.bottom || y + rowH < list.top) continue;
        D2D1_RECT_F r = rc(list.left, y, list.right, y + rowH);
        fill(r, PANEL, 14);
        hit(B_PROW + (int)i, rc(r.left, r.top, r.right - 260, r.bottom), 14);
        text(planName(g_presets[i]), rc(r.left + 28, r.top + 8, r.right - 280, r.top + 56), 32, FG, SEMI);
        text(planSummary(g_presets[i]), rc(r.left + 28, r.top + 54, r.right - 280, r.bottom - 8), 22, MUTE);
        button(B_PSTART + (int)i, rc(r.right - 240, r.top + 16, r.right - 20, r.bottom - 16), tr(L"btn.start"), ST_ACCENT);
    }
    endScroll();
    if (g_presets.empty()) text(tr(L"presets.none"), list, 28, MUTE, REG, 1, 1);
}

static void drawSettings() {
    float x = barButton(B_BACK, tr(L"btn.back"), W - 27, ST_ACCENT);
    x = barButton(B_EQUIPMENT, tr(L"set.equipment"), x);
    x = barButton(B_EXERCISES, tr(L"set.exercises"), x);
    x = barButton(B_PROFILES, tr(L"set.profiles"), x);
    title(tr(L"home.settings"), x);
    float y = TOP, rh = 66, cx = 460;  // nine rows fit above the version line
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
    row(L"set.weight");
    cxx = chip(B_KG, cx, y + 8, tr(L"set.kg"), !g_set.lb, W - 41) + 12;
    chip(B_LB, cxx, y + 8, tr(L"set.lb"), g_set.lb, W - 41);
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

// Where `labels` go as chips wrapping at `width`: each one's (x, y) from the top left. Returns their height.
// `icons`, if given, are their body parts' icons.
static float chipLayout(const std::vector<wstring>& labels, float width, std::vector<D2D1_POINT_2F>* at,
                        const std::vector<int>* icons = nullptr) {
    float cx = 0, cy = 0;
    at->clear();
    for (auto& s : labels) {
        float w = std::min(textWidth(s, 24, SEMI) + 40 + (icons ? 32 : 0), width);
        if (cx + w > width && cx > 0) { cx = 0; cy += 66; }
        at->push_back({ cx, cy });
        cx += w + 12;
    }
    return labels.empty() ? 0 : cy + 56;
}
// `labels` as chips in (left, top, right, bottom), wrapping, with ids baseId + i and the one at `lit` lit. They scroll
// (as area `scrollId`) when they don't fit. Returns the y below them.
static float chipFlow(int baseId, const std::vector<wstring>& labels, int lit, float left, float top, float right, float bottom,
                      int scrollId = SC_TOP, const std::vector<int>* icons = nullptr) {
    std::vector<D2D1_POINT_2F> at;
    float h = chipLayout(labels, right - left, &at, icons);
    bool scroll = top + h > bottom;
    float off = scroll ? beginScroll(scrollId, rc(left, top, right, bottom), h) : 0;
    for (size_t i = 0; i < labels.size(); i++)
        chip(baseId + (int)i, left + at[i].x, top + at[i].y - off, labels[i], (int)i == lit, right, icons ? (*icons)[i] : -1);
    if (scroll) endScroll();
    return labels.empty() ? top : (scroll ? bottom : top + h) + 10;
}
// g_profiles as chips in (left, top, right, bottom), the current one lit.
static void profileChips(float left, float top, float right, float bottom) {
    std::vector<wstring> names;
    int lit = -1;
    for (size_t i = 0; i < g_profiles.size(); i++) {
        names.push_back(profileName(g_profiles[i]));
        if (g_profiles[i] == g_set.profile) lit = (int)i;
    }
    chipFlow(B_PROF, names, lit, left, top, right, bottom, SC_PROFILES);
}
static void drawProfilePicker() {
    modalShade();
    D2D1_RECT_F d = rc(W / 2 - 440, 150, W / 2 + 440, 600);
    fill(d, PANEL, 16);
    outline(d, LINE, 16, 2);
    text(tr(L"profile.pick"), rc(d.left + 40, d.top + 30, d.right - 40, d.top + 90), 36, FG, SEMI);
    profileChips(d.left + 40, d.top + 110, d.right - 40, d.bottom - 130);
    button(B_PROFILES, rc(d.left + 40, d.bottom - 116, d.left + 330, d.bottom - 36), tr(L"set.profiles"), ST_NORMAL);
    button(B_NO, rc(d.right - 330, d.bottom - 116, d.right - 40, d.bottom - 36), tr(L"btn.cancel"), ST_NORMAL);
}

// A "‹" drawn, as not every font has one, in a square ghost button.
static void backChip(int id, float x, float y) {
    button(id, rc(x, y, x + 56, y + 56), L"", ST_GHOST);
    R->DrawLine(D2D1::Point2F(x + 32, y + 18), D2D1::Point2F(x + 22, y + 28), br(FG), 3);
    R->DrawLine(D2D1::Point2F(x + 22, y + 28), D2D1::Point2F(x + 32, y + 38), br(FG), 3);
}
static std::vector<int> g_shownParts;  // body parts listed while picking
static wstring partName(int p) { return tr((L"part." + wstring(kPartId[p])).c_str()); }
// Picking an exercise: recent ones and the body parts as big buttons, then a body part's exercises. Each scrolls when
// it doesn't fit.
static void drawPicker(float left, float top, float right, float bottom) {
    if (g_pickLevel == 0) {
        std::vector<wstring> names;
        int lit = -1;
        for (size_t i = 0; i < g_recent.size(); i++) {
            names.push_back(exName(g_recent[i]));
            if (g_recent[i] == g_liftEx) lit = (int)i;
        }
        std::vector<D2D1_POINT_2F> at;
        float h = chipLayout(names, right - left, &at), partsY = names.empty() ? 0 : h + 10;
        g_shownParts.clear();
        for (int p = 0; p < kParts; p++) if (!exercisesIn(p, false).empty()) g_shownParts.push_back(p);
        const float gap = 16, bw = (right - left - 2 * gap) / 3, bh = 88;  // three to a row
        float addY = partsY + ((g_shownParts.size() + 2) / 3) * (bh + gap);
        float y0 = top - beginScroll(SC_PICK, rc(left, top, right, bottom), addY + 64);
        for (size_t i = 0; i < names.size(); i++) chip(B_RECENT + (int)i, left + at[i].x, y0 + at[i].y, names[i], (int)i == lit, right);
        for (size_t i = 0; i < g_shownParts.size(); i++) {
            float l = left + (i % 3) * (bw + gap), t = y0 + partsY + (i / 3) * (bh + gap);
            button(B_PART + (int)i, rc(l, t, l + bw, t + bh), partName(g_shownParts[i]), ST_NORMAL, true, 28, g_shownParts[i]);
        }
        button(B_PICK_ADD, rc(left, y0 + addY, right, y0 + addY + 64), tr(L"pick.add"), ST_GHOST, true, 26);
        endScroll();
        return;
    }
    backChip(B_PICK_UP, left, top);
    partIcon(g_pickPart, rc(left + 72, top + 6, left + 108, top + 50), MUTE, ACC);
    text(partName(g_pickPart), rc(left + 120, top, right, top + 56), 28, FG, SEMI);
    std::vector<wstring> names;
    int lit = -1;
    g_shownEx = exercisesIn(g_pickPart, false);
    for (size_t i = 0; i < g_shownEx.size(); i++) {
        names.push_back(exName(g_exList[g_shownEx[i]]));
        if (g_exList[g_shownEx[i]].id == g_liftEx) lit = (int)i;
    }
    chipFlow(B_PICKEX, names, lit, left, top + 76, right, bottom, SC_PICK);
    if (names.empty()) para(tr(L"pick.none"), rc(left, top + 76, right, bottom), 24, MUTE);
}

static void drawLiftSetup() {
    bool active = g_run.kind == Running::STRENGTH;
    const Exercise* e = findEx(g_liftEx);
    float x = barButton(B_BACK, tr(L"btn.back"), W - 27);
    x = barButton(B_START, tr(L"btn.start"), x, ST_ACCENT, e != nullptr);
    title(tr(L"mode.strength"), x);
    label(tr(L"lift.profile"), rc(41, TOP, 660, TOP + 30));
    text(profileName(active ? g_run.session.profile : g_set.profile), rc(41, TOP + 34, 660, TOP + 98), 34, FG, SEMI);  // picked on home
    label(tr(L"lift.exercise"), rc(41, TOP + 120, 660, TOP + 150));
    drawPicker(41, TOP + 160, 660, H - 80);
    float y = TOP + 20;
    if (e) {  // the one picked, and its sets and rest
        text(exName(*e), rc(720, TOP, W - 41, TOP + 64), 36, FG, SEMI);
        fieldRow(F_LSETS, rc(720, TOP + 76, W - 41, TOP + 160));
        fieldRow(F_LREST, rc(720, TOP + 168, W - 41, TOP + 252));
        y = TOP + 290;
    }
    if (active) {  // what's done so far this session
        label(tr(L"lift.sofar"), rc(720, y, W - 41, y + 30));
        const auto& lifts = g_run.session.lifts;
        D2D1_RECT_F a = rc(720, y + 40, W - 41, H - 80);
        float t = a.top - beginScroll(SC_SOFAR, a, lifts.size() * 44.f);
        for (int i = 0; i < (int)lifts.size(); i++)
            text(liftName(lifts[i]) + L" · " + trn(L"lift.sets", g_run.session.setsDone(i)), rc(720, t + i * 44.f, W - 41, t + i * 44.f + 40), 26, FG);
        endScroll();
    } else para(modeHint(kModes), rc(720, y, W - 41, H - 80), 24, MUTE);
    if (!g_note.empty()) text(g_note, rc(41, H - 70, W - 41, H - 24), 24, WARM, SEMI);
}

static wstring setText(const SetLog& s, ExKind k) {
    if (k == ExKind::Hold) return tr(L"lift.secsval", { s.secs ? std::to_wstring(s.secs) : L"–" });
    wstring r = s.reps ? std::to_wstring(s.reps) : L"–";
    return s.kg > 0 ? wtr(L"lift.setval", { r, kgText(s.kg) }) : tr(L"lift.repsonly", { r });
}
static void drawLift() {
    long long now = nowMs();
    Session& se = g_run.session;
    const Lift& l = se.lifts.back();
    int done = se.setsDone(se.curLift());
    float x = barButton(B_END_SESSION, tr(L"lift.end"), W - 27);
    title(profileName(se.profile) + L" · " + liftName(l), x);
    D2D1_RECT_F main = rc(27, TOP, 900, 620);
    if (se.liftDone()) {
        text(tr(L"lift.complete", { liftName(l) }), rc(main.left + 20, main.top + 40, main.right, main.top + 120), 52, GREEN, SEMI);
        text(trn(L"lift.sets", done), rc(main.left + 20, main.top + 130, main.right, main.top + 190), 36, FG);
        savedLine(se.profile, rc(main.left + 20, main.top + 200, main.right, main.top + 250));
        button(B_NEXT_LIFT, rc(27, 640, 560, H - 20), tr(L"lift.next"), ST_ACCENT, true, 36);
        button(B_ONE_MORE, rc(580, 640, 920, H - 20), tr(L"lift.onemore"), ST_NORMAL, true, 36);
        button(B_FINISH, rc(940, 640, W - 27, H - 20), tr(L"lift.finish"), ST_NORMAL, true, 36);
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
                text(tr(L"lift.prev", { std::to_wstring(++k), setText(se.log[i], l.kind) }), rc(main.left + 40, y, main.right, y + 40), 26, MUTE);
                y += 40;
            }
        button(B_SETDONE, rc(27, 640, W - 27, H - 20), tr(L"lift.setdone"), ST_GO, true, 48);
    }
    // this set's reps and weight, or a hold's seconds
    D2D1_RECT_F p = rc(930, TOP, W - 27, 620);
    fill(p, PANEL, 14);
    if (l.kind == ExKind::Hold) {
        label(tr(L"lift.secs"), rc(p.left + 28, p.top + 20, p.right - 28, p.top + 56));
        stepper(B_SECS_DEC, B_SECS_INC, rc(p.left + 28, p.top + 66, p.right - 28, p.top + 186), se.secs ? std::to_wstring(se.secs) : L"–", se.secs > 0, se.secs < 3600, 64);
        return;
    }
    label(tr(L"lift.reps"), rc(p.left + 28, p.top + 20, p.right - 28, p.top + 56));
    stepper(B_REPS_DEC, B_REPS_INC, rc(p.left + 28, p.top + 66, p.right - 28, p.top + 186), se.reps ? std::to_wstring(se.reps) : L"–", se.reps > 0, se.reps < 999, 64);
    label(wtr(l.kind == ExKind::Bodyweight ? L"lift.addedkg" : L"lift.weight"), rc(p.left + 28, p.top + 236, p.right - 28, p.top + 272));
    stepper(B_KG_DEC, B_KG_INC, rc(p.left + 28, p.top + 282, p.right - 28, p.top + 402), se.kg > 0 ? kgText(se.kg) : L"–", se.kg > 0, shownWeight(se.kg, g_set.lb) < 999, 56);
}

// A row per exercise with its sets, from `top` down to `bottom`, scrolling if they don't fit.
static void liftRows(const std::vector<Lift>& lifts, const std::vector<SetLog>& log, float top, float bottom) {
    int rows = 0;
    for (int i = 0; i < (int)lifts.size(); i++)
        for (auto& s : log) if (s.lift == i) { rows++; break; }
    float y = top - beginScroll(SC_LIST, rc(41, top, W - 41, bottom), rows * 112.f - 12);
    for (int i = 0; i < (int)lifts.size(); i++) {
        int n = 0;
        wstring sets;
        for (auto& s : log) if (s.lift == i) { n++; sets += (sets.empty() ? L"" : L"   ") + setText(s, lifts[i].kind); }
        if (!n) continue;
        D2D1_RECT_F r = rc(41, y, W - 41, y + 100);
        fill(r, PANEL, 14);
        text(liftName(lifts[i]), rc(r.left + 28, r.top + 8, r.left + 560, r.top + 56), 32, FG, SEMI);
        text(trn(L"lift.sets", n), rc(r.left + 28, r.top + 54, r.left + 560, r.bottom - 8), 24, MUTE);
        text(sets, rc(r.left + 580, r.top, r.right - 28, r.bottom), 26, FG);
        y += 112;
    }
    endScroll();
}
static void drawLiftSummary() {
    float x = barButton(B_HOME, tr(L"btn.home"), W - 27, ST_ACCENT);
    const Session& se = g_run.session;
    title(tr(L"lift.summary", { profileName(se.profile) }), x);
    liftRows(se.lifts, se.log, TOP + 10, H - 80);
    savedLine(se.profile, rc(41, H - 70, W - 41, H - 24));
}

// ---- history
static void drawHistoryList(D2D1_RECT_F list) {
    const float rowH = 96;
    float off = beginScroll(SC_LIST, list, g_hist.size() * (rowH + 12) - 12);
    for (size_t i = 0; i < g_hist.size(); i++) {
        float y = list.top + i * (rowH + 12) - off;
        if (y > list.bottom || y + rowH < list.top) continue;
        const Entry& e = g_hist[i];
        D2D1_RECT_F r = rc(list.left, y, list.right, y + rowH);
        fill(r, PANEL, 14);
        hit(B_HROW + (int)i, r, 14);
        wstring tag = e.finished ? L"" : tr(L"history.ended");
        float tw = tag.empty() ? 0 : textWidth(tag, 22, SEMI) + 28;
        text(entryName(e), rc(r.left + 28, r.top + 8, r.right - 28 - tw, r.top + 56), 30, FG, SEMI);
        text(tag, rc(r.right - 28 - tw, r.top + 8, r.right - 28, r.top + 56), 22, WARM, SEMI, 2);
        wstring sub = whenText(e.when, false);
        if (e.secs) sub += L" · " + clock(e.secs * 1000LL);
        if (e.strength) {
            wstring names;
            for (int k = 0; k < (int)e.lifts.size(); k++)
                for (auto& s : e.log) if (s.lift == k) { names += (names.empty() ? L"" : L", ") + liftName(e.lifts[k]); break; }
            sub += L" · " + names;
        } else if (wstring res = resultText(e.plan, e.rounds, e.laps.size()); !res.empty()) sub += L" · " + res;
        text(sub, rc(r.left + 28, r.top + 54, r.right - 28, r.bottom - 8), 22, MUTE);
    }
    endScroll();
    if (g_hist.empty()) para(tr(L"history.none"), inset(list, 28), 28, MUTE);
}
// This week's workouts and minutes, and a bar per week for the last 8: one series, so no legend; only the tallest bar
// is labelled.
static void drawWeeks(D2D1_RECT_F p) {
    fill(p, PANEL, 14);
    auto wk = weekTotals(g_hist, wallMs(), 8);
    const Week& cur = wk.back();
    label(tr(L"history.week"), rc(p.left + 28, p.top + 20, p.right - 28, p.top + 54));
    text(trn(L"history.workouts", cur.workouts), rc(p.left + 28, p.top + 60, p.right - 28, p.top + 124), 48, FG, SEMI);
    text(tr(L"history.minutes", { std::to_wstring(cur.secs / 60) }), rc(p.left + 28, p.top + 124, p.right - 28, p.top + 170), 32, MUTE, SEMI);
    label(tr(L"history.weeks"), rc(p.left + 28, p.top + 220, p.right - 28, p.top + 254));
    D2D1_RECT_F c = rc(p.left + 28, p.top + 310, p.right - 28, p.bottom - 56);
    int top = 30 * 60, tall = 0;  // the scale reaches at least 30 min, so a short week doesn't fill it
    for (int i = 0; i < (int)wk.size(); i++) if (wk[i].secs > wk[tall].secs) tall = i;
    top = std::max(top, wk[tall].secs);
    float bw = (c.right - c.left) / wk.size(), h = c.bottom - c.top;
    for (int i = 0; i < (int)wk.size(); i++) {
        float l = c.left + i * bw + 6, r = c.left + (i + 1) * bw - 6, bh = h * wk[i].secs / top;
        if (bh < 1) continue;
        fill(rc(l, c.bottom - bh, r, c.bottom), ACC, std::min(4.f, bh / 2));  // rounded top...
        fill(rc(l, c.bottom - std::min(bh, 4.f), r, c.bottom), ACC);        // ...square on the baseline
        if (i == tall)
            text(tr(L"history.minutes", { std::to_wstring(wk[i].secs / 60) }), rc(l - 40, c.bottom - bh - 36, r + 40, c.bottom - bh - 4), 20, FG, SEMI, 1, 2);
    }
    fill(rc(c.left, c.bottom, c.right, c.bottom + 1), LINE);
    wstring fmt = tr(L"history.weekfmt");
    text(dateText(dayTime(wk.front().day0), fmt.c_str()), rc(c.left, c.bottom + 8, c.left + 200, c.bottom + 40), 20, MUTE);
    text(dateText(dayTime(wk.back().day0), fmt.c_str()), rc(c.right - 200, c.bottom + 8, c.right, c.bottom + 40), 20, MUTE, REG, 2);
}
static void drawHistory() {
    float x = barButton(B_BACK, tr(L"btn.back"), W - 27);
    x = barButton(B_PROGRESS, tr(L"history.progress"), x, ST_GHOST, !g_exercises.empty());
    title(tr(L"history.title", { profileName(g_set.profile) }), x);
    drawHistoryList(rc(27, TOP, 860, H - 20));
    drawWeeks(rc(884, TOP, W - 27, H - 20));
}
static void drawEntry() {
    if (g_entry < 0 || g_entry >= (int)g_hist.size()) return;
    const Entry& e = g_hist[g_entry];
    float x = barButton(B_BACK, tr(L"btn.back"), W - 27);
    x = barButton(B_DEL_ENTRY, tr(L"btn.delete"), x);
    title(entryName(e), x);
    wstring sub = whenText(e.when, true);
    if (e.strength && e.secs) sub += L" · " + clock(e.secs * 1000LL);  // a timer's is shown big below
    if (!e.finished) sub += L" · " + tr(L"history.ended");
    text(sub, rc(41, TOP, W - 41, TOP + 50), 28, MUTE, SEMI);
    if (e.strength) { liftRows(e.lifts, e.log, TOP + 70, H - 20); return; }
    bigStat(rc(41, TOP + 70, 660, TOP + 320), tr(L"done.time"), clock(e.secs * 1000LL));
    wstring n = resultText(e.plan, e.rounds, e.laps.size());
    if (!n.empty()) {
        D2D1_RECT_F r = rc(41, TOP + 340, 660, TOP + 500);
        fill(r, PANEL, 14);
        text(n, inset(r, 28), 56, FG, SEMI, 1, 1);
    }
    D2D1_RECT_F p = rc(680, TOP + 70, W - 27, H - 24);
    if (e.plan.mode != Mode::Stopwatch || e.laps.empty()) { stepPreview(e.plan, p); return; }
    fill(p, PANEL, 14);  // a stopwatch's laps
    D2D1_RECT_F a = rc(p.left + 28, p.top + 24, p.right - 28, p.bottom - 16);
    float y = a.top - beginScroll(SC_LIST, a, e.laps.size() * 54.f - 6);
    for (size_t i = 0; i < e.laps.size(); i++) {
        long long split = e.laps[i] - (i ? e.laps[i - 1] : 0);
        text(tr(L"run.lap", { std::to_wstring(i + 1), clock(split) }), rc(a.left, y + i * 54, a.right, y + i * 54 + 48), 26, FG);
    }
    endScroll();
}
// One exercise's heaviest set (or total reps) per session over time: one series, a 2px line with 10px markers, the
// latest value labelled, and a recessive grid at the bottom, middle and top of the range.
static void drawProgress() {
    float x = barButton(B_BACK, tr(L"btn.back"), W - 27);
    title(tr(L"history.progress") + L" · " + profileName(g_set.profile), x);
    if (g_exercises.empty()) { para(tr(L"progress.none"), rc(41, TOP + 20, W - 41, H - 20), 28, MUTE); return; }
    std::vector<wstring> names;
    for (auto& id : g_exercises) names.push_back(exName(id));
    float cy = chipFlow(B_EX, names, g_exercise, 41, TOP, W - 41, TOP + 132) - 66;  // two rows, then they scroll
    Unit unit;
    auto pts = progress(g_hist, g_exercises[g_exercise], &unit);
    std::sort(pts.begin(), pts.end(), [](const Point& a, const Point& b) { return a.when < b.when; });
    D2D1_RECT_F p = rc(27, cy + 80, W - 27, H - 20);
    fill(p, PANEL, 14);
    if (unit == U_KG) for (auto& q : pts) q.v = shownWeight(q.v, g_set.lb);  // charted in the unit shown
    static const wchar_t* unitKey[] = { L"progress.kg", L"progress.reps", L"progress.secs" };
    label(unit == U_KG ? wtr(unitKey[unit]) : tr(unitKey[unit]), rc(p.left + 28, p.top + 16, p.right - 28, p.top + 50));
    if (pts.empty()) return;
    D2D1_RECT_F c = rc(p.left + 110, p.top + 80, p.right - 60, p.bottom - 56);
    double lo = pts[0].v, hi = pts[0].v;
    for (auto& q : pts) { lo = std::min(lo, q.v); hi = std::max(hi, q.v); }
    // grid lines on round numbers (steps of 5), an even number of them so the middle one is round too
    const double step = 5;
    lo = std::max(0.0, std::floor(lo / step - 0.5) * step);
    hi = std::ceil(hi / step + 0.5) * step;
    if ((int)std::lround((hi - lo) / step) % 2) hi += step;
    auto px = [&](long long when) { return pts.size() < 2 ? (c.left + c.right) / 2 : c.left + (float)(when - pts[0].when) / (pts.back().when - pts[0].when) * (c.right - c.left); };
    auto py = [&](double v) { return c.bottom - (float)((v - lo) / (hi - lo)) * (c.bottom - c.top); };
    for (int g = 0; g <= 2; g++) {
        double v = lo + (hi - lo) * g / 2;
        fill(rc(c.left, py(v), c.right, py(v) + 1), LINE);
        text(numText(v), rc(p.left + 16, py(v) - 16, c.left - 16, py(v) + 16), 20, MUTE, REG, 2);
    }
    for (size_t i = 1; i < pts.size(); i++)
        R->DrawLine(D2D1::Point2F(px(pts[i - 1].when), py(pts[i - 1].v)), D2D1::Point2F(px(pts[i].when), py(pts[i].v)), br(ACC), 2);
    for (auto& q : pts) {
        R->FillEllipse(D2D1::Ellipse(D2D1::Point2F(px(q.when), py(q.v)), 7, 7), br(PANEL));  // a ring of surface where the line meets it
        R->FillEllipse(D2D1::Ellipse(D2D1::Point2F(px(q.when), py(q.v)), 5, 5), br(ACC));
    }
    const Point& last = pts.back();
    wstring lv = unit == U_KG ? numText(last.v) : std::to_wstring((int)std::lround(last.v));
    text(lv, rc(px(last.when) - 100, py(last.v) - 48, px(last.when) + 40, py(last.v) - 12), 26, FG, SEMI, 2, 2);
    wstring fmt = tr(L"history.datefmt");
    text(dateText(localTime(pts[0].when), fmt.c_str()), rc(c.left - 60, c.bottom + 10, c.left + 240, c.bottom + 42), 20, MUTE);
    if (pts.size() > 1) text(dateText(localTime(last.when), fmt.c_str()), rc(c.right - 240, c.bottom + 10, c.right + 40, c.bottom + 42), 20, MUTE, REG, 2);
}
static void drawProfiles() {
    float x = barButton(B_BACK, tr(L"btn.back"), W - 27);
    title(tr(L"set.profiles"), x);
    label(tr(L"profiles.new"), rc(41, TOP, 660, TOP + 30));
    nameBoxes(kNewNames, g_newNames);
    bool typed = false;
    for (auto& s : g_newNames) typed = typed || !trimmed(s).empty();
    button(B_ADD_PROF, rc(1116, TOP + 34, W - 41, TOP + 98), tr(L"profiles.add"), ST_ACCENT, typed);
    beginScroll(SC_PROFILES, kProfileList, g_profiles.size() * 76.f - 8);
    for (int i = 0; i < (int)g_profiles.size(); i++) {
        D2D1_RECT_F r = profileRow(i);
        fill(r, PANEL, 14);
        float br2 = r.right - 16;
        if (i == g_renameIdx) {
            nameBoxes(profileNameBoxes(i), g_renameNames);
            button(B_REN_CANCEL, rc(br2 - 200, r.top + 6, br2, r.bottom - 6), tr(L"btn.cancel"), ST_NORMAL, true, 24);
            button(B_REN_SAVE, rc(br2 - 416, r.top + 6, br2 - 216, r.bottom - 6), tr(L"profiles.save"), ST_ACCENT, true, 24);
            continue;
        }
        text(profileName(g_profiles[i]), rc(r.left + 28, r.top, r.left + 640, r.bottom), 30, g_profiles[i] == g_set.profile ? ACC : FG, SEMI);
        if (isGuest(g_profiles[i])) { text(tr(L"profiles.builtin"), rc(br2 - 416, r.top, br2, r.bottom), 24, MUTE, REG, 2); continue; }
        button(B_PDEL + i, rc(br2 - 200, r.top + 6, br2, r.bottom - 6), tr(L"btn.delete"), ST_GHOST, true, 24);
        button(B_PREN + i, rc(br2 - 416, r.top + 6, br2 - 216, r.bottom - 6), tr(L"profiles.rename"), ST_GHOST, true, 24);
    }
    endScroll();
    if (!g_note.empty()) text(g_note, rc(41, H - 64, W - 41, H - 20), 24, WARM, SEMI);
}

static wstring equipNames(unsigned bits) {
    wstring s;
    for (int i = 0; i < kEquip; i++)
        if (bits & (1u << i)) s += (s.empty() ? L"" : L", ") + tr((L"equip." + wstring(kEquipId[i])).c_str());
    return s;
}
// Settings → Exercises: every exercise by body part. Built-ins can be hidden from the lists, your own edited or deleted.
static void drawExercises() {
    float x = barButton(B_BACK, tr(L"btn.back"), W - 27);
    x = barButton(B_PICK_ADD, tr(L"pick.add"), x, ST_ACCENT);
    title(tr(L"set.exercises"), x);
    std::vector<wstring> parts;
    int lit = -1;
    g_shownParts.clear();
    for (int p = 0; p < kParts; p++)
        if (p != P_OTHER || !exercisesIn(P_OTHER, true).empty()) {
            if (p == g_manPart) lit = (int)g_shownParts.size();
            g_shownParts.push_back(p);
            parts.push_back(partName(p));
        }
    float top = chipFlow(B_PART, parts, lit, 41, TOP, W - 41, TOP + 132, SC_TOP, &g_shownParts) + 4;
    g_shownEx = exercisesIn(g_manPart, true);
    const float rowH = 76;
    D2D1_RECT_F list = rc(27, top, W - 27, H - 20);
    float off = beginScroll(SC_LIST, list, g_shownEx.size() * (rowH + 8) - 8);
    for (size_t i = 0; i < g_shownEx.size(); i++) {
        float y = list.top + i * (rowH + 8) - off;
        if (y > list.bottom || y + rowH < list.top) continue;
        const Exercise& e = g_exList[g_shownEx[i]];
        D2D1_RECT_F r = rc(list.left, y, list.right, y + rowH);
        fill(r, PANEL, 14);
        bool on = onLists(e);
        text(exName(e), rc(r.left + 28, r.top, r.left + 520, r.bottom), 28, on ? FG : MUTE, SEMI);
        wstring sub = kindName((int)e.kind);
        if (e.need) sub += L" · " + tr(L"exl.needs", { e.alt ? tr(L"exl.or", { equipNames(e.need), equipNames(e.alt) }) : equipNames(e.need) });
        if (e.hidden) sub = tr(L"exl.hidden") + L" · " + sub;
        float br2 = r.right - 16;
        text(sub, rc(r.left + 540, r.top, br2 - (e.own ? 432 : 216), r.bottom), 22, MUTE);
        if (e.own) {
            button(B_EXDEL + (int)i, rc(br2 - 200, r.top + 8, br2, r.bottom - 8), tr(L"btn.delete"), ST_GHOST, true, 24);
            button(B_EXROW + (int)i, rc(br2 - 416, r.top + 8, br2 - 216, r.bottom - 8), tr(L"exl.edit"), ST_GHOST, true, 24);
        } else button(B_EXROW + (int)i, rc(br2 - 200, r.top + 8, br2, r.bottom - 8), tr(e.hidden ? L"exl.show" : L"exl.hide"), ST_GHOST, true, 24);
    }
    endScroll();
}
// Adding an exercise of your own, or editing one: its name, its body part, and what it logs.
static void drawExEdit() {
    float x = barButton(B_BACK, tr(L"btn.back"), W - 27);
    x = barButton(B_EX_SAVE, tr(L"profiles.save"), x, ST_ACCENT);
    title(tr(g_exEdit.id.empty() ? L"exedit.new" : L"exedit.edit"), x);
    label(tr(L"exedit.name"), rc(41, TOP, 660, TOP + 30));
    editBox(kProfileBox, g_exEdit.name);
    std::vector<wstring> parts, kinds;
    for (int p = 0; p < kParts; p++) parts.push_back(partName(p));
    for (int k = 0; k < 3; k++) kinds.push_back(kindName(k));
    label(tr(L"exedit.part"), rc(41, TOP + 124, W - 41, TOP + 154));
    float y = chipFlow(B_EXPART, parts, g_exEdit.part, 41, TOP + 160, W - 41, TOP + 292);
    label(tr(L"exedit.logs"), rc(41, y + 6, W - 41, y + 36));
    chipFlow(B_EXKIND, kinds, (int)g_exEdit.kind, 41, y + 42, W - 41, y + 98);
    if (!g_note.empty()) text(g_note, rc(41, H - 70, W - 41, H - 24), 24, WARM, SEMI);
}
// Settings → My equipment: a chip per piece, lit when the gym has it.
static void drawEquipment() {
    float x = barButton(B_BACK, tr(L"btn.back"), W - 27);
    title(tr(L"set.equipment"), x);
    para(tr(L"equip.note"), rc(41, TOP, W - 41, TOP + 90), 26, MUTE);
    float cx = 41, cy = TOP + 110;
    for (int i = 0; i < kEquip; i++) {
        wstring n = tr((L"equip." + wstring(kEquipId[i])).c_str());
        float w = textWidth(n, 24, SEMI) + 40;
        if (cx + w > W - 41) { cx = 41; cy += 76; }
        cx = chip(B_EQUIP + i, cx, cy, n, !(g_set.equipMissing & (1u << i)), W - 41) + 16;
    }
}

static void layout(float w, float h) {
    // shortcut: non-16:9 screens get plain bars; add a second layout if a 4:3 screen ever matters
    g_scale = std::min(w / W, h / H);
    g_ox = (w - W * g_scale) / 2;
    g_oy = (h - H * g_scale) / 2;
}
static void draw(float w, float h) {
    g_areas.clear();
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
    case HISTORY: drawHistory(); break;
    case ENTRY: drawEntry(); break;
    case PROGRESS: drawProgress(); break;
    case PROFILES: drawProfiles(); break;
    case EXERCISES: drawExercises(); break;
    case EX_EDIT: drawExEdit(); break;
    case EQUIPMENT: drawEquipment(); break;
    }
    if (g_dialog == D_EXIT) dialog(tr(L"dlg.exit"), tr(L"dlg.exitbody"), B_EXIT_YES, tr(L"btn.exit"), ST_DANGER);
    if (g_dialog == D_PROFILE) drawProfilePicker();
    if (g_dialog == D_DEL_ENTRY) dialog(tr(L"dlg.delentry"), tr(L"dlg.delentrybody"), B_DEL_ENTRY_YES, tr(L"btn.delete"), ST_DANGER);
    if (g_dialog == D_DEL_PROFILE && g_delIdx >= 0 && g_delIdx < (int)g_profiles.size())
        dialog(tr(L"dlg.delete", { profileName(g_profiles[g_delIdx]) }), tr(L"dlg.delprofilebody"), B_DEL_PROF_YES, tr(L"btn.delete"), ST_DANGER);
    if (g_dialog == D_DEL_EX && g_delIdx >= 0 && g_delIdx < (int)g_exList.size())
        dialog(tr(L"dlg.delete", { exName(g_exList[g_delIdx]) }), tr(L"dlg.delexbody"), B_DEL_EX_YES, tr(L"btn.delete"), ST_DANGER);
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
    g_run.session.profile = g_set.profile;
    g_run.session.startWall = wallMs();
    g_run.timer.start(expand(p), nowMs());
    stepChanged();
    announce();
    saveRun();
    setScreen(RUN);
}
// Puts the timer workout in its profile's history. A quick rest isn't a workout, and one ended in its first 30 s was
// probably started by mistake.
static void recordWorkout(bool finished) {
    const Timer& t = g_run.timer;
    long long act = finished ? t.stepStart : t.active(nowMs());
    if (g_shot || g_run.plan.mode == Mode::Rest || (!finished && act < 30000)) return;
    Entry e;
    e.when = g_run.session.startWall;
    e.secs = (int)(act / 1000);
    e.finished = finished;
    e.plan = g_run.plan;
    e.rounds = g_run.plan.mode == Mode::Amrap ? g_run.amrapRounds : roundsDone(t.steps, t.idx);
    e.laps = g_run.laps;
    g_saved = saveEntry(g_run.session.profile, e);
}
// Puts the strength session in the history, again each time an exercise is done, so it grows as the session goes on.
static void recordSession() {
    const Session& se = g_run.session;
    if (g_shot || se.log.empty()) return;
    Entry e;
    e.when = se.startWall;
    e.secs = (int)((wallMs() - se.startWall) / 1000);
    e.strength = true;
    e.lifts = se.lifts;
    e.log = se.log;
    g_saved = saveEntry(se.profile, e);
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
        recordWorkout(true);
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
// The exercises `profile` did most recently that are still in the list (yours can be deleted).
static std::vector<wstring> recentKnown(const wstring& profile, size_t max) {
    std::vector<wstring> v;
    for (auto& id : recentExercises(profile, max + 8)) if (findEx(id) && v.size() < max) v.push_back(id);
    return v;
}
static void setScreen(Screen s) {
    dropEdits();
    g_screen = s;
    g_dialog = D_NONE;
    g_note.clear();
    g_selStep = -1;
    g_offs.clear();
    if (s == SETUP && g_plan.mode != Mode::Rest) addEdit(E_PLAN, kPlanBox, planName(g_plan), 40);
    if (s == PRESETS) g_presets = loadPresets();
    if (s == LIFT_SETUP) g_recent = recentKnown(g_run.kind == Running::STRENGTH ? g_run.session.profile : g_set.profile, 8);
    if (s == HISTORY) {
        g_hist = loadHistory(g_set.profile);
        std::reverse(g_hist.begin(), g_hist.end());
        g_exercises = recentKnown(g_set.profile, 40);
        g_exercise = 0;
    }
    if (s == EX_EDIT) addEdit(E_EXNAME, kProfileBox, g_exEdit.name, 40);
    if (s == PROFILES) {
        g_profiles = listProfiles();
        g_renameIdx = -1;
        g_newNames.assign(g_langs.size(), L"");
        addNameEdits(E_PROFILE, kNewNames, g_newNames);
    }
}
static void pickProfile(const wstring& p) {
    g_set.profile = p;
    saveSettings(g_set);
}
// The names typed for profile `self` ("" for a new one), one per g_langs, as Names; and its id: the name in the first
// language that has one. The id is "" and g_note says why if they won't do: each must be a valid name, and not taken
// by another profile in the same language, nor as an id.
static wstring checkNames(const std::vector<wstring>& typed, const wstring& self, Names* out) {
    wstring id;
    out->clear();
    for (size_t i = 0; i < g_langs.size(); i++) {
        wstring s = trimmed(typed[i]);
        if (s.empty()) continue;
        if (!validProfile(s)) { g_note = tr(L"lift.badprofile"); return L""; }
        bool taken = isGuest(s);
        for (auto& p : g_profiles)
            taken = taken || (p != self && !isGuest(p) && !_wcsicmp(namesOf(p)[g_langs[i].code].c_str(), s.c_str()));
        if (taken) { g_note = tr(L"profiles.taken"); return L""; }
        (*out)[g_langs[i].code] = s;
        if (id.empty()) id = s;
    }
    if (id.empty()) g_note = tr(L"lift.badprofile");
    else if (hasProfile(id) && _wcsicmp(id.c_str(), self.c_str())) { g_note = tr(L"profiles.taken"); return L""; }
    return id;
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
// Picks an exercise on Strength's setup, with its sets and rest (or time) as the person did it last, or its defaults.
static void pickExercise(const wstring& id) {
    const Exercise* e = findEx(id);
    if (!e) return;
    g_liftEx = id;
    g_note.clear();
    Lift l;
    SetLog s;
    bool before = lastLift(g_run.kind == Running::STRENGTH ? g_run.session.profile : g_set.profile, id, &l, &s);
    g_liftSets = before ? std::clamp(l.sets, 1, 20) : e->sets;
    g_liftRest = before ? l.rest : e->rest;
}
static void openLiftSetup() {  // a fresh pick
    g_liftEx.clear();
    g_pickLevel = 0;
    setScreen(LIFT_SETUP);
}
static void startLift() {
    const Exercise* e = findEx(g_liftEx);
    if (!e) { g_note = tr(L"lift.needexercise"); return; }
    if (g_run.kind != Running::STRENGTH) {
        g_run = Running();
        g_run.kind = Running::STRENGTH;
        g_run.session.profile = g_set.profile;
        g_run.session.startWall = wallMs();
        g_saved = true;
    }
    Session& se = g_run.session;
    Lift l;
    l.name = exName(*e);
    l.id = e->id;
    l.kind = e->kind;
    l.sets = g_liftSets;
    l.rest = g_liftRest;
    Lift pl;
    SetLog ps;  // the fields start at what was done last time, or the exercise's defaults
    if (lastLift(se.profile, e->id, &pl, &ps)) { se.reps = ps.reps; se.kg = ps.kg; se.secs = ps.secs; }
    else { se.reps = e->reps; se.kg = 0; se.secs = e->secs; }
    se.lifts.push_back(l);
    se.resting = false;
    g_run.timer = Timer();
    saveRun();
    setScreen(LIFT);
}
static void setDone() {
    Session& se = g_run.session;
    SetLog g = { se.curLift(), se.reps, se.kg };
    if (se.lifts.back().kind == ExKind::Hold) g = { se.curLift(), 0, 0, se.secs };
    se.log.push_back(g);
    if (se.liftDone()) { recordSession(); se.resting = false; }
    else if (se.lifts.back().rest > 0) startRest(se.lifts.back().rest);
    saveRun();
}
// Adding or editing an exercise of your own; back to `from` after.
static void openExEdit(const Exercise& e, Screen from) {
    g_exEdit = e;
    g_exFrom = from;
    setScreen(EX_EDIT);
}
static void saveExEdit() {
    Exercise e = g_exEdit;
    e.name = trimmed(e.name);
    if (e.name.empty()) { g_note = tr(L"setup.needname"); return; }
    for (auto& x : g_exList)
        if (x.id != e.id && lower(exName(x)) == lower(e.name)) { g_note = tr(L"exedit.taken"); return; }
    if (e.kind == ExKind::Hold && !e.secs) e.secs = 30;
    auto v = g_exList;
    if (e.id.empty()) { e.id = newExerciseId(v); v.push_back(e); }
    else for (auto& x : v) if (x.id == e.id) x = e;
    if (!saveExercises(v)) { g_note = tr(L"history.saveerr"); return; }
    g_exList = v;
    if (g_exFrom == LIFT_SETUP) pickExercise(e.id);
    setScreen(g_exFrom);
}
static void endSession() {
    recordSession();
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
    if (id >= B_HROW) { if (id - B_HROW < (int)g_hist.size()) { g_entry = id - B_HROW; setScreen(ENTRY); } return; }
    if (id >= B_EXPART) { g_exEdit.part = id - B_EXPART; return; }
    if (id >= B_EXKIND) { g_exEdit.kind = (ExKind)(id - B_EXKIND); return; }
    if (id >= B_EQUIP) { g_set.equipMissing ^= 1u << (id - B_EQUIP); saveSettings(g_set); return; }
    if (id >= B_EXDEL) {
        if (id - B_EXDEL < (int)g_shownEx.size()) { g_delIdx = g_shownEx[id - B_EXDEL]; g_dialog = D_DEL_EX; }
        return;
    }
    if (id >= B_EXROW) {  // your own: edit it; a built-in: hide or show it
        if (id - B_EXROW >= (int)g_shownEx.size()) return;
        Exercise& e = g_exList[g_shownEx[id - B_EXROW]];
        if (e.own) { openExEdit(e, EXERCISES); return; }
        e.hidden = !e.hidden;
        if (!saveExercises(g_exList)) e.hidden = !e.hidden;
        return;
    }
    if (id >= B_PICKEX) { if (id - B_PICKEX < (int)g_shownEx.size()) pickExercise(g_exList[g_shownEx[id - B_PICKEX]].id); return; }
    if (id >= B_PART) {
        if (id - B_PART >= (int)g_shownParts.size()) return;
        if (g_screen == EXERCISES) { g_manPart = g_shownParts[id - B_PART]; g_offs.erase(SC_LIST); }
        else { g_pickPart = g_shownParts[id - B_PART]; g_pickLevel = 1; }
        return;
    }
    if (id >= B_PSTART) { if (id - B_PSTART < (int)g_presets.size()) startWorkout(g_presets[id - B_PSTART]); return; }
    if (id >= B_PROW) { if (id - B_PROW < (int)g_presets.size()) openSetup(g_presets[id - B_PROW], id - B_PROW); return; }
    if (id >= B_PDEL) { g_delIdx = id - B_PDEL; g_dialog = D_DEL_PROFILE; dropEdits(); return; }
    if (id >= B_PREN) {
        if (id - B_PREN >= (int)g_profiles.size()) return;
        g_renameIdx = id - B_PREN;
        Names n = namesOf(g_profiles[g_renameIdx]);
        g_renameNames.clear();
        for (auto& l : g_langs) g_renameNames.push_back(n[l.code]);
        dropNameEdits(E_RENAME);
        g_note.clear();
        addNameEdits(E_RENAME, profileNameBoxes(g_renameIdx), g_renameNames);
        return;
    }
    if (id >= B_EX) { g_exercise = id - B_EX; return; }
    if (id >= B_RECENT) { if (id - B_RECENT < (int)g_recent.size()) pickExercise(g_recent[id - B_RECENT]); return; }
    if (id >= B_PROF) {  // who's training, from home's picker
        if (id - B_PROF >= (int)g_profiles.size()) return;
        pickProfile(g_profiles[id - B_PROF]);
        g_dialog = D_NONE;
        return;
    }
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
        int d = isTime(f) ? (up ? timeStep(v, true) : timeStep(v, false)) : 1;
        v = std::clamp(v + (up ? d : -d), lo, hi);
        return;
    }
    if (id >= B_MODE) {
        int m = id - B_MODE;
        if (m == kModes) openLiftSetup();
        else openSetup(defaultPlan((Mode)m), -1);
        return;
    }
    Session& se = g_run.session;
    switch (id) {
    case B_EXIT: g_dialog = D_EXIT; dropEdits(); return;
    case B_NO:
        g_dialog = D_NONE;
        if (g_screen == PROFILES) setScreen(PROFILES);  // the dialog took the text boxes away
        return;
    case B_EXERCISES: g_manPart = P_CHEST; setScreen(EXERCISES); return;
    case B_EQUIPMENT: setScreen(EQUIPMENT); return;
    case B_PICK_UP: g_pickLevel = 0; return;
    case B_PICK_ADD: {  // in the body part being looked at, if any
        Exercise e;
        e.own = true;
        e.part = g_screen == EXERCISES ? g_manPart : g_pickLevel == 1 ? g_pickPart : P_OTHER;
        openExEdit(e, g_screen);
        return;
    }
    case B_EX_SAVE: saveExEdit(); return;
    case B_DEL_EX_YES:
        if (g_delIdx >= 0 && g_delIdx < (int)g_exList.size() && g_exList[g_delIdx].own) {
            auto v = g_exList;
            if (v[g_delIdx].id == g_liftEx) g_liftEx.clear();
            v.erase(v.begin() + g_delIdx);
            if (saveExercises(v)) g_exList = v;
        }
        g_dialog = D_NONE;
        return;
    case B_SECS_DEC: case B_SECS_INC: se.secs = std::clamp(se.secs + (id == B_SECS_INC ? 5 : -5), 0, 3600); saveRun(); return;
    case B_HISTORY: setScreen(HISTORY); return;
    case B_PROGRESS: setScreen(PROGRESS); return;
    case B_PROFILE: g_profiles = listProfiles(); g_dialog = D_PROFILE; return;
    case B_PROFILES: g_profilesFrom = g_screen == SETTINGS ? SETTINGS : HOME; setScreen(PROFILES); return;
    case B_ADD_PROF: {
        Names n;
        wstring p = checkNames(g_newNames, L"", &n);
        if (p.empty()) return;
        g_profNames[p] = n;
        if (!addProfile(p) || !saveProfileNames(g_profNames)) g_note = tr(L"history.saveerr");
        else {
            g_profiles = listProfiles();
            for (size_t i = 0; i < g_langs.size(); i++) setEditText(E_PROFILE + (int)i, L"");
            g_note = tr(L"profiles.added", { profileName(p) });
        }
        return;
    }
    case B_REN_SAVE: {
        if (g_renameIdx < 0 || g_renameIdx >= (int)g_profiles.size()) return;
        Names n;
        wstring from = g_profiles[g_renameIdx], to = checkNames(g_renameNames, from, &n);
        if (to.empty()) return;
        if (from != to && !renameProfile(from, to)) { g_note = tr(L"history.saveerr"); return; }
        if (g_set.profile == from) pickProfile(to);
        g_profNames.erase(from);
        g_profNames[to] = n;
        bool saved = saveProfileNames(g_profNames);
        setScreen(PROFILES);
        if (!saved) g_note = tr(L"history.saveerr");
        return;
    }
    case B_REN_CANCEL: g_renameIdx = -1; dropNameEdits(E_RENAME); g_note.clear(); return;
    case B_DEL_PROF_YES:
        if (g_delIdx >= 0 && g_delIdx < (int)g_profiles.size()) {
            wstring p = g_profiles[g_delIdx];
            if (!deleteProfile(p)) { setScreen(PROFILES); g_note = tr(L"history.saveerr"); return; }
            if (g_set.profile == p) pickProfile(kGuest);
            if (g_profNames.erase(p)) saveProfileNames(g_profNames);  // left behind if it fails, unseen until a profile has its id
        }
        setScreen(PROFILES);
        return;
    case B_DEL_ENTRY: g_dialog = D_DEL_ENTRY; return;
    case B_DEL_ENTRY_YES:
        if (g_entry >= 0 && g_entry < (int)g_hist.size() && !deleteEntry(g_set.profile, g_hist[g_entry].when)) { g_dialog = D_NONE; return; }
        setScreen(HISTORY);
        return;
    case B_UPD_YES: updateInstall(); return;
    case B_UPD_NO: g_updateIgnored = true; return;
    case B_UPD_CHECK: g_updateIgnored = false; updateCheck(g_exeDir, false); return;
    case B_EXIT_YES: PostQuitMessage(0); return;
    case B_SETTINGS: setScreen(SETTINGS); return;
    case B_PRESETS: setScreen(PRESETS); return;
    case B_BACK:
        if (g_screen == SETUP && g_presetIdx >= 0) setScreen(PRESETS);
        else if (g_screen == LIFT_SETUP && g_run.kind == Running::STRENGTH) setScreen(LIFT);
        else if (g_screen == ENTRY || g_screen == PROGRESS) setScreen(HISTORY);
        else if (g_screen == PROFILES) setScreen(g_profilesFrom);
        else if (g_screen == EX_EDIT) setScreen(g_exFrom);
        else if (g_screen == EXERCISES || g_screen == EQUIPMENT) setScreen(SETTINGS);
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
    case B_RESTART:
        if (!t.done()) recordWorkout(false);  // restarted part way: what was done still counts
        startWorkout(g_run.plan);
        return;
    case B_END:
        recordWorkout(false);
        g_run.kind = Running::NONE;
        clearRunning();
        if (g_run.plan.mode == Mode::Rest) openSetup(defaultPlan(Mode::Rest), -1); else setScreen(HOME);
        return;
    case B_ROUND: g_run.amrapRounds++; saveRun(); return;
    case B_LAP: g_run.laps.push_back(t.inStep(now)); saveRun(); return;
    case B_H24: case B_H12: g_set.h24 = id == B_H24; saveSettings(g_set); return;
    case B_KG: case B_LB: g_set.lb = id == B_LB; saveSettings(g_set); return;
    case B_SPEECH: g_set.speech = !g_set.speech; saveSettings(g_set); return;
    case B_SPEECH_OFF: g_set.speech = false; saveSettings(g_set); return;
    case B_SETDONE: setDone(); return;
    case B_REST_SKIP: t.skip(now); advanced(); return;
    case B_REST_ADD: if (auto* s = t.cur()) { t.steps[t.idx].secs = s->secs + 30; g_run.plan.work = t.steps[t.idx].secs; stepChanged(); saveRun(); } return;
    case B_REPS_DEC: case B_REPS_INC: se.reps = std::clamp(se.reps + (id == B_REPS_INC ? 1 : -1), 0, 999); saveRun(); return;
    case B_KG_DEC: case B_KG_INC: {  // 2.5 kg or 5 lb a tap, in the unit shown
        double d = g_set.lb ? 5 : 2.5;
        se.kg = weightKg(std::clamp(shownWeight(se.kg, g_set.lb) + (id == B_KG_INC ? d : -d), 0.0, 999.0), g_set.lb);
        saveRun();
        return;
    }
    case B_NEXT_LIFT: {  // back to the finished exercise's body part, for another from the same group
        const Exercise* e = findEx(se.lifts.back().id);
        openLiftSetup();
        if (e) { g_pickLevel = 1; g_pickPart = e->part; }
        return;
    }
    case B_FINISH: endSession(); return;
    case B_ONE_MORE:  // one set more than planned, after the usual rest
        se.lifts.back().sets++;
        if (se.lifts.back().rest > 0) startRest(se.lifts.back().rest);
        saveRun();
        return;
    case B_END_SESSION: g_dialog = D_END_SESSION; return;
    case B_END_YES: endSession(); return;
    }
}
// The id of the scrolling list at (x, y) with more than fits, or -1.
static int areaAt(float x, float y) {
    for (auto a = g_areas.rbegin(); a != g_areas.rend(); ++a)
        if (a->max > 0 && x >= a->r.left && x <= a->r.right + 16 && y >= a->r.top && y <= a->r.bottom) return a->id;
    return -1;
}
static void scrollTo(int id, float off) {
    for (auto& a : g_areas)
        if (a.id == id) g_offs[id] = std::clamp(off, 0.f, a.max);
    // a text box is a window over the drawing and can't scroll with its row, so renaming stops
    if (g_screen == PROFILES && id == SC_PROFILES && g_renameIdx >= 0) { g_renameIdx = -1; dropNameEdits(E_RENAME); }
}
static void onEditChange(int id, const wstring& s) {
    if (id == E_PLAN && s != planName(g_plan)) { g_plan.name = s; g_plan.key.clear(); }
    else if (id == E_STEP && g_selStep >= 0 && g_selStep < (int)g_plan.custom.size()) g_plan.custom[g_selStep].name = s;
    else if (id >= E_RENAME && id - E_RENAME < (int)g_renameNames.size()) g_renameNames[id - E_RENAME] = s;
    else if (id >= E_PROFILE && id - E_PROFILE < (int)g_newNames.size()) g_newNames[id - E_PROFILE] = s;
    else if (id == E_EXNAME) g_exEdit.name = s;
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
        if (msg == WM_POINTERUPDATE) {  // drag to scroll a list; a drag is never a tap
            if (g_dragArea < 0) return 0;
            if (std::fabs(y - g_dragY) > 12) g_pressed = B_NONE;
            if (g_pressed == B_NONE) scrollTo(g_dragArea, g_dragOff - (y - g_dragY));
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        int id = B_NONE;
        for (auto& h : g_hits)
            if (x >= h.r.left && x <= h.r.right && y >= h.r.top && y <= h.r.bottom) id = h.id;
        if (msg == WM_POINTERDOWN) {
            g_pressed = id;
            g_dragArea = areaAt(x, y);
            g_dragY = y;
            g_dragOff = g_dragArea < 0 ? 0 : g_offs[g_dragArea];
            if (!g_edits.empty()) SetFocus(hwnd);  // a tap outside the text boxes ends typing
        } else {
            int pressed = g_pressed;
            g_pressed = B_NONE;
            g_dragArea = -1;
            if (id != B_NONE && id == pressed) onButton(id);
        }
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    case WM_MOUSEWHEEL:
    case WM_POINTERWHEEL: {  // a mouse wheel scrolls the list under the pointer
        POINT p = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        ScreenToClient(hwnd, &p);
        int a = areaAt((p.x - g_ox) / g_scale, (p.y - g_oy) / g_scale);
        if (a >= 0) scrollTo(a, g_offs[a] - GET_WHEEL_DELTA_WPARAM(wp) / (float)WHEEL_DELTA * 80);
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
// Seven weeks of Jack's workouts, for the history shots. Written to the --data folder; the same each time.
static void seedHistory() {
    addProfile(L"Jack");
    addProfile(L"Mei");
    g_set.profile = L"Jack";
    const long long day = 86400000, now = wallMs();
    for (int i = 0; i < 8; i++) {  // strength every 6 days, the bench going up
        Entry e;
        e.when = now - (1 + (7 - i) * 6) * day - 3 * 3600000;
        e.secs = 2700 + i * 60;
        e.strength = true;
        e.lifts = { { L"Bench press", 3, 120, L"bench_press" }, { L"Squat", 3, 150, L"squat" }, { L"Plank", 2, 60, L"plank", ExKind::Hold } };
        static const double bench[8] = { 50, 52.5, 52.5, 55, 57.5, 57.5, 60, 62.5 };
        for (int s = 0; s < 3; s++) e.log.push_back({ 0, 8, bench[i] });
        for (int s = 0; s < 3; s++) e.log.push_back({ 1, 5, 80 + 2.5 * i });
        for (int s = 0; s < 2; s++) e.log.push_back({ 2, 0, 0, 45 + 5 * i });
        saveEntry(L"Jack", e);
    }
    for (int i = 0; i < 6; i++) {  // Tabata between them
        Entry e;
        e.when = now - (3 + i * 6) * day - 10 * 3600000;
        e.plan = builtinPresets()[0];
        e.secs = totalSecs(expand(e.plan));
        e.rounds = 8;
        saveEntry(L"Jack", e);
    }
    Entry a;  // this morning's AMRAP, ended early
    a.when = now - 9 * 3600000;
    a.plan = builtinPresets()[2];
    a.secs = 14 * 60 + 25;
    a.rounds = 6;
    a.finished = false;
    saveEntry(L"Jack", a);
}
// Lots of everything, to see long lists scroll: 14 profiles, 12 more leg exercises, a session of 9 exercises, and a
// stopwatch with 20 laps. Use a fresh --data folder: your own exercises are added again each time.
static void seedLong() {
    seedHistory();
    for (int i = 1; i <= 12; i++) addProfile(L"Lifter " + std::to_wstring(i));
    for (int i = 1; i <= 12; i++) {
        Exercise e;
        e.own = true;
        e.id = newExerciseId(g_exList);
        e.name = L"Leg move " + std::to_wstring(i);
        e.part = P_LEGS;
        g_exList.push_back(e);
    }
    saveExercises(g_exList);
    Entry big;
    big.when = wallMs() - 3600000;
    big.secs = 4000;
    big.strength = true;
    for (int i = 0; i < 9; i++) {
        const Exercise& x = g_exList[i * 4];
        big.lifts.push_back({ exName(x), 3, 90, x.id, x.kind });
        for (int s = 0; s < 3; s++) big.log.push_back({ i, 10, 20.0 + i * 5, x.kind == ExKind::Hold ? 40 : 0 });
    }
    saveEntry(L"Jack", big);
    Entry sw;
    sw.when = wallMs() - 2 * 3600000;
    sw.plan = defaultPlan(Mode::Stopwatch);
    sw.secs = 1500;
    for (int i = 1; i <= 20; i++) sw.laps.push_back(i * 75000LL);
    saveEntry(L"Jack", sw);
}
static int shot(const wstring& name, const wchar_t* file) {
    g_shot = true;
    g_fakeNow = 1000000;
    SYSTEMTIME lt = { 2026, 11, 0, 29, 18, 25 }, ut;  // as the clock shows, in this PC's time zone
    FILETIME ft;
    TzSpecificLocalTimeToSystemTime(nullptr, &lt, &ut);
    SystemTimeToFileTime(&ut, &ft);
    g_fakeWall = (long long)(((unsigned long long)ft.dwHighDateTime << 32 | ft.dwLowDateTime) / 10000);
    auto at = [](double secs) { g_fakeNow = 1000000 + (long long)(secs * 1000); timerTick(); };
    auto lifting = [](int sets) {
        g_set.profile = L"Jack";
        g_liftEx = L"bench_press";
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
    else if (name == L"lift-setup") { seedHistory(); openLiftSetup(); pickExercise(L"bench_press"); }
    else if (name == L"lift-parts") { seedHistory(); openLiftSetup(); }
    else if (name == L"lift-legs") { seedHistory(); openLiftSetup(); g_pickLevel = 1; g_pickPart = P_LEGS; pickExercise(L"squat"); }
    else if (name == L"lift-hold") {
        seedHistory();
        g_liftEx = L"plank";
        g_liftSets = 3;
        startLift();
        setDone(); g_run.timer.skip(nowMs()); advanced();
    } else if (name == L"exercises") { g_manPart = P_LEGS; g_exList[13].hidden = true; setScreen(EXERCISES); }
    else if (name == L"ex-edit") { Exercise e; e.own = true; e.name = L"Sled push"; e.part = P_LEGS; openExEdit(e, EXERCISES); }
    else if (name == L"equipment") { g_set.equipMissing = EQ_CABLE | EQ_DIP; setScreen(EQUIPMENT); }
    else if (name == L"lift") lifting(1);
    else if (name == L"lift-heavy") { lifting(1); g_run.session.reps = 999; g_run.session.kg = 997.5; }  // the widest values
    else if (name == L"lift-rest") { lifting(1); setDone(); at(22); }
    else if (name == L"lift-done") lifting(4);
    else if (name == L"lift-more") { lifting(4); onButton(B_ONE_MORE); at(30); }  // resting before a 5th set of 4
    else if (name == L"lift-more-done") {  // the 5th set done: complete again, with +1 set again
        lifting(4);
        onButton(B_ONE_MORE); g_run.timer.skip(nowMs()); advanced(); setDone();
    } else if (name == L"lift-next") { lifting(4); onButton(B_NEXT_LIFT); }  // back at Chest, the bench's part
    else if (name == L"lift-summary") {
        lifting(4);
        g_liftEx = L"squat";
        startLift();
        g_run.session.kg = 80;
        for (int i = 0; i < 3; i++) { setDone(); g_run.timer.skip(nowMs()); advanced(); }
        endSession();
    } else if (name == L"exit") { setScreen(HOME); g_dialog = D_EXIT; }
    else if (name == L"picker") { seedHistory(); setScreen(HOME); g_profiles = listProfiles(); g_dialog = D_PROFILE; }
    else if (name == L"history") { seedHistory(); setScreen(HISTORY); }
    else if (name == L"entry" || name == L"entry-strength") {
        seedHistory();
        setScreen(HISTORY);
        g_entry = 0;  // the AMRAP; else the newest strength session
        while (name == L"entry-strength" && g_entry + 1 < (int)g_hist.size() && !g_hist[g_entry].strength) g_entry++;
        setScreen(ENTRY);
    } else if (name == L"progress") {
        seedHistory(); setScreen(HISTORY); setScreen(PROGRESS);
        for (int i = 0; i < (int)g_exercises.size(); i++) if (g_exercises[i] == L"squat") g_exercise = i;
    }
    else if (name == L"profiles") { seedHistory(); setScreen(PROFILES); }
    else if (name == L"profiles-rename") {  // Mei has a Chinese name, and Jack is being renamed
        seedHistory();
        g_profNames[L"Mei"] = { { L"en", L"Mei" }, { L"zh-Hans", L"梅" } };
        setScreen(PROFILES);
        g_newNames.back() = L"小明";
        onButton(B_PREN + 1);
    }
    else if (name == L"long-profiles") { seedLong(); setScreen(PROFILES); g_offs[SC_PROFILES] = 300; }
    else if (name == L"long-picker") { seedLong(); setScreen(HOME); g_profiles = listProfiles(); g_dialog = D_PROFILE; }
    else if (name == L"long-recent") { seedLong(); openLiftSetup(); pickExercise(L"squat"); }
    else if (name == L"long-legs") { seedLong(); openLiftSetup(); g_pickLevel = 1; g_pickPart = P_LEGS; g_offs[SC_PICK] = 120; }
    else if (name == L"long-entry" || name == L"long-laps") {
        seedLong();
        setScreen(HISTORY);
        g_entry = name == L"long-entry" ? 0 : 1;  // the 9-exercise session (an hour ago); else the stopwatch
        setScreen(ENTRY);
        g_offs[SC_LIST] = 200;
    } else if (name == L"long-history") { seedLong(); setScreen(HISTORY); g_offs[SC_LIST] = 400; }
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
    g_profNames = loadProfileNames();
    {   // history from before exercises had ids gets them, matched by name in every language
        std::map<wstring, wstring> names;
        for (auto& l : g_langs)
            for (auto& [k, v] : langStrings(g_langDir, l.code)) if (k.compare(0, 3, L"ex.") == 0) names[lower(v)] = k.substr(3);
        linkLifts(names);
        g_exList = loadExercises();
    }
    g_set = loadSettings();
    g_set.digit = std::clamp(g_set.digit, 0, 5);
    if (!hasProfile(g_set.profile)) g_set.profile = kGuest;  // deleted by hand, or a hand-edited settings file
    for (auto& p : listProfiles()) if (!_wcsicmp(p.c_str(), g_set.profile.c_str())) g_set.profile = p;  // as the file is named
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
    wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1));  // version.rc; the small one comes from the same resource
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
            if (g_run.timer.done()) { recordWorkout(true); clearRunning(); setScreen(g_run.plan.mode == Mode::Rest ? HOME : DONE); }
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

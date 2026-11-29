// Speech louder than the voice's own 100%: a gain, then a limiter so the peaks don't clip.
#pragma once
#include <algorithm>
#include <cmath>
#include <vector>

// Voice volume 1-10: 5 is the voice as Windows speaks it, and each step is 3 dB.
inline double voiceGain(int vol) { return std::pow(10.0, (std::clamp(vol, 1, 10) - 5) * 3 / 20.0); }

// Instant attack, so nothing passes the ceiling; 80 ms release, so quiet parts come back up smoothly.
inline void louder(std::vector<short>& pcm, double gain, int rate) {
    const double ceiling = 32000, release = std::exp(-1.0 / (0.08 * rate));
    double g = 1;
    for (auto& s : pcm) {
        double x = s * gain, need = std::abs(x) > ceiling ? ceiling / std::abs(x) : 1;
        g = need < g ? need : need + (g - need) * release;
        s = (short)std::clamp(x * g, -32767.0, 32767.0);
    }
}

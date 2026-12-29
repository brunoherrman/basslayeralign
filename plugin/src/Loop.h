// The last four bars, stored by song position, so any two copies of the plugin can be laid over each other
#pragma once
#include <juce_audio_utils/juce_audio_utils.h>

namespace loudness_filters
{
inline std::array<double, 5> shelf (double sr) { const double w = std::tan (3.14159265358979 * 1681.974450955533 / sr), Q = 0.7071752369554196, Vh = std::pow (10.0, 3.999843853973347 / 20), Vb = std::pow (Vh, 0.4996667741545416), a = 1 + w / Q + w * w; return { (Vh + Vb * w / Q + w * w) / a, 2 * (w * w - Vh) / a, (Vh - Vb * w / Q + w * w) / a, 2 * (w * w - 1) / a, (1 - w / Q + w * w) / a }; }
inline std::array<double, 5> high (double sr) { const double w = std::tan (3.14159265358979 * 38.13547087602444 / sr), Q = 0.5003270373238773, a = 1 + w / Q + w * w; return { 1, -2, 1, 2 * (w * w - 1) / a, (1 - w / Q + w * w) / a }; }
}

struct Loop
{
    static constexpr double beats = 16;
    std::vector<float> ch[5]; std::vector<uint8_t> filled; // layer L R, bass L R, untouched layer (mono). A kick tap uses the first two
    std::atomic<int> len { 0 }; std::atomic<int> bar { 0 }; double rate = 0; int at = -1; double nextPpq = -1;

    void prepare (double sr) { rate = sr; const auto cap = (size_t) (sr * beats * 60 / 80); for (auto& c : ch) c.assign (cap, 0.0f); filled.assign (cap / 256 + 1, 0); len = 0; at = -1; nextPpq = -1; }
    void setTempo (double bpm) { const int n = (int) std::lround (beats * 60 / juce::jmax (1.0, bpm) * rate); const int ok = n <= (int) ch[0].size() ? n : 0; if (ok != len) { std::fill (filled.begin(), filled.end(), (uint8_t) 0); len = ok; at = -1; } }
    // call once per block with the song position of its first sample
    bool seek (double ppq, double step, int n)
    {
        const int L = len; if (L == 0 || ppq < 0) { at = -1; return false; }
        if (at < 0 || std::abs (ppq - nextPpq) > 0.002) at = (int) std::lround (std::fmod (ppq, beats) / beats * L) % L;
        nextPpq = ppq + step * n; bar = (int) (std::floor (ppq / beats) * 4) + 1; return true;
    }
    void put (float a, float b, float c, float d, float dry = 0) { const auto i = (size_t) at; ch[0][i] = a; ch[1][i] = b; ch[2][i] = c; ch[3][i] = d; ch[4][i] = dry; filled[i >> 8] = 1; if (++at >= len) at = 0; }
    // integrated loudness (BS.1770, gated) of a mix of channels, and its peak
    template <typename F> std::pair<float, float> loudness (F&& sample, int sides) const
    {
        const int n = len, hop = (int) (rate * 0.1); if (n < hop * 5) return { -99.0f, -99.0f }; std::vector<double> e ((size_t) (n / hop), 0.0); float peak = 0;
        auto pre = loudness_filters::shelf (rate), rlb = loudness_filters::high (rate);
        for (int c = 0; c < sides; ++c) { double z[4] {}; for (int i = 0; i < (int) e.size() * hop; ++i) { const float x = sample (c, (size_t) i); peak = juce::jmax (peak, std::abs (x)); const double a = pre[0] * x + z[0]; z[0] = pre[1] * x - pre[3] * a + z[1]; z[1] = pre[2] * x - pre[4] * a; const double b = rlb[0] * a + z[2]; z[2] = rlb[1] * a - rlb[3] * b + z[3]; z[3] = rlb[2] * a - rlb[4] * b; e[(size_t) (i / hop)] += b * b / hop * (sides == 1 ? 2 : 1); } }
        std::vector<double> w; for (size_t i = 0; i + 3 < e.size(); ++i) w.push_back ((e[i] + e[i + 1] + e[i + 2] + e[i + 3]) / 4);
        auto mean = [&] (double gate) { double s = 0; int k = 0; for (auto x : w) if (x > gate) { s += x; ++k; } return k ? s / k : 0.0; }; const double m = mean (1.1724653e-7), g = mean (juce::jmax (1.1724653e-7, m * 0.1));
        return { g > 0 ? (float) (-0.691 + 10 * std::log10 (g)) : -99.0f, juce::Decibels::gainToDecibels (peak, -99.0f) };
    }
    bool any() const { for (auto f : filled) if (f) return true; return false; }
};

// every copy of the plugin in the same Live set shares this
struct KickHub { juce::SpinLock lock; std::shared_ptr<Loop> kick; const void* owner = nullptr;
    std::shared_ptr<Loop> get() { const juce::SpinLock::ScopedLockType l (lock); return kick; }
    void offer (const void* who, std::shared_ptr<Loop> x) { const juce::SpinLock::ScopedLockType l (lock); kick = std::move (x); owner = who; }
    void retire (const void* who) { const juce::SpinLock::ScopedLockType l (lock); if (owner == who) { kick = nullptr; owner = nullptr; } } };

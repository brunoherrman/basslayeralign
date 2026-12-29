// Ceiling: a look-ahead limiter on the layer, keyed by the sum. Where bass + layer would stand taller than the bass
// ever does alone, the layer gives way for a few milliseconds. The bass itself is never touched.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace la
{
class Ceiling
{
public:
    void prepare (double sr, bool on)
    {
        W = on ? std::max (8, (int) std::lround (0.004 * sr)) : 0; int n = 1; while (n < 2 * W + 4) n <<= 1; mask = n - 1; for (auto& d : dl) d.assign ((size_t) n, 0.0f); need.assign ((size_t) n, 1.0f); held.assign ((size_t) n, 1.0f);
        fall = (float) std::pow (10.0, -0.25 / 20 / sr); back = (float) (1 - std::exp (-1 / (0.050 * sr))); wet = 0; wetStep = (float) (1 / (0.020 * sr)); reset();
    }
    void reset() { t = 0; for (auto& d : dl) std::fill (d.begin(), d.end(), 0.0f); std::fill (need.begin(), need.end(), 1.0f); std::fill (held.begin(), held.end(), 1.0f); sum = W; rel = 1; } // the bass's own peak stays known from pass to pass
    int getLatency() const { return W; }
    void hear (float l, float r) { peak = std::max (peak * fall, std::max (std::abs (l), std::abs (r))); } // bass as it comes in, ahead of the layer
    // p: layer, b: the bass at the same moment
    void process (float* const* p, int ch, const float* const* b, int n, bool active)
    {
        if (W == 0) return;
        for (int i = 0; i < n; ++i, ++t)
        {
            float g = 1; const float top = peak * 1.06f;
            if (top > 2e-3f) for (int c = 0; c < ch; ++c) { const float x = p[c][i], y = b[c][i], s = x + y; if (std::abs (s) > top && std::abs (x) > 1e-6f) g = std::min (g, std::clamp (((s > 0 ? top : -top) - y) / x, 0.25f, 1.0f)); }
            for (int c = 0; c < ch; ++c) dl[c][(size_t) (t & mask)] = p[c][i];
            need[(size_t) (t & mask)] = g; float m = 1; if (g < 1) low = t; if (t - low <= W) for (int k = 0; k <= W; ++k) m = std::min (m, need[(size_t) ((t - k) & mask)]);
            rel = m < rel ? m : rel + (m - rel) * back; if (rel > 0.99999f) rel = 1; // held, then let go slowly
            sum += rel - held[(size_t) ((t - W) & mask)]; held[(size_t) (t & mask)] = rel; if (rel == 1 && ++ones > 2 * W) sum = W; else if (rel != 1) ones = 0;
            wet = active ? std::min (1.0f, wet + wetStep) : std::max (0.0f, wet - wetStep); const float q = 1 + ((float) (sum / W) - 1) * wet;
            for (int c = 0; c < ch; ++c) { const float x = dl[c][(size_t) ((t - W) & mask)]; p[c][i] = q == 1.0f ? x : x * q; }
        }
    }
private:
    int W = 0, ones = 0; int64_t mask = 0, t = 0, low = -1000000; std::vector<float> dl[2], need, held; double sum = 0; float peak = 0, fall = 1, back = 0, rel = 1, wet = 0, wetStep = 0;
};
} // namespace la

// Tunes every hit of the layer to the bass, before anything else happens to it. No JUCE in here.
// Each hit is replayed slightly faster or slower (like Re-Pitch), starting exactly on time, so attacks stay put.
//   fine : removes the detune but keeps the interval, so a fifth stays a fifth
//   note : moves the hit onto the note of the bass, octaves ignored
#pragma once
#include "Engine.h"

namespace la
{
class Tuner
{
public:
    enum Mode { off, fine, note };

    void prepare (double sampleRate, bool active)
    {
        sr = sampleRate; D = std::max (1, (int) std::lround (sr / 2756.25)); lowRate = sr / D; latency = active ? (int) std::ceil (0.17 * lowRate) * D : 0;
        size = 1; while (size < (int) (1.2 * sr)) size <<= 1;
        for (auto& r : m) r.assign ((size_t) size, 0.0f); b.assign ((size_t) size, 0.0f); lowM.assign (kLow, 0.0f); lowB.assign (kLow, 0.0f);
        const int half = 12 * D; fir.resize ((size_t) (2 * half + 1)); double sum = 0; for (int i = 0; i <= 2 * half; ++i) { const int t = i - half; const double f = 900 / sr; fir[(size_t) i] = (t ? std::sin (2 * kPi * f * t) / (kPi * t) : 2 * f) * (0.54 - 0.46 * std::cos (kPi * i / half)); sum += fir[(size_t) i]; } for (auto& x : fir) x /= sum;
        for (int p = 0; p <= kPhases; ++p) for (int k = 0; k < kTaps; ++k) { const double x = k - (kTaps / 2 - 1) - (double) p / kPhases; const double w = std::abs (x) < kTaps / 2 ? std::cos (kPi * x / kTaps) : 0; kernel[(size_t) p][(size_t) k] = (float) ((std::abs (x) < 1e-9 ? 1.0 : std::sin (kPi * x) / (kPi * x)) * w * w); }
        { const double w = std::tan (kPi * 130 / sr), Q = 0.7071, a = 1 + w / Q + w * w; hpK[0] = 1 / a; hpK[1] = -2 / a; hpK[2] = 1 / a; hpK[3] = 2 * (w * w - 1) / a; hpK[4] = (1 - w / Q + w * w) / a; }
        reset();
    }
    void reset() { s = 0; hits.clear(); hits.push_back ({}); now = 0; fast = slow = eM = eB = up = valley = 0; refH = 1e-9; for (auto& q : hp) q[0] = q[1] = 0; refM = refB = 1e-7; lastOn = -1000000; quietSince = 0; open = over = false; pos = 0; rate = 1; oldPos = 0; oldRate = 1; fade = 0; for (auto& r : m) std::fill (r.begin(), r.end(), 0.0f); std::fill (b.begin(), b.end(), 0.0f); }
    int getLatency() const { return latency; }

    void process (float* const* main, int ch, float* side, int n, Mode mode)
    {
        if (latency == 0) return;
        for (int i = 0; i < n; ++i)
        {
            const auto w = (size_t) (s & (size - 1)); for (int c = 0; c < 2; ++c) m[c][w] = main[std::min (c, ch - 1)][i]; b[w] = side[i];
            const double x = 0.5 * (m[0][w] + m[1][w]); { double y = x; for (auto& q : hp) { const double o = hpK[0] * y + q[0]; q[0] = hpK[1] * y - hpK[3] * o + q[1]; q[1] = hpK[2] * y - hpK[4] * o; y = o; } listen (x * x, y * y, (double) side[i] * side[i]); }
            if (s % D == 0) lowTick (s / D);
            const int64_t u = s - latency;
            while (now + 1 < (int) hits.size() && hits[(size_t) now + 1].start <= u) { ++now; if (pos != (double) u) { oldPos = pos; oldRate = rate; oldGain = lastTail; fade = fadeLen(); } pos = (double) u; rate = ratio (hits[(size_t) now], mode); if (now > 12) { hits.erase (hits.begin(), hits.begin() + 8); now -= 8; } }
            const double want = ratio (hits[(size_t) now], mode); rate += (want - rate) * 0.0012; if (std::abs (rate - want) < 1e-6) rate = want;
            if (pos > (double) (s - kTaps) || pos < (double) (s - 3 * latency)) { oldPos = std::min (pos, (double) (s - kTaps)); oldRate = 1; oldGain = lastTail; fade = 2 * fadeLen(); pos = (double) u; } // a very long note ran out of room
            const float f = fade > 0 ? (float) fade / (float) std::max (fade, fadeLen()) : 0; const float g = f > 0 ? 0.5f - 0.5f * std::cos ((float) kPi * f) : 0;
            // a hit that is played faster must not run into the attack of the next one
            const double end = now + 1 < (int) hits.size() ? (double) hits[(size_t) now + 1].start : 1e18; const float tail = pos == (double) u ? 1.0f : (float) std::clamp ((end - pos) / fadeLen(), 0.0, 1.0);
            for (int c = 0; c < ch; ++c) { float a = at (m[c], pos); if (tail < 1) a *= tail; main[c][i] = g > 0 ? a + (at (m[c], oldPos) * oldGain - a) * g : a; } lastTail = tail;
            side[i] = u >= 0 ? b[(size_t) (u & (size - 1))] : 0.0f; pos += rate; if (fade > 0) { --fade; oldPos += oldRate; } ++s;
        }
    }

private:
    static constexpr int kLow = 4096, kTaps = 16, kPhases = 256;
    struct Hit { int64_t start = -1; std::array<float, 24> read {}; int reads = 0; float cents = 0; bool sure = false; };
    double sr = 44100, lowRate = 2756.25; int D = 16, latency = 0, size = 1; std::vector<float> m[2], b, lowM, lowB; std::vector<double> fir; std::array<std::array<float, kTaps>, kPhases + 1> kernel {};
    int64_t s = 0, lastOn = 0, quietSince = 0; std::vector<Hit> hits; int now = 0; double fast = 0, slow = 0, eM = 0, eB = 0, refM = 0, refB = 0; double up = 0, valley = 0, refH = 0, hp[2][2] {}, hpK[5] {}; bool open = false, over = false; double pos = 0, rate = 1, oldPos = 0, oldRate = 1; float oldGain = 1, lastTail = 1; int fade = 0;
    int fadeLen() const { return (int) (0.004 * sr); }

    static double ratio (const Hit& h, Mode mode)
    {
        if (mode == off || ! h.sure) return 1; float c = h.cents; if (mode == fine && std::abs (c) > 75) c -= 100 * std::round (c / 100); return std::abs (c) < 3 ? 1.0 : std::pow (2.0, -c / 1200.0);
    }
    float at (const std::vector<float>& r, double p) const
    {
        const auto k = (int64_t) std::floor (p); if (k < 0) return 0; const double f = p - (double) k; if (f == 0) return r[(size_t) (k & (size - 1))];
        const auto& h = kernel[(size_t) std::lround (f * kPhases)]; float y = 0; for (int i = 0; i < kTaps; ++i) y += h[(size_t) i] * r[(size_t) ((k + i - (kTaps / 2 - 1)) & (size - 1))]; return y;
    }
    void listen (double x, double h, double y) // finds where hits start: a sharp attack, or sound coming out of silence
    {
        auto k = [this] (double t) { return 1 - std::exp (-1 / (t * sr)); }; static thread_local double rateFor = 0, k2 = 0, k50 = 0, k15 = 0, k4 = 0, k30 = 0, dec = 0; if (rateFor != sr) { rateFor = sr; k2 = k (0.002); k50 = k (0.05); k15 = k (0.015); k4 = k (0.004); k30 = k (0.030); dec = std::pow (10.0, -0.15 / sr); }
        fast += k2 * (x - fast); slow += k50 * (x - slow); eM = x > eM ? x : eM + k15 * (x - eM); eB += k15 * (y - eB); refM = std::max (refM * dec, fast); refB = std::max (refB * dec, eB);
        up += k4 * (h - up); valley = up < valley ? up : valley + k30 * (up - valley); refH = std::max (refH * dec, up);
        const bool o = up > 5 * valley && up > refH * 0.004 && up > 1e-8; bool hit = o && ! over; over = o; // louder than the dip just before it
        if (eM > refM * 2.5e-4 && eM > 1e-7) { if (! open && s - quietSince > (int64_t) (0.012 * sr)) hit = true; open = true; } else { if (open) quietSince = s; open = false; }
        if (hit && s - lastOn > (int64_t) (0.07 * sr)) { lastOn = s; Hit h; h.start = std::max<int64_t> (0, s - (int64_t) (0.003 * sr)); hits.push_back (h); }
    }
    void lowTick (int64_t n)
    {
        const int half = 12 * D; double x = 0, y = 0; for (int i = 0; i <= 2 * half; ++i) { const auto k = (size_t) ((s - i) & (size - 1)); x += fir[(size_t) i] * 0.5 * (m[0][k] + m[1][k]); y += fir[(size_t) i] * b[k]; }
        const int64_t c = n - 12; if (c < 0) return; lowM[(size_t) (c & (kLow - 1))] = (float) x; lowB[(size_t) (c & (kLow - 1))] = (float) y; constexpr int N = 160; const int64_t from = c - N + 1; if (n % 12 != 0 || from < 0) return;
        auto& h = hits.back(); if (h.start < 0 || h.reads >= 24 || from * D < h.start + (int64_t) (0.018 * sr)) return;
        double pm = 0, pb = 0; for (int i = 0; i < N; ++i) { const auto k = (size_t) ((from + i) & (kLow - 1)); pm += lowM[k] * lowM[k]; pb += lowB[k] * lowB[k]; } if (pm / N < refM * 2e-4 || pb / N < refB * 0.01) return;
        const float fb = Engine::pitch ([this] (int64_t k) { return lowB[(size_t) (k & (kLow - 1))]; }, from, N, true, lowRate); if (fb <= 0) return; const float fl = Engine::pitch ([this] (int64_t k) { return lowM[(size_t) (k & (kLow - 1))]; }, from, N, false, lowRate); if (fl <= 0) return;
        float v = 1200 * std::log2 (fl / fb); v -= 1200 * std::round ((v - (h.reads > 0 ? h.read[0] : 0.0f)) / 1200); h.read[(size_t) h.reads++] = v;
        auto t = h.read; std::sort (t.begin(), t.begin() + h.reads); float mid = t[(size_t) h.reads / 2]; int agree = 0; for (int i = 0; i < h.reads; ++i) agree += std::abs (h.read[(size_t) i] - mid) < 25; h.sure = h.reads >= 2 && agree * 2 > h.reads; mid -= 1200 * std::round (mid / 1200); h.cents = mid;
    }
};
} // namespace la

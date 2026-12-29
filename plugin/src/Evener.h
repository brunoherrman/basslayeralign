// Evener: clean volume levelling for the bass itself.
// One fixed gain per note, changed only in the gap before the next note. No filter, so the phase stays;
// no gain movement inside a note, so the tone stays. It looks ahead inside the engine's own delay.
#pragma once
#include "Engine.h"

namespace la
{
class Evener
{
public:
    struct Note { int64_t t = 0, end = 0; float level = -99, gainDb = 0; };
    Log<Note, 64> notes;                     // for the editor, times in samples
    std::atomic<float> nowDb { 0 };

    // latency: delay in samples between process() and apply() for the same sound
    void prepare (double sampleRate, int latency)
    {
        sr = sampleRate; hop = std::max (1, (int) std::lround (sr / 1000)); lat = latency; K1 = K2 = {}; design(); reset();
    }
    void reset() // what was learned about the song's level stays, so every pass and every export starts right
    {
        s = u = 0; acc = accK = 0; for (auto& x : p) x = 0; for (auto& x : pk) x = 0; for (auto& x : g) x = 0; ref = -99; open = false; on = -100000; crest = 99; cur = 0; done = -1; notes.clear(); nowDb = 0; last = 1; K1 = K2 = {};
    }
    int64_t heard() const { return s; }
    float target() const { return goal.load(); }
    void  setTarget (float x) { goal.store (x); }

    void listen (float x) // the incoming bass, before the delay
    {
        const float k = K2.run (K1.run (x, c1), c2); acc += (double) x * x; accK += (double) k * k;
        if (++s % hop == 0) { step (s / hop - 1, acc / hop, accK / hop); acc = accK = 0; }
    }
    float gain() // for the next delayed sample
    {
        const int64_t v = u++ - lat; if (v < 0) return 1;
        const int64_t i = v / hop; const float f = (float) (v % hop) / (float) hop, a = g[idx (i)], b = g[idx (i + 1)], d = a + (b - a) * f; if (v % hop == 0) nowDb.store (d, std::memory_order_relaxed);
        return d == 0 ? 1.0f : std::pow (10.0f, d / 20);
    }

private:
    static constexpr int N = 4096, kLook = 170, kRamp = 20, /* ms */ kWin = 40; // all in milliseconds
    static constexpr float kFree = 0.75f; // dB
    static size_t idx (int64_t i) { return (size_t) (i & (N - 1)); }
    struct Bi { double a = 0, b = 0; float run (float x, const double* k) { const double y = k[0] * x + a; a = k[1] * x - k[3] * y + b; b = k[2] * x - k[4] * y; return (float) y; } } K1, K2;
    double sr = 44100, c1[5] {}, c2[5] {}, acc = 0, accK = 0; int hop = 44, lat = 0; float crest = 99; int64_t s = 0, u = 0, on = 0, done = -1; bool open = false; float ref = -99, cur = 0, last = 1;
    std::array<double, N> p {}, pk {}; std::array<float, N> g {}; std::array<float, 24> hist {}; int nh = 0, at = 0; std::atomic<float> goal { -99 };

    void design()
    {
        { const double w = std::tan (kPi * 1681.974450955533 / sr), Q = 0.7071752369554196, Vh = std::pow (10.0, 3.999843853973347 / 20), Vb = std::pow (Vh, 0.4996667741545416), a0 = 1 + w / Q + w * w; const double c[5] = { (Vh + Vb * w / Q + w * w) / a0, 2 * (w * w - Vh) / a0, (Vh - Vb * w / Q + w * w) / a0, 2 * (w * w - 1) / a0, (1 - w / Q + w * w) / a0 }; std::copy (c, c + 5, c1); }
        { const double w = std::tan (kPi * 38.13547087602444 / sr), Q = 0.5003270373238773, a0 = 1 + w / Q + w * w; const double c[5] = { 1, -2, 1, 2 * (w * w - 1) / a0, (1 - w / Q + w * w) / a0 }; std::copy (c, c + 5, c2); }
    }
    double mean (const std::array<double, N>& q, int64_t from, int64_t to) const { double x = 0; for (int64_t i = std::max<int64_t> (0, from); i <= to; ++i) x += q[idx (i)]; return x / (double) std::max<int64_t> (1, to - from + 1); }
    static float dB (double x) { return (float) (10 * std::log10 (x + 1e-12)); }
    float env (int64_t i) const { return dB (mean (p, i - kWin + 1, i)); }

    void step (int64_t i, double a, double k)
    {
        p[idx (i)] = a; pk[idx (i)] = k; g[idx (i)] = cur;
        const float e = env (i); ref = std::max (ref - 0.0015f, e);
        // a note starts where the level climbs out of a dip
        float low = 99; for (int j = 10; j <= 60; j += 5) if (i - j >= kWin) low = std::min (low, env (i - j)); else low = -99;
        if (i - on > 60) crest = std::max (crest, env (i - 61)); // a slow attack keeps rising: only a climb out of a real dip is a new note
        const bool rise = low < crest - 3 && e > -60 && e > ref - 26 && e - low > 3;
        if (rise && i - on > 115)
        {
            int64_t t = i; const float floor_ = low; while (t > i - 60 && t > 0 && dB (mean (p, t - 3, t)) > floor_ + 1.5f) --t; // back to the foot of the attack
            if (open) decide (t - 1);
            on = std::max (t, done + 1); crest = -99; open = true;
        }
        else if (! rise && i - on > 200 && i > 170 && e > ref - 26) // tied notes: flat, a sudden step, flat again. A note that fades is not flat
        {
            const float e1 = env (i - 40), b1 = env (i - 80), b0 = env (i - 120);
            if (std::abs (e - e1) < 0.8f && std::abs (b1 - b0) < 0.8f && std::abs (e1 - b1) > 1.8f + 2 * std::max (std::abs (e - e1), std::abs (b1 - b0))) { if (open) decide (i - 81); on = std::max (i - 80, done + 1); crest = -99; open = true; }
        }
        if (open && i - on >= kLook) decide (i);
    }
    void decide (int64_t to)
    {
        open = false; const int w = 60; double best = 0, bestK = 0; to = std::max (to, on + 20);
        for (int64_t i = on + std::min<int64_t> (w, to - on); i <= to; i += 4) { const int64_t f = std::max (on, i - w); best = std::max (best, mean (p, f, i)); bestK = std::max (bestK, mean (pk, f, i)); }
        const float level = mix * dB (best) + (1 - mix) * dB (bestK);
        // the song's own level: median of the last notes, ghosts left out
        if (nh < 4 || level > goal.load() - 14) { hist[(size_t) at] = level; at = (at + 1) % (int) hist.size(); nh = std::min (nh + 1, (int) hist.size()); auto h = hist; std::sort (h.begin(), h.begin() + nh); const float m = h[(size_t) (nh / 2)]; if (goal.load() < -90 || nh >= 6) goal.store (m); }
        float want = goal.load() - level; if (want > 14) want = 0; want = std::clamp (want, -9.0f, 7.0f); want = want > kFree ? want - kFree : want < -kFree ? want + kFree : 0.0f; // small differences are playing, not a fault
        const float from = g[idx (std::max<int64_t> (0, on - kRamp - 1))]; const int64_t newest = s / hop - 1;
        for (int64_t i = std::max<int64_t> (0, on - kRamp); i <= newest; ++i) { const float x = std::clamp ((float) (i - (on - kRamp)) / (float) kRamp, 0.0f, 1.0f); g[idx (i)] = from + (want - from) * (0.5f - 0.5f * std::cos ((float) kPi * x)); }
        cur = want; done = on; notes.push ({ on * hop, to * hop, level, want });
    }
public:
    float mix = 0.5f; // 1: raw energy, 0: loudness as the ear weighs it
};
} // namespace la

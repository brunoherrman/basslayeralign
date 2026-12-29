// LayerAlign audio engine. No JUCE in here, so it can be tested on its own.
//
// MAIN (sub) is delayed by a fixed look-ahead while the SIDE (shots or kick) is studied:
//   Phase : the low band of MAIN is rotated, per event, to sum as strongly as possible with SIDE.
// On shots (default): MAIN = shots, SIDE = sub. The shots move, the sub is only a reference:
//   Low cut removes the shots' low end (linear phase). On auto it follows the note the sub is playing.
//   Level keeps every shot from being louder than the bass (K-weighted, like LUFS). Phase works on the shared band.
// On sub: MAIN = sub, SIDE = shots or kick.
//   Shape : the volume of MAIN follows the rise of each SIDE hit (on sub only).
//   Glue  : the SIDE / MAIN level ratio is evened out from hit to hit.
// All decisions run on a decimated copy (about 2.8 kHz). MAIN itself is never resampled:
// the output is delay(MAIN) + correction, times gain, so with nothing to do it is bit-transparent.
#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <memory>
#include <vector>

namespace la
{
constexpr double kPi = 3.14159265358979323846;
inline float wrapPi (double a) { return (float) std::atan2 (std::sin (a), std::cos (a)); }

struct Settings
{
    bool  autoPhase = true, swell = false, live = false, onShots = true, shapeOn = true, cutAuto = false, splitAuto = false, follow = false;
    float angle = 0, glue = 0.5f, shape = 1, splitHz = 150, windowMs = 80, glideMs = 10, holdDb = 0.3f, cutHz = 0, levelDb = 99, even = 0; // levelDb: shots at most this far above the bass, 12 or more = off
};

enum class Why : int { moved, noMain, noSide, noSharedLow, noGain };

struct Event { int64_t t = 0; float angle = 0, best = 0, gainDb = 0; Why why = Why::noMain; bool hasBest = false; double ppq = -1; };
struct Shot  { int64_t a = 0, p = 0, b = 0; float peak = 0, liftDb = 0; double ppq = -1, ppqPeak = -1, ppqEnd = -1; float cents = 0; bool tuned = false; }; // cents: layer against bass, octaves ignored

// history the editor can read while audio runs
template <typename T, int N> struct Ring
{
    std::array<std::atomic<T>, N> v {};
    void  set (int64_t i, T x) { v[(size_t) (i & (N - 1))].store (x, std::memory_order_relaxed); }
    T     get (int64_t i) const { return v[(size_t) (i & (N - 1))].load (std::memory_order_relaxed); }
    void  clear() { for (auto& x : v) x.store (T {}, std::memory_order_relaxed); }
};

// single writer, readers retry if a slot changed under them
template <typename T, int N> struct Log
{
    std::array<T, N> v {};
    std::array<std::atomic<uint32_t>, N> seq {};
    std::atomic<int64_t> count { 0 };
    void write (int64_t i, const T& x)
    {
        auto k = (size_t) (i % N);
        seq[k].fetch_add (1, std::memory_order_acq_rel);
        v[k] = x;
        seq[k].fetch_add (1, std::memory_order_release);
    }
    int64_t push (const T& x) { auto i = count.load(); write (i, x); count.store (i + 1, std::memory_order_release); return i; }
    bool read (int64_t i, T& out) const
    {
        auto k = (size_t) (i % N);
        for (int tries = 0; tries < 4; ++tries)
        {
            auto s = seq[k].load (std::memory_order_acquire);
            if (s & 1) continue;
            out = v[k];
            std::atomic_thread_fence (std::memory_order_acquire);
            if (seq[k].load (std::memory_order_relaxed) == s) return true;
        }
        return false;
    }
    void clear() { count.store (0); }
};

class Engine
{
public:
    static constexpr int kHist = 1 << 15, kMask = kHist - 1, kHalf = 59, kDecHalf = 12;

    // ---- shared with the editor, indexed by low-rate time ----
    Ring<float, kHist> low, hil, sideLow, mainRaw, sideRaw, sideEnv, mainEnv, gain, angle;
    Log<Event, 256> events;
    Log<Shot, 128>  shots;
    std::atomic<int64_t> playhead { 0 };
    std::atomic<float> sidePeak { 0 }, mainPeak { 0 }, cutNow { 0 }, splitNow { 0 }, noteHz { 0 };
    double lowRate = 2756.25;

    void prepare (double sampleRate, bool live)
    {
        sr = sampleRate; isLive = live;
        D = std::max (1, (int) std::lround (sr / 2756.25)); lowRate = sr / D;
        nLat = live ? 0 : (int) std::ceil (0.36 * lowRate);
        latency = nLat * D;
        delaySize = 1; while (delaySize < latency + 8 * D + 1) delaySize <<= 1;
        for (auto& d : delay) d.assign ((size_t) delaySize, 0.0f);
        decFir = sinc (2 * kDecHalf * D + 1, 900.0 / sr);
        decSize = 1; while (decSize < (int) decFir.size()) decSize <<= 1;
        for (auto& b : decBuf) b.assign ((size_t) decSize, 0.0f);
        for (auto& r : decL) r.assign (kHist, 0.0f);
        for (auto* r : { &lowL[0], &lowL[1], &hilL[0], &hilL[1], &cutL[0], &cutL[1], &corr[0], &corr[1], &powS, &powM, &powKS, &powKM, &envKS, &envKM, &rawG, &rawL }) r->assign (kHist, 0.0f);
        std::fill (rawG.begin(), rawG.end(), 1.0f);
        hilFir.assign (2 * kHalf + 1, 0.0);
        for (int i = 0; i <= 2 * kHalf; ++i)
            if ((i - kHalf) % 2 != 0)
                hilFir[(size_t) i] = 2.0 / (kPi * (i - kHalf)) * (0.42 - 0.5 * std::cos (kPi * i / kHalf) + 0.08 * std::cos (2 * kPi * i / kHalf));
        envFir = gauss (0.009 * lowRate); gFir = gauss (0.003 * lowRate); lFir = gauss (0.008 * lowRate);
        for (int c = 0; c < 2; ++c) { eDry[c] = eCor[c] = 0; echo[c] = 1; } echoDecay = (float) std::exp (-1 / (0.015 * sr)); echoSpeed = (float) (1 - std::exp (-1 / (0.0006 * sr))); cutMix = 0; known = 0;
        split = -1; cut = -1; f0 = 0; cutPos = -1; bassK = 0; bassPeakK = 0; splitPos = -1; splitGoal = 300; for (int i = 0; i < kSplits; ++i) splitBank[(size_t) i] = sinc (2 * kHalf + 1, splitHzAt ((float) i) / lowRate); accKS = accKM = 0; for (auto& f : kf) for (auto& b : f) b = {}; setLoudness();
        for (int i = 0; i < kCuts; ++i) cutBank[(size_t) i] = sinc (2 * kHalf + 1, cutHzAt ((float) i) / lowRate);
        for (auto& c : hp) for (auto& b : c) b = {};
        for (auto* r : { &low, &hil, &sideLow, &mainRaw, &sideRaw, &sideEnv, &mainEnv, &gain, &angle }) r->clear();
        ppqAt.assign (kHist, -1.0);
        fastS = slowS = fastM = slowM = 0; overS = overM = false; lastS = lastM = -1000000;
        reset();
    }

    // pitch of a stretch of low-rate sound, 0 if it has none. Works without a fundamental
    template <typename Get> static float pitch (Get&& get, int64_t from, int N, bool dark, double lowRate)
    {
        std::array<float, 260> x {}; double mean = 0; for (int i = 0; i < N; ++i) mean += get (from + i); mean /= N; double e = 0; for (int i = 0; i < N; ++i) { x[(size_t) i] = get (from + i) - (float) mean; e += (double) x[(size_t) i] * x[(size_t) i]; } if (e / N < 1e-7) return 0;
        if (dark) for (int k = 0; k < 2; ++k) for (int i = 1; i < N; ++i) x[(size_t) i] = x[(size_t) i - 1] + 0.25f * (x[(size_t) i] - x[(size_t) i - 1]); // bass: keep the fundamental on top
        std::array<float, 130> c {}; const int lo = (int) (lowRate / 420), hi = std::min ({ 128, (int) (lowRate / 34), N * 11 / 20 }); float top = 0;
        for (int L = lo - 1; L <= hi; ++L) { double a = 0, p = 1e-12, q = 1e-12; for (int i = 0; i + L < N; ++i) { a += (double) x[(size_t) i] * x[(size_t) (i + L)]; p += (double) x[(size_t) i] * x[(size_t) i]; q += (double) x[(size_t) (i + L)] * x[(size_t) (i + L)]; } c[(size_t) L] = (float) (a / std::sqrt (p * q)); if (L >= lo) top = std::max (top, c[(size_t) L]); }
        if (top < 0.80f) return 0;
        auto peak = [&] (int L) { const float a = c[(size_t) L - 1], b = c[(size_t) L], d = c[(size_t) L + 1], k = a - 2 * b + d; return (float) L + (std::abs (k) > 1e-9f ? 0.5f * (a - d) / k : 0.0f); };
        for (int L = lo; L < hi; ++L) if (c[(size_t) L] > 0.94f * top && c[(size_t) L] >= c[(size_t) L - 1] && c[(size_t) L] >= c[(size_t) L + 1])
        {
            float P = peak (L); for (int m = 2; (float) m * P < (float) hi - 2; ++m) { int at = (int) std::lround ((float) m * P); if (c[(size_t) at + 1] > c[(size_t) at]) ++at; else if (c[(size_t) at - 1] > c[(size_t) at]) --at; if (at <= lo || at >= hi || c[(size_t) at] < 0.8f * top) break; P = peak (at) / (float) m; } // longer lags pin the pitch down
            // last step: how fast the phase of the strongest partials really turns between two windows
            const double f = lowRate / P; const int W = N * 5 / 8, hop = N - W; double sum = 0, weight = 0;
            for (int h = 1; h <= 6 && f * h < 800; ++h)
            {
                const double w = 2 * kPi * f * h / lowRate; double re[2] {}, im[2] {}; for (int q = 0; q < 2; ++q) for (int i = 0; i < W; ++i) { const double v = get (from + q * hop + i) * (0.5 - 0.5 * std::cos (2 * kPi * i / (W - 1))); re[q] += v * std::cos (w * i); im[q] -= v * std::sin (w * i); }
                const double a0 = std::hypot (re[0], im[0]), a1 = std::hypot (re[1], im[1]), g = std::min (a0, a1); const double turn = std::remainder (std::atan2 (im[1], re[1]) - std::atan2 (im[0], re[0]) - w * hop, 2 * kPi);
                const double off = turn / (hop * w); if (std::abs (off) < 0.03) { sum += off * g * g * h; weight += g * g * h; }
            }
            return (float) (f * (weight > 0 ? 1 + sum / weight : 1.0));
        }
        return 0;
    }
    int getLatency() const { return latency; }

    void reset()
    {
        s = 0; cur = 0; pend.clear(); active.clear(); ratios.clear(); refS = refM = refLow = 1e-6f; events.clear(); shots.clear();
        balanced = 0; accS = accM = 0; liveState = 0; liveMax = 0; liveG = 1; liveStart = 0; lastGain = 1; corrPrev = 0; playhead = 0;
    }

    // main: 1 or 2 channels in place. side may be null. ppq: position of the first sample, or negative.
    void process (float* const* main, int channels, const float* side, int n, const Settings& st, double ppq, double ppqPerSample)
    {
        set = st; chans = std::min (channels, 2);
        if (std::abs (st.splitHz - split) > 0.01f) { split = st.splitHz; lowFir = sinc (2 * kHalf + 1, split / lowRate); }
        liveCut += (autoCut() - liveCut) * 0.12f;
        const float wantCut = st.onShots ? (st.cutAuto ? (isLive ? liveCut : std::min (autoCut(), topOfBand() - 40)) : st.cutHz >= 20 ? std::min (st.cutHz, topOfBand() - 10) : 0.0f) : 0.0f;
        if (std::abs (wantCut - cut) > (isLive ? 0.5f : 0.01f)) { cut = wantCut; cutFir = std::vector<double>(); if (isLive && cut > 0) setHighPass(); }
        for (int i = 0; i < n; ++i)
        {
            float in[2] = { main[0][i], chans > 1 ? main[1][i] : main[0][i] }, sd = side != nullptr ? side[i] : 0.0f;
            for (int c = 0; c < 2; ++c) { delay[c][(size_t) (s & (delaySize - 1))] = in[c]; decBuf[c][(size_t) (s & (decSize - 1))] = in[c]; }
            decBuf[2][(size_t) (s & (decSize - 1))] = sd;
            const float md = 0.5f * (in[0] + in[1]);
            accS += (double) sd * sd; accM += (double) md * md;
            { float a = sd, b = md; for (int k = 0; k < 2; ++k) { a = kf[0][k].run (a, kK[k]); b = kf[1][k].run (b, kK[k]); } for (int k = 2; k < 4; ++k) b = kf[1][k].run (b, kK[k]); accKS += (double) a * a; accKM += (double) b * b; } // MAIN is weighed without the lows that Low cut takes out
            detectSide (sd);
            if (s % D == 0) { ppqAt[(size_t) ((s / D) & kMask)] = ppq >= 0 ? ppq + i * ppqPerSample : -1.0; tick (s / D); }

            const int64_t u = s - latency;                      // the moment being heard
            float g = 1, co[2] = { 0, 0 };
            if (isLive) { const float k = (float) (1.0 - std::exp (-1.0 / (0.002 * sr))); lastGain += k * (liveG - lastGain); g = lastGain; if (std::abs (g - 1.0f) < 1e-6f) g = lastGain = liveG == 1.0f ? 1.0f : g; }
            else if (u >= 2 * D)
            {
                const int64_t k = u / D; const float f = (float) (u % D) / (float) D;
                const float g0 = gain.get (k), g1 = gain.get (k + 1); g = g0 + (g1 - g0) * f;
                for (int c = 0; c < chans; ++c)
                {
                    const auto& r = corr[c];
                    const float y0 = r[(size_t) ((k - 1) & kMask)], y1 = r[(size_t) (k & kMask)], y2 = r[(size_t) ((k + 1) & kMask)], y3 = r[(size_t) ((k + 2) & kMask)];
                    co[c] = y1 + 0.5f * f * (y2 - y0 + f * (2 * y0 - 5 * y1 + 4 * y2 - y3 + f * (3 * (y1 - y2) + y3 - y0)));
                }
            }
            for (int c = 0; c < chans && ! isLive; ++c)         // the linear-phase filters ring before a hit: never let them speak before the layer does
            {
                eDry[c] = std::max (u >= 0 ? std::abs (delay[c][(size_t) (u & (delaySize - 1))]) : 0.0f, eDry[c] * echoDecay); eCor[c] = std::max (std::abs (co[c]), eCor[c] * echoDecay);
                const float want = eCor[c] > 1e-9f ? std::min (1.0f, 2 * eDry[c] / eCor[c]) : 1.0f; echo[c] += (want - echo[c]) * echoSpeed; co[c] *= echo[c];
            }
            for (int c = 0; c < chans; ++c)
            {
                float x = u >= 0 ? delay[c][(size_t) (u & (delaySize - 1))] : 0.0f;
                if (isLive && cut > 0) { float y = x; for (int b = 0; b < 2; ++b) y = hp[c][b].run (y, hpK[b]); x += (y - x) * cutMix; }
                main[c][i] = u >= 0 ? (x + co[c]) * g : 0.0f;
            }
            ++s;
        }
        playhead.store (std::max<int64_t> (0, (s - latency) / D), std::memory_order_relaxed);
    }

    // dry signal at the same latency, for bypass
    float delayed (int c, int64_t backFromNow) const { const auto u = s - latency - backFromNow; return u >= 0 ? delay[c][(size_t) (u & (delaySize - 1))] : 0.0f; }

private:
    using V = std::vector<float>;
    double sr = 44100; int D = 16, nLat = 0, latency = 0, delaySize = 1, decSize = 1, chans = 2; bool isLive = false;
    Settings set; float split = -1, cut = -1; std::vector<double> cutFir; V cutL[2];
    struct Biquad { double z1 = 0, z2 = 0; float run (float x, const double* k) { const double y = k[0] * x + z1; z1 = k[1] * x - k[3] * y + z2; z2 = k[2] * x - k[4] * y; return (float) y; } };
    Biquad hp[2][2]; double hpK[2][5] {};
    // Low cut: ready-made filters from 40 to 260 Hz, blended, so the cut can glide from note to note
    static constexpr int kCuts = 45; std::array<std::vector<double>, kCuts> cutBank; float cutPos = -1, f0 = 0; V powKS, powKM, envKS, envKM; double accKS = 0, accKM = 0, bassK = 0; float bassPeakK = 0; Biquad kf[2][4]; double kK[4][5] {}; float weighHz = 0;
    static float cutHzAt (float i) { return 40.0f + 5.0f * i; }
    static constexpr int kSplits = 42; std::array<std::vector<double>, kSplits> splitBank; float splitPos = -1, splitGoal = 300; // 120 to 530 Hz
    static float splitHzAt (float i) { return 120.0f + 10.0f * i; }
    float topOfBand() const { return set.splitAuto ? splitGoal : set.splitHz; }
    double lowSplit (const V& x, int64_t c0) const
    {
        if (! set.splitAuto) return fir (lowFir, x, c0, kMask);
        const float q = std::clamp (splitPos, 0.0f, (float) kSplits - 1.001f); const int i = (int) q; const float f = q - (float) i;
        const double a = fir (splitBank[(size_t) i], x, c0, kMask); return f < 1e-4f ? a : a + (fir (splitBank[(size_t) i + 1], x, c0, kMask) - a) * f;
    }
    // Split on auto: up to the last harmonic of the note that bass and layer both really have
    void findSplit (int64_t c)
    {
        const int back = 75, N = back + kHalf - 1; if (f0 <= 0 || c < back + 2) return;
        std::array<double, 160> xb {}, xl {}; if (hann[1] == 0) for (int i = 0; i < N; ++i) hann[(size_t) i] = 0.5 - 0.5 * std::cos (2 * kPi * i / (N - 1));
        for (int i = 0; i < N; ++i) { const auto k = (size_t) ((c - back + i) & kMask); const double s0 = decL[2][k], m0 = 0.5 * (decL[0][k] + decL[1][k]); xb[(size_t) i] = (set.onShots ? s0 : m0) * hann[(size_t) i]; xl[(size_t) i] = (set.onShots ? m0 : s0) * hann[(size_t) i]; }
        auto level = [&] (float hz, bool bass) { const double q = 2 * std::cos (2 * kPi * hz / lowRate); double a = 0, b2 = 0; const auto& z = bass ? xb : xl; for (int i = 0; i < N; ++i) { const double t = z[(size_t) i] + q * a - b2; b2 = a; a = t; } return (float) std::sqrt (std::max (0.0, a * a + b2 * b2 - q * a * b2)) * 4 / (float) N; };
        std::array<float, 13> b {}, l {}; float tb = 0, tl = 0; int top = 0; const int last = std::min (12, (int) (560 / f0));
        for (int k = 1; k <= last; ++k) { b[(size_t) k] = level (f0 * (float) k, true); l[(size_t) k] = level (f0 * (float) k, false); tb = std::max (tb, b[(size_t) k]); if (k > 1) tl = std::max (tl, l[(size_t) k]); }
        if (tb < 3e-4f || tl < 3e-4f) return; // one of them is silent: keep the last split
        for (int k = 2; k <= last; ++k) if (b[(size_t) k] > 0.045f * tb && l[(size_t) k] > 0.10f * tl) top = k;
        splitGoal = std::clamp (std::max (((float) std::max (top, 3) + 0.5f) * f0, autoCut() + 80.0f), 150.0f, 520.0f);
    }
    float autoCut() const { return f0 > 0 ? std::clamp (f0 * 2.45f, 90.0f, 220.0f) : 120.0f; } // between the 2nd and 3rd harmonic of the sub
    double lowCut (const V& x, int64_t c0) const
    {
        const float q = std::clamp (cutPos, 0.0f, (float) kCuts - 1.001f); const int i = (int) q; const float f = q - (float) i;
        const double a = fir (cutBank[(size_t) i], x, c0, kMask); return f < 1e-4f ? a : a + (fir (cutBank[(size_t) i + 1], x, c0, kMask) - a) * f;
    }
    void setLoudness() // BS.1770 weighting, plus a high-pass for the layer
    {
        { const double w = std::tan (kPi * 1681.974450955533 / sr), Q = 0.7071752369554196, Vh = std::pow (10.0, 3.999843853973347 / 20), Vb = std::pow (Vh, 0.4996667741545416), a0 = 1 + w / Q + w * w; const double c[5] = { (Vh + Vb * w / Q + w * w) / a0, 2 * (w * w - Vh) / a0, (Vh - Vb * w / Q + w * w) / a0, 2 * (w * w - 1) / a0, (1 - w / Q + w * w) / a0 }; std::copy (c, c + 5, kK[0]); }
{ const double w = std::tan (kPi * 38.13547087602444 / sr), Q = 0.5003270373238773, a0 = 1 + w / Q + w * w; const double c[5] = { 1, -2, 1, 2 * (w * w - 1) / a0, (1 - w / Q + w * w) / a0 }; std::copy (c, c + 5, kK[1]); }
        weighHz = 0; weighAbove (20);
    }
    void weighAbove (float hz) // the layer is weighed as it will sound after Low cut
    {
        if (std::abs (hz - weighHz) < 1) return; weighHz = hz;
        for (int i = 2; i < 4; ++i) { const double w = std::tan (kPi * hz / sr), Q = i == 2 ? 0.54119610 : 1.30656296, a0 = 1 + w / Q + w * w; const double c[5] = { 1 / a0, -2 / a0, 1 / a0, 2 * (w * w - 1) / a0, (1 - w / Q + w * w) / a0 }; std::copy (c, c + 5, kK[i]); }
    }
    void trackNote (int64_t c) // pitch of the sub around low-rate moment c, from its own low end
    {
        const int back = 75, ahead = kHalf - 1, N = back + ahead, lo = (int) (lowRate / 190), hi = (int) (lowRate / 32); if (c < back + 2) return;
        std::array<float, 160> x {}; double e = 0; for (int i = 0; i < N; ++i) { x[(size_t) i] = set.onShots ? decL[2][(size_t) ((c - back + i) & kMask)] : 0.5f * (decL[0][(size_t) ((c - back + i) & kMask)] + decL[1][(size_t) ((c - back + i) & kMask)]); }
        for (int i = 1; i < N; ++i) x[(size_t) i] = x[(size_t) i - 1] + 0.25f * (x[(size_t) i] - x[(size_t) i - 1]); // keep the fundamental on top
        for (int i = 0; i < N; ++i) e += (double) x[(size_t) i] * x[(size_t) i]; if (e / N < 1e-7 || e / N < 0.01 * notePow) { notePow *= 0.9995; return; } notePow = std::max (notePow * 0.9995, e / N);
        std::array<float, 100> r {}; float top = 0; const int last = std::min (hi, 98);
        for (int L = lo - 1; L <= last; ++L) { double a = 0, p = 1e-12, q = 1e-12; for (int i = 0; i + L < N; ++i) { a += (double) x[(size_t) i] * x[(size_t) (i + L)]; p += (double) x[(size_t) i] * x[(size_t) i]; q += (double) x[(size_t) (i + L)] * x[(size_t) (i + L)]; } r[(size_t) L] = (float) (a / std::sqrt (p * q)); if (L >= lo) top = std::max (top, r[(size_t) L]); }
        if (top < 0.8f) return; // no clear pitch: keep the last one
        for (int L = lo; L < last; ++L) if (r[(size_t) L] > 0.93f * top && r[(size_t) L] >= r[(size_t) L - 1] && r[(size_t) L] >= r[(size_t) L + 1]) { const float a = r[(size_t) L - 1], b = r[(size_t) L], d = r[(size_t) L + 1], k = a - 2 * b + d; f0 = (float) lowRate / ((float) L + (std::abs (k) > 1e-9f ? 0.5f * (a - d) / k : 0.0f)); noteHz.store (f0); return; }
    }
    std::array<double, 160> hann {}; double notePow = 0; float eDry[2] {}, eCor[2] {}, echo[2] { 1, 1 }, echoDecay = 0.999f, echoSpeed = 0.05f, cutMix = 0; int64_t known = 0;
    void setHighPass() // 24 dB per octave, no latency, Live only
    {
        const double q[2] = { 0.54119610, 1.30656296 }, w = 2 * kPi * cut / sr, c = std::cos (w);
        for (int i = 0; i < 2; ++i) { const double al = std::sin (w) / (2 * q[i]), a0 = 1 + al; hpK[i][0] = (1 + c) / 2 / a0; hpK[i][1] = -(1 + c) / a0; hpK[i][2] = hpK[i][0]; hpK[i][3] = -2 * c / a0; hpK[i][4] = (1 - al) / a0; }
    }
    V delay[2], decBuf[3], decL[3], lowL[2], hilL[2], corr[2], powS, powM, rawG, rawL;
    std::vector<double> decFir, lowFir, hilFir, envFir, gFir, lFir, ppqAt;
    int64_t s = 0, lastS = 0, lastM = 0;
    double fastS = 0, slowS = 0, fastM = 0, slowM = 0, accS = 0, accM = 0; bool overS = false, overM = false;
    float cur = 0, refS = 0, refM = 0, refLow = 0, corrPrev = 0;
    struct Pending { int64_t t; bool solved; Event e; };
    template <typename T, int N> struct Small { std::array<T, N> v {}; int n = 0; void clear() { n = 0; } bool full() const { return n == N; }
        void push (const T& x) { if (full()) pop(); v[(size_t) n++] = x; } void pop() { for (int i = 1; i < n; ++i) v[(size_t) i - 1] = v[(size_t) i]; --n; } T& operator[] (int i) { return v[(size_t) i]; } };
    Small<Pending, 64> pend;
    struct Active { Shot s; int64_t id; bool counted; bool levelled = false; float loud = -99, top = 0, mixed = -99, trim = 0; int tries = 0, reads = 0; int64_t nextTry = 0; std::array<float, 10> read {}; };
    Small<Active, 24> active;
    Small<float, 15> ratios;
    int liveState = 0; float liveMax = 0, liveG = 1, lastGain = 1; int64_t liveStart = 0; Small<float, 8> livePeaks, liveLens;

    static std::vector<double> sinc (int n, double f)
    {
        std::vector<double> h ((size_t) n); double sum = 0; const int c = n / 2;
        for (int i = 0; i < n; ++i) { const int t = i - c; h[(size_t) i] = (t ? std::sin (2 * kPi * f * t) / (kPi * t) : 2 * f) * (0.54 - 0.46 * std::cos (2 * kPi * i / (n - 1))); sum += h[(size_t) i]; }
        for (auto& x : h) x /= sum;
        return h;
    }
    static std::vector<double> gauss (double sd)
    {
        const int r = (int) std::ceil (sd * 3); std::vector<double> h; double sum = 0;
        for (int i = -r; i <= r; ++i) { h.push_back (std::exp (-0.5 * i * i / sd / sd)); sum += h.back(); }
        for (auto& x : h) x /= sum;
        return h;
    }
    static double fir (const std::vector<double>& h, const V& x, int64_t newest, int mask)
    {
        const int n = (int) h.size(), at = (int) (newest & mask); double y = 0; const double* c = h.data();
        if (at >= n - 1)
        {
            const float* p = x.data() + at; double a = 0, b = 0, d = 0, e = 0; int k = 0;
            for (; k + 4 <= n; k += 4) { a += c[k] * p[-k]; b += c[k + 1] * p[-k - 1]; d += c[k + 2] * p[-k - 2]; e += c[k + 3] * p[-k - 3]; }
            for (; k < n; ++k) a += c[k] * p[-k];
            return a + b + d + e;
        }
        for (int k = 0; k < n; ++k) y += c[k] * x[(size_t) ((newest - k) & mask)];
        return y;
    }

    void addEvent (int64_t t)
    {
        // events of both layers can arrive slightly out of order: keep the list sorted, merge within 30 ms
        const int64_t gap = (int64_t) (0.030 * lowRate);
        for (int i = 0; i < pend.n; ++i) if (std::llabs (pend[i].t - t) < gap) { if (! pend[i].solved) pend[i].t = std::min (pend[i].t, t); return; }
        pend.push ({ t, false, {} });
        for (int i = pend.n - 1; i > 0 && pend[i].t < pend[i - 1].t; --i) std::swap (pend[i], pend[i - 1]);
    }
    template <typename F> void onset (double e, double& fast, double& slow, bool& over, int64_t& last, double rate, int64_t now, F&& hit)
    {
        fast += (1 - std::exp (-1 / (0.002 * rate))) * (e - fast); slow += (1 - std::exp (-1 / (0.050 * rate))) * (e - slow);
        const bool o = fast > 4 * slow && fast > 1e-6;
        if (o && ! over && now - last >= (int64_t) (0.090 * rate)) { last = now; hit(); }
        over = o;
    }
    void detectSide (float x) { if (! isLive) onset ((double) x * x, fastS, slowS, overS, lastS, sr, s, [this] { addEvent (s / D); }); }

    void tick (int64_t n)
    {
        for (int c = 0; c < 3; ++c) decL[c][(size_t) ((n - kDecHalf) & kMask)] = (float) fir (decFir, decBuf[c], s, decSize - 1);
        const int64_t c0 = n - kDecHalf, c1 = c0 - kHalf, c2 = c1 - kHalf;
        if (c0 >= 0) { mainRaw.set (c0, 0.5f * (decL[0][(size_t) (c0 & kMask)] + decL[1][(size_t) (c0 & kMask)])); sideRaw.set (c0, decL[2][(size_t) (c0 & kMask)]); } // whole waves, for the strings on screen
        const float refDecay = (float) std::pow (10.0, -1.5 / 20.0 / lowRate);
        if (c2 > 0)
        {
            if ((set.cutAuto || set.splitAuto) && c1 % 8 == 0) { trackNote (c1); if (set.splitAuto) findSplit (c1); }
            { const float goal = (splitGoal - 120.0f) / 10.0f; if (splitPos < 0) splitPos = goal; splitPos += (goal - splitPos) * (float) (1 - std::exp (-1 / (0.015 * lowRate))); if (std::abs (goal - splitPos) < 0.002f) splitPos = goal; splitNow.store (set.splitAuto ? splitHzAt (splitPos) : set.splitHz); }
            if (cut > 0)
            {
                const float goal = ((set.cutAuto ? std::min (autoCut(), topOfBand() - 40) : cut) - 40.0f) / 5.0f; if (cutPos < 0) cutPos = goal;
                cutPos += (goal - cutPos) * (float) (1 - std::exp (-1 / (0.008 * lowRate))); if (std::abs (goal - cutPos) < 0.002f) cutPos = goal;
            }
            { const float to = refSub() > 2e-4f ? 1.0f : 0.0f; cutMix += (to - cutMix) * (float) (1 - std::exp (-1 / (0.010 * lowRate))); if (std::abs (to - cutMix) < 1e-3f) cutMix = to; }
            cutNow.store (cut > 0 ? cutHzAt (cutPos) : 0.0f); weighAbove (cut > 0 ? cutHzAt (cutPos) : 20.0f);
            for (int c = 0; c < 2; ++c)
            {
                lowL[c][(size_t) (c1 & kMask)] = (float) lowSplit (decL[c], c0);
                // band that both layers share: below Split, above Low cut
                const float all = lowL[c][(size_t) (c1 & kMask)], under = cut > 0 ? cutMix * (float) lowCut (decL[c], c0) : 0.0f;
                cutL[c][(size_t) (c1 & kMask)] = under; lowL[c][(size_t) (c1 & kMask)] = all - under;
                hilL[c][(size_t) (c2 & kMask)] = (float) fir (hilFir, lowL[c], c1, kMask);
            }
            low.set (c1, 0.5f * (lowL[0][(size_t) (c1 & kMask)] + lowL[1][(size_t) (c1 & kMask)]));
            hil.set (c2, 0.5f * (hilL[0][(size_t) (c2 & kMask)] + hilL[1][(size_t) (c2 & kMask)]));
            sideLow.set (c1, (float) (lowSplit (decL[2], c0) - (cut > 0 ? cutMix * lowCut (decL[2], c0) : 0.0)));
            const float l = low.get (c1); refLow = std::max (refLow * refDecay, std::abs (l));
            if (! isLive) onset ((double) l * l, fastM, slowM, overM, lastM, lowRate, c1, [this, c1] { addEvent (c1); });
        }
        powS[(size_t) ((n - 1) & kMask)] = (float) (accS / D); powM[(size_t) ((n - 1) & kMask)] = (float) (accM / D); accS = accM = 0;
        powKS[(size_t) ((n - 1) & kMask)] = (float) (accKS / D); powKM[(size_t) ((n - 1) & kMask)] = (float) (accKM / D); accKS = accKM = 0;
        const int64_t ce = n - 1 - (int64_t) (envFir.size() / 2); known = ce;
        if (ce > 0)
        {
            const float es = (float) std::sqrt (std::max (0.0, fir (envFir, powS, n - 1, kMask)) + 1e-14), em = (float) std::sqrt (std::max (0.0, fir (envFir, powM, n - 1, kMask)) + 1e-14);
            const float ks = (float) std::max (0.0, fir (envFir, powKS, n - 1, kMask)); envKS[(size_t) (ce & kMask)] = ks; envKM[(size_t) (ce & kMask)] = (float) std::max (0.0, fir (envFir, powKM, n - 1, kMask));
            bassPeakK = std::max (bassPeakK * (float) std::pow (10.0, -0.3 / lowRate), ks); // how loud the bass is while it plays, silence left out
            if (ks > 0.45f * bassPeakK && ks > 1e-8f) bassK += (ks - bassK) * (bassK <= 0 ? 1.0 : bassK < 0.3 * ks ? 0.05 : 1 - std::exp (-1 / (1.5 * lowRate)));
            sideEnv.set (ce, es); mainEnv.set (ce, em);
            refS = std::max (refS * refDecay, es); refM = std::max (refM * refDecay, em); sidePeak.store (refS); mainPeak.store (refM);
        }
        if (isLive) { if (set.onShots) liveLevel (n); else if (set.shapeOn) liveTick (n); else { liveG = 1; gain.set (n, 1); } return; }
        const int64_t m = n - nLat + 3;                          // low-rate moment whose curves must be final now
        if (m < 2) return;
        phaseTick (m, c2);
        if (n % 4 == 0) shapeScan (m, ce);
        const int gh = (int) (gFir.size() / 2), lh = (int) (lFir.size() / 2);
        const double g = fir (gFir, rawG, m + gh, kMask), l = fir (lFir, rawL, m + lh, kMask);
        gain.set (m, std::abs (g - 1) < 1e-6 && std::abs (l) < 1e-6 ? 1.0f : (float) (g * std::pow (10.0, l / 20)));
    }

    void solve (int idx, int64_t end)
    {
        auto& q = pend[idx]; double xx = 0, hh = 0, ss = 0, xh = 0, A = 0, B = 0;
        for (int64_t k = q.t; k < end; ++k) { const double x = low.get (k), h = hil.get (k), z = sideLow.get (k); xx += x * x; hh += h * h; ss += z * z; xh += x * h; A += x * z; B += h * z; }
        const double n = (double) std::max<int64_t> (1, end - q.t); auto& e = q.e;
        const float from = idx > 0 ? pend[idx - 1].e.angle : cur;
        e.t = q.t; e.angle = from; e.ppq = ppqAt[(size_t) (q.t & kMask)]; q.solved = true;
        auto db = [&] (double a) { const double c = std::cos (a), z = std::sin (a); return 10 * std::log10 (std::max (0.0, c * c * xx + z * z * hh + 2 * z * c * xh + ss + 2 * (c * A + z * B)) + 1e-12); };
        const bool quiet = xx < 0.004 * refLow * refLow * n || xx < 1e-10 * n;
        if (quiet || ss < 0.004 * xx || (set.onShots && xx < 0.004 * ss)) { e.why = quiet ? Why::noMain : ss < 1e-9 * n ? Why::noSide : Why::noSharedLow; if (! set.autoPhase) e.angle = set.angle; return; }
        e.best = (float) std::atan2 (B, A); e.hasBest = true;
        if (! set.autoPhase) { e.angle = set.angle; e.gainDb = (float) (db (set.angle) - db (0)); e.why = Why::moved; return; }
        if (db (e.best) - db (0) < set.holdDb) { e.angle = 0; e.why = Why::noGain; return; }
        if (db (e.best) - db (from) >= set.holdDb) e.angle = e.best;
        e.gainDb = (float) (db (e.angle) - db (0)); e.why = Why::moved;
    }

    void phaseTick (int64_t m, int64_t known)
    {
        const int64_t win = (int64_t) (set.windowMs * 0.001 * lowRate), glide = std::max<int64_t> (1, (int64_t) (set.glideMs * 0.001 * lowRate));
        for (int i = 0; i < pend.n; ++i)
            if (! pend[i].solved)
            {
                if (known < pend[i].t + win) break;
                solve (i, i + 1 < pend.n ? std::min (pend[i].t + win, pend[i + 1].t) : pend[i].t + win);
            }
        while (pend.n > 0 && pend[0].t <= m)
        {
            if (! pend[0].solved) solve (0, std::min (known, pend[0].t + win));
            cur = set.autoPhase ? pend[0].e.angle : set.angle; events.push (pend[0].e); pend.pop();
        }
        if (! set.autoPhase) { const float d = wrapPi (set.angle - cur); cur = wrapPi (cur + d * std::min (1.0, 1.0 / (0.004 * lowRate))); if (std::abs (d) < 1e-3f) cur = set.angle; }
        else if (pend.n > 0 && pend[0].solved && pend[0].t - m < glide) cur = wrapPi (cur + wrapPi (pend[0].e.angle - cur) / (double) (pend[0].t - m + 1));
        angle.set (m, cur);
        const float c = std::cos (cur) - 1, z = std::sin (cur);
        for (int k = 0; k < 2; ++k) corr[k][(size_t) (m & kMask)] = lowL[k][(size_t) (m & kMask)] * c + hilL[k][(size_t) (m & kMask)] * z - cutL[k][(size_t) (m & kMask)];
    }

    // ---- Shape and Glue ----
    static constexpr int kScan = 4096;
    std::array<float, kScan> dbBuf {}; struct Peak { int i; }; std::array<int, 64> pk {};

    float meanEnv (const Ring<float, kHist>& r, int64_t a, int64_t b) const { double x = 0; for (int64_t k = a; k < b; ++k) x += r.get (k); return (float) (x / (double) std::max<int64_t> (1, b - a)); }

    const Ring<float, kHist>& shotEnv() const { return set.onShots ? mainEnv : sideEnv; }
    const Ring<float, kHist>& subEnv() const { return set.onShots ? sideEnv : mainEnv; }
    float refShot() const { return set.onShots ? refM : refS; }
    float refSub() const { return set.onShots ? refS : refM; }

    void shapeScan (int64_t m, int64_t newest)
    {
        const int gh = (int) (gFir.size() / 2), lh = (int) (lFir.size() / 2);
        const int64_t from = std::max<int64_t> (1, m - (int64_t) (0.6 * lowRate)); const int len = (int) std::min<int64_t> (kScan, newest - from + 1);
        for (int64_t k = m + gh; k < m + gh + 8; ++k) rawG[(size_t) (k & kMask)] = 1;
        for (int64_t k = m + lh; k < m + lh + 8; ++k) rawL[(size_t) (k & kMask)] = 0;
        if (len < 16 || refShot() < 1e-4f) return;
        for (int i = 0; i < len; ++i) dbBuf[(size_t) i] = 20.0f * std::log10 (shotEnv().get (from + i) / refShot());
        // peaks: at least -26 dB, standing out by 7 dB. A rise still going on at the edge counts as a provisional peak
        int np = 0; const int minDist = (int) (0.07 * lowRate);
        for (int i = 1; i < len && np < 64; ++i)
        {
            const float v = dbBuf[(size_t) i]; const bool edge = i == len - 1;
            if (v < -26 || v <= dbBuf[(size_t) i - 1] || (! edge && v < dbBuf[(size_t) i + 1])) continue;
            float lo = v, hi = v; for (int k = i - 1; k >= 0 && dbBuf[(size_t) k] <= v; --k) lo = std::min (lo, dbBuf[(size_t) k]);
            for (int k = i + 1; k < len && dbBuf[(size_t) k] <= v; ++k) hi = std::min (hi, dbBuf[(size_t) k]);
            if (v - lo < 7 || (! edge && v - hi < 7 && i < len - minDist)) continue;
            if (np > 0 && i - pk[(size_t) np - 1] < minDist) { if (v > dbBuf[(size_t) pk[(size_t) np - 1]]) pk[(size_t) np - 1] = i; continue; }
            pk[(size_t) np++] = i;
        }
        for (int j = 0; j < np; ++j)
        {
            const int p = pk[(size_t) j], lo = j ? pk[(size_t) j - 1] : 0, hi = j + 1 < np ? pk[(size_t) j + 1] : len - 1; int lv = lo, rv = p;
            for (int k = lo; k <= p; ++k) if (dbBuf[(size_t) k] < dbBuf[(size_t) lv]) lv = k;
            for (int k = p; k <= hi; ++k) if (dbBuf[(size_t) k] < dbBuf[(size_t) rv]) rv = k;
            int a = p, b = p; while (a > lv && dbBuf[(size_t) a] > dbBuf[(size_t) p] - 24) --a; while (b < rv && dbBuf[(size_t) b] > dbBuf[(size_t) p] - 20) ++b;
            Shot sh; sh.a = from + a; sh.p = from + p; sh.b = from + b; sh.peak = shotEnv().get (sh.p);
            apply (sh, m, gh, lh);
        }
        const float need = 0.015f * refSub();
        for (int i = 0; i < active.n; ++i)                       // finished shots teach Glue what a normal ratio is
            if (! active[i].counted && active[i].s.b < m) { active[i].counted = true; if (set.onShots) { if (active[i].levelled && active[i].loud > -80) { const bool e = set.even > 0 && set.levelDb < 12; ratios.push (e ? active[i].mixed : active[i].loud); if (e) balance (active[i]); } continue; } const float y = meanEnv (subEnv(), active[i].s.a, active[i].s.b); if (y > need && y > 1e-5f) ratios.push (20 * std::log10 (meanEnv (shotEnv(), active[i].s.a, active[i].s.b) / y)); }
        while (active.n > 0 && active[0].counted && active[0].s.b < m - (int64_t) lowRate) active.pop();
    }

    void apply (Shot& sh, int64_t m, int gh, int lh)
    {
        if (sh.b < m - 8 || sh.a > m + lh + 8) return;           // not on stage yet, or gone
        Active* q = nullptr; for (int i = 0; i < active.n; ++i) if (std::llabs (active[i].s.p - sh.p) < (int64_t) (0.03 * lowRate) || (sh.a < active[i].s.b && active[i].s.a < sh.b)) q = &active[i];
        if (q == nullptr)
        {
            const float y = meanEnv (subEnv(), sh.a, sh.b);
            if (! set.onShots && ratios.n >= 3 && y > 0.015f * refSub() && y > 1e-5f)
            {
                auto t = ratios.v; std::sort (t.begin(), t.begin() + ratios.n); const float mid = 0.5f * (t[(size_t) (ratios.n - 1) / 2] + t[(size_t) ratios.n / 2]);
                sh.liftDb = std::clamp (20 * std::log10 (meanEnv (shotEnv(), sh.a, sh.b) / y) - mid, -8.0f, 8.0f);
            }
            stamp (sh); active.push ({ sh, shots.push (withGlue (sh)), false }); q = &active[active.n - 1];
        }
        else { sh.liftDb = q->s.liftDb; sh.cents = q->s.cents; sh.tuned = q->s.tuned; sh.a = std::min (q->s.a, sh.a); if (sh.p < q->s.p && q->s.p - sh.p > (int64_t) (0.03 * lowRate)) return; stamp (sh); q->s = sh; shots.write (q->id, withGlue (sh)); }

        if (set.onShots)                                          // Level: never above the bass, shot by shot
        {
            float top = 0; for (int64_t k = sh.a; k < sh.b; ++k) top = std::max (top, envKM[(size_t) (k & kMask)]);
            q->top = top; const bool evens = set.even > 0 && set.levelDb < 12; float asMixed = 0; if (evens && top > 0) { asMixed = bodyLoudness (sh, top, false); top = bodyLoudness (sh, top, true); if (asMixed > 0) q->mixed = (float) (10 * std::log10 (asMixed)); }
            const double x = top; const int c = 1;
            float lift = 0; if (c > 0 && x > 0) q->loud = (float) (10 * std::log10 (x / c));
            if (c > 0 && bassK > 1e-8 && set.levelDb < 12)
            {
                float want = std::min (q->loud, (float) (10 * std::log10 (bassK)) + set.levelDb);        // the bass is the ceiling
                if (ratios.n >= 3) { auto t = ratios.v; std::sort (t.begin(), t.begin() + ratios.n); want = std::min (t[(size_t) (ratios.n * 7 / 10)], (float) (10 * std::log10 (bassK)) + set.levelDb); } // and hits match each other
                if (evens) // around the volume the user mixed, not around the bass
                {
                    want = q->mixed; if (ratios.n >= 3) { double p = 0; for (int i = 0; i < ratios.n; ++i) p += std::pow (10.0, ratios[i] / 10); want = (float) (10 * std::log10 (p / ratios.n)); }
                    if (! q->levelled) q->trim = trim; want = std::min (want, (float) (10 * std::log10 (bassK)) + set.levelDb) + q->trim;
                }
                lift = std::clamp (want - q->loud, -30.0f, 12.0f); if (lift > 0 && ratios.n >= 3 && want - q->loud > 22) lift = 0; // a ghost note stays a ghost note
            }
            sh.liftDb = q->levelled ? std::min (q->s.liftDb, lift) : lift; q->levelled = true; q->s.liftDb = sh.liftDb; shots.write (q->id, sh);
        }
        if (set.onShots && q->tries < 10 && m > std::max (sh.a, q->nextTry)) // several looks at each hit, past its attack; the middle one counts
        {
            q->nextTry = m + 16; Shot look = sh; look.tuned = false; comparePitch (look, sh.a + 60 + 20 * q->tries++);
            if (look.tuned)
            {
                float c = look.cents; if (q->reads > 0) c += 1200 * std::round ((q->read[0] - c) / 1200); q->read[(size_t) q->reads++] = c; auto t = q->read; std::sort (t.begin(), t.begin() + q->reads);
                float mid = t[(size_t) q->reads / 2]; mid -= 1200 * std::round (mid / 1200); q->s.cents = mid; q->s.tuned = q->reads >= 2;
            }
        }
        sh.cents = q->s.cents; sh.tuned = q->s.tuned; if (sh.tuned) shots.write (q->id, set.onShots ? sh : withGlue (sh));
        if (set.onShots && set.follow) followBass (sh, m + gh);
        const float am = set.onShots || ! set.shapeOn ? 0.0f : set.shape;
        for (int64_t k = m + gh; k < m + gh + 8; ++k)
        {
            float g = 1;
            if (set.swell) { if (k >= sh.a && k < sh.b) { const float c = (float) (k - sh.a) / (float) std::max<int64_t> (1, sh.b - sh.a - 1); g = 1 - am * (1 - c * c); } }
            else if (sh.p - sh.a > (int64_t) (0.045 * lowRate) && k >= sh.a && k < sh.p)
            {
                float mx = 0; for (int64_t j = sh.a; j <= k; ++j) mx = std::max (mx, sideEnv.get (j));
                g = 1 - am * (1 - std::min (1.0f, mx / sh.peak));
            }
            rawG[(size_t) (k & kMask)] = std::min (rawG[(size_t) (k & kMask)], g);
        }
        for (int64_t k = m + lh; k < m + lh + 8; ++k) if (k >= sh.a && k < sh.b) rawL[(size_t) (k & kMask)] = withGlue (sh).liftDb + (set.onShots && set.even > 0 && set.levelDb < 12 ? bodyLift (k, q->top) : 0.0f);
    }
    // Even: a compressor that knows each hit. The body comes up towards the hit's own peak, the last tail and the noise do not
    float bodyLift (int64_t k, float top) const
    {
        const float x = envKM[(size_t) (k & kMask)]; if (x <= 0 || top <= 0) return 0;
        const float under = (float) (10 * std::log10 (top / x)), up = std::clamp (under, 0.0f, 10.0f), fade = std::clamp ((30 - under) / 14, 0.0f, 1.0f); return set.even * up * fade;
    }
    // loudest 50 ms of a hit after Even: closer to what the ear calls its volume than the top of the attack
    float bodyLoudness (const Shot& sh, float top, bool shaped)
    {
        const int W = std::max (1, (int) (0.050 * lowRate)); std::array<float, 256> win {}; double sum = 0, best = 0; const int w = std::min (W, 256); const Tie tie = shaped && set.follow ? tieTo (sh) : Tie {};
        for (int64_t k = sh.a; k < sh.b; ++k) { auto& o = win[(size_t) ((k - sh.a) % w)]; sum -= o; const float g = shaped ? tieGain (tie, sh, k) : 1.0f; o = envKM[(size_t) (k & kMask)] * (shaped ? (float) std::pow (10.0, bodyLift (k, top) / 10) * g * g : 1.0f); sum += o; best = std::max (best, sum / w); }
        return (float) best;
    }
    // Over the last seconds the layer keeps the volume it was mixed at, and stays clearly under the bass
    static constexpr float kUnderBass = 3.0f; // dB
    double sumMixed = 0, sumFree = 0, sumBass = 0; float trim = 0; int64_t balanced = 0;
    void balance (const Active& q)
    {
        const Shot& sh = q.s; const Tie tie = set.follow ? tieTo (sh) : Tie {}; double mixed = 0, free = 0;
        for (int64_t k = sh.a; k < sh.b; ++k) { const double x = envKM[(size_t) (k & kMask)], g = tieGain (tie, sh, k); mixed += x; free += x * g * g * std::pow (10.0, (bodyLift (k, q.top) + sh.liftDb - q.trim) / 10); }
        const int64_t from = std::max (balanced, sh.b - (int64_t) (8 * lowRate)); const double fade = std::exp (-(double) std::max<int64_t> (0, sh.b - from) / (8 * lowRate)); sumMixed = sumMixed * fade + mixed; sumFree = sumFree * fade + free; sumBass *= fade;
        for (int64_t k = from; k < sh.b; ++k) sumBass += envKS[(size_t) (k & kMask)]; balanced = std::max (balanced, sh.b);
        if (ratios.n >= 3 && sumFree > 0 && sumBass > 0) trim = (float) std::clamp (10 * std::log10 (std::min (sumMixed, sumBass * std::pow (10.0, (set.levelDb - kUnderBass) / 10)) / sumFree), -24.0, 4.0);
    }
    float pitchOf (const Ring<float, kHist>& r, int64_t from, int N, bool dark) const { return pitch ([&r] (int64_t k) { return r.get (k); }, from, N, dark, lowRate); }
    void comparePitch (Shot& sh, int64_t from) const
    {
        const auto& layer = set.onShots ? mainRaw : sideRaw; const auto& bass = set.onShots ? sideRaw : mainRaw; constexpr int N = 160;
        if (from + N > std::min (known, sh.b + 20) || subEnv().get (from + N / 5) < 0.2f * refSub() || subEnv().get (from + N * 4 / 5) < 0.2f * refSub()) return;
        const float b = pitchOf (bass, from, N, true), l = pitchOf (layer, from, N, false); if (b <= 0 || l <= 0) return;
        float c = 1200 * std::log2 (l / b); c -= 1200 * std::round (c / 1200); sh.cents = c; sh.tuned = true;
    }

    // Follow: a hit that belongs to a bass note takes over the attack and the end of that note.
    // Hits that lead into a note, or answer where the bass is silent, are left alone.
    struct Tie { bool on = false, attackOnly = false; float bp = 1; int64_t top = 0; };
    Tie tieTo (const Shot& sh) const
    {
        const auto ms = [this] (double x) { return (int64_t) (x * 0.001 * lowRate); }; const auto& B = subEnv(); const auto& L = shotEnv();
        float bp = 0; int64_t top = sh.a; for (int64_t k = sh.a; k < std::min ({ sh.b, sh.a + ms (160), known }); ++k) if (B.get (k) > bp) { bp = B.get (k); top = k; }
        if (bp < 0.12f * refSub() || bp < 1e-4f) return {};
        int64_t on = sh.a - ms (80); while (on < top && B.get (on) < 0.3f * bp) ++on; if (on > sh.a + ms (80)) return {};
        int64_t off = top; while (off < known && B.get (off) > 0.1f * bp) ++off;
        Tie t; t.on = true; t.bp = bp; t.top = top; t.attackOnly = sh.b - sh.a > (off - std::max (on, sh.a)) * 8 / 5; return t;
    }
    float tieGain (const Tie& t, const Shot& sh, int64_t k) const { return ! t.on || (t.attackOnly && k >= t.top) ? 1.0f : std::clamp (subEnv().get (k) / t.bp / std::max (shotEnv().get (k) / std::max (sh.peak, 1e-6f), 0.05f), 0.05f, 1.0f); }
    void followBass (const Shot& sh, int64_t from)
    {
        const Tie t = tieTo (sh); if (! t.on) return;
        for (int64_t k = from; k < from + 8; ++k)
        {
            if (k < sh.a || k >= sh.b + (int64_t) (0.040 * lowRate) || (t.attackOnly && k >= t.top)) continue;
            const float g = tieGain (t, sh, k); auto& r = rawG[(size_t) (k & kMask)]; r = std::min (r, g);
        }
    }
    Shot withGlue (Shot x) const { if (! set.onShots) x.liftDb = std::clamp (x.liftDb * set.glue, -4.0f, 4.0f); return x; }
    void stamp (Shot& x) const { x.ppq = ppqAt[(size_t) (x.a & kMask)]; x.ppqPeak = ppqAt[(size_t) (x.p & kMask)]; x.ppqEnd = ppqAt[(size_t) (x.b & kMask)]; }

    // Live, on the layer: hold every hit under the bass as it happens
    void liveLevel (int64_t n)
    {
        const float x = powKM[(size_t) ((n - 1) & kMask)]; liveK += (x - liveK) * (float) (1 - std::exp (-1 / ((x > liveK ? 0.004 : 0.060) * lowRate)));
        float g = 1; if (bassK > 1e-8 && set.levelDb < 12) { const float over = (float) (10 * std::log10 (std::max (1e-12, liveK / bassK))) - set.levelDb; if (over > 0) g = (float) std::pow (10.0, -over / 20); }
        liveG = g; gain.set (n, g); angle.set (n, 0);
    }
    float liveK = 0, liveCut = 120;

    // Live: no look-ahead. The peak and length of a shot are guessed from the shots before it
    void liveTick (int64_t n)
    {
        const float e = std::sqrt (std::max (0.0f, powS[(size_t) ((n - 1) & kMask)])), k = (float) (1 - std::exp (-1 / (0.004 * lowRate)));
        liveEnv += k * (e - liveEnv); refLive = std::max (refLive * (float) std::pow (10.0, -1.5 / 20.0 / lowRate), liveEnv);
        auto avg = [] (Small<float, 8>& v, float d) { float x = 0; for (int i = 0; i < v.n; ++i) x += v[i]; return v.n ? x / (float) v.n : d; };
        const float on = refLive * 0.063f; angle.set (n, 0); float g = 1;
        if (liveState == 0) { if (refLive > 1e-4f && liveEnv > on) { liveState = 1; liveMax = liveEnv; liveStart = n; livePeak = avg (livePeaks, refLive); liveLen = avg (liveLens, (float) (0.25 * lowRate)); } }
        if (liveState == 1)
        {
            liveMax = std::max (liveMax, liveEnv); const float c = std::min (1.0f, (float) (n - liveStart) / liveLen);
            g = set.swell ? 1 - set.shape * (1 - c * c) : 1 - set.shape * (1 - std::min (1.0f, liveMax / livePeak));
            if (liveEnv < liveMax * 0.75f && (! set.swell || c >= 1)) { livePeaks.push (liveMax); liveState = 2; }
        }
        if (liveState >= 1 && liveEnv < on * 0.8f)
        {
            if (liveState == 1) livePeaks.push (liveMax);
            liveLens.push ((float) (n - liveStart)); liveState = 0;
            Shot x; x.a = liveStart; x.b = n; x.p = liveStart; for (int64_t j = liveStart; j < n; ++j) if (powS[(size_t) (j & kMask)] > powS[(size_t) (x.p & kMask)]) x.p = j;
            x.peak = liveMax; stamp (x); shots.push (x);
        }
        liveG = g; gain.set (n, g);
    }
    float liveEnv = 0, refLive = 0, livePeak = 1, liveLen = 700;
};
} // namespace la

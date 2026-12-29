// engine_test main.f32 side.f32 out.f32 gain.f32 rate live shape glue swell auto  -> mono raw floats, random block sizes
#include "../src/Tuner.h"
#include "../src/Evener.h"
#include "../src/Ceiling.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <random>
static std::vector<float> rd (const char* f) { FILE* h = fopen (f, "rb"); fseek (h, 0, SEEK_END); auto n = ftell (h) / 4; rewind (h); std::vector<float> v ((size_t) n); fread (v.data(), 4, (size_t) n, h); fclose (h); return v; }
static void wr (const char* f, const std::vector<float>& v) { FILE* h = fopen (f, "wb"); fwrite (v.data(), 4, v.size(), h); fclose (h); }
int main (int, char** a)
{
    if (const char* m = getenv ("LA_EVENER")) // bass levelling alone: in.f32 - out.f32 gain.f32 rate
    {
        auto x = rd (a[1]); const double sr = atof (a[5]); const int L = (int) (0.36 * sr); auto e = std::make_unique<la::Evener>(); e->mix = (float) atof (m); e->prepare (sr, L); std::vector<float> g (x.size()); const auto t = std::chrono::steady_clock::now();
        for (int pass = 0; pass < 2; ++pass) { e->reset(); for (size_t i = 0; i < x.size() + (size_t) L; ++i) { e->listen (i < x.size() ? x[i] : 0.0f); const float q = e->gain(); if (i >= (size_t) L) g[i - (size_t) L] = q; } }
        const double ms = std::chrono::duration<double, std::milli> (std::chrono::steady_clock::now() - t).count(); for (int64_t i = 0; i < e->notes.count; ++i) { la::Evener::Note q; if (e->notes.read (i, q)) fprintf (stderr, "%.3f %.3f %.1f %.1f\n", q.t / sr, q.end / sr, q.level, q.gainDb); }
        for (size_t i = 0; i < x.size(); ++i) x[i] *= g[i]; wr (a[3], x); wr (a[4], g); printf ("cpu %.2f%% target %.1f\n", ms / 2 / (x.size() / sr * 1000) * 100, e->target()); return 0;
    }
    auto x = rd (a[1]), y = rd (a[2]); const double sr = atof (a[5]); auto e = std::make_unique<la::Engine>(); la::Settings s;
    s.live = atoi (a[6]) != 0; s.shape = (float) atof (a[7]); s.glue = (float) atof (a[8]); s.swell = atoi (a[9]) != 0; s.autoPhase = atoi (a[10]) != 0; s.onShots = atoi (a[11]) != 0; s.cutHz = (float) atof (a[12]); s.splitHz = (float) atof (a[13]); if (s.splitHz < 1) { s.splitAuto = true; s.splitHz = 300; } s.cutAuto = atoi (a[14]) != 0; s.levelDb = (float) atof (a[15]); const char* tr = a[16]; s.follow = a[17] != nullptr && atoi (a[17]) != 0;
    if (const char* ev = getenv ("LA_EVEN")) s.even = (float) atof (ev); e->prepare (sr, s.live); la::Tuner tn; const int tm = a[17] != nullptr && a[18] != nullptr ? atoi (a[18]) : 0; tn.prepare (sr, tm > 0); const bool only = tm > 9; const auto mode = (la::Tuner::Mode) (tm % 10); const int L = (only ? 0 : e->getLatency()) + tn.getLatency(); const auto n = x.size(); x.resize (n + (size_t) L, 0); y.resize (n + (size_t) L, 0);
    const auto y0 = y; std::mt19937 r (1); std::vector<float> g, cuts; int64_t gi = 0; auto t = std::chrono::steady_clock::now();
    for (size_t i = 0; i < x.size();)
    {
        const int b = (int) std::min<size_t> (1 + r() % 100, x.size() - i); float* p[1] = { x.data() + i };
        tn.process (p, 1, y.data() + i, b, mode); if (! only) e->process (p, 1, y.data() + i, b, s, -1, 0); i += (size_t) b;
        for (; gi < e->playhead.load(); ++gi) { g.push_back (e->gain.get (gi)); cuts.push_back (e->cutNow); cuts.push_back (e->splitNow); }
    }
    const double ms = std::chrono::duration<double, std::milli> (std::chrono::steady_clock::now() - t).count();
    x.erase (x.begin(), x.begin() + L); const char* cv = getenv ("LA_CEILING");
    if (s.even > 0 && s.onShots && ! s.live && ! (cv && cv[0] == '0')) { la::Ceiling c; c.prepare (sr, true); const int W = c.getLatency(), A = (int) (0.36 * sr); x.resize (n + (size_t) W, 0); for (int i = 0; i < A; ++i) c.hear (y0[(size_t) i], y0[(size_t) i]); for (size_t i = 0; i < x.size(); ++i) { const float q = i + A < n ? y0[i + A] : 0.0f, b = i < n ? y0[i] : 0.0f; c.hear (q, q); float* p[1] = { &x[i] }; const float* bb[1] = { &b }; c.process (p, 1, bb, 1, true); } x.erase (x.begin(), x.begin() + W); }
    wr (a[3], x); wr (a[4], g);
    int moved = 0; double sum = 0; for (int64_t i = 0; i < e->events.count; ++i) { la::Event q; if (e->events.read (i, q) && q.why == la::Why::moved) { ++moved; sum += q.gainDb; } }
    if (tr[0] != '-') wr (tr, cuts); for (int64_t i = 0; i < e->shots.count && tr[0] != '-'; ++i) { la::Shot h; if (e->shots.read (i, h)) fprintf (stderr, "%.2f %.1f %.0f\n", h.a / e->lowRate, h.liftDb, h.tuned ? h.cents : 9999.0f); }
    printf ("latency %d (%.0f ms) cpu %.2f%% events %lld moved %d mean %.2f shots %lld\n", L, L / sr * 1000, ms / (x.size() / sr * 1000) * 100, (long long) e->events.count.load(), moved, moved ? sum / moved : 0, (long long) e->shots.count.load());
}

#include "Editor.h"
#include "BinaryData.h"
using namespace juce;

namespace
{
constexpr float WX = 476, WY = 36, WW = 528, WH = 248, CX = 240, CY = 335;
struct K { const char *id, *name, *unit; bool phase; };
const K kCut { "cut", "Low cut", " Hz", true }, kLevel { "level", "Level", " dB", false };
const K kKnobs[] = { { "glue", "Glue", " %", false }, { "shape", "Shape", " %", false }, { "split", "Split", " Hz", true }, { "window", "Window", " ms", true }, { "glide", "Glide", " ms", true }, { "hold", "Hold below", " dB", true } };
const K& knob (int i, bool onShots) { return onShots && i == 0 ? kLevel : onShots && i == 1 ? kCut : kKnobs[i]; }
const Colour ivory (0xfff4f4f2), dim (0xffb9b9b6);

// outline of a bass guitar, right half then left half, neck up. Unit: about 150 px
std::vector<Point<float>> outline()
{
    static const float half[][2] = { { 0, -1.92f }, { .10f, -1.93f }, { .17f, -1.80f }, { .15f, -1.52f }, { .085f, -1.40f }, { .075f, -.30f }, { .10f, -.12f }, { .20f, -.10f }, { .34f, -.36f }, { .50f, -.44f }, { .56f, -.30f }, { .50f, -.05f }, { .40f, .18f }, { .42f, .36f }, { .56f, .60f }, { .60f, .86f }, { .50f, 1.10f }, { .28f, 1.24f }, { 0, 1.28f } };
    constexpr int n = 19; std::vector<Point<float>> all;
    auto side = [&] (bool left) { std::vector<Point<float>> p, o; for (int i = 0; i < n; ++i) p.push_back ({ half[i][0], half[i][1] - (left ? i == 8 ? .18f : i == 9 ? .26f : i == 10 ? .12f : 0.0f : 0.0f) });
        for (int i = 0; i < n - 1; ++i) { const auto a = p[(size_t) jmax (i - 1, 0)], b = p[(size_t) i], c = p[(size_t) i + 1], d = p[(size_t) jmin (i + 2, n - 1)]; for (int k = 0; k < 5; ++k) { const float t = (float) k / 5; o.push_back ((b * 2.0f + (c - a) * t + (a * 2.0f - b * 5.0f + c * 4.0f - d) * (t * t) + (b * 3.0f - a - c * 3.0f + d) * (t * t * t)) * 0.5f); } } o.push_back (p.back()); return o; };
    for (auto q : side (false)) all.push_back (q); auto l = side (true); for (auto it = l.rbegin(); it != l.rend(); ++it) all.push_back ({ -it->x, it->y });
    return all;
}
Rectangle<float> updateTag() { return { 88, 91, 146, 22 }; }
Rectangle<float> followTag() { return { 900, 254, 98, 24 }; }
Rectangle<float> tuneTag() { return { 784, 254, 108, 24 }; }
Rectangle<float> autoTag (int i) { return { 516 + 90 * (float) i - 23, 458.5f, 46, 17 }; }
String db (float x) { return (x >= 0 ? String ("+") : String::charToString (0x2212)) + String (std::abs (x), 1) + " dB"; }
Rectangle<float> tab (int i) { switch (i) { case 0: return { 804, 42, 62, 28 }; case 1: return { 868, 42, 62, 28 }; case 2: return { 812, 254, 44, 28 }; case 3: return { 858, 254, 66, 28 }; case 4: return { 926, 254, 62, 28 }; case 5: return { 34, 562, 40, 28 }; case 6: return { 78, 562, 44, 28 }; case 7: return { 138, 562, 72, 28 }; case 8: return { 214, 562, 68, 28 }; case 9: return { 286, 562, 70, 28 }; case 10: return { 932, 42, 60, 28 }; case 11: return { 730, 253, 136, 27 }; default: return { 872, 253, 128, 27 }; } }
}

LayerAlignEditor::LayerAlignEditor (LayerAlignProcessor& p) : AudioProcessorEditor (p), proc (p)
{
    base = ImageCache::getFromMemory (BinaryData::base_jpg, BinaryData::base_jpgSize); keysOn = ImageCache::getFromMemory (BinaryData::keys_on_png, BinaryData::keys_on_pngSize);
    body = outline();
    for (auto* r : { &v.low, &v.hil, &v.sideLow, &v.mainRaw, &v.sideRaw, &v.sideEnv, &v.mainEnv, &v.gain }) r->assign (la::Engine::kHist, 0.0f);
    std::fill (v.gain.begin(), v.gain.end(), 1.0f); setOpaque (true);
    const int w = proc.editorWidth; setResizable (true, true); getConstrainer()->setFixedAspectRatio (1040.0 / 610.0); setResizeLimits (624, 366, 2080, 1220); setSize (w, roundToInt (w * 610.0 / 1040.0)); startTimerHz (40); if (proc.updates == nullptr) proc.updates = std::make_shared<SharedResourcePointer<Updater>>(); updater->autoCheck();
}
String LayerAlignEditor::updateText() const
{
    switch (updater->state()) { case Updater::checking: return "Checking..."; case Updater::current: return "Up to date"; case Updater::offline: return "No connection"; case Updater::downloading: return "Getting " + updater->version(); case Updater::ready: return "Install " + updater->version(); case Updater::installing: return "Installing..."; case Updater::restart: return "Restart your DAW"; case Updater::failed: return "Update failed, retry"; default: return "Check for updates"; }
}
Font LayerAlignEditor::font (float h, bool bold, float squeeze) const { return Font (FontOptions ("Bahnschrift", h * 1.2f, bold ? Font::bold : Font::plain)).withHorizontalScale (squeeze); }

void LayerAlignEditor::pull()
{
    const ScopedLock l (proc.rebuildLock); auto& e = proc.engine; const auto ph = e.playhead.load();
    if (ph < v.ph) { v.upto = 0; v.ev.clear(); v.sh.clear(); }
    const int64_t end = jmax<int64_t> (0, ph + (int64_t) (e.getLatency() / jmax (1.0, std::round (proc.getSampleRate() / e.lowRate))) - 135), /* the filters lag this much */ from = jmax<int64_t> (0, end - la::Engine::kHist + 1, jmin (v.upto, end) - 1200);
    for (int64_t i = from; i < end; ++i)
    {
        const auto k = (size_t) (i & la::Engine::kMask); v.low[k] = e.low.get (i); v.hil[k] = e.hil.get (i); v.sideLow[k] = e.sideLow.get (i); v.mainRaw[k] = e.mainRaw.get (i); v.sideRaw[k] = e.sideRaw.get (i); v.sideEnv[k] = e.sideEnv.get (i); v.mainEnv[k] = e.mainEnv.get (i); v.gain[k] = i <= ph ? e.gain.get (i) : 1.0f;
    }
    v.upto = end; v.ph = ph; v.rate = e.lowRate; v.sidePeak = e.sidePeak; v.mainPeak = e.mainPeak; if (e.cutNow > 0) v.cut = e.cutNow; if (e.splitNow > 0) v.split = e.splitNow; v.ev.clear(); v.sh.clear(); const int64_t oldest = ph - (int64_t) chartSpan();
    for (int64_t n = e.events.count, i = jmax<int64_t> (0, n - 200); i < n; ++i) { la::Event q; if (e.events.read (i, q) && q.t >= oldest && q.t <= ph + 4) v.ev.push_back (q); }
    for (int64_t n = e.shots.count, i = jmax<int64_t> (0, n - 100); i < n; ++i) { la::Shot q; if (e.shots.read (i, q) && q.a >= oldest && q.a <= ph + 4) v.sh.push_back (q); }
}
double LayerAlignEditor::chartSpan() const { return jmin (16 * 60.0 / jmax (30.0, proc.bpm.load()) * v.rate, (double) la::Engine::kHist - 2500); }
float LayerAlignEditor::chartX (double ppq, int64_t t) const { const double f = ppq >= 0 ? std::fmod (ppq, 16.0) / 16 : std::fmod ((double) t, chartSpan()) / chartSpan(); return 480 + (float) f * 520; }

int LayerAlignEditor::currentShot() const
{
    if (v.sh.empty()) return -1; if (picked < 0) return (int) v.sh.size() - 1;
    int b = 0; for (int i = 1; i < (int) v.sh.size(); ++i) if (std::llabs (v.sh[(size_t) i].a - picked) < std::llabs (v.sh[(size_t) b].a - picked)) b = i;
    return b;
}
int LayerAlignEditor::currentEvent() const
{
    if (v.ev.empty()) return -1;
    if (picked < 0)
    {   // while playing, keep a hit where both layers meet on screen for a moment
        for (int i = (int) v.ev.size() - 1; i >= 0 && (double) (v.ph - v.ev[(size_t) i].t) < 0.6 * v.rate; --i) if (v.ev[(size_t) i].hasBest) return i;
        return (int) v.ev.size() - 1;
    }
    int b = 0; for (int i = 1; i < (int) v.ev.size(); ++i) if (std::llabs (v.ev[(size_t) i].t - picked) < std::llabs (v.ev[(size_t) b].t - picked)) b = i;
    return b;
}

void LayerAlignEditor::timerCallback()
{
    const bool sound = proc.engine.mainEnv.get (proc.engine.playhead.load()) > 1e-4f; moving = proc.hostPlaying || sound; if (moving) { pull(); picked = -1; sway += 0.022; } const float le = v.at (shots() ? v.mainEnv : v.sideEnv, (double) v.ph) / jmax (1e-5f, shots() ? v.mainPeak : v.sidePeak); hit = moving ? jmax (jlimit (0.0f, 1.0f, le), hit * 0.80f) : hit * 0.6f; { const float be = v.at (shots() ? v.sideEnv : v.mainEnv, (double) v.ph) / jmax (1e-5f, shots() ? v.sidePeak : v.mainPeak); auto swing = [&] (float& x, float to) { to = moving ? jlimit (0.0f, 1.0f, to) : 0.0f; x += (to - x) * (to > x ? 0.45f : 0.10f); if (x < 0.003f) x = 0; }; swing (swingBass, be); swing (swingLayer, le); }
    const int i = currentEvent(); const float want = on ("bypass") || on ("mode") || lev() ? 0.0f : ! on ("auto") ? degreesToRadians (value ("angle")) : i >= 0 ? v.ev[(size_t) i].angle : 0.0f;
    const float d = la::wrapPi (want - shown); shown = std::abs (d) < 0.002f || down == disc ? want : la::wrapPi (shown + d * 0.3f);
    if (waveView && ! tap() && --lufsWait <= 0) // loudness of the four bars, about once a second
    {
        lufsWait = 40; const ScopedLock l (proc.rebuildLock); auto& L = *proc.loop; const bool sh = shots();
        if (L.len > 0 && L.any()) { const int me = sh ? 0 : 2, other = sh ? 2 : 0; lufs.layer = L.loudness ([&] (int c, size_t i) { return L.ch[me + c][i]; }, 2).first; lufs.bass = L.loudness ([&] (int c, size_t i) { return L.ch[other + c][i]; }, 2).first; lufs.dry = L.loudness ([&] (int, size_t i) { return L.ch[4][i]; }, 1).first; const auto t = L.loudness ([&] (int c, size_t i) { return L.ch[c][i] + L.ch[2 + c][i]; }, 2); lufs.sum = t.first; lufs.peak = t.second; }
        else lufs = {};
    }
    String s; s << updateText() << shown << lufs.sum << lufs.layer << swingBass << swingLayer << (int) phaseView << (int) waveView << picked << getWidth() << (int) proc.sideConnected.load() << (moving ? String (v.ph) : String()); for (auto* id : { "auto", "bypass", "glue", "shape", "shapeMode", "split", "window", "glide", "hold", "mode", "on", "cut", "cutAuto", "splitAuto", "follow", "tune", "level", "even" }) s << "," << value (id);
    if (s != sig) { sig = s; repaint(); }
}

void LayerAlignEditor::paint (Graphics& g)
{
    g.addTransform (AffineTransform::scale ((float) getWidth() / 1040.0f)); g.setImageResamplingQuality (Graphics::highResamplingQuality);
    g.drawImage (base, { 0, 0, 1040, 610 });
    auto lit = [&] (Rectangle<float> r) { g.saveState(); g.reduceClipRegion (r.toNearestInt()); g.drawImage (keysOn, { 660, 296, 356, 76 }); g.restoreState(); };
    if (on ("auto")) lit ({ 660, 296, 183, 76 }); if (on ("bypass")) lit ({ 843, 296, 173, 76 });
    drawBass (g); if (waveView || tap()) drawWave (g); else if (phaseView) drawPhase (g); else drawShape (g); drawChart (g); drawText (g);
}

// A holographic bass. Its strings are the sound itself: white = bass, grey = layer, over the same moment, so they
// become one string when the phase fits. Drag sideways to turn the phase by hand.
void LayerAlignEditor::drawBass (Graphics& g)
{
    Graphics::ScopedSaveState keepOffTheLabels (g); g.reduceClipRegion (6, 90, 460, 460);
    const float a = (float) std::sin (sway) * 0.75f, ca = std::cos (a), sa = std::sin (a), ct = std::cos (0.2f), st = std::sin (0.2f);
    auto pr = [&] (float x, float y, float z) { const float u = x * ca + z * sa, w = -x * sa + z * ca, p = 4.6f / (4.6f + w), yy = y + 0.32f; return Point<float> (CX + (u * ct - yy * st) * p * 118, CY + (u * st + yy * ct) * p * 118); };
    auto slice = [&] (float z) { Path p; for (size_t i = 0; i < body.size(); ++i) { const auto q = pr (body[i].x, body[i].y, z); if (i) p.lineTo (q); else p.startNewSubPath (q); } p.closeSubPath(); return p; };
    auto line = [&] (Point<float> p, Point<float> q, float w) { g.drawLine (p.x, p.y, q.x, q.y, w); };
    const auto front = slice (-0.12f), back = slice (0.12f);
    g.setColour (Colour (0xe0101113)); g.fillPath (back); g.fillPath (front);
    for (float w = 22; w > 4; w -= 6) { g.setColour (Colours::white.withAlpha (0.012f + 0.030f * hit)); g.strokePath (front, PathStrokeType (w, PathStrokeType::curved)); }
    for (int k = 5; k >= 1; --k) { g.setColour (Colours::white.withAlpha (0.16f)); g.strokePath (slice (-0.12f + (float) k * 0.04f), PathStrokeType (1.0f)); }
    g.setColour (Colours::white.withAlpha (0.75f)); g.strokePath (back, PathStrokeType (1.4f)); g.setColour (Colours::white); g.strokePath (front, PathStrokeType (2.0f, PathStrokeType::curved));
    g.setColour (Colours::white.withAlpha (0.38f)); for (int f = 0; f < 17; ++f) { const float y = -1.36f + 1.5f * (1 - std::pow (2.0f, -(float) f / 11)); line (pr (-0.072f, y, -0.13f), pr (0.072f, y, -0.13f), 1.2f); }
    for (auto [y, w] : { std::pair { 0.30f, 0.15f }, { 0.55f, 0.15f }, { 0.92f, 0.17f } }) { Path p; p.addQuadrilateral (pr (-w, y - .05f, -.14f).x, pr (-w, y - .05f, -.14f).y, pr (w, y - .05f, -.14f).x, pr (w, y - .05f, -.14f).y, pr (w, y + .05f, -.14f).x, pr (w, y + .05f, -.14f).y, pr (-w, y + .05f, -.14f).x, pr (-w, y + .05f, -.14f).y); g.setColour (Colour (0xff0a0a0a)); g.fillPath (p); g.setColour (Colours::white); g.strokePath (p, PathStrokeType (1.5f)); }
    for (int i = 0; i < 4; ++i) g.fillEllipse (Rectangle<float> (8, 8).withCentre (pr (i % 2 ? .19f : -.19f, -1.82f + (float) i * .09f, -.08f)));

    // ---- the strings: calm, thin waves. The sound only gives the strength of each swing
    const float hz = proc.engine.noteHz.load(); if (swingBass > 0.2f) stringNow = hz <= 0 ? 0 : hz < 47 ? 0 : hz < 60 ? 1 : hz < 82 ? 2 : 3;
    const int ev = currentEvent(); const float apart = on ("mode") || ev < 0 || ! v.ev[(size_t) ev].hasBest ? 0.0f : la::wrapPi (v.ev[(size_t) ev].best - shown); // how far the layer is from the bass
    auto string = [&] (int k, float amp, float phase)
    {
        Path p; const float x = -0.054f + (float) k * 0.036f; constexpr int n = 90;
        for (int i = 0; i <= n; ++i) { const float u = (float) i / n, bell = std::sin (MathConstants<float>::pi * u), w = amp * bell * bell * std::sin (u * 15.7f - (float) sway * 9.0f + phase); const auto q = pr (x + w, -1.40f + u * 2.32f, -0.17f); if (i) p.lineTo (q); else p.startNewSubPath (q); }
        return p;
    };
    for (int k = 0; k < 4; ++k) if (k != stringNow) { const float near = 1.0f / (1.0f + 1.6f * (float) std::abs (k - stringNow)); g.setColour (Colours::white.withAlpha (0.42f + 0.25f * near * swingBass)); g.strokePath (string (k, 0.085f * near * swingBass, 0.45f * (float) (k - stringNow)), PathStrokeType (1.1f)); }
    if (swingLayer > 0.02f) { g.setColour (Colours::white.withAlpha (0.45f * jmin (1.0f, swingLayer * 2))); g.strokePath (string (stringNow, 0.125f * swingLayer, apart), PathStrokeType (1.3f, PathStrokeType::curved)); }
    const auto main = string (stringNow, 0.125f * swingBass, 0); for (float w = 7; w > 2; w -= 2.5f) { g.setColour (Colours::white.withAlpha (0.03f + 0.07f * swingBass)); g.strokePath (main, PathStrokeType (w, PathStrokeType::curved)); }
    g.setColour (Colours::white); g.strokePath (main, PathStrokeType (1.8f, PathStrokeType::curved));
}

void LayerAlignEditor::frame (Graphics& g, float x, float step) { g.reduceClipRegion (Rectangle<float> (WX - 4, WY - 4, WW + 8, WH + 8).toNearestInt()); g.setColour (Colour (0xff1d1d1d)); for (; x < WX + WW + 4; x += step) g.fillRect (std::round (x), WY - 4, 1.0f, WH + 8); }
void LayerAlignEditor::legend (Graphics& g, std::initializer_list<std::pair<const char*, int>> items)
{
    g.setColour (Colour (0xd2080808)); g.fillRect (WX - 4, WY + WH - 22, WW + 8, 26.0f); float x = WX + 10; const float y = WY + WH - 9; g.setFont (font (15));
    for (auto& [s, k] : items)
    {
        if (k == 2) { g.setColour (Colours::white); g.fillRect (x, y - 1.5f, 22.0f, 3.0f); } else if (k == 3) { g.setColour (Colour (0xff8e8e8c)); for (int i = 0; i < 4; ++i) g.fillRect (x + (float) i * 6, y - 1, 3.0f, 2.0f); } else { g.setColour (Colour (k ? 0xff777775 : 0xfff4f4f1)); g.fillRect (x, y - 6, 22.0f, 12.0f); }
        const float w = GlyphArrangement::getStringWidth (g.getCurrentFont(), s); g.setColour (Colour (0xffd8d8d5)); g.drawText (s, Rectangle<float> (x + 29, y - 10, w + 6, 20), Justification::centredLeft, false); x += 29 + w + 22;
    }
}
static void message (Graphics& g, const Font& f, const String& s) { g.setFont (f); g.setColour (dim); g.drawFittedText (s, Rectangle<float> (WX + 60, WY + 80, WW - 120, 60).toNearestInt(), Justification::centred, 2); }

void LayerAlignEditor::drawShape (Graphics& g)
{
    Graphics::ScopedSaveState ss (g); const int i = currentShot(); const float mid = WY + 122, A = 78;
    if (i < 0) { frame (g, WX, 35.2f); message (g, font (17), lev() ? "Press play. Each bass note shows up here. No sidechain needed." : proc.sideConnected ? "Press play. Each layer hit shows up here." : shots() ? "Put this on the layer and pick the bass as sidechain." : "Put this on the bass and pick the layer as sidechain."); return; }
    const auto h = v.sh[(size_t) i]; const double sp = jmax (0.5 * v.rate, (double) (h.b - h.a) * 1.35), t0 = (double) h.a - sp * 0.1; frame (g, WX, (float) (0.05 * v.rate / sp * WW));
    const bool by = on ("bypass"); const float ms = jmax (1e-5f, v.sidePeak), mm = jmax (1e-5f, v.mainPeak) * 1.45f; auto P = [&] (int k) { return t0 + (double) k / WW * sp; };
    const int heard = jlimit (0, (int) WW, (int) (((double) v.ph - t0) / sp * WW));
    auto body = [&] (auto f, int n) { Path p; p.startNewSubPath (WX, mid); for (int k = 0; k <= n; ++k) p.lineTo (WX + (float) k, mid - f (P (k))); for (int k = n; k >= 0; --k) p.lineTo (WX + (float) k, mid + f (P (k))); p.closeSubPath(); return p; };
    auto line = [&] (auto f, float sgn, int n) { Path p; for (int k = 0; k <= n; k += 2) { const float y = mid - sgn * f (P (k)); if (k) p.lineTo (WX + (float) k, y); else p.startNewSubPath (WX, y); } return p; };
    const float fixed = Decibels::decibelsToGain (h.liftDb); const bool level = lev(); auto gainAt = [&] (double p) { return by ? 1.0f : level ? fixed : v.at (v.gain, p); };
    auto side = [&] (double p) { return jmin (1.1f, v.at (v.sideEnv, p) / ms) * A; }; auto before = [&] (double p) { return v.at (v.mainEnv, p) / mm * A; }; auto after = [&] (double p) { return before (p) * gainAt (p); };
    ColourGradient gr (Colour (0xff8f8f8d), 0, mid - A, Colour (0xff8f8f8d), 0, mid + A, false); gr.addColour (0.5, Colour (0xff444443)); g.setGradientFill (gr); auto b = body (side, (int) WW); g.fillPath (b); g.setColour (Colour (0xffb4b4b1)); g.strokePath (b, PathStrokeType (1.3f));
    if (heard > 2)
    {
        const float c = by ? 1 : std::cos (shown), z = by ? 0 : std::sin (shown); Path w; for (int k = 0; k <= heard * 2; ++k) { const double p = t0 + (double) k / WW / 2 * sp; const float y = mid - (v.at (v.low, p) * c + v.at (v.hil, p) * z) * gainAt (p) / mm * A * 0.72f; if (k) w.lineTo (WX + (float) k / 2, y); else w.startNewSubPath (WX, y); }
        g.setColour (Colour (0xff0a0a0a)); g.strokePath (w, PathStrokeType (5, PathStrokeType::curved)); g.setColour (Colours::white); g.strokePath (w, PathStrokeType (2, PathStrokeType::curved));
    }
    for (float s : { -1.0f, 1.0f })
    {
        if (! by) { Path d; const float dash[] = { 2, 5 }; PathStrokeType (1.5f).createDashedStroke (d, line (before, s, (int) WW), dash, 2); g.setColour (Colour (0xff8e8e8c)); g.fillPath (d); }
        if (heard > 2) { auto p = line (after, s, heard); for (float w = 11; w > 3; w -= 4) { g.setColour (Colours::white.withAlpha (0.10f)); g.strokePath (p, PathStrokeType (w, PathStrokeType::curved)); } g.setColour (Colours::white); g.strokePath (p, PathStrokeType (3, PathStrokeType::curved)); }
    }
    if (level) legend (g, { { "BASS", 2 }, { "Before", 3 } }); else legend (g, { { shots() ? "LAYER" : "BASS", 2 }, { shots() ? "BASS" : "LAYER", 1 }, { "Before", 3 } });
    if (shots() && h.tuned) // is this hit playing the note of the bass?
    {
        const float c = h.cents, off = std::abs (c); const bool bad = off > 35; const String side = c > 0 ? " above bass" : " below bass", t = ! bad ? String ("In tune") : off < 75 ? String (roundToInt (off)) + " cents" + side : String (off / 100, 1) + " semitones" + side;
        const Rectangle<float> r (WX + 8, 42, ! bad ? 74.0f : off < 75 ? 160.0f : 184.0f, 24); g.setColour (bad ? Colour (0xfff1f1ee) : Colour (0xff1b1b1b)); g.fillRoundedRectangle (r, 4); g.setColour (bad ? Colour (0xff0b0b0b) : dim); g.setFont (font (14, true)); g.drawText (t, r, Justification::centred, false);
    }
}

void LayerAlignEditor::drawPhase (Graphics& g)
{
    Graphics::ScopedSaveState ss (g); const int i = currentEvent(); constexpr float span = 0.15f, pre = 0.012f; frame (g, WX + std::fmod (pre, 0.01f) / span * WW, 0.01f / span * WW);
    if (on ("mode")) { message (g, font (17), "Phase needs look-ahead, so it is off in Live. Switch to Mix to use it."); return; }
    if (i < 0) { message (g, font (17), "Press play. The two low ends show up here, hit by hit."); return; }
    const double t0 = (double) v.ev[(size_t) i].t - pre * v.rate; const float mid = WY + 118, A = 100, c = std::cos (shown), z = std::sin (shown); constexpr int n = 264; std::array<float, n + 1> M {}, S {}, O {}; float pm = 1e-5f, ps = 1e-5f;
    for (int k = 0; k <= n; ++k) { const double p = t0 + (double) k / n * span * v.rate; const float l = v.at (v.low, p), q = v.at (v.hil, p); O[(size_t) k] = l; M[(size_t) k] = l * c + q * z; S[(size_t) k] = v.at (v.sideLow, p); pm = jmax (pm, std::sqrt (l * l + q * q)); ps = jmax (ps, std::abs (S[(size_t) k])); }
    pm = jmax (pm, v.mainPeak * 0.5f); ps = jmax (ps, pm * 0.35f); auto X = [] (int k) { return WX + (float) k / n * WW; };
    auto path = [&] (auto f, bool close) { Path p; for (int k = 0; k <= n; ++k) { const float y = mid - f ((size_t) k) * A; if (k) p.lineTo (X (k), y); else p.startNewSubPath (X (k), y); } if (close) { p.lineTo (X (n), mid); p.lineTo (X (0), mid); p.closeSubPath(); } return p; };
    auto fm = [&] (size_t k) { return M[k] / pm; }; auto fs = [&] (size_t k) { return S[k] / ps; }; auto fo = [&] (size_t k) { return O[k] / pm; };
    auto both = [&] (size_t k) { const float a = fm (k), b = fs (k); return a * b > 0 ? (a > 0 ? jmin (a, b) : jmax (a, b)) : 0.0f; };
    ColourGradient gr (Colour (0xff8b8b89), 0, mid - A, Colour (0xff8b8b89), 0, mid + A, false); gr.addColour (0.5, Colour (0xff3c3c3b)); g.setGradientFill (gr); g.fillPath (path (fs, true)); g.setColour (Colour (0xfff4f4f1)); g.fillPath (path (both, true));
    g.setColour (Colour (0xff5a5a58)); g.fillRect (WX - 4, mid, WW + 8, 1.0f); g.setColour (Colour (0xffb4b4b1)); g.strokePath (path (fs, false), PathStrokeType (1.5f));
    if (std::abs (shown) > 0.05f) { Path d; const float dash[] = { 2, 5 }; PathStrokeType (1.5f).createDashedStroke (d, path (fo, false), dash, 2); g.setColour (Colour (0xff9a9a98)); g.fillPath (d); }
    auto m = path (fm, false); g.setColour (Colour (0xff0a0a0a)); g.strokePath (m, PathStrokeType (8, PathStrokeType::curved)); g.setColour (Colours::white.withAlpha (0.14f)); g.strokePath (m, PathStrokeType (7, PathStrokeType::curved)); g.setColour (Colours::white); g.strokePath (m, PathStrokeType (3, PathStrokeType::curved));
    legend (g, { { shots() ? "LAYER" : "BASS", 2 }, { shots() ? "BASS" : "LAYER", 1 }, { "Adding up", 0 } });
}

// Four bars: the kick in grey, bass and layer together in white. Wheel zooms in until the single waves show
void LayerAlignEditor::drawWave (Graphics& g)
{
    Graphics::ScopedSaveState ss (g); frame (g, WX + (float) ((std::ceil (waveFrom) - waveFrom) / waveSpan * WW), (float) (1 / waveSpan * WW));
    if (tap()) { message (g, font (17), "This copy only listens to the kick. Open the one on the layer to see the wave."); return; }
    const ScopedLock l (proc.rebuildLock); auto me = proc.loop; auto k = proc.hub->get(); const float mid = WY + 118, A = 104;
    g.setColour (Colour (0xff3a3a3a)); for (int b = 0; b <= 16; b += 4) { const float x = WX + (float) ((b - waveFrom) / waveSpan * WW); if (x > WX - 2) g.fillRect (x, WY - 4, 1.0f, WH + 8); }
    if (me->len == 0 || ! me->any()) { message (g, font (17), "Press play and let the four bars go by. Add a copy on the kick, set to Kick tap, to see it here too."); return; }
    auto ends = [&] (Loop& q, bool pair, std::array<float, 529>& lo, std::array<float, 529>& hi)
    {
        const double L = q.len; float top = 0; for (int i = 0; i < 528; ++i)
        {
            const auto a = (int64_t) ((waveFrom + (double) i / 528 * waveSpan) / 16 * L), b = jmax (a + 1, (int64_t) ((waveFrom + (double) (i + 1) / 528 * waveSpan) / 16 * L)); float mn = 9, mx = -9;
            for (auto j = a; j <= b && j < (int64_t) L; ++j) { const auto n = (size_t) j; const float x = 0.5f * (q.ch[0][n] + q.ch[1][n]) + (pair ? 0.5f * (q.ch[2][n] + q.ch[3][n]) : 0.0f); mn = jmin (mn, x); mx = jmax (mx, x); }
            if (mx < mn) mn = mx = 0; lo[(size_t) i] = mn; hi[(size_t) i] = mx; top = jmax (top, mx, -mn);
        }
        return top;
    };
    std::array<float, 529> wl {}, wh {}, kl {}, kh {}; const float tw = ends (*me, true, wl, wh), tk = k != nullptr && k->len > 0 ? ends (*k, false, kl, kh) : 0.0f, topDb = Decibels::gainToDecibels (jmax (1e-4f, tw, tk));
    // a fixed dB scale in 3 dB steps, so the same sound always has the same height
    if (topDb > ceiling || (waveSpan > 15.9 && topDb < ceiling - 7)) ceiling = jlimit (-30.0f, 6.0f, std::ceil (topDb / 3) * 3); const float scale = A / Decibels::decibelsToGain (ceiling);
    { const float half = A * 0.5012f; g.setColour (Colour (0xff343434)); for (float y : { mid - A, mid - half, mid + half, mid + A }) g.fillRect (WX - 4, y, WW + 8, 1.0f); }
    auto draw = [&] (auto& lo, auto& hi, Colour fill, Colour edge)
    {
        Path p; p.startNewSubPath (WX, mid - hi[0] * scale); for (int i = 1; i < 528; ++i) p.lineTo (WX + (float) i, mid - hi[(size_t) i] * scale); for (int i = 527; i >= 0; --i) p.lineTo (WX + (float) i, mid - lo[(size_t) i] * scale); p.closeSubPath();
        g.setColour (fill); g.fillPath (p); g.setColour (edge); g.strokePath (p, PathStrokeType (waveSpan < 2 ? 2.0f : 1.0f));
    };
    if (tk > 0) draw (kl, kh, Colour (0xff6c6c6a), Colour (0xffa8a8a5)); draw (wl, wh, Colours::white.withAlpha (0.80f), Colours::white);
    g.setColour (Colour (0x66ffffff)); g.fillRect (WX - 4, mid, WW + 8, 1.0f);
    if (proc.hostPlaying) { const double q = std::fmod (jmax (0.0, proc.ppqNow.load()), 16.0); const float x = WX + (float) ((q - waveFrom) / waveSpan * WW); if (x > WX && x < WX + WW) { g.setColour (Colours::white); g.fillRect (x, WY - 4, 1.5f, WH + 8); } }
    { g.setFont (font (13)); auto mark = [&] (float y, float d) { const auto t = String (roundToInt (d)).replace ("-", String::charToString (0x2212)) + " dB"; const Rectangle<float> r (WX + WW - 46, y, 48, 16); g.setColour (Colour (0xc8080808)); g.fillRect (r); g.setColour (dim); g.drawText (t, r, Justification::centred, false); }; mark (mid - A * 0.5012f + 1, ceiling - 6); }
    if (on ("bypass")) { const Rectangle<float> r (WX + 8, 42, 210, 26); g.setColour (Colour (0xfff1f1ee)); g.fillRoundedRectangle (r, 4); g.setColour (Colour (0xff0b0b0b)); g.setFont (font (15, true)); g.drawText ("Bypass is on: raw layer", r, Justification::centred, false); }
    if (tk > 0) legend (g, { { "KICK", 1 }, { "BASS + LAYER", 0 } }); else legend (g, { { "BASS + LAYER", 0 } });
    auto chip = [&] (int i, const char* s) { const auto r = tab (i); g.setColour (Colour (0xfff1f1ee)); g.fillRoundedRectangle (r, 4); g.setColour (Colour (0xff0b0b0b)); g.setFont (font (14, true)); g.drawText (s, r, Justification::centred, false); };
    chip (11, "Drag bass + layer"); if (tk > 0) chip (12, "Drag with kick");
}

void LayerAlignEditor::drawChart (Graphics& g)
{
    if (tap()) return;
    if (waveView)
    {
        auto cell = [&] (int i, const char* name, float x, const String& note) { const float left = 492 + 176 * (float) i; g.setFont (font (14)); g.setColour (dim); g.drawText (name, Rectangle<float> (left, 384, 170, 18), Justification::centredLeft, false); g.setFont (font (27, true, 0.9f)); g.setColour (Colours::white); g.drawText (x > -90 ? String (x, 1).replace ("-", String::charToString (0x2212)) + " LUFS" : String ("..."), Rectangle<float> (left, 401, 172, 30), Justification::centredLeft, false); g.setFont (font (14)); g.setColour (dim); g.drawText (note, Rectangle<float> (left, 432, 170, 18), Justification::centredLeft, false); };
        auto num = [] (float x) { return String (x, 1).replace ("-", String::charToString (0x2212)); }; const bool sh = shots(); const float moved = sh ? lufs.layer - lufs.dry : lufs.bass - lufs.dry;
        const String change = lufs.dry < -90 ? String() : on ("bypass") ? String ("bypassed") : "was " + num (lufs.dry); (void) moved;
        cell (0, "Bass", lufs.bass, sh ? String ("the reference") : change); cell (1, "Layer", lufs.layer, sh ? change : String ("sidechain")); cell (2, "Together", lufs.sum, lufs.peak > -90 ? "peak " + num (lufs.peak) + " dB" : String()); return;
    }
    g.setColour (Colour (0xff2a2a2a)); for (int i = 0; i <= 16; ++i) g.fillRect (480 + (float) i * 32.5f - 0.5f, 380 + (i % 4 ? 46.0f : 8.0f), 1.0f, i % 4 ? 8.0f : 46.0f);
    const double q = v.ev.empty() && v.sh.empty() ? -1 : ! v.sh.empty() ? v.sh.back().ppq : v.ev.back().ppq; g.setFont (font (13)); g.setColour (Colour (0xffa9a9a6));
    if (q >= 0) for (int i = 0; i < 4; ++i) g.drawText (String ((int) (std::floor (q / 16) * 4) + 1 + i), Rectangle<float> (484 + (float) i * 130, 438, 60, 16), Justification::centredLeft, false);
    if (! phaseView)
    {
        const int c = currentShot();
        for (int i = 0; i < (int) v.sh.size(); ++i)
        {
            auto& h = v.sh[(size_t) i]; const float x0 = chartX (h.ppq, h.a), w = (float) ((double) (h.b - h.a) / chartSpan() * 520), top = 40 * std::sqrt (jmin (1.0f, h.peak / jmax (1e-5f, shots() || lev() ? v.mainPeak : v.sidePeak)));
            if (i == c) { g.setColour (Colours::white.withAlpha (0.16f)); g.fillRect (x0 - 4, 382.0f, w + 8, 53.0f); }
            Path p; p.startNewSubPath (x0, 432); for (int k = 0; k <= 24; ++k) p.lineTo (x0 + w * (float) k / 24, 432 - top * jmin (1.0f, v.at (shots() || lev() ? v.mainEnv : v.sideEnv, (double) h.a + (double) (h.b - h.a) * k / 24) / jmax (1e-6f, h.peak))); p.lineTo (x0 + w, 432); p.closeSubPath();
            g.setColour (i == c ? Colours::white : Colour (0xff9b9b98)); g.fillPath (p); if (shots() && h.tuned && std::abs (h.cents) > 35) g.fillEllipse (x0 + w / 2 - 2.5f, 383, 5, 5); // a dot over hits that are off the note
        }
    }
    else
    {
        const int c = currentEvent();
        for (int i = 0; i < (int) v.ev.size(); ++i)
        {
            auto& e = v.ev[(size_t) i]; const float x = chartX (e.ppq, e.t), gain = on ("bypass") ? 0 : e.gainDb, z = jlimit (-10.0f, 36.0f, gain * 9); if (i == c) { g.setColour (Colours::white.withAlpha (0.16f)); g.fillRect (x - 7, 382.0f, 18.0f, 53.0f); }
            g.setColour (i == c ? Colours::white : gain != 0 ? Colour (0xffcfcfcc) : Colour (0xff6d6d6b)); if (std::abs (gain) > 0.04f) g.fillRect (x - 2, 430 - jmax (z, 0.0f), 8.0f, jmax (2.0f, std::abs (z))); else g.fillEllipse (x, 428, 4, 4);
        }
    }
}

void LayerAlignEditor::drawText (Graphics& g)
{
    const bool by = on ("bypass"), live = on ("mode"); String big, small;
    if (tap()) { big = "Kick"; small = "Sound is untouched"; }
    else if (waveView && ! by) { const int b0 = proc.loop->bar; big = b0 > 0 ? "Bars " + String (b0) : "Wave"; small = proc.hub->get() ? "to " + String (b0 + 3) + ", kick on" : "No kick tap yet"; }
    else if (by) { big = "Bypass"; small = shots() ? "Layer is untouched" : "Bass is untouched"; }
    else if (lev() && phaseView) { big = "0" + String::charToString (0xb0); small = "Phase is untouched"; }
    else if (lev()) { const int i = currentShot(); const float d = i < 0 ? 0.0f : v.sh[(size_t) i].liftDb; big = i < 0 ? String ("0 dB") : db (d); small = i < 0 ? "Waiting for the bass" : std::abs (d) < 0.05f ? "Already even" : "to match other notes"; }
    else if (! phaseView) { const int i = currentShot(); if (i < 0) { big = shots() ? "0 dB" : "0 ms"; small = "Waiting for the layer"; } else { auto& h = v.sh[(size_t) i]; if (shots()) { big = live ? String ("Live") : db (h.liftDb); small = live ? "held under the bass" : h.liftDb < -0.05f ? "to match the bass" : h.liftDb > 0.05f ? "to match the other hits" : "Already in place"; } else { big = String (roundToInt ((double) (h.p - h.a) / v.rate * 1000)) + " ms"; small = ! on ("shapeMode") ? "rise, Shape is off" : live ? "rise" : "rise, Glue " + db (h.liftDb); } } }
    else
    {
        const int i = currentEvent(); big = String (roundToInt (radiansToDegrees (shown))).replace ("-", String::charToString (0x2212)) + String::charToString (0xb0); small = live ? "Phase is off in Live" : i < 0 ? "Waiting for a hit" : "";
        if (small.isEmpty()) switch (v.ev[(size_t) i].why) { case la::Why::moved: small = db (v.ev[(size_t) i].gainDb) + (shots() ? " where they meet" : " low end"); break; case la::Why::noMain: small = shots() ? "No layer on this hit" : "No bass on this hit"; break; case la::Why::noSide: small = shots() ? "Layer plays alone" : "Bass plays alone"; break; case la::Why::noSharedLow: small = "No shared low end"; break; case la::Why::noGain: small = "No useful gain here"; break; }
    }
    { // version and updates
        const auto r = updateTag(); const auto us = updater->state(); const bool call = us == Updater::ready || us == Updater::restart; g.setFont (font (14)); g.setColour (dim); g.drawText ("v" + updater->self(), Rectangle<float> (40, r.getY(), 48, r.getHeight()), Justification::centredLeft, false);
        g.setColour (call ? Colour (0xfff1f1ee) : Colour (0xff1b1b1b)); g.fillRoundedRectangle (r, 4); g.setColour (call ? Colour (0xff0b0b0b) : dim); if (! call) g.drawRoundedRectangle (r.reduced (0.5f), 4, 1); g.setFont (font (13, true)); g.drawText (updateText(), r, Justification::centred, false);
    }
    g.setColour (ivory); g.setFont (font (44, true, 0.82f)); g.drawText (big, Rectangle<float> (476, 298, 190, 46), Justification::centredLeft, false); g.setFont (font (15)); g.drawText (small, Rectangle<float> (476, 342, 190, 20), Justification::centredLeft, false);
    g.setFont (font (22, true)); g.setColour (on ("auto") ? Colour (0xff0c0c0c) : ivory); g.drawText ("AUTO", Rectangle<float> (676, 307, 164, 54), Justification::centred, false); g.setFont (font (18, true)); g.setColour (by ? Colour (0xff0c0c0c) : ivory); g.drawText ("Bypass", Rectangle<float> (848, 307, 160, 54), Justification::centred, false);
    auto drawTab = [&] (int i, const char* s, bool sel) { const auto r = tab (i); if (i < 5 || i == 10) { g.setColour (Colour (0xdc0a0a0a)); g.fillRect (r); } g.setFont (font (i > 4 && i < 10 ? 14.0f : 15.0f, sel)); g.setColour (sel ? Colours::white : dim); g.drawText (s, r.withTrimmedBottom (3), Justification::centred, false); if (sel) g.fillRect (r.getX() + 4, r.getBottom() - 2, r.getWidth() - 8, 2.0f); };
    if (! tap()) { drawTab (0, shots() || lev() ? "Level" : "Shape", ! phaseView && ! waveView); drawTab (1, "Phase", phaseView && ! waveView); drawTab (10, "Wave", waveView); } if (! phaseView && ! waveView && ! shots() && ! tap() && ! lev()) { const int sm = roundToInt (value ("shapeMode")); drawTab (2, "Off", sm == 0); drawTab (3, "Follow", sm == 1); drawTab (4, "Swell", sm == 2); }     if (! phaseView && ! waveView && shots() && ! live) { const auto r = followTag(); const bool f = on ("follow"); g.setColour (f ? Colour (0xfff1f1ee) : Colour (0xff1b1b1b)); g.fillRoundedRectangle (r, 4); g.setColour (f ? Colour (0xff0b0b0b) : dim); if (! f) g.drawRoundedRectangle (r.reduced (0.5f), 4, 1); g.setFont (font (14, true)); g.drawText ("Follow bass", r, Justification::centred, false); const auto q = tuneTag(); const int tm = roundToInt (value ("tune")); g.setColour (tm ? Colour (0xfff1f1ee) : Colour (0xff1b1b1b)); g.fillRoundedRectangle (q, 4); g.setColour (tm ? Colour (0xff0b0b0b) : dim); if (! tm) g.drawRoundedRectangle (q.reduced (0.5f), 4, 1); g.drawText (tm == 0 ? "Tune: off" : tm == 1 ? "Tune: fine" : "Tune: to note", q, Justification::centred, false); }
    if (! tap()) { drawTab (5, "Mix", ! live); drawTab (6, "Live", live); } drawTab (7, "On layer", shots()); drawTab (8, "On bass", ! shots() && ! tap()); drawTab (9, "Kick tap", tap());
    const bool heard = v.sidePeak > 1e-4f; g.setFont (font (15)); g.setColour (heard ? ivory : dim); if (! tap() && ! lev()) g.fillEllipse (370, 571, 8, 8); if (! tap() && ! lev()) { g.setFont (font (14)); g.drawFittedText (! proc.sideConnected ? "No sidechain" : heard ? "Sidechain" : "No signal", Rectangle<int> (384, 562, 88, 26), Justification::centredLeft, 1); }
    for (int i = 0; i < 6; ++i)
    {
        auto& k = knob (i, shots()); auto* p = proc.state.getParameter (k.id); const float x = 516 + 90 * (float) i; const bool self = isAuto (i); const float hz = i == 2 ? v.split : v.cut, q = ((self ? p->convertTo0to1 (hz) : p->getValue()) - 0.5f) * 4.71f; const bool offNow = lev() || (k.phase && live && ! (i == 1 && shots())) || (i > 2 && ! on ("auto")) || (i == 0 && live && ! shots());
        if (! tap() && ! lev() && (i == 2 || (i == 1 && shots()))) { const auto r = autoTag (i); g.setColour (self ? Colour (0xfff1f1ee) : Colour (0xff1b1b1b)); g.fillRoundedRectangle (r, 4); g.setColour (self ? Colour (0xff0b0b0b) : dim); if (! self) g.drawRoundedRectangle (r.reduced (0.5f), 4, 1); g.setFont (font (13, true)); g.drawText ("AUTO", r, Justification::centred, false); }
        if (! tap() && i == 0 && ! live) { const bool e = on ("even"); const auto r = autoTag (0); g.setColour (e ? Colour (0xfff1f1ee) : Colour (0xff1b1b1b)); g.fillRoundedRectangle (r, 4); g.setColour (e ? Colour (0xff0b0b0b) : dim); if (! e) g.drawRoundedRectangle (r.reduced (0.5f), 4, 1); g.setFont (font (13, true)); g.drawText ("EVEN", r, Justification::centred, false); }
        Path m; m.addRoundedRectangle (-1.7f, -24, 3.4f, 15, 1.5f); g.setColour (Colour (0xff0d0d0d)); g.fillPath (m, AffineTransform::rotation (q).translated (x, 520));
        const float a = offNow || tap() ? 0.45f : 1.0f, val = value (k.id); g.setColour (ivory.withAlpha (a)); g.setFont (font (15, true)); g.drawText (k.name, Rectangle<float> (x - 45, 561, 90, 18), Justification::centred, false);
        g.setColour (Colour (0xffc9c9c6).withAlpha (a)); g.setFont (font (15)); g.drawText (self ? String (roundToInt (hz)) + k.unit : i == 1 && shots() && val < 20 ? String ("Off") : i == 0 && shots() ? (val >= 12 ? String ("Off") : std::abs (val) < 0.05f ? String ("0 dB") : db (val)) : (i == 5 || (i == 4 && val != std::floor (val)) ? String (val, 1) : String (roundToInt (val))) + (self || (i == 1 && shots() && val < 20) || (i == 0 && shots()) ? "" : k.unit), Rectangle<float> (x - 45, 579, 90, 18), Justification::centred, false);
    }
}

LayerAlignEditor::Hit LayerAlignEditor::hitAt (Point<float> p) const
{
    if (updateTag().contains (p)) return update;
    if (tap()) { for (int i = 7; i < 10; ++i) if (tab (i).contains (p)) return (Hit) (viewShape + i); return none; }
    for (int i = 0; i < 13; ++i) if (tab (i).contains (p) && (i < 2 || i > 4 || (! phaseView && ! waveView && ! shots() && ! lev())) && (i < 11 || waveView)) return (Hit) (viewShape + i);
    if (waveView && Rectangle<float> (WX, WY, WW, WH - 24).contains (p)) return wave;
    if (Rectangle<float> (40, 140, 400, 412).contains (p)) return disc; if (Rectangle<float> (676, 307, 164, 54).contains (p)) return keyAuto; if (Rectangle<float> (848, 307, 160, 54).contains (p)) return keyBypass; if (Rectangle<float> (472, 380, 536, 76).contains (p)) return chart;
    if (! tap() && shots() && ! phaseView && ! waveView && ! on ("mode") && followTag().contains (p)) return follow;
    if (! tap() && shots() && ! phaseView && ! waveView && ! on ("mode") && tuneTag().contains (p)) return tune;
    if (! tap() && ! on ("mode") && autoTag (0).expanded (4, 2).contains (p)) return even;
    if (! tap()) { if (shots() && autoTag (1).expanded (4, 2).contains (p)) return cutAuto; if (autoTag (2).expanded (4, 2).contains (p)) return splitAuto; }
    if (p.y > 478 && p.y < 600) for (int i = 0; i < 6; ++i) if (std::abs (p.x - (516 + 90 * (float) i)) < 43) return (Hit) (knob0 + i);
    return none;
}

void LayerAlignEditor::mouseMove (const MouseEvent& e) { const auto h = hitAt (toDesign (e)); setMouseCursor (h == none ? MouseCursor::NormalCursor : h == disc ? MouseCursor::LeftRightResizeCursor : h == wave || h == dragPair || h == dragAll ? MouseCursor::DraggingHandCursor : h >= knob0 ? MouseCursor::UpDownResizeCursor : MouseCursor::PointingHandCursor); }
void LayerAlignEditor::mouseDown (const MouseEvent& e)
{
    const auto p = toDesign (e); down = hitAt (p);
    switch (down)
    {
        case disc: if (on ("mode")) { down = none; break; } dragX = p.x; break;
        case keyAuto: if (on ("auto")) set ("angle", radiansToDegrees (shown)); else { set ("cutAuto", 1); set ("splitAuto", 1); set ("even", 1); } set ("auto", on ("auto") ? 0.0f : 1.0f); break; // AUTO on: everything by itself
        case tune: set ("tune", (float) ((roundToInt (value ("tune")) + 1) % 3)); break;
        case update:
            if (e.mods.isPopupMenu()) { PopupMenu m; m.addItem ("Check automatically", true, updater->automatic(), [u = updater] () mutable { u->setAutomatic (! u->automatic()); }); m.showMenuAsync (PopupMenu::Options().withMousePosition()); }
            else if (updater->state() == Updater::ready) updater->install(); else updater->check(); break;
        case even: set ("even", on ("even") ? 0.0f : 1.0f); break;
        case follow: set ("follow", on ("follow") ? 0.0f : 1.0f); break;
        case cutAuto: if (isAuto (1)) takeOver (1); else set ("cutAuto", 1); break; case splitAuto: if (isAuto (2)) takeOver (2); else set ("splitAuto", 1); break;
        case keyBypass: set ("bypass", on ("bypass") ? 0.0f : 1.0f); break;
        case viewShape: phaseView = waveView = false; break; case viewPhase: phaseView = true; waveView = false; break; case viewWave: waveView = true; break;
        case wave: dragX = p.x; panFrom = waveFrom; break; case dragPair: case dragAll: dragging = false; break; case onKick: set ("on", 2); break;
        case modeOff: set ("shapeMode", 0); break; case modeFollow: set ("shapeMode", 1); break; case modeSwell: set ("shapeMode", 2); break;
        case runMix: set ("mode", 0); break; case runLive: set ("mode", 1); break;
        case onShots: set ("on", 0); break; case onSub: set ("on", 1); break;
        case chart: if (! moving) { float best = 1e9f; auto look = [&] (double ppq, int64_t t) { const float d = std::abs (chartX (ppq, t) - p.x); if (d < best) { best = d; picked = t; } }; if (phaseView) for (auto& q : v.ev) look (q.ppq, q.t); else for (auto& q : v.sh) look (q.ppq, q.a); } break;
        case none: break;
        default: { const int i = down - knob0; phaseView = knob (i, shots()).phase; waveView = false; if (isAuto (i)) set (knob (i, shots()).id, i == 1 ? v.cut : v.split); dragY = p.y; dragV = proc.state.getParameter (knob (i, shots()).id)->getValue(); proc.state.getParameter (knob (i, shots()).id)->beginChangeGesture(); }
    }
    timerCallback();
}
void LayerAlignEditor::mouseDrag (const MouseEvent& e)
{
    const auto p = toDesign (e);
    if (down == wave) { waveFrom = jlimit (0.0, 16 - waveSpan, panFrom - (p.x - dragX) / WW * waveSpan); repaint(); }
    else if ((down == dragPair || down == dragAll) && ! dragging && e.getDistanceFromDragStart() > 5)
    {
        dragging = true; const auto f = proc.exportLoop (down == dragAll); if (f.existsAsFile()) performExternalDragDropOfFiles ({ f.getFullPathName() }, false, this); down = none;
    }
    else if (down == disc)
    {
        const float d = (p.x - dragX) * 0.012f; if (d == 0) return; dragX = p.x; phaseView = true; waveView = false; const float next = la::wrapPi (shown + d);
        if (on ("bypass")) set ("bypass", 0); if (on ("auto")) set ("auto", 0); set ("angle", radiansToDegrees (next)); shown = next; timerCallback();
    }
    else if (down >= knob0) { auto* q = proc.state.getParameter (knob (down - knob0, shots()).id); if (isAuto (down - knob0)) { if (std::abs (dragY - p.y) < 4) return; set (down == knob0 + 1 ? "cutAuto" : "splitAuto", 0); } q->setValueNotifyingHost (jlimit (0.0f, 1.0f, dragV + (dragY - p.y) / (e.mods.isShiftDown() ? 900.0f : 180.0f))); timerCallback(); }
}
void LayerAlignEditor::mouseUp (const MouseEvent&) { if (down >= knob0) proc.state.getParameter (knob (down - knob0, shots()).id)->endChangeGesture(); down = none; }
void LayerAlignEditor::mouseDoubleClick (const MouseEvent& e) { const auto h = hitAt (toDesign (e)); if (h == wave) { waveFrom = 0; waveSpan = 16; repaint(); } if (h >= knob0) { auto* p = proc.state.getParameter (knob (h - knob0, shots()).id); p->beginChangeGesture(); p->setValueNotifyingHost (p->getDefaultValue()); p->endChangeGesture(); if (h == knob0 + 1 && shots()) set ("cutAuto", 1); if (h == knob0 + 2) set ("splitAuto", 1); } }
void LayerAlignEditor::mouseWheelMove (const MouseEvent& e, const MouseWheelDetails& w) { const auto h = hitAt (toDesign (e)); if (h == wave) { const double u = (toDesign (e).x - WX) / WW, at = waveFrom + u * waveSpan; waveSpan = jlimit (0.25, 16.0, waveSpan * std::pow (0.5, w.deltaY * 2)); waveFrom = jlimit (0.0, 16 - waveSpan, at - u * waveSpan); repaint(); } if (h >= knob0) { takeOver (h - knob0); auto* p = proc.state.getParameter (knob (h - knob0, shots()).id); p->beginChangeGesture(); p->setValueNotifyingHost (jlimit (0.0f, 1.0f, p->getValue() + w.deltaY * 0.15f)); p->endChangeGesture(); } }

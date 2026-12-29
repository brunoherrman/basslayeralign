// ui_test main.f32 side.f32 kick.f32 outdir : runs the processor on real audio and saves pictures of the editor
#include "common.h"
#include "../src/Editor.h"
int main (int, char** a)
{
    setvbuf (stdout, nullptr, _IONBF, 0); juce::ScopedJuceInitialiser_GUI gui; const juce::File out (a[4]); auto x = rd (a[1]), y = rd (a[2]), k = rd (a[3]);
    auto run = [&] (LayerAlignProcessor& p, const std::vector<float>& side, double seconds)
    {
        Head h; p.setPlayHead (&h); p.setRateAndBufferSizeDetails (44100, 512); p.prepareToPlay (44100, 512); juce::AudioBuffer<float> b (4, 512); juce::MidiBuffer m; double cpu = 0; int n = 0;
        for (size_t i = 0; i + 512 < x.size() && (double) i < seconds * 44100; i += 512, ++n) { for (int c = 0; c < 2; ++c) { b.copyFrom (c, 0, x.data() + i, 512); b.copyFrom (2 + c, 0, side.data() + i, 512); } h.ppq = 640 + std::fmod ((double) i / 44100 * 2.5, 16.0); const auto t = juce::Time::getHighResolutionTicks(); p.processBlock (b, m); cpu += juce::Time::highResolutionTicksToSeconds (juce::Time::getHighResolutionTicks() - t); }
        p.setPlayHead (nullptr); printf ("cpu %.2f%% latency %d\n", cpu / (n * 512 / 44100.0) * 100, p.getLatencySamples());
    };
    auto shot = [&] (LayerAlignEditor& e, const char* name, float scale = 1.5f) { for (int i = 0; i < 40; ++i) e.refresh(); auto img = e.createComponentSnapshot (e.getLocalBounds(), true, scale); auto f = out.getChildFile (name); f.deleteFile(); juce::FileOutputStream s (f); juce::PNGImageFormat().writeImageToStream (img, s); };
    { auto pp = std::make_unique<LayerAlignProcessor>(); auto& p = *pp; LayerAlignEditor e (p); shot (e, "ui_empty.png"); }
    { auto pp = std::make_unique<LayerAlignProcessor>(); auto& p = *pp; LayerAlignEditor e (p); run (p, y, 15.05); shot (e, "ui_shape.png"); const auto t = juce::Time::getMillisecondCounterHiRes(); for (int i = 0; i < 20; ++i) e.createComponentSnapshot (e.getLocalBounds(), true, 1.0f); printf ("paint %.1f ms\n", (juce::Time::getMillisecondCounterHiRes() - t) / 20); }
    { auto pp = std::make_unique<LayerAlignProcessor>(); auto& p = *pp; LayerAlignEditor e (p); run (p, y, 15.05); e.phaseView = true; shot (e, "ui_phase.png"); }
    { auto pp = std::make_unique<LayerAlignProcessor>(); auto& p = *pp; p.state.getParameter ("on")->setValueNotifyingHost (0.5f); p.state.getParameter ("shapeMode")->setValueNotifyingHost (0.5f); p.state.getParameter ("even")->setValueNotifyingHost (0); LayerAlignEditor e (p); std::swap (x, y); run (p, y, 15.05); shot (e, "ui_sub.png"); }
    { const auto kx = x; for (size_t i = 0; i < x.size(); ++i) x[i] *= (i / 35280) % 3 == 1 ? 0.5f : 1.0f; auto pp = std::make_unique<LayerAlignProcessor>(); pp->state.getParameter ("on")->setValueNotifyingHost (0.5f); LayerAlignEditor e (*pp); run (*pp, y, 13.05); shot (e, "ui_even_bass.png"); e.phaseView = true; shot (e, "ui_even_bass_phase.png", 1.0f); x = kx; } // x is the bass here
    { // kick tap in one copy, layer in the other, and the exported loop checked against the parts
        std::swap (x, y); auto kp = std::make_unique<LayerAlignProcessor>(), pp = std::make_unique<LayerAlignProcessor>(); kp->state.getParameter ("on")->setValueNotifyingHost (1); LayerAlignEditor ke (*kp), e (*pp); const auto keep = x; x = k; run (*kp, k, 13.5); x = keep; run (*pp, y, 14.0); e.waveView = true; shot (e, "ui_wave.png", 1.5f); pp->state.getParameter ("bypass")->setValueNotifyingHost (1); shot (e, "ui_wave_byp.png", 1.5f); pp->state.getParameter ("bypass")->setValueNotifyingHost (0); pp->state.getParameter ("splitAuto")->setValueNotifyingHost (0); e.waveView = false; shot (e, "ui_man.png", 1.5f); pp->state.getParameter ("splitAuto")->setValueNotifyingHost (1); shot (ke, "ui_tap.png", 1.0f);
        for (bool wk : { false, true }) { auto f = pp->exportLoop (wk); juce::AudioFormatManager m; m.registerBasicFormats(); std::unique_ptr<juce::AudioFormatReader> r (m.createReaderFor (f)); juce::AudioBuffer<float> b (2, (int) r->lengthInSamples); r->read (&b, 0, b.getNumSamples(), 0, true, true); float d = 0; auto& L = *pp->loop; auto& K = *kp->loop; for (int s = 0; s < b.getNumSamples(); ++s) d = juce::jmax (d, std::abs (b.getSample (0, s) - L.ch[0][(size_t) s] - L.ch[2][(size_t) s] - (wk ? K.ch[0][(size_t) s] : 0.0f)));
            // the bass inside the loop must sit exactly where the song has it
            float off = 0; for (int s = 40000; s < 200000; ++s) off = juce::jmax (off, std::abs (L.ch[2][(size_t) s] - y[(size_t) s])); printf ("%s %.2f s, error %.2g, bass placement error %.2g\n", f.getFileName().toRawUTF8(), r->lengthInSamples / r->sampleRate, d, off); r = nullptr; f.deleteFile(); }
        for (double sec : { 14.03, 13.75 }) { LayerAlignProcessor* q = pp.get(); LayerAlignEditor z (*q); run (*q, y, sec); shot (z, sec > 14 ? "ui_live_a.png" : "ui_live_b.png", 1.0f); }
    }
    for (int k = 0; k < 4; ++k) // strings in motion: keep the clock running between frames
    { auto pp = std::make_unique<LayerAlignProcessor>(); LayerAlignEditor e (*pp); if (k == 3) pp->state.getParameter ("bypass")->setValueNotifyingHost (1); run (*pp, y, 13.70 + k * 0.11); for (int i = 0; i < 6 + k * 5; ++i) e.refresh(); auto img = e.createComponentSnapshot (e.getLocalBounds(), true, 1.5f); auto f = out.getChildFile ("swing_" + juce::String (k) + ".png"); f.deleteFile(); juce::FileOutputStream o (f); juce::PNGImageFormat().writeImageToStream (img, o); }
}

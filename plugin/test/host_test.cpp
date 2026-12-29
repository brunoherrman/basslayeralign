// host_test plugin.vst3 main.f32 side.f32 : loads the real VST3 like a DAW, checks buses, latency, state, transparency, editor
#include "common.h"
int main (int, char** a)
{
    setvbuf (stdout, nullptr, _IONBF, 0); juce::ScopedJuceInitialiser_GUI gui; juce::AudioPluginFormatManager fm; fm.addFormat (std::make_unique<juce::VST3PluginFormat>()); juce::OwnedArray<juce::PluginDescription> d; auto x = rd (a[2]), y = rd (a[3]);
    for (auto* f : fm.getFormats()) f->findAllTypesForFile (d, juce::File (a[1]).getFullPathName()); if (d.isEmpty()) { puts ("FAIL not a plugin"); return 1; }
    juce::String err; auto p = fm.createPluginInstance (*d[0], 48000, 512, err); if (p == nullptr) { printf ("FAIL %s\n", err.toRawUTF8()); return 1; }
    printf ("loaded %s by %s, inputs %d outputs %d params %d\n", p->getName().toRawUTF8(), d[0]->manufacturerName.toRawUTF8(), p->getTotalNumInputChannels(), p->getTotalNumOutputChannels(), p->getParameters().size());
    auto par = [&] (const char* n) -> juce::AudioProcessorParameter* { for (auto* q : p->getParameters()) if (q->getName (64) == n) return q; return nullptr; }; bool ok = true;
    auto run = [&] (const char* name, double sr, int block)
    {
        Head h; p->setPlayHead (&h); p->releaseResources(); p->setRateAndBufferSizeDetails (sr, block); p->prepareToPlay (sr, block); const int L = p->getLatencySamples(); juce::AudioBuffer<float> b (juce::jmax (p->getTotalNumInputChannels(), 2), block); juce::MidiBuffer m; float diff = 0, peak = 0; bool finite = true;
        for (size_t i = 0; i + (size_t) block < x.size(); i += (size_t) block) { b.clear(); for (int c = 0; c < b.getNumChannels(); ++c) b.copyFrom (c, 0, (c < 2 ? x : y).data() + i, block); h.ppq = (double) i / sr * 2.5; p->processBlock (b, m); for (int s = 0; s < block; ++s) { const auto o = b.getSample (0, s); const auto k = (int64_t) i + s - L; finite = finite && std::isfinite (o); peak = juce::jmax (peak, std::abs (o)); if (k >= 0) diff = juce::jmax (diff, std::abs (o - x[(size_t) k])); } }
        p->setPlayHead (nullptr); printf ("%-10s sr %.0f block %d latency %d peak %.3f max diff to delayed input %.3g %s\n", name, sr, block, L, peak, diff, finite ? "" : "NOT FINITE"); ok = ok && finite; return diff;
    };
    ok = run ("default", 44100, 512) > 0.01f && ok; run ("default", 48000, 64); run ("default", 96000, 1024); run ("default", 44100, 37); run ("default", 44100, 4096);
    par ("Shape")->setValue (0); par ("Glue")->setValue (0); par ("Low cut auto")->setValue (0); par ("Level")->setValue (1); par ("Low cut")->setValue (0); par ("Auto phase")->setValue (0); ok = run ("zeroed", 44100, 512) < 1e-30f && ok; par ("Shape")->setValue (1); par ("Bypass")->setValue (1); ok = run ("bypassed", 44100, 512) < 1e-30f && ok; par ("Bypass")->setValue (0);
    juce::MemoryBlock st; p->getStateInformation (st); par ("Shape")->setValue (0.2f); p->setStateInformation (st.getData(), (int) st.getSize()); juce::MessageManager::getInstance()->runDispatchLoopUntil (100); printf ("state restored: Shape %.2f\n", par ("Shape")->getValue()); ok = ok && std::abs (par ("Shape")->getValue() - 1) < 0.01f;
    par ("Mode")->setValue (1); juce::AudioBuffer<float> tmp (juce::jmax (2, p->getTotalNumInputChannels()), 512); juce::MidiBuffer mm; tmp.clear(); p->processBlock (tmp, mm); juce::MessageManager::getInstance()->runDispatchLoopUntil (300); printf ("Live latency %d\n", p->getLatencySamples()); ok = ok && p->getLatencySamples() == 0; printf ("bypass now %.0f\n", par ("Bypass")->getValue()); par ("Bypass")->setValue (0); par ("Low cut")->setValue (0.4f); ok = run ("live", 44100, 512) > 0.001f && ok;
    par ("Mode")->setValue (0); par ("Tune layer to bass")->setValue (0.5f); par ("Bypass")->setValue (1); tmp.clear(); p->processBlock (tmp, mm); juce::MessageManager::getInstance()->runDispatchLoopUntil (300); { const float d = run ("tuned run, bypassed", 44100, 512); ok = d < 1e-30f && p->getLatencySamples() > 20000 && ok; } par ("Bypass")->setValue (0); ok = run ("tuned run", 48000, 512) > 0.001f && ok;
    par ("Bypass")->setValue (0); par ("Plugin is on")->setValue (1); tmp.clear(); p->processBlock (tmp, mm); juce::MessageManager::getInstance()->runDispatchLoopUntil (300); { const float d = run ("tap run", 44100, 512); ok = d < 1e-30f && p->getLatencySamples() == 0 && ok; }
    par ("Plugin is on")->setValue (0.5f); tmp.clear(); p->processBlock (tmp, mm); juce::MessageManager::getInstance()->runDispatchLoopUntil (300);
    { // bass levelling: the output must be the input times a gain that stands still inside a note
        const int L = p->getLatencySamples(), B = 512; std::vector<float> o; juce::AudioBuffer<float> b (juce::jmax (p->getTotalNumInputChannels(), 2), B); for (size_t i = 0; i + B < y.size(); i += B) { b.clear(); for (int c = 0; c < 2; ++c) b.copyFrom (c, 0, y.data() + i, B); p->processBlock (b, mm); for (int s = 0; s < B; ++s) o.push_back (b.getSample (0, s)); }
        int moving = 0, all = 0; float worst = 0; double prev = 0; for (size_t i = (size_t) L + 1; i < o.size(); ++i) { const float in = y[i - (size_t) L]; if (std::abs (in) < 0.02f) continue; const double g = o[i] / in; ++all; if (prev > 0 && std::abs (g - prev) > 1e-5) ++moving; worst = juce::jmax (worst, (float) std::abs (20 * std::log10 (std::abs (g) + 1e-9))); prev = g; }
        printf ("bass levelling: latency %d, gain up to %.1f dB, moving on %.2f%% of samples\n", L, worst, 100.0 * moving / juce::jmax (1, all)); ok = ok && L > 0 && worst < 9.1f && moving < all / 10;
    }
    for (int i = 0; i < 5; ++i) { std::unique_ptr<juce::AudioProcessorEditor> e (p->createEditorIfNeeded()); if (e == nullptr) { ok = false; puts ("no editor"); break; } if (i == 0) printf ("editor %dx%d\n", e->getWidth(), e->getHeight()); e->addToDesktop (0); e->setTopLeftPosition (-3000, 0); e->setVisible (true); juce::MessageManager::getInstance()->runDispatchLoopUntil (120); }
    puts (ok ? "ALL OK" : "FAILED"); return ok ? 0 : 1;
}

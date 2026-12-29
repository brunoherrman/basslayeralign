// render_vst3 plugin.vst3 name comp.bin ctrl.bin notes.txt(sample key vel on) seconds out.f32 : plays a VST3 instrument with a saved state, stereo floats out
#include "common.h"
int main (int, char** a)
{
    setvbuf (stdout, nullptr, _IONBF, 0); juce::ScopedJuceInitialiser_GUI gui; juce::AudioPluginFormatManager fm; fm.addFormat (std::make_unique<juce::VST3PluginFormat>()); juce::OwnedArray<juce::PluginDescription> d;
    for (auto* f : fm.getFormats()) f->findAllTypesForFile (d, a[1]); juce::PluginDescription* pick = nullptr; for (auto* q : d) { printf ("found %s\n", q->name.toRawUTF8()); if (pick == nullptr || q->name == a[2]) pick = q; } if (! pick) return 1;
    juce::String err; auto p = fm.createPluginInstance (*pick, 44100, 256, err); if (! p) { puts (err.toRawUTF8()); return 1; }
    juce::XmlElement x ("VST3PluginState"); for (int i = 0; i < 2; ++i) { juce::MemoryBlock m; juce::File (a[3 + i]).loadFileAsData (m); if (m.getSize() > 0) x.createNewChildElement (i ? "IEditController" : "IComponent")->addTextElement (m.toBase64Encoding()); }
    juce::MemoryBlock st; juce::AudioProcessor::copyXmlToBinary (x, st); p->setStateInformation (st.getData(), (int) st.getSize()); juce::MessageManager::getInstance()->runDispatchLoopUntil (1500);
    Head h; p->setPlayHead (&h); p->enableAllBuses(); p->setRateAndBufferSizeDetails (44100, 256); p->prepareToPlay (44100, 256); const int ch = juce::jmax (p->getTotalNumInputChannels(), p->getTotalNumOutputChannels(), 2); juce::AudioBuffer<float> b (ch, 256);
    struct N { int s, k, v, on; }; std::vector<N> n; { auto l = juce::StringArray::fromLines (juce::File (a[5]).loadFileAsString()); for (auto& q : l) { auto t = juce::StringArray::fromTokens (q, false); if (t.size() > 3) n.push_back ({ t[0].getIntValue(), t[1].getIntValue(), t[2].getIntValue(), t[3].getIntValue() }); } }
    const int total = (int) (atof (a[6]) * 44100); std::vector<float> o; size_t j = 0;
    for (int i = 0; i < total; i += 256) { b.clear(); juce::MidiBuffer m; while (j < n.size() && n[j].s < i + 256) { m.addEvent (n[j].on ? juce::MidiMessage::noteOn (1, n[j].k, (juce::uint8) n[j].v) : juce::MidiMessage::noteOff (1, n[j].k), juce::jmax (0, n[j].s - i)); ++j; } h.ppq = 640 + i / 44100.0 * 2.5; p->processBlock (b, m); if (i % 25600 == 0) juce::MessageManager::getInstance()->runDispatchLoopUntil (1); for (int s = 0; s < 256; ++s) for (int c = 0; c < 2; ++c) o.push_back (b.getSample (c, s)); }
    p->setPlayHead (nullptr); juce::File (a[7]).replaceWithData (o.data(), o.size() * 4); printf ("latency %d\n", p->getLatencySamples());
}

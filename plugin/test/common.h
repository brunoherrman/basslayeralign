#pragma once
#include <juce_audio_utils/juce_audio_utils.h>
struct Head : juce::AudioPlayHead { double ppq = 0, bpm = 150; bool play = true; juce::Optional<PositionInfo> getPosition() const override { PositionInfo p; p.setIsPlaying (play); p.setBpm (bpm); p.setPpqPosition (ppq); return p; } };
inline std::vector<float> rd (const juce::String& f) { juce::MemoryBlock m; juce::File (f).loadFileAsData (m); auto* p = (const float*) m.getData(); return { p, p + m.getSize() / 4 }; }

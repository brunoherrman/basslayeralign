#pragma once
#include "Tuner.h"
#include "Loop.h"
#include "Evener.h"
#include "Ceiling.h"

class LayerAlignProcessor final : public juce::AudioProcessor, private juce::AudioProcessorValueTreeState::Listener, private juce::AsyncUpdater
{
public:
    LayerAlignProcessor();
    ~LayerAlignProcessor() override;
    void prepareToPlay (double, int) override;
    void releaseResources() override {}
    void reset() override { engine.reset(); tuner.reset(); evener.reset(); ceiling.reset(); noteSeen = 0; }
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;
    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "BassLayerAlign"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;
    juce::AudioProcessorParameter* getBypassParameter() const override { return state.getParameter ("bypass"); }

    juce::AudioProcessorValueTreeState state;
    la::Engine engine;
    la::Tuner tuner;
    la::Evener evener;
    la::Ceiling ceiling;
    bool levelsBass() const { return *pOn > 0.5f && *pOn < 1.5f && *pEven > 0.5f && ! liveWanted(); } // on the bass, Even on: volume only
    int totalLatency() const { return engine.getLatency() + tuner.getLatency() + ceiling.getLatency(); }
    std::atomic<bool> hostPlaying { false }, sideConnected { false };
    std::atomic<double> bpm { 120 }, ppqNow { -1 };
    juce::CriticalSection rebuildLock; // editor reads vs. engine rebuild (never taken by the audio thread)
    int editorWidth = 1040; std::shared_ptr<void> updates; // set by the first editor, so an update survives closing the window
    std::shared_ptr<Loop> loop = std::make_shared<Loop>();
    juce::SharedResourcePointer<KickHub> hub;
    bool isKickTap() const { return *pOn > 1.5f; }
    juce::File exportLoop (bool withKick); // writes the four bars as WAV, returns the file

private:
    void parameterChanged (const juce::String&, float) override { triggerAsyncUpdate(); }
    void handleAsyncUpdate() override;
    bool liveWanted() const { return *pLive > 0.5f; }
    std::atomic<float>*pAuto, *pBypass, *pSwell, *pLive, *pOn, *pCut, *pCutAuto, *pSplitAuto, *pFollow, *pTune, *pLevel, *pEven, *pAngle, *pGlue, *pShape, *pSplit, *pWindow, *pGlide, *pHold;
    std::vector<float> side, bassDelay[2], dryDelay[2]; int64_t bassPos = 0, noteSeen = 0; float evenWet = 0;
    float wet = 1; double rate = 0; bool builtLive = false, builtTap = false, builtTune = false;
    bool tuneWanted() const { return *pTune > 0.5f && ! liveWanted() && ! isKickTap() && *pOn < 0.5f; }
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LayerAlignProcessor)
};

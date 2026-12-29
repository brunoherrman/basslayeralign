#pragma once
#include "Plugin.h"
#include "Updater.h"

class LayerAlignEditor final : public juce::AudioProcessorEditor, public juce::DragAndDropContainer, private juce::Timer
{
public:
    explicit LayerAlignEditor (LayerAlignProcessor&);
    void paint (juce::Graphics&) override;
    void resized() override { proc.editorWidth = getWidth(); }
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    void refresh() { timerCallback(); }
    bool phaseView = false, waveView = false;

private:
    // a private copy of the engine's history, so the picture stays when the transport stops
    struct View
    {
        std::vector<float> low, hil, sideLow, mainRaw, sideRaw, sideEnv, mainEnv, gain; int64_t upto = 0, ph = 0; double rate = 2756.25; float sidePeak = 0, mainPeak = 0, cut = 120, split = 300; std::vector<la::Event> ev; std::vector<la::Shot> sh;
        float at (const std::vector<float>& v, double p) const { const auto i = (int64_t) std::floor (p); const float f = (float) (p - (double) i); auto g = [&] (int64_t k) { return k < 0 || k >= upto || k <= upto - la::Engine::kHist ? 0.0f : v[(size_t) (k & la::Engine::kMask)]; }; return g (i) + (g (i + 1) - g (i)) * f; }
    } v;
    enum Hit { none, disc, keyAuto, keyBypass, chart, viewShape, viewPhase, modeOff, modeFollow, modeSwell, runMix, runLive, onShots, onSub, onKick, viewWave, dragPair, dragAll, wave, follow, tune, cutAuto, splitAuto, even, update, knob0 };
    Hit hitAt (juce::Point<float>) const;
    juce::Point<float> toDesign (const juce::MouseEvent& e) const { return e.position * (1040.0f / (float) getWidth()); }
    void timerCallback() override;
    void pull();
    int currentShot() const; int currentEvent() const;
    void drawBass (juce::Graphics&); void drawShape (juce::Graphics&); void drawPhase (juce::Graphics&); void drawChart (juce::Graphics&); void drawWave (juce::Graphics&); void drawText (juce::Graphics&); void frame (juce::Graphics&, float gridX, float gridStep);
    void legend (juce::Graphics&, std::initializer_list<std::pair<const char*, int>>);
    float chartX (double ppq, int64_t t) const; double chartSpan() const;
    float value (const char* id) const { return proc.state.getRawParameterValue (id)->load(); }
    bool on (const char* id) const { return value (id) > 0.5f; }
    void set (const char* id, float x) { auto* p = proc.state.getParameter (id); p->beginChangeGesture(); p->setValueNotifyingHost (p->convertTo0to1 (x)); p->endChangeGesture(); }
    bool shots() const { return ! on ("on"); }
    bool isAuto (int i) const { return i == 1 ? shots() && on ("cutAuto") : i == 2 && on ("splitAuto"); } // knobs that set themselves
    void takeOver (int i) { if (isAuto (i)) { set (i == 1 ? "cut" : "split", i == 1 ? v.cut : v.split); set (i == 1 ? "cutAuto" : "splitAuto", 0); } }
    bool lev() const { return proc.levelsBass(); } // on the bass, evening its notes
    bool tap() const { return value ("on") > 1.5f; }
    double waveFrom = 0, waveSpan = 16, panFrom = 0; bool dragging = false; struct { float bass = -99, layer = -99, dry = -99, sum = -99, peak = -99; } lufs; int lufsWait = 0; float ceiling = -3;
    juce::Font font (float h, bool bold = false, float squeeze = 1.0f) const;

    juce::SharedResourcePointer<Updater> updater; juce::String updateText() const;
    LayerAlignProcessor& proc; juce::Image base, keysOn; std::vector<juce::Point<float>> body; double sway = 0; float hit = 0, swingBass = 0, swingLayer = 0; int stringNow = 1;
    Hit down = none; float shown = 0, dragY = 0, dragV = 0, dragX = 0; int64_t picked = -1; bool moving = false; juce::String sig;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LayerAlignEditor)
};

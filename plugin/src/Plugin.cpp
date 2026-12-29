#include "Plugin.h"
#include "Editor.h"

static juce::AudioProcessorValueTreeState::ParameterLayout makeLayout()
{
    using namespace juce; AudioProcessorValueTreeState::ParameterLayout l;
    auto num = [&] (const char* id, const char* name, float lo, float hi, float step, float def, const char* unit)
    { l.add (std::make_unique<AudioParameterFloat> (ParameterID { id, 1 }, name, NormalisableRange<float> (lo, hi, step), def, AudioParameterFloatAttributes().withLabel (unit))); };
    l.add (std::make_unique<AudioParameterBool> (ParameterID { "auto", 1 }, "Auto phase", true));
    l.add (std::make_unique<AudioParameterBool> (ParameterID { "bypass", 1 }, "Bypass", false));
    num ("angle", "Phase angle", -180, 180, 0.1f, 0, "deg");
    num ("glue", "Glue", 0, 100, 1, 50, "%"); num ("shape", "Shape", 0, 100, 1, 100, "%");
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { "shapeMode", 1 }, "Shape mode", StringArray { "Off", "Follow", "Swell" }, 0));
    num ("cut", "Low cut", 0, 250, 1, 120, "Hz"); l.add (std::make_unique<AudioParameterBool> (ParameterID { "cutAuto", 1 }, "Low cut auto", true)); l.add (std::make_unique<AudioParameterBool> (ParameterID { "splitAuto", 1 }, "Split auto", true)); l.add (std::make_unique<AudioParameterBool> (ParameterID { "follow", 1 }, "Layer follows bass", false)); l.add (std::make_unique<AudioParameterChoice> (ParameterID { "tune", 1 }, "Tune layer to bass", StringArray { "Off", "Fine", "Note" }, 0)); l.add (std::make_unique<AudioParameterBool> (ParameterID { "even", 1 }, "Even hits", true)); num ("level", "Level", -12, 12, 0.5f, 0, "dB"); num ("split", "Split", 80, 500, 1, 300, "Hz"); num ("window", "Window", 30, 150, 1, 80, "ms"); num ("glide", "Glide", 2, 30, 0.5f, 10, "ms"); num ("hold", "Hold below", 0, 3, 0.1f, 0.3f, "dB");
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { "mode", 1 }, "Mode", StringArray { "Mix", "Live" }, 0, AudioParameterChoiceAttributes().withAutomatable (false)));
    l.add (std::make_unique<AudioParameterChoice> (ParameterID { "on", 1 }, "Plugin is on", StringArray { "Layer", "Bass", "Kick tap" }, 0, AudioParameterChoiceAttributes().withAutomatable (false)));
    return l;
}

LayerAlignProcessor::LayerAlignProcessor()
    : AudioProcessor (BusesProperties().withInput ("Input", juce::AudioChannelSet::stereo()).withInput ("Sidechain", juce::AudioChannelSet::stereo()).withOutput ("Output", juce::AudioChannelSet::stereo())),
      state (*this, nullptr, "LayerAlign", makeLayout())
{
    auto p = [this] (const char* id) { return state.getRawParameterValue (id); };
    pAuto = p ("auto"); pBypass = p ("bypass"); pSwell = p ("shapeMode"); pLive = p ("mode"); pAngle = p ("angle"); pGlue = p ("glue"); pShape = p ("shape");
    pOn = p ("on"); pCut = p ("cut"); pCutAuto = p ("cutAuto"); pSplitAuto = p ("splitAuto"); pFollow = p ("follow"); pTune = p ("tune"); pLevel = p ("level"); pEven = p ("even"); pSplit = p ("split"); pWindow = p ("window"); pGlide = p ("glide"); pHold = p ("hold");
    state.addParameterListener ("mode", this); state.addParameterListener ("on", this); state.addParameterListener ("tune", this);
}
LayerAlignProcessor::~LayerAlignProcessor() { state.removeParameterListener ("mode", this); state.removeParameterListener ("on", this); state.removeParameterListener ("tune", this); cancelPendingUpdate(); hub->retire (this); }

bool LayerAlignProcessor::isBusesLayoutSupported (const BusesLayout& b) const
{
    const auto in = b.getMainInputChannelSet(), sc = b.getChannelSet (true, 1); const auto mono = juce::AudioChannelSet::mono(), stereo = juce::AudioChannelSet::stereo();
    return in == b.getMainOutputChannelSet() && (in == mono || in == stereo) && (sc.isDisabled() || sc == mono || sc == stereo);
}

void LayerAlignProcessor::prepareToPlay (double sr, int block)
{
    const juce::ScopedLock l (rebuildLock);
    rate = sr; builtTap = isKickTap(); builtLive = liveWanted() || builtTap; engine.prepare (sr, builtLive); evener.prepare (sr, engine.getLatency()); ceiling.prepare (sr, ! builtLive); noteSeen = 0; evenWet = levelsBass() ? 1.0f : 0.0f; builtTune = tuneWanted(); tuner.prepare (sr, builtTune); loop = std::make_shared<Loop>(); loop->prepare (sr); for (auto* q : { &bassDelay[0], &bassDelay[1], &dryDelay[0], &dryDelay[1] }) q->assign ((size_t) juce::nextPowerOfTwo (totalLatency() + 1), 0.0f); bassPos = 0; if (builtTap) hub->offer (this, loop); else hub->retire (this); side.assign ((size_t) std::max (block, 64), 0.0f); wet = *pBypass > 0.5f ? 0.0f : 1.0f; setLatencySamples (totalLatency());
}

void LayerAlignProcessor::handleAsyncUpdate()
{
    if (rate <= 0 || (builtLive == (liveWanted() || isKickTap()) && builtTap == isKickTap() && builtTune == tuneWanted())) return;
    suspendProcessing (true);
    { const juce::ScopedLock l (getCallbackLock()); prepareToPlay (rate, (int) side.size()); }
    suspendProcessing (false); setLatencySamples (totalLatency());
}

void LayerAlignProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals nd; const int n = buffer.getNumSamples(); auto main = getBusBuffer (buffer, true, 0); auto sc = getBusBuffer (buffer, true, 1); const int ch = std::min (2, main.getNumChannels());
    if (n == 0 || ch == 0) return;
    double ppq = -1, step = 0; bool playing = false;
    if (auto* ph = getPlayHead()) if (auto pos = ph->getPosition())
    {
        playing = pos->getIsPlaying(); const double t = pos->getBpm().orFallback (120.0); bpm = t; step = t / 60.0 / getSampleRate();
        if (playing) if (auto q = pos->getPpqPosition()) ppq = *q;
    }
    hostPlaying = playing; sideConnected = sc.getNumChannels() > 0; ppqNow = ppq >= 0 ? ppq - totalLatency() * step : -1;
    la::Settings s; s.autoPhase = *pAuto > 0.5f; s.shapeOn = *pSwell > 0.5f; s.swell = *pSwell > 1.5f; s.live = builtLive; s.onShots = *pOn < 0.5f;
    auto& lp = *loop; lp.setTempo (bpm);
    if (builtTap) { if (playing && lp.seek (ppq, step, n)) for (int i = 0; i < n; ++i) lp.put (main.getSample (0, i), main.getSample (ch - 1, i), 0, 0); return; } // the kick goes through untouched
    const bool rec = playing && lp.seek (ppq - totalLatency() * step, step, n); const int64_t mask = (int64_t) bassDelay[0].size() - 1; s.cutHz = *pCut; s.cutAuto = *pCutAuto > 0.5f; s.follow = *pFollow > 0.5f; s.splitAuto = *pSplitAuto > 0.5f && ! builtLive; s.levelDb = *pLevel; s.even = *pEven > 0.5f ? 0.5f : 0.0f; s.angle = juce::degreesToRadians (pAngle->load()); s.glue = *pGlue / 100; s.shape = *pShape / 100;
    s.splitHz = *pSplit; s.windowMs = *pWindow; s.glideMs = *pGlide; s.holdDb = *pHold;
    const bool even = levelsBass() && ! builtLive; if (even) { s.autoPhase = false; s.angle = 0; s.shapeOn = s.swell = false; s.glue = 0; } // the bass keeps its phase and its tone
    const float target = *pBypass > 0.5f ? 0.0f : 1.0f, ramp = (float) (1.0 / (0.010 * getSampleRate()));
    float* p[2]; float mono[64];
    for (int at = 0; at < n; at += 64)
    {
        const int m = std::min (64, n - at);
        for (int i = 0; i < m; ++i) { float x = 0; for (int c = 0; c < sc.getNumChannels(); ++c) x += sc.getSample (c, at + i); mono[i] = sc.getNumChannels() > 0 ? x / (float) sc.getNumChannels() : 0.0f; }
        for (int c = 0; c < ch; ++c) p[c] = main.getWritePointer (c, at);
        float bl[64], br[64], cl[64], cr[64], dry[2][64]; const int early = totalLatency() - ceiling.getLatency(); for (int i = 0; i < m; ++i, ++bassPos) { const int k = sc.getNumChannels(); bassDelay[0][(size_t) (bassPos & mask)] = k > 0 ? sc.getSample (0, at + i) : 0.0f; bassDelay[1][(size_t) (bassPos & mask)] = k > 0 ? sc.getSample (k - 1, at + i) : 0.0f; const auto q = (size_t) ((bassPos - totalLatency()) & mask); for (int c = 0; c < ch; ++c) { dryDelay[c][(size_t) (bassPos & mask)] = p[c][i]; dry[c][i] = dryDelay[c][q]; } bl[i] = bassDelay[0][q]; br[i] = bassDelay[1][q]; const auto w = (size_t) ((bassPos - early) & mask); cl[i] = bassDelay[0][w]; cr[i] = bassDelay[1][w]; ceiling.hear (bassDelay[0][(size_t) (bassPos & mask)], bassDelay[1][(size_t) (bassPos & mask)]); }
        if (builtTune) tuner.process (p, ch, mono, m, *pTune > 1.5f ? la::Tuner::note : *pTune > 0.5f ? la::Tuner::fine : la::Tuner::off);
        const bool hearBass = ! s.onShots && ! builtLive; if (hearBass) for (int i = 0; i < m; ++i) evener.listen (0.5f * (p[0][i] + p[ch - 1][i]));
        if (even) std::fill (mono, mono + m, 0.0f);
        { const double q = ppq + (at - tuner.getLatency()) * step; engine.process (p, ch, mono, m, s, ppq >= 0 && q >= 0 ? q : -1, step); }
        if (hearBass) for (int i = 0; i < m; ++i) { const float g = evener.gain(), to = even ? 1.0f : 0.0f; evenWet = to > evenWet ? std::min (to, evenWet + ramp) : std::max (to, evenWet - ramp); const float x = evenWet == 1.0f ? g : 1 + (g - 1) * evenWet; if (x != 1.0f) for (int c = 0; c < ch; ++c) p[c][i] *= x; }
        { const float* b[2] = { cl, cr }; ceiling.process (p, ch, b, m, s.onShots && s.even > 0 && s.levelDb < 12); } // no layer peak stands above the bass
        if (wet != 1.0f || target != 1.0f)
            for (int i = 0; i < m; ++i) { wet = target > wet ? std::min (target, wet + ramp) : std::max (target, wet - ramp); for (int c = 0; c < ch; ++c) { const float d = dry[c][i]; p[c][i] = d + (p[c][i] - d) * wet; } }
        if (even) for (; noteSeen < evener.notes.count.load(); ++noteSeen) // shown like hits in the editor
        {
            la::Evener::Note q; if (! evener.notes.read (noteSeen, q)) continue; const double D = getSampleRate() / engine.lowRate; la::Shot h; h.a = (int64_t) (q.t / D); h.b = std::max (h.a + 60, (int64_t) (q.end / D)); h.p = h.a; h.liftDb = q.gainDb; float top = 0;
            for (int64_t k = h.a; k < h.b; ++k) if (engine.mainEnv.get (k) > top) { top = engine.mainEnv.get (k); h.p = k; } h.peak = top; auto pos = [&] (int64_t k) { return ppq >= 0 ? std::max (0.0, ppq + (at + m) * step - ((double) evener.heard() - (double) k * D) * step) : -1.0; }; h.ppq = pos (h.a); h.ppqPeak = pos (h.p); h.ppqEnd = pos (h.b); engine.shots.push (h);
        }
        if (rec) for (int i = 0; i < m; ++i) lp.put (p[0][i], p[ch - 1][i], bl[i], br[i], 0.5f * (dry[0][i] + dry[ch - 1][i]));
    }
}

juce::File LayerAlignProcessor::exportLoop (bool withKick)
{
    const juce::ScopedLock l (rebuildLock); auto me = loop; auto k = withKick ? hub->get() : nullptr; const int n = me->len; if (n == 0 || ! me->any()) return {};
    juce::AudioBuffer<float> b (2, n); for (int c = 0; c < 2; ++c) for (int i = 0; i < n; ++i) b.setSample (c, i, me->ch[c][(size_t) i] + me->ch[2 + c][(size_t) i]);
    if (k != nullptr && k->len > 0) for (int c = 0; c < 2; ++c) for (int i = 0; i < n; ++i) b.addSample (c, i, k->ch[c][(size_t) ((int64_t) i * k->len / n)]);
    auto dir = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("BassLayerAlign"); dir.createDirectory(); const int bar = me->bar;
    auto f = dir.getNonexistentChildFile ((withKick ? "Kick + Bass + Layer " : "Bass + Layer ") + juce::String (bar) + "-" + juce::String (bar + 3) + " " + juce::Time::getCurrentTime().formatted ("%H%M%S"), ".wav");
    std::unique_ptr<juce::OutputStream> o = f.createOutputStream(); if (o == nullptr) return {};
    const auto w = juce::WavAudioFormat().createWriterFor (o, juce::AudioFormatWriterOptions().withSampleRate (me->rate).withNumChannels (2).withBitsPerSample (24)); return w != nullptr && w->writeFromAudioSampleBuffer (b, 0, n) ? f : juce::File();
}

void LayerAlignProcessor::getStateInformation (juce::MemoryBlock& d) { auto t = state.copyState(); t.setProperty ("editorWidth", editorWidth, nullptr); if (evener.target() > -90) t.setProperty ("bassLevel", evener.target(), nullptr); if (auto x = t.createXml()) copyXmlToBinary (*x, d); }
void LayerAlignProcessor::setStateInformation (const void* d, int n) { if (auto x = getXmlFromBinary (d, n)) if (x->hasTagName (state.state.getType())) { auto t = juce::ValueTree::fromXml (*x); triggerAsyncUpdate(); editorWidth = juce::jlimit (624, 2080, (int) t.getProperty ("editorWidth", 1040)); evener.setTarget ((float) (double) t.getProperty ("bassLevel", -99.0)); state.replaceState (t); } }
juce::AudioProcessorEditor* LayerAlignProcessor::createEditor() { return new LayerAlignEditor (*this); }
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new LayerAlignProcessor(); }

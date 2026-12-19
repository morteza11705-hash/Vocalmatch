#include "PluginProcessor.h"
#include "PluginEditor.h"

namespace
{
bool loadAudio (const juce::File& f, int maxSeconds, juce::AudioBuffer<float>& out, double& sr, int& n)
{
    juce::AudioFormatManager fm;
    fm.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (f));
    if (r == nullptr || r->lengthInSamples <= 0) return false;
    sr = r->sampleRate;
    const juce::int64 len = std::min<juce::int64> (r->lengthInSamples, (juce::int64) (sr * maxSeconds));
    n = (int) len;
    const int nch = (int) std::min<unsigned int> (2u, r->numChannels);
    out.setSize (nch, n);
    r->read (&out, 0, n, 0, true, nch > 1);
    return true;
}
} // namespace

juce::AudioProcessorValueTreeState::ParameterLayout VocalMatchAudioProcessor::createLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout l;
    auto add = [&l] (int idx, const char* name, float lo, float hi, float def, const char* unit, float skew = 1.0f)
    {
        l.add (std::make_unique<juce::AudioParameterFloat> (juce::ParameterID { kParamIds[idx], 1 }, name,
                                                            juce::NormalisableRange<float> (lo, hi, 0.0f, skew), def,
                                                            juce::AudioParameterFloatAttributes().withLabel (unit)));
    };
    add (P_EqAmt,   "EQ Match",        0.0f,   1.0f,    1.0f,   "");
    add (P_CThr,    "Comp Threshold", -60.0f,  0.0f,    0.0f,   "dB");
    add (P_CRat,    "Comp Ratio",      1.0f,   12.0f,   1.0f,   ":1", 0.6f);
    add (P_CAtk,    "Comp Attack",     0.5f,   80.0f,   8.0f,   "ms", 0.4f);
    add (P_CRel,    "Comp Release",    20.0f,  800.0f,  90.0f,  "ms", 0.4f);
    add (P_RvLvl,   "Reverb Level",   -60.0f,  0.0f,   -60.0f,  "dB");
    add (P_RvTime,  "Reverb Time",     0.2f,   6.0f,    1.2f,   "s", 0.6f);
    add (P_RvPre,   "Pre-delay",       0.0f,   150.0f,  20.0f,  "ms");
    add (P_RvDamp,  "Reverb Damping",  0.0f,   1.0f,    0.45f,  "");
    add (P_DlTime,  "Delay Time",      40.0f,  1500.0f, 300.0f, "ms", 0.5f);
    add (P_DlFb,    "Delay Feedback",  0.0f,   0.85f,   0.3f,   "");
    add (P_DlLvl,   "Delay Level",    -60.0f,  0.0f,   -60.0f,  "dB");
    add (P_Width,   "Width",           0.0f,   2.0f,    1.0f,   "");
    add (P_OutGain, "Output Gain",    -30.0f,  30.0f,   0.0f,   "dB");
    add (P_Ceiling, "Ceiling",        -12.0f,  0.0f,   -1.0f,   "dB");
    return l;
}

VocalMatchAudioProcessor::VocalMatchAudioProcessor()
    : AudioProcessor (BusesProperties().withInput ("Input", juce::AudioChannelSet::stereo(), true)
                                       .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "STATE", createLayout())
{
    for (int i = 0; i < P_Count; ++i) prm[i] = apvts.getRawParameterValue (kParamIds[i]);
    eqCurve.assign ((size_t) vm::kGrid, 0.0f);
    localCurve.assign ((size_t) vm::kGrid, 0.0f);
    chain.prepare (44100.0);
    startTimerHz (10);
}

VocalMatchAudioProcessor::~VocalMatchAudioProcessor()
{
    stopTimer();
    matchThread.stopThread (20000);
}

void VocalMatchAudioProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    chain.prepare (sampleRate);
    setLatencySamples (chain.latency());
    scratch.assign ((size_t) std::max (samplesPerBlock, 512), 0.0f);
    captureSr = sampleRate;
    capBuf.setSize (2, (int) (sampleRate * 90.0));
    capBuf.clear();
    capPos = 0;
    eqDirty = true;
    lastCurveVersion = -1;
}

bool VocalMatchAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto in = layouts.getMainInputChannelSet();
    const auto out = layouts.getMainOutputChannelSet();
    if (out != juce::AudioChannelSet::stereo() && out != juce::AudioChannelSet::mono()) return false;
    if (in != juce::AudioChannelSet::stereo() && in != juce::AudioChannelSet::mono()) return false;
    if (in == juce::AudioChannelSet::stereo() && out == juce::AudioChannelSet::mono()) return false;
    return true;
}

void VocalMatchAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;
    const int n = buffer.getNumSamples();
    const int nCh = buffer.getNumChannels();
    if (nCh < 1 || n < 1) return;

    float* L = buffer.getWritePointer (0);
    float* R = nullptr;
    if (nCh >= 2)
    {
        R = buffer.getWritePointer (1);
        if (getTotalNumInputChannels() < 2) std::copy (L, L + n, R);   // mono track -> stereo plugin
    }
    else
    {
        if ((int) scratch.size() < n) scratch.resize ((size_t) n);
        std::copy (L, L + n, scratch.data());
        R = scratch.data();
    }

    // live capture of the raw (unprocessed) input
    if (capturing.load())
    {
        const int pos = capPos.load();
        const int take = std::min (n, capBuf.getNumSamples() - pos);
        if (take > 0)
        {
            std::copy (L, L + take, capBuf.getWritePointer (0) + pos);
            std::copy (R, R + take, capBuf.getWritePointer (1) + pos);
            capPos.store (pos + take);
        }
    }

    if (curveVersion.load() != lastCurveVersion)
    {
        const juce::SpinLock::ScopedTryLockType tl (curveLock);
        if (tl.isLocked())
        {
            localCurve = eqCurve;
            lastCurveVersion = curveVersion.load();
            eqDirty = true;
        }
    }

    vm::Params p;
    p.eqAmount = prm[P_EqAmt]->load();
    p.cThr     = prm[P_CThr]->load();
    p.cRatio   = prm[P_CRat]->load();
    p.cAtk     = prm[P_CAtk]->load();
    p.cRel     = prm[P_CRel]->load();
    p.rvLevel  = prm[P_RvLvl]->load();
    p.rvTime   = prm[P_RvTime]->load();
    p.rvPre    = prm[P_RvPre]->load();
    p.rvDamp   = prm[P_RvDamp]->load();
    p.dlTime   = prm[P_DlTime]->load();
    p.dlFb     = prm[P_DlFb]->load();
    p.dlLevel  = prm[P_DlLvl]->load();
    p.width    = prm[P_Width]->load();
    p.outGain  = prm[P_OutGain]->load();
    p.ceiling  = prm[P_Ceiling]->load();

    if (p.eqAmount != lastEqAmt) eqDirty = true;
    if (eqDirty)
    {
        chain.setEq (localCurve, p.eqAmount, getSampleRate());
        lastEqAmt = p.eqAmount;
        eqDirty = false;
    }

    chain.process (L, R, n, p);
}

juce::AudioProcessorEditor* VocalMatchAudioProcessor::createEditor() { return new VocalMatchEditor (*this); }

// ------------------------------------------------------------------ state
void VocalMatchAudioProcessor::getStateInformation (juce::MemoryBlock& dest)
{
    auto state = apvts.copyState();
    juce::String s;
    {
        const juce::SpinLock::ScopedLockType sl (curveLock);
        for (float v : eqCurve) s << juce::String (v, 2) << ",";
    }
    state.setProperty ("eqCurve", s, nullptr);
    if (auto xml = state.createXml()) copyXmlToBinary (*xml, dest);
}

void VocalMatchAudioProcessor::setStateInformation (const void* data, int size)
{
    if (auto xml = getXmlFromBinary (data, size))
    {
        if (! xml->hasTagName (apvts.state.getType())) return;
        auto vt = juce::ValueTree::fromXml (*xml);
        const juce::String s = vt.getProperty ("eqCurve").toString();
        apvts.replaceState (vt);
        const auto tokens = juce::StringArray::fromTokens (s, ",", "");
        std::vector<float> c;
        for (const auto& t : tokens) if (t.isNotEmpty()) c.push_back (t.getFloatValue());
        if ((int) c.size() == vm::kGrid) setEqCurve (c);
    }
}

void VocalMatchAudioProcessor::setEqCurve (const std::vector<float>& c)
{
    {
        const juce::SpinLock::ScopedLockType sl (curveLock);
        eqCurve = c;
    }
    ++curveVersion;
}

void VocalMatchAudioProcessor::setParam (int index, float value)
{
    if (auto* p = apvts.getParameter (kParamIds[index]))
        p->setValueNotifyingHost (p->convertTo0to1 (value));
}

void VocalMatchAudioProcessor::setStatus (const juce::String& s)
{
    const juce::ScopedLock sl (statusLock);
    statusText = s;
}

// ------------------------------------------------------------------ matching
void VocalMatchAudioProcessor::setCapture (bool on)
{
    if (on)
    {
        capPos = 0;
        rawMode = 2;
        capturing = true;
        setStatus ("Recording the raw vocal from playback - press play in Cubase (20+ seconds is ideal).");
    }
    else
    {
        capturing = false;
    }
}

void VocalMatchAudioProcessor::startMatch()
{
    if (matchThread.isThreadRunning()) return;
    if (! refFile.existsAsFile()) { setStatus ("Choose the reference vocal first."); return; }
    const int mode = rawMode.load();
    if (mode == 0) { setStatus ("Choose a raw vocal file, or press 'Record raw from playback' and play it."); return; }
    if (mode == 1 && ! rawFile.existsAsFile()) { setStatus ("Raw vocal file not found."); return; }
    if (mode == 2 && capPos.load() < (int) (captureSr * 3.0)) { setStatus ("Play at least 3 seconds of the raw vocal while recording."); return; }

    capturing = false;
    jobRef = refFile;
    jobRaw = rawFile;
    jobMode = mode;
    if (mode == 2)
    {
        const int n = capPos.load();
        jobCap.setSize (2, n);
        jobCap.copyFrom (0, 0, capBuf, 0, 0, n);
        jobCap.copyFrom (1, 0, capBuf, 1, 0, n);
        jobCapSr = captureSr;
    }
    setStatus ("Starting...");
    matchThread.startThread();
}

void VocalMatchAudioProcessor::doMatch (juce::Thread& th)
{
    setStatus ("Loading files...");
    juce::AudioBuffer<float> ref, raw;
    double refSr = 0.0, rawSr = 0.0;
    int refN = 0, rawN = 0;

    if (! loadAudio (jobRef, 150, ref, refSr, refN)) { setStatus ("Could not read the reference file."); return; }
    if (jobMode == 1)
    {
        if (! loadAudio (jobRaw, 90, raw, rawSr, rawN)) { setStatus ("Could not read the raw vocal file."); return; }
    }
    else
    {
        raw.makeCopyOf (jobCap);
        rawSr = jobCapSr;
        rawN = jobCap.getNumSamples();
    }

    auto res = vm::runMatch (ref, refN, refSr, raw, rawN, rawSr,
                             [this] (float p, const juce::String& s) { setStatus (juce::String ((int) (p * 100.0f)) + "%  " + s); },
                             [&th] { return th.threadShouldExit(); });
    if (! res.ok) { setStatus (res.message); return; }
    {
        const juce::ScopedLock sl (resLock);
        pending = res;
    }
    resultReady = true;
}

void VocalMatchAudioProcessor::timerCallback()
{
    if (resultReady.exchange (false))
    {
        vm::MatchResult r;
        {
            const juce::ScopedLock sl (resLock);
            r = pending;
        }
        applyResult (r);
    }
}

void VocalMatchAudioProcessor::applyResult (const vm::MatchResult& r)
{
    const auto& p = r.p;
    setEqCurve (r.eq);
    setParam (P_EqAmt, 1.0f);
    setParam (P_CThr, p.cThr);
    setParam (P_CRat, p.cRatio);
    setParam (P_CAtk, p.cAtk);
    setParam (P_CRel, p.cRel);
    setParam (P_RvLvl, p.rvLevel);
    setParam (P_RvTime, p.rvTime);
    setParam (P_RvPre, p.rvPre);
    setParam (P_RvDamp, p.rvDamp);
    setParam (P_DlTime, p.dlTime);
    setParam (P_DlFb, p.dlFb);
    setParam (P_DlLvl, p.dlLevel);
    setParam (P_Width, p.width);
    setParam (P_OutGain, p.outGain);
    setParam (P_Ceiling, p.ceiling);
    setStatus (r.message + "  - fine-tune with the knobs if you like.");
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new VocalMatchAudioProcessor(); }

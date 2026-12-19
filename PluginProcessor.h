#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include "Analysis.h"

enum ParamIndex { P_EqAmt = 0, P_CThr, P_CRat, P_CAtk, P_CRel, P_RvLvl, P_RvTime, P_RvPre, P_RvDamp,
                  P_DlTime, P_DlFb, P_DlLvl, P_Width, P_OutGain, P_Ceiling, P_Count };

inline const char* const kParamIds[P_Count] = { "eqAmt", "cThr", "cRat", "cAtk", "cRel", "rvLvl", "rvTime", "rvPre",
                                                "rvDamp", "dlTime", "dlFb", "dlLvl", "width", "outGain", "ceiling" };

class VocalMatchAudioProcessor : public juce::AudioProcessor, private juce::Timer
{
public:
    VocalMatchAudioProcessor();
    ~VocalMatchAudioProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "VocalMatch"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    double getTailLengthSeconds() const override { return 4.0; }
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    // ---- UI API
    void setRefFile (const juce::File& f) { refFile = f; }
    void setRawFile (const juce::File& f) { rawFile = f; setCapture (false); rawMode = 1; }
    juce::File getRefFile() const { return refFile; }
    juce::File getRawFile() const { return rawFile; }
    int getRawMode() const { return rawMode.load(); }
    void setCapture (bool on);
    bool isCapturing() const { return capturing.load(); }
    double getCapturedSeconds() const { return captureSr > 0 ? (double) capPos.load() / captureSr : 0.0; }
    void startMatch();
    bool isMatching() const { return matchThread.isThreadRunning(); }
    juce::String getStatus() const { const juce::ScopedLock sl (statusLock); return statusText; }

    juce::AudioProcessorValueTreeState apvts;

    // used by the analysis thread
    void doMatch (juce::Thread& th);

private:
    class MatchThread : public juce::Thread
    {
    public:
        explicit MatchThread (VocalMatchAudioProcessor& o) : juce::Thread ("VocalMatchAnalysis"), owner (o) {}
        void run() override { owner.doMatch (*this); }
    private:
        VocalMatchAudioProcessor& owner;
    };

    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();
    void timerCallback() override;
    void applyResult (const vm::MatchResult& r);
    void setParam (int index, float value);
    void setEqCurve (const std::vector<float>& c);
    void setStatus (const juce::String& s);

    std::atomic<float>* prm[P_Count] {};

    vm::Chain chain;
    std::vector<float> scratch;
    std::vector<float> eqCurve, localCurve;
    juce::SpinLock curveLock;
    std::atomic<int> curveVersion { 0 };
    int lastCurveVersion = -1;
    float lastEqAmt = -1.0f;
    bool eqDirty = true;

    // live capture of the raw vocal
    juce::AudioBuffer<float> capBuf;
    std::atomic<int> capPos { 0 };
    std::atomic<bool> capturing { false };
    double captureSr = 0.0;

    juce::File refFile, rawFile;
    std::atomic<int> rawMode { 0 };   // 0 none, 1 file, 2 live capture

    // job snapshot for the analysis thread
    juce::File jobRef, jobRaw;
    int jobMode = 0;
    juce::AudioBuffer<float> jobCap;
    double jobCapSr = 0.0;

    vm::MatchResult pending;
    juce::CriticalSection resLock;
    std::atomic<bool> resultReady { false };
    juce::CriticalSection statusLock;
    juce::String statusText { "Choose a reference vocal and a raw vocal, then press MATCH." };

    MatchThread matchThread { *this };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (VocalMatchAudioProcessor)
};

#pragma once
#include "PluginProcessor.h"

class VocalMatchEditor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit VocalMatchEditor (VocalMatchAudioProcessor&);
    ~VocalMatchEditor() override;
    void paint (juce::Graphics&) override;
    void resized() override;

private:
    struct Knob
    {
        juce::Slider slider { juce::Slider::RotaryHorizontalVerticalDrag, juce::Slider::TextBoxBelow };
        juce::Label label;
        std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> att;
    };

    void timerCallback() override;
    void addKnob (int paramIndex, const juce::String& name);
    void refreshLabels();
    void chooseFile (bool reference);

    VocalMatchAudioProcessor& proc;
    juce::LookAndFeel_V4 laf;
    juce::TextButton refBtn { "Choose reference vocal..." }, rawBtn { "Choose raw vocal file..." },
                     recBtn { "Record raw from playback" }, matchBtn { "MATCH" };
    juce::Label refLabel, rawLabel, statusLabel;
    std::vector<std::unique_ptr<Knob>> knobs;
    std::unique_ptr<juce::FileChooser> chooser;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (VocalMatchEditor)
};

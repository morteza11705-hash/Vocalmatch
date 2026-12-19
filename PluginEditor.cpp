#include "PluginEditor.h"

namespace { const juce::Colour kNeon (0xff19b5ff); }

VocalMatchEditor::VocalMatchEditor (VocalMatchAudioProcessor& p) : AudioProcessorEditor (&p), proc (p)
{
    laf.setColour (juce::Slider::rotarySliderFillColourId, kNeon);
    laf.setColour (juce::Slider::rotarySliderOutlineColourId, juce::Colour (0xff1c2a3a));
    laf.setColour (juce::Slider::thumbColourId, juce::Colours::white);
    laf.setColour (juce::Slider::textBoxTextColourId, juce::Colours::white);
    laf.setColour (juce::Slider::textBoxOutlineColourId, juce::Colour (0x00000000));
    laf.setColour (juce::Label::textColourId, juce::Colours::lightgrey);
    laf.setColour (juce::TextButton::buttonColourId, juce::Colour (0xff0d1722));
    laf.setColour (juce::TextButton::buttonOnColourId, kNeon);
    laf.setColour (juce::TextButton::textColourOffId, kNeon);
    laf.setColour (juce::TextButton::textColourOnId, juce::Colours::black);
    setLookAndFeel (&laf);

    for (auto* b : { &refBtn, &rawBtn, &recBtn, &matchBtn }) addAndMakeVisible (*b);
    for (auto* l : { &refLabel, &rawLabel, &statusLabel }) addAndMakeVisible (*l);
    recBtn.setClickingTogglesState (true);
    statusLabel.setJustificationType (juce::Justification::centredLeft);
    statusLabel.setColour (juce::Label::textColourId, kNeon);

    refBtn.onClick = [this] { chooseFile (true); };
    rawBtn.onClick = [this] { chooseFile (false); };
    recBtn.onClick = [this] { proc.setCapture (recBtn.getToggleState()); refreshLabels(); };
    matchBtn.onClick = [this] { proc.startMatch(); };

    addKnob (P_EqAmt, "EQ Match");
    addKnob (P_Width, "Width");
    addKnob (P_OutGain, "Output Gain");
    addKnob (P_Ceiling, "Ceiling");
    addKnob (P_CThr, "Comp Thresh");
    addKnob (P_CRat, "Comp Ratio");
    addKnob (P_CAtk, "Attack");
    addKnob (P_CRel, "Release");
    addKnob (P_RvLvl, "Reverb Level");
    addKnob (P_RvTime, "Reverb Time");
    addKnob (P_RvPre, "Pre-delay");
    addKnob (P_RvDamp, "Damping");
    addKnob (P_DlLvl, "Delay Level");
    addKnob (P_DlTime, "Delay Time");
    addKnob (P_DlFb, "Feedback");

    refreshLabels();
    setSize (640, 760);
    startTimerHz (5);
}

VocalMatchEditor::~VocalMatchEditor()
{
    stopTimer();
    setLookAndFeel (nullptr);
}

void VocalMatchEditor::addKnob (int idx, const juce::String& name)
{
    auto k = std::make_unique<Knob>();
    k->slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 90, 16);
    k->label.setText (name, juce::dontSendNotification);
    k->label.setJustificationType (juce::Justification::centred);
    k->att = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (proc.apvts, kParamIds[idx], k->slider);
    addAndMakeVisible (k->slider);
    addAndMakeVisible (k->label);
    knobs.push_back (std::move (k));
}

void VocalMatchEditor::chooseFile (bool reference)
{
    chooser = std::make_unique<juce::FileChooser> (reference ? "Select the reference vocal (finished mix)" : "Select the raw vocal",
                                                   juce::File(), "*.wav;*.aif;*.aiff;*.flac;*.mp3;*.ogg");
    juce::Component::SafePointer<VocalMatchEditor> safe (this);
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [safe, reference] (const juce::FileChooser& fc)
                          {
                              if (safe == nullptr) return;
                              const auto f = fc.getResult();
                              if (! f.existsAsFile()) return;
                              if (reference) safe->proc.setRefFile (f); else safe->proc.setRawFile (f);
                              safe->refreshLabels();
                          });
}

void VocalMatchEditor::refreshLabels()
{
    refLabel.setText (proc.getRefFile().existsAsFile() ? proc.getRefFile().getFileName() : "(none)", juce::dontSendNotification);
    const int m = proc.getRawMode();
    if (m == 1) rawLabel.setText (proc.getRawFile().getFileName(), juce::dontSendNotification);
    else if (m == 2) rawLabel.setText ("live capture: " + juce::String (proc.getCapturedSeconds(), 1) + " s", juce::dontSendNotification);
    else rawLabel.setText ("(none)", juce::dontSendNotification);
}

void VocalMatchEditor::timerCallback()
{
    statusLabel.setText (proc.getStatus(), juce::dontSendNotification);
    recBtn.setToggleState (proc.isCapturing(), juce::dontSendNotification);
    matchBtn.setEnabled (! proc.isMatching());
    refreshLabels();
}

void VocalMatchEditor::paint (juce::Graphics& g)
{
    g.fillAll (juce::Colour (0xff05070d));
    g.setColour (kNeon);
    g.setFont (28.0f);
    g.drawText ("VOCAL MATCH", 20, 8, 400, 36, juce::Justification::centredLeft);
    g.setFont (13.0f);
    g.setColour (juce::Colours::grey);
    g.drawText ("Learns a finished reference vocal and mixes your raw vocal to match it", 20, 40, 600, 18, juce::Justification::centredLeft);

    const char* groups[] = { "OUTPUT", "COMPRESSOR", "REVERB", "DELAY" };
    g.setFont (15.0f);
    g.setColour (kNeon);
    for (int r = 0; r < 4; ++r)
        g.drawText (groups[r], 20, 330 + r * 112 + 40, 110, 20, juce::Justification::centredLeft);
}

void VocalMatchEditor::resized()
{
    refBtn.setBounds (20, 70, 220, 30);
    refLabel.setBounds (250, 70, 370, 30);
    rawBtn.setBounds (20, 108, 220, 30);
    rawLabel.setBounds (250, 108, 370, 30);
    recBtn.setBounds (20, 146, 220, 30);
    matchBtn.setBounds (20, 192, 600, 50);
    statusLabel.setBounds (20, 250, 600, 60);

    for (size_t i = 0; i < knobs.size(); ++i)
    {
        const int row = (int) i / 4, col = (int) i % 4;
        const int x = 150 + col * 118, y = 330 + row * 112;
        knobs[i]->label.setBounds (x, y, 112, 16);
        knobs[i]->slider.setBounds (x, y + 16, 112, 94);
    }
}

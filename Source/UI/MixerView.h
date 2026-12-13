#pragma once

#include "PluginProcessor.h"

namespace patched
{

/** The Mixer tab: a channel strip per slot plus the master strip. */
class MixerView : public juce::Component,
                  private juce::Timer
{
public:
    explicit MixerView (PatchedProcessor&);

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void timerCallback() override;

    using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;
    using ButtonAttachment = juce::AudioProcessorValueTreeState::ButtonAttachment;

    struct Strip
    {
        juce::Slider fader { juce::Slider::LinearVertical, juce::Slider::TextBoxBelow };
        juce::Slider pan   { juce::Slider::RotaryHorizontalVerticalDrag, juce::Slider::NoTextBox };
        juce::TextButton mute { "M" }, solo { "S" };
        std::unique_ptr<SliderAttachment> faderAtt, panAtt;
        std::unique_ptr<ButtonAttachment> muteAtt, soloAtt;
        juce::Rectangle<int> area, meterArea;
        float meter = 0.0f;
    };

    PatchedProcessor& processor;
    std::vector<std::unique_ptr<Strip>> strips;

    juce::Slider masterFader { juce::Slider::LinearVertical, juce::Slider::TextBoxBelow };
    std::unique_ptr<SliderAttachment> masterAtt;
    juce::ComboBox layerMode;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> layerModeAtt;
    juce::Rectangle<int> masterArea;
};

} // namespace patched

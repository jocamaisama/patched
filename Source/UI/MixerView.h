#pragma once

#include "PluginProcessor.h"
#include "RackKnob.h"

namespace patched
{

/** The Mixer tab: a channel strip per rack plus the master strip.
    (Becomes part of the Effects page in a later build.) */
class MixerView : public juce::Component,
                  private juce::Timer,
                  private PatchedProcessor::Listener
{
public:
    explicit MixerView (PatchedProcessor&);
    ~MixerView() override;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void timerCallback() override;
    void rackListChanged() override   { rebuild(); }
    void slotChanged (int) override   { repaint(); }
    void rebuild();

    using ButtonAttachment = juce::AudioProcessorValueTreeState::ButtonAttachment;

    struct Strip
    {
        int slot = 0;
        RackKnob fader { juce::Slider::LinearVertical, juce::Slider::TextBoxBelow };
        RackKnob pan;
        juce::TextButton mute { "M" }, solo { "S" };
        std::unique_ptr<ButtonAttachment> muteAtt, soloAtt;
        juce::Rectangle<int> area, meterArea;
        float meter = 0.0f;
    };

    PatchedProcessor& processor;
    std::vector<std::unique_ptr<Strip>> strips;

    RackKnob masterFader { juce::Slider::LinearVertical, juce::Slider::TextBoxBelow };
    juce::Rectangle<int> masterArea;
};

} // namespace patched

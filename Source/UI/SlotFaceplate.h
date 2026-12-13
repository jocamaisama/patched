#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "PluginProcessor.h"

namespace patched
{

/** Window that shows a hosted plugin's own editor. */
class PluginWindow : public juce::DocumentWindow
{
public:
    PluginWindow (juce::AudioPluginInstance&, std::function<void()> onClose);
    void closeButtonPressed() override   { if (onClose) onClose(); }

private:
    std::function<void()> onClose;
};

/** One rack unit: the faceplate for a single slot. */
class SlotFaceplate : public juce::Component,
                      private juce::Timer
{
public:
    SlotFaceplate (PatchedProcessor&, int slotIndex);
    ~SlotFaceplate() override;

    void paint (juce::Graphics&) override;
    void resized() override;

    /** Called by the rack before the slot's plugin is replaced. */
    void closePluginWindow()   { pluginWindow.reset(); }
    void refresh();

    static constexpr int preferredHeight = 132;

private:
    void timerCallback() override;
    void showLoadMenu();
    void togglePluginWindow();

    struct Knob
    {
        juce::Slider slider { juce::Slider::RotaryHorizontalVerticalDrag, juce::Slider::NoTextBox };
        juce::String caption;
        std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachment;
    };

    PatchedProcessor& processor;
    const int index;

    std::vector<std::unique_ptr<Knob>> knobs;
    juce::TextButton loadButton { "Load" }, editButton { "Edit" }, clearButton { "Clear" };
    juce::TextButton muteButton { "M" }, soloButton { "S" };
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> muteAttachment, soloAttachment;

    std::unique_ptr<PluginWindow> pluginWindow;

    juce::Rectangle<float> lcdArea, ledArea;
    juce::String statusText;
    float ledLevel = 0.0f;
    juce::Colour plateColour;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SlotFaceplate)
};

} // namespace patched

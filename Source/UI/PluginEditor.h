#pragma once

#include <juce_audio_utils/juce_audio_utils.h>
#include "PluginProcessor.h"
#include "RackLookAndFeel.h"
#include "ModulationView.h"

namespace patched
{

/** PATCHED's main window: header, feature tabs, and the performance strip
    (pitch wheel, mod wheel, keyboard) along the bottom. Fully resizable. */
class PatchedEditor : public juce::AudioProcessorEditor,
                      public juce::DragAndDropContainer,
                      private juce::Timer
{
public:
    explicit PatchedEditor (PatchedProcessor&);
    ~PatchedEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void timerCallback() override;
    void saveRack();
    void loadRack();

    PatchedProcessor& processor;
    RackLookAndFeel lookAndFeel;

    juce::TabbedComponent tabs { juce::TabbedButtonBar::TabsAtTop };
    juce::TextButton saveButton { "Save rack" }, loadButton { "Load rack" };

    juce::Slider pitchWheel { juce::Slider::LinearVertical, juce::Slider::NoTextBox };
    juce::Slider modWheel   { juce::Slider::LinearVertical, juce::Slider::NoTextBox };
    juce::MidiKeyboardComponent keyboard;

    std::unique_ptr<juce::FileChooser> fileChooser;
    juce::ComboBox layerMode;
    std::vector<std::unique_ptr<LfoDragHandle>> lfoChips;
    juce::TooltipWindow tooltips { this, 600 };
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> layerModeAttachment;

    juce::Rectangle<int> headerArea, perfArea, lanesArea;
    juce::uint32 lastWheelCounter = 0;
    juce::String lanesSignature;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PatchedEditor)
};

} // namespace patched

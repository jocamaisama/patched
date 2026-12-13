#pragma once

#include <juce_audio_utils/juce_audio_utils.h>
#include "PluginProcessor.h"
#include "RackLookAndFeel.h"
#include "ModulationView.h"
#include "PluginWindows.h"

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

    PluginWindows& getPluginWindows() noexcept   { return pluginWindows; }

    bool keyPressed (const juce::KeyPress&) override;
    /** Any click in PATCHED starts a new undo step (so one drag = one undo). */
    void mouseDown (const juce::MouseEvent&) override;

private:
    PluginWindows pluginWindows;
    void timerCallback() override;
    void quickSave();
    void showPresetsTab (bool focusName);

    PatchedProcessor& processor;
    RackLookAndFeel lookAndFeel;

    juce::TabbedComponent tabs { juce::TabbedButtonBar::TabsAtTop };
    juce::TextButton saveButton { "Save" }, prevPreset { "<" }, nextPreset { ">" };
    juce::TextButton undoButton { "Undo" }, redoButton { "Redo" };
    void updateUndoButtons();
    juce::TextButton presetName;
    class PresetsView* presetsView = nullptr;
    juce::String shownPresetName;

    juce::Slider pitchWheel { juce::Slider::LinearVertical, juce::Slider::NoTextBox };
    juce::Slider modWheel   { juce::Slider::LinearVertical, juce::Slider::NoTextBox };
    juce::MidiKeyboardComponent keyboard;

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

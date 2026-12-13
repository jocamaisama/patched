#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "PluginProcessor.h"
#include "KeyRangeStrip.h"
#include "RackKnob.h"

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

/** The round X in a rack's top-right corner. */
class RemoveRackButton : public juce::Button
{
public:
    RemoveRackButton() : juce::Button ("Remove rack") { setTooltip ("Remove this rack"); }
    void paintButton (juce::Graphics&, bool over, bool down) override;
};

/** One rack unit: the faceplate for a single slot. */
class SlotFaceplate : public juce::Component,
                      public juce::SettableTooltipClient,
                      public juce::FileDragAndDropTarget,
                      private juce::Timer
{
public:
    SlotFaceplate (PatchedProcessor&, int slotIndex);
    ~SlotFaceplate() override;

    void paint (juce::Graphics&) override;
    void resized() override;

    /** Opens a file chooser and loads the chosen audio file as a sampler rack. */
    void chooseSample();

    int getSlotIndex() const noexcept   { return index; }

    /** Called by the rack before the slot's plugin is replaced. */
    void closePluginWindow()   { pluginWindow.reset(); }
    void refresh();

    static constexpr int preferredHeight = 168;

    /** Drag on the faceplate itself (not on a control) to reorder racks. */
    std::function<void (const juce::MouseEvent&)> onRackDragStart, onRackDrag, onRackDragEnd;
    void mouseDown (const juce::MouseEvent& e) override   { if (onRackDragStart) onRackDragStart (e.getEventRelativeTo (getParentComponent())); }
    void mouseDrag (const juce::MouseEvent& e) override   { if (onRackDrag) onRackDrag (e.getEventRelativeTo (getParentComponent())); }
    void mouseUp (const juce::MouseEvent& e) override     { if (onRackDragEnd) onRackDragEnd (e.getEventRelativeTo (getParentComponent())); }

private:
    void timerCallback() override;
    void showLoadMenu();
    void togglePluginWindow();
    void updateEnvelopeControls();

    bool isInterestedInFileDrag (const juce::StringArray&) override;
    void filesDropped (const juce::StringArray&, int, int) override;
    void fileDragEnter (const juce::StringArray&, int, int) override   { dropHover = true; repaint(); }
    void fileDragExit (const juce::StringArray&) override               { dropHover = false; repaint(); }
    void mouseDoubleClick (const juce::MouseEvent&) override;

    struct Knob
    {
        RackKnob slider;
        juce::String caption;
    };

    PatchedProcessor& processor;
    const int index;

    Knob gain, pan, attack, release;
    juce::TextButton loadButton { "Load" }, editButton { "Edit" }, clearButton { "Clear" };
    juce::TextButton muteButton { "M" }, soloButton { "S" }, envButton { "Env" }, learnButton { "Learn" };
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> muteAttachment, soloAttachment, envAttachment;
    RemoveRackButton removeButton;
    KeyRangeStrip keyRange;

    std::unique_ptr<PluginWindow> pluginWindow;

    juce::Rectangle<float> lcdArea, ledArea, cpuArea, envPanel;
    juce::String statusText;
    std::unique_ptr<juce::FileChooser> sampleChooser;
    bool dropHover = false, showingSampler = false;
    int samplerChange = -1;
    void loadSample (const juce::File&);
    float ledLevel = 0.0f, cpuShown = 0.0f;
    juce::Colour plateColour;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SlotFaceplate)
};

} // namespace patched

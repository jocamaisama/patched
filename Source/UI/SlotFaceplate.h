#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "PluginProcessor.h"
#include "KeyRangeStrip.h"
#include "RackKnob.h"
#include "PluginWindows.h"

namespace patched
{

/** The round X in a rack's top-right corner. */
class RemoveRackButton : public juce::Button
{
public:
    RemoveRackButton() : juce::Button ("Remove rack") { setTooltip ("Remove this rack"); }
    void paintButton (juce::Graphics&, bool over, bool down) override;
};

/** Octave shift for a rack: an LCD number with - and + buttons. Double-click resets to 0. */
class OctaveStepper : public juce::Component,
                      public juce::SettableTooltipClient
{
public:
    OctaveStepper (juce::RangedAudioParameter&, juce::UndoManager*);
    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDoubleClick (const juce::MouseEvent&) override   { attachment.setValueAsCompleteGesture (0.0f); }

private:
    void step (int delta);
    juce::RangedAudioParameter& param;
    juce::TextButton down { "-" }, up { "+" };
    int value = 0;
    juce::ParameterAttachment attachment;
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
    void closePluginWindow();
    void refresh();

    static constexpr int preferredHeight = 168;

    /** Drag on the faceplate itself (not on a control) to reorder racks. */
    std::function<void (const juce::MouseEvent&)> onRackDragStart, onRackDrag, onRackDragEnd;
    bool selected = false;
    /** Ctrl-click (Cmd on Mac) selects racks for "Remove selected". */
    std::function<void()> onToggleSelected;
    void setSelected (bool s)   { if (s != selected) { selected = s; repaint(); } }
    bool isSelected() const     { return selected; }
    void paintOverChildren (juce::Graphics& g) override
    {
        if (! selected) return;
        g.setColour (juce::Colour (0xffffb347));
        g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (2.5f), 4.0f, 3.0f);
    }
    void mouseDown (const juce::MouseEvent& e) override
    {
        if (e.mods.isCommandDown())
        {
            if (onToggleSelected) onToggleSelected();
            return;
        }
        if (onRackDragStart) onRackDragStart (e.getEventRelativeTo (getParentComponent()));
    }
    void mouseDrag (const juce::MouseEvent& e) override   { if (onRackDrag) onRackDrag (e.getEventRelativeTo (getParentComponent())); }
    void mouseUp (const juce::MouseEvent& e) override     { if (onRackDragEnd) onRackDragEnd (e.getEventRelativeTo (getParentComponent())); }

private:
    void timerCallback() override;
    void showLoadMenu();
    void showPluginWindow();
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
    std::unique_ptr<OctaveStepper> octave;
    juce::Rectangle<int> octaveCaption;
    juce::TextButton loadButton { "Load" }, editButton { "Edit" }, clearButton { "Clear" };
    juce::TextButton muteButton { "M" }, soloButton { "S" }, envButton { "Env" }, learnButton { "Learn" };
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> muteAttachment, soloAttachment, envAttachment;
    RemoveRackButton removeButton;
    KeyRangeStrip keyRange;


    juce::Rectangle<float> lcdArea, ledArea, cpuArea, envPanel;
    juce::String statusText;
    std::unique_ptr<juce::FileChooser> sampleChooser;
    bool dropHover = false, showingSampler = false, dropIsPreset = false;
    int samplerChange = -1;
    void loadSample (const juce::File&);
    float ledLevel = 0.0f, cpuShown = 0.0f;
    juce::Colour plateColour;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SlotFaceplate)
};

} // namespace patched

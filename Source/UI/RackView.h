#pragma once

#include "SlotFaceplate.h"

namespace patched
{

/** The Rack tab: rails with one faceplate per rack in display order, an
    "add rack" plate at the end, and an undo bar after a rack is removed. */
class RackView : public juce::Component,
                 private PatchedProcessor::Listener,
                 private juce::Timer
{
public:
    explicit RackView (PatchedProcessor&);
    ~RackView() override;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void slotAboutToChange (int slot) override;
    void slotChanged (int slot) override;
    void rackListChanged() override;
    void timerCallback() override;

    void rebuild();
    void layoutContent();
    void showAddMenu();
    SlotFaceplate* findFaceplate (int slot);

    struct Content : juce::Component
    {
        void paint (juce::Graphics&) override;
    };

    struct AddRackPlate : juce::Button
    {
        AddRackPlate() : juce::Button ("Add rack") {}
        void paintButton (juce::Graphics&, bool over, bool down) override;
    };

    PatchedProcessor& processor;
    juce::Viewport viewport;
    Content content;
    std::vector<std::unique_ptr<SlotFaceplate>> faceplates;
    AddRackPlate addPlate;

    juce::TextButton undoButton { "Undo" };
    juce::TextButton removeSelectedButton { "Remove selected" }, clearAllButton { "Clear all racks" };
    juce::Array<int> selection;   // slots picked with Ctrl-click
    void toggleSelected (int slot);
    void updateSelectionButtons();
    void confirmRemove (const juce::Array<int>& slots, const juce::String& what);
    juce::String undoText;
    juce::Rectangle<int> undoBar;
    int undoTicksLeft = 0;
    int removalsSeen = 0;

    // Drag to reorder
    void startRackDrag (SlotFaceplate&, const juce::MouseEvent&);
    void continueRackDrag (const juce::MouseEvent&);
    void endRackDrag (const juce::MouseEvent&);
    int dropIndexFor (int y) const;
    SlotFaceplate* dragged = nullptr;
    int dragOffsetY = 0, dropIndex = -1;
    bool dragMoved = false;
};

} // namespace patched

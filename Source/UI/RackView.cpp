#include "RackView.h"
#include "RackLookAndFeel.h"
#include "ConfirmPanel.h"

namespace patched
{

void RackView::Content::paint (juce::Graphics& g)
{
    RackLookAndFeel::drawRackRails (g, getLocalBounds().toFloat());
}

void RackView::AddRackPlate::paintButton (juce::Graphics& g, bool over, bool down)
{
    auto r = getLocalBounds().toFloat().reduced (2.0f);
    RackLookAndFeel::drawFaceplate (g, r, juce::Colour (0xff4a4c52).brighter (over ? 0.12f : 0.0f).darker (down ? 0.2f : 0.0f));

    g.setColour (RackLookAndFeel::panelText.withAlpha (over ? 1.0f : 0.75f));
    g.setFont (juce::FontOptions (18.0f, juce::Font::bold));
    g.drawText (juce::String::fromUTF8 ("+  ADD RACK"), r, juce::Justification::centred);
}

RackView::RackView (PatchedProcessor& p) : processor (p)
{
    viewport.setViewedComponent (&content, false);
    viewport.setScrollBarsShown (true, false);
    addAndMakeVisible (viewport);

    content.addAndMakeVisible (addPlate);
    addPlate.onClick = [this] { showAddMenu(); };

    removeSelectedButton.setTooltip ("Remove the racks you Ctrl-clicked (Ctrl+Z brings them back)");
    clearAllButton.setTooltip ("Remove every rack (Ctrl+Z brings them back)");
    removeSelectedButton.onClick = [this] { confirmRemove (selection, juce::String (selection.size()) + " selected rack" + (selection.size() == 1 ? "" : "s")); };
    clearAllButton.onClick = [this]
    {
        juce::Array<int> all;
        for (auto& f : faceplates) all.add (f->getSlotIndex());
        confirmRemove (all, "all " + juce::String (all.size()) + " rack" + (all.size() == 1 ? "" : "s"));
    };
    content.addChildComponent (removeSelectedButton);
    content.addChildComponent (clearAllButton);

    addChildComponent (undoButton);
    undoButton.setColour (juce::TextButton::buttonColourId, juce::Colour (0xffffb347));
    undoButton.setColour (juce::TextButton::textColourOffId, juce::Colours::black);
    undoButton.onClick = [this]
    {
        undoTicksLeft = 0;
        undoButton.setVisible (false);
        processor.undoRemove();
        resized();
    };

    processor.addRackListener (this);
    removalsSeen = processor.getRemovalCount();
    rebuild();
}

RackView::~RackView()
{
    processor.removeRackListener (this);
}

SlotFaceplate* RackView::findFaceplate (int slot)
{
    for (auto& f : faceplates)
        if (f->getSlotIndex() == slot)
            return f.get();
    return nullptr;
}

void RackView::slotAboutToChange (int slot)
{
    if (auto* f = findFaceplate (slot))
        f->closePluginWindow();
}

void RackView::slotChanged (int slot)
{
    if (auto* f = findFaceplate (slot))
        f->refresh();
}

void RackView::rackListChanged()
{
    if (processor.canUndoRemove() && processor.getRemovalCount() != removalsSeen)
    {
        removalsSeen = processor.getRemovalCount();
        undoText = "Removed rack: " + processor.getUndoRemoveName();
        undoTicksLeft = 12 * 10; // about 12 seconds
        undoButton.setVisible (true);
        startTimerHz (10);
    }

    rebuild();
}

void RackView::timerCallback()
{
    if (--undoTicksLeft <= 0)
    {
        stopTimer();
        undoButton.setVisible (false);
        resized();
    }
}

void RackView::rebuild()
{
    const auto order = processor.getRackOrder();

    // Keep faceplates that are still shown, so open plugin windows survive a reorder.
    std::vector<std::unique_ptr<SlotFaceplate>> next;
    for (auto slot : order)
    {
        auto it = std::find_if (faceplates.begin(), faceplates.end(), [slot] (auto& f) { return f != nullptr && f->getSlotIndex() == slot; });
        if (it != faceplates.end())
            next.push_back (std::move (*it));
        else
        {
            next.push_back (std::make_unique<SlotFaceplate> (processor, slot));
            auto* f = next.back().get();
            content.addAndMakeVisible (*f);
            f->onRackDragStart = [this, f] (const juce::MouseEvent& e) { startRackDrag (*f, e); };
            f->onRackDrag      = [this] (const juce::MouseEvent& e) { continueRackDrag (e); };
            f->onRackDragEnd   = [this] (const juce::MouseEvent& e) { endRackDrag (e); };
            f->onToggleSelected = [this, slot] { toggleSelected (slot); };
        }
    }

    faceplates = std::move (next); // faceplates no longer shown are deleted here
    selection.removeIf ([&order] (int s) { return ! order.contains (s); });
    for (auto& f : faceplates)
        f->setSelected (selection.contains (f->getSlotIndex()));
    updateSelectionButtons();
    addPlate.setEnabled (order.size() < RackEngine::numSlots);
    resized();
}

void RackView::showAddMenu()
{
    juce::PopupMenu menu;
    menu.addItem (1, "Plugin rack (VST3 or AU instrument)");
    menu.addItem (2, "Sampler rack (load a sample: one-shots or Smart Loop)");

    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (addPlate),
        [safe = juce::Component::SafePointer<RackView> (this)] (int result)
        {
            if (safe == nullptr || result <= 0)
                return;

            const int slot = safe->processor.addRack();
            if (slot < 0)
                return;

            if (auto* f = safe->findFaceplate (slot))
                safe->viewport.setViewPosition (0, juce::jmax (0, f->getBottom() - safe->viewport.getHeight() + 70));

            if (result == 2)
            {
                safe->processor.loadSampleIntoSlot (slot, {});
                if (auto* f = safe->findFaceplate (slot))
                    f->chooseSample();
            }
        });
}

void RackView::paint (juce::Graphics& g)
{
    g.fillAll (RackLookAndFeel::railColour);

    if (undoButton.isVisible())
    {
        RackLookAndFeel::drawLcd (g, undoBar.toFloat().reduced (4.0f), { undoText });
    }
}

void RackView::resized()
{
    auto r = getLocalBounds();

    if (undoButton.isVisible())
    {
        undoBar = r.removeFromBottom (36);
        undoButton.setBounds (undoBar.removeFromRight (90).reduced (6));
    }

    viewport.setBounds (r);
    layoutContent();
}

int RackView::dropIndexFor (int y) const
{
    const int h = SlotFaceplate::preferredHeight;
    return juce::jlimit (0, juce::jmax (0, (int) faceplates.size() - 1), (y - 4 + h / 2) / h);
}

void RackView::startRackDrag (SlotFaceplate& f, const juce::MouseEvent& e)
{
    if (faceplates.size() < 2)
        return;
    dragged = &f;
    dragOffsetY = e.getMouseDownY() - f.getY();
    dragMoved = false;
    dropIndex = -1;
}

void RackView::continueRackDrag (const juce::MouseEvent& e)
{
    if (dragged == nullptr || e.getDistanceFromDragStart() < 4)
        return;

    dragMoved = true;
    dragged->toFront (false);
    const int top = juce::jlimit (0, content.getHeight() - dragged->getHeight(), e.y - dragOffsetY);
    dropIndex = dropIndexFor (top + 0);
    layoutContent();
    dragged->setTopLeftPosition (0, top);
    viewport.autoScroll (e.x, e.y - viewport.getViewPositionY(), 30, 12);
}

void RackView::endRackDrag (const juce::MouseEvent&)
{
    auto* f = dragged;
    dragged = nullptr;

    if (f != nullptr && dragMoved && dropIndex >= 0)
    {
        const int target = dropIndex;
        dropIndex = -1;
        processor.moveRack (f->getSlotIndex(), target); // rebuild() lays everything out again
        return;
    }

    dropIndex = -1;
    if (f != nullptr && ! dragMoved && ! selection.isEmpty())
    {
        // A plain click on a rack ends the selection.
        selection.clear();
        for (auto& p : faceplates) p->setSelected (false);
        updateSelectionButtons();
    }
    layoutContent();
}

void RackView::toggleSelected (int slot)
{
    if (selection.contains (slot)) selection.removeFirstMatchingValue (slot);
    else selection.add (slot);
    if (auto* f = findFaceplate (slot))
        f->setSelected (selection.contains (slot));
    updateSelectionButtons();
}

void RackView::updateSelectionButtons()
{
    removeSelectedButton.setButtonText ("Remove selected (" + juce::String (selection.size()) + ")");
    removeSelectedButton.setVisible (! selection.isEmpty());
    clearAllButton.setVisible (! faceplates.empty());
    layoutContent();
}

void RackView::confirmRemove (const juce::Array<int>& slots, const juce::String& what)
{
    if (slots.isEmpty())
        return;

    // Pick up every plugin window first; removing then unloads one rack at a time.
    auto remove = [safe = juce::Component::SafePointer<RackView> (this), slots]
    {
        if (safe == nullptr)
            return;
        for (auto s : slots)
            if (auto* f = safe->findFaceplate (s))
                f->closePluginWindow();
        safe->selection.clear();
        safe->processor.removeRacks (slots);
    };

    auto& library = processor.getPresetLibrary();
    auto* top = getTopLevelComponent();
    if (! library.shouldConfirmDeletes() || top == nullptr)
    {
        remove();
        return;
    }
    ConfirmPanel::show (*top, "Remove " + what + "?",
                        "Their plugins are closed one at a time. Ctrl+Z brings them back.",
                        "Remove", remove, [&library] { library.setConfirmDeletes (false); });
}

void RackView::layoutContent()
{
    const int w = viewport.getMaximumVisibleWidth();
    const int h = SlotFaceplate::preferredHeight;
    int y = 4;

    // While dragging, the other racks close up and leave a gap where the dragged one would land.
    int position = 0;
    for (auto& f : faceplates)
    {
        if (f.get() == dragged && dropIndex >= 0)
            continue;
        if (dragged != nullptr && dropIndex >= 0 && position == dropIndex)
        {
            y += h;
            ++position;
        }
        f->setBounds (0, y, w, h);
        y += h;
        ++position;
    }
    if (dragged != nullptr && dropIndex >= 0)
    {
        if (position == dropIndex) y += h;
        dragged->setSize (w, h);
    }

    addPlate.setBounds (0, y + 4, w, 56);
    auto buttons = addPlate.getBounds().reduced (14, 14);
    clearAllButton.setBounds (buttons.removeFromRight (150));
    buttons.removeFromRight (8);
    removeSelectedButton.setBounds (buttons.removeFromRight (180));
    content.setSize (w, y + 64);
}

} // namespace patched

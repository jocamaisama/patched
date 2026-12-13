#include "RackView.h"
#include "RackLookAndFeel.h"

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
            content.addAndMakeVisible (*next.back());
        }
    }

    faceplates = std::move (next); // faceplates no longer shown are deleted here
    addPlate.setEnabled (order.size() < RackEngine::numSlots);
    resized();
}

void RackView::showAddMenu()
{
    juce::PopupMenu menu;
    menu.addItem (1, "Plugin rack (VST3 instrument)");
    menu.addItem (2, "Sampler rack (one-shots) - coming in a later build", false);

    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (addPlate),
        [safe = juce::Component::SafePointer<RackView> (this)] (int result)
        {
            if (safe == nullptr || result != 1)
                return;

            const int slot = safe->processor.addRack();
            if (slot >= 0)
                if (auto* f = safe->findFaceplate (slot))
                    safe->viewport.setViewPosition (0, juce::jmax (0, f->getBottom() - safe->viewport.getHeight() + 70));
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

void RackView::layoutContent()
{
    const int w = viewport.getMaximumVisibleWidth();
    const int h = SlotFaceplate::preferredHeight;
    int y = 4;

    for (auto& f : faceplates)
    {
        f->setBounds (0, y, w, h);
        y += h;
    }

    addPlate.setBounds (0, y + 4, w, 56);
    content.setSize (w, y + 64);
}

} // namespace patched

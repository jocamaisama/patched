#include "RackView.h"
#include "RackLookAndFeel.h"

namespace patched
{

void RackView::Content::paint (juce::Graphics& g)
{
    RackLookAndFeel::drawRackRails (g, getLocalBounds().toFloat());
}

RackView::RackView (PatchedProcessor& p) : processor (p)
{
    for (int i = 0; i < RackEngine::numSlots; ++i)
    {
        faceplates.push_back (std::make_unique<SlotFaceplate> (processor, i));
        content.addAndMakeVisible (*faceplates.back());
    }

    viewport.setViewedComponent (&content, false);
    viewport.setScrollBarsShown (true, false);
    addAndMakeVisible (viewport);

    processor.addRackListener (this);
}

RackView::~RackView()
{
    processor.removeRackListener (this);
}

void RackView::slotAboutToChange (int slot)
{
    faceplates[(size_t) slot]->closePluginWindow();
}

void RackView::slotChanged (int slot)
{
    faceplates[(size_t) slot]->refresh();
}

void RackView::paint (juce::Graphics& g)
{
    g.fillAll (RackLookAndFeel::railColour);
}

void RackView::resized()
{
    viewport.setBounds (getLocalBounds());

    const int w = viewport.getMaximumVisibleWidth();
    const int h = SlotFaceplate::preferredHeight;
    content.setSize (w, h * (int) faceplates.size() + 8);

    for (size_t i = 0; i < faceplates.size(); ++i)
        faceplates[i]->setBounds (0, 4 + (int) i * h, w, h);
}

} // namespace patched

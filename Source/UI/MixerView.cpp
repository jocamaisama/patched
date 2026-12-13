#include "MixerView.h"
#include "Parameters.h"
#include "RackLookAndFeel.h"

namespace patched
{

MixerView::MixerView (PatchedProcessor& p) : processor (p)
{
    masterFader.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 64, 18);
    masterFader.attach (processor.getParameters(), params::masterGain);
    addAndMakeVisible (masterFader);

    processor.addRackListener (this);
    rebuild();
    startTimerHz (24);
}

MixerView::~MixerView()
{
    processor.removeRackListener (this);
}

void MixerView::rebuild()
{
    auto& state = processor.getParameters();
    strips.clear();

    for (auto slot : processor.getRackOrder())
    {
        auto s = std::make_unique<Strip>();
        s->slot = slot;
        s->fader.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 64, 18);
        s->mute.setClickingTogglesState (true);
        s->solo.setClickingTogglesState (true);
        s->mute.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xffff5a4a));
        s->solo.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xffffd84a));

        s->fader.attach (state, params::slotId (slot, "gain"));
        s->pan.attach (state, params::slotId (slot, "pan"));
        s->muteAtt = std::make_unique<ButtonAttachment> (state, params::slotId (slot, "mute"), s->mute);
        s->soloAtt = std::make_unique<ButtonAttachment> (state, params::slotId (slot, "solo"), s->solo);

        for (juce::Component* c : { (juce::Component*) &s->fader, (juce::Component*) &s->pan,
                                    (juce::Component*) &s->mute, (juce::Component*) &s->solo })
            addAndMakeVisible (c);

        strips.push_back (std::move (s));
    }

    resized();
    repaint();
}

void MixerView::timerCallback()
{
    for (auto& sp : strips)
    {
        auto& s = *sp;
        const float level = processor.getEngine().getSlot (s.slot).getPeakLevel();
        const float shown = juce::jmax (level, s.meter * 0.9f);
        if (std::abs (shown - s.meter) > 0.005f)
        {
            s.meter = shown;
            repaint (s.meterArea);
        }
    }
}

void MixerView::paint (juce::Graphics& g)
{
    g.fillAll (RackLookAndFeel::railColour);

    for (auto& sp : strips)
    {
        auto& s = *sp;
        const auto& slot = processor.getEngine().getSlot (s.slot);
        RackLookAndFeel::drawFaceplate (g, s.area.toFloat(), RackLookAndFeel::colourForName (slot.hasPlugin() ? slot.getDisplayName() : juce::String()));
        RackLookAndFeel::drawLcd (g, s.area.reduced (10).removeFromTop (34).toFloat(),
                                  { juce::String ((int) (&sp - &strips.front()) + 1), slot.getDisplayName().substring (0, 10).toUpperCase() });

        auto m = s.meterArea.toFloat();
        const int leds = 16;
        const float ledH = m.getHeight() / (float) leds;
        const float db = juce::Decibels::gainToDecibels (s.meter, -60.0f);
        const float lit = juce::jmap (db, -60.0f, 0.0f, 0.0f, (float) leds);
        for (int l = 0; l < leds; ++l)
        {
            auto colour = l >= 14 ? juce::Colour (0xffff4a3a) : l >= 11 ? juce::Colour (0xffffd84a) : juce::Colour (0xff59ff7a);
            RackLookAndFeel::drawLed (g, juce::Rectangle<float> (m.getX(), m.getBottom() - (float) (l + 1) * ledH, m.getWidth(), ledH).reduced (1.5f),
                                      colour, (float) l < lit ? 1.0f : 0.0f);
        }
    }

    RackLookAndFeel::drawFaceplate (g, masterArea.toFloat(), juce::Colour (0xff6d6f75));
    RackLookAndFeel::drawLcd (g, masterArea.reduced (10).removeFromTop (34).toFloat(), { "MASTER", "" });
}

void MixerView::resized()
{
    auto r = getLocalBounds().reduced (8);
    const int stripW = juce::jlimit (70, 110, r.getWidth() / juce::jmax (1, (int) strips.size() + 1));

    masterArea = r.removeFromRight (stripW + 30);
    auto m = masterArea.reduced (14);
    m.removeFromTop (44);
    masterFader.setBounds (m);

    for (auto& sp : strips)
    {
        auto& s = *sp;
        s.area = r.removeFromLeft (stripW).reduced (3, 0);
        auto a = s.area.reduced (10);
        a.removeFromTop (42);
        s.pan.setBounds (a.removeFromTop (44).withSizeKeepingCentre (44, 44));
        auto buttons = a.removeFromTop (24);
        s.mute.setBounds (buttons.removeFromLeft (buttons.getWidth() / 2).reduced (2, 0));
        s.solo.setBounds (buttons.reduced (2, 0));
        a.removeFromTop (6);
        s.meterArea = a.removeFromRight (10).withTrimmedBottom (20);
        s.fader.setBounds (a);
    }
}

} // namespace patched

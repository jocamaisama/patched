#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include "RackLookAndFeel.h"

namespace patched
{

/** An "Are you sure?" panel drawn over PATCHED's window (not a separate window, so it
    can't open behind the DAW). It removes itself when answered. */
class ConfirmPanel : public juce::Component
{
public:
    /** Shows the panel over `parent`. `action` runs if confirmed; `onDontAskAgain`
        runs too if "Don't ask again" was ticked. */
    static void show (juce::Component& parent, const juce::String& title, const juce::String& message,
                      const juce::String& okText, std::function<void()> action, std::function<void()> onDontAskAgain)
    {
        auto* panel = new ConfirmPanel (title, message, okText, std::move (action), std::move (onDontAskAgain));
        parent.addAndMakeVisible (panel);
        panel->setBounds (parent.getLocalBounds());
        panel->grabKeyboardFocus();
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (juce::Colours::black.withAlpha (0.55f));
        RackLookAndFeel::drawFaceplate (g, panel.toFloat(), juce::Colour (0xff3a3d44));
        auto r = panel.reduced (24, 20);
        g.setColour (RackLookAndFeel::panelText);
        g.setFont (juce::FontOptions (17.0f, juce::Font::bold));
        g.drawText (title, r.removeFromTop (26), juce::Justification::centredLeft);
        r.removeFromTop (6);
        g.setFont (juce::FontOptions (14.0f));
        g.setColour (RackLookAndFeel::panelText.withAlpha (0.85f));
        g.drawFittedText (message, r.removeFromTop (60), juce::Justification::topLeft, 4);
    }

    void resized() override
    {
        panel = getLocalBounds().withSizeKeepingCentre (juce::jmin (getWidth() - 40, 460), 200);
        auto r = panel.reduced (24, 20);
        auto buttons = r.removeFromBottom (32);
        ok.setBounds (buttons.removeFromRight (150));
        buttons.removeFromRight (8);
        cancel.setBounds (buttons.removeFromRight (100));
        dontAsk.setBounds (buttons);
    }

    bool keyPressed (const juce::KeyPress& k) override
    {
        if (k == juce::KeyPress::escapeKey)  { cancel.triggerClick(); return true; }
        if (k == juce::KeyPress::returnKey)  { ok.triggerClick(); return true; }
        return false;
    }

    void mouseDown (const juce::MouseEvent&) override {}   // clicks outside the panel do nothing

private:
    ConfirmPanel (juce::String t, juce::String m, const juce::String& okText,
                  std::function<void()> a, std::function<void()> d)
        : title (std::move (t)), message (std::move (m)), action (std::move (a)), dontAskAgain (std::move (d))
    {
        ok.setButtonText (okText);
        ok.setColour (juce::TextButton::buttonColourId, juce::Colour (0xff8a2b22));
        dontAsk.setColour (juce::ToggleButton::textColourId, RackLookAndFeel::panelText);
        dontAsk.setColour (juce::ToggleButton::tickColourId, RackLookAndFeel::panelText);
        for (juce::Component* c : { (juce::Component*) &ok, (juce::Component*) &cancel, (juce::Component*) &dontAsk })
            addAndMakeVisible (c);
        setWantsKeyboardFocus (true);
        ok.onClick = [this] { finish (true); };
        cancel.onClick = [this] { finish (false); };
    }

    void finish (bool confirmed)
    {
        // After the click is done: removing the panel deletes the button that was clicked.
        juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<ConfirmPanel> (this), confirmed,
                                          a = action, d = dontAskAgain, ticked = dontAsk.getToggleState()]
        {
            if (safe == nullptr)
                return;
            delete safe.getComponent();
            if (! confirmed)
                return;
            if (ticked && d) d();
            if (a) a();
        });
    }

    juce::String title, message;
    std::function<void()> action, dontAskAgain;
    juce::TextButton ok, cancel { "Cancel" };
    juce::ToggleButton dontAsk { "Don't ask again" };
    juce::Rectangle<int> panel;
};

} // namespace patched

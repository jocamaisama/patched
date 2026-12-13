#include "SlotFaceplate.h"
#include "Parameters.h"
#include "RackLookAndFeel.h"

namespace patched
{

//==============================================================================
PluginWindow::PluginWindow (juce::AudioPluginInstance& plugin, std::function<void()> closeFn)
    : DocumentWindow (plugin.getName(), juce::Colours::black, DocumentWindow::closeButton),
      onClose (std::move (closeFn))
{
    setUsingNativeTitleBar (true);

    if (auto* editor = plugin.createEditorAndMakeActive())
        setContentOwned (editor, true);

    auto* editor = dynamic_cast<juce::AudioProcessorEditor*> (getContentComponent());
    setResizable (editor != nullptr && editor->isResizable(), false);
    centreWithSize (juce::jmax (200, getWidth()), juce::jmax (100, getHeight()));
    setVisible (true);
}

//==============================================================================
SlotFaceplate::SlotFaceplate (PatchedProcessor& p, int slotIndex) : processor (p), index (slotIndex)
{
    auto& state = processor.getParameters();

    const std::pair<const char*, const char*> knobDefs[] = {
        { "gain", "GAIN" }, { "pan", "PAN" },
        { "attack", "A" }, { "hold", "H" }, { "decay", "D" }, { "sustain", "S" }, { "release", "R" },
        { "keyLow", "KEY LO" }, { "keyHigh", "KEY HI" }, { "velLow", "VEL LO" }, { "velHigh", "VEL HI" }
    };

    for (auto& [id, caption] : knobDefs)
    {
        auto k = std::make_unique<Knob>();
        k->caption = caption;
        k->slider.setPopupDisplayEnabled (true, true, this);
        k->slider.setColour (juce::Slider::thumbColourId, juce::Colour (0xffffb347));
        k->attachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (
            state, params::slotId (index, id), k->slider);
        addAndMakeVisible (k->slider);
        knobs.push_back (std::move (k));
    }

    for (auto* b : { &loadButton, &editButton, &clearButton, &muteButton, &soloButton })
        addAndMakeVisible (b);

    muteButton.setClickingTogglesState (true);
    soloButton.setClickingTogglesState (true);
    muteButton.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xffff5a4a));
    soloButton.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xffffd84a));
    muteAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (state, params::slotId (index, "mute"), muteButton);
    soloAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (state, params::slotId (index, "solo"), soloButton);

    loadButton.onClick  = [this] { showLoadMenu(); };
    editButton.onClick  = [this] { togglePluginWindow(); };
    clearButton.onClick = [this] { processor.clearSlot (index); };

    refresh();
    startTimerHz (20);
}

SlotFaceplate::~SlotFaceplate()
{
    pluginWindow.reset();
}

void SlotFaceplate::refresh()
{
    const auto& slot = processor.getEngine().getSlot (index);
    plateColour = RackLookAndFeel::colourForName (slot.hasPlugin() ? slot.getDisplayName() : juce::String());
    editButton.setEnabled (slot.hasPlugin());
    clearButton.setEnabled (slot.hasPlugin() || slot.missingPluginXml != nullptr);
    repaint();
}

void SlotFaceplate::timerCallback()
{
    const float newLevel = processor.getEngine().getSlot (index).getPeakLevel();
    const float shown = juce::jmax (newLevel, ledLevel * 0.85f);

    if (std::abs (shown - ledLevel) > 0.01f)
    {
        ledLevel = shown;
        repaint (ledArea.toNearestInt().expanded (8));
    }
}

void SlotFaceplate::showLoadMenu()
{
    juce::PopupMenu menu;
    const auto instruments = processor.getHost().getInstruments();

    if (instruments.isEmpty())
        menu.addItem (-1, "No instruments found: scan in the Browser tab", false);

    std::map<juce::String, juce::PopupMenu> byVendor;
    for (int i = 0; i < instruments.size(); ++i)
        byVendor[instruments[i].manufacturerName.isEmpty() ? juce::String ("Unknown") : instruments[i].manufacturerName]
            .addItem (i + 1, instruments[i].name);

    for (auto& [vendor, sub] : byVendor)
        menu.addSubMenu (vendor, sub);

    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (loadButton),
        [safe = juce::Component::SafePointer<SlotFaceplate> (this), instruments] (int result)
        {
            if (safe == nullptr || result <= 0)
                return;

            safe->statusText = "LOADING...";
            safe->repaint();

            safe->processor.loadPluginIntoSlot (safe->index, instruments[result - 1],
                [safe] (const juce::String& error)
                {
                    if (safe != nullptr)
                    {
                        safe->statusText = error.isEmpty() ? juce::String() : "ERROR: " + error;
                        safe->refresh();
                    }
                });
        });
}

void SlotFaceplate::togglePluginWindow()
{
    if (pluginWindow != nullptr)
    {
        pluginWindow.reset();
        return;
    }

    if (auto* plugin = processor.getEngine().getSlot (index).getPlugin())
        pluginWindow = std::make_unique<PluginWindow> (*plugin, [this] { juce::MessageManager::callAsync (
            [safe = juce::Component::SafePointer<SlotFaceplate> (this)] { if (safe) safe->pluginWindow.reset(); }); });
}

//==============================================================================
static juce::String noteName (float note)
{
    return juce::MidiMessage::getMidiNoteName ((int) note, true, true, 4);
}

void SlotFaceplate::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat().reduced (2.0f, 2.0f);
    RackLookAndFeel::drawFaceplate (g, r, plateColour);

    const auto& slot = processor.getEngine().getSlot (index);
    auto& state = processor.getParameters();
    const auto value = [&] (const char* id) { return state.getRawParameterValue (params::slotId (index, id))->load(); };

    juce::StringArray lines;
    lines.add (juce::String (index + 1).paddedLeft ('0', 2) + "  " + slot.getDisplayName().toUpperCase());
    lines.add ("KEYS " + noteName (value ("keyLow")) + "-" + noteName (value ("keyHigh"))
               + "  VEL " + juce::String ((int) value ("velLow")) + "-" + juce::String ((int) value ("velHigh")));
    lines.add (statusText);
    RackLookAndFeel::drawLcd (g, lcdArea, lines);

    RackLookAndFeel::drawLed (g, ledArea, juce::Colour (0xff59ff7a), juce::jmin (1.0f, ledLevel * 4.0f));

    // Knob captions, engraved look.
    g.setFont (juce::FontOptions (10.5f, juce::Font::bold));
    for (auto& k : knobs)
    {
        auto cap = k->slider.getBounds().toFloat().withY ((float) k->slider.getBottom() - 2.0f).withHeight (14.0f);
        g.setColour (juce::Colours::black.withAlpha (0.5f));
        g.drawText (k->caption, cap.translated (0, 1), juce::Justification::centred);
        g.setColour (RackLookAndFeel::panelText);
        g.drawText (k->caption, cap, juce::Justification::centred);
    }
}

void SlotFaceplate::resized()
{
    auto r = getLocalBounds().reduced (34, 10); // leave room for the rack ears

    auto left = r.removeFromLeft (juce::jmin (300, r.getWidth() / 3));
    lcdArea = left.removeFromTop (58).toFloat();
    left.removeFromTop (8);

    auto buttons = left.removeFromTop (26);
    const int bw = (buttons.getWidth() - 4 * 4) / 5;
    for (auto* b : { &loadButton, &editButton, &clearButton, &muteButton, &soloButton })
    {
        b->setBounds (buttons.removeFromLeft (bw));
        buttons.removeFromLeft (4);
    }

    ledArea = left.removeFromTop (20).withSizeKeepingCentre (10, 10).withX (left.getX() + 2).toFloat();

    r.removeFromLeft (16);
    auto knobRow = r.withTrimmedBottom (14);
    const int knobW = juce::jmax (40, knobRow.getWidth() / (int) knobs.size());
    const int knobSize = juce::jmin (knobW, knobRow.getHeight());

    for (auto& k : knobs)
        k->slider.setBounds (knobRow.removeFromLeft (knobW).withSizeKeepingCentre (knobSize, knobSize));
}

} // namespace patched

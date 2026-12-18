#include "SlotFaceplate.h"
#include "SamplerEditor.h"
#include "Parameters.h"
#include "RackLookAndFeel.h"
#include "Hosting/PluginStateFiles.h"

namespace patched
{

//==============================================================================
//==============================================================================
void RemoveRackButton::paintButton (juce::Graphics& g, bool over, bool down)
{
    auto r = getLocalBounds().toFloat().reduced (1.0f);
    const auto base = over ? juce::Colour (0xffd9473b) : juce::Colour (0xff2a2a2d);
    g.setColour (down ? base.darker (0.3f) : base);
    g.fillEllipse (r);
    g.setColour (juce::Colours::black.withAlpha (0.8f));
    g.drawEllipse (r, 1.0f);

    const float k = r.getWidth() * 0.27f;
    const auto c = r.getCentre();
    g.setColour (RackLookAndFeel::panelText);
    g.drawLine (c.x - k, c.y - k, c.x + k, c.y + k, 1.8f);
    g.drawLine (c.x - k, c.y + k, c.x + k, c.y - k, 1.8f);
}

//==============================================================================
OctaveStepper::OctaveStepper (juce::RangedAudioParameter& p, juce::UndoManager* um)
    : param (p),
      attachment (p, [this] (float v) { value = juce::roundToInt (v); repaint(); }, um)
{
    for (auto* b : { &down, &up })
        addAndMakeVisible (b);
    down.onClick = [this] { step (-1); };
    up.onClick   = [this] { step (1); };
    setTooltip ("Shift this rack's notes up or down by octaves. Double-click the number to reset.");
    attachment.sendInitialUpdate();
}

void OctaveStepper::step (int delta)
{
    const auto range = param.getNormalisableRange();
    attachment.setValueAsCompleteGesture (juce::jlimit (range.start, range.end, (float) (value + delta)));
}

void OctaveStepper::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat();
    auto lcd = r.withTrimmedLeft ((float) down.getRight() + 2.0f).withRight ((float) up.getX() - 2.0f);
    RackLookAndFeel::drawLcd (g, lcd, {});
    g.setColour (value == 0 ? RackLookAndFeel::lcdText.withAlpha (0.6f) : RackLookAndFeel::lcdText);
    g.setFont (RackLookAndFeel::lcdFont (15.0f));
    g.drawText (value > 0 ? "+" + juce::String (value) : juce::String (value), lcd, juce::Justification::centred);
}

void OctaveStepper::resized()
{
    auto r = getLocalBounds();
    down.setBounds (r.removeFromLeft (20));
    up.setBounds (r.removeFromRight (20));
}

//==============================================================================
SlotFaceplate::SlotFaceplate (PatchedProcessor& p, int slotIndex)
    : processor (p), index (slotIndex), keyRange (p, slotIndex)
{
    auto& state = processor.getParameters();

    const std::tuple<Knob*, const char*, const char*> knobDefs[] = {
        { &gain, "gain", "GAIN" }, { &pan, "pan", "PAN" }, { &attack, "attack", "ATTACK" }, { &release, "release", "RELEASE" }
    };

    for (auto& [knob, id, caption] : knobDefs)
    {
        knob->caption = caption;
        knob->slider.attach (state, params::slotId (index, id));
        addAndMakeVisible (knob->slider);
    }

    for (auto* b : { &loadButton, &editButton, &clearButton, &muteButton, &soloButton, &envButton, &learnButton })
        addAndMakeVisible (b);

    if (auto* octaveParam = state.getParameter (params::slotId (index, "octave")))
    {
        octave = std::make_unique<OctaveStepper> (*octaveParam, nullptr);
        addAndMakeVisible (*octave);
    }

    addAndMakeVisible (removeButton);
    addAndMakeVisible (keyRange);

    muteButton.setClickingTogglesState (true);
    soloButton.setClickingTogglesState (true);
    envButton.setClickingTogglesState (true);
    muteButton.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xffff5a4a));
    soloButton.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xffffd84a));
    envButton.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xff59ff7a));
    learnButton.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xff59c8ff));

    muteAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (state, params::slotId (index, "mute"), muteButton);
    soloAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (state, params::slotId (index, "solo"), soloButton);
    envAttachment  = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (state, params::slotId (index, "envOn"), envButton);

    envButton.setTooltip ("Optional attack and release on top of the plugin's own envelope. Off by default.");
    learnButton.setTooltip ("Play the lowest key, then the highest key, to set this rack's key range.");
    clearButton.setTooltip ("Unload the plugin but keep this rack.");

    loadButton.onClick   = [this] { showLoadMenu(); };
    editButton.onClick   = [this] { showPluginWindow(); };
    clearButton.onClick  = [this] { processor.performSlotChange (index, "Clear rack", [this] { processor.clearSlot (index); }); };
    envButton.onStateChange = [this] { updateEnvelopeControls(); };
    removeButton.onClick = [this]
    {
        // The faceplate is deleted when the rack list changes, so finish via the message loop.
        juce::MessageManager::callAsync ([&proc = processor, slot = index] { proc.removeRack (slot); });
    };

    learnButton.onClick = [this]
    {
        if (keyRange.isLearning()) keyRange.cancelLearn();
        else                       keyRange.startLearn();
    };
    keyRange.onLearnStateChanged = [this] (bool on) { learnButton.setToggleState (on, juce::dontSendNotification); };

    setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
    setTooltip ("Drag the faceplate to change the display order of racks");

    refresh();
    updateEnvelopeControls();
    startTimerHz (20);
}

SlotFaceplate::~SlotFaceplate() = default;

void SlotFaceplate::updateEnvelopeControls()
{
    const bool on = envButton.getToggleState();
    attack.slider.setEnabled (on);
    release.slider.setEnabled (on);
    repaint();
}

void SlotFaceplate::refresh()
{
    const auto& slot = processor.getEngine().getSlot (index);
    plateColour = RackLookAndFeel::colourForName (slot.hasPlugin() ? slot.getDisplayName() : juce::String());
    keyRange.setAccentColour (plateColour.withSaturation (0.75f).withBrightness (0.85f));
    editButton.setEnabled (slot.hasPlugin());
    clearButton.setEnabled (slot.hasPlugin() || slot.missingPluginXml != nullptr);

    // A sampler rack has its own full AHDSR, so the rack envelope gives way to a waveform.
    showingSampler = processor.getSampler (index) != nullptr;
    for (juce::Component* c : { (juce::Component*) &envButton, (juce::Component*) &attack.slider, (juce::Component*) &release.slider })
        c->setVisible (! showingSampler);
    if (auto* envOn = processor.getParameters().getParameter (params::slotId (index, "envOn"));
        showingSampler && envOn->getValue() > 0.5f)
        envOn->setValueNotifyingHost (0.0f);
    repaint();
}

void SlotFaceplate::chooseSample()
{
    juce::File startDir;
    if (auto* s = processor.getSampler (index))
        startDir = s->getSampleFile().getParentDirectory();
    sampleChooser = std::make_unique<juce::FileChooser> ("Load a sample", startDir, "*.wav;*.aif;*.aiff;*.flac;*.ogg;*.mp3");
    sampleChooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
        [safe = juce::Component::SafePointer<SlotFaceplate> (this)] (const juce::FileChooser& fc)
        {
            if (safe != nullptr && fc.getResult().existsAsFile())
                safe->loadSample (fc.getResult());
        });
}

void SlotFaceplate::loadSample (const juce::File& f)
{
    statusText = "LOADING...";
    repaint();
    processor.loadSampleIntoSlot (index, f, [safe = juce::Component::SafePointer<SlotFaceplate> (this)] (const juce::String& error)
    {
        if (safe != nullptr)
        {
            safe->statusText = error.isEmpty() ? juce::String() : "ERROR: " + error;
            if (auto* windows = PluginWindows::forComponent (*safe))   // retitle an open editor
                if (auto* w = windows->find (safe->processor.getEngine().getSlot (safe->index).getPlugin()))
                    w->setName (safe->processor.getEngine().getSlot (safe->index).getDisplayName());
            safe->refresh();
        }
    });
}

bool SlotFaceplate::isInterestedInFileDrag (const juce::StringArray& files)
{
    if (files.size() == 0)
        return false;
    dropIsPreset = pluginstate::isStateFile (juce::File (files[0]));
    return dropIsPreset || SamplerEditor::isAudioFile (files[0]);
}

void SlotFaceplate::filesDropped (const juce::StringArray& files, int, int)
{
    dropHover = false;
    if (files.size() == 0)
        return;

    const juce::File file (files[0]);
    if (pluginstate::isStateFile (file))
    {
        juce::String message;
        const bool ok = processor.loadStateFileIntoSlot (index, file, message);
        statusText = ok ? "LOADED " + file.getFileNameWithoutExtension() : "ERROR: " + message;
        setTooltip (message);
        repaint();
        juce::Timer::callAfterDelay (ok ? 4000 : 8000, [safe = juce::Component::SafePointer<SlotFaceplate> (this), text = statusText]
        {
            if (safe != nullptr && safe->statusText == text)
            {
                safe->statusText.clear();
                safe->repaint();
            }
        });
        return;
    }
    loadSample (file);
}

void SlotFaceplate::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (showingSampler && envPanel.contains (e.position))
        showPluginWindow();
}

void SlotFaceplate::timerCallback()
{
    const auto& slot = processor.getEngine().getSlot (index);
    const float newLevel = slot.getPeakLevel();
    const float shown = juce::jmax (newLevel, ledLevel * 0.85f);

    if (std::abs (shown - ledLevel) > 0.01f)
    {
        ledLevel = shown;
        repaint (ledArea.toNearestInt().expanded (8));
    }

    if (showingSampler)
        if (auto* sampler = processor.getSampler (index); sampler != nullptr && sampler->getChangeCount() != samplerChange)
        {
            samplerChange = sampler->getChangeCount();
            refresh();
        }

    const float cpu = slot.getCpuLoad();
    if (std::abs (cpu - cpuShown) > 0.002f)
    {
        cpuShown = cpu;
        repaint (cpuArea.toNearestInt().expanded (2));
    }
}

void SlotFaceplate::showLoadMenu()
{
    juce::PopupMenu menu;
    const auto instruments = processor.getHost().getInstruments();

    constexpr int sampleItem = 100000;
    menu.addItem (sampleItem, processor.getSampler (index) != nullptr ? "Load sample..." : "Sampler: load a sample...");
    menu.addSeparator();

    if (instruments.isEmpty())
        menu.addItem (-1, "No instruments found: scan in the Plugin Scanner tab", false);

    std::map<juce::String, juce::PopupMenu> byVendor;
    for (int i = 0; i < instruments.size(); ++i)
        byVendor[instruments[i].manufacturerName.isEmpty() ? juce::String ("Unknown") : instruments[i].manufacturerName]
            .addItem (i + 1, PluginHost::menuName (instruments[i]));

    for (auto& [vendor, sub] : byVendor)
        menu.addSubMenu (vendor, sub);

    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (loadButton),
        [safe = juce::Component::SafePointer<SlotFaceplate> (this), instruments] (int result)
        {
            if (safe == nullptr || result <= 0)
                return;

            if (result == sampleItem)
            {
                safe->chooseSample();
                return;
            }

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

void SlotFaceplate::showPluginWindow()
{
    if (auto* plugin = processor.getEngine().getSlot (index).getPlugin())
        if (auto* windows = PluginWindows::forComponent (*this))
            windows->show (*plugin);
}

void SlotFaceplate::closePluginWindow()
{
    if (auto* windows = PluginWindows::forComponent (*this))
        windows->close (processor.getEngine().getSlot (index).getPlugin());
}

//==============================================================================
void SlotFaceplate::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat().reduced (2.0f, 2.0f);
    RackLookAndFeel::drawFaceplate (g, r, plateColour);

    const auto& slot = processor.getEngine().getSlot (index);

    juce::StringArray lines;
    lines.add (slot.getDisplayName().toUpperCase());
    const auto* sampler = showingSampler ? processor.getSampler (index) : nullptr;
    lines.add (statusText.isNotEmpty() ? statusText
               : sampler != nullptr ? juce::String (sampler->hasSample() ? "SAMPLER READY" : "LOAD OR DROP A SAMPLE")
               : juce::String (slot.hasPlugin() ? "READY" : "PRESS LOAD OR DROP A SAMPLE"));
    RackLookAndFeel::drawLcd (g, lcdArea, lines);

    // Grip lines on the left ear, a hint that the faceplate can be dragged.
    g.setColour (juce::Colours::black.withAlpha (0.35f));
    for (int i = -2; i <= 2; ++i)
        g.drawHorizontalLine (getHeight() / 2 + i * 4, 9.0f, 25.0f);

    RackLookAndFeel::drawLed (g, ledArea, juce::Colour (0xff59ff7a), juce::jmin (1.0f, ledLevel * 4.0f));

    // CPU meter: an LCD readout with a bar.
    {
        auto c = cpuArea;
        g.setColour (juce::Colours::black);
        g.fillRoundedRectangle (c, 2.0f);
        auto inner = c.reduced (3.0f);
        auto bar = inner.removeFromBottom (5.0f);
        const float pct = cpuShown * 100.0f;
        const auto barColour = pct > 50 ? juce::Colour (0xffff4a3a) : pct > 20 ? juce::Colour (0xffffd84a) : RackLookAndFeel::lcdText;
        g.setColour (barColour.withAlpha (0.2f));
        g.fillRect (bar);
        g.setColour (barColour);
        g.fillRect (bar.withWidth (bar.getWidth() * juce::jlimit (0.0f, 1.0f, cpuShown)));
        g.setFont (RackLookAndFeel::lcdFont (11.0f));
        g.drawText ("CPU " + juce::String (pct, pct < 10 ? 1 : 0) + "%", inner, juce::Justification::centred, false);
    }

    if (auto* sampler = showingSampler ? processor.getSampler (index) : nullptr)
    {
        // Sampler racks: a little waveform window; double-click or Edit for AHDSR and loop.
        g.setColour (juce::Colour (0xff0d1412));
        g.fillRoundedRectangle (envPanel, 4.0f);
        g.setColour (juce::Colours::black);
        g.drawRoundedRectangle (envPanel, 4.0f, 1.0f);
        auto inner = envPanel.reduced (6.0f, 4.0f);
        auto caption = inner.removeFromBottom (13.0f);
        const bool looping = sampler->mode->getIndex() == (int) SamplerInstrument::Mode::loop;
        if (sampler->hasSample())
            SampleWaveform::drawOverview (g, inner, sampler->getOverview(), juce::Colour (0xff6fe0c8),
                                          sampler->getLoopStart(), sampler->getLoopEnd(), sampler->getSampleLength(), looping);
        else
        {
            g.setColour (juce::Colour (0xff6fe0c8).withAlpha (0.6f));
            g.setFont (juce::FontOptions (12.0f));
            g.drawText ("Drop an audio file here", inner, juce::Justification::centred);
        }
        g.setColour (RackLookAndFeel::panelText.withAlpha (0.7f));
        g.setFont (juce::FontOptions (9.5f, juce::Font::bold));
        juce::String info = "ROOT " + analysis::noteName (sampler->rootNote->get()) + "  |  "
                            + sampler->mode->getCurrentChoiceName().toUpperCase();
        g.drawText (info, caption, juce::Justification::centredLeft);
        g.drawText ("DOUBLE-CLICK TO EDIT", caption, juce::Justification::centredRight);
    }
    else
    {
        // Envelope panel outline, dimmed when the envelope is off.
        g.setColour (juce::Colours::black.withAlpha (envButton.getToggleState() ? 0.35f : 0.15f));
        g.drawRoundedRectangle (envPanel, 4.0f, 1.0f);
    }

    // Knob captions, engraved look.
    g.setFont (juce::FontOptions (10.5f, juce::Font::bold));
    for (auto* k : { &gain, &pan, &attack, &release })
    {
        if (! k->slider.isVisible())
            continue;
        auto cap = k->slider.getBounds().toFloat().withY ((float) k->slider.getBottom() - 1.0f).withHeight (13.0f);
        const float alpha = k->slider.isEnabled() ? 1.0f : 0.4f;
        g.setColour (juce::Colours::black.withAlpha (0.5f * alpha));
        g.drawText (k->caption, cap.translated (0, 1), juce::Justification::centred);
        g.setColour (RackLookAndFeel::panelText.withAlpha (alpha));
        g.drawText (k->caption, cap, juce::Justification::centred);
    }

    if (octave != nullptr)
    {
        g.setColour (juce::Colours::black.withAlpha (0.5f));
        g.drawText ("OCTAVE", octaveCaption.toFloat().translated (0, 1), juce::Justification::centred);
        g.setColour (RackLookAndFeel::panelText);
        g.drawText ("OCTAVE", octaveCaption.toFloat(), juce::Justification::centred);
    }

    g.setColour (RackLookAndFeel::panelText.withAlpha (0.8f));
    g.drawText ("KEY RANGE", learnButton.getBounds().toFloat().translated (0, -14.0f).withHeight (12.0f), juce::Justification::centred);

    if (dropHover)
    {
        g.setColour (juce::Colour (0xff6fe0c8).withAlpha (0.25f));
        g.fillRoundedRectangle (r, 3.0f);
        g.setColour (juce::Colours::white);
        g.setFont (juce::FontOptions (18.0f, juce::Font::bold));
        g.drawText (dropIsPreset ? "Drop to load this preset into the plugin" : "Drop to load as a sampler rack", r, juce::Justification::centred);
    }
}

void SlotFaceplate::resized()
{
    auto all = getLocalBounds().reduced (34, 8); // room for the rack ears

    removeButton.setBounds (getWidth() - 27, 5, 20, 20);

    // Bottom: key range strip with its Learn button.
    auto bottom = all.removeFromBottom (42);
    learnButton.setBounds (bottom.removeFromLeft (64).removeFromBottom (24));
    bottom.removeFromLeft (10);
    keyRange.setBounds (bottom);
    all.removeFromBottom (6);

    auto left = all.removeFromLeft (juce::jmin (300, all.getWidth() / 3));
    lcdArea = left.removeFromTop (44).toFloat();
    left.removeFromTop (8);

    auto buttons = left.removeFromTop (26);
    const int bw = (buttons.getWidth() - 4 * 4) / 5;
    for (auto* b : { &loadButton, &editButton, &clearButton, &muteButton, &soloButton })
    {
        b->setBounds (buttons.removeFromLeft (bw));
        buttons.removeFromLeft (4);
    }
    ledArea = juce::Rectangle<float> ((float) lcdArea.getRight() + 8.0f, lcdArea.getY() + 4.0f, 10.0f, 10.0f);

    all.removeFromLeft (24);
    cpuArea = all.removeFromRight (90).withSizeKeepingCentre (90, 34).toFloat();
    all.removeFromRight (16);

    const int knobSize = juce::jmin (70, all.getHeight() - 14);
    auto place = [&] (Knob& k, juce::Rectangle<int> area) { k.slider.setBounds (area.withTrimmedBottom (14).withSizeKeepingCentre (knobSize, knobSize)); };

    place (gain, all.removeFromLeft (knobSize + 20));
    place (pan, all.removeFromLeft (knobSize + 20));
    if (octave != nullptr)
    {
        auto area = all.removeFromLeft (84).withTrimmedBottom (14).withSizeKeepingCentre (76, 26);
        octave->setBounds (area);
        octaveCaption = area.translated (0, 30).withHeight (12);
    }
    all.removeFromLeft (16);

    auto env = all.removeFromLeft (juce::jmin (all.getWidth(), 2 * (knobSize + 20) + 70));
    envPanel = env.toFloat().reduced (0.0f, 2.0f);
    auto envInner = env.reduced (8, 6);
    envButton.setBounds (envInner.removeFromLeft (54).withSizeKeepingCentre (54, 24));
    place (attack, envInner.removeFromLeft (knobSize + 16));
    place (release, envInner.removeFromLeft (knobSize + 16));
}

} // namespace patched

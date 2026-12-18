#include "PluginEditor.h"
#include "BrowserView.h"
#include "EffectsView.h"
#include "RackView.h"
#include "ModulationView.h"
#include "PresetsView.h"
#include "Parameters.h"

namespace patched
{

PatchedEditor::PatchedEditor (PatchedProcessor& p)
    : AudioProcessorEditor (p), processor (p),
      keyboard (p.getKeyboardState(), juce::MidiKeyboardComponent::horizontalKeyboard)
{
    setLookAndFeel (&lookAndFeel);
    pluginWindows.findSavedBounds = [&p] (const juce::AudioProcessor* plugin) { return p.findWindowBounds (plugin); };

    const auto tabColour = juce::Colour (0xff1f2024);
    tabs.addTab ("Rack",       tabColour, new RackView (p), true);
    tabs.addTab ("Effects",    tabColour, new EffectsView (p), true);
    tabs.addTab ("Modulation", tabColour, new ModulationView (p), true);
    presetsView = new PresetsView (p);
    tabs.addTab ("Presets",    tabColour, presetsView, true);
    tabs.addTab ("Plugin Scanner", tabColour, new BrowserView (p), true);
    tabs.setTabBarDepth (34);
    tabs.setOutline (0);
    addAndMakeVisible (tabs);

    for (int l = 0; l < ModulationEngine::numLfos; ++l)
    {
        lfoChips.push_back (std::make_unique<LfoDragHandle> (l, true));
        addAndMakeVisible (*lfoChips.back());
    }

    // Preset bar: previous / name / next / save.
    presetName.setColour (juce::TextButton::buttonColourId, RackLookAndFeel::lcdBackground);
    presetName.setColour (juce::TextButton::textColourOffId, RackLookAndFeel::lcdText);
    presetName.setTooltip ("Open the preset library");
    presetName.onClick = [this] { showPresetsTab (false); };
    prevPreset.setTooltip ("Previous preset");
    nextPreset.setTooltip ("Next preset");
    // Step through what the Presets page lists (so a folder, favourites or a search narrows it).
    prevPreset.onClick = [this] { processor.stepPreset (-1, presetsView->getVisiblePaths()); };
    nextPreset.onClick = [this] { processor.stepPreset (+1, presetsView->getVisiblePaths()); };
    saveButton.setTooltip ("Save over the loaded preset, or name a new one");
    saveButton.onClick = [this] { quickSave(); };
    for (auto* b : { &prevPreset, &presetName, &nextPreset, &saveButton, &undoButton, &redoButton })
        addAndMakeVisible (b);

    undoButton.onClick = [this] { processor.undo(); updateUndoButtons(); };
    redoButton.onClick = [this] { processor.redo(); updateUndoButtons(); };
    addMouseListener (this, true);
    setWantsKeyboardFocus (true);

    // Pitch wheel springs back to the centre when released.
    pitchWheel.setRange (-8192.0, 8191.0, 1.0);
    pitchWheel.setValue (0.0, juce::dontSendNotification);
    pitchWheel.setDoubleClickReturnValue (true, 0.0);
    pitchWheel.onValueChange = [this]
    {
        processor.addUiMidi (juce::MidiMessage::pitchWheel (1, (int) pitchWheel.getValue() + 8192));
    };
    pitchWheel.onDragEnd = [this] { pitchWheel.setValue (0.0); };

    modWheel.setRange (0.0, 127.0, 1.0);
    modWheel.onValueChange = [this]
    {
        processor.addUiMidi (juce::MidiMessage::controllerEvent (1, 1, (int) modWheel.getValue()));
    };

    for (auto* s : { &pitchWheel, &modWheel })
        addAndMakeVisible (s);

    keyboard.setKeyWidth (18.0f);
    keyboard.setAvailableRange (21, 108);
    keyboard.setLowestVisibleKey (36);
    addAndMakeVisible (keyboard);

    layerMode.addItemList ({ "All", "Random", "Sequential" }, 1);
    layerMode.setTooltip ("How notes are shared between racks: all at once, one at random, or in turn");
    layerModeAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (
        p.getParameters(), params::layerMode, layerMode);
    addAndMakeVisible (layerMode);

    startTimerHz (30);

    setResizable (true, true);
    setResizeLimits (900, 600, 2560, 1600);
    setSize (1180, 780);
}

PatchedEditor::~PatchedEditor()
{
    setLookAndFeel (nullptr);
}

void PatchedEditor::mouseDown (const juce::MouseEvent& e)
{
    // Clicks on the undo buttons themselves must not cut the history.
    if (e.eventComponent != &undoButton && e.eventComponent != &redoButton)
        processor.beginUndoStep();

    // Take the keyboard so Ctrl+Z works, unless the click went to something that types.
    // Keys PATCHED doesn't use (space etc.) still go back to the DAW.
    if (e.eventComponent != nullptr && ! e.eventComponent->getWantsKeyboardFocus())
        grabKeyboardFocus();
}

bool PatchedEditor::keyPressed (const juce::KeyPress& key)
{
    const auto mods = key.getModifiers();
    const auto code = juce::CharacterFunctions::toUpperCase ((juce::juce_wchar) key.getKeyCode());
    if (mods.isCommandDown() && code == 'Z')
    {
        mods.isShiftDown() ? processor.redo() : processor.undo();
        updateUndoButtons();
        return true;
    }
    if (mods.isCommandDown() && code == 'Y')
    {
        processor.redo();
        updateUndoButtons();
        return true;
    }
    return false;
}

void PatchedEditor::updateUndoButtons()
{
    auto& um = processor.getUndoManager();
    undoButton.setEnabled (um.canUndo());
    redoButton.setEnabled (um.canRedo());
    undoButton.setTooltip (um.canUndo() ? "Undo " + um.getUndoDescription() + " (Ctrl+Z)" : juce::String ("Nothing to undo"));
    redoButton.setTooltip (um.canRedo() ? "Redo " + um.getRedoDescription() + " (Ctrl+Shift+Z)" : juce::String ("Nothing to redo"));
}

void PatchedEditor::timerCallback()
{
    updateUndoButtons();

    const auto name = processor.getCurrentPresetName();
    if (name != shownPresetName || presetName.getButtonText().isEmpty())
    {
        shownPresetName = name;
        presetName.setButtonText (name.isEmpty() ? juce::String ("(unsaved rack)") : name);
    }

    // Follow the hardware pitch and mod wheels, unless the user is dragging the on-screen ones.
    auto& activity = processor.getMidiActivity();
    const auto counter = activity.wheelCounter.load (std::memory_order_acquire);
    if (counter != lastWheelCounter)
    {
        lastWheelCounter = counter;
        if (! pitchWheel.isMouseButtonDown())
            pitchWheel.setValue (activity.pitchWheel.load() - 8192, juce::dontSendNotification);
        if (! modWheel.isMouseButtonDown())
            modWheel.setValue (activity.modWheel.load(), juce::dontSendNotification);
    }

    // Repaint the key-range lanes over the keyboard only when a range or rack changed.
    juce::String signature;
    auto& state = processor.getParameters();
    for (auto slot : processor.getRackOrder())
        signature << slot << ':' << (int) state.getRawParameterValue (params::slotId (slot, "keyLow"))->load()
                  << '-' << (int) state.getRawParameterValue (params::slotId (slot, "keyHigh"))->load()
                  << (processor.getEngine().getSlot (slot).hasPlugin() ? "p" : "e") << ';';
    if (signature != lanesSignature)
    {
        lanesSignature = signature;
        repaint (lanesArea);
    }
}

void PatchedEditor::quickSave()
{
    const auto path = processor.getCurrentPresetPath();
    if (path.isNotEmpty() && processor.overwritePreset (path))
    {
        saveButton.setButtonText ("Saved");
        juce::Timer::callAfterDelay (1200, [safe = juce::Component::SafePointer<PatchedEditor> (this)]
        {
            if (safe != nullptr)
                safe->saveButton.setButtonText ("Save");
        });
        return;
    }
    showPresetsTab (true);
}

void PatchedEditor::showPresetsTab (bool focusName)
{
    for (int i = 0; i < tabs.getNumTabs(); ++i)
        if (tabs.getTabContentComponent (i) == presetsView)
            tabs.setCurrentTabIndex (i);
    if (focusName)
        presetsView->focusSaveName();
}

void PatchedEditor::paint (juce::Graphics& g)
{
    g.fillAll (RackLookAndFeel::railColour);

    // Header: a 1U faceplate with the logo.
    RackLookAndFeel::drawFaceplate (g, headerArea.toFloat(), juce::Colour (0xff3b3d43));
    auto logo = headerArea.reduced (40, 0);
    g.setColour (RackLookAndFeel::panelText);
    g.setFont (juce::FontOptions (26.0f, juce::Font::bold));
    g.drawText ("PATCHED", logo.removeFromLeft (150), juce::Justification::centredLeft);
    g.setColour (RackLookAndFeel::panelText.withAlpha (0.6f));
    g.setFont (juce::FontOptions (12.0f));
    if (lfoChips.empty() || lfoChips.front()->getX() > logo.getX() + 190)
        g.drawText ("VIRTUAL RACK SYSTEM", logo.removeFromLeft (180), juce::Justification::centredLeft);
    g.drawText ("LAYERS", layerMode.getBounds().translated (-62, 0).withWidth (56), juce::Justification::centredRight);

    // Performance strip behind the wheels and keys.
    RackLookAndFeel::drawFaceplate (g, perfArea.toFloat(), juce::Colour (0xff2e3035));
    g.setColour (RackLookAndFeel::panelText.withAlpha (0.7f));
    g.setFont (juce::FontOptions (10.0f, juce::Font::bold));
    // One coloured lane per rack showing its key range on the keyboard below.
    {
        const auto order = processor.getRackOrder();
        auto& state = processor.getParameters();
        const float laneH = juce::jlimit (2.0f, 5.0f, (float) lanesArea.getHeight() / (float) juce::jmax (1, order.size()));
        float y = (float) lanesArea.getY();

        g.setColour (juce::Colours::black.withAlpha (0.5f));
        g.fillRect (lanesArea);

        for (auto slot : order)
        {
            const auto& s = processor.getEngine().getSlot (slot);
            const int lo = (int) state.getRawParameterValue (params::slotId (slot, "keyLow"))->load();
            const int hi = (int) state.getRawParameterValue (params::slotId (slot, "keyHigh"))->load();
            const auto colour = RackLookAndFeel::colourForName (s.hasPlugin() ? s.getDisplayName() : juce::String())
                                    .withSaturation (0.75f).withBrightness (0.9f);

            const float x1 = (float) keyboard.getX() + keyboard.getRectangleForKey (juce::jlimit (0, 127, juce::jmin (lo, hi))).getX();
            const auto hiRect = keyboard.getRectangleForKey (juce::jlimit (0, 127, juce::jmax (lo, hi)));
            const float x2 = (float) keyboard.getX() + hiRect.getRight();

            g.setColour (colour.withAlpha (s.hasPlugin() ? 1.0f : 0.35f));
            g.fillRect (juce::Rectangle<float> (juce::jmax ((float) keyboard.getX(), x1), y, x2 - x1, laneH - 1.0f)
                            .getIntersection (lanesArea.toFloat()));
            y += laneH;
        }
    }

    g.setColour (RackLookAndFeel::panelText.withAlpha (0.7f));
    g.setFont (juce::FontOptions (10.0f, juce::Font::bold));
    g.drawText ("PITCH", pitchWheel.getBounds().withY (perfArea.getBottom() - 16).withHeight (14), juce::Justification::centred);
    g.drawText ("MOD", modWheel.getBounds().withY (perfArea.getBottom() - 16).withHeight (14), juce::Justification::centred);
}

void PatchedEditor::resized()
{
    auto r = getLocalBounds();

    headerArea = r.removeFromTop (52).reduced (4, 4);
    auto headerButtons = headerArea.reduced (40, 12);
    saveButton.setBounds (headerButtons.removeFromRight (64));
    headerButtons.removeFromRight (6);
    redoButton.setBounds (headerButtons.removeFromRight (50));
    headerButtons.removeFromRight (2);
    undoButton.setBounds (headerButtons.removeFromRight (50));
    headerButtons.removeFromRight (10);
    nextPreset.setBounds (headerButtons.removeFromRight (26));
    headerButtons.removeFromRight (2);
    presetName.setBounds (headerButtons.removeFromRight (getWidth() < 1100 ? 130 : 190));
    headerButtons.removeFromRight (2);
    prevPreset.setBounds (headerButtons.removeFromRight (26));
    headerButtons.removeFromRight (24);
    layerMode.setBounds (headerButtons.removeFromRight (130));
    headerButtons.removeFromRight (72);
    // LFO chips shrink to plain dots when the window is narrow; the logo needs ~160 px.
    const int chipWidth = juce::jlimit (24, 62, (headerButtons.getWidth() - 160) / 4 - 2);
    for (int l = (int) lfoChips.size(); --l >= 0;)
    {
        lfoChips[(size_t) l]->setBounds (headerButtons.removeFromRight (chipWidth));
        headerButtons.removeFromRight (2);
    }

    perfArea = r.removeFromBottom (juce::jlimit (110, 180, getHeight() / 5)).reduced (4, 4);
    auto perf = perfArea.reduced (36, 10);
    auto wheels = perf.removeFromLeft (90).withTrimmedBottom (14);
    pitchWheel.setBounds (wheels.removeFromLeft (45).reduced (6, 0));
    modWheel.setBounds (wheels.reduced (6, 0));
    perf.removeFromLeft (10);
    lanesArea = perf.removeFromTop (18);
    perf.removeFromTop (2);
    keyboard.setBounds (perf);
    keyboard.setKeyWidth (juce::jlimit (12.0f, 30.0f, (float) perf.getWidth() / 52.0f));

    tabs.setBounds (r);
}

} // namespace patched

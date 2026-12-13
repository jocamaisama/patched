#include "PluginEditor.h"
#include "BrowserView.h"
#include "EffectsView.h"
#include "RackView.h"
#include "ModulationView.h"
#include "Parameters.h"

namespace patched
{

namespace
{
    /** Placeholder for tabs that arrive in later phases. */
    struct ComingSoon : juce::Component
    {
        explicit ComingSoon (juce::String t) : text (std::move (t)) {}
        void paint (juce::Graphics& g) override
        {
            g.fillAll (RackLookAndFeel::railColour);
            RackLookAndFeel::drawLcd (g, getLocalBounds().withSizeKeepingCentre (420, 60).toFloat(), { text });
        }
        juce::String text;
    };
}

PatchedEditor::PatchedEditor (PatchedProcessor& p)
    : AudioProcessorEditor (p), processor (p),
      keyboard (p.getKeyboardState(), juce::MidiKeyboardComponent::horizontalKeyboard)
{
    setLookAndFeel (&lookAndFeel);

    const auto tabColour = juce::Colour (0xff1f2024);
    tabs.addTab ("Rack",       tabColour, new RackView (p), true);
    tabs.addTab ("Effects",    tabColour, new EffectsView (p), true);
    tabs.addTab ("Modulation", tabColour, new ModulationView (p), true);
    tabs.addTab ("Presets",    tabColour, new ComingSoon ("PRESET LIBRARY: COMING IN BUILD 5"), true);
    tabs.addTab ("Plugin Scanner", tabColour, new BrowserView (p), true);
    tabs.setTabBarDepth (34);
    tabs.setOutline (0);
    addAndMakeVisible (tabs);

    for (int l = 0; l < ModulationEngine::numLfos; ++l)
    {
        lfoChips.push_back (std::make_unique<LfoDragHandle> (l, true));
        addAndMakeVisible (*lfoChips.back());
    }

    addAndMakeVisible (saveButton);
    addAndMakeVisible (loadButton);
    saveButton.onClick = [this] { saveRack(); };
    loadButton.onClick = [this] { loadRack(); };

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

void PatchedEditor::timerCallback()
{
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

void PatchedEditor::saveRack()
{
    fileChooser = std::make_unique<juce::FileChooser> ("Save rack", juce::File(), "*.patched");
    fileChooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting,
        [this] (const juce::FileChooser& fc)
        {
            const auto file = fc.getResult();
            if (file != juce::File())
                processor.saveRackPreset (file.withFileExtension ("patched"));
        });
}

void PatchedEditor::loadRack()
{
    fileChooser = std::make_unique<juce::FileChooser> ("Load rack", juce::File(), "*.patched");
    fileChooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
        [this] (const juce::FileChooser& fc)
        {
            const auto file = fc.getResult();
            if (file.existsAsFile())
                processor.loadRackPreset (file);
        });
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
    loadButton.setBounds (headerButtons.removeFromRight (110));
    headerButtons.removeFromRight (8);
    saveButton.setBounds (headerButtons.removeFromRight (110));
    headerButtons.removeFromRight (24);
    layerMode.setBounds (headerButtons.removeFromRight (130));
    headerButtons.removeFromRight (72);
    for (int l = (int) lfoChips.size(); --l >= 0;)
    {
        lfoChips[(size_t) l]->setBounds (headerButtons.removeFromRight (62));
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

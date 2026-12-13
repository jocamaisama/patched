#include "PluginEditor.h"
#include "BrowserView.h"
#include "MixerView.h"
#include "RackView.h"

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
    tabs.addTab ("Mixer",      tabColour, new MixerView (p), true);
    tabs.addTab ("Modulation", tabColour, new ComingSoon ("MODULATION: PHASE 2"), true);
    tabs.addTab ("Effects",    tabColour, new ComingSoon ("INSERTS + SENDS: PHASE 2"), true);
    tabs.addTab ("Sampler",    tabColour, new ComingSoon ("NATIVE SAMPLER: PHASE 4"), true);
    tabs.addTab ("Browser",    tabColour, new BrowserView (p), true);
    tabs.setTabBarDepth (34);
    tabs.setOutline (0);
    addAndMakeVisible (tabs);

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

    setResizable (true, true);
    setResizeLimits (900, 600, 2560, 1600);
    setSize (1180, 780);
}

PatchedEditor::~PatchedEditor()
{
    setLookAndFeel (nullptr);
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

    // Performance strip behind the wheels and keys.
    RackLookAndFeel::drawFaceplate (g, perfArea.toFloat(), juce::Colour (0xff2e3035));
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

    perfArea = r.removeFromBottom (juce::jlimit (110, 180, getHeight() / 5)).reduced (4, 4);
    auto perf = perfArea.reduced (36, 10);
    auto wheels = perf.removeFromLeft (90).withTrimmedBottom (14);
    pitchWheel.setBounds (wheels.removeFromLeft (45).reduced (6, 0));
    modWheel.setBounds (wheels.reduced (6, 0));
    perf.removeFromLeft (10);
    keyboard.setBounds (perf);
    keyboard.setKeyWidth (juce::jlimit (12.0f, 30.0f, (float) perf.getWidth() / 52.0f));

    tabs.setBounds (r);
}

} // namespace patched

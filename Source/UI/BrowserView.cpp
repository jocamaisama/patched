#include "BrowserView.h"
#include "RackLookAndFeel.h"

namespace patched
{

BrowserView::BrowserView (PatchedProcessor& p) : processor (p)
{
    addAndMakeVisible (scanButton);
    addAndMakeVisible (loadButton);
    addAndMakeVisible (list);
    list.setRowHeight (24);

    scanButton.onClick = [this] { startScan(); };
    loadButton.onClick = [this] { loadSelected(); };

    processor.getHost().getKnownPlugins().addChangeListener (this);
    rebuildList();
}

BrowserView::~BrowserView()
{
    processor.getHost().getKnownPlugins().removeChangeListener (this);
}

void BrowserView::changeListenerCallback (juce::ChangeBroadcaster*)
{
    rebuildList();
}

void BrowserView::rebuildList()
{
    plugins = processor.getHost().getInstruments();
    plugins.addArray (processor.getHost().getEffects());
    list.updateContent();
    list.repaint();

    if (! processor.getHost().isScanning())
        status = juce::String (plugins.size()) + " plugins known. Instruments first.";
    repaint();
}

void BrowserView::startScan()
{
    scanButton.setEnabled (false);
    juce::Component::SafePointer<BrowserView> safe (this);

    processor.getHost().startScan (
        [safe] (const juce::String& file, float progress)
        {
            if (safe == nullptr) return;
            safe->status = "Scanning " + juce::String (juce::roundToInt (progress * 100.0f)) + "%: " + file;
            safe->repaint();
        },
        [safe] (int numFound)
        {
            if (safe == nullptr) return;
            safe->scanButton.setEnabled (true);
            safe->rebuildList();
            const auto skipped = safe->processor.getHost().getLastSkipped();
            safe->status = "Scan finished: " + juce::String (numFound) + " plugins."
                           + (skipped.isEmpty() ? juce::String()
                                                : " Skipped " + juce::String (skipped.size()) + " that crashed or hung: "
                                                      + skipped.joinIntoString (", "));
            safe->repaint();
        });
}

void BrowserView::loadSelected()
{
    const int row = list.getSelectedRow();
    if (! juce::isPositiveAndBelow (row, plugins.size()))
        return;

    for (int i = 0; i < RackEngine::numSlots; ++i)
    {
        if (! processor.getEngine().getSlot (i).hasPlugin())
        {
            status = "Loading " + plugins[row].name + " into slot " + juce::String (i + 1) + "...";
            repaint();

            juce::Component::SafePointer<BrowserView> safe (this);
            processor.loadPluginIntoSlot (i, plugins[row], [safe, i] (const juce::String& error)
            {
                if (safe == nullptr) return;
                safe->status = error.isEmpty() ? "Loaded into slot " + juce::String (i + 1) : "Error: " + error;
                safe->repaint();
            });
            return;
        }
    }

    status = "All slots are full. Clear one in the Rack tab first.";
    repaint();
}

int BrowserView::getNumRows()
{
    return plugins.size();
}

void BrowserView::paintListBoxItem (int row, juce::Graphics& g, int width, int height, bool selected)
{
    if (! juce::isPositiveAndBelow (row, plugins.size()))
        return;

    const auto& d = plugins.getReference (row);
    if (selected)
        g.fillAll (RackLookAndFeel::lcdText.withAlpha (0.2f));

    g.setFont (RackLookAndFeel::lcdFont (14.0f));
    g.setColour (RackLookAndFeel::lcdText);
    g.drawText ((d.isInstrument ? "INST  " : "FX    ") + PluginHost::menuName (d), 8, 0, width / 2, height, juce::Justification::centredLeft);
    g.setColour (RackLookAndFeel::lcdText.withAlpha (0.6f));
    g.drawText (d.manufacturerName + "  " + d.pluginFormatName + " " + d.version,
                width / 2, 0, width / 2 - 8, height, juce::Justification::centredRight);
}

void BrowserView::listBoxItemDoubleClicked (int, const juce::MouseEvent&)
{
    loadSelected();
}

void BrowserView::paint (juce::Graphics& g)
{
    g.fillAll (RackLookAndFeel::railColour);
    RackLookAndFeel::drawLcd (g, getLocalBounds().reduced (12).removeFromBottom (28).toFloat(), { status });
}

void BrowserView::resized()
{
    auto r = getLocalBounds().reduced (12);
    auto top = r.removeFromTop (30);
    scanButton.setBounds (top.removeFromLeft (160));
    top.removeFromLeft (8);
    loadButton.setBounds (top.removeFromLeft (200));
    r.removeFromTop (8);
    r.removeFromBottom (36);
    list.setBounds (r);
}

} // namespace patched

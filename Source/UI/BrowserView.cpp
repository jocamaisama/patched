#include "BrowserView.h"
#include "RackLookAndFeel.h"

namespace patched
{

//==============================================================================
/** The folders scanned: the usual ones (read only) and the user's own. */
class BrowserView::FoldersPanel : public juce::Component,
                                  private juce::ListBoxModel
{
public:
    FoldersPanel (PluginHost& h, std::function<void()> addFn) : host (h), onAdd (std::move (addFn))
    {
        addAndMakeVisible (list);
        addAndMakeVisible (addButton);
        addAndMakeVisible (removeButton);
        list.setRowHeight (22);
        list.setColour (juce::ListBox::backgroundColourId, RackLookAndFeel::lcdBackground);
        addButton.onClick = [this] { addFolder(); };
        removeButton.onClick = [this] { removeSelected(); };
        rebuild();
        setSize (560, 340);
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (RackLookAndFeel::railColour);
        g.setColour (RackLookAndFeel::panelText);
        g.setFont (juce::FontOptions (12.0f));
        g.drawFittedText ("Folders searched for plugins. Grey ones are the usual places; add your own if a plugin "
                          "lives somewhere else. Then press Scan plugins.",
                          getLocalBounds().reduced (8).removeFromTop (34), juce::Justification::topLeft, 2);
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (8);
        r.removeFromTop (38);
        auto buttons = r.removeFromBottom (28);
        addButton.setBounds (buttons.removeFromLeft (140));
        buttons.removeFromLeft (8);
        removeButton.setBounds (buttons.removeFromLeft (140));
        r.removeFromBottom (6);
        list.setBounds (r);
    }

private:
    struct Entry { juce::String path; bool custom; };

    void rebuild()
    {
        entries.clear();
        juce::StringArray seen;
        for (auto* format : host.getFormatManager().getFormats())
        {
            if (format->getName() == "AudioUnit")
                continue;   // Audio Units are found through macOS, not folders
            const auto path = host.getSearchPath (*format);
            for (int i = 0; i < path.getNumPaths(); ++i)
            {
                const auto p = path.getRawString (i);
                if (! seen.contains (p) && ! host.getCustomScanFolders().contains (p))
                {
                    seen.add (p);
                    entries.push_back ({ p + "   (" + (format->getName() == "VST" ? juce::String ("VST2") : format->getName()) + ")", false });
                }
            }
        }
        for (const auto& f : host.getCustomScanFolders())
            entries.push_back ({ f, true });

        list.updateContent();
        list.repaint();
    }

    int getNumRows() override   { return (int) entries.size(); }

    void paintListBoxItem (int row, juce::Graphics& g, int width, int height, bool selected) override
    {
        if (! juce::isPositiveAndBelow (row, (int) entries.size()))
            return;
        const auto& e = entries[(size_t) row];
        if (selected && e.custom)
            g.fillAll (RackLookAndFeel::lcdText.withAlpha (0.2f));
        g.setColour (e.custom ? RackLookAndFeel::lcdText : RackLookAndFeel::lcdText.withAlpha (0.4f));
        g.setFont (juce::FontOptions (13.0f));
        g.drawText (e.path, 8, 0, width - 16, height, juce::Justification::centredLeft, true);
    }

    void addFolder()
    {
        // The chooser belongs to the tab, not this pop-up, which closes when the dialog takes focus.
        if (onAdd) onAdd();
    }

    void removeSelected()
    {
        const int row = list.getSelectedRow();
        if (! juce::isPositiveAndBelow (row, (int) entries.size()) || ! entries[(size_t) row].custom)
            return;
        auto folders = host.getCustomScanFolders();
        folders.removeString (entries[(size_t) row].path);
        host.setCustomScanFolders (folders);
        rebuild();
    }

    PluginHost& host;
    std::function<void()> onAdd;
    std::vector<Entry> entries;
    juce::ListBox list { "folders", this };
    juce::TextButton addButton { "Add folder..." }, removeButton { "Remove folder" };
};

//==============================================================================
/** Plugins the safe scan skipped because they crashed, hung or wouldn't open. */
class BrowserView::SkippedPanel : public juce::Component,
                                  private juce::ListBoxModel
{
public:
    SkippedPanel (PluginHost& h, std::function<void()> onRetry) : host (h), retry (std::move (onRetry))
    {
        files = host.getSkippedFiles();
        addAndMakeVisible (list);
        addAndMakeVisible (retrySelected);
        addAndMakeVisible (retryAll);
        list.setRowHeight (22);
        list.setMultipleSelectionEnabled (true);
        list.setColour (juce::ListBox::backgroundColourId, RackLookAndFeel::lcdBackground);
        retrySelected.onClick = [this]
        {
            juce::StringArray chosen;
            for (int i = 0; i < list.getNumSelectedRows(); ++i)
                chosen.add (files[list.getSelectedRow (i)]);
            run (chosen);
        };
        retryAll.onClick = [this] { run (files); };
        retrySelected.setEnabled (! files.isEmpty());
        retryAll.setEnabled (! files.isEmpty());
        setSize (560, 320);
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (RackLookAndFeel::railColour);
        g.setColour (RackLookAndFeel::panelText);
        g.setFont (juce::FontOptions (12.0f));
        g.drawFittedText (files.isEmpty() ? juce::String ("Nothing has been skipped.")
                                          : "These crashed, hung or wouldn't open while being scanned, so they were skipped. "
                                            "Retry scans them again (safely, in the helper).",
                          getLocalBounds().reduced (8).removeFromTop (34), juce::Justification::topLeft, 2);
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (8);
        r.removeFromTop (38);
        auto buttons = r.removeFromBottom (28);
        retrySelected.setBounds (buttons.removeFromLeft (140));
        buttons.removeFromLeft (8);
        retryAll.setBounds (buttons.removeFromLeft (140));
        r.removeFromBottom (6);
        list.setBounds (r);
    }

private:
    void run (const juce::StringArray& chosen)
    {
        if (chosen.isEmpty())
            return;
        host.retrySkipped (chosen);
        auto cb = retry;
        if (auto* box = findParentComponentOfClass<juce::CallOutBox>())
            box->dismiss();
        if (cb) cb();
    }

    int getNumRows() override   { return files.size(); }

    void paintListBoxItem (int row, juce::Graphics& g, int width, int height, bool selected) override
    {
        if (selected)
            g.fillAll (RackLookAndFeel::lcdText.withAlpha (0.2f));
        g.setColour (RackLookAndFeel::lcdText);
        g.setFont (juce::FontOptions (13.0f));
        g.drawText (files[row], 8, 0, width - 16, height, juce::Justification::centredLeft, true);
    }

    PluginHost& host;
    std::function<void()> retry;
    juce::StringArray files;
    juce::ListBox list { "skipped", this };
    juce::TextButton retrySelected { "Retry selected" }, retryAll { "Retry all" };
};

//==============================================================================
BrowserView::BrowserView (PatchedProcessor& p)
    : processor (p), picker (p.getHost(), PluginPicker::Kind::all)
{
    picker.singleClickPicks = false;
    picker.onPick = [this] (const juce::PluginDescription& d) { loadIntoFreeSlot (d); };

    for (auto* b : { &scanButton, &loadButton, &foldersButton, &skippedButton })
        addAndMakeVisible (b);
    addAndMakeVisible (picker);

    scanButton.onClick = [this] { startScan(); };
    loadButton.onClick = [this] { loadSelected(); };
    foldersButton.onClick = [this] { showFolders(); };
    skippedButton.onClick = [this] { showSkipped(); };

    processor.getHost().getKnownPlugins().addChangeListener (this);
    updateStatus();
}

BrowserView::~BrowserView()
{
    processor.getHost().getKnownPlugins().removeChangeListener (this);
}

void BrowserView::changeListenerCallback (juce::ChangeBroadcaster*)
{
    updateStatus();
}

void BrowserView::updateStatus()
{
    const int skipped = processor.getHost().getSkippedFiles().size();
    skippedButton.setButtonText ("Skipped (" + juce::String (skipped) + ")...");

    if (! processor.getHost().isScanning())
        status = juce::String (picker.getNumPlugins()) + " plugins. Type to search; double-click to load into a free rack.";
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
        [safe] (int)
        {
            if (safe == nullptr) return;
            safe->scanButton.setEnabled (true);
            safe->picker.refresh();
            safe->updateStatus();
            const auto skipped = safe->processor.getHost().getLastSkipped();
            safe->status = "Scan finished: " + juce::String (safe->picker.getNumPlugins()) + " plugins."
                           + (skipped.isEmpty() ? juce::String()
                                                : " Skipped " + juce::String (skipped.size()) + " that crashed or hung: "
                                                      + skipped.joinIntoString (", ") + " (see Skipped).")
                           + (safe->processor.getHost().getLastScanNote().isEmpty() ? juce::String()
                                                                                    : " " + safe->processor.getHost().getLastScanNote());
            safe->repaint();
        });
}

void BrowserView::loadSelected()
{
    if (auto d = picker.getSelected())
        loadIntoFreeSlot (*d);
    else
    {
        status = "Pick a plugin in the list first.";
        repaint();
    }
}

void BrowserView::loadIntoFreeSlot (const juce::PluginDescription& desc)
{
    if (! desc.isInstrument)
    {
        status = desc.name + " is an effect: load it from an insert slot in the Effects tab.";
        repaint();
        return;
    }

    for (int i = 0; i < RackEngine::numSlots; ++i)
    {
        if (! processor.getEngine().getSlot (i).hasPlugin())
        {
            status = "Loading " + desc.name + " into rack " + juce::String (i + 1) + "...";
            repaint();

            juce::Component::SafePointer<BrowserView> safe (this);
            processor.loadPluginIntoSlot (i, desc, [safe, i] (const juce::String& error)
            {
                if (safe == nullptr) return;
                safe->status = error.isEmpty() ? "Loaded into rack " + juce::String (i + 1) : "Error: " + error;
                safe->repaint();
            });
            return;
        }
    }

    status = "All racks are full. Clear one in the Rack tab first.";
    repaint();
}

void BrowserView::showFolders()
{
    auto panel = std::make_unique<FoldersPanel> (processor.getHost(), [safe = juce::Component::SafePointer<BrowserView> (this)]
    {
        if (safe == nullptr)
            return;
        safe->chooser = std::make_unique<juce::FileChooser> ("Choose a folder with plugins in it");
        safe->chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
            [safe] (const juce::FileChooser& fc)
            {
                if (safe == nullptr || fc.getResult() == juce::File())
                    return;
                auto& host = safe->processor.getHost();
                auto folders = host.getCustomScanFolders();
                folders.addIfNotAlreadyThere (fc.getResult().getFullPathName());
                host.setCustomScanFolders (folders);
                safe->status = "Added " + fc.getResult().getFullPathName() + ". Press Scan plugins to look in it.";
                safe->repaint();
                safe->showFolders();
            });
    });
    juce::CallOutBox::launchAsynchronously (std::move (panel), foldersButton.getBounds(), this);
}

void BrowserView::showSkipped()
{
    auto panel = std::make_unique<SkippedPanel> (processor.getHost(), [safe = juce::Component::SafePointer<BrowserView> (this)]
    {
        if (safe != nullptr)
        {
            safe->updateStatus();
            safe->startScan();
        }
    });
    juce::CallOutBox::launchAsynchronously (std::move (panel), skippedButton.getBounds(), this);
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
    scanButton.setBounds (top.removeFromLeft (150));
    top.removeFromLeft (8);
    loadButton.setBounds (top.removeFromLeft (170));
    top.removeFromLeft (8);
    foldersButton.setBounds (top.removeFromLeft (140));
    top.removeFromLeft (8);
    skippedButton.setBounds (top.removeFromLeft (140));
    r.removeFromTop (4);
    r.removeFromBottom (36);
    picker.setBounds (r.expanded (6, 0));
}

} // namespace patched

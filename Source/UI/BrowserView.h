#pragma once

#include "PluginProcessor.h"
#include "PluginPicker.h"

namespace patched
{

/** The Plugin Scanner tab: scan for plugins, search the scanned list, choose
    extra scan folders, and retry plugins the safe scan skipped. */
class BrowserView : public juce::Component,
                    private juce::ChangeListener
{
public:
    explicit BrowserView (PatchedProcessor&);
    ~BrowserView() override;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void changeListenerCallback (juce::ChangeBroadcaster*) override;

    void updateStatus();
    void startScan();
    void loadSelected();
    void loadIntoFreeSlot (const juce::PluginDescription&);
    void showFolders();
    void showSkipped();

    class FoldersPanel;
    class SkippedPanel;

    PatchedProcessor& processor;
    PluginPicker picker;

    juce::TextButton scanButton { "Scan plugins" }, loadButton { "Load into free slot" },
                     foldersButton { "Scan folders..." }, skippedButton { "Skipped" };
    juce::String status;
    std::unique_ptr<juce::FileChooser> chooser;
};

} // namespace patched

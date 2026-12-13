#pragma once

#include "PluginProcessor.h"

namespace patched
{

/** The Browser tab: scan for plugins and load them into the first free slot. */
class BrowserView : public juce::Component,
                    private juce::ListBoxModel,
                    private juce::ChangeListener
{
public:
    explicit BrowserView (PatchedProcessor&);
    ~BrowserView() override;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    int getNumRows() override;
    void paintListBoxItem (int row, juce::Graphics&, int width, int height, bool selected) override;
    void listBoxItemDoubleClicked (int row, const juce::MouseEvent&) override;
    void changeListenerCallback (juce::ChangeBroadcaster*) override;

    void rebuildList();
    void startScan();
    void loadSelected();

    PatchedProcessor& processor;
    juce::Array<juce::PluginDescription> plugins;

    juce::TextButton scanButton { "Scan plugins" }, loadButton { "Load into free slot" };
    juce::ListBox list { "plugins", this };
    juce::String status;
};

} // namespace patched

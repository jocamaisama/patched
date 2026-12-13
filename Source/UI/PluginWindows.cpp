#include "PluginWindows.h"
#include "PluginEditor.h"
#include "Sampler/SamplerInstrument.h"

namespace patched
{

PluginWindow::PluginWindow (juce::AudioPluginInstance& plugin, std::function<void()> closeFn)
    : DocumentWindow (plugin.getName(), juce::Colours::black, DocumentWindow::closeButton, false),
      onClose (std::move (closeFn))
{
    setUsingNativeTitleBar (true);

    // Clicking the window must not steal the keyboard from the DAW.
    setMouseClickGrabsKeyboardFocus (false);
    setWantsKeyboardFocus (false);

    juce::AudioProcessorEditor* editor = nullptr;
    if (plugin.getActiveEditor() == nullptr)
        editor = plugin.createEditorAndMakeActive();
    else if (auto* sampler = dynamic_cast<SamplerInstrument*> (&plugin))
        editor = sampler->createEditor();      // an old editor still exists: make a fresh one rather than a blank window

    if (editor == nullptr)
        editor = new juce::GenericAudioProcessorEditor (plugin);

    setContentOwned (editor, true);
    setResizable (editor->isResizable(), false);

    // Floats above PATCHED and the host, so it can't open behind them.
    setAlwaysOnTop (true);
    addToDesktop (getDesktopWindowStyleFlags());
    centreWithSize (juce::jmax (200, getWidth()), juce::jmax (100, getHeight()));
    setVisible (true);
    toFront (false);
}

PluginWindow::~PluginWindow()
{
    clearContentComponent();   // deletes the editor first, which tells the plugin it's gone
}

int PluginWindow::getDesktopWindowStyleFlags() const
{
    return DocumentWindow::getDesktopWindowStyleFlags() | juce::ComponentPeer::windowIgnoresKeyPresses;
}

//==============================================================================
PluginWindow* PluginWindows::find (juce::AudioProcessor* p) const
{
    auto it = windows.find (p);
    return it != windows.end() ? it->second.get() : nullptr;
}

void PluginWindows::show (juce::AudioPluginInstance& plugin)
{
    if (auto* w = find (&plugin))
    {
        w->setVisible (true);
        w->setMinimised (false);
        w->toFront (false);
        return;
    }

    auto* key = static_cast<juce::AudioProcessor*> (&plugin);
    windows[key] = std::make_unique<PluginWindow> (plugin, [this, key, token = std::weak_ptr<int> (alive)]
    {
        // Close after the click has finished, from the message loop.
        juce::MessageManager::callAsync ([this, key, token]
        {
            if (! token.expired())
                close (key);
        });
    });
}

void PluginWindows::close (juce::AudioProcessor* p)
{
    if (auto it = windows.find (p); it != windows.end())
    {
        auto window = std::move (it->second);
        windows.erase (it);
        window.reset();
    }
}

PluginWindows* PluginWindows::forComponent (const juce::Component& c)
{
    if (auto* editor = c.findParentComponentOfClass<PatchedEditor>())
        return &editor->getPluginWindows();
    return nullptr;
}

} // namespace patched

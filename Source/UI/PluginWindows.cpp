#include "PluginWindows.h"
#include "PluginEditor.h"
#include "Sampler/SamplerInstrument.h"

namespace patched
{

PluginWindow::PluginWindow (juce::AudioPluginInstance& plugin, std::function<void()> closeFn,
                            std::function<juce::String*()> savedBounds)
    : DocumentWindow (plugin.getName(), juce::Colours::black, DocumentWindow::closeButton, false),
      onClose (std::move (closeFn)),
      boundsStore (std::move (savedBounds)),
      pluginName (plugin.getName())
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

    // Put it back where it was last left. A fixed-size editor keeps its own size.
    if (auto* stored = boundsStore ? boundsStore() : nullptr)
    {
        if (auto saved = decodeBounds (*stored, pluginName))
        {
            if (isResizable())
                setBounds (*saved);
            else
                setTopLeftPosition (saved->getPosition());
        }
    }
    restoring = false;
    rememberBounds();

    setVisible (true);
    toFront (false);
}

void PluginWindow::rememberBounds()
{
    if (restoring || ! boundsStore || getWidth() <= 0)
        return;
    if (auto* stored = boundsStore())
        *stored = encodeBounds (pluginName, getBounds());
}

juce::String PluginWindow::encodeBounds (const juce::String& name, juce::Rectangle<int> r)
{
    return name.removeCharacters ("|") + "|" + r.toString();
}

std::optional<juce::Rectangle<int>> PluginWindow::decodeBounds (const juce::String& saved, const juce::String& name)
{
    if (! saved.containsChar ('|') || saved.upToLastOccurrenceOf ("|", false, false) != name.removeCharacters ("|"))
        return std::nullopt;   // a different plugin was in this spot before

    const auto r = juce::Rectangle<int>::fromString (saved.fromLastOccurrenceOf ("|", false, false));
    if (r.getWidth() < 50 || r.getHeight() < 50)
        return std::nullopt;

    // Only if the title bar would land on a screen that is still connected.
    const auto titleBar = r.withHeight (30);
    for (auto& display : juce::Desktop::getInstance().getDisplays().displays)
        if (display.userBounds.toNearestInt().getIntersection (titleBar).getWidth() >= 50)
            return r;
    return std::nullopt;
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
    },
    [this, key]() -> juce::String*
    {
        // Looked up each time, so a plugin moved to another slot still finds its entry.
        return findSavedBounds ? findSavedBounds (key) : nullptr;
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

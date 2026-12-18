#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <map>
#include <optional>

namespace patched
{

/** A floating window showing a hosted plugin's (or the sampler's) editor.

    It stays above PATCHED and the DAW, and it never takes the keyboard, so the
    host's shortcuts (space for play and so on) keep working while it is open.
*/
class PluginWindow : public juce::DocumentWindow
{
public:
    /** `savedBounds` (optional) is where the window was last left; it is updated as the window moves. */
    PluginWindow (juce::AudioPluginInstance&, std::function<void()> onClose,
                  std::function<juce::String*()> savedBounds = {});
    ~PluginWindow() override;

    void closeButtonPressed() override   { if (onClose) onClose(); }
    int getDesktopWindowStyleFlags() const override;
    void moved() override     { DocumentWindow::moved();   rememberBounds(); }
    void resized() override   { DocumentWindow::resized(); rememberBounds(); }

    /** "name|x y w h" <-> bounds. Restoring only happens for the same plugin and if
        the spot is still on a connected screen. */
    static juce::String encodeBounds (const juce::String& pluginName, juce::Rectangle<int>);
    static std::optional<juce::Rectangle<int>> decodeBounds (const juce::String& saved, const juce::String& pluginName);

private:
    void rememberBounds();

    std::function<void()> onClose;
    std::function<juce::String*()> boundsStore;
    juce::String pluginName;
    bool restoring = true;
};

/** Owns every plugin window of one PATCHED editor: at most one per plugin.
    Showing a plugin that already has a window brings that window to the front. */
class PluginWindows
{
public:
    PluginWindows() = default;

    /** Finds where a plugin's window position is kept (set by the editor). */
    std::function<juce::String* (const juce::AudioProcessor*)> findSavedBounds;
    ~PluginWindows()   { closeAll(); }

    void show (juce::AudioPluginInstance&);
    void close (juce::AudioProcessor*);
    void closeAll()                                  { windows.clear(); }
    bool isOpen (juce::AudioProcessor* p) const      { return windows.count (p) > 0; }
    PluginWindow* find (juce::AudioProcessor* p) const;

    /** The window manager of the PATCHED editor that contains this component (or null). */
    static PluginWindows* forComponent (const juce::Component&);

private:
    std::map<juce::AudioProcessor*, std::unique_ptr<PluginWindow>> windows;
    std::shared_ptr<int> alive = std::make_shared<int> (0);
};

} // namespace patched

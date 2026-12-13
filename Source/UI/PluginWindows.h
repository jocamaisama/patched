#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <map>

namespace patched
{

/** A floating window showing a hosted plugin's (or the sampler's) editor.

    It stays above PATCHED and the DAW, and it never takes the keyboard, so the
    host's shortcuts (space for play and so on) keep working while it is open.
*/
class PluginWindow : public juce::DocumentWindow
{
public:
    PluginWindow (juce::AudioPluginInstance&, std::function<void()> onClose);
    ~PluginWindow() override;

    void closeButtonPressed() override   { if (onClose) onClose(); }
    int getDesktopWindowStyleFlags() const override;

private:
    std::function<void()> onClose;
};

/** Owns every plugin window of one PATCHED editor: at most one per plugin.
    Showing a plugin that already has a window brings that window to the front. */
class PluginWindows
{
public:
    PluginWindows() = default;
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

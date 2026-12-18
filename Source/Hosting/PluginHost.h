#pragma once

#include <functional>
#include <optional>
#include <juce_audio_processors/juce_audio_processors.h>

namespace patched
{

/** Finds, lists and creates third-party plugins.

    Scanning happens on a background thread. Each plugin file is opened in a
    separate helper program ("PatchedScanner", shipped next to the plugin), so a
    plugin that crashes or hangs while being scanned is skipped and blocklisted
    instead of taking the DAW down. Without the helper it falls back to scanning
    in this process with JUCE's "dead man's pedal".
*/
class PluginHost : private juce::ChangeListener
{
public:
    PluginHost();
    ~PluginHost() override;

    juce::AudioPluginFormatManager& getFormatManager() noexcept   { return formatManager; }
    juce::KnownPluginList& getKnownPlugins() noexcept             { return knownPlugins; }

    /** Instruments first, then effects, each sorted by name. */
    juce::Array<juce::PluginDescription> getInstruments() const;
    juce::Array<juce::PluginDescription> getEffects() const;

    /** Name for menus: adds "(AU)" to Audio Units so they can be told apart from the VST3 of the same plugin. */
    static juce::String menuName (const juce::PluginDescription& d)
    {
        return d.pluginFormatName == "AudioUnit" ? d.name + " (AU)"
             : d.pluginFormatName == "VST"       ? d.name + " (VST2)"
                                                 : d.name;
    }

    std::optional<juce::PluginDescription> findByIdentifier (const juce::String& identifierString) const;

    //==============================================================================
    using ProgressCallback = std::function<void (const juce::String& currentPlugin, float progress)>;
    using DoneCallback     = std::function<void (int numFound)>;

    /** Scans the default VST3 folders on a background thread. Callbacks arrive on the message thread. */
    void startScan (ProgressCallback onProgress, DoneCallback onDone);
    bool isScanning() const noexcept;
    void cancelScan();
    /** Plugins the last scan skipped because they crashed or hung. */
    juce::StringArray getLastSkipped() const   { return lastSkipped; }
    /** The out-of-process scanner, if it was installed next to the plugin. */
    static juce::File findScannerHelper();

    //==============================================================================
    using CreateCallback = std::function<void (std::unique_ptr<juce::AudioPluginInstance>, const juce::String& error)>;

    /** Creates a plugin without blocking the message thread for formats that allow it. */
    void createInstance (const juce::PluginDescription&, double sampleRate, int blockSize, CreateCallback);

    static juce::File getDataDirectory();

private:
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void loadKnownPluginList();
    void saveKnownPluginList();

    class ScanThread;

    juce::AudioPluginFormatManager formatManager;
    juce::KnownPluginList knownPlugins;
    std::unique_ptr<ScanThread> scanThread;
    juce::StringArray lastSkipped;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PluginHost)
};

} // namespace patched

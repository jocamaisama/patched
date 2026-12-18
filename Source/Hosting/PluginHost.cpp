#include "PluginHost.h"
#include "Sampler/SamplerInstrument.h"

namespace patched
{

//==============================================================================
class PluginHost::ScanThread : public juce::Thread
{
public:
    ScanThread (PluginHost& h, ProgressCallback p, DoneCallback d)
        : juce::Thread ("PATCHED plugin scan"), host (h), onProgress (std::move (p)), onDone (std::move (d)) {}

    ~ScanThread() override   { stopThread (10000); }

    void run() override
    {
        const auto deadMansPedal = PluginHost::getDataDirectory().getChildFile ("scan-in-progress.txt");
        juce::PluginDirectoryScanner::applyBlacklistingsFromDeadMansPedal (host.knownPlugins, deadMansPedal);
        auto helper = PluginHost::findScannerHelper();
        if (helper.existsAsFile() && ! helperWorks (helper))
            helper = juce::File();   // e.g. blocked by the OS: scan here as before rather than blocklist everything
        juce::StringArray skipped;

        // Everything to look at, from every format, so progress covers the whole scan.
        std::vector<std::pair<juce::AudioPluginFormat*, juce::String>> todo;
        for (auto* format : host.formatManager.getFormats())
            for (auto& file : format->searchPathsForPlugins (format->getDefaultLocationsToSearch(), true, false))
                if (! host.knownPlugins.isListingUpToDate (file, *format)
                    && ! host.knownPlugins.getBlacklistedFiles().contains (file))
                    todo.emplace_back (format, file);

        for (size_t i = 0; i < todo.size() && ! threadShouldExit(); ++i)
        {
            auto* format = todo[i].first;
            const auto& file = todo[i].second;
            auto shown = format->getNameOfPluginFromIdentifier (file);
            if (juce::File::isAbsolutePath (shown))
                shown = juce::File (shown).getFileNameWithoutExtension();
            const float progress = (float) i / (float) todo.size();
            juce::MessageManager::callAsync ([cb = onProgress, shown, progress] { if (cb) cb (shown, progress); });

            bool ok = false;
            // Audio Units are scanned here: macOS hosts them through its own service already.
            if (helper.existsAsFile() && format->getName() != "AudioUnit")
            {
                ok = scanInHelper (helper, *format, file);
            }
            else
            {
                // No helper next to the plugin: scan here, with JUCE's dead man's pedal as the safety net.
                deadMansPedal.replaceWithText (file);
                juce::OwnedArray<juce::PluginDescription> found;
                host.knownPlugins.scanAndAddFile (file, true, found, *format);
                deadMansPedal.deleteFile();
                ok = true;
            }

            if (! ok)
            {
                host.knownPlugins.addToBlacklist (file);
                skipped.add (shown);
            }
        }

        const int found = host.knownPlugins.getNumTypes();
        host.lastSkipped = skipped;
        juce::MessageManager::callAsync ([cb = onDone, found] { if (cb) cb (found); });
    }

    /** The helper answers an unknown format with exit code 4; anything else means it can't run here. */
    static bool helperWorks (const juce::File& helper)
    {
        juce::ChildProcess process;
        if (! process.start (juce::StringArray { helper.getFullPathName(), "--format", "none", "--file", "none", "--out", "none" }, 0))
            return false;
        return process.waitForProcessToFinish (30000) && process.getExitCode() == 4;
    }

    /** Runs the scanner helper on one file. False if it crashed, hung or found nothing it could open. */
    bool scanInHelper (const juce::File& helper, juce::AudioPluginFormat& format, const juce::String& file)
    {
        const auto out = juce::File::getSpecialLocation (juce::File::tempDirectory)
                             .getNonexistentChildFile ("patched-scan", ".xml");
        juce::ChildProcess process;
        if (! process.start (juce::StringArray { helper.getFullPathName(), "--format", format.getName(), "--file", file,
                                                 "--out", out.getFullPathName() }, 0))
            return false;

        // Wait up to two minutes; some big instruments are slow to load their first time.
        for (int waited = 0; process.isRunning(); waited += 100)
        {
            if (threadShouldExit() || waited > 120000)
            {
                process.kill();
                out.deleteFile();
                return threadShouldExit();   // a cancelled scan doesn't blocklist anything
            }
            juce::Thread::sleep (100);
        }

        const auto exitCode = process.getExitCode();
        auto xml = juce::XmlDocument::parse (out);
        out.deleteFile();
        if (exitCode != 0 || xml == nullptr)
            return false;

        for (auto* e : xml->getChildIterator())
        {
            juce::PluginDescription d;
            if (d.loadFromXml (*e))
                host.knownPlugins.addType (d);
        }
        return true;
    }

private:
    PluginHost& host;
    ProgressCallback onProgress;
    DoneCallback onDone;
};

//==============================================================================
PluginHost::PluginHost()
{
    juce::addDefaultFormatsToManager (formatManager);
    loadKnownPluginList();
    knownPlugins.addChangeListener (this);
}

PluginHost::~PluginHost()
{
    knownPlugins.removeChangeListener (this);
    scanThread.reset();
}

juce::File PluginHost::findScannerHelper()
{
   #if JUCE_WINDOWS
    const char* name = "PatchedScanner.exe";
   #else
    const char* name = "PatchedScanner";
   #endif
    // Next to the plugin's own binary (inside the .vst3 bundle) or the standalone app.
    const auto self = juce::File::getSpecialLocation (juce::File::currentExecutableFile);
    for (auto dir : { self.getParentDirectory(), self.getParentDirectory().getSiblingFile ("Resources") })
        if (auto f = dir.getChildFile (name); f.existsAsFile())
            return f;
    return {};
}

juce::File PluginHost::getDataDirectory()
{
    auto dir = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
                   .getChildFile ("PATCHED");
    dir.createDirectory();
    return dir;
}

void PluginHost::loadKnownPluginList()
{
    if (auto xml = juce::XmlDocument::parse (getDataDirectory().getChildFile ("plugins.xml")))
        knownPlugins.recreateFromXml (*xml);
}

void PluginHost::saveKnownPluginList()
{
    if (auto xml = knownPlugins.createXml())
        xml->writeTo (getDataDirectory().getChildFile ("plugins.xml"));
}

void PluginHost::changeListenerCallback (juce::ChangeBroadcaster*)
{
    saveKnownPluginList();
}

static juce::Array<juce::PluginDescription> sortedByName (juce::Array<juce::PluginDescription> list)
{
    std::sort (list.begin(), list.end(), [] (const auto& a, const auto& b)
               { return a.name.compareIgnoreCase (b.name) < 0; });
    return list;
}

juce::Array<juce::PluginDescription> PluginHost::getInstruments() const
{
    juce::Array<juce::PluginDescription> result;
    for (const auto& d : knownPlugins.getTypes())
        if (d.isInstrument)
            result.add (d);
    return sortedByName (result);
}

juce::Array<juce::PluginDescription> PluginHost::getEffects() const
{
    juce::Array<juce::PluginDescription> result;
    for (const auto& d : knownPlugins.getTypes())
        if (! d.isInstrument)
            result.add (d);
    return sortedByName (result);
}

std::optional<juce::PluginDescription> PluginHost::findByIdentifier (const juce::String& id) const
{
    for (const auto& d : knownPlugins.getTypes())
        if (d.createIdentifierString() == id)
            return d;
    return std::nullopt;
}

void PluginHost::startScan (ProgressCallback onProgress, DoneCallback onDone)
{
    if (isScanning())
        return;

    scanThread = std::make_unique<ScanThread> (*this, std::move (onProgress), std::move (onDone));
    scanThread->startThread (juce::Thread::Priority::low);
}

bool PluginHost::isScanning() const noexcept
{
    return scanThread != nullptr && scanThread->isThreadRunning();
}

void PluginHost::cancelScan()
{
    if (scanThread != nullptr)
        scanThread->stopThread (10000);
}

void PluginHost::createInstance (const juce::PluginDescription& desc, double sampleRate, int blockSize, CreateCallback callback)
{
    // PATCHED's own sampler isn't a plugin on disk: build it here.
    if (SamplerInstrument::isSamplerDescription (desc))
    {
        auto sampler = std::make_unique<SamplerInstrument>();
        sampler->setRateAndBufferSizeDetails (sampleRate, blockSize);
        callback (std::move (sampler), {});
        return;
    }

    formatManager.createPluginInstanceAsync (desc, sampleRate, blockSize,
        [cb = std::move (callback)] (std::unique_ptr<juce::AudioPluginInstance> instance, const juce::String& error)
        {
            cb (std::move (instance), error);
        });
}

} // namespace patched

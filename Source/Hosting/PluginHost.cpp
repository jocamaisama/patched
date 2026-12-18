#include "PluginHost.h"
#include "Sampler/SamplerInstrument.h"
#include "PluginStateFiles.h"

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
        juce::String note;
        if (! helper.existsAsFile())
            note = "The safe scanner (PatchedScanner) wasn't found next to PATCHED, so VST2/VST3 plugins weren't scanned. "
                   "Keep the whole PATCHED.vst3 folder (or the Standalone folder) together.";
        else if (! helperWorks (helper))
        {
            note = "The safe scanner couldn't start (" + helper.getFullPathName() + "). Your antivirus may be blocking it, "
                   "so VST2/VST3 plugins weren't scanned.";
            helper = juce::File();
        }
        juce::StringArray skipped;

        // Everything to look at, from every format, so progress covers the whole scan.
        std::vector<std::pair<juce::AudioPluginFormat*, juce::String>> todo;
        for (auto* format : host.formatManager.getFormats())
            for (auto& file : format->searchPathsForPlugins (host.getSearchPath (*format), true, false))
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
            if (format->getName() != "AudioUnit")
            {
                // Never opened inside PATCHED: a plugin that crashes while being scanned
                // would take the DAW down with it.
                if (! helper.existsAsFile())
                    continue;
                ok = scanInHelper (helper, *format, file);
            }
            else
            {
                // Audio Units, with JUCE's dead man's pedal as the safety net.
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
        host.lastScanNote = note;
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
    loadSettings();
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
    juce::Array<juce::File> places { self.getParentDirectory(), self.getParentDirectory().getSiblingFile ("Resources") };

    // A standalone PATCHED copied out on its own can still use the installed plugin's scanner.
   #if JUCE_WINDOWS
    const auto vst3 = juce::File::getSpecialLocation (juce::File::globalApplicationsDirectory)
                          .getChildFile ("Common Files").getChildFile ("VST3").getChildFile ("PATCHED.vst3");
    places.add (vst3.getChildFile ("Contents").getChildFile ("x86_64-win"));
   #elif JUCE_MAC
    for (auto root : { juce::File ("~/Library/Audio/Plug-Ins/VST3"), juce::File ("/Library/Audio/Plug-Ins/VST3") })
        places.add (root.getChildFile ("PATCHED.vst3").getChildFile ("Contents").getChildFile ("MacOS"));
   #endif

    for (const auto& dir : places)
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

juce::String PluginHost::comparableName (const juce::String& name)
{
    auto n = name.toLowerCase();
    for (auto suffix : { "(x64)", "x64", "_64", "64bit", "(64 bit)", "vst3", "vst2", "vst" })
        if (n.trimEnd().endsWith (suffix))
            n = n.trimEnd().dropLastCharacters ((int) std::strlen (suffix));
    return n.retainCharacters ("abcdefghijklmnopqrstuvwxyz0123456789");
}

static juce::String comparableVendor (const juce::String& vendor)
{
    // "Xfer Records" vs "Xfer": compare the first word only.
    return vendor.trim().upToFirstOccurrenceOf (" ", false, false).toLowerCase().retainCharacters ("abcdefghijklmnopqrstuvwxyz0123456789");
}

bool PluginHost::hasVst3Twin (const juce::PluginDescription& vst2, const juce::Array<juce::PluginDescription>& all)
{
    if (vst2.pluginFormatName != "VST")
        return false;
    const auto name = comparableName (vst2.name);
    const auto vendor = comparableVendor (vst2.manufacturerName);
    for (const auto& d : all)
        if (d.pluginFormatName == "VST3" && d.isInstrument == vst2.isInstrument
            && comparableName (d.name) == name
            && (vendor.isEmpty() || comparableVendor (d.manufacturerName).isEmpty() || comparableVendor (d.manufacturerName) == vendor))
            return true;
    return false;
}

static juce::Array<juce::PluginDescription> withoutDuplicates (const juce::Array<juce::PluginDescription>& all, bool instruments)
{
    juce::Array<juce::PluginDescription> result;
    for (const auto& d : all)
        if (d.isInstrument == instruments && ! PluginHost::hasVst3Twin (d, all))
            result.add (d);
    return result;
}

juce::Array<juce::PluginDescription> PluginHost::getInstruments() const
{
    return sortedByName (withoutDuplicates (knownPlugins.getTypes(), true));
}

juce::Array<juce::PluginDescription> PluginHost::getEffects() const
{
    return sortedByName (withoutDuplicates (knownPlugins.getTypes(), false));
}

//==============================================================================
juce::Array<juce::PluginDescription> PluginHost::getRecent (bool instruments) const
{
    juce::Array<juce::PluginDescription> result;
    for (const auto& id : recent)
        if (auto d = findByIdentifier (id); d && d->isInstrument == instruments)
            result.add (*d);
    return result;
}

void PluginHost::noteUsed (const juce::PluginDescription& d)
{
    if (SamplerInstrument::isSamplerDescription (d))
        return;
    const auto id = d.createIdentifierString();
    recent.removeString (id);
    recent.insert (0, id);
    recent.removeRange (16, recent.size());
    saveSettings();
}

//==============================================================================
void PluginHost::setCustomScanFolders (const juce::StringArray& folders)
{
    customFolders = folders;
    customFolders.trim();
    customFolders.removeEmptyStrings();
    customFolders.removeDuplicates (true);
    saveSettings();
}

juce::FileSearchPath PluginHost::getSearchPath (juce::AudioPluginFormat& format) const
{
    auto path = format.getDefaultLocationsToSearch();

   #if JUCE_WINDOWS
    if (format.getName() == "VST")
    {
        // Common VST2 folders that installers use but the defaults miss (LFOTool goes in Common Files\VST2).
        const auto programFiles = juce::File::getSpecialLocation (juce::File::globalApplicationsDirectory);
        const auto common = programFiles.getChildFile ("Common Files");
        for (auto f : { common.getChildFile ("VST2"), common.getChildFile ("VST"), common.getChildFile ("Steinberg").getChildFile ("VST2"),
                        programFiles.getChildFile ("VSTPlugins"), programFiles.getChildFile ("Steinberg").getChildFile ("VSTPlugins") })
            if (f.isDirectory())
                path.addIfNotAlreadyThere (f);
    }
   #endif

    if (format.getName() != "AudioUnit")
        for (const auto& folder : customFolders)
            if (juce::File::isAbsolutePath (folder) && juce::File (folder).isDirectory())
                path.addIfNotAlreadyThere (juce::File (folder));

    path.removeRedundantPaths();
    return path;
}

juce::StringArray PluginHost::getSkippedFiles() const
{
    return knownPlugins.getBlacklistedFiles();
}

void PluginHost::retrySkipped (const juce::StringArray& files)
{
    for (const auto& f : files)
        knownPlugins.removeFromBlacklist (f);
    // A crashed scan's leftover marker would put it straight back.
    getDataDirectory().getChildFile ("scan-in-progress.txt").deleteFile();
}

void PluginHost::loadSettings()
{
    if (auto xml = juce::XmlDocument::parse (getDataDirectory().getChildFile ("host-settings.xml")))
    {
        if (auto* f = xml->getChildByName ("SCANFOLDERS"))
            for (auto* e : f->getChildIterator())
                customFolders.add (e->getStringAttribute ("path"));
        if (auto* r = xml->getChildByName ("RECENT"))
            for (auto* e : r->getChildIterator())
                recent.add (e->getStringAttribute ("id"));
    }
}

void PluginHost::saveSettings() const
{
    juce::XmlElement xml ("PATCHEDHOST");
    auto* f = xml.createNewChildElement ("SCANFOLDERS");
    for (const auto& folder : customFolders)
        f->createNewChildElement ("FOLDER")->setAttribute ("path", folder);
    auto* r = xml.createNewChildElement ("RECENT");
    for (const auto& id : recent)
        r->createNewChildElement ("PLUGIN")->setAttribute ("id", id);
    xml.writeTo (getDataDirectory().getChildFile ("host-settings.xml"));
}

//==============================================================================
std::optional<juce::PluginDescription> PluginHost::findForState (const juce::MemoryBlock& guid, int vst2Id,
                                                                 const juce::String& path, const juce::StringArray& names) const
{
    const auto types = knownPlugins.getTypes();

    // 1. The exact plugin by its ID (also picks the right plugin inside a Waves shell).
    if (guid.getSize() == 16)
    {
        const auto ids = pluginstate::uniqueIdsForGuid (guid);
        for (const auto& d : types)
            if (d.pluginFormatName == "VST3" && (d.uniqueId == ids[0] || d.uniqueId == ids[1]
                                                  || d.deprecatedUid == ids[0] || d.deprecatedUid == ids[1]))
                return d;
    }
    if (vst2Id != 0)
    {
        const int swapped = (int) juce::ByteOrder::swap ((juce::uint32) vst2Id);
        for (const auto& d : types)
            if (d.pluginFormatName == "VST" && (d.uniqueId == vst2Id || d.uniqueId == swapped))
                return d;
    }

    // 2. The same file, in case it is installed in the same place here.
    const auto fileName = path.replaceCharacter ('\\', '/').fromLastOccurrenceOf ("/", false, false);
    if (fileName.isNotEmpty())
        for (const auto& d : types)
            if (juce::File::createFileWithoutCheckingPath (d.fileOrIdentifier).getFileName().equalsIgnoreCase (fileName)
                && ! fileName.containsIgnoreCase ("waveshell"))
                return d;

    // 3. By name: the VST3 first if both are installed.
    for (const auto* format : { "VST3", "VST", "AudioUnit" })
        for (const auto& name : names)
            if (const auto wanted = comparableName (name); wanted.isNotEmpty())
                for (const auto& d : types)
                    if (d.pluginFormatName == format && comparableName (d.name) == wanted)
                        return d;

    return std::nullopt;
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

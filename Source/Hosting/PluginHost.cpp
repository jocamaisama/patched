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
        int found = 0;

        for (auto* format : host.formatManager.getFormats())
        {
            juce::PluginDirectoryScanner scanner (host.knownPlugins, *format,
                                                  format->getDefaultLocationsToSearch(),
                                                  true, deadMansPedal, true);
            juce::String name;

            while (! threadShouldExit())
            {
                const auto next = scanner.getNextPluginFileThatWillBeScanned();
                const float progress = scanner.getProgress();

                juce::MessageManager::callAsync ([cb = onProgress, next, progress]
                {
                    if (cb) cb (juce::File::createFileWithoutCheckingPath (next).getFileName(), progress);
                });

                if (! scanner.scanNextFile (true, name))
                    break;
            }

        }

        found = host.knownPlugins.getNumTypes();

        juce::MessageManager::callAsync ([cb = onDone, found] { if (cb) cb (found); });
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

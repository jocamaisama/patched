#include "PluginProcessor.h"
#include "Parameters.h"
#include "State/RackState.h"
#include "UI/PluginEditor.h"

namespace patched
{

PatchedProcessor::PatchedProcessor()
    : AudioProcessor (BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      parameters (*this, nullptr, "PARAMS", params::createLayout())
{
    for (int i = 0; i < RackEngine::numSlots; ++i)
        engine.setParams (i, params::bindSlot (parameters, i));

    engine.setEngineParams (parameters.getRawParameterValue (params::layerMode),
                            parameters.getRawParameterValue (params::masterGain));

    uiMidiBlock.ensureSize (2048);
}

PatchedProcessor::~PatchedProcessor()
{
    // Hosted plugins are destroyed here, on the message thread, before the engine.
    for (int i = 0; i < RackEngine::numSlots; ++i)
        engine.getSlot (i).takePlugin();
}

//==============================================================================
void PatchedProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    uiMidi.reset (sampleRate);
    engine.prepare (sampleRate, samplesPerBlock);
}

void PatchedProcessor::releaseResources()
{
    engine.releaseResources();
}

bool PatchedProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto out = layouts.getMainOutputChannelSet();
    return out == juce::AudioChannelSet::stereo() || out == juce::AudioChannelSet::mono();
}

void PatchedProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    const int numSamples = buffer.getNumSamples();

    keyboardState.processNextMidiBuffer (midi, 0, numSamples, true);

    uiMidiBlock.clear();
    uiMidi.removeNextBlockOfMessages (uiMidiBlock, numSamples);
    midi.addEvents (uiMidiBlock, 0, numSamples, 0);

    engine.process (buffer, midi);
}

void PatchedProcessor::addUiMidi (const juce::MidiMessage& m)
{
    auto copy = m;
    copy.setTimeStamp (juce::Time::getMillisecondCounterHiRes() * 0.001);
    uiMidi.addMessageToQueue (copy);
}

juce::AudioProcessorEditor* PatchedProcessor::createEditor()
{
    return new PatchedEditor (*this);
}

//==============================================================================
void PatchedProcessor::installPlugin (int slot, std::unique_ptr<juce::AudioPluginInstance> plugin)
{
    JUCE_ASSERT_MESSAGE_THREAD

    listeners.call ([slot] (Listener& l) { l.slotAboutToChange (slot); });

    std::unique_ptr<juce::AudioPluginInstance> old;
    {
        const juce::ScopedLock sl (slotStructureLock);
        old = engine.getSlot (slot).setPlugin (std::move (plugin));
    }
    old.reset(); // the previous plugin is destroyed outside every lock

    listeners.call ([slot] (Listener& l) { l.slotChanged (slot); });
}

void PatchedProcessor::loadPluginIntoSlot (int slot, const juce::PluginDescription& desc, LoadCallback onDone)
{
    loadPluginIntoSlot (slot, desc, {}, nullptr, std::move (onDone));
}

void PatchedProcessor::loadPluginIntoSlot (int slot, const juce::PluginDescription& desc, juce::MemoryBlock state,
                                           std::unique_ptr<juce::XmlElement> fallbackXml, LoadCallback onDone)
{
    JUCE_ASSERT_MESSAGE_THREAD
    jassert (slot >= 0 && slot < RackEngine::numSlots);

    const int generation = ++loadGeneration[(size_t) slot];
    const double sr = getSampleRate() > 0 ? getSampleRate() : 44100.0;
    const int bs = getBlockSize() > 0 ? getBlockSize() : 512;

    auto sharedFallback = std::shared_ptr<juce::XmlElement> (fallbackXml.release());

    host.createInstance (desc, sr, bs,
        [this, alive = std::weak_ptr<int> (lifetimeToken), slot, generation, state = std::move (state),
         sharedFallback, onDone = std::move (onDone)]
        (std::unique_ptr<juce::AudioPluginInstance> instance, const juce::String& error)
        {
            if (alive.expired())
                return; // PATCHED was closed while the plugin was loading

            if (generation != loadGeneration[(size_t) slot])
                return; // a newer load or clear replaced this one

            if (instance == nullptr)
            {
                // Keep the saved slot so the rack can be saved again without losing it.
                if (sharedFallback != nullptr)
                {
                    installPlugin (slot, nullptr);
                    engine.getSlot (slot).missingPluginXml = std::make_unique<juce::XmlElement> (*sharedFallback);
                    listeners.call ([slot] (Listener& l) { l.slotChanged (slot); });
                }

                if (onDone) onDone (error.isNotEmpty() ? error : juce::String ("Could not load plugin"));
                return;
            }

            if (state.getSize() > 0)
                instance->setStateInformation (state.getData(), (int) state.getSize());

            installPlugin (slot, std::move (instance));
            if (onDone) onDone ({});
        });
}

void PatchedProcessor::clearSlot (int slot)
{
    ++loadGeneration[(size_t) slot];
    installPlugin (slot, nullptr);
    engine.getSlot (slot).missingPluginXml.reset();
    listeners.call ([slot] (Listener& l) { l.slotChanged (slot); });
}

//==============================================================================
std::unique_ptr<juce::XmlElement> PatchedProcessor::createRackXml()
{
    auto root = std::make_unique<juce::XmlElement> ("PATCHED");
    root->setAttribute ("formatVersion", RackState::formatVersion);

    if (auto paramsXml = parameters.copyState().createXml())
        root->addChildElement (paramsXml.release());

    const juce::ScopedLock sl (slotStructureLock);
    root->addChildElement (RackState::createSlotsXml (engine).release());
    return root;
}

void PatchedProcessor::restoreRackXml (const juce::XmlElement& root)
{
    if (! root.hasTagName ("PATCHED"))
        return;

    // Plugins can only be created on the message thread.
    if (! juce::MessageManager::getInstance()->isThisTheMessageThread())
    {
        auto copy = std::make_shared<juce::XmlElement> (root);
        juce::MessageManager::callAsync ([this, alive = std::weak_ptr<int> (lifetimeToken), copy]
        {
            if (! alive.expired())
                restoreRackXml (*copy);
        });
        return;
    }

    if (auto* paramsXml = root.getChildByName (parameters.state.getType()))
        parameters.replaceState (juce::ValueTree::fromXml (*paramsXml));

    for (int i = 0; i < RackEngine::numSlots; ++i)
        clearSlot (i);

    if (auto* slotsXml = root.getChildByName ("SLOTS"))
        for (auto& entry : RackState::parseSlotsXml (*slotsXml))
            loadPluginIntoSlot (entry.index, entry.description, std::move (entry.pluginState),
                                std::move (entry.originalXml), {});
}

void PatchedProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    if (auto xml = createRackXml())
        copyXmlToBinary (*xml, destData);
}

void PatchedProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (auto xml = getXmlFromBinary (data, sizeInBytes))
        restoreRackXml (*xml);
}

bool PatchedProcessor::saveRackPreset (const juce::File& file)
{
    auto xml = createRackXml();
    return xml != nullptr && xml->writeTo (file);
}

bool PatchedProcessor::loadRackPreset (const juce::File& file)
{
    if (auto xml = juce::XmlDocument::parse (file))
    {
        restoreRackXml (*xml);
        return true;
    }
    return false;
}

} // namespace patched

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new patched::PatchedProcessor();
}

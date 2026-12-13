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
    scanIncomingMidi (midi);

    engine.process (buffer, midi);
}

void PatchedProcessor::scanIncomingMidi (const juce::MidiBuffer& midi) noexcept
{
    for (const auto metadata : midi)
    {
        const auto m = metadata.getMessage();

        if (m.isPitchWheel())
        {
            midiActivity.pitchWheel.store (m.getPitchWheelValue(), std::memory_order_relaxed);
            midiActivity.wheelCounter.fetch_add (1, std::memory_order_release);
        }
        else if (m.isControllerOfType (1))
        {
            midiActivity.modWheel.store (m.getControllerValue(), std::memory_order_relaxed);
            midiActivity.wheelCounter.fetch_add (1, std::memory_order_release);
        }
        else if (m.isNoteOn())
        {
            midiActivity.lastNoteOn.store (m.getNoteNumber(), std::memory_order_relaxed);
            midiActivity.noteOnCounter.fetch_add (1, std::memory_order_release);
        }
    }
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
static const juce::Identifier racksId ("RACKS"), orderId ("order");

juce::Array<int> PatchedProcessor::getRackOrder() const
{
    juce::Array<int> order;
    const auto racks = parameters.state.getChildWithName (racksId);

    if (racks.isValid())
    {
        for (auto& token : juce::StringArray::fromTokens (racks.getProperty (orderId).toString(), ",", {}))
        {
            const int slot = token.getIntValue();
            if (token.isNotEmpty() && juce::isPositiveAndBelow (slot, RackEngine::numSlots) && ! order.contains (slot))
                order.add (slot);
        }
        return order;
    }

    // Racks saved before display order existed: show every slot that holds something.
    for (int i = 0; i < RackEngine::numSlots; ++i)
        if (engine.getSlot (i).hasPlugin() || engine.getSlot (i).missingPluginXml != nullptr)
            order.add (i);

    if (order.isEmpty())
        order.add (0);
    return order;
}

void PatchedProcessor::setRackOrder (const juce::Array<int>& order)
{
    juce::StringArray tokens;
    for (auto slot : order)
        tokens.add (juce::String (slot));

    parameters.state.getOrCreateChildWithName (racksId, nullptr).setProperty (orderId, tokens.joinIntoString (","), nullptr);
    listeners.call ([] (Listener& l) { l.rackListChanged(); });
}

int PatchedProcessor::addRack()
{
    auto order = getRackOrder();

    for (int i = 0; i < RackEngine::numSlots; ++i)
    {
        if (! order.contains (i))
        {
            clearSlot (i);
            resetSlotParameters (i);
            order.add (i);
            setRackOrder (order);
            return i;
        }
    }
    return -1;
}

void PatchedProcessor::resetSlotParameters (int slot)
{
    const auto prefix = params::slotId (slot, "");

    for (auto* p : AudioProcessor::getParameters())
        if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (p))
            if (ranged->getParameterID().startsWith (prefix))
                ranged->setValueNotifyingHost (ranged->getDefaultValue());
}

void PatchedProcessor::removeRack (int slot)
{
    auto order = getRackOrder();
    const int displayIndex = order.indexOf (slot);
    if (displayIndex < 0)
        return;

    auto removed = std::make_unique<RemovedRack>();
    removed->slot = slot;
    removed->displayIndex = displayIndex;
    removed->name = engine.getSlot (slot).getDisplayName();
    {
        const juce::ScopedLock sl (slotStructureLock);
        removed->slotXml = RackState::createSlotXml (engine.getSlot (slot));
    }

    const auto prefix = params::slotId (slot, "");
    for (auto* p : AudioProcessor::getParameters())
        if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (p))
            if (ranged->getParameterID().startsWith (prefix))
                removed->parameterValues.set (ranged->getParameterID(), ranged->getValue());

    lastRemoved = std::move (removed);
    ++removalCount;

    clearSlot (slot);
    resetSlotParameters (slot);
    order.removeFirstMatchingValue (slot);
    setRackOrder (order);
}

juce::String PatchedProcessor::getUndoRemoveName() const
{
    return lastRemoved != nullptr ? lastRemoved->name : juce::String();
}

void PatchedProcessor::undoRemove()
{
    if (lastRemoved == nullptr)
        return;

    auto removed = std::move (lastRemoved);
    auto order = getRackOrder();

    int slot = removed->slot;
    if (order.contains (slot))
    {
        // That slot was reused since: put the rack back in a free one.
        slot = -1;
        for (int i = 0; i < RackEngine::numSlots && slot < 0; ++i)
            if (! order.contains (i))
                slot = i;
        if (slot < 0)
            return;
    }

    for (auto* p : AudioProcessor::getParameters())
        if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (p))
        {
            auto id = ranged->getParameterID();
            const auto oldPrefix = params::slotId (removed->slot, "");
            if (! id.startsWith (params::slotId (slot, "")))
                continue;
            const auto oldId = oldPrefix + id.fromFirstOccurrenceOf ("_", false, false);
            if (auto* v = removed->parameterValues.getVarPointer (oldId))
                ranged->setValueNotifyingHost ((float) *v);
        }

    order.insert (juce::jlimit (0, order.size(), removed->displayIndex), slot);
    setRackOrder (order);

    if (removed->slotXml != nullptr)
    {
        removed->slotXml->setAttribute ("index", slot);
        juce::XmlElement wrapper ("SLOTS");
        wrapper.addChildElement (new juce::XmlElement (*removed->slotXml));
        for (auto& entry : RackState::parseSlotsXml (wrapper))
            loadPluginIntoSlot (entry.index, entry.description, std::move (entry.pluginState),
                                std::move (entry.originalXml), {});
    }
}

void PatchedProcessor::moveRack (int slot, int newDisplayIndex)
{
    auto order = getRackOrder();
    const int from = order.indexOf (slot);
    if (from < 0)
        return;
    order.move (from, juce::jlimit (0, order.size() - 1, newDisplayIndex));
    setRackOrder (order);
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

    lastRemoved.reset();

    if (auto* paramsXml = root.getChildByName (parameters.state.getType()))
        parameters.replaceState (juce::ValueTree::fromXml (*paramsXml));

    for (int i = 0; i < RackEngine::numSlots; ++i)
        clearSlot (i);

    if (auto* slotsXml = root.getChildByName ("SLOTS"))
        for (auto& entry : RackState::parseSlotsXml (*slotsXml))
            loadPluginIntoSlot (entry.index, entry.description, std::move (entry.pluginState),
                                std::move (entry.originalXml), {});

    listeners.call ([] (Listener& l) { l.rackListChanged(); });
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

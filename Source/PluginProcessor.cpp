#include "PluginProcessor.h"
#include "Sampler/SamplerInstrument.h"
#include "Hosting/PluginStateFiles.h"
#include "Parameters.h"
#include "State/RackState.h"
#include "UI/PluginEditor.h"

namespace patched
{

PatchedProcessor::PatchedProcessor()
    : AudioProcessor (BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      parameters (*this, nullptr, "PARAMS", params::createLayout())
{
    // Knobs that LFOs can move: the engine reads their modulated value.
    auto modTarget = [this] (const juce::String& id)
    {
        auto* p = parameters.getParameter (id);
        jassert (p != nullptr);
        return modulation.addTarget (*p, parameters.getRawParameterValue (id));
    };

    for (int i = 0; i < RackEngine::numSlots; ++i)
    {
        auto sp = params::bindSlot (parameters, i);
        sp.gainDb  = modTarget (params::slotId (i, "gain"));
        sp.pan     = modTarget (params::slotId (i, "pan"));
        sp.attack  = modTarget (params::slotId (i, "attack"));
        sp.release = modTarget (params::slotId (i, "release"));
        for (int b = 0; b < RackEngine::numBuses; ++b)
            sp.sends[(size_t) b] = modTarget (params::slotId (i, params::sendName (b)));
        engine.setParams (i, sp);
    }

    engine.setEngineParams (parameters.getRawParameterValue (params::layerMode), modTarget (params::masterGain));
    for (int b = 0; b < RackEngine::numBuses; ++b)
        engine.setBusReturnParam (b, modTarget (params::busReturnId (b)));

    // Every insert's dry/wet can be modulated too.
    {
        juce::Array<int> chainIds;
        for (int i = 0; i < RackEngine::numSlots; ++i) chainIds.add (i);
        for (int b = 0; b < RackEngine::numBuses; ++b) chainIds.add (RackState::busChainBase + b);
        chainIds.add (RackState::masterChainId);

        for (auto chainId : chainIds)
            for (int k = 0; k < EffectChain::numInserts; ++k)
            {
                auto& insert = getChain (chainId)->getSlot (k);
                const auto id = "fx" + juce::String (chainId) + "_" + juce::String (k) + "_mix";
                insertMixParams.push_back (std::make_unique<juce::AudioParameterFloat> (juce::ParameterID { id, 1 }, "Mix",
                                                                                        juce::NormalisableRange<float> (0.0f, 1.0f), 1.0f));
                insert.mixEffective = modulation.addTarget (*insertMixParams.back(), &insert.mix);
                insertMixIds[&insert] = id;
            }
    }

    for (int l = 0; l < ModulationEngine::numLfos; ++l)
    {
        ModulationEngine::LfoParams lp;
        lp.rateHz   = parameters.getRawParameterValue (params::lfoId (l, "rate"));
        lp.sync     = parameters.getRawParameterValue (params::lfoId (l, "sync"));
        lp.division = parameters.getRawParameterValue (params::lfoId (l, "division"));
        lp.shape    = parameters.getRawParameterValue (params::lfoId (l, "shape"));
        lp.phase    = parameters.getRawParameterValue (params::lfoId (l, "phase"));
        lp.retrig   = parameters.getRawParameterValue (params::lfoId (l, "retrig"));
        modulation.setLfoParams (l, lp);
    }

    uiMidiBlock.ensureSize (2048);

    // Knob, fader and button moves made in the UI become undo steps (see parameterGestureChanged).
    for (auto* p : AudioProcessor::getParameters())
        p->addListener (this);
}

PatchedProcessor::~PatchedProcessor()
{
    cancelPendingUpdate();
    for (auto* p : AudioProcessor::getParameters())
        p->removeListener (this);
    undoManager.clearUndoHistory();

    // Hosted plugins are destroyed here, on the message thread, before the engine.
    for (int i = 0; i < RackEngine::numSlots; ++i)
    {
        engine.getSlot (i).takePlugin();
        for (int p = 0; p < EffectChain::numInserts; ++p)
            engine.getInserts (i).getInsert (p).setPlugin (nullptr);
    }
    for (int b = 0; b < RackEngine::numBuses; ++b)
        for (int p = 0; p < EffectChain::numInserts; ++p)
            engine.getBusInserts (b).getInsert (p).setPlugin (nullptr);
    for (int p = 0; p < EffectChain::numInserts; ++p)
        engine.getMasterInserts().getInsert (p).setPlugin (nullptr);
}

//==============================================================================
void PatchedProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    uiMidi.reset (sampleRate);
    modulation.prepare (sampleRate);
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
    const bool noteStarted = scanIncomingMidi (midi);

    hostPlayHead.source = getPlayHead();   // hosted plugins see the DAW's tempo and transport through this
    modulation.process (numSamples, getPlayHead(), noteStarted);
    engine.process (buffer, midi);

    if (const int latency = engine.getTotalLatency(); latency != reportedLatency)
    {
        reportedLatency = latency;
        triggerAsyncUpdate();
    }
}

void PatchedProcessor::handleAsyncUpdate()
{
    setLatencySamples (engine.getTotalLatency());
}

bool PatchedProcessor::scanIncomingMidi (const juce::MidiBuffer& midi) noexcept
{
    bool noteStarted = false;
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
            noteStarted = true;
        }
    }
    return noteStarted;
}

void PatchedProcessor::assignLfo (int lfo, const juce::String& parameterId)
{
    auto before = snapshotModulation();
    if (modulation.assign (lfo, parameterId, 0.5f) >= 0)
    {
        beginUndoStep ("Assign LFO");
        recordModulationChange ("Assign LFO", std::move (before));
        listeners.call ([] (Listener& l) { l.modulationChanged(); });
    }
}

void PatchedProcessor::removeModulation (int index)
{
    auto before = snapshotModulation();
    modulation.removeAssignment (index);
    recordModulationChange ("Remove LFO", std::move (before));
    listeners.call ([] (Listener& l) { l.modulationChanged(); });
}

void PatchedProcessor::setModulationDepth (int index, float depth)
{
    modulation.setDepth (index, depth);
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

    if (auto* sampler = dynamic_cast<SamplerInstrument*> (plugin.get()))
    {
        sampler->setCutGroupBus (cutGroups);
        sampler->snapshotForUndo = [this, slot] { return snapshotSlot (slot); };
        sampler->recordUndo = [this, slot] (const juce::String& name, std::unique_ptr<juce::XmlElement> before)
        {
            recordSamplerEdit (slot, name, std::move (before));
        };
    }

    std::unique_ptr<juce::AudioPluginInstance> old;
    {
        const juce::ScopedLock sl (slotStructureLock);
        if (plugin != nullptr)
            plugin->setPlayHead (&hostPlayHead);
        old = engine.getSlot (slot).setPlugin (std::move (plugin));
    }
    old.reset(); // the previous plugin is destroyed outside every lock

    listeners.call ([slot] (Listener& l) { l.slotChanged (slot); });
}

void PatchedProcessor::loadPluginIntoSlot (int slot, const juce::PluginDescription& desc, LoadCallback onDone)
{
    host.noteUsed (desc);
    performSlotChange (slot, "Load " + desc.name, [&] { loadPluginIntoSlot (slot, desc, {}, nullptr, std::move (onDone)); });
}

void PatchedProcessor::loadPluginIntoSlot (int slot, const juce::PluginDescription& desc, juce::MemoryBlock state,
                                           std::unique_ptr<juce::XmlElement> fallbackXml, LoadCallback onDone)
{
    JUCE_ASSERT_MESSAGE_THREAD
    jassert (slot >= 0 && slot < RackEngine::numSlots);

    if (fallbackXml != nullptr && fallbackXml->hasAttribute ("window"))
        engine.getSlot (slot).windowBounds = fallbackXml->getStringAttribute ("window");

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

juce::String PatchedProcessor::getInsertMixId (const InsertSlot* insert) const
{
    auto it = insertMixIds.find (insert);
    return it != insertMixIds.end() ? it->second : juce::String();
}

bool PatchedProcessor::findInsertForMixId (const juce::String& id, int& chainId, int& position)
{
    if (! id.startsWith ("fx") || ! id.endsWith ("_mix"))
        return false;
    chainId = id.substring (2).getIntValue();
    const int k = id.fromFirstOccurrenceOf ("_", false, false).getIntValue();
    auto* chain = getChain (chainId);
    if (chain == nullptr || ! juce::isPositiveAndBelow (k, EffectChain::numInserts))
        return false;
    auto* target = &chain->getSlot (k);
    for (int p = 0; p < EffectChain::numInserts; ++p)
        if (&chain->getInsert (p) == target)
        {
            position = p;
            return true;
        }
    return false;
}

SamplerInstrument* PatchedProcessor::getSampler (int slot) const
{
    return dynamic_cast<SamplerInstrument*> (engine.getSlot (slot).getPlugin());
}

void PatchedProcessor::loadSampleIntoSlot (int slot, const juce::File& file, LoadCallback onDone)
{
    JUCE_ASSERT_MESSAGE_THREAD

    auto loadFile = [this, alive = std::weak_ptr<int> (lifetimeToken), slot, file, onDone] (const juce::String& err)
    {
        if (alive.expired())
            return;
        auto* sampler = getSampler (slot);
        juce::String error = err;
        if (error.isEmpty() && sampler == nullptr)
            error = "Could not create the sampler";

        if (error.isEmpty() && file != juce::File())
        {
            const juce::ScopedLock sl (slotStructureLock);   // state saving reads the sampler too
            sampler->loadSample (file, error);
        }
        listeners.call ([slot] (Listener& l) { l.slotChanged (slot); });
        if (onDone) onDone (error);
    };

    performSlotChange (slot, file == juce::File() ? juce::String ("Add sampler") : "Load sample " + file.getFileName(), [&]
    {
        if (getSampler (slot) != nullptr)
            loadFile ({});
        else
            loadPluginIntoSlot (slot, SamplerInstrument::makeDescription(), {}, nullptr, std::move (loadFile));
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
EffectChain* PatchedProcessor::getChain (int chainId) noexcept
{
    if (juce::isPositiveAndBelow (chainId, RackEngine::numSlots))
        return &engine.getInserts (chainId);
    if (juce::isPositiveAndBelow (chainId - RackState::busChainBase, RackEngine::numBuses))
        return &engine.getBusInserts (chainId - RackState::busChainBase);
    if (chainId == RackState::masterChainId)
        return &engine.getMasterInserts();
    return nullptr;
}

void PatchedProcessor::installEffect (int chainId, InsertSlot& insert, std::unique_ptr<juce::AudioPluginInstance> plugin)
{
    JUCE_ASSERT_MESSAGE_THREAD
    listeners.call ([&insert] (Listener& l) { l.insertAboutToChange (&insert); });

    std::unique_ptr<juce::AudioPluginInstance> old;
    {
        const juce::ScopedLock sl (slotStructureLock);
        if (plugin != nullptr)
            plugin->setPlayHead (&hostPlayHead);
        old = insert.setPlugin (std::move (plugin));
    }
    old.reset();

    listeners.call ([chainId] (Listener& l) { l.effectsChanged (chainId); });
}

void PatchedProcessor::loadEffect (int chainId, int position, const juce::PluginDescription& desc, LoadCallback onDone)
{
    host.noteUsed (desc);
    auto before = snapshotChain (chainId);
    loadEffectInternal (chainId, position, desc, {}, nullptr, std::move (onDone));
    recordChainChange (chainId, "Load " + desc.name, std::move (before));
}

void PatchedProcessor::loadEffectInternal (int chainId, int position, const juce::PluginDescription& desc, juce::MemoryBlock state,
                                           std::unique_ptr<juce::XmlElement> fallbackXml, LoadCallback onDone,
                                           std::function<void (juce::AudioPluginInstance&)> beforeInstall)
{
    auto* chain = getChain (chainId);
    if (chain == nullptr || ! juce::isPositiveAndBelow (position, EffectChain::numInserts))
        return;

    auto* insert = &chain->getInsert (position);
    if (fallbackXml != nullptr && fallbackXml->hasAttribute ("window"))
        insert->windowBounds = fallbackXml->getStringAttribute ("window");
    const int generation = ++insertGeneration[insert];
    const double sr = getSampleRate() > 0 ? getSampleRate() : 44100.0;
    const int bs = getBlockSize() > 0 ? getBlockSize() : 512;
    auto sharedFallback = std::shared_ptr<juce::XmlElement> (fallbackXml.release());

    host.createInstance (desc, sr, bs,
        [this, alive = std::weak_ptr<int> (lifetimeToken), chainId, insert, generation, state = std::move (state),
         sharedFallback, onDone = std::move (onDone), beforeInstall = std::move (beforeInstall)]
        (std::unique_ptr<juce::AudioPluginInstance> instance, const juce::String& error)
        {
            if (alive.expired() || generation != insertGeneration[insert])
                return;

            if (instance == nullptr)
            {
                if (sharedFallback != nullptr)
                {
                    installEffect (chainId, *insert, nullptr);
                    insert->missingPluginXml = std::make_unique<juce::XmlElement> (*sharedFallback);
                    listeners.call ([chainId] (Listener& l) { l.effectsChanged (chainId); });
                }
                if (onDone) onDone (error.isNotEmpty() ? error : juce::String ("Could not load effect"));
                return;
            }

            if (state.getSize() > 0)
                instance->setStateInformation (state.getData(), (int) state.getSize());
            if (beforeInstall)
                beforeInstall (*instance);

            installEffect (chainId, *insert, std::move (instance));
            if (onDone) onDone ({});
        });
}

void PatchedProcessor::clearEffect (int chainId, int position)
{
    auto before = snapshotChain (chainId);
    clearEffectInternal (chainId, position);
    recordChainChange (chainId, "Remove effect", std::move (before));
}

void PatchedProcessor::clearEffectInternal (int chainId, int position)
{
    if (auto* chain = getChain (chainId))
    {
        auto& insert = chain->getInsert (position);
        ++insertGeneration[&insert];
        installEffect (chainId, insert, nullptr);
        insert.missingPluginXml.reset();
        insert.bypassed = false;
        insert.mix = 1.0f;
        listeners.call ([chainId] (Listener& l) { l.effectsChanged (chainId); });
    }
}

void PatchedProcessor::clearChain (int chainId)
{
    if (auto* chain = getChain (chainId))
    {
        for (int p = 0; p < EffectChain::numInserts; ++p)
            clearEffectInternal (chainId, p);
        chain->resetOrder();
        chain->parallel = false;
        chain->bypassed = false;
        listeners.call ([chainId] (Listener& l) { l.effectsChanged (chainId); });
    }
}

void PatchedProcessor::moveEffect (int chainId, int from, int to)
{
    if (auto* chain = getChain (chainId))
    {
        chain->moveInsert (from, to);
        listeners.call ([chainId] (Listener& l) { l.effectsChanged (chainId); });
        recordAction ("Move effect",
                      [this, chainId, from, to] { if (auto* c = getChain (chainId)) { c->moveInsert (to, from); listeners.call ([chainId] (Listener& l) { l.effectsChanged (chainId); }); } },
                      [this, chainId, from, to] { if (auto* c = getChain (chainId)) { c->moveInsert (from, to); listeners.call ([chainId] (Listener& l) { l.effectsChanged (chainId); }); } });
    }
}

void PatchedProcessor::setChainParallel (int chainId, bool parallel)
{
    if (auto* chain = getChain (chainId))
    {
        const bool was = chain->parallel.load();
        chain->parallel = parallel;
        listeners.call ([chainId] (Listener& l) { l.effectsChanged (chainId); });
        auto set = [this, chainId] (bool v) { if (auto* c = getChain (chainId)) { c->parallel = v; listeners.call ([chainId] (Listener& l) { l.effectsChanged (chainId); }); } };
        recordAction ("Series / parallel", [set, was] { set (was); }, [set, parallel] { set (parallel); });
    }
}

void PatchedProcessor::clearAllEffects (int chainId)
{
    auto* chain = getChain (chainId);
    if (chain == nullptr || ! chain->hasAnyEffect())
        return;

    beginUndoStep ("Clear all effects");
    auto before = snapshotChain (chainId);
    // One at a time: installEffect closes the window, swaps the plugin out under the
    // audio lock, then destroys it outside every lock.
    for (int p = 0; p < EffectChain::numInserts; ++p)
        if (chain->getInsert (p).hasPlugin() || chain->getInsert (p).missingPluginXml != nullptr)
            clearEffectInternal (chainId, p);
    recordChainChange (chainId, "Clear all effects", std::move (before));
    listeners.call ([chainId] (Listener& l) { l.effectsChanged (chainId); });
}

void PatchedProcessor::removeRacks (const juce::Array<int>& slots)
{
    if (slots.isEmpty())
        return;
    beginUndoStep (slots.size() > 1 ? "Remove " + juce::String (slots.size()) + " racks" : juce::String ("Remove rack"));
    for (auto slot : slots)
        removeRack (slot);   // each is recorded in the same undo step
}

void PatchedProcessor::setChainBypassed (int chainId, bool bypassed)
{
    if (auto* chain = getChain (chainId))
    {
        const bool was = chain->bypassed.load();
        if (was == bypassed)
            return;
        auto set = [this, chainId] (bool v) { if (auto* c = getChain (chainId)) { c->bypassed = v; listeners.call ([chainId] (Listener& l) { l.effectsChanged (chainId); }); } };
        set (bypassed);
        beginUndoStep();
        recordAction (bypassed ? "Bypass strip" : "Turn strip back on", [set, was] { set (was); }, [set, bypassed] { set (bypassed); });
    }
}

void PatchedProcessor::restoreChain (int targetChainId, const juce::XmlElement& chainXml)
{
    auto* chain = getChain (targetChainId);
    if (chain == nullptr)
        return;

    auto parsed = RackState::parseChainXml (chainXml);
    chain->parallel = parsed.parallel;
    chain->bypassed = parsed.bypassed;

    for (auto& entry : parsed.inserts)
    {
        auto& insert = chain->getInsert (entry.position);
        insert.bypassed = entry.bypassed;
        insert.mix = entry.mix;

        if (entry.hasPlugin)
            loadEffectInternal (targetChainId, entry.position, entry.description, std::move (entry.pluginState),
                                std::move (entry.originalXml), {});
        else
            insert.missingPluginXml = std::move (entry.originalXml);
    }

    listeners.call ([targetChainId] (Listener& l) { l.effectsChanged (targetChainId); });
}

juce::String* PatchedProcessor::findWindowBounds (const juce::AudioProcessor* plugin)
{
    JUCE_ASSERT_MESSAGE_THREAD
    if (plugin == nullptr)
        return nullptr;

    for (int i = 0; i < RackEngine::numSlots; ++i)
        if (engine.getSlot (i).getPlugin() == plugin)
            return &engine.getSlot (i).windowBounds;

    auto searchChain = [plugin] (EffectChain& chain) -> juce::String*
    {
        for (int p = 0; p < EffectChain::numInserts; ++p)
            if (chain.getInsert (p).getPlugin() == plugin)
                return &chain.getInsert (p).windowBounds;
        return nullptr;
    };

    for (int i = 0; i < RackEngine::numSlots; ++i)
        if (auto* b = searchChain (engine.getInserts (i)))
            return b;
    for (int b = 0; b < RackEngine::numBuses; ++b)
        if (auto* r = searchChain (engine.getBusInserts (b)))
            return r;
    return searchChain (engine.getMasterInserts());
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
            clearChain (i);
            resetSlotParameters (i);
            const auto before = order;
            order.add (i);
            setRackOrder (order);
            recordAction ("Add rack", [this, before] { setRackOrder (before); }, [this, order] { setRackOrder (order); });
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

std::shared_ptr<PatchedProcessor::RemovedRack> PatchedProcessor::removeRackInternal (int slot)
{
    auto order = getRackOrder();
    const int displayIndex = order.indexOf (slot);
    if (displayIndex < 0)
        return nullptr;

    auto removed = std::make_shared<RemovedRack>();
    removed->slot = slot;
    removed->displayIndex = displayIndex;
    removed->name = engine.getSlot (slot).getDisplayName();
    {
        const juce::ScopedLock sl (slotStructureLock);
        removed->slotXml = RackState::createSlotXml (engine.getSlot (slot));
        removed->chainXml = RackState::createChainXml (slot, engine.getInserts (slot));
    }

    const auto prefix = params::slotId (slot, "");
    for (auto* p : AudioProcessor::getParameters())
        if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (p))
            if (ranged->getParameterID().startsWith (prefix))
                removed->parameterValues.set (ranged->getParameterID(), ranged->getValue());

    // LFOs on this rack's knobs and on its inserts' dry/wet.
    const auto fxPrefix = "fx" + juce::String (slot) + "_";
    auto assignments = modulation.getAssignments();
    for (auto it = assignments.rbegin(); it != assignments.rend(); ++it)
        if (it->second.parameterId.startsWith (prefix) || it->second.parameterId.startsWith (fxPrefix))
        {
            removed->modulations.push_back (it->second);
            modulation.removeAssignment (it->first);
        }
    listeners.call ([] (Listener& l) { l.modulationChanged(); });

    clearChain (slot);
    clearSlot (slot);
    resetSlotParameters (slot);
    order.removeFirstMatchingValue (slot);
    setRackOrder (order);
    return removed;
}

void PatchedProcessor::removeRack (int slot)
{
    auto removed = removeRackInternal (slot);
    if (removed == nullptr)
        return;

    lastRemoved = removed;
    ++removalCount;

    auto currentSlot = std::make_shared<int> (slot);
    recordAction ("Remove rack",
                  [this, removed, currentSlot] { *currentSlot = restoreRemovedRack (*removed); },
                  [this, removed, currentSlot]
                  {
                      if (auto again = removeRackInternal (*currentSlot))
                      {
                          removed->slotXml = std::move (again->slotXml);
                          removed->chainXml = std::move (again->chainXml);
                          removed->parameterValues = again->parameterValues;
                          removed->modulations = again->modulations;
                          removed->slot = *currentSlot;
                      }
                  });
}

juce::String PatchedProcessor::getUndoRemoveName() const
{
    return lastRemoved != nullptr ? lastRemoved->name : juce::String();
}

void PatchedProcessor::undoRemove()
{
    if (undoManager.getUndoDescription() == "Remove rack")
        undo();
    lastRemoved.reset();
}

int PatchedProcessor::restoreRemovedRack (const RemovedRack& removed)
{
    auto order = getRackOrder();

    int slot = removed.slot;
    if (order.contains (slot))
    {
        // That slot was reused since: put the rack back in a free one.
        slot = -1;
        for (int i = 0; i < RackEngine::numSlots && slot < 0; ++i)
            if (! order.contains (i))
                slot = i;
        if (slot < 0)
            return removed.slot;
    }

    const auto oldPrefix = params::slotId (removed.slot, "");
    for (auto* p : AudioProcessor::getParameters())
        if (auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (p))
        {
            auto id = ranged->getParameterID();
            if (! id.startsWith (params::slotId (slot, "")))
                continue;
            const auto oldId = oldPrefix + id.fromFirstOccurrenceOf ("_", false, false);
            if (auto* v = removed.parameterValues.getVarPointer (oldId))
                ranged->setValueNotifyingHost ((float) *v);
        }

    order.insert (juce::jlimit (0, order.size(), removed.displayIndex), slot);
    setRackOrder (order);

    const auto oldFx = "fx" + juce::String (removed.slot) + "_";
    for (auto& a : removed.modulations)
    {
        auto id = a.parameterId;
        if (id.startsWith (oldFx)) id = "fx" + juce::String (slot) + "_" + id.substring (oldFx.length());
        else                       id = params::slotId (slot, "") + id.fromFirstOccurrenceOf ("_", false, false);
        modulation.assign (a.lfo, id, a.depth);
    }
    listeners.call ([] (Listener& l) { l.modulationChanged(); });

    if (removed.chainXml != nullptr)
    {
        clearChain (slot);
        restoreChain (slot, *removed.chainXml);
    }

    if (removed.slotXml != nullptr)
    {
        auto copy = std::make_unique<juce::XmlElement> (*removed.slotXml);
        copy->setAttribute ("index", slot);
        applySlotSnapshot (slot, copy.get());
    }
    return slot;
}

void PatchedProcessor::moveRack (int slot, int newDisplayIndex)
{
    auto order = getRackOrder();
    const int from = order.indexOf (slot);
    if (from < 0)
        return;
    const auto before = order;
    order.move (from, juce::jlimit (0, order.size() - 1, newDisplayIndex));
    if (order == before)
        return;
    setRackOrder (order);
    recordAction ("Move rack", [this, before] { setRackOrder (before); }, [this, order] { setRackOrder (order); });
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

    auto* effects = root->createNewChildElement ("EFFECTS");
    for (int i = 0; i < RackEngine::numSlots; ++i)
        effects->addChildElement (RackState::createChainXml (i, engine.getInserts (i)).release());
    for (int b = 0; b < RackEngine::numBuses; ++b)
        effects->addChildElement (RackState::createChainXml (RackState::busChainBase + b, engine.getBusInserts (b)).release());
    effects->addChildElement (RackState::createChainXml (RackState::masterChainId, engine.getMasterInserts()).release());

    auto* mod = root->createNewChildElement ("MODULATION");
    for (auto& [index, a] : modulation.getAssignments())
    {
        auto* ax = mod->createNewChildElement ("ASSIGN");
        ax->setAttribute ("lfo", a.lfo);
        ax->setAttribute ("param", a.parameterId);
        ax->setAttribute ("depth", (double) a.depth);
    }
    for (int l = 0; l < ModulationEngine::numLfos; ++l)
    {
        juce::StringArray points;
        for (int p = 0; p < ModulationEngine::customPoints; ++p)
            points.add (juce::String (modulation.getCustomPoint (l, p), 3));
        auto* cx = mod->createNewChildElement ("CUSTOM");
        cx->setAttribute ("lfo", l);
        cx->setAttribute ("points", points.joinIntoString (","));
    }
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
    undoManager.clearUndoHistory();   // undo can't step back across a preset or session load
    // Host session state remembers which preset was loaded; preset files themselves don't carry it.
    setCurrentPreset (root.getStringAttribute ("currentPreset"));

    if (auto* paramsXml = root.getChildByName (parameters.state.getType()))
        parameters.replaceState (juce::ValueTree::fromXml (*paramsXml));

    for (int i = 0; i < RackEngine::numSlots; ++i)
    {
        clearSlot (i);
        clearChain (i);
    }
    for (int b = 0; b < RackEngine::numBuses; ++b)
        clearChain (RackState::busChainBase + b);
    clearChain (RackState::masterChainId);

    if (auto* slotsXml = root.getChildByName ("SLOTS"))
        for (auto& entry : RackState::parseSlotsXml (*slotsXml))
            loadPluginIntoSlot (entry.index, entry.description, std::move (entry.pluginState),
                                std::move (entry.originalXml), {});

    modulation.clearAssignments();
    if (auto* mod = root.getChildByName ("MODULATION"))
    {
        for (auto* ax : mod->getChildWithTagNameIterator ("ASSIGN"))
            modulation.assign (ax->getIntAttribute ("lfo"), ax->getStringAttribute ("param"), (float) ax->getDoubleAttribute ("depth", 0.5));
        for (auto* cx : mod->getChildWithTagNameIterator ("CUSTOM"))
        {
            const auto points = juce::StringArray::fromTokens (cx->getStringAttribute ("points"), ",", {});
            for (int p = 0; p < juce::jmin (points.size(), ModulationEngine::customPoints); ++p)
                modulation.setCustomPoint (cx->getIntAttribute ("lfo"), p, points[p].getFloatValue());
        }
    }
    listeners.call ([] (Listener& l) { l.modulationChanged(); });

    if (auto* effects = root.getChildByName ("EFFECTS"))
        for (auto* chainXml : effects->getChildWithTagNameIterator ("CHAIN"))
            restoreChain (chainXml->getIntAttribute ("id", -1), *chainXml);

    listeners.call ([] (Listener& l) { l.rackListChanged(); });
}

void PatchedProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    if (auto xml = createRackXml())
    {
        if (currentPresetPath.isNotEmpty())
            xml->setAttribute ("currentPreset", currentPresetPath);
        copyXmlToBinary (*xml, destData);
    }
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

//==============================================================================
PresetLibrary& PatchedProcessor::getPresetLibrary()
{
    if (presetLibrary == nullptr)
        presetLibrary = std::make_unique<PresetLibrary>();
    return *presetLibrary;
}

void PatchedProcessor::setCurrentPreset (const juce::String& path)
{
    if (currentPresetPath == path)
        return;
    currentPresetPath = path;
    listeners.call ([] (Listener& l) { l.presetsChanged(); });
}

void PatchedProcessor::notifyPresetsChanged()
{
    // A rename or move may have changed where the current preset lives.
    if (currentPresetPath.isNotEmpty() && getPresetLibrary().find (currentPresetPath) == nullptr)
        currentPresetPath = {};
    listeners.call ([] (Listener& l) { l.presetsChanged(); });
}

juce::String PatchedProcessor::getCurrentPresetName() const
{
    return currentPresetPath.isEmpty() ? juce::String()
                                       : currentPresetPath.fromLastOccurrenceOf ("/", false, false)
                                                          .upToLastOccurrenceOf (".", false, false);
}

juce::StringArray PatchedProcessor::getSamplesInUse() const
{
    juce::StringArray files;
    for (int i = 0; i < RackEngine::numSlots; ++i)
        if (auto* s = getSampler (i); s != nullptr && s->getSampleFile() != juce::File())
            files.add (s->getSampleFile().getFullPathName());
    return files;
}

void PatchedProcessor::bringSamplesIntoLibrary()
{
    auto& lib = getPresetLibrary();
    for (int i = 0; i < RackEngine::numSlots; ++i)
        if (auto* s = getSampler (i); s != nullptr && s->getSampleFile().existsAsFile())
        {
            const auto copy = lib.importSample (s->getSampleFile());
            const juce::ScopedLock sl (slotStructureLock);
            s->relinkSampleFile (copy);
        }
}

juce::String PatchedProcessor::savePresetAs (const juce::String& name, const juce::String& folder,
                                             const juce::StringArray& tags)
{
    bringSamplesIntoLibrary();
    auto xml = createRackXml();
    if (xml == nullptr)
        return {};
    const auto path = getPresetLibrary().save (name, folder, tags, *xml);
    if (path.isNotEmpty())
    {
        currentPresetPath = path;
        notifyPresetsChanged();
    }
    return path;
}

bool PatchedProcessor::overwritePreset (const juce::String& path)
{
    bringSamplesIntoLibrary();
    auto xml = createRackXml();
    if (xml == nullptr || ! getPresetLibrary().overwrite (path, *xml))
        return false;
    getPresetLibrary().removeUnusedSamples (getSamplesInUse());
    setCurrentPreset (path);
    return true;
}

bool PatchedProcessor::loadPreset (const juce::String& path)
{
    if (! loadRackPreset (getPresetLibrary().fileFor (path)))
        return false;
    setCurrentPreset (path);
    return true;
}

bool PatchedProcessor::stepPreset (int delta, const juce::StringArray& withinPaths)
{
    juce::StringArray paths = withinPaths;
    if (paths.isEmpty())
        for (auto& p : getPresetLibrary().getPresets())
            paths.add (p.path);
    if (paths.isEmpty())
        return false;

    const int current = paths.indexOf (currentPresetPath);
    int next = current < 0 ? (delta > 0 ? 0 : paths.size() - 1)
                           : (current + delta + paths.size()) % paths.size();
    return loadPreset (paths[next]);
}

//==============================================================================
namespace
{
    /** An undo step whose change has already been made when it is recorded. */
    struct RecordedAction : public juce::UndoableAction
    {
        RecordedAction (std::function<void()> u, std::function<void()> r) : undoFn (std::move (u)), redoFn (std::move (r)) {}
        bool perform() override
        {
            if (std::exchange (firstTime, false))
                return true;   // already done by the caller
            redoFn();
            return true;
        }
        bool undo() override   { undoFn(); return true; }
        int getSizeInUnits() override   { return 10; }

        std::function<void()> undoFn, redoFn;
        bool firstTime = true;
    };
}

void PatchedProcessor::recordAction (const juce::String& name, std::function<void()> undoFn, std::function<void()> redoFn)
{
    if (applyingUndo)
        return;
    if (undoManager.getCurrentTransactionName().isEmpty() && name.isNotEmpty())
        undoManager.setCurrentTransactionName (name);
    undoManager.perform (new RecordedAction (std::move (undoFn), std::move (redoFn)));
}

bool PatchedProcessor::undo()
{
    const juce::ScopedValueSetter<bool> svs (applyingUndo, true);
    return undoManager.undo();
}

bool PatchedProcessor::redo()
{
    const juce::ScopedValueSetter<bool> svs (applyingUndo, true);
    return undoManager.redo();
}

void PatchedProcessor::parameterGestureChanged (int parameterIndex, bool starting)
{
    if (applyingUndo || ! juce::MessageManager::getInstance()->isThisTheMessageThread())
        return;

    auto* p = AudioProcessor::getParameters()[parameterIndex];
    if (p == nullptr)
        return;

    if (starting)
    {
        gestureStartValues[p] = p->getValue();
        return;
    }

    auto it = gestureStartValues.find (p);
    if (it == gestureStartValues.end())
        return;
    const float before = it->second, after = p->getValue();
    gestureStartValues.erase (it);

    if (std::abs (before - after) < 1.0e-6f)
        return;

    recordAction ("Change " + p->getName (40),
                  [p, before] { p->setValueNotifyingHost (before); },
                  [p, after]  { p->setValueNotifyingHost (after); });
}

std::unique_ptr<juce::XmlElement> PatchedProcessor::snapshotSlot (int slot)
{
    const juce::ScopedLock sl (slotStructureLock);
    return RackState::createSlotXml (engine.getSlot (slot));
}

void PatchedProcessor::applySlotSnapshot (int slot, const juce::XmlElement* xml)
{
    if (xml == nullptr)
    {
        clearSlot (slot);
        return;
    }

    juce::XmlElement wrapper ("SLOTS");
    auto* copy = new juce::XmlElement (*xml);
    copy->setAttribute ("index", slot);
    wrapper.addChildElement (copy);

    for (auto& entry : RackState::parseSlotsXml (wrapper))
    {
        // A sampler changing into a sampler is updated in place, so its editor stays open.
        if (auto* sampler = getSampler (slot); sampler != nullptr && SamplerInstrument::isSamplerDescription (entry.description))
        {
            {
                const juce::ScopedLock sl (slotStructureLock);
                sampler->setStateInformation (entry.pluginState.getData(), (int) entry.pluginState.getSize());
            }
            listeners.call ([slot] (Listener& l) { l.slotChanged (slot); });
            continue;
        }
        loadPluginIntoSlot (entry.index, entry.description, std::move (entry.pluginState), std::move (entry.originalXml), {});
    }
}

void PatchedProcessor::performSlotChange (int slot, const juce::String& name, std::function<void()> change)
{
    std::shared_ptr<juce::XmlElement> before (snapshotSlot (slot).release());
    change();
    auto after = std::make_shared<std::unique_ptr<juce::XmlElement>>();
    recordAction (name,
                  [this, slot, before, after]
                  {
                      *after = snapshotSlot (slot);   // whatever the change led to, including slow async loads
                      applySlotSnapshot (slot, before.get());
                  },
                  [this, slot, after] { applySlotSnapshot (slot, after->get()); });
}

bool PatchedProcessor::loadStateFileIntoSlot (int slot, const juce::File& file, juce::String& message)
{
    auto* plugin = engine.getSlot (slot).getPlugin();
    if (plugin == nullptr || getSampler (slot) != nullptr)
    {
        message = plugin == nullptr ? "Load a plugin into this rack first, then drop its preset file on it."
                                    : "Sampler racks take audio files, not plugin presets.";
        return false;
    }

    const auto parsed = pluginstate::parse (file);
    if (! pluginstate::apply (*plugin, parsed, message, true))
        return false;

    bool ok = false;
    beginUndoStep();
    performSlotChange (slot, "Load " + file.getFileName(), [&]
    {
        engine.getSlot (slot).withAudioPaused ([&] { ok = pluginstate::apply (*plugin, parsed, message); });
    });
    return ok;
}

bool PatchedProcessor::loadStateFileIntoInsert (int chainId, int position, const juce::File& file, juce::String& message)
{
    auto* chain = getChain (chainId);
    auto* plugin = chain != nullptr ? chain->getInsert (position).getPlugin() : nullptr;
    if (plugin == nullptr)
    {
        message = "Load an effect into this slot first, then drop its preset file on it.";
        return false;
    }

    const auto parsed = pluginstate::parse (file);
    if (! pluginstate::apply (*plugin, parsed, message, true))
        return false;

    beginUndoStep();
    auto before = snapshotChain (chainId);
    bool ok = false;
    chain->getInsert (position).withAudioPaused ([&] { ok = pluginstate::apply (*plugin, parsed, message); });
    recordChainChange (chainId, "Load " + file.getFileName(), std::move (before));
    return ok;
}

bool PatchedProcessor::loadFstIntoChain (int chainId, int position, const juce::File& file, juce::String& message)
{
    auto* chain = getChain (chainId);
    if (chain == nullptr)
        return false;

    auto entries = pluginstate::parseFstAll (file);
    if (entries.empty())
    {
        message = "No plugins found in " + file.getFileName();
        return false;
    }

    // Empty inserts to fill, in chain order, starting at the one it was dropped on.
    juce::Array<int> free;
    auto isFree = [chain] (int p) { auto& i = chain->getInsert (p); return ! i.hasPlugin() && i.missingPluginXml == nullptr; };
    if (juce::isPositiveAndBelow (position, EffectChain::numInserts) && isFree (position))
        for (int p = position; p < EffectChain::numInserts; ++p)
            if (isFree (p)) free.add (p);
    for (int p = 0; p < EffectChain::numInserts; ++p)
        if (isFree (p)) free.addIfNotAlreadyThere (p);

    juce::StringArray loaded, notFound, unreadable;
    struct Job { int position; juce::PluginDescription desc; std::shared_ptr<pluginstate::Parsed> state; };
    std::vector<Job> jobs;

    for (auto& entry : entries)
    {
        auto shownName = entry.displayName.fromFirstOccurrenceOf (" - ", false, false);   // "Waves - S1 Imager" -> "S1 Imager"
        if (shownName.isEmpty())
            shownName = entry.pluginName.isNotEmpty() ? entry.pluginName : entry.displayName;

        if (! entry.ok())
        {
            unreadable.add (shownName.isNotEmpty() ? shownName : juce::String ("an FL plugin"));
            continue;
        }

        auto desc = host.findForState (entry.vst3Guid, entry.vst2UniqueId, entry.pluginPath,
                                       { shownName, entry.pluginName, entry.displayName });
        if (! desc)
        {
            notFound.add (shownName);
            continue;
        }
        if ((int) jobs.size() >= free.size())
        {
            notFound.add (shownName + " (no free insert)");
            continue;
        }

        jobs.push_back ({ free[(int) jobs.size()], *desc, std::make_shared<pluginstate::Parsed> (std::move (entry)) });
        loaded.add (shownName);
    }

    if (! jobs.empty())
    {
        beginUndoStep ("Load " + file.getFileName());
        auto before = snapshotChain (chainId);

        for (auto& job : jobs)
        {
            host.noteUsed (job.desc);
            // The saved settings go in before the effect joins the audio path, the way a
            // DAW restores a project: no audio runs through it while its state changes.
            loadEffectInternal (chainId, job.position, job.desc, {}, nullptr, {},
                [state = job.state] (juce::AudioPluginInstance& plugin)
                {
                    juce::String applyMessage;
                    pluginstate::apply (plugin, *state, applyMessage);   // best effort: the plugin stays loaded either way
                });
        }
        recordChainChange (chainId, "Load " + file.getFileName(), std::move (before));
    }

    message = loaded.isEmpty() ? juce::String() : "Loading " + loaded.joinIntoString (", ");
    if (! notFound.isEmpty())
        message << (message.isEmpty() ? "" : ". ") << "Not found here: " << notFound.joinIntoString (", ");
    if (! unreadable.isEmpty())
        message << (message.isEmpty() ? "" : ". ") << "FL's own plugins can't load: " << unreadable.joinIntoString (", ");
    return ! jobs.empty();
}

void PatchedProcessor::recordSamplerEdit (int slot, const juce::String& name, std::unique_ptr<juce::XmlElement> beforeXml)
{
    std::shared_ptr<juce::XmlElement> before (beforeXml.release());
    auto after = std::make_shared<std::unique_ptr<juce::XmlElement>>();
    beginUndoStep (name);
    recordAction (name,
                  [this, slot, before, after] { *after = snapshotSlot (slot); applySlotSnapshot (slot, before.get()); },
                  [this, slot, after] { applySlotSnapshot (slot, after->get()); });
}

std::unique_ptr<juce::XmlElement> PatchedProcessor::snapshotChain (int chainId)
{
    auto* chain = getChain (chainId);
    if (chain == nullptr)
        return nullptr;
    const juce::ScopedLock sl (slotStructureLock);
    return RackState::createChainXml (chainId, *chain);
}

void PatchedProcessor::applyChainSnapshot (int chainId, const juce::XmlElement* xml)
{
    clearChain (chainId);
    if (xml != nullptr)
        restoreChain (chainId, *xml);
}

void PatchedProcessor::recordChainChange (int chainId, const juce::String& name, std::unique_ptr<juce::XmlElement> beforeXml)
{
    std::shared_ptr<juce::XmlElement> before (beforeXml.release());
    auto after = std::make_shared<std::unique_ptr<juce::XmlElement>>();
    recordAction (name,
                  [this, chainId, before, after] { *after = snapshotChain (chainId); applyChainSnapshot (chainId, before.get()); },
                  [this, chainId, after] { applyChainSnapshot (chainId, after->get()); });
}

std::vector<ModulationEngine::AssignmentInfo> PatchedProcessor::snapshotModulation() const
{
    std::vector<ModulationEngine::AssignmentInfo> result;
    for (auto& [index, a] : modulation.getAssignments())
        result.push_back (a);
    return result;
}

void PatchedProcessor::applyModulationSnapshot (const std::vector<ModulationEngine::AssignmentInfo>& list)
{
    modulation.clearAssignments();
    for (auto& a : list)
        modulation.assign (a.lfo, a.parameterId, a.depth);
    listeners.call ([] (Listener& l) { l.modulationChanged(); });
}

void PatchedProcessor::recordModulationChange (const juce::String& name, std::vector<ModulationEngine::AssignmentInfo> before)
{
    auto after = snapshotModulation();
    recordAction (name,
                  [this, before] { applyModulationSnapshot (before); },
                  [this, after]  { applyModulationSnapshot (after); });
}

} // namespace patched

//==============================================================================
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new patched::PatchedProcessor();
}

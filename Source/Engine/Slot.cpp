#include "Slot.h"

namespace patched
{

bool SlotParams::isComplete() const noexcept
{
    for (auto* p : { gainDb, pan, mute, solo, keyLow, keyHigh, envOn, attack, release, toMaster })
        if (p == nullptr)
            return false;
    for (auto* p : sends)
        if (p == nullptr)
            return false;
    return true;
}

Slot::Slot (int slotIndex) : index (slotIndex) {}

Slot::~Slot()
{
    // Plugins must be destroyed on the message thread; the engine takes them
    // out before the slot goes away, so this only fires in tests.
    plugin.reset();
}

void Slot::setParams (const SlotParams& p)
{
    jassert (p.isComplete());
    params = p;
}

void Slot::prepare (double newSampleRate, int maximumBlockSize)
{
    sampleRate = newSampleRate;
    maxBlockSize = juce::jmax (1, maximumBlockSize);

    envelope.setSampleRate (sampleRate);
    envelope.reset();
    heldNotes = 0;
    sustainPedalDown = false;
    gateOffPending = false;


    const juce::SpinLock::ScopedLockType lock (audioLock);

    if (plugin != nullptr)
    {
        plugin->setRateAndBufferSizeDetails (sampleRate, maxBlockSize);
        plugin->prepareToPlay (sampleRate, maxBlockSize);
        scratch.setSize (juce::jmax (2, plugin->getTotalNumInputChannels(), plugin->getTotalNumOutputChannels()),
                         maxBlockSize);
    }
}

void Slot::releaseResources()
{
    const juce::SpinLock::ScopedLockType lock (audioLock);

    if (plugin != nullptr)
        plugin->releaseResources();
}

std::unique_ptr<juce::AudioPluginInstance> Slot::setPlugin (std::unique_ptr<juce::AudioPluginInstance> newPlugin)
{
    JUCE_ASSERT_MESSAGE_THREAD

    juce::AudioBuffer<float> newScratch;

    // Everything that can allocate or take time happens before the lock.
    if (newPlugin != nullptr)
    {
        // Only the main stereo output is used, so leave extra outputs and inputs as the
        // plugin set them, the way DAWs do. Turning on every bus made some plugins crash.
        auto layout = newPlugin->getBusesLayout();
        if (layout.outputBuses.size() > 0 && layout.outputBuses.getReference (0) != juce::AudioChannelSet::stereo())
        {
            auto stereo = layout;
            stereo.outputBuses.getReference (0) = juce::AudioChannelSet::stereo();
            if (newPlugin->checkBusesLayoutSupported (stereo))
                newPlugin->setBusesLayout (stereo);
        }
        newPlugin->setRateAndBufferSizeDetails (sampleRate, maxBlockSize);
        newPlugin->prepareToPlay (sampleRate, maxBlockSize);
        newScratch.setSize (juce::jmax (2, newPlugin->getTotalNumInputChannels(), newPlugin->getTotalNumOutputChannels()),
                            maxBlockSize);
        missingPluginXml.reset();
    }

    {
        const juce::SpinLock::ScopedLockType lock (audioLock);
        std::swap (plugin, newPlugin);
        std::swap (scratch, newScratch);
        occupied.store (plugin != nullptr, std::memory_order_release);
        envelope.reset();
        heldNotes = 0;
        gateOffPending = false;
    }

    if (newPlugin != nullptr)
        newPlugin->releaseResources();

    return newPlugin; // the old plugin, now outside the audio path
}

juce::String Slot::getDisplayName() const
{
    if (plugin != nullptr)
        return plugin->getName();

    if (missingPluginXml != nullptr)
        return missingPluginXml->getStringAttribute ("name") + " (missing)";

    return "Empty";
}

bool Slot::acceptsNote (int note) const noexcept
{
    const int kLo = (int) params.keyLow->load(), kHi = (int) params.keyHigh->load();
    return note >= juce::jmin (kLo, kHi) && note <= juce::jmax (kLo, kHi);
}

bool Slot::isSoloed() const noexcept
{
    return params.solo->load() > 0.5f;
}

bool Slot::isAudible (bool anySoloed) const noexcept
{
    if (params.mute->load() > 0.5f)
        return false;
    return ! anySoloed || isSoloed();
}

void Slot::refreshEnvelopeParameters() noexcept
{
    Ahdsr::Parameters p;
    p.attack  = params.attack->load();
    p.hold    = 0.0f;
    p.decay   = 0.0f;
    p.sustain = 1.0f;
    p.release = params.release->load();
    envelope.setParameters (p);
}

void Slot::updateEnvelopeGate (const juce::MidiMessage& m) noexcept
{
    if (m.isNoteOn())
    {
        if (heldNotes++ == 0 || gateOffPending)
            envelope.noteOn();
        gateOffPending = false;
    }
    else if (m.isNoteOff())
    {
        heldNotes = juce::jmax (0, heldNotes - 1);
        if (heldNotes == 0)
        {
            if (sustainPedalDown)
                gateOffPending = true;
            else
                envelope.noteOff();
        }
    }
    else if (m.isSustainPedalOn())
    {
        sustainPedalDown = true;
    }
    else if (m.isSustainPedalOff())
    {
        sustainPedalDown = false;
        if (gateOffPending)
        {
            gateOffPending = false;
            envelope.noteOff();
        }
    }
    else if (m.isAllNotesOff() || m.isAllSoundOff())
    {
        heldNotes = 0;
        gateOffPending = false;
        envelope.noteOff();
    }
}

void Slot::render (juce::MidiBuffer& routedMidi, juce::AudioBuffer<float>& output, bool& rendered) noexcept
{
    rendered = false;
    const juce::SpinLock::ScopedTryLockType lock (audioLock);

    const int numSamples = output.getNumSamples();

    if (! lock.isLocked() || plugin == nullptr || numSamples > scratch.getNumSamples())
    {
        cpuLoad.store (0.0f, std::memory_order_relaxed);
        return;
    }

    refreshEnvelopeParameters();

    // Gate events are read before the plugin runs, because the plugin may
    // rewrite the MIDI buffer it is given.
    struct GateEvent { int position; juce::MidiMessage message; };
    std::array<GateEvent, 64> gateEvents;
    int numGateEvents = 0;

    for (const auto metadata : routedMidi)
    {
        auto m = metadata.getMessage();
        if ((m.isNoteOnOrOff() || m.isSustainPedalOn() || m.isSustainPedalOff()
             || m.isAllNotesOff() || m.isAllSoundOff())
            && numGateEvents < (int) gateEvents.size())
        {
            gateEvents[(size_t) numGateEvents++] = { metadata.samplePosition, m };
        }
    }

    juce::AudioBuffer<float> block (scratch.getArrayOfWritePointers(), scratch.getNumChannels(), numSamples);
    block.clear();

    const auto startTicks = juce::Time::getHighResolutionTicks();
    plugin->processBlock (block, routedMidi);
    latency.store (juce::jmax (0, plugin->getLatencySamples()), std::memory_order_relaxed);
    const double seconds = juce::Time::highResolutionTicksToSeconds (juce::Time::getHighResolutionTicks() - startTicks);
    const float load = (float) (seconds * sampleRate / juce::jmax (1, numSamples));
    const float previous = cpuLoad.load (std::memory_order_relaxed);
    cpuLoad.store (previous + 0.1f * (load - previous), std::memory_order_relaxed);

    if (params.envOn->load() < 0.5f)
    {
        // Envelope off: the plugin's own envelopes shape the sound. Keep the gate
        // state current so switching the envelope on mid-note behaves.
        for (int i = 0; i < numGateEvents; ++i)
            updateEnvelopeGate (gateEvents[(size_t) i].message);
        numGateEvents = 0;
        envelopeBypassed = true;
    }
    else if (envelopeBypassed)
    {
        envelopeBypassed = false;
        if (heldNotes > 0) { envelope.reset(); envelope.noteOn(); }
    }

    // Amp envelope, split at each gate event for sample accuracy.
    int position = 0;
    if (! envelopeBypassed)
    {
    for (int i = 0; i < numGateEvents; ++i)
    {
        const int eventPos = juce::jlimit (position, numSamples, gateEvents[(size_t) i].position);
        envelope.applyTo (block, position, eventPos - position);
        updateEnvelopeGate (gateEvents[(size_t) i].message);
        position = eventPos;
    }
    envelope.applyTo (block, position, numSamples - position);
    }

    // Hand the pre-fader stereo signal to the channel strip.
    const int numOut = juce::jmin (block.getNumChannels(), juce::jmax (1, plugin->getTotalNumOutputChannels()));
    output.copyFrom (0, 0, block, 0, 0, numSamples);
    output.copyFrom (1, 0, block, numOut > 1 ? 1 : 0, 0, numSamples);
    rendered = true;
}

} // namespace patched

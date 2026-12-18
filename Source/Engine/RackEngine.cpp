#include "RackEngine.h"

namespace patched
{

RackEngine::RackEngine()
{
    for (int i = 0; i < numSlots; ++i)
    {
        slots[(size_t) i] = std::make_unique<Slot> (i);
        routed[(size_t) i].ensureSize (4096);
    }
}

RackEngine::~RackEngine() = default;

void RackEngine::setParams (int slotIndex, const SlotParams& params)
{
    getSlot (slotIndex).setParams (params);
}

void RackEngine::setEngineParams (std::atomic<float>* layerMode, std::atomic<float>* masterGainDb)
{
    layerModeParam = layerMode;
    masterGainParam = masterGainDb;
}

void RackEngine::setBusReturnParam (int bus, std::atomic<float>* returnGainDb)
{
    buses[(size_t) bus].returnParam = returnGainDb;
}

void RackEngine::prepare (double newSampleRate, int maximumBlockSize)
{
    sampleRate = newSampleRate;
    maxBlockSize = maximumBlockSize;
    masterGain.reset (sampleRate, 0.02);
    router.reset();

    for (auto& s : slots)
        s->prepare (sampleRate, maximumBlockSize);

    for (auto& c : channels)
    {
        c.buffer.setSize (2, maximumBlockSize);
        c.inserts->prepare (sampleRate, maximumBlockSize);
        c.left.reset (sampleRate, 0.02);
        c.right.reset (sampleRate, 0.02);
        c.align.allocate (maxAlignment);
        for (auto& g : c.sendGains)
            g.reset (sampleRate, 0.02);
    }

    for (auto& b : buses)
    {
        b.buffer.setSize (2, maximumBlockSize);
        b.inserts->prepare (sampleRate, maximumBlockSize);
        b.returnGain.reset (sampleRate, 0.02);
        b.align.allocate (maxAlignment);
    }

    directAlign.allocate (maxAlignment);
    masterInserts.prepare (sampleRate, maximumBlockSize);
}

void RackEngine::releaseResources()
{
    for (auto& s : slots)
        s->releaseResources();
    for (auto& c : channels)
        c.inserts->releaseResources();
    for (auto& b : buses)
        b.inserts->releaseResources();
    masterInserts.releaseResources();
}

LayerMode RackEngine::currentLayerMode() const noexcept
{
    if (layerModeParam == nullptr)
        return LayerMode::all;
    return (LayerMode) juce::jlimit (0, 2, (int) layerModeParam->load());
}

void RackEngine::routeMidi (const juce::MidiBuffer& input) noexcept
{
    for (auto& b : routed)
        b.clear();

    const auto mode = currentLayerMode();

    for (const auto metadata : input)
    {
        const auto& m = metadata.getMessage();
        const int pos = metadata.samplePosition;

        LayerRouter::SlotMask targets = 0;

        if (m.isNoteOn())
        {
            LayerRouter::SlotMask eligible = 0;
            for (int i = 0; i < numSlots; ++i)
            {
                const auto& slot = getSlot (i);
                if (slot.hasPlugin() && slot.acceptsNote (m.getNoteNumber()))
                    eligible |= LayerRouter::SlotMask (1) << i;
            }
            targets = router.noteOn (m.getChannel(), m.getNoteNumber(), eligible, mode);
        }
        else if (m.isNoteOff())
        {
            targets = router.noteOff (m.getChannel(), m.getNoteNumber());
        }
        else
        {
            // Pitch bend, mod wheel, sustain, aftertouch and the rest go to every slot.
            targets = ~LayerRouter::SlotMask (0);
        }

        for (int i = 0; i < numSlots; ++i)
            if (LayerRouter::contains (targets, i))
                addRouted (i, m, pos);
    }
}

void RackEngine::addRouted (int slot, const juce::MidiMessage& m, int pos) noexcept
{
    if (! m.isNoteOnOrOff())
    {
        routed[(size_t) slot].addEvent (m, pos);
        return;
    }

    auto& shift = heldShift[(size_t) slot][(size_t) juce::jlimit (0, 15, m.getChannel() - 1)][(size_t) m.getNoteNumber()];
    int semitones = 0;
    if (m.isNoteOn())
    {
        const auto* oct = getSlot (slot).getParams().octave;
        semitones = oct != nullptr ? 12 * juce::roundToInt (oct->load (std::memory_order_relaxed)) : 0;
        shift = (juce::int8) (semitones + 1);   // stored +1 so 0 means "not held"
    }
    else
    {
        semitones = shift != 0 ? shift - 1 : 0;
        shift = 0;
    }

    const int note = m.getNoteNumber() + semitones;
    if (note < 0 || note > 127)
        return;   // shifted off the end of the keyboard
    if (semitones == 0)
    {
        routed[(size_t) slot].addEvent (m, pos);
        return;
    }
    auto shifted = m;
    shifted.setNoteNumber (note);
    routed[(size_t) slot].addEvent (shifted, pos);
}

static float dbToGain (std::atomic<float>* p, float fallbackDb = 0.0f) noexcept
{
    const float db = p != nullptr ? p->load (std::memory_order_relaxed) : fallbackDb;
    return juce::Decibels::decibelsToGain (db, -60.0f);
}

void RackEngine::process (juce::AudioBuffer<float>& buffer, const juce::MidiBuffer& midi) noexcept
{
    juce::ScopedNoDenormals noDenormals;

    const int numSamples = buffer.getNumSamples();
    buffer.clear();
    routeMidi (midi);

    if (numSamples > maxBlockSize || buffer.getNumChannels() == 0)
        return;

    bool anySoloed = false;
    for (auto& s : slots)
        anySoloed = anySoloed || (s->hasPlugin() && s->isSoloed());

    for (auto& b : buses)
        b.buffer.clear (0, numSamples);

    float* outL = buffer.getWritePointer (0);
    float* outR = buffer.getWritePointer (buffer.getNumChannels() > 1 ? 1 : 0);
    const bool monoOut = buffer.getNumChannels() == 1;

    // Latency compensation: every rack is held back to match the slowest one
    // (its instrument plus its effects), so layers stay in time with each other.
    std::array<int, numSlots> rackLatency {};
    int slowestRack = 0;
    for (int i = 0; i < numSlots; ++i)
    {
        if (! slots[(size_t) i]->hasPlugin())
            continue;
        rackLatency[(size_t) i] = slots[(size_t) i]->getLatency() + channels[(size_t) i].inserts->getLatency();
        slowestRack = juce::jmax (slowestRack, rackLatency[(size_t) i]);
    }
    slowestRack = juce::jmin (slowestRack, maxAlignment);

    int slowestBus = 0;
    for (auto& b : buses)
        slowestBus = juce::jmax (slowestBus, b.inserts->getLatency());
    slowestBus = juce::jmin (slowestBus, maxAlignment);

    for (int i = 0; i < numSlots; ++i)
    {
        auto& slot = *slots[(size_t) i];
        auto& ch = channels[(size_t) i];

        if (! slot.hasPlugin())
        {
            slot.setPeakLevel (0.0f);
            continue;
        }

        juce::AudioBuffer<float> chan (ch.buffer.getArrayOfWritePointers(), 2, numSamples);
        bool rendered = false;
        slot.render (routed[(size_t) i], chan, rendered);
        if (! rendered)
        {
            slot.setPeakLevel (0.0f);
            continue;
        }

        ch.inserts->process (chan, numSamples);
        ch.align.process (chan.getWritePointer (0), chan.getWritePointer (1), numSamples,
                          slowestRack - rackLatency[(size_t) i]);

        // Fader and equal-power pan, normalised so the centre is unity gain.
        const auto& p = slot.getParams();
        const bool audible = slot.isAudible (anySoloed);
        const float gain = audible ? dbToGain (p.gainDb) : 0.0f;
        const float angle = (juce::jlimit (-1.0f, 1.0f, p.pan->load()) + 1.0f) * juce::MathConstants<float>::pi * 0.25f;
        ch.left.setTargetValue  (gain * std::cos (angle) * juce::MathConstants<float>::sqrt2);
        ch.right.setTargetValue (gain * std::sin (angle) * juce::MathConstants<float>::sqrt2);

        float* l = chan.getWritePointer (0);
        float* r = chan.getWritePointer (1);
        for (int n = 0; n < numSamples; ++n)
        {
            l[n] *= ch.left.getNextValue();
            r[n] *= ch.right.getNextValue();
        }

        slot.setPeakLevel (juce::jmax (chan.getMagnitude (0, 0, numSamples), chan.getMagnitude (1, 0, numSamples)));

        // Post-fader sends.
        for (int b = 0; b < numBuses; ++b)
        {
            auto& g = ch.sendGains[(size_t) b];
            g.setTargetValue (dbToGain (p.sends[(size_t) b], -60.0f));
            if (! g.isSmoothing() && g.getTargetValue() <= 0.0f)
                continue;

            auto& bus = buses[(size_t) b].buffer;
            for (int c = 0; c < 2; ++c)
                bus.addFromWithRamp (c, 0, chan.getReadPointer (c), numSamples, g.getCurrentValue(), g.getTargetValue());
            g.skip (numSamples);
        }

        if (p.toMaster->load() > 0.5f)
        {
            if (monoOut)
                for (int n = 0; n < numSamples; ++n)
                    outL[n] += 0.5f * (l[n] + r[n]);
            else
            {
                juce::FloatVectorOperations::add (outL, l, numSamples);
                juce::FloatVectorOperations::add (outR, r, numSamples);
            }
        }
    }

    // The direct sum waits for the slowest bus so sends and dry stay together.
    directAlign.process (outL, monoOut ? nullptr : outR, numSamples, slowestBus);

    // Shared send buses: their own inserts, then back into the master.
    for (auto& b : buses)
    {
        juce::AudioBuffer<float> busBlock (b.buffer.getArrayOfWritePointers(), 2, numSamples);
        const int busLatency = b.inserts->getLatency();
        b.inserts->process (busBlock, numSamples);
        b.align.process (busBlock.getWritePointer (0), busBlock.getWritePointer (1), numSamples,
                         slowestBus - busLatency);
        b.returnGain.setTargetValue (dbToGain (b.returnParam));
        b.returnGain.applyGain (busBlock, numSamples);
        b.peak.push (juce::jmax (busBlock.getMagnitude (0, 0, numSamples), busBlock.getMagnitude (1, 0, numSamples)));

        juce::FloatVectorOperations::add (outL, busBlock.getReadPointer (0), numSamples);
        if (! monoOut)
            juce::FloatVectorOperations::add (outR, busBlock.getReadPointer (1), numSamples);
    }

    if (! monoOut)
        masterInserts.process (buffer, numSamples);

    totalLatency.store (slowestRack + slowestBus + (monoOut ? 0 : masterInserts.getLatency()), std::memory_order_relaxed);

    masterGain.setTargetValue (masterGainParam != nullptr ? dbToGain (masterGainParam) : 1.0f);
    masterGain.applyGain (buffer, numSamples);

    float mp = 0.0f;
    for (int c = 0; c < buffer.getNumChannels(); ++c)
        mp = juce::jmax (mp, buffer.getMagnitude (c, 0, numSamples));
    masterPeak.push (mp);
}

} // namespace patched

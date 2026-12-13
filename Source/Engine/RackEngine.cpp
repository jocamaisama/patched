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

void RackEngine::prepare (double newSampleRate, int maximumBlockSize)
{
    sampleRate = newSampleRate;
    maxBlockSize = maximumBlockSize;
    masterGain.reset (sampleRate, 0.02);
    router.reset();

    for (auto& s : slots)
        s->prepare (sampleRate, maximumBlockSize);
}

void RackEngine::releaseResources()
{
    for (auto& s : slots)
        s->releaseResources();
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
                if (slot.hasPlugin() && slot.acceptsNote (m.getNoteNumber(), m.getVelocity()))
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
                routed[(size_t) i].addEvent (m, pos);
    }
}

void RackEngine::process (juce::AudioBuffer<float>& buffer, const juce::MidiBuffer& midi) noexcept
{
    juce::ScopedNoDenormals noDenormals;

    buffer.clear();
    routeMidi (midi);

    bool anySoloed = false;
    for (auto& s : slots)
        anySoloed = anySoloed || s->isSoloed();

    for (int i = 0; i < numSlots; ++i)
        slots[(size_t) i]->render (routed[(size_t) i], buffer, anySoloed);

    const float target = masterGainParam != nullptr
                           ? juce::Decibels::decibelsToGain (masterGainParam->load(), -60.0f)
                           : 1.0f;
    masterGain.setTargetValue (target);
    masterGain.applyGain (buffer, buffer.getNumSamples());
}

} // namespace patched

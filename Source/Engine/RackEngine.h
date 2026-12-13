#pragma once

#include <array>
#include <memory>
#include "LayerRouter.h"
#include "Slot.h"
#include "EffectChain.h"

namespace patched
{

/** The audio heart of PATCHED: routes incoming MIDI to the slots, renders each
    slot, and sums them into the output with a master gain.

    process() is real-time safe. Everything else is message-thread only.
*/
class RackEngine
{
public:
    static constexpr int numSlots = 16;
    static constexpr int numBuses = 4;   // shared send buses A-D

    RackEngine();
    ~RackEngine();

    /** Must be called once, before prepare(). */
    void setParams (int slotIndex, const SlotParams& params);
    void setEngineParams (std::atomic<float>* layerMode, std::atomic<float>* masterGainDb);
    void setBusReturnParam (int bus, std::atomic<float>* returnGainDb);

    void prepare (double sampleRate, int maximumBlockSize);
    void releaseResources();

    void process (juce::AudioBuffer<float>& buffer, const juce::MidiBuffer& midi) noexcept;

    Slot& getSlot (int i) noexcept               { return *slots[(size_t) i]; }
    const Slot& getSlot (int i) const noexcept   { return *slots[(size_t) i]; }

    EffectChain& getInserts (int slot) noexcept       { return *channels[(size_t) slot].inserts; }
    EffectChain& getBusInserts (int bus) noexcept     { return *buses[(size_t) bus].inserts; }
    EffectChain& getMasterInserts() noexcept          { return masterInserts; }
    float getBusPeak (int bus) const noexcept         { return buses[(size_t) bus].peak.load (std::memory_order_relaxed); }
    float getMasterPeak() const noexcept              { return masterPeak.load (std::memory_order_relaxed); }

    double getSampleRate() const noexcept   { return sampleRate; }
    int getMaxBlockSize() const noexcept    { return maxBlockSize; }

    /** Splits one block of MIDI into per-slot buffers. Public so tests can check routing. */
    void routeMidi (const juce::MidiBuffer& input) noexcept;
    const juce::MidiBuffer& getRoutedMidi (int slot) const noexcept   { return routed[(size_t) slot]; }

    LayerRouter& getRouter() noexcept   { return router; }

private:
    LayerMode currentLayerMode() const noexcept;

    struct Channel
    {
        juce::AudioBuffer<float> buffer;
        std::unique_ptr<EffectChain> inserts = std::make_unique<EffectChain>();
        juce::SmoothedValue<float> left, right;
        std::array<juce::SmoothedValue<float>, numBuses> sendGains;
    };

    struct Bus
    {
        juce::AudioBuffer<float> buffer;
        std::unique_ptr<EffectChain> inserts = std::make_unique<EffectChain>();
        std::atomic<float>* returnParam = nullptr;
        juce::SmoothedValue<float> returnGain;
        std::atomic<float> peak { 0.0f };
    };

    std::array<std::unique_ptr<Slot>, numSlots> slots;
    std::array<Channel, numSlots> channels;
    std::array<Bus, numBuses> buses;
    EffectChain masterInserts;
    std::atomic<float> masterPeak { 0.0f };
    std::array<juce::MidiBuffer, numSlots> routed;
    LayerRouter router;

    std::atomic<float>* layerModeParam = nullptr;
    std::atomic<float>* masterGainParam = nullptr;
    juce::SmoothedValue<float> masterGain;

    double sampleRate = 44100.0;
    int maxBlockSize = 512;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (RackEngine)
};

} // namespace patched

#pragma once

#include <array>
#include <memory>
#include "LayerRouter.h"
#include "Slot.h"
#include "PeakMeter.h"
#include "EffectChain.h"
#include "LatencyDelay.h"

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
    float getBusPeak (int bus) const noexcept         { return buses[(size_t) bus].peak.getLast(); }
    float getMasterPeak() const noexcept              { return masterPeak.getLast(); }
    /** Loudest peak since the last call, for meters. */
    float takeBusPeak (int bus) noexcept              { return buses[(size_t) bus].peak.take(); }
    float takeMasterPeak() noexcept                   { return masterPeak.take(); }

    /** Total delay PATCHED adds after lining everything up, in samples, as of the
        last block. The processor reports this to the host. Any thread. */
    int getTotalLatency() const noexcept    { return totalLatency.load (std::memory_order_relaxed); }

    /** The longest delay that is lined up between racks, and between buses. */
    static constexpr int maxAlignment = 32767;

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
        LatencyDelay align;   // holds this rack back so it lines up with the slowest rack
    };

    struct Bus
    {
        juce::AudioBuffer<float> buffer;
        std::unique_ptr<EffectChain> inserts = std::make_unique<EffectChain>();
        std::atomic<float>* returnParam = nullptr;
        juce::SmoothedValue<float> returnGain;
        PeakMeter peak;
        LatencyDelay align;   // holds this bus back so it lines up with the slowest bus
    };

    std::array<std::unique_ptr<Slot>, numSlots> slots;
    std::array<Channel, numSlots> channels;
    std::array<Bus, numBuses> buses;
    EffectChain masterInserts;
    PeakMeter masterPeak;
    LatencyDelay directAlign;   // the racks' direct-to-master sum, lined up with the bus returns
    std::atomic<int> totalLatency { 0 };
    std::array<juce::MidiBuffer, numSlots> routed;
    LayerRouter router;
    /** The octave shift each held note was started with, so its note-off matches
        even if the octave changes while the key is down. [slot][channel][note]: 0 = not held, else shift + 1. */
    std::array<std::array<std::array<juce::int8, 128>, 16>, numSlots> heldShift {};
    void addRouted (int slot, const juce::MidiMessage&, int samplePosition) noexcept;

    std::atomic<float>* layerModeParam = nullptr;
    std::atomic<float>* masterGainParam = nullptr;
    juce::SmoothedValue<float> masterGain;

    double sampleRate = 44100.0;
    int maxBlockSize = 512;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (RackEngine)
};

} // namespace patched

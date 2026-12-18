#pragma once

#include <array>
#include <atomic>
#include <memory>
#include <juce_audio_processors/juce_audio_processors.h>
#include "LatencyDelay.h"

namespace patched
{

/** One insert position: a hosted effect plugin with bypass and dry/wet. */
class InsertSlot
{
public:
    InsertSlot() = default;

    void prepare (double sampleRate, int maxBlockSize);
    void releaseResources();

    /** Message thread. Returns the previous plugin so it is destroyed outside the audio lock. */
    std::unique_ptr<juce::AudioPluginInstance> setPlugin (std::unique_ptr<juce::AudioPluginInstance>);
    juce::AudioPluginInstance* getPlugin() const noexcept   { return plugin.get(); }
    bool hasPlugin() const noexcept                         { return occupied.load (std::memory_order_acquire); }

    std::atomic<bool> bypassed { false };
    std::atomic<float> mix { 1.0f };   // 0 = dry, 1 = wet
    /** Optional: the LFO-modulated mix to use instead of `mix` (set once at start-up). */
    std::atomic<float>* mixEffective = nullptr;

    /** Saved data of an effect that could not be loaded here, kept for re-saving. */
    std::unique_ptr<juce::XmlElement> missingPluginXml;

    /** Where this effect's window was last placed: "plugin name|x y w h". Message thread. */
    juce::String windowBounds;

    /** Processes stereo audio in place (wet/dry applied). Returns false if nothing ran. */
    bool process (juce::AudioBuffer<float>& stereo, int numSamples) noexcept;

    /** Processes `source` into `dest` (fully wet if mix is 1), for parallel chains.
        The result is delayed so it comes out `alignTo` samples late in total. */
    bool processInto (const juce::AudioBuffer<float>& source, juce::AudioBuffer<float>& dest, int numSamples, int alignTo = 0) noexcept;

    /** Message thread: runs `fn` while the audio thread is kept out of this plugin
        (the insert passes audio through untouched meanwhile). For loading a saved
        state: some plugins crash if their state changes mid-block. */
    template <typename Fn>
    void withAudioPaused (Fn&& fn)
    {
        const juce::SpinLock::ScopedLockType lock (audioLock);
        fn();
    }

    /** Delay this insert adds to the signal, in samples (0 when bypassed or empty). Any thread. */
    int getLatency() const noexcept
    {
        return bypassed.load (std::memory_order_relaxed) || ! hasPlugin() ? 0 : pluginLatency.load (std::memory_order_relaxed);
    }

    /** The longest plugin latency that is compensated (about 0.35 s at 48 kHz). */
    static constexpr int maxLatency = 16383;

private:
    void mixWithDelayedDry (juce::AudioBuffer<float>& dest, int numSamples) noexcept;

    bool runPlugin (const juce::AudioBuffer<float>& in, int numSamples) noexcept;

    std::unique_ptr<juce::AudioPluginInstance> plugin;
    juce::AudioBuffer<float> scratch;
    juce::MidiBuffer emptyMidi;
    juce::SpinLock audioLock;
    std::atomic<bool> occupied { false };
    std::atomic<int> pluginLatency { 0 };
    LatencyDelay dryDelay;      // keeps the dry part of a wet/dry blend in time with the wet part
    LatencyDelay branchDelay;   // parallel chains: lines this branch up with the slowest one
    double sampleRate = 44100.0;
    int maxBlockSize = 512;
};

/** Ten inserts in a row, run in series (one after another) or in parallel
    (each fed the same input, results averaged). The order is changeable. */
class EffectChain
{
public:
    static constexpr int numInserts = 10;

    EffectChain();

    void prepare (double sampleRate, int maxBlockSize);
    void releaseResources();

    void process (juce::AudioBuffer<float>& stereo, int numSamples) noexcept;

    /** Insert at display position i (0 = first in the chain). */
    InsertSlot& getInsert (int position) noexcept;
    const InsertSlot& getInsert (int position) const noexcept;

    /** Insert by fixed slot index (doesn't change when inserts are reordered). */
    InsertSlot& getSlot (int index) noexcept   { return *slots[(size_t) index]; }

    /** Message thread: moves the insert at `from` to position `to`. */
    void moveInsert (int from, int to);

    /** Message thread, with the chain empty: positions go back to slot order. */
    void resetOrder()   { for (int i = 0; i < numInserts; ++i) order[(size_t) i].store (i); }

    std::atomic<bool> parallel { false };
    /** The whole strip's effects off at once (each insert keeps its own bypass too). */
    std::atomic<bool> bypassed { false };

    bool hasAnyEffect() const noexcept;

    /** Total delay of the chain right now: the sum of the inserts in series, the
        longest one in parallel (shorter branches are delayed to match). */
    int getLatency() const noexcept;

private:
    std::array<std::unique_ptr<InsertSlot>, numInserts> slots;
    std::array<std::atomic<int>, numInserts> order;   // position -> slot index
    juce::AudioBuffer<float> dry, acc, tmp;
};

} // namespace patched

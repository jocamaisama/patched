#pragma once

#include <array>
#include <atomic>
#include <memory>
#include <juce_audio_processors/juce_audio_processors.h>
#include "Ahdsr.h"
#include "PeakMeter.h"

namespace patched
{

/** Pointers to the live parameter values a slot reads on the audio thread.
    In the plugin they point into the AudioProcessorValueTreeState; in tests
    they point at plain atomics.
*/
struct SlotParams
{
    std::atomic<float>* gainDb  = nullptr;
    std::atomic<float>* pan     = nullptr;   // -1 (left) .. +1 (right)
    std::atomic<float>* mute    = nullptr;   // 0 or 1
    std::atomic<float>* solo    = nullptr;   // 0 or 1
    std::atomic<float>* keyLow  = nullptr;   // MIDI note 0..127
    std::atomic<float>* keyHigh = nullptr;
    std::atomic<float>* envOn   = nullptr;   // 0 or 1: optional attack/release on top of the plugin's own
    std::atomic<float>* attack  = nullptr;   // seconds
    std::atomic<float>* release = nullptr;
    std::atomic<float>* toMaster = nullptr;  // 0 or 1
    std::array<std::atomic<float>*, 4> sends {};   // send levels in dB, to buses A-D
    std::atomic<float>* octave  = nullptr;   // -4..+4: shifts the notes this rack's plugin receives

    bool isComplete() const noexcept;
};

/** One rack slot: a hosted instrument followed by an amp envelope, gain and pan.

    Threading rules:
    - setPlugin / takePlugin / getPluginState run on the message thread.
    - render runs on the audio thread and never blocks: if the plugin is being
      swapped at that moment, the slot is silent for one block.
*/
class Slot
{
public:
    explicit Slot (int index);
    ~Slot();

    void setParams (const SlotParams& p);
    int getIndex() const noexcept    { return index; }

    void prepare (double sampleRate, int maximumBlockSize);
    void releaseResources();

    //==============================================================================
    // Message thread
    /** Installs a ready plugin. Returns the previous one so the caller can delete
        it outside the audio lock. */
    std::unique_ptr<juce::AudioPluginInstance> setPlugin (std::unique_ptr<juce::AudioPluginInstance> newPlugin);
    std::unique_ptr<juce::AudioPluginInstance> takePlugin()    { return setPlugin (nullptr); }

    juce::AudioPluginInstance* getPlugin() const noexcept      { return plugin.get(); }
    /** Safe to call from any thread. */
    bool hasPlugin() const noexcept                            { return occupied.load (std::memory_order_acquire); }

    /** Lets unit tests exercise routing without loading a real plugin. */
    void setOccupiedForTesting (bool b) noexcept               { occupied.store (b); }
    juce::String getDisplayName() const;

    /** Saved description and state of a plugin that could not be loaded. Kept so the
        rack can be saved again without losing it. */
    std::unique_ptr<juce::XmlElement> missingPluginXml;

    /** Where this plugin's window was last placed: "plugin name|x y w h". Message thread. */
    juce::String windowBounds;

    //==============================================================================
    // Audio thread
    /** True if this slot would accept the note, given its key range. */
    bool acceptsNote (int note) const noexcept;
    bool isAudible (bool anySoloed) const noexcept;
    bool isSoloed() const noexcept;

    /** Renders the plugin with the routed MIDI into a stereo pre-fader buffer (overwritten).
        `rendered` is false when the slot made no sound this block. */
    void render (juce::MidiBuffer& routedMidi, juce::AudioBuffer<float>& output, bool& rendered) noexcept;

    const SlotParams& getParams() const noexcept   { return params; }

    /** Post-fader peak level of the last block, for meters (set by the engine). */
    float getPeakLevel() const noexcept    { return peak.getLast(); }
    void setPeakLevel (float v) noexcept   { peak.push (v); }
    /** Loudest peak since the last call (for the Effects page meters). */
    float takePeakLevel() noexcept         { return peak.take(); }

    /** Message thread: runs `fn` while the audio thread is kept out of this plugin
        (the rack is silent meanwhile). For loading a saved state safely. */
    template <typename Fn>
    void withAudioPaused (Fn&& fn)
    {
        const juce::SpinLock::ScopedLockType lock (audioLock);
        fn();
    }

    /** Latency the hosted instrument reports, in samples. Any thread. */
    int getLatency() const noexcept        { return hasPlugin() ? latency.load (std::memory_order_relaxed) : 0; }

    /** Share of the real-time budget this slot used, 0..1 (smoothed). */
    float getCpuLoad() const noexcept      { return cpuLoad.load (std::memory_order_relaxed); }

private:
    void updateEnvelopeGate (const juce::MidiMessage& m) noexcept;
    void refreshEnvelopeParameters() noexcept;

    const int index;
    SlotParams params;

    std::unique_ptr<juce::AudioPluginInstance> plugin;
    juce::AudioBuffer<float> scratch;
    juce::SpinLock audioLock;

    double sampleRate = 44100.0;
    int maxBlockSize = 512;

    Ahdsr envelope;
    int heldNotes = 0;
    bool sustainPedalDown = false;
    bool gateOffPending = false;
    bool envelopeBypassed = true;

    PeakMeter peak;
    std::atomic<float> cpuLoad { 0.0f };
    std::atomic<int> latency { 0 };
    std::atomic<bool> occupied { false };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Slot)
};

} // namespace patched

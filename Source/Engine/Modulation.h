#pragma once

#include <array>
#include <atomic>
#include <deque>
#include <juce_audio_processors/juce_audio_processors.h>

namespace patched
{

/** Four LFOs and the assignments that let them move any PATCHED knob or fader.

    Every modulatable parameter gets an "effective value" that the audio engine
    reads instead of the raw parameter. Once per block the LFOs advance and each
    effective value becomes base value + LFO offsets (in the knob's own 0..1 travel,
    so a gain knob wobbles in decibels and a time knob on its log curve).
    The base value, and so the DAW automation, is never changed.
*/
class ModulationEngine
{
public:
    static constexpr int numLfos = 4;
    static constexpr int maxAssignments = 64;
    static constexpr int customPoints = 32;

    enum class Shape { sine = 0, triangle, sawUp, sawDown, square, sampleAndHold, smoothRandom, custom };
    static juce::StringArray shapeNames()   { return { "Sine", "Triangle", "Saw Up", "Saw Down", "Square", "Random S&H", "Smooth Random", "Custom" }; }

    /** Sync lengths in quarter notes, shortest first ("bar" values are scaled by the time signature). */
    static juce::StringArray divisionNames();
    static double divisionInBeats (int index, int timeSigNumerator, int timeSigDenominator);

    struct LfoParams
    {
        std::atomic<float>* rateHz   = nullptr;
        std::atomic<float>* sync     = nullptr;   // 0 = Hz, 1 = tempo sync
        std::atomic<float>* division = nullptr;   // index into divisionNames()
        std::atomic<float>* shape    = nullptr;   // index into shapeNames()
        std::atomic<float>* phase    = nullptr;   // 0..1 start phase
        std::atomic<float>* retrig   = nullptr;   // 0 = free running, 1 = restart on each new note
    };

    ModulationEngine();

    //==============================================================================
    // Setup, message thread, before audio starts.
    void setLfoParams (int lfo, const LfoParams&);

    /** Registers a parameter that LFOs can move. Returns the value the engine should read. */
    std::atomic<float>* addTarget (juce::RangedAudioParameter&, std::atomic<float>* baseValue);
    int findTarget (const juce::String& parameterId) const;
    const juce::RangedAudioParameter* getTargetParameter (int target) const;

    //==============================================================================
    // Assignments, message thread.
    struct AssignmentInfo { int lfo; juce::String parameterId; float depth; };

    /** Adds (or updates) an assignment. Returns its index, or -1 if full or unknown. */
    int assign (int lfo, const juce::String& parameterId, float depth);
    void removeAssignment (int index);
    void setDepth (int index, float depth);
    void clearAssignments();
    std::vector<std::pair<int, AssignmentInfo>> getAssignments() const;

    /** For drawing a modulation ring: which LFOs move this parameter, and how far. */
    struct RingInfo { int lfo; float depth; };
    std::vector<RingInfo> getRings (const juce::String& parameterId) const;
    float getEffectiveNormalised (const juce::String& parameterId) const;
    void getRings (int target, std::vector<RingInfo>& out) const;
    float getEffectiveNormalised (int target) const noexcept;

    // Custom shape points, -1..1. Message thread writes, audio thread reads.
    void setCustomPoint (int lfo, int point, float value) noexcept;
    float getCustomPoint (int lfo, int point) const noexcept;

    //==============================================================================
    // Audio thread.
    void prepare (double sampleRate);
    void process (int numSamples, juce::AudioPlayHead*, bool noteStarted) noexcept;

    float getLfoValue (int lfo) const noexcept    { return lfoValue[(size_t) lfo].load (std::memory_order_relaxed); }
    float getLfoPhase (int lfo) const noexcept    { return lfoPhaseShown[(size_t) lfo].load (std::memory_order_relaxed); }

    /** The waveform at phase p (0..1), -1..1. Used by the engine and the UI. */
    float shapeValue (int lfo, Shape, double phase) const noexcept;

private:
    struct Target
    {
        juce::RangedAudioParameter* parameter = nullptr;
        std::atomic<float>* base = nullptr;
        std::atomic<float> effective { 0.0f };
        std::atomic<float> effectiveNorm { 0.0f };
        juce::String id;
    };

    struct Assignment
    {
        std::atomic<int> lfo { -1 };      // -1 = unused
        std::atomic<int> target { -1 };
        std::atomic<float> depth { 0.0f };
    };

    std::deque<Target> targets;   // deque: stable addresses for the effective atomics
    std::array<Assignment, maxAssignments> assignments;
    std::array<LfoParams, numLfos> lfoParams;
    std::array<std::array<std::atomic<float>, customPoints>, numLfos> custom;

    double sampleRate = 44100.0;
    std::array<double, numLfos> phase {};
    std::array<int, numLfos> cycleCount {};
    std::array<float, numLfos> randomNow {}, randomNext {};
    std::array<std::atomic<float>, numLfos> lfoValue, lfoPhaseShown;
    std::vector<float> offsets;
    juce::Random random;
};

} // namespace patched

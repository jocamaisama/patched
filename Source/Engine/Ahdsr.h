#pragma once

#include <juce_audio_basics/juce_audio_basics.h>

namespace patched
{

/** Attack, Hold, Decay, Sustain, Release envelope.

    Times are in seconds, sustain is a 0..1 level. Linear segments for now;
    curve shaping per segment can come later without changing the interface.
    Real-time safe: no allocation, no locks.
*/
class Ahdsr
{
public:
    struct Parameters
    {
        float attack  = 0.005f;
        float hold    = 0.0f;
        float decay   = 0.1f;
        float sustain = 1.0f;
        float release = 0.2f;
    };

    enum class Stage { idle, attack, hold, decay, sustain, release };

    void setSampleRate (double newSampleRate) noexcept;
    void setParameters (const Parameters& p) noexcept   { params = p; }
    const Parameters& getParameters() const noexcept    { return params; }

    void noteOn() noexcept;
    void noteOff() noexcept;
    void reset() noexcept;

    /** Advances one sample and returns the gain. */
    float getNextSample() noexcept;

    /** Multiplies a block of audio by the envelope, sample by sample. */
    void applyTo (juce::AudioBuffer<float>& buffer, int startSample, int numSamples) noexcept;

    Stage getStage() const noexcept    { return stage; }
    bool isActive() const noexcept     { return stage != Stage::idle; }
    float getLevel() const noexcept    { return level; }

private:
    static float stepFor (float seconds, double sampleRate) noexcept;

    Parameters params;
    double sampleRate = 44100.0;
    Stage stage = Stage::idle;
    float level = 0.0f;
    float releaseStep = 0.0f;
    int holdSamplesLeft = 0;
};

} // namespace patched

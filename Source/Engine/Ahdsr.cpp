#include "Ahdsr.h"

namespace patched
{

void Ahdsr::setSampleRate (double newSampleRate) noexcept
{
    jassert (newSampleRate > 0.0);
    sampleRate = newSampleRate;
}

float Ahdsr::stepFor (float seconds, double sr) noexcept
{
    // A zero-length segment completes in one sample.
    return seconds > 0.0f ? (float) (1.0 / (seconds * sr)) : 1.0f;
}

void Ahdsr::noteOn() noexcept
{
    // Restart from the current level so retriggers do not click.
    stage = Stage::attack;
}

void Ahdsr::noteOff() noexcept
{
    if (stage == Stage::idle)
        return;

    stage = Stage::release;
    releaseStep = level * stepFor (params.release, sampleRate);

    if (releaseStep <= 0.0f)
        reset();
}

void Ahdsr::reset() noexcept
{
    stage = Stage::idle;
    level = 0.0f;
    holdSamplesLeft = 0;
}

float Ahdsr::getNextSample() noexcept
{
    switch (stage)
    {
        case Stage::idle:
            return 0.0f;

        case Stage::attack:
            level += stepFor (params.attack, sampleRate);
            if (level >= 1.0f)
            {
                level = 1.0f;
                holdSamplesLeft = (int) std::round (params.hold * sampleRate);
                stage = holdSamplesLeft > 0 ? Stage::hold : Stage::decay;
            }
            break;

        case Stage::hold:
            if (--holdSamplesLeft <= 0)
                stage = Stage::decay;
            break;

        case Stage::decay:
            level -= (1.0f - params.sustain) * stepFor (params.decay, sampleRate);
            if (level <= params.sustain)
            {
                level = params.sustain;
                stage = Stage::sustain;
            }
            break;

        case Stage::sustain:
            level = params.sustain;
            break;

        case Stage::release:
            level -= releaseStep;
            if (level <= 0.0f)
                reset();
            break;
    }

    return level;
}

void Ahdsr::applyTo (juce::AudioBuffer<float>& buffer, int startSample, int numSamples) noexcept
{
    const int numChannels = buffer.getNumChannels();

    for (int i = startSample; i < startSample + numSamples; ++i)
    {
        const float gain = getNextSample();

        for (int ch = 0; ch < numChannels; ++ch)
            buffer.getWritePointer (ch)[i] *= gain;
    }
}

} // namespace patched

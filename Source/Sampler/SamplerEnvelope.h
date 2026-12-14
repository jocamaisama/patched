#pragma once

#include <cmath>

namespace patched
{

/** The sampler's FL-style volume envelope: Delay, Attack, Hold, Decay, Sustain,
    Release, with a tension (curve) control on the attack, decay and release.

    Times are in seconds, sustain is 0..1, tensions are -1..1 (0 is a straight
    line, below 0 moves fast at first, above 0 moves slowly at first).
    Real-time safe: no allocation, no locks.
*/
class SamplerEnvelope
{
public:
    struct Parameters
    {
        float delay = 0.0f, attack = 0.002f, hold = 0.0f, decay = 0.3f, sustain = 1.0f, release = 0.25f;
        float attackTension = 0.0f, decayTension = 0.0f, releaseTension = 0.0f;
    };

    enum class Stage { idle, delay, attack, hold, decay, sustain, release };

    /** The curve used by every segment: x and the result run 0..1. */
    static float shape (float x, float tension) noexcept
    {
        if (std::abs (tension) < 1.0e-3f)
            return x;
        const float k = tension * 6.0f;
        return (std::exp (k * x) - 1.0f) / (std::exp (k) - 1.0f);
    }

    /** Level at time t (seconds) after the key went down, for a key held for `heldFor` seconds. For drawing. */
    static float levelAt (const Parameters& p, float t, float heldFor) noexcept;

    void setSampleRate (double sr) noexcept               { sampleRate = sr > 0.0 ? sr : 44100.0; }
    void setParameters (const Parameters& p) noexcept     { params = p; }

    void noteOn() noexcept
    {
        startLevel = level;   // restart from the current level so retriggers do not click
        enter (params.delay > 0.0f ? Stage::delay : Stage::attack);
    }

    void noteOff() noexcept
    {
        if (stage == Stage::idle || stage == Stage::release)
            return;
        startLevel = level;
        enter (Stage::release);
    }

    void reset() noexcept   { stage = Stage::idle; level = 0.0f; progress = 0.0f; }

    float getNextSample() noexcept
    {
        switch (stage)
        {
            case Stage::idle:     return 0.0f;
            case Stage::delay:    if (advance (params.delay)) enter (Stage::attack); break;
            case Stage::attack:
                level = startLevel + (1.0f - startLevel) * shape (progress, params.attackTension);
                if (advance (params.attack)) { level = 1.0f; enter (Stage::hold); }
                break;
            case Stage::hold:     if (advance (params.hold)) enter (Stage::decay); break;
            case Stage::decay:
                level = 1.0f - (1.0f - params.sustain) * shape (progress, params.decayTension);
                if (advance (params.decay)) enter (Stage::sustain);
                break;
            case Stage::sustain:
                level = params.sustain;
                if (level <= 0.0f) reset();   // decayed to silence: the voice is free again
                break;
            case Stage::release:
                level = startLevel * (1.0f - shape (progress, params.releaseTension));
                if (advance (params.release)) reset();
                break;
        }
        return level;
    }

    Stage getStage() const noexcept    { return stage; }
    bool isActive() const noexcept     { return stage != Stage::idle; }
    float getLevel() const noexcept    { return level; }

private:
    void enter (Stage s) noexcept
    {
        stage = s;
        progress = 0.0f;
        if (s == Stage::sustain)
            level = params.sustain;
    }

    /** Moves through the current segment; true when it is finished. */
    bool advance (float seconds) noexcept
    {
        if (seconds <= 0.0f)
            return true;
        progress += (float) (1.0 / (seconds * sampleRate));
        if (progress >= 1.0f)
        {
            progress = 1.0f;
            return true;
        }
        return false;
    }

    Parameters params;
    double sampleRate = 44100.0;
    Stage stage = Stage::idle;
    float level = 0.0f, startLevel = 0.0f, progress = 0.0f;
};

inline float SamplerEnvelope::levelAt (const Parameters& p, float t, float heldFor) noexcept
{
    auto held = [&p] (float time) -> float
    {
        if (time < p.delay) return 0.0f;
        time -= p.delay;
        if (time < p.attack) return shape (time / p.attack, p.attackTension);
        time -= p.attack;
        if (time < p.hold) return 1.0f;
        time -= p.hold;
        if (time < p.decay) return 1.0f - (1.0f - p.sustain) * shape (time / p.decay, p.decayTension);
        return p.sustain;
    };
    if (t < heldFor)
        return held (t);
    const float from = held (heldFor);
    const float r = t - heldFor;
    if (r >= p.release)
        return 0.0f;
    return from * (1.0f - shape (r / p.release, p.releaseTension));
}

} // namespace patched

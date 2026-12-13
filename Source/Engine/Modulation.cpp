#include "Modulation.h"

namespace patched
{

juce::StringArray ModulationEngine::divisionNames()
{
    return { "1/32", "1/16T", "1/16", "1/8T", "1/16D", "1/8", "1/4T", "1/8D", "1/4", "1/2T", "1/4D", "1/2",
             "1 bar", "2 bars", "4 bars", "8 bars" };
}

double ModulationEngine::divisionInBeats (int index, int num, int den)
{
    static const double beats[] = { 0.125, 1.0 / 6.0, 0.25, 1.0 / 3.0, 0.375, 0.5, 2.0 / 3.0, 0.75, 1.0, 4.0 / 3.0, 1.5, 2.0 };
    if (index < 12)
        return beats[juce::jlimit (0, 11, index)];

    const double bar = (double) juce::jmax (1, num) * 4.0 / (double) juce::jmax (1, den);
    static const double bars[] = { 1.0, 2.0, 4.0, 8.0 };
    return bar * bars[juce::jlimit (0, 3, index - 12)];
}

ModulationEngine::ModulationEngine()
{
    for (int l = 0; l < numLfos; ++l)
    {
        for (int p = 0; p < customPoints; ++p)
        {
            // Default custom shape: a rising ramp with a soft top, easy to redraw.
            const float x = (float) p / (float) (customPoints - 1);
            custom[(size_t) l][(size_t) p].store (std::sin (x * juce::MathConstants<float>::pi) * 2.0f - 1.0f);
        }
        lfoValue[(size_t) l].store (0.0f);
        lfoPhaseShown[(size_t) l].store (0.0f);
    }
    offsets.reserve (512);
}

void ModulationEngine::setLfoParams (int lfo, const LfoParams& p)
{
    lfoParams[(size_t) lfo] = p;
}

std::atomic<float>* ModulationEngine::addTarget (juce::RangedAudioParameter& parameter, std::atomic<float>* base)
{
    auto& t = targets.emplace_back();
    t.parameter = &parameter;
    t.base = base;
    t.id = parameter.getParameterID();
    t.effective.store (base->load());
    t.effectiveNorm.store (parameter.convertTo0to1 (base->load()));
    offsets.resize (targets.size(), 0.0f);
    return &t.effective;
}

int ModulationEngine::findTarget (const juce::String& id) const
{
    for (size_t i = 0; i < targets.size(); ++i)
        if (targets[i].id == id)
            return (int) i;
    return -1;
}

const juce::RangedAudioParameter* ModulationEngine::getTargetParameter (int target) const
{
    return juce::isPositiveAndBelow (target, (int) targets.size()) ? targets[(size_t) target].parameter : nullptr;
}

int ModulationEngine::assign (int lfo, const juce::String& id, float depth)
{
    const int target = findTarget (id);
    if (target < 0 || ! juce::isPositiveAndBelow (lfo, numLfos))
        return -1;

    for (int i = 0; i < maxAssignments; ++i)
    {
        auto& a = assignments[(size_t) i];
        if (a.lfo.load() == lfo && a.target.load() == target)
        {
            a.depth.store (depth);
            return i;
        }
    }

    for (int i = 0; i < maxAssignments; ++i)
    {
        auto& a = assignments[(size_t) i];
        if (a.lfo.load() < 0)
        {
            a.depth.store (depth);
            a.target.store (target);
            a.lfo.store (lfo); // published last: the audio thread checks lfo first
            return i;
        }
    }
    return -1;
}

void ModulationEngine::removeAssignment (int index)
{
    if (juce::isPositiveAndBelow (index, maxAssignments))
        assignments[(size_t) index].lfo.store (-1);
}

void ModulationEngine::setDepth (int index, float depth)
{
    if (juce::isPositiveAndBelow (index, maxAssignments))
        assignments[(size_t) index].depth.store (juce::jlimit (-1.0f, 1.0f, depth));
}

void ModulationEngine::clearAssignments()
{
    for (auto& a : assignments)
        a.lfo.store (-1);
}

std::vector<std::pair<int, ModulationEngine::AssignmentInfo>> ModulationEngine::getAssignments() const
{
    std::vector<std::pair<int, AssignmentInfo>> result;
    for (int i = 0; i < maxAssignments; ++i)
    {
        const auto& a = assignments[(size_t) i];
        const int lfo = a.lfo.load();
        const int target = a.target.load();
        if (lfo >= 0 && juce::isPositiveAndBelow (target, (int) targets.size()))
            result.push_back ({ i, { lfo, targets[(size_t) target].id, a.depth.load() } });
    }
    return result;
}

std::vector<ModulationEngine::RingInfo> ModulationEngine::getRings (const juce::String& id) const
{
    std::vector<RingInfo> rings;
    const int target = findTarget (id);
    if (target < 0)
        return rings;

    for (const auto& a : assignments)
        if (a.lfo.load() >= 0 && a.target.load() == target)
            rings.push_back ({ a.lfo.load(), a.depth.load() });
    return rings;
}

void ModulationEngine::getRings (int target, std::vector<RingInfo>& out) const
{
    out.clear();
    for (const auto& a : assignments)
        if (a.lfo.load() >= 0 && a.target.load() == target)
            out.push_back ({ a.lfo.load(), a.depth.load() });
}

float ModulationEngine::getEffectiveNormalised (int target) const noexcept
{
    return juce::isPositiveAndBelow (target, (int) targets.size()) ? targets[(size_t) target].effectiveNorm.load (std::memory_order_relaxed) : 0.0f;
}

float ModulationEngine::getEffectiveNormalised (const juce::String& id) const
{
    const int target = findTarget (id);
    return target >= 0 ? targets[(size_t) target].effectiveNorm.load (std::memory_order_relaxed) : 0.0f;
}

void ModulationEngine::setCustomPoint (int lfo, int point, float value) noexcept
{
    if (juce::isPositiveAndBelow (lfo, numLfos) && juce::isPositiveAndBelow (point, customPoints))
        custom[(size_t) lfo][(size_t) point].store (juce::jlimit (-1.0f, 1.0f, value));
}

float ModulationEngine::getCustomPoint (int lfo, int point) const noexcept
{
    return custom[(size_t) lfo][(size_t) point].load (std::memory_order_relaxed);
}

void ModulationEngine::prepare (double newSampleRate)
{
    sampleRate = newSampleRate;
    for (int l = 0; l < numLfos; ++l)
    {
        phase[(size_t) l] = 0.0;
        randomNow[(size_t) l] = random.nextFloat() * 2.0f - 1.0f;
        randomNext[(size_t) l] = random.nextFloat() * 2.0f - 1.0f;
    }
}

float ModulationEngine::shapeValue (int lfo, Shape shape, double p) const noexcept
{
    p -= std::floor (p);
    const float x = (float) p;

    switch (shape)
    {
        case Shape::sine:          return std::sin (x * juce::MathConstants<float>::twoPi);
        case Shape::triangle:      return x < 0.25f ? x * 4.0f : x < 0.75f ? 2.0f - x * 4.0f : x * 4.0f - 4.0f;
        case Shape::sawUp:         return x * 2.0f - 1.0f;
        case Shape::sawDown:       return 1.0f - x * 2.0f;
        case Shape::square:        return x < 0.5f ? 1.0f : -1.0f;
        case Shape::sampleAndHold: return randomNow[(size_t) lfo];
        case Shape::smoothRandom:
        {
            const float t = 0.5f - 0.5f * std::cos (x * juce::MathConstants<float>::pi);
            return randomNow[(size_t) lfo] + (randomNext[(size_t) lfo] - randomNow[(size_t) lfo]) * t;
        }
        case Shape::custom:
        {
            const float pos = x * (float) customPoints;
            const int i0 = (int) pos % customPoints;
            const int i1 = (i0 + 1) % customPoints;
            const float frac = pos - std::floor (pos);
            const float a = custom[(size_t) lfo][(size_t) i0].load (std::memory_order_relaxed);
            const float b = custom[(size_t) lfo][(size_t) i1].load (std::memory_order_relaxed);
            return a + (b - a) * frac;
        }
    }
    return 0.0f;
}

void ModulationEngine::process (int numSamples, juce::AudioPlayHead* playHead, bool noteStarted) noexcept
{
    // Host tempo and position, when there is a host.
    double bpm = 120.0, ppq = 0.0;
    int num = 4, den = 4;
    bool playing = false;

    if (playHead != nullptr)
        if (auto pos = playHead->getPosition())
        {
            if (auto b = pos->getBpm())          bpm = *b;
            if (auto q = pos->getPpqPosition())  ppq = *q;
            if (auto ts = pos->getTimeSignature()) { num = ts->numerator; den = ts->denominator; }
            playing = pos->getIsPlaying();
        }

    for (int l = 0; l < numLfos; ++l)
    {
        const auto& p = lfoParams[(size_t) l];
        if (p.rateHz == nullptr)
            continue;

        const auto shape = (Shape) juce::jlimit (0, 7, (int) p.shape->load());
        const bool sync = p.sync->load() > 0.5f;
        const double startPhase = p.phase->load();
        auto& ph = phase[(size_t) l];

        if (noteStarted && p.retrig->load() > 0.5f)
            ph = 0.0;

        double shownPhase;
        if (sync && playing)
        {
            // Locked to the song position, so it lines up with the DAW's grid.
            const double beats = divisionInBeats ((int) p.division->load(), num, den);
            const double cycles = ppq / beats;
            const int cycle = (int) std::floor (cycles);
            if (cycle != cycleCount[(size_t) l])
            {
                cycleCount[(size_t) l] = cycle;
                randomNow[(size_t) l] = randomNext[(size_t) l];
                randomNext[(size_t) l] = random.nextFloat() * 2.0f - 1.0f;
            }
            ph = cycles - std::floor (cycles);
            shownPhase = ph + startPhase;
        }
        else
        {
            const double hz = sync ? bpm / 60.0 / divisionInBeats ((int) p.division->load(), num, den)
                                   : (double) p.rateHz->load();
            shownPhase = ph + startPhase;
            ph += hz * numSamples / sampleRate;
            if (ph >= 1.0)
            {
                ph -= std::floor (ph);
                randomNow[(size_t) l] = randomNext[(size_t) l];
                randomNext[(size_t) l] = random.nextFloat() * 2.0f - 1.0f;
            }
        }

        shownPhase -= std::floor (shownPhase);
        lfoPhaseShown[(size_t) l].store ((float) shownPhase, std::memory_order_relaxed);
        lfoValue[(size_t) l].store (shapeValue (l, shape, shownPhase), std::memory_order_relaxed);
    }

    // Sum offsets per target, in each knob's 0..1 travel. Depth 1 = +/- half the travel.
    const size_t n = targets.size();
    std::fill (offsets.begin(), offsets.begin() + (long) n, 0.0f);

    for (const auto& a : assignments)
    {
        const int lfo = a.lfo.load (std::memory_order_acquire);
        const int target = a.target.load (std::memory_order_relaxed);
        if (lfo < 0 || ! juce::isPositiveAndBelow (target, (int) n))
            continue;
        offsets[(size_t) target] += 0.5f * a.depth.load (std::memory_order_relaxed) * lfoValue[(size_t) lfo].load (std::memory_order_relaxed);
    }

    for (size_t i = 0; i < n; ++i)
    {
        auto& t = targets[i];
        const float base = t.base->load (std::memory_order_relaxed);

        if (offsets[i] == 0.0f)
        {
            t.effective.store (base, std::memory_order_relaxed);
            t.effectiveNorm.store (t.parameter->convertTo0to1 (base), std::memory_order_relaxed);
            continue;
        }

        const float norm = juce::jlimit (0.0f, 1.0f, t.parameter->convertTo0to1 (base) + offsets[i]);
        t.effectiveNorm.store (norm, std::memory_order_relaxed);
        t.effective.store (t.parameter->convertFrom0to1 (norm), std::memory_order_relaxed);
    }
}

} // namespace patched

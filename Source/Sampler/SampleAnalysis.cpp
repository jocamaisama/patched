#include "SampleAnalysis.h"

namespace patched::analysis
{

namespace
{
    std::vector<float> toMono (const juce::AudioBuffer<float>& b, int start, int length)
    {
        std::vector<float> mono ((size_t) juce::jmax (0, length), 0.0f);
        const int channels = b.getNumChannels();
        for (int c = 0; c < channels; ++c)
        {
            const float* d = b.getReadPointer (c, start);
            for (int i = 0; i < length; ++i)
                mono[(size_t) i] += d[i] / (float) channels;
        }
        return mono;
    }

    double rms (const std::vector<float>& x, int start, int length)
    {
        start = juce::jlimit (0, (int) x.size(), start);
        length = juce::jlimit (0, (int) x.size() - start, length);
        if (length == 0)
            return 0.0;
        double sum = 0.0;
        for (int i = start; i < start + length; ++i)
            sum += (double) x[(size_t) i] * x[(size_t) i];
        return std::sqrt (sum / length);
    }
}

juce::String noteName (int midiNote)
{
    static const char* names[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    return juce::String (names[((midiNote % 12) + 12) % 12]) + juce::String (midiNote / 12 - 1 - (midiNote < 0 ? 1 : 0));
}

int rootFromName (const juce::String& name)
{
    // Split on anything that isn't a letter, digit, '#' or '-', then look for note tokens
    // from the end (the note is usually the last tag: "Strings_Legato_A3").
    juce::StringArray tokens;
    juce::String current;
    for (auto c : name + " ")
    {
        if (juce::CharacterFunctions::isLetterOrDigit (c) || c == '#' || c == '-')
            current += c;
        else if (current.isNotEmpty())
        {
            tokens.add (current);
            current.clear();
        }
    }

    auto parse = [] (const juce::String& tok) -> int
    {
        // Note name: letter, optional # or b, octave -1..9.
        const auto letter = juce::CharacterFunctions::toUpperCase (tok[0]);
        if (tok.length() >= 2 && tok.length() <= 4 && letter >= 'A' && letter <= 'G')
        {
            static const int base[] = { 9, 11, 0, 2, 4, 5, 7 };   // A B C D E F G
            int semis = base[letter - 'A'];
            int pos = 1;
            if (tok[pos] == '#')       { ++semis; ++pos; }
            else if (tok[pos] == 'b')  { --semis; ++pos; }

            const auto octaveText = tok.substring (pos);
            if (octaveText.containsOnly ("-0123456789") && octaveText.isNotEmpty() && octaveText != "-")
            {
                const int octave = octaveText.getIntValue();
                const int note = (octave + 1) * 12 + semis;
                if (octave >= -1 && octave <= 9 && note >= 0 && note <= 127)
                    return note;
            }
        }

        // A plain MIDI number, e.g. "Kick_36". Only trust 2-3 digit tokens.
        if (tok.containsOnly ("0123456789") && tok.length() >= 2 && tok.length() <= 3)
        {
            const int n = tok.getIntValue();
            if (n >= 12 && n <= 120)
                return n;
        }
        return -1;
    };

    for (int t = tokens.size(); --t >= 0;)
    {
        // "C-1" needs its hyphen, but "Bass-Eb2" uses one as a separator: try both.
        if (const int n = parse (tokens[t]); n >= 0)
            return n;
        const auto parts = juce::StringArray::fromTokens (tokens[t], "-", "");
        for (int k = parts.size(); --k >= 0 && parts.size() > 1;)
            if (const int n = parse (parts[k]); n >= 0)
                return n;
    }
    return -1;
}

Pitch detectPitch (const juce::AudioBuffer<float>& buffer, double sampleRate)
{
    Pitch result;
    const int total = buffer.getNumSamples();
    if (total < 1024 || sampleRate <= 0)
        return result;

    // Analyse the steadiest part: skip the attack (the first 10% or the peak, whichever is later).
    auto mono = toMono (buffer, 0, total);
    int peakPos = 0;
    float peak = 0.0f;
    for (int i = 0; i < juce::jmin (total, (int) (sampleRate * 0.5)); ++i)
        if (std::abs (mono[(size_t) i]) > peak) { peak = std::abs (mono[(size_t) i]); peakPos = i; }

    const int maxPeriod = (int) (sampleRate / 27.5);     // A0
    const int minPeriod = juce::jmax (2, (int) (sampleRate / 4200.0));
    const int window = juce::jmin (juce::jmax (2048, maxPeriod * 2), total / 2);
    int start = juce::jmax (peakPos + (int) (sampleRate * 0.02), total / 10);
    start = juce::jmin (start, total - window - maxPeriod - 1);
    if (start < 0)
        start = 0;
    const int usablePeriod = juce::jmin (maxPeriod, total - start - window - 1);
    if (usablePeriod <= minPeriod)
        return result;

    // YIN: cumulative mean normalised difference.
    std::vector<double> d ((size_t) usablePeriod + 1, 0.0);
    for (int tau = 1; tau <= usablePeriod; ++tau)
    {
        double sum = 0.0;
        const float* x = mono.data() + start;
        for (int i = 0; i < window; ++i)
        {
            const double diff = (double) x[i] - x[i + tau];
            sum += diff * diff;
        }
        d[(size_t) tau] = sum;
    }

    std::vector<double> cmnd ((size_t) usablePeriod + 1, 1.0);
    double running = 0.0;
    for (int tau = 1; tau <= usablePeriod; ++tau)
    {
        running += d[(size_t) tau];
        cmnd[(size_t) tau] = running > 0.0 ? d[(size_t) tau] * tau / running : 1.0;
    }

    int best = -1;
    for (int tau = minPeriod; tau < usablePeriod; ++tau)
    {
        if (cmnd[(size_t) tau] < 0.15)
        {
            while (tau + 1 < usablePeriod && cmnd[(size_t) tau + 1] < cmnd[(size_t) tau])
                ++tau;
            best = tau;
            break;
        }
    }
    if (best < 0)
        return result;   // no clear pitch (noise, drums...)

    // Parabolic interpolation for sub-sample accuracy.
    double period = best;
    if (best > 1 && best < usablePeriod)
    {
        const double a = cmnd[(size_t) best - 1], b = cmnd[(size_t) best], c = cmnd[(size_t) best + 1];
        const double denom = a - 2.0 * b + c;
        if (std::abs (denom) > 1.0e-12)
            period += 0.5 * (a - c) / denom;
    }

    result.found = true;
    result.periodSamples = period;
    result.frequency = sampleRate / period;
    const double exact = 69.0 + 12.0 * std::log2 (result.frequency / 440.0);
    result.midiNote = juce::jlimit (0, 127, (int) std::lround (exact));
    result.cents = (exact - result.midiNote) * 100.0;
    return result;
}

Loop findLoop (const juce::AudioBuffer<float>& buffer, double sampleRate, double periodSamples)
{
    Loop loop;
    const int total = buffer.getNumSamples();
    const int minLength = (int) juce::jmax (sampleRate * 0.08, periodSamples * 4.0);
    if (total < minLength * 3 || sampleRate <= 0)
        return loop;

    const auto mono = toMono (buffer, 0, total);

    // Find where the sound settles: after the loudest point of the first second.
    int peakPos = 0;
    float peak = 0.0f;
    for (int i = 0; i < juce::jmin (total, (int) sampleRate); ++i)
        if (std::abs (mono[(size_t) i]) > peak) { peak = std::abs (mono[(size_t) i]); peakPos = i; }
    if (peak <= 1.0e-5f)
        return loop;

    // Don't loop into the fade-out: stop before the level falls below 10% of the body.
    const int block = juce::jmax (256, (int) (sampleRate * 0.01));
    const double bodyLevel = rms (mono, peakPos, (int) (sampleRate * 0.1));
    int usableEnd = total;
    for (int i = total - block; i > peakPos; i -= block)
        if (rms (mono, i, block) > bodyLevel * 0.1) { usableEnd = i + block; break; }

    const int regionStart = juce::jmax (peakPos + (int) (sampleRate * 0.05), total / 5);
    const int regionEnd = juce::jmin (usableEnd, total - 2) - 1;
    if (regionEnd - regionStart < minLength)
        return loop;

    // Candidate points: rising zero crossings.
    auto crossingsIn = [&] (int from, int to, int maxCount)
    {
        std::vector<int> found;
        for (int i = juce::jmax (1, from); i < to; ++i)
            if (mono[(size_t) i - 1] < 0.0f && mono[(size_t) i] >= 0.0f)
                found.push_back (i);
        if ((int) found.size() > maxCount)
        {
            std::vector<int> thinned;
            const double stride = (double) found.size() / maxCount;
            for (int k = 0; k < maxCount; ++k)
                thinned.push_back (found[(size_t) (k * stride)]);
            found.swap (thinned);
        }
        return found;
    };

    // Ends in the last 40% of the usable region, starts in the first 50%.
    const int span = regionEnd - regionStart;
    auto ends   = crossingsIn (regionStart + span * 6 / 10, regionEnd, 120);
    auto starts = crossingsIn (regionStart, regionStart + span / 2, 160);
    if (ends.empty() || starts.empty())
        return loop;

    const int w = juce::jlimit (64, 1024, periodSamples > 0 ? (int) (periodSamples * 2.0) : 256);
    const int levelWindow = juce::jmin ((int) (sampleRate * 0.03), minLength / 2);

    float bestScore = std::numeric_limits<float>::max();
    for (auto e : ends)
    {
        if (e + w >= total || e - levelWindow < 0)
            continue;
        const double levelEnd = rms (mono, e - levelWindow, levelWindow);
        for (auto s : starts)
        {
            const int length = e - s;
            if (length < minLength || s - w < 0 || s + levelWindow >= total)
                continue;

            // Shape match: what plays after the jump (s...) should look like what would
            // have played next (e...), and what led up to it (...e) like what leads to s.
            double diff = 0.0, energy = 1.0e-9;
            for (int i = -w / 2; i < w / 2; ++i)
            {
                const double a = mono[(size_t) (e + i)], b = mono[(size_t) (s + i)];
                diff += (a - b) * (a - b);
                energy += a * a + b * b;
            }
            double score = diff / energy;

            // Level match, so the loop doesn't pump.
            const double levelStart = rms (mono, s, levelWindow);
            score += 0.5 * std::abs (std::log ((levelEnd + 1.0e-6) / (levelStart + 1.0e-6)));

            // Prefer whole numbers of periods for pitched sounds.
            if (periodSamples > 0)
            {
                const double cycles = length / periodSamples;
                score += 0.2 * std::abs (cycles - std::round (cycles));
            }

            // Mild preference for longer loops: they sound less mechanical.
            score -= 0.02 * (double) length / span;

            if (score < bestScore)
            {
                bestScore = (float) score;
                loop.start = s;
                loop.end = e;
            }
        }
    }

    loop.found = bestScore < std::numeric_limits<float>::max();
    loop.score = juce::jmax (0.0f, bestScore);
    return loop;
}

std::vector<std::pair<float, float>> overview (const juce::AudioBuffer<float>& b, int points)
{
    std::vector<std::pair<float, float>> result;
    const int total = b.getNumSamples();
    if (total == 0 || points <= 0)
        return result;

    result.resize ((size_t) points, { 0.0f, 0.0f });
    for (int p = 0; p < points; ++p)
    {
        const int from = (int) ((juce::int64) total * p / points);
        const int to = juce::jmax (from + 1, (int) ((juce::int64) total * (p + 1) / points));
        float lo = 0.0f, hi = 0.0f;
        for (int c = 0; c < b.getNumChannels(); ++c)
        {
            auto range = juce::FloatVectorOperations::findMinAndMax (b.getReadPointer (c, from), juce::jmin (to, total) - from);
            lo = juce::jmin (lo, range.getStart());
            hi = juce::jmax (hi, range.getEnd());
        }
        result[(size_t) p] = { lo, hi };
    }
    return result;
}

} // namespace patched::analysis

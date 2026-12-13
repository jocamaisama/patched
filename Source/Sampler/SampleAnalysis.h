#pragma once

#include <juce_audio_basics/juce_audio_basics.h>

namespace patched::analysis
{

/** Reads a root note from a file name such as "Piano_C#4_soft" or "Bass 45".
    Middle C (MIDI 60) is C4. Returns -1 if the name holds no note. */
int rootFromName (const juce::String& fileNameWithoutExtension);

struct Pitch
{
    bool found = false;
    double frequency = 0.0;
    int midiNote = 60;
    double cents = 0.0;          // how far the sample is above (+) or below (-) midiNote
    double periodSamples = 0.0;
};

/** Estimates the pitch of the steady part of a sample (YIN). Mixes channels to mono. */
Pitch detectPitch (const juce::AudioBuffer<float>&, double sampleRate);

struct Loop
{
    bool found = false;
    int start = 0, end = 0;      // play start..end-1, then jump back to start
    float score = 0.0f;          // 0 = seamless, higher = rougher
};

/** "Smart Loop": finds a loop in the sustained part of a sample whose ends match in
    shape and level, preferring lengths that are whole periods of the pitch.
    periodSamples may be 0 for unpitched material. */
Loop findLoop (const juce::AudioBuffer<float>&, double sampleRate, double periodSamples);

/** Min/max overview for drawing a waveform, `points` pairs over the whole sample. */
std::vector<std::pair<float, float>> overview (const juce::AudioBuffer<float>&, int points);

juce::String noteName (int midiNote);

} // namespace patched::analysis

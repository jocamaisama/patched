#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "Engine/RackEngine.h"

namespace patched::params
{

/** Parameter IDs. Slot parameters are "s<N>_<name>", N counted from 1. */
inline juce::String slotId (int slotIndex, const char* name)
{
    return "s" + juce::String (slotIndex + 1) + "_" + name;
}

inline constexpr const char* layerMode  = "layerMode";
inline constexpr const char* masterGain = "masterGain";

inline constexpr float minGainDb = -60.0f;   // treated as silence
inline constexpr float maxGainDb = 12.0f;

/** Fader law that follows the ear instead of a straight line.

    Knob position p (0..1) maps to amplitude 4 * p^3, the classic cubic
    "audio taper": 0 dB sits at about 63% of the travel, +12 dB at the top,
    and the bottom third covers the quiet range where the ear is most sensitive.
*/
inline juce::NormalisableRange<float> gainRange()
{
    constexpr float maxAmp = 3.98107f; // +12 dB

    auto toDb = [] (float, float, float p)
    {
        const float amp = maxAmp * p * p * p;
        return amp <= 0.001f ? minGainDb : juce::jlimit (minGainDb, maxGainDb, juce::Decibels::gainToDecibels (amp));
    };

    auto fromDb = [] (float, float, float db)
    {
        if (db <= minGainDb)
            return 0.0f;
        return std::cbrt (juce::Decibels::decibelsToGain (db) / maxAmp);
    };

    auto snap = [] (float, float, float db) { return std::round (db * 10.0f) / 10.0f; };

    return { minGainDb, maxGainDb, toDb, fromDb, snap };
}

/** Time knobs: log-shaped so short times get most of the travel. */
inline juce::NormalisableRange<float> timeRange (float minSeconds, float maxSeconds)
{
    juce::NormalisableRange<float> r (minSeconds, maxSeconds);
    r.setSkewForCentre (std::sqrt (minSeconds * maxSeconds) * 2.0f);
    return r;
}

inline juce::String gainToText (float db, int)
{
    return db <= minGainDb ? juce::String ("-inf dB") : juce::String (db, 1) + " dB";
}

inline juce::String panToText (float pan, int)
{
    if (std::abs (pan) < 0.005f) return "C";
    return juce::String (juce::roundToInt (std::abs (pan) * 100.0f)) + (pan < 0 ? "L" : "R");
}

inline juce::String secondsToText (float s, int)
{
    return s < 1.0f ? juce::String (juce::roundToInt (s * 1000.0f)) + " ms" : juce::String (s, 2) + " s";
}

inline juce::AudioProcessorValueTreeState::ParameterLayout createLayout()
{
    using namespace juce;
    AudioProcessorValueTreeState::ParameterLayout layout;

    layout.add (std::make_unique<AudioParameterChoice> (ParameterID { layerMode, 2 }, "Layer Mode",
                                                        StringArray { "All", "Random", "Sequential" }, 0));
    layout.add (std::make_unique<AudioParameterFloat> (ParameterID { masterGain, 2 }, "Master Gain", gainRange(), 0.0f,
                                                       AudioParameterFloatAttributes().withStringFromValueFunction (gainToText)));

    for (int i = 0; i < RackEngine::numSlots; ++i)
    {
        auto group = std::make_unique<AudioProcessorParameterGroup> ("slot" + String (i + 1),
                                                                     "Rack " + String (i + 1), " | ");
        const auto name = [i] (const char* n) { return "Rack " + String (i + 1) + " " + n; };
        const auto id   = [i] (const char* n) { return ParameterID { slotId (i, n), 2 }; };

        group->addChild (std::make_unique<AudioParameterFloat> (id ("gain"), name ("Gain"), gainRange(), 0.0f,
                                                                AudioParameterFloatAttributes().withStringFromValueFunction (gainToText)));
        group->addChild (std::make_unique<AudioParameterFloat> (id ("pan"), name ("Pan"),
                                                                NormalisableRange<float> (-1.0f, 1.0f, 0.01f), 0.0f,
                                                                AudioParameterFloatAttributes().withStringFromValueFunction (panToText)));
        group->addChild (std::make_unique<AudioParameterBool>  (id ("mute"), name ("Mute"), false));
        group->addChild (std::make_unique<AudioParameterBool>  (id ("solo"), name ("Solo"), false));
        group->addChild (std::make_unique<AudioParameterInt>   (id ("keyLow"),  name ("Key Low"),  0, 127, 0));
        group->addChild (std::make_unique<AudioParameterInt>   (id ("keyHigh"), name ("Key High"), 0, 127, 127));
        group->addChild (std::make_unique<AudioParameterBool>  (id ("envOn"), name ("Envelope On"), false));
        group->addChild (std::make_unique<AudioParameterFloat> (id ("attack"),  name ("Attack"),  timeRange (0.001f, 10.0f), 0.005f,
                                                                AudioParameterFloatAttributes().withStringFromValueFunction (secondsToText)));
        group->addChild (std::make_unique<AudioParameterFloat> (id ("release"), name ("Release"), timeRange (0.001f, 20.0f), 0.2f,
                                                                AudioParameterFloatAttributes().withStringFromValueFunction (secondsToText)));

        layout.add (std::move (group));
    }

    return layout;
}

inline SlotParams bindSlot (juce::AudioProcessorValueTreeState& state, int slotIndex)
{
    const auto get = [&] (const char* n) { return state.getRawParameterValue (slotId (slotIndex, n)); };

    SlotParams p;
    p.gainDb  = get ("gain");
    p.pan     = get ("pan");
    p.mute    = get ("mute");
    p.solo    = get ("solo");
    p.keyLow  = get ("keyLow");
    p.keyHigh = get ("keyHigh");
    p.envOn   = get ("envOn");
    p.attack  = get ("attack");
    p.release = get ("release");
    return p;
}

} // namespace patched::params

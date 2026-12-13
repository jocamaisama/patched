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

inline juce::AudioProcessorValueTreeState::ParameterLayout createLayout()
{
    using namespace juce;
    AudioProcessorValueTreeState::ParameterLayout layout;

    layout.add (std::make_unique<AudioParameterChoice> (ParameterID { layerMode, 1 }, "Layer Mode",
                                                        StringArray { "Layer all", "Round robin", "Random" }, 0));
    layout.add (std::make_unique<AudioParameterFloat> (ParameterID { masterGain, 1 }, "Master Gain",
                                                       NormalisableRange<float> (-60.0f, 12.0f, 0.1f, 2.0f), 0.0f));

    const auto seconds = [] (float max) { return NormalisableRange<float> (0.0f, max, 0.001f, 0.3f); };

    for (int i = 0; i < RackEngine::numSlots; ++i)
    {
        auto group = std::make_unique<AudioProcessorParameterGroup> ("slot" + String (i + 1),
                                                                     "Slot " + String (i + 1), " | ");
        const auto name = [i] (const char* n) { return "Slot " + String (i + 1) + " " + n; };
        const auto id   = [i] (const char* n) { return ParameterID { slotId (i, n), 1 }; };

        group->addChild (std::make_unique<AudioParameterFloat> (id ("gain"), name ("Gain"),
                                                                NormalisableRange<float> (-60.0f, 12.0f, 0.1f, 2.0f), 0.0f));
        group->addChild (std::make_unique<AudioParameterFloat> (id ("pan"), name ("Pan"),
                                                                NormalisableRange<float> (-1.0f, 1.0f, 0.01f), 0.0f));
        group->addChild (std::make_unique<AudioParameterBool>  (id ("mute"), name ("Mute"), false));
        group->addChild (std::make_unique<AudioParameterBool>  (id ("solo"), name ("Solo"), false));
        group->addChild (std::make_unique<AudioParameterInt>   (id ("keyLow"),  name ("Key Low"),  0, 127, 0));
        group->addChild (std::make_unique<AudioParameterInt>   (id ("keyHigh"), name ("Key High"), 0, 127, 127));
        group->addChild (std::make_unique<AudioParameterInt>   (id ("velLow"),  name ("Vel Low"),  1, 127, 1));
        group->addChild (std::make_unique<AudioParameterInt>   (id ("velHigh"), name ("Vel High"), 1, 127, 127));
        group->addChild (std::make_unique<AudioParameterFloat> (id ("attack"),  name ("Attack"),  seconds (10.0f), 0.005f));
        group->addChild (std::make_unique<AudioParameterFloat> (id ("hold"),    name ("Hold"),    seconds (10.0f), 0.0f));
        group->addChild (std::make_unique<AudioParameterFloat> (id ("decay"),   name ("Decay"),   seconds (10.0f), 0.1f));
        group->addChild (std::make_unique<AudioParameterFloat> (id ("sustain"), name ("Sustain"),
                                                                NormalisableRange<float> (0.0f, 1.0f, 0.001f), 1.0f));
        group->addChild (std::make_unique<AudioParameterFloat> (id ("release"), name ("Release"), seconds (20.0f), 0.2f));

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
    p.velLow  = get ("velLow");
    p.velHigh = get ("velHigh");
    p.attack  = get ("attack");
    p.hold    = get ("hold");
    p.decay   = get ("decay");
    p.sustain = get ("sustain");
    p.release = get ("release");
    return p;
}

} // namespace patched::params

#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "Engine/RackEngine.h"

namespace patched
{

/** Saves and restores the hosted plugins of a rack.

    File layout (XML, also used for .patched rack presets):

        <PATCHED formatVersion="1">
          <PARAMS> ...AudioProcessorValueTreeState... </PARAMS>
          <SLOTS>
            <SLOT index="0" name="Vital">
              <PLUGIN ...PluginDescription.../>
              <STATE>base64 of the plugin's own state</STATE>
            </SLOT>
          </SLOTS>
        </PATCHED>

    A slot whose plugin is missing on this machine keeps its saved XML, so
    saving the rack again does not throw that layer away.
*/
namespace RackState
{
    inline constexpr int formatVersion = 1;

    /** Message thread (or under the processor's slot lock). */
    std::unique_ptr<juce::XmlElement> createSlotXml (const Slot& slot);
    std::unique_ptr<juce::XmlElement> createSlotsXml (const RackEngine& engine);

    struct SlotToRestore
    {
        int index = -1;
        juce::PluginDescription description;
        juce::MemoryBlock pluginState;
        std::unique_ptr<juce::XmlElement> originalXml;
    };

    /** Parses <SLOTS>. Invalid entries are skipped. */
    std::vector<SlotToRestore> parseSlotsXml (const juce::XmlElement& slotsXml);

    //==============================================================================
    // Effect chains: <CHAIN id=".." parallel="0|1"><INSERT pos="0" slot="3" bypass="0" mix="1">
    // <PLUGIN/><STATE/></INSERT>...</CHAIN>. Positions are chain order; "slot" is unused on load.

    /** Chain ids: 0..15 rack channels, 100 + bus for send buses, 200 for the master. */
    inline constexpr int busChainBase = 100, masterChainId = 200;

    std::unique_ptr<juce::XmlElement> createChainXml (int chainId, const EffectChain&);

    struct InsertToRestore
    {
        int position = 0;
        bool bypassed = false;
        float mix = 1.0f;
        bool hasPlugin = false;
        juce::PluginDescription description;
        juce::MemoryBlock pluginState;
        std::unique_ptr<juce::XmlElement> originalXml;
    };

    struct ChainToRestore
    {
        int chainId = -1;
        bool parallel = false;
        bool bypassed = false;
        std::vector<InsertToRestore> inserts;
    };

    ChainToRestore parseChainXml (const juce::XmlElement& chainXml);
}

} // namespace patched

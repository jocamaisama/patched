#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

namespace patched::pluginstate
{

/** Plugin preset files dropped on a rack or insert:
      .vstpreset  the standard VST3 preset file
      .fxp        a VST2 preset (works when the VST3 version reads its VST2 state, as most do)
      .fst        an FL Studio plugin state (best effort: FL's format isn't documented)

    Parsing is plain data work; apply() hands the state to the plugin.
*/
struct Parsed
{
    juce::String format;                     // "vstpreset", "fxp", "fst"
    juce::MemoryBlock component, controller; // VST3 component / edit-controller state, or a VST2 chunk
    juce::String vst3ClassId;                // 32 hex characters, when the file names its plugin
    juce::MemoryBlock vst3Guid;              // 16 raw bytes (from .fst)
    juce::String pluginName;
    juce::String displayName;                // .fst: the name FL showed ("Vendor - Plugin")
    juce::String vendor, pluginPath;         // .fst: where the plugin was on the machine that saved it
    int vst2UniqueId = 0;                    // .fst: set when FL hosted the VST2 version
    std::vector<float> parameters;           // .fxp parameter lists (no chunk)
    juce::MemoryBlock raw;                   // the whole .fxp file (VST2 plugins read it directly)
    juce::String error;

    bool ok() const   { return error.isEmpty(); }
};

bool isStateFile (const juce::File&);
juce::String wildcard();   // for file choosers

Parsed parse (const juce::File&);
Parsed parseVstPreset (const juce::MemoryBlock&);
Parsed parseFxp (const juce::MemoryBlock&);
Parsed parseFst (const juce::MemoryBlock&);
/** Every plugin in an .fst. A saved FL mixer track holds one per effect slot, in slot order. */
std::vector<Parsed> parseFstAll (const juce::MemoryBlock&);
std::vector<Parsed> parseFstAll (const juce::File&);

/** JUCE's uniqueId for a VST3 class, from the class ID as hex text. */
int uniqueIdForClassId (const juce::String& hex32);
/** Both byte orders a raw 16-byte VST3 class ID can be stored in. */
std::array<int, 2> uniqueIdsForGuid (const juce::MemoryBlock& sixteenBytes);

/** Loads the state into the plugin. On failure `message` says why; on success it says what happened.
    With dryRun, only checks that it would load (nothing changes). */
bool apply (juce::AudioPluginInstance&, const Parsed&, juce::String& message, bool dryRun = false);

} // namespace patched::pluginstate

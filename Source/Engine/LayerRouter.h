#pragma once

#include <array>
#include <cstdint>
#include <juce_core/juce_core.h>

namespace patched
{

/** How a note-on is shared between the slots that can play it. */
enum class LayerMode
{
    all = 0,      // every eligible slot plays (classic layering)
    random,       // one eligible slot, picked at random
    sequential    // eligible slots take turns, in order
};

/** Decides which slots receive each note, and remembers who owns it so the
    matching note-off always reaches the same slots.

    Pure logic, no JUCE audio types: easy to unit test. Real-time safe.
*/
class LayerRouter
{
public:
    static constexpr int maxSlots = 32;
    using SlotMask = std::uint32_t;

    /** Returns the slots that should start this note, and records them as owners. */
    SlotMask noteOn (int channel, int note, SlotMask eligible, LayerMode mode) noexcept;

    /** Returns the slots that own this note, and forgets it. */
    SlotMask noteOff (int channel, int note) noexcept;

    /** Returns every slot that currently holds any note. */
    SlotMask allOwners() const noexcept;

    void reset() noexcept;
    void setRandomSeed (juce::int64 seed) noexcept   { random.setSeed (seed); }

    static bool contains (SlotMask mask, int slot) noexcept   { return (mask >> slot) & 1u; }

private:
    static int countBits (SlotMask m) noexcept;
    static int nthSetBit (SlotMask m, int n) noexcept;

    std::array<std::array<SlotMask, 128>, 16> owners {};
    int roundRobinCursor = 0;
    juce::Random random;
};

} // namespace patched

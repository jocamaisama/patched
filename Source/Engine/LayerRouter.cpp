#include "LayerRouter.h"

namespace patched
{

int LayerRouter::countBits (SlotMask m) noexcept
{
    int n = 0;
    for (; m != 0; m &= m - 1)
        ++n;
    return n;
}

int LayerRouter::nthSetBit (SlotMask m, int n) noexcept
{
    for (int bit = 0; bit < maxSlots; ++bit)
        if (contains (m, bit) && n-- == 0)
            return bit;
    return -1;
}

LayerRouter::SlotMask LayerRouter::noteOn (int channel, int note, SlotMask eligible, LayerMode mode) noexcept
{
    if (channel < 1 || channel > 16 || note < 0 || note > 127)
        return 0;

    SlotMask chosen = 0;
    const int count = countBits (eligible);

    if (count > 0)
    {
        switch (mode)
        {
            case LayerMode::all:
                chosen = eligible;
                break;

            case LayerMode::sequential:
            {
                // Next eligible slot at or after the cursor, wrapping around.
                for (int i = 0; i < maxSlots; ++i)
                {
                    const int slot = (roundRobinCursor + i) % maxSlots;
                    if (contains (eligible, slot))
                    {
                        chosen = SlotMask (1) << slot;
                        roundRobinCursor = (slot + 1) % maxSlots;
                        break;
                    }
                }
                break;
            }

            case LayerMode::random:
                chosen = SlotMask (1) << nthSetBit (eligible, random.nextInt (count));
                break;
        }
    }

    // A retriggered note keeps its previous owners too, so their note-offs still arrive.
    owners[(size_t) channel - 1][(size_t) note] |= chosen;
    return chosen;
}

LayerRouter::SlotMask LayerRouter::noteOff (int channel, int note) noexcept
{
    if (channel < 1 || channel > 16 || note < 0 || note > 127)
        return 0;

    auto& entry = owners[(size_t) channel - 1][(size_t) note];
    const auto result = entry;
    entry = 0;
    return result;
}

LayerRouter::SlotMask LayerRouter::allOwners() const noexcept
{
    SlotMask m = 0;
    for (auto& ch : owners)
        for (auto o : ch)
            m |= o;
    return m;
}

void LayerRouter::reset() noexcept
{
    for (auto& ch : owners)
        ch.fill (0);
    roundRobinCursor = 0;
}

} // namespace patched

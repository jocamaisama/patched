#pragma once

#include <atomic>

namespace patched
{

/** A level for meters: the audio thread pushes each block's peak; the UI either
    reads the last block's peak, or takes the loudest peak since it last looked
    (so short peaks between screen refreshes aren't missed). Lock-free. */
class PeakMeter
{
public:
    void push (float blockPeak) noexcept
    {
        last.store (blockPeak, std::memory_order_relaxed);
        float current = held.load (std::memory_order_relaxed);
        while (blockPeak > current && ! held.compare_exchange_weak (current, blockPeak, std::memory_order_relaxed)) {}
    }

    float getLast() const noexcept   { return last.load (std::memory_order_relaxed); }
    float take() noexcept            { return held.exchange (0.0f, std::memory_order_relaxed); }

private:
    std::atomic<float> last { 0.0f }, held { 0.0f };
};

} // namespace patched

#pragma once

#include <juce_audio_basics/juce_audio_basics.h>

namespace patched
{

/** A stereo delay line used to line signals up when plugins add latency.
    Memory is set aside with allocate() on the message thread; process() never
    allocates. When the delay changes, the line is cleared so no stale audio
    comes out (a short gap is better than a burst of old sound). */
class LatencyDelay
{
public:
    /** Message thread (or prepare). Sets the longest delay this line can give. */
    void allocate (int maxDelaySamples)
    {
        int size = 1;
        while (size < maxDelaySamples + 1)
            size <<= 1;
        if (buffer.getNumSamples() != size)
            buffer.setSize (2, size);
        buffer.clear();
        mask = size - 1;
        writePos = 0;
        currentDelay = 0;
    }

    int getMaxDelay() const noexcept   { return mask; }

    /** Delays left and right in place by `delay` samples (clamped to the capacity).
        Pass right = nullptr for mono. */
    void process (float* left, float* right, int numSamples, int delay) noexcept
    {
        if (mask == 0)
            return;

        delay = juce::jlimit (0, mask, delay);
        if (delay != currentDelay)
        {
            buffer.clear();
            currentDelay = delay;
        }
        if (delay == 0)
            return;   // nothing to do; the line was cleared when it went to 0

        float* bl = buffer.getWritePointer (0);
        float* br = buffer.getWritePointer (1);
        int w = writePos;

        for (int i = 0; i < numSamples; ++i)
        {
            const int r = (w - delay) & mask;
            bl[w] = left[i];
            left[i] = bl[r];
            if (right != nullptr)
            {
                br[w] = right[i];
                right[i] = br[r];
            }
            w = (w + 1) & mask;
        }
        writePos = w;
    }

private:
    juce::AudioBuffer<float> buffer;
    int mask = 0;
    int writePos = 0;
    int currentDelay = 0;
};

} // namespace patched

#include "EffectChain.h"

namespace patched
{

//==============================================================================
void InsertSlot::prepare (double newSampleRate, int maximumBlockSize)
{
    sampleRate = newSampleRate;
    maxBlockSize = juce::jmax (1, maximumBlockSize);
    emptyMidi.ensureSize (64);

    const juce::SpinLock::ScopedLockType lock (audioLock);
    if (plugin != nullptr)
    {
        plugin->setRateAndBufferSizeDetails (sampleRate, maxBlockSize);
        plugin->prepareToPlay (sampleRate, maxBlockSize);
        scratch.setSize (juce::jmax (2, plugin->getTotalNumInputChannels(), plugin->getTotalNumOutputChannels()), maxBlockSize);
    }
}

void InsertSlot::releaseResources()
{
    const juce::SpinLock::ScopedLockType lock (audioLock);
    if (plugin != nullptr)
        plugin->releaseResources();
}

std::unique_ptr<juce::AudioPluginInstance> InsertSlot::setPlugin (std::unique_ptr<juce::AudioPluginInstance> newPlugin)
{
    JUCE_ASSERT_MESSAGE_THREAD
    juce::AudioBuffer<float> newScratch;

    if (newPlugin != nullptr)
    {
        // Ask for stereo in and out where the effect supports it.
        auto layout = newPlugin->getBusesLayout();
        if (layout.inputBuses.size() > 0)  layout.inputBuses.getReference (0)  = juce::AudioChannelSet::stereo();
        if (layout.outputBuses.size() > 0) layout.outputBuses.getReference (0) = juce::AudioChannelSet::stereo();
        newPlugin->setBusesLayout (layout);

        newPlugin->setRateAndBufferSizeDetails (sampleRate, maxBlockSize);
        newPlugin->prepareToPlay (sampleRate, maxBlockSize);
        newScratch.setSize (juce::jmax (2, newPlugin->getTotalNumInputChannels(), newPlugin->getTotalNumOutputChannels()), maxBlockSize);
        missingPluginXml.reset();
    }

    {
        const juce::SpinLock::ScopedLockType lock (audioLock);
        std::swap (plugin, newPlugin);
        std::swap (scratch, newScratch);
        occupied.store (plugin != nullptr, std::memory_order_release);
    }

    if (newPlugin != nullptr)
        newPlugin->releaseResources();
    return newPlugin;
}

bool InsertSlot::runPlugin (const juce::AudioBuffer<float>& in, int numSamples) noexcept
{
    // Caller holds the lock and has checked plugin/scratch.
    juce::AudioBuffer<float> block (scratch.getArrayOfWritePointers(), scratch.getNumChannels(), numSamples);
    block.clear();

    const int numIn = juce::jmax (1, plugin->getTotalNumInputChannels());
    for (int ch = 0; ch < juce::jmin (numIn, block.getNumChannels()); ++ch)
        block.copyFrom (ch, 0, in, juce::jmin (ch, in.getNumChannels() - 1), 0, numSamples);

    emptyMidi.clear();
    plugin->processBlock (block, emptyMidi);

    // A mono effect feeds both sides.
    if (plugin->getTotalNumOutputChannels() == 1 && block.getNumChannels() > 1)
        block.copyFrom (1, 0, block, 0, 0, numSamples);

    return true;
}

bool InsertSlot::process (juce::AudioBuffer<float>& stereo, int numSamples) noexcept
{
    if (bypassed.load (std::memory_order_relaxed))
        return false;

    const juce::SpinLock::ScopedTryLockType lock (audioLock);
    if (! lock.isLocked() || plugin == nullptr || numSamples > scratch.getNumSamples())
        return false;

    runPlugin (stereo, numSamples);

    const float wet = juce::jlimit (0.0f, 1.0f, (mixEffective != nullptr ? *mixEffective : mix).load (std::memory_order_relaxed));
    for (int ch = 0; ch < 2; ++ch)
    {
        auto* d = stereo.getWritePointer (ch);
        const auto* w = scratch.getReadPointer (juce::jmin (ch, scratch.getNumChannels() - 1));
        for (int i = 0; i < numSamples; ++i)
            d[i] = d[i] * (1.0f - wet) + w[i] * wet;
    }
    return true;
}

bool InsertSlot::processInto (const juce::AudioBuffer<float>& source, juce::AudioBuffer<float>& dest, int numSamples) noexcept
{
    if (bypassed.load (std::memory_order_relaxed))
        return false;

    const juce::SpinLock::ScopedTryLockType lock (audioLock);
    if (! lock.isLocked() || plugin == nullptr || numSamples > scratch.getNumSamples())
        return false;

    runPlugin (source, numSamples);

    const float wet = juce::jlimit (0.0f, 1.0f, (mixEffective != nullptr ? *mixEffective : mix).load (std::memory_order_relaxed));
    for (int ch = 0; ch < 2; ++ch)
    {
        auto* d = dest.getWritePointer (ch);
        const auto* s = source.getReadPointer (ch);
        const auto* w = scratch.getReadPointer (juce::jmin (ch, scratch.getNumChannels() - 1));
        for (int i = 0; i < numSamples; ++i)
            d[i] = s[i] * (1.0f - wet) + w[i] * wet;
    }
    return true;
}

//==============================================================================
EffectChain::EffectChain()
{
    for (int i = 0; i < numInserts; ++i)
    {
        slots[(size_t) i] = std::make_unique<InsertSlot>();
        order[(size_t) i].store (i);
    }
}

void EffectChain::prepare (double sampleRate, int maxBlockSize)
{
    for (auto& s : slots)
        s->prepare (sampleRate, maxBlockSize);
    dry.setSize (2, maxBlockSize);
    acc.setSize (2, maxBlockSize);
    tmp.setSize (2, maxBlockSize);
}

void EffectChain::releaseResources()
{
    for (auto& s : slots)
        s->releaseResources();
}

InsertSlot& EffectChain::getInsert (int position) noexcept
{
    return *slots[(size_t) order[(size_t) position].load()];
}

const InsertSlot& EffectChain::getInsert (int position) const noexcept
{
    return *slots[(size_t) order[(size_t) position].load()];
}

void EffectChain::moveInsert (int from, int to)
{
    JUCE_ASSERT_MESSAGE_THREAD
    if (! juce::isPositiveAndBelow (from, numInserts) || ! juce::isPositiveAndBelow (to, numInserts) || from == to)
        return;

    std::array<int, numInserts> current;
    for (int i = 0; i < numInserts; ++i)
        current[(size_t) i] = order[(size_t) i].load();

    const int moving = current[(size_t) from];
    if (from < to)
        std::move (current.begin() + from + 1, current.begin() + to + 1, current.begin() + from);
    else
        std::move_backward (current.begin() + to, current.begin() + from, current.begin() + from + 1);
    current[(size_t) to] = moving;

    // Each position is written atomically; a block that reads mid-update simply
    // processes the old or the new slot at that position.
    for (int i = 0; i < numInserts; ++i)
        order[(size_t) i].store (current[(size_t) i]);
}

bool EffectChain::hasAnyEffect() const noexcept
{
    for (auto& s : slots)
        if (s->hasPlugin())
            return true;
    return false;
}

void EffectChain::process (juce::AudioBuffer<float>& stereo, int numSamples) noexcept
{
    if (numSamples > dry.getNumSamples())
        return;

    if (! parallel.load (std::memory_order_relaxed))
    {
        for (int p = 0; p < numInserts; ++p)
            getInsert (p).process (stereo, numSamples);
        return;
    }

    // Parallel: every active insert hears the same dry signal; results are averaged.
    for (int ch = 0; ch < 2; ++ch)
        dry.copyFrom (ch, 0, stereo, ch, 0, numSamples);

    acc.clear (0, numSamples);
    int active = 0;
    juce::AudioBuffer<float> t (tmp.getArrayOfWritePointers(), 2, numSamples);

    for (int p = 0; p < numInserts; ++p)
    {
        if (getInsert (p).processInto (dry, t, numSamples))
        {
            for (int ch = 0; ch < 2; ++ch)
                acc.addFrom (ch, 0, t, ch, 0, numSamples);
            ++active;
        }
    }

    if (active == 0)
        return;

    const float scale = 1.0f / (float) active;
    for (int ch = 0; ch < 2; ++ch)
    {
        stereo.copyFrom (ch, 0, acc, ch, 0, numSamples);
        stereo.applyGain (ch, 0, numSamples, scale);
    }
}

} // namespace patched

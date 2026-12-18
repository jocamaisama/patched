#include "RackState.h"

namespace patched::RackState
{

std::unique_ptr<juce::XmlElement> createSlotXml (const Slot& slot)
{
    if (auto* plugin = slot.getPlugin())
    {
        auto xml = std::make_unique<juce::XmlElement> ("SLOT");
        xml->setAttribute ("index", slot.getIndex());
        xml->setAttribute ("name", plugin->getName());

        xml->addChildElement (plugin->getPluginDescription().createXml().release());

        juce::MemoryBlock state;
        plugin->getStateInformation (state);
        xml->createNewChildElement ("STATE")->addTextElement (state.toBase64Encoding());
        if (slot.windowBounds.isNotEmpty())
            xml->setAttribute ("window", slot.windowBounds);
        return xml;
    }

    if (slot.missingPluginXml != nullptr)
        return std::make_unique<juce::XmlElement> (*slot.missingPluginXml);

    return nullptr;
}

std::unique_ptr<juce::XmlElement> createSlotsXml (const RackEngine& engine)
{
    auto slots = std::make_unique<juce::XmlElement> ("SLOTS");

    for (int i = 0; i < RackEngine::numSlots; ++i)
        if (auto slotXml = createSlotXml (engine.getSlot (i)))
            slots->addChildElement (slotXml.release());

    return slots;
}

std::vector<SlotToRestore> parseSlotsXml (const juce::XmlElement& slotsXml)
{
    std::vector<SlotToRestore> result;

    for (auto* slotXml : slotsXml.getChildWithTagNameIterator ("SLOT"))
    {
        SlotToRestore entry;
        entry.index = slotXml->getIntAttribute ("index", -1);

        if (entry.index < 0 || entry.index >= RackEngine::numSlots)
            continue;

        auto* pluginXml = slotXml->getChildByName ("PLUGIN");
        if (pluginXml == nullptr || ! entry.description.loadFromXml (*pluginXml))
            continue;

        if (auto* stateXml = slotXml->getChildByName ("STATE"))
            entry.pluginState.fromBase64Encoding (stateXml->getAllSubText());

        entry.originalXml = std::make_unique<juce::XmlElement> (*slotXml);
        result.push_back (std::move (entry));
    }

    return result;
}

static void addPluginXml (juce::XmlElement& parent, juce::AudioPluginInstance& plugin)
{
    parent.setAttribute ("name", plugin.getName());
    parent.addChildElement (plugin.getPluginDescription().createXml().release());
    juce::MemoryBlock state;
    plugin.getStateInformation (state);
    parent.createNewChildElement ("STATE")->addTextElement (state.toBase64Encoding());
}

std::unique_ptr<juce::XmlElement> createChainXml (int chainId, const EffectChain& chain)
{
    auto xml = std::make_unique<juce::XmlElement> ("CHAIN");
    xml->setAttribute ("id", chainId);
    xml->setAttribute ("parallel", chain.parallel.load() ? 1 : 0);
    if (chain.bypassed.load())
        xml->setAttribute ("bypass", 1);

    for (int pos = 0; pos < EffectChain::numInserts; ++pos)
    {
        const auto& insert = chain.getInsert (pos);

        if (insert.getPlugin() == nullptr && insert.missingPluginXml == nullptr)
            continue;

        juce::XmlElement* ix = nullptr;
        if (insert.getPlugin() == nullptr)
        {
            ix = new juce::XmlElement (*insert.missingPluginXml);
        }
        else
        {
            ix = new juce::XmlElement ("INSERT");
            addPluginXml (*ix, *insert.getPlugin());
            if (insert.windowBounds.isNotEmpty())
                ix->setAttribute ("window", insert.windowBounds);
        }

        ix->setAttribute ("pos", pos);
        ix->setAttribute ("bypass", insert.bypassed.load() ? 1 : 0);
        ix->setAttribute ("mix", (double) insert.mix.load());
        xml->addChildElement (ix);
    }

    return xml;
}

ChainToRestore parseChainXml (const juce::XmlElement& chainXml)
{
    ChainToRestore chain;
    chain.chainId = chainXml.getIntAttribute ("id", -1);
    chain.parallel = chainXml.getIntAttribute ("parallel") != 0;
    chain.bypassed = chainXml.getIntAttribute ("bypass") != 0;

    for (auto* ix : chainXml.getChildWithTagNameIterator ("INSERT"))
    {
        InsertToRestore entry;
        entry.position = ix->getIntAttribute ("pos", -1);
        if (! juce::isPositiveAndBelow (entry.position, EffectChain::numInserts))
            continue;

        entry.bypassed = ix->getIntAttribute ("bypass") != 0;
        entry.mix = (float) ix->getDoubleAttribute ("mix", 1.0);

        if (auto* pluginXml = ix->getChildByName ("PLUGIN"))
            entry.hasPlugin = entry.description.loadFromXml (*pluginXml);

        if (auto* stateXml = ix->getChildByName ("STATE"))
            entry.pluginState.fromBase64Encoding (stateXml->getAllSubText());

        entry.originalXml = std::make_unique<juce::XmlElement> (*ix);
        chain.inserts.push_back (std::move (entry));
    }

    return chain;
}

} // namespace patched::RackState

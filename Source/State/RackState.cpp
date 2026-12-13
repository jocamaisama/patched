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

} // namespace patched::RackState

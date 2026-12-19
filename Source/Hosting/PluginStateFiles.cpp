#include "PluginStateFiles.h"

namespace patched::pluginstate
{

namespace
{
    juce::uint32 readU32LE (const juce::uint8* p) { return juce::ByteOrder::littleEndianInt (p); }
    juce::uint32 readU32BE (const juce::uint8* p) { return juce::ByteOrder::bigEndianInt (p); }
    juce::uint64 readU64LE (const juce::uint8* p) { return juce::ByteOrder::littleEndianInt64 (p); }

    juce::String simplified (const juce::String& s)
    {
        return s.toLowerCase().retainCharacters ("abcdefghijklmnopqrstuvwxyz0123456789");
    }

    bool namesMatch (const juce::String& a, const juce::String& b)
    {
        const auto x = simplified (a), y = simplified (b);
        return x.isNotEmpty() && y.isNotEmpty() && (x.contains (y) || y.contains (x));
    }

    juce::uint32 makeLong (juce::uint8 a, juce::uint8 b, juce::uint8 c, juce::uint8 d)
    {
        return ((juce::uint32) a << 24) | ((juce::uint32) b << 16) | ((juce::uint32) c << 8) | (juce::uint32) d;
    }

    /** Walks { id (4), size (8), data } records; false if they don't fit the data exactly. */
    template <typename Fn>
    bool readRecords (const juce::uint8* d, size_t size, Fn&& onRecord)
    {
        size_t r = 0;
        int count = 0;
        while (r + 12 <= size)
        {
            const auto id = readU32LE (d + r);
            const auto length = (size_t) readU64LE (d + r + 4);
            r += 12;
            if (length > size - r)
                return false;
            onRecord (id, d + r, length);
            r += length;
            ++count;
        }
        return count > 0 && r == size;
    }

    int hashLongs (const std::array<juce::uint32, 4>& longs)
    {
        juce::uint32 value = 0;   // the same hash JUCE uses for PluginDescription::uniqueId
        for (auto l : longs)
            value = value * 31 + l;
        return (int) value;
    }
}

bool isStateFile (const juce::File& f)
{
    return f.hasFileExtension ("vstpreset;fxp;fst");
}

juce::String wildcard()
{
    return "*.vstpreset;*.fxp;*.fst";
}

Parsed parse (const juce::File& file)
{
    juce::MemoryBlock data;
    if (! file.loadFileAsData (data) || data.getSize() < 8)
    {
        Parsed p;
        p.error = "Couldn't read " + file.getFileName();
        return p;
    }
    if (file.hasFileExtension ("vstpreset")) return parseVstPreset (data);
    if (file.hasFileExtension ("fxp"))       return parseFxp (data);
    return parseFst (data);
}

//==============================================================================
Parsed parseVstPreset (const juce::MemoryBlock& data)
{
    Parsed p;
    p.format = "vstpreset";
    const auto* d = static_cast<const juce::uint8*> (data.getData());
    const auto size = data.getSize();

    if (size < 48 || std::memcmp (d, "VST3", 4) != 0)
    {
        p.error = "Not a VST3 preset file";
        return p;
    }
    p.vst3ClassId = juce::String::fromUTF8 (reinterpret_cast<const char*> (d + 8), 32);
    const auto listOffset = (size_t) readU64LE (d + 40);
    if (listOffset + 8 > size || std::memcmp (d + listOffset, "List", 4) != 0)
    {
        p.error = "The preset file is damaged (no chunk list)";
        return p;
    }

    const auto count = (size_t) readU32LE (d + listOffset + 4);
    for (size_t i = 0; i < count; ++i)
    {
        const size_t entry = listOffset + 8 + i * 20;
        if (entry + 20 > size)
            break;
        const auto offset = (size_t) readU64LE (d + entry + 4);
        const auto length = (size_t) readU64LE (d + entry + 12);
        if (offset + length > size)
            continue;
        if (std::memcmp (d + entry, "Comp", 4) == 0) p.component.replaceAll (d + offset, length);
        if (std::memcmp (d + entry, "Cont", 4) == 0) p.controller.replaceAll (d + offset, length);
    }
    if (p.component.isEmpty())
        p.error = "The preset file has no plugin state in it";
    return p;
}

//==============================================================================
Parsed parseFxp (const juce::MemoryBlock& data)
{
    Parsed p;
    p.format = "fxp";
    p.raw = data;
    const auto* d = static_cast<const juce::uint8*> (data.getData());
    const auto size = data.getSize();

    if (size < 56 || std::memcmp (d, "CcnK", 4) != 0)
    {
        p.error = "Not an .fxp preset";
        return p;
    }
    p.pluginName = juce::String::fromUTF8 (reinterpret_cast<const char*> (d + 28), 28).trim();   // the program name

    if (std::memcmp (d + 8, "FPCh", 4) == 0)
    {
        const auto chunkSize = (size_t) readU32BE (d + 56);
        if (60 + chunkSize > size)
        {
            p.error = "The .fxp file is damaged";
            return p;
        }
        p.component.replaceAll (d + 60, chunkSize);
        p.pluginName = {};
    }
    else if (std::memcmp (d + 8, "FxCk", 4) == 0)
    {
        const auto numParams = (size_t) readU32BE (d + 24);
        for (size_t i = 0; i < numParams && 56 + i * 4 + 4 <= size; ++i)
        {
            const auto bits = readU32BE (d + 56 + i * 4);
            float v;
            std::memcpy (&v, &bits, 4);
            p.parameters.push_back (v);
        }
        p.pluginName = {};
    }
    else
    {
        p.error = "This is a preset bank (.fxb style), not a single preset";
    }
    return p;
}

//==============================================================================
static Parsed parseFstPlugin (const juce::uint8* pluginData, size_t pluginDataSize, const juce::String& displayName)
{
    Parsed p;
    p.format = "fst";
    p.displayName = displayName;

    if (pluginData == nullptr || pluginDataSize < 4)
    {
        p.error = "No plugin state found in this .fst";
        return p;
    }

    // Fruity Wrapper data: a format number (8 to 12 seen so far), then records of
    // { id (4 bytes), size (8 bytes), data }. FL's own plugins don't use this layout.
    if (! readRecords (pluginData + 4, pluginDataSize - 4, [&p] (juce::uint32 recordId, const juce::uint8* rec, size_t recordSize)
        {
            auto text = [&] { return juce::String::fromUTF8 (reinterpret_cast<const char*> (rec), (int) recordSize)
                                         .trimCharactersAtEnd (juce::String::charToString (0)).trim(); };
            switch (recordId)
            {
                case 51: if (recordSize == 4) p.vst2UniqueId = (int) readU32LE (rec); break;
                case 52: if (recordSize == 16) p.vst3Guid.replaceAll (rec, 16); break;
                case 53: p.component.replaceAll (rec, recordSize); break;
                case 54: p.pluginName = text(); break;
                case 55: p.pluginPath = text(); break;
                case 56: p.vendor = text(); break;
                default: break;
            }
        }))
    {
        p.error = "This .fst is from one of FL's own plugins, not a VST, so PATCHED can't load it";
        return p;
    }

    // For VST3 plugins FL wraps the state in records too: 3 is the component state, 2 the controller's.
    if (p.component.getSize() > 16 && readU32LE (static_cast<const juce::uint8*> (p.component.getData())) == 1)
    {
        juce::MemoryBlock component, controller;
        bool sawComponent = false;
        const auto* state = static_cast<const juce::uint8*> (p.component.getData());
        if (readRecords (state + 4, p.component.getSize() - 4, [&] (juce::uint32 id, const juce::uint8* rec, size_t size)
            {
                if (id == 3) { component.replaceAll (rec, size); sawComponent = true; }
                if (id == 2) controller.replaceAll (rec, size);
            }) && sawComponent)
        {
            p.component = component;
            p.controller = controller;
        }
    }

    if (p.pluginName.isEmpty())
        p.pluginName = displayName;

    // VST2: FL puts a 21-byte header in front of the plugin's own chunk:
    // int32 -9, byte 13, int32 -2, int64 chunk size, int32 0. Only the chunk after it
    // belongs to the plugin; handing the header over crashes some (LFOTool did).
    if (p.vst2UniqueId != 0)
    {
        const auto* st = static_cast<const juce::uint8*> (p.component.getData());
        const auto total = p.component.getSize();
        constexpr size_t headerSize = 21;
        if (total > headerSize && readU32LE (st) == 0xfffffff7u
            && (juce::uint64) readU32LE (st + 9) + ((juce::uint64) readU32LE (st + 13) << 32) == total - headerSize)
        {
            p.component = juce::MemoryBlock (st + headerSize, total - headerSize);
        }
        else
        {
            // An unknown layout could crash the plugin, so don't guess.
            p.error = "PATCHED doesn't recognise how FL saved this VST2's settings, so it won't risk loading them";
        }
    }

    // Some states are a whole VST3 preset inside.
    if (p.component.getSize() > 48 && std::memcmp (p.component.getData(), "VST3", 4) == 0)
    {
        auto inner = parseVstPreset (p.component);
        if (inner.ok())
        {
            p.component = inner.component;
            p.controller = inner.controller;
            p.vst3ClassId = inner.vst3ClassId;
        }
    }

    if (p.component.isEmpty())
        p.error = "No plugin state found in this .fst";
    return p;
}

std::vector<Parsed> parseFstAll (const juce::MemoryBlock& data)
{
    std::vector<Parsed> result;
    const auto* d = static_cast<const juce::uint8*> (data.getData());
    const auto size = data.getSize();

    // FL files: "FLhd" header, then "FLdt" with a stream of events.
    size_t pos = 0, end = size;
    if (size >= 8 && std::memcmp (d, "FLhd", 4) == 0)
    {
        pos = 8 + readU32LE (d + 4);
        if (pos + 8 <= size && std::memcmp (d + pos, "FLdt", 4) == 0)
        {
            end = juce::jmin (size, pos + 8 + (size_t) readU32LE (d + pos + 4));
            pos += 8;
        }
    }

    juce::String displayName;

    while (pos < end)
    {
        const int id = d[pos++];
        if (id < 64)        { pos += 1; continue; }
        if (id < 128)       { pos += 2; continue; }
        if (id < 192)       { pos += 4; continue; }

        size_t length = 0;
        int shift = 0;
        while (pos < end)
        {
            const auto b = d[pos++];
            length |= (size_t) (b & 0x7f) << shift;
            shift += 7;
            if ((b & 0x80) == 0 || shift > 28)
                break;
        }
        if (pos + length > end)
            break;

        if (id == 212)        // a new plugin starts (mixer tracks hold several)
        {
            displayName = {};
        }
        else if (id == 213)   // plugin data
        {
            result.push_back (parseFstPlugin (d + pos, length, displayName));
            displayName = {};
        }
        else if (id == 203 && length > 0)   // the name shown in FL
        {
            displayName = (length >= 2 && d[pos + 1] == 0) ? juce::String (juce::CharPointer_UTF16 (reinterpret_cast<const juce::CharPointer_UTF16::CharType*> (d + pos)), length / 2)
                                                           : juce::String::fromUTF8 (reinterpret_cast<const char*> (d + pos), (int) length);
            displayName = displayName.trimCharactersAtEnd (juce::String::charToString (0)).trim();
        }
        pos += length;
    }

    return result;
}

std::vector<Parsed> parseFstAll (const juce::File& file)
{
    juce::MemoryBlock data;
    if (! file.loadFileAsData (data))
        return {};
    return parseFstAll (data);
}

Parsed parseFst (const juce::MemoryBlock& data)
{
    auto all = parseFstAll (data);
    if (all.empty())
    {
        Parsed p;
        p.format = "fst";
        p.error = "No plugin state found in this .fst";
        return p;
    }
    // A mixer-track file dropped on one effect: use the first plugin that parsed.
    for (auto& p : all)
        if (p.ok())
            return std::move (p);
    return std::move (all.front());
}

//==============================================================================
int uniqueIdForClassId (const juce::String& hex)
{
    if (hex.length() < 32)
        return 0;
    std::array<juce::uint32, 4> longs {};
    for (int i = 0; i < 4; ++i)
        longs[(size_t) i] = (juce::uint32) hex.substring (i * 8, i * 8 + 8).getHexValue64();
    return hashLongs (longs);
}

std::array<int, 2> uniqueIdsForGuid (const juce::MemoryBlock& guid)
{
    if (guid.getSize() != 16)
        return { 0, 0 };
    const auto* b = static_cast<const juce::uint8*> (guid.getData());
    // Windows (COM) byte order, then plain order.
    const std::array<juce::uint32, 4> com { makeLong (b[3], b[2], b[1], b[0]), makeLong (b[5], b[4], b[7], b[6]),
                                            makeLong (b[8], b[9], b[10], b[11]), makeLong (b[12], b[13], b[14], b[15]) };
    const std::array<juce::uint32, 4> plain { makeLong (b[0], b[1], b[2], b[3]), makeLong (b[4], b[5], b[6], b[7]),
                                              makeLong (b[8], b[9], b[10], b[11]), makeLong (b[12], b[13], b[14], b[15]) };
    return { hashLongs (com), hashLongs (plain) };
}

bool apply (juce::AudioPluginInstance& plugin, const Parsed& parsed, juce::String& message, bool dryRun)
{
    if (! parsed.ok())
    {
        message = parsed.error;
        return false;
    }

    const auto desc = plugin.getPluginDescription();
    const auto label = parsed.format == "fst" ? juce::String ("FL Studio state") : "." + parsed.format;

    // Refuse states that name a different plugin: a plugin fed someone else's state can misbehave.
    bool identified = false;
    if (parsed.vst3ClassId.isNotEmpty() && desc.pluginFormatName == "VST3")
    {
        const int id = uniqueIdForClassId (parsed.vst3ClassId);
        if (id != desc.uniqueId && id != desc.deprecatedUid)
        {
            message = "That " + label + " is for a different plugin than " + plugin.getName() + ".";
            return false;
        }
        identified = true;
    }
    if (! identified && parsed.vst3Guid.getSize() == 16 && desc.pluginFormatName == "VST3")
    {
        const auto ids = uniqueIdsForGuid (parsed.vst3Guid);
        identified = ids[0] == desc.uniqueId || ids[1] == desc.uniqueId || ids[0] == desc.deprecatedUid || ids[1] == desc.deprecatedUid;
    }
    if (! identified && parsed.pluginName.isNotEmpty() && parsed.format == "fst"
        && ! namesMatch (parsed.pluginName, desc.name) && ! namesMatch (parsed.pluginName, plugin.getName()))
    {
        message = "That FL Studio state is for \"" + parsed.pluginName + "\", not " + plugin.getName() + ".";
        return false;
    }

    // VST2 plugins take .fxp files and chunks directly.
    if (auto* vst2 = plugin.getVSTClient())
    {
        if (dryRun)
            return true;
        const auto& data = parsed.format == "fxp" ? parsed.raw : parsed.component;
        const juce::Span<const std::byte> span (static_cast<const std::byte*> (data.getData()), data.getSize());
        // FL saves a VST2's whole state the way DAWs do (the "bank" chunk, as JUCE's own
        // getStateInformation does too), so it goes back in as a bank, not a single program.
        const bool ok = parsed.format == "fxp" ? vst2->loadFromFXBFile (span)
                                               : vst2->setChunkData (span, parsed.format != "fst");
        message = ok ? "Loaded the " + label + " into " + plugin.getName() + "."
                     : plugin.getName() + " didn't accept that " + label + ".";
        return ok;
    }

    if (parsed.parameters.empty() && desc.pluginFormatName != "VST3")
    {
        message = label + " files can only be loaded into VST3 and VST2 plugins.";
        return false;
    }
    if (dryRun)
        return true;

    if (! parsed.parameters.empty())
    {
        auto& params = plugin.getParameters();
        const int n = juce::jmin ((int) parsed.parameters.size(), params.size());
        for (int i = 0; i < n; ++i)
            params[i]->setValueNotifyingHost (juce::jlimit (0.0f, 1.0f, parsed.parameters[(size_t) i]));
        message = "Loaded " + juce::String (n) + " settings from the .fxp into " + plugin.getName() + ".";
        return n > 0;
    }

    // JUCE's VST3 host reads its state as XML holding the component and controller states.
    juce::XmlElement state ("VST3PluginState");
    state.createNewChildElement ("IComponent")->addTextElement (parsed.component.toBase64Encoding());
    if (! parsed.controller.isEmpty())
        state.createNewChildElement ("IEditController")->addTextElement (parsed.controller.toBase64Encoding());
    juce::MemoryBlock block;
    juce::AudioProcessor::copyXmlToBinary (state, block);
    plugin.setStateInformation (block.getData(), (int) block.getSize());

    message = "Loaded the " + label + " into " + plugin.getName()
              + (parsed.format == "vstpreset" ? juce::String (".") : juce::String (" (if it sounds unchanged, this plugin doesn't accept it)."));
    return true;
}

} // namespace patched::pluginstate

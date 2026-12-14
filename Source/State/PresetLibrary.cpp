#include "PresetLibrary.h"
#include <juce_audio_processors/juce_audio_processors.h>

namespace patched
{

namespace
{
    constexpr const char* indexName = "library.xml";

    juce::String cleanFolder (const juce::String& folder)
    {
        juce::StringArray parts;
        for (auto part : juce::StringArray::fromTokens (folder.replaceCharacter ('\\', '/'), "/", ""))
        {
            part = PresetLibrary::sanitiseName (part);
            if (part.isNotEmpty() && part != "." && part != "..")
                parts.add (part);
        }
        return parts.joinIntoString ("/");
    }

    juce::String joinPath (const juce::String& folder, const juce::String& fileName)
    {
        return folder.isEmpty() ? fileName : folder + "/" + fileName;
    }
}

PresetLibrary::PresetLibrary (juce::File r) : root (std::move (r))
{
    refresh();
}

juce::File PresetLibrary::defaultRoot()
{
    return juce::File::getSpecialLocation (juce::File::userDocumentsDirectory)
               .getChildFile ("PATCHED").getChildFile ("Presets");
}

juce::String PresetLibrary::sanitiseName (const juce::String& s)
{
    return juce::File::createLegalFileName (s.trim()).trim().trimCharactersAtEnd (".");
}

juce::StringArray PresetLibrary::parseTags (const juce::String& text)
{
    juce::StringArray tags;
    for (auto t : juce::StringArray::fromTokens (text, ",;", ""))
    {
        t = t.trim().toLowerCase();
        if (t.isNotEmpty())
            tags.addIfNotAlreadyThere (t);
    }
    return tags;
}

juce::File PresetLibrary::folderFile (const juce::String& folder) const
{
    const auto clean = cleanFolder (folder);
    return clean.isEmpty() ? root : root.getChildFile (clean);
}

juce::File PresetLibrary::fileFor (const juce::String& path) const
{
    return root.getChildFile (path);
}

juce::String PresetLibrary::relativePath (const juce::File& f) const
{
    return f.getRelativePathFrom (root).replaceCharacter ('\\', '/');
}

void PresetLibrary::loadIndex()
{
    index.clear();
    if (auto xml = juce::XmlDocument::parse (root.getChildFile (indexName)))
    {
        confirmDeletes = xml->getBoolAttribute ("confirmDeletes", true);
        for (auto* e : xml->getChildWithTagNameIterator ("PRESET"))
        {
            Meta m;
            m.tags = parseTags (e->getStringAttribute ("tags"));
            m.favourite = e->getBoolAttribute ("favourite");
            index[e->getStringAttribute ("path")] = m;
        }
    }
}

void PresetLibrary::saveIndex() const
{
    juce::XmlElement xml ("PATCHED_LIBRARY");
    xml.setAttribute ("confirmDeletes", confirmDeletes);
    for (auto& [path, m] : index)
    {
        if (m.tags.isEmpty() && ! m.favourite)
            continue;
        auto* e = xml.createNewChildElement ("PRESET");
        e->setAttribute ("path", path);
        e->setAttribute ("tags", m.tags.joinIntoString (", "));
        e->setAttribute ("favourite", m.favourite);
    }
    root.createDirectory();
    xml.writeTo (root.getChildFile (indexName));
}

void PresetLibrary::refresh()
{
    loadIndex();
    presets.clear();

    if (! root.isDirectory())
        return;

    for (const auto& entry : juce::RangedDirectoryIterator (root, true, juce::String ("*") + extension,
                                                            juce::File::findFiles))
    {
        const auto& f = entry.getFile();
        Preset p;
        p.path = relativePath (f);
        p.name = f.getFileNameWithoutExtension();
        p.folder = f.getParentDirectory() == root ? juce::String() : relativePath (f.getParentDirectory());
        if (auto it = index.find (p.path); it != index.end())
        {
            p.tags = it->second.tags;
            p.favourite = it->second.favourite;
        }
        presets.push_back (std::move (p));
    }

    std::sort (presets.begin(), presets.end(), [] (const Preset& a, const Preset& b)
    {
        if (a.folder != b.folder)
            return a.folder.compareNatural (b.folder) < 0;
        return a.name.compareNatural (b.name) < 0;
    });
}

juce::StringArray PresetLibrary::getFolders() const
{
    juce::StringArray folders;
    if (root.isDirectory())
        for (const auto& entry : juce::RangedDirectoryIterator (root, true, "*", juce::File::findDirectories))
            if (! entry.getFile().isAChildOf (getSamplesFolder()) && entry.getFile() != getSamplesFolder())
                folders.add (relativePath (entry.getFile()));
    folders.sortNatural();
    return folders;
}

juce::StringArray PresetLibrary::getAllTags() const
{
    juce::StringArray tags;
    for (auto& p : presets)
        for (auto& t : p.tags)
            tags.addIfNotAlreadyThere (t);
    tags.sortNatural();
    return tags;
}

const PresetLibrary::Preset* PresetLibrary::find (const juce::String& path) const
{
    for (auto& p : presets)
        if (p.path == path)
            return &p;
    return nullptr;
}

bool PresetLibrary::matches (const Preset& p, const juce::String& query)
{
    for (auto& word : juce::StringArray::fromTokens (query, " ", "\""))
    {
        if (word.isEmpty())
            continue;
        bool hit = p.name.containsIgnoreCase (word) || p.folder.containsIgnoreCase (word);
        for (auto& t : p.tags)
            hit = hit || t.containsIgnoreCase (word);
        if (! hit)
            return false;
    }
    return true;
}

juce::String PresetLibrary::save (const juce::String& name, const juce::String& folder,
                                  const juce::StringArray& tags, const juce::XmlElement& content)
{
    const auto cleanName = sanitiseName (name);
    if (cleanName.isEmpty())
        return {};

    const auto dir = folderFile (folder);
    if (! dir.createDirectory())
        return {};

    const auto file = dir.getChildFile (cleanName + extension);
    if (! content.writeTo (file))
        return {};

    const auto path = relativePath (file);
    auto& m = index[path];
    m.tags = tags;
    saveIndex();
    refresh();
    return path;
}

bool PresetLibrary::overwrite (const juce::String& path, const juce::XmlElement& content)
{
    const auto file = fileFor (path);
    return file.existsAsFile() && content.writeTo (file);
}

juce::String PresetLibrary::renameOrMove (const juce::String& path, const juce::String& newName,
                                          const juce::String& newFolder)
{
    const auto from = fileFor (path);
    const auto cleanName = sanitiseName (newName);
    if (! from.existsAsFile() || cleanName.isEmpty())
        return {};

    const auto dir = folderFile (newFolder);
    const auto to = dir.getChildFile (cleanName + extension);
    if (to == from)
        return path;
    // A case-only rename on a case-insensitive disk resolves to the same file; allow it.
    if (to.exists() && ! to.getFullPathName().equalsIgnoreCase (from.getFullPathName()))
        return {};
    if (! dir.createDirectory() || ! from.moveFileTo (to))
        return {};

    const auto newPath = relativePath (to);
    if (auto it = index.find (path); it != index.end())
    {
        auto meta = it->second;
        index.erase (it);
        index[newPath] = meta;
    }
    saveIndex();
    refresh();
    return newPath;
}

bool PresetLibrary::setTags (const juce::String& path, const juce::StringArray& tags)
{
    if (! fileFor (path).existsAsFile())
        return false;
    index[path].tags = tags;
    saveIndex();
    refresh();
    return true;
}

bool PresetLibrary::setFavourite (const juce::String& path, bool fav)
{
    if (! fileFor (path).existsAsFile())
        return false;
    index[path].favourite = fav;
    saveIndex();
    refresh();
    return true;
}

bool PresetLibrary::createFolder (const juce::String& folder)
{
    const auto clean = cleanFolder (folder);
    return clean.isNotEmpty() && root.getChildFile (clean).createDirectory();
}

bool PresetLibrary::remove (const juce::String& path)
{
    const auto file = fileFor (path);
    if (! file.existsAsFile())
        return false;

    if (! file.moveToTrash() && ! file.deleteFile())
        return false;

    index.erase (path);
    saveIndex();
    refresh();
    return true;
}

//==============================================================================
void PresetLibrary::setConfirmDeletes (bool shouldConfirm)
{
    confirmDeletes = shouldConfirm;
    saveIndex();
}

juce::File PresetLibrary::getRecentlyDeletedFolder() const
{
    return root.getSiblingFile (root.getFileName() + " (recently deleted)");
}

int PresetLibrary::countPresetsIn (const juce::String& folder) const
{
    const auto clean = cleanFolder (folder);
    int n = 0;
    for (auto& p : presets)
        if (p.folder == clean || p.folder.startsWith (clean + "/"))
            ++n;
    return n;
}

juce::String PresetLibrary::moveToRecentlyDeleted (const juce::String& relative, bool isFolder)
{
    const auto clean = isFolder ? cleanFolder (relative) : relative;
    const auto source = isFolder ? root.getChildFile (clean) : fileFor (clean);
    if (clean.isEmpty() || ! source.exists() || source == root || source == getSamplesFolder())
        return {};

    const auto token = juce::String (juce::Time::currentTimeMillis()) + "-" + juce::String::toHexString (juce::Random::getSystemRandom().nextInt());
    const auto entry = getRecentlyDeletedFolder().getChildFile (token);
    const auto target = entry.getChildFile ("items").getChildFile (clean);
    if (! target.getParentDirectory().createDirectory() || ! source.moveFileTo (target))
    {
        entry.deleteRecursively();
        return {};
    }

    // Keep the tags and favourites so undo brings them back too.
    juce::XmlElement meta ("DELETED");
    meta.setAttribute ("path", clean);
    meta.setAttribute ("folder", isFolder);
    for (auto it = index.begin(); it != index.end();)
    {
        if (it->first == clean || (isFolder && it->first.startsWith (clean + "/")))
        {
            auto* e = meta.createNewChildElement ("PRESET");
            e->setAttribute ("path", it->first);
            e->setAttribute ("tags", it->second.tags.joinIntoString (", "));
            e->setAttribute ("favourite", it->second.favourite);
            it = index.erase (it);
        }
        else
        {
            ++it;
        }
    }
    meta.writeTo (entry.getChildFile ("deleted.xml"));
    saveIndex();
    refresh();
    return token;
}

bool PresetLibrary::restoreDeleted (const juce::String& token)
{
    const auto entry = getRecentlyDeletedFolder().getChildFile (token);
    auto meta = juce::XmlDocument::parse (entry.getChildFile ("deleted.xml"));
    if (meta == nullptr)
        return false;

    const auto path = meta->getStringAttribute ("path");
    const auto source = entry.getChildFile ("items").getChildFile (path);
    const auto target = root.getChildFile (path);
    if (! source.exists() || target.exists())
        return false;
    if (! target.getParentDirectory().createDirectory() || ! source.moveFileTo (target))
        return false;

    loadIndex();
    for (auto* e : meta->getChildWithTagNameIterator ("PRESET"))
    {
        Meta m;
        m.tags = parseTags (e->getStringAttribute ("tags"));
        m.favourite = e->getBoolAttribute ("favourite");
        index[e->getStringAttribute ("path")] = m;
    }
    saveIndex();
    entry.deleteRecursively();
    refresh();
    return true;
}

int PresetLibrary::purgeRecentlyDeleted (juce::RelativeTime age)
{
    const auto folder = getRecentlyDeletedFolder();
    if (! folder.isDirectory())
        return 0;

    const auto cutoff = juce::Time::getCurrentTime() - age;
    int purged = 0;
    for (const auto& entry : juce::RangedDirectoryIterator (folder, false, "*", juce::File::findDirectories))
    {
        const auto millis = entry.getFile().getFileName().upToFirstOccurrenceOf ("-", false, false).getLargeIntValue();
        if (juce::Time (millis) <= cutoff)
        {
            // Hand the preset files themselves to the system trash so they can still be recovered there.
            const auto items = entry.getFile().getChildFile ("items");
            for (const auto& item : juce::RangedDirectoryIterator (items, false, "*", juce::File::findFilesAndDirectories))
                if (! item.getFile().moveToTrash())
                    item.getFile().deleteRecursively();
            entry.getFile().deleteRecursively();
            ++purged;
        }
    }
    if (folder.getNumberOfChildFiles (juce::File::findFilesAndDirectories) == 0)
        folder.deleteFile();
    return purged;
}

juce::String PresetLibrary::importFile (const juce::File& source, const juce::String& folder)
{
    auto xml = juce::XmlDocument::parse (source);
    if (xml == nullptr)
        return {};

    // Don't silently replace a preset that happens to share the name.
    auto name = sanitiseName (source.getFileNameWithoutExtension());
    const auto dir = folderFile (folder);
    for (int n = 2; dir.getChildFile (name + extension).exists(); ++n)
        name = sanitiseName (source.getFileNameWithoutExtension()) + " " + juce::String (n);

    return save (name, folder, {}, *xml);
}

//==============================================================================
bool PresetLibrary::isLibrarySample (const juce::File& f) const
{
    return f.isAChildOf (getSamplesFolder());
}

juce::File PresetLibrary::importSample (const juce::File& source) const
{
    if (! source.existsAsFile() || isLibrarySample (source))
        return source;

    // Name by content, so the same audio is stored once however often it is used.
    juce::String hash;
    {
        juce::FileInputStream in (source);
        if (! in.openedOk())
            return source;
        // 64-bit FNV-1a over the whole file: plenty to tell samples apart.
        juce::uint64 h = 1469598103934665603ull;
        juce::HeapBlock<char> buffer (65536);
        for (;;)
        {
            const auto n = in.read (buffer.get(), 65536);
            if (n <= 0)
                break;
            for (int i = 0; i < n; ++i)
                h = (h ^ (juce::uint8) buffer[i]) * 1099511628211ull;
        }
        hash = juce::String::toHexString ((juce::int64) h).paddedLeft ('0', 16).substring (0, 10);
    }

    const auto folder = getSamplesFolder();
    if (! folder.createDirectory())
        return source;

    const auto copy = folder.getChildFile (sanitiseName (source.getFileNameWithoutExtension()) + "_" + hash
                                           + source.getFileExtension());
    if (copy.existsAsFile() || source.copyFileTo (copy))
        return copy;
    return source;
}

juce::StringArray PresetLibrary::samplesUsedBy (const juce::XmlElement& preset)
{
    juce::StringArray files;
    if (auto* slots = preset.getChildByName ("SLOTS"))
        for (auto* slot : slots->getChildWithTagNameIterator ("SLOT"))
            if (auto* state = slot->getChildByName ("STATE"))
            {
                juce::MemoryBlock block;
                if (! block.fromBase64Encoding (state->getAllSubText().trim()))
                    continue;
                if (auto xml = juce::AudioProcessor::getXmlFromBinary (block.getData(), (int) block.getSize()))
                    if (xml->hasTagName ("PATCHED_SAMPLER"))
                        files.addIfNotAlreadyThere (xml->getStringAttribute ("sampleFile"));
            }
    files.removeEmptyStrings();
    return files;
}

int PresetLibrary::removeUnusedSamples (const juce::StringArray& keep) const
{
    const auto folder = getSamplesFolder();
    if (! folder.isDirectory())
        return 0;

    // Count what every remaining preset uses (by file name, so a moved library still matches).
    juce::StringArray used;
    for (auto& p : presets)
        if (auto xml = juce::XmlDocument::parse (fileFor (p.path)))
            for (auto& f : samplesUsedBy (*xml))
                used.addIfNotAlreadyThere (juce::File::createFileWithoutCheckingPath (f).getFileName());
    for (auto& f : keep)
        used.addIfNotAlreadyThere (juce::File::createFileWithoutCheckingPath (f).getFileName());
    // Presets in "recently deleted" can still come back with undo: keep their samples for now.
    if (getRecentlyDeletedFolder().isDirectory())
        for (const auto& entry : juce::RangedDirectoryIterator (getRecentlyDeletedFolder(), true, juce::String ("*") + extension, juce::File::findFiles))
            if (auto xml = juce::XmlDocument::parse (entry.getFile()))
                for (auto& f : samplesUsedBy (*xml))
                    used.addIfNotAlreadyThere (juce::File::createFileWithoutCheckingPath (f).getFileName());

    int removed = 0;
    for (const auto& entry : juce::RangedDirectoryIterator (folder, false, "*", juce::File::findFiles))
        if (! used.contains (entry.getFile().getFileName()))
            if (entry.getFile().moveToTrash() || entry.getFile().deleteFile())
                ++removed;
    return removed;
}

} // namespace patched

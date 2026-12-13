#include "PresetLibrary.h"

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
        for (auto* e : xml->getChildWithTagNameIterator ("PRESET"))
        {
            Meta m;
            m.tags = parseTags (e->getStringAttribute ("tags"));
            m.favourite = e->getBoolAttribute ("favourite");
            index[e->getStringAttribute ("path")] = m;
        }
}

void PresetLibrary::saveIndex() const
{
    juce::XmlElement xml ("PATCHED_LIBRARY");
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

} // namespace patched

#pragma once

#include <juce_core/juce_core.h>
#include <map>
#include <vector>

namespace patched
{

/** The on-disk preset library.

    Presets are ordinary .patched files in a folder tree (by default
    Documents/PATCHED/Presets), so people can back them up or share them by hand.
    Tags and favourites live in a small index file (library.xml) next to them,
    keyed by relative path, so the browser never has to open every preset to list it.

    Message thread only.
*/
class PresetLibrary
{
public:
    static constexpr const char* extension = ".patched";

    struct Preset
    {
        juce::String path;        // relative to the root, '/' separated, e.g. "Pads/Warm Strings.patched"
        juce::String name;        // file name without extension
        juce::String folder;      // relative folder, "" for the root
        juce::StringArray tags;
        bool favourite = false;
    };

    explicit PresetLibrary (juce::File root = defaultRoot());

    static juce::File defaultRoot();
    const juce::File& getRoot() const noexcept     { return root; }

    /** Re-reads the folder tree. Call after anything outside this class may have changed it. */
    void refresh();

    const std::vector<Preset>& getPresets() const noexcept   { return presets; }
    juce::StringArray getFolders() const;                     // relative paths, sorted, root excluded
    juce::StringArray getAllTags() const;
    const Preset* find (const juce::String& path) const;
    juce::File fileFor (const juce::String& path) const;

    /** Case-insensitive match on name, folder and tags; every word of the query must match. */
    static bool matches (const Preset&, const juce::String& query);

    /** Returns the new preset's path, or empty on failure. Overwrites an existing preset of the same name. */
    juce::String save (const juce::String& name, const juce::String& folder,
                       const juce::StringArray& tags, const juce::XmlElement& content);

    /** Rewrites an existing preset's content, keeping its name, folder, tags and favourite. */
    bool overwrite (const juce::String& path, const juce::XmlElement& content);

    /** Renames and/or moves a preset; returns the new path, or empty if the target exists or the move failed. */
    juce::String renameOrMove (const juce::String& path, const juce::String& newName, const juce::String& newFolder);

    bool setTags (const juce::String& path, const juce::StringArray& tags);
    bool setFavourite (const juce::String& path, bool);
    bool createFolder (const juce::String& relativeFolder);

    /** Moves the file to the system trash when possible, so it can be recovered. */
    bool remove (const juce::String& path);

    //==============================================================================
    // Deleting with undo: a deleted preset or folder is first moved aside to a
    // "recently deleted" folder next to the library, so undo can put it back.
    // purgeRecentlyDeleted() later moves old entries on to the system trash.

    /** Moves a preset (or, with isFolder, a whole folder) aside; returns a token for restore(), or empty on failure. */
    juce::String moveToRecentlyDeleted (const juce::String& relativePath, bool isFolder);
    /** Puts a moved-aside preset or folder back where it was. */
    bool restoreDeleted (const juce::String& token);
    /** Sends entries older than `age` to the system trash. Returns how many went. */
    int purgeRecentlyDeleted (juce::RelativeTime age);
    juce::File getRecentlyDeletedFolder() const;
    /** Number of presets inside a folder (including its subfolders). */
    int countPresetsIn (const juce::String& folder) const;

    /** "Are you sure?" before deleting (people can turn it off with "Don't ask again"). Saved with the library. */
    bool shouldConfirmDeletes() const noexcept               { return confirmDeletes; }
    void setConfirmDeletes (bool);

    /** Copies an outside .patched file into a folder of the library; returns its new path. */
    juce::String importFile (const juce::File&, const juce::String& folder);

    //==============================================================================
    // Samples used by sampler racks are copied into <root>/Samples so presets don't
    // depend on files elsewhere. Identical files share one copy.

    juce::File getSamplesFolder() const                       { return root.getChildFile ("Samples"); }
    /** Returns the library copy of `source` (copying it if needed), or `source` if it can't. */
    juce::File importSample (const juce::File& source) const;
    bool isLibrarySample (const juce::File&) const;
    /** Every sample file a preset's XML refers to (via its sampler racks). */
    static juce::StringArray samplesUsedBy (const juce::XmlElement& presetXml);
    /** Deletes library sample copies that no preset uses any more (and that aren't in `keep`). */
    int removeUnusedSamples (const juce::StringArray& keep = {}) const;

    static juce::String sanitiseName (const juce::String&);
    static juce::StringArray parseTags (const juce::String& commaSeparated);

private:
    struct Meta { juce::StringArray tags; bool favourite = false; };

    void loadIndex();
    void saveIndex() const;
    juce::String relativePath (const juce::File&) const;
    juce::File folderFile (const juce::String& folder) const;

    juce::File root;
    std::vector<Preset> presets;
    std::map<juce::String, Meta> index;
    bool confirmDeletes = true;
};

} // namespace patched

#pragma once

#include "PluginProcessor.h"

namespace patched
{

/** The Presets tab: browse, search, save, load, rename, tag and favourite whole-rack presets.

    Left: folders (plus "All" and "Favourites"). Middle: search and the preset list
    (double-click loads, click the star to favourite). Right: the selected preset's
    name, folder and tags, and the actions.
*/
class PresetsView : public juce::Component,
                    private PatchedProcessor::Listener
{
public:
    explicit PresetsView (PatchedProcessor&);
    ~PresetsView() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    void visibilityChanged() override;

    /** Puts the cursor in the name box, ready to save the current rack as a new preset. */
    void focusSaveName();

    /** The preset paths currently listed, in order (used by the header's previous/next arrows). */
    juce::StringArray getVisiblePaths() const;

private:
    void presetsChanged() override;

    void refreshAll (bool rescanDisk);
    void refreshPresetList();
    void selectPreset (const juce::String& path);
    void showStatus (const juce::String&, bool isError = false);

    void saveAsNew();
    void saveOverSelected();
    void loadSelected();
    void applyChanges();
    void deleteSelected();
    void deleteFolder (const juce::String& folder);
    /** Asks "are you sure?" (unless turned off), then runs `action`. */
    void confirmThen (const juce::String& title, const juce::String& message, const juce::String& okText, std::function<void()> action);
    /** Moves a preset or folder aside with undo; returns false if it couldn't. */
    bool deleteWithUndo (const juce::String& relativePath, bool isFolder, const juce::String& description);
    void importFile();
    void addFolder();
    juce::String selectedFolderFilter() const;
    juce::String chosenFolder() const;

    class FolderModel;
    class PresetModel;
    struct ConfirmButton;
    struct ConfirmOverlay;

    PatchedProcessor& processor;
    std::unique_ptr<FolderModel> folderModel;
    std::unique_ptr<PresetModel> presetModel;
    juce::ListBox folderList, presetList;
    juce::TextEditor search, newFolderName;
    juce::TextButton addFolderButton { "Add folder" }, deleteFolderButton { "Delete folder" };
    juce::ToggleButton askBeforeDeleting { "Ask before deleting" };

    juce::TextEditor nameBox, tagsBox;
    juce::ComboBox folderBox;
    juce::TextButton saveNewButton { "Save as new" }, loadButton { "Load" }, applyButton { "Apply name / folder / tags" },
                     importButton { "Import..." }, showFolderButton { "Show folder" };
    std::unique_ptr<ConfirmButton> overwriteButton;
    juce::TextButton deleteButton { "Delete preset" };
    std::unique_ptr<ConfirmOverlay> confirmOverlay;
    juce::Label status;

    juce::StringArray folders;       // library folders, as listed (after "All" and "Favourites")
    std::vector<int> visible;        // indexes into the library's presets
    juce::String selectedPath;
    std::unique_ptr<juce::FileChooser> chooser;

    juce::Rectangle<int> leftPanel, middlePanel, rightPanel, lcdArea;
};

} // namespace patched

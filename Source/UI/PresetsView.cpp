#include "PresetsView.h"
#include "RackLookAndFeel.h"

namespace patched
{

namespace
{
    constexpr int allRow = 0, favouritesRow = 1, firstFolderRow = 2;
    const juce::Colour starColour (0xffffc23d);

    void styleEditor (juce::TextEditor& e, const juce::String& placeholder)
    {
        e.setTextToShowWhenEmpty (placeholder, RackLookAndFeel::lcdText.withAlpha (0.45f));
        e.setColour (juce::TextEditor::backgroundColourId, RackLookAndFeel::lcdBackground);
        e.setColour (juce::TextEditor::textColourId, RackLookAndFeel::lcdText);
        e.setColour (juce::TextEditor::outlineColourId, juce::Colours::black);
        e.setColour (juce::TextEditor::focusedOutlineColourId, RackLookAndFeel::lcdText.withAlpha (0.6f));
        e.setFont (juce::FontOptions (14.0f));
        e.setIndents (6, 5);
    }

    void drawStar (juce::Graphics& g, juce::Rectangle<float> r, bool filled)
    {
        juce::Path star;
        star.addStar (r.getCentre(), 5, r.getWidth() * 0.22f, r.getWidth() * 0.5f, 0.0f);
        g.setColour (filled ? starColour : juce::Colours::white.withAlpha (0.25f));
        if (filled) g.fillPath (star);
        else        g.strokePath (star, juce::PathStrokeType (1.2f));
    }
}

//==============================================================================
/** A button that needs a second click within 3 seconds, for destructive actions. */
struct PresetsView::ConfirmButton : public juce::TextButton, private juce::Timer
{
    ConfirmButton (juce::String label, juce::String confirmLabel)
        : juce::TextButton (label), normal (std::move (label)), confirm (std::move (confirmLabel)) {}

    std::function<void()> onConfirm;

    void clicked() override
    {
        if (armed)
        {
            disarm();
            if (onConfirm) onConfirm();
            return;
        }
        armed = true;
        setButtonText (confirm);
        setColour (juce::TextButton::buttonColourId, juce::Colour (0xff8a2b22));
        startTimer (3000);
    }

    void disarm()
    {
        stopTimer();
        armed = false;
        setButtonText (normal);
        removeColour (juce::TextButton::buttonColourId);
    }

private:
    void timerCallback() override   { disarm(); }

    juce::String normal, confirm;
    bool armed = false;
};

//==============================================================================
/** "Are you sure?" panel drawn over the Presets page (no separate window, so it can't hide behind the DAW). */
struct PresetsView::ConfirmOverlay : public juce::Component
{
    ConfirmOverlay (juce::String t, juce::String m, juce::String okText)
        : title (std::move (t)), message (std::move (m))
    {
        ok.setButtonText (okText);
        ok.setColour (juce::TextButton::buttonColourId, juce::Colour (0xff8a2b22));
        dontAsk.setColour (juce::ToggleButton::textColourId, RackLookAndFeel::panelText);
        dontAsk.setColour (juce::ToggleButton::tickColourId, RackLookAndFeel::panelText);
        for (juce::Component* c : { (juce::Component*) &ok, (juce::Component*) &cancel, (juce::Component*) &dontAsk })
            addAndMakeVisible (c);
        setWantsKeyboardFocus (true);
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (juce::Colours::black.withAlpha (0.55f));
        RackLookAndFeel::drawFaceplate (g, panel.toFloat(), juce::Colour (0xff3a3d44));
        auto r = panel.reduced (24, 20);
        g.setColour (RackLookAndFeel::panelText);
        g.setFont (juce::FontOptions (17.0f, juce::Font::bold));
        g.drawText (title, r.removeFromTop (26), juce::Justification::centredLeft);
        r.removeFromTop (6);
        g.setFont (juce::FontOptions (14.0f));
        g.setColour (RackLookAndFeel::panelText.withAlpha (0.85f));
        g.drawFittedText (message, r.removeFromTop (60), juce::Justification::topLeft, 4);
    }

    void resized() override
    {
        panel = getLocalBounds().withSizeKeepingCentre (juce::jmin (getWidth() - 40, 460), 200);
        auto r = panel.reduced (24, 20);
        auto buttons = r.removeFromBottom (32);
        ok.setBounds (buttons.removeFromRight (150));
        buttons.removeFromRight (8);
        cancel.setBounds (buttons.removeFromRight (100));
        dontAsk.setBounds (buttons);
    }

    bool keyPressed (const juce::KeyPress& k) override
    {
        if (k == juce::KeyPress::escapeKey)  { cancel.triggerClick(); return true; }
        if (k == juce::KeyPress::returnKey)  { ok.triggerClick(); return true; }
        return false;
    }

    void mouseDown (const juce::MouseEvent&) override {}   // clicks outside the panel do nothing

    juce::String title, message;
    juce::TextButton ok, cancel { "Cancel" };
    juce::ToggleButton dontAsk { "Don't ask again" };
    juce::Rectangle<int> panel;
};

//==============================================================================
class PresetsView::FolderModel : public juce::ListBoxModel
{
public:
    explicit FolderModel (PresetsView& v) : view (v) {}

    int getNumRows() override   { return firstFolderRow + view.folders.size(); }

    void paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool selected) override
    {
        if (selected)
            g.fillAll (juce::Colours::white.withAlpha (0.12f));

        auto r = juce::Rectangle<int> (0, 0, w, h).reduced (8, 0);
        g.setFont (juce::FontOptions (13.0f, row < firstFolderRow ? juce::Font::bold : juce::Font::plain));

        if (row == allRow)
        {
            g.setColour (RackLookAndFeel::panelText);
            g.drawText ("All presets", r, juce::Justification::centredLeft);
        }
        else if (row == favouritesRow)
        {
            drawStar (g, r.removeFromLeft (14).toFloat().withSizeKeepingCentre (12.0f, 12.0f), true);
            r.removeFromLeft (6);
            g.setColour (RackLookAndFeel::panelText);
            g.drawText ("Favourites", r, juce::Justification::centredLeft);
        }
        else
        {
            const auto& folder = view.folders[row - firstFolderRow];
            const int depth = folder.retainCharacters ("/").length();
            r.removeFromLeft (depth * 14);
            g.setColour (juce::Colour (0xffc9a45c));
            g.fillRoundedRectangle (r.removeFromLeft (14).toFloat().withSizeKeepingCentre (13.0f, 10.0f), 1.5f);
            r.removeFromLeft (6);
            g.setColour (RackLookAndFeel::panelText);
            g.drawText (folder.fromLastOccurrenceOf ("/", false, false), r, juce::Justification::centredLeft);
        }
    }

    void listBoxItemClicked (int row, const juce::MouseEvent& e) override
    {
        if (! e.mods.isPopupMenu() || row < firstFolderRow)
            return;
        const auto folder = view.folders[row - firstFolderRow];
        juce::PopupMenu m;
        m.addItem ("Delete folder \"" + folder.fromLastOccurrenceOf ("/", false, false) + "\"...",
                   [safe = juce::Component::SafePointer<PresetsView> (&view), folder]
                   {
                       if (safe != nullptr)
                           safe->deleteFolder (folder);
                   });
        m.showMenuAsync (juce::PopupMenu::Options().withMousePosition());
    }

    void deleteKeyPressed (int row) override
    {
        if (row >= firstFolderRow)
            view.deleteFolder (view.folders[row - firstFolderRow]);
    }

    void selectedRowsChanged (int) override
    {
        view.refreshPresetList();
        // The folder you're looking at is where "Save as new" goes.
        const int idx = view.folders.indexOf (view.selectedFolderFilter());
        view.folderBox.setSelectedId (idx >= 0 ? idx + 2 : 1, juce::dontSendNotification);
    }

private:
    PresetsView& view;
};

//==============================================================================
class PresetsView::PresetModel : public juce::ListBoxModel
{
public:
    explicit PresetModel (PresetsView& v) : view (v) {}

    int getNumRows() override   { return (int) view.visible.size(); }

    const PresetLibrary::Preset* presetAt (int row) const
    {
        const auto& all = view.processor.getPresetLibrary().getPresets();
        if (! juce::isPositiveAndBelow (row, (int) view.visible.size()))
            return nullptr;
        return &all[(size_t) view.visible[(size_t) row]];
    }

    void paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool selected) override
    {
        const auto* p = presetAt (row);
        if (p == nullptr)
            return;

        if (selected)
            g.fillAll (juce::Colours::white.withAlpha (0.12f));
        else if (row % 2)
            g.fillAll (juce::Colours::white.withAlpha (0.025f));

        auto r = juce::Rectangle<int> (0, 0, w, h);
        drawStar (g, r.removeFromLeft (30).toFloat().withSizeKeepingCentre (14.0f, 14.0f), p->favourite);

        const bool isCurrent = p->path == view.processor.getCurrentPresetPath();
        RackLookAndFeel::drawLed (g, r.removeFromLeft (14).toFloat().withSizeKeepingCentre (8.0f, 8.0f),
                                  juce::Colour (0xff4cff6a), isCurrent ? 1.0f : 0.0f);
        r.removeFromLeft (6);

        g.setColour (RackLookAndFeel::panelText);
        g.setFont (juce::FontOptions (14.0f, isCurrent ? juce::Font::bold : juce::Font::plain));
        g.drawText (p->name, r.removeFromLeft (juce::jmax (140, r.getWidth() * 4 / 10)), juce::Justification::centredLeft, true);

        g.setColour (RackLookAndFeel::panelText.withAlpha (0.5f));
        g.setFont (juce::FontOptions (12.0f));
        g.drawText (p->folder, r.removeFromLeft (r.getWidth() / 3), juce::Justification::centredLeft, true);

        // Tags as small chips.
        auto chips = r.reduced (4, 6);
        for (auto& t : p->tags)
        {
            const int cw = juce::GlyphArrangement::getStringWidthInt (juce::Font (juce::FontOptions (11.0f)), t) + 12;
            if (cw > chips.getWidth())
                break;
            auto chip = chips.removeFromLeft (cw).toFloat();
            chips.removeFromLeft (4);
            g.setColour (RackLookAndFeel::colourForName (t).withAlpha (0.35f));
            g.fillRoundedRectangle (chip, 7.0f);
            g.setColour (RackLookAndFeel::panelText.withAlpha (0.9f));
            g.setFont (juce::FontOptions (11.0f));
            g.drawText (t, chip, juce::Justification::centred);
        }
    }

    void listBoxItemClicked (int row, const juce::MouseEvent& e) override
    {
        if (const auto* p = presetAt (row))
        {
            if (e.x < 30)
            {
                auto& lib = view.processor.getPresetLibrary();
                lib.setFavourite (p->path, ! p->favourite);
                view.processor.notifyPresetsChanged();
                return;
            }
            view.selectPreset (p->path);
        }
    }

    void listBoxItemDoubleClicked (int row, const juce::MouseEvent&) override   { load (row); }
    void deleteKeyPressed (int) override                                        { view.deleteSelected(); }
    void returnKeyPressed (int row) override                                    { load (row); }

    void load (int row)
    {
        if (const auto* p = presetAt (row))
        {
            const auto path = p->path;   // selecting may refresh the list
            view.selectPreset (path);
            view.loadSelected();
        }
    }

private:
    PresetsView& view;
};

//==============================================================================
PresetsView::PresetsView (PatchedProcessor& p)
    : processor (p),
      folderModel (std::make_unique<FolderModel> (*this)),
      presetModel (std::make_unique<PresetModel> (*this)),
      overwriteButton (std::make_unique<ConfirmButton> ("Save over selected", "Click again to overwrite"))
{
    for (auto* list : { &folderList, &presetList })
    {
        list->setColour (juce::ListBox::backgroundColourId, juce::Colour (0xff17181b));
        list->setColour (juce::ListBox::outlineColourId, juce::Colours::black);
        list->setOutlineThickness (1);
        addAndMakeVisible (*list);
    }
    folderList.setModel (folderModel.get());
    folderList.setRowHeight (26);
    presetList.setModel (presetModel.get());
    presetList.setRowHeight (30);

    styleEditor (search, "Search names, folders and tags");
    search.onTextChange = [this] { refreshPresetList(); };
    search.onEscapeKey = [this] { search.clear(); refreshPresetList(); };
    addAndMakeVisible (search);

    styleEditor (newFolderName, "New folder name");
    newFolderName.onReturnKey = [this] { addFolder(); };
    addAndMakeVisible (newFolderName);
    addFolderButton.onClick = [this] { addFolder(); };
    addAndMakeVisible (addFolderButton);
    deleteFolderButton.setTooltip ("Delete the selected folder and the presets in it (Undo brings them back)");
    deleteFolderButton.onClick = [this]
    {
        const auto folder = selectedFolderFilter();
        if (folder.isEmpty())
            showStatus ("Select a folder on the left first.", true);
        else
            deleteFolder (folder);
    };
    addAndMakeVisible (deleteFolderButton);
    askBeforeDeleting.setColour (juce::ToggleButton::textColourId, RackLookAndFeel::panelText.withAlpha (0.85f));
    askBeforeDeleting.setColour (juce::ToggleButton::tickColourId, RackLookAndFeel::panelText);
    askBeforeDeleting.setToggleState (processor.getPresetLibrary().shouldConfirmDeletes(), juce::dontSendNotification);
    askBeforeDeleting.onClick = [this] { processor.getPresetLibrary().setConfirmDeletes (askBeforeDeleting.getToggleState()); };
    addAndMakeVisible (askBeforeDeleting);

    styleEditor (nameBox, "Preset name");
    nameBox.onReturnKey = [this] { saveAsNew(); };
    styleEditor (tagsBox, "Tags, separated by commas");
    for (auto* e : { &nameBox, &tagsBox })
        addAndMakeVisible (*e);
    addAndMakeVisible (folderBox);

    saveNewButton.onClick = [this] { saveAsNew(); };
    loadButton.onClick = [this] { loadSelected(); };
    applyButton.onClick = [this] { applyChanges(); };
    importButton.onClick = [this] { importFile(); };
    showFolderButton.onClick = [this]
    {
        auto root = processor.getPresetLibrary().getRoot();
        root.createDirectory();
        root.startAsProcess();
    };
    overwriteButton->onConfirm = [this] { saveOverSelected(); };
    deleteButton.onClick = [this] { deleteSelected(); };
    for (juce::Button* b : { (juce::Button*) &saveNewButton, (juce::Button*) &loadButton, (juce::Button*) &applyButton,
                             (juce::Button*) &importButton, (juce::Button*) &showFolderButton,
                             (juce::Button*) overwriteButton.get(), (juce::Button*) &deleteButton })
        addAndMakeVisible (b);

    status.setFont (juce::FontOptions (12.5f));
    status.setJustificationType (juce::Justification::topLeft);
    addAndMakeVisible (status);

    processor.addRackListener (this);

    // Deleted presets wait a while in "recently deleted" so undo can bring them back; older ones go to the trash.
    auto& lib = processor.getPresetLibrary();
    if (lib.purgeRecentlyDeleted (juce::RelativeTime::hours (12)) > 0)
        lib.removeUnusedSamples (processor.getSamplesInUse());

    refreshAll (true);
    folderList.selectRow (allRow);
}

PresetsView::~PresetsView()
{
    processor.removeRackListener (this);
    folderList.setModel (nullptr);
    presetList.setModel (nullptr);
}

void PresetsView::visibilityChanged()
{
    // Pick up presets added or removed outside the plugin (or by another instance).
    if (isShowing())
        refreshAll (true);
}

void PresetsView::presetsChanged()
{
    refreshAll (false);
}

void PresetsView::refreshAll (bool rescanDisk)
{
    auto& lib = processor.getPresetLibrary();
    if (rescanDisk)
        lib.refresh();

    const auto previousFilter = selectedFolderFilter();
    const int previousRow = folderList.getSelectedRow();
    folders = lib.getFolders();
    folderList.updateContent();
    if (previousRow >= firstFolderRow)
    {
        const int idx = folders.indexOf (previousFilter);
        folderList.selectRow (idx >= 0 ? firstFolderRow + idx : allRow, false, true);
    }
    folderList.repaint();

    const auto chosen = chosenFolder();
    folderBox.clear (juce::dontSendNotification);
    folderBox.addItem ("(top level)", 1);
    folderBox.addItemList (folders, 2);
    const int idx = folders.indexOf (chosen);
    folderBox.setSelectedId (idx >= 0 ? idx + 2 : 1, juce::dontSendNotification);

    if (selectedPath.isNotEmpty() && lib.find (selectedPath) == nullptr)
        selectedPath = {};

    refreshPresetList();
    repaint (lcdArea);
}

juce::String PresetsView::selectedFolderFilter() const
{
    const int row = folderList.getSelectedRow();
    return row >= firstFolderRow ? folders[row - firstFolderRow] : juce::String();
}

juce::String PresetsView::chosenFolder() const
{
    const int id = folderBox.getSelectedId();
    return id >= 2 ? folders[id - 2] : juce::String();
}

void PresetsView::refreshPresetList()
{
    const auto& all = processor.getPresetLibrary().getPresets();
    const int row = folderList.getSelectedRow();
    const auto folder = selectedFolderFilter();
    const auto query = search.getText();

    visible.clear();
    for (size_t i = 0; i < all.size(); ++i)
    {
        const auto& p = all[i];
        if (row == favouritesRow && ! p.favourite)
            continue;
        if (row >= firstFolderRow && ! (p.folder == folder || p.folder.startsWith (folder + "/")))
            continue;
        if (! PresetLibrary::matches (p, query))
            continue;
        visible.push_back ((int) i);
    }

    presetList.updateContent();
    int sel = -1;
    for (size_t i = 0; i < visible.size(); ++i)
        if (all[(size_t) visible[i]].path == selectedPath)
            sel = (int) i;
    if (sel >= 0) presetList.selectRow (sel, true, true);
    else          presetList.deselectAllRows();
    presetList.repaint();
    repaint (middlePanel.withHeight (36));   // the "N SHOWN" count

}

juce::StringArray PresetsView::getVisiblePaths() const
{
    juce::StringArray paths;
    const auto& all = processor.getPresetLibrary().getPresets();
    for (auto i : visible)
        paths.add (all[(size_t) i].path);
    return paths;
}

void PresetsView::selectPreset (const juce::String& path)
{
    selectedPath = path;
    if (const auto* p = processor.getPresetLibrary().find (path))
    {
        nameBox.setText (p->name, false);
        tagsBox.setText (p->tags.joinIntoString (", "), false);
        const int idx = folders.indexOf (p->folder);
        folderBox.setSelectedId (idx >= 0 ? idx + 2 : 1, juce::dontSendNotification);
    }
    overwriteButton->disarm();
    showStatus ({});
}

void PresetsView::showStatus (const juce::String& text, bool isError)
{
    status.setColour (juce::Label::textColourId, isError ? juce::Colour (0xffff7a6a) : RackLookAndFeel::lcdText);
    status.setText (text, juce::dontSendNotification);
}

void PresetsView::focusSaveName()
{
    if (selectedPath.isEmpty() && nameBox.isEmpty())
        nameBox.setText ("New Rack", false);
    nameBox.grabKeyboardFocus();
    nameBox.selectAll();
}

void PresetsView::saveAsNew()
{
    const auto name = PresetLibrary::sanitiseName (nameBox.getText());
    if (name.isEmpty())
    {
        showStatus ("Type a name first.", true);
        nameBox.grabKeyboardFocus();
        return;
    }

    auto& lib = processor.getPresetLibrary();
    const auto folder = chosenFolder();
    const auto target = (folder.isEmpty() ? name : folder + "/" + name) + PresetLibrary::extension;
    if (lib.find (target) != nullptr)
    {
        showStatus ("\"" + name + "\" already exists in that folder. Pick another name, or select it and use Save over selected.", true);
        return;
    }

    const auto path = processor.savePresetAs (name, folder, PresetLibrary::parseTags (tagsBox.getText()));
    if (path.isEmpty())
    {
        showStatus ("Couldn't save to " + lib.getRoot().getFullPathName(), true);
        return;
    }
    selectPreset (path);
    refreshPresetList();
    showStatus ("Saved \"" + name + "\".");
}

void PresetsView::saveOverSelected()
{
    if (selectedPath.isEmpty())
    {
        showStatus ("Select a preset in the list first.", true);
        return;
    }
    if (processor.overwritePreset (selectedPath))
        showStatus ("Saved the current rack over \"" + processor.getCurrentPresetName() + "\".");
    else
        showStatus ("Couldn't write that preset file.", true);
    presetList.repaint();
}

void PresetsView::loadSelected()
{
    if (selectedPath.isEmpty())
    {
        showStatus ("Select a preset in the list first.", true);
        return;
    }
    if (processor.loadPreset (selectedPath))
        showStatus ("Loaded \"" + processor.getCurrentPresetName() + "\".");
    else
        showStatus ("Couldn't read that preset file.", true);
    presetList.repaint();
}

void PresetsView::applyChanges()
{
    if (selectedPath.isEmpty())
    {
        showStatus ("Select a preset in the list first.", true);
        return;
    }

    auto& lib = processor.getPresetLibrary();
    const auto wasCurrent = selectedPath == processor.getCurrentPresetPath();
    const auto newPath = lib.renameOrMove (selectedPath, nameBox.getText(), chosenFolder());
    if (newPath.isEmpty())
    {
        showStatus ("A preset with that name is already in that folder.", true);
        return;
    }
    lib.setTags (newPath, PresetLibrary::parseTags (tagsBox.getText()));
    selectedPath = newPath;
    if (wasCurrent)
        processor.setCurrentPreset (newPath);   // same sound, new name: no reload
    processor.notifyPresetsChanged();
    selectPreset (newPath);
    showStatus ("Updated.");
}

void PresetsView::deleteSelected()
{
    const auto* preset = processor.getPresetLibrary().find (selectedPath);
    if (selectedPath.isEmpty() || preset == nullptr)
    {
        showStatus ("Select a preset in the list first.", true);
        return;
    }
    const auto path = selectedPath, name = preset->name;
    confirmThen ("Delete preset?", "Delete \"" + name + "\"?\nUndo (Ctrl+Z) brings it back.", "Delete preset", [this, path, name]
    {
        if (deleteWithUndo (path, false, "Delete preset " + name))
        {
            selectedPath = {};
            nameBox.clear();
            tagsBox.clear();
            showStatus ("Deleted \"" + name + "\". Undo (Ctrl+Z) brings it back.");
        }
        else
        {
            showStatus ("Couldn't delete that preset.", true);
        }
    });
}

void PresetsView::deleteFolder (const juce::String& folder)
{
    const int count = processor.getPresetLibrary().countPresetsIn (folder);
    const auto shortName = folder.fromLastOccurrenceOf ("/", false, false);
    const auto message = count == 0 ? "Delete the empty folder \"" + shortName + "\"?"
                                    : "Delete the folder \"" + shortName + "\" and the " + juce::String (count)
                                          + (count == 1 ? " preset" : " presets") + " in it?\nUndo (Ctrl+Z) brings them back.";
    confirmThen ("Delete folder?", message, "Delete folder", [this, folder, shortName]
    {
        if (deleteWithUndo (folder, true, "Delete folder " + shortName))
        {
            folderList.selectRow (allRow);
            showStatus ("Deleted folder \"" + shortName + "\". Undo (Ctrl+Z) brings it back.");
        }
        else
        {
            showStatus ("Couldn't delete that folder.", true);
        }
    });
}

bool PresetsView::deleteWithUndo (const juce::String& relativePath, bool isFolder, const juce::String& description)
{
    auto& lib = processor.getPresetLibrary();
    auto token = std::make_shared<juce::String> (lib.moveToRecentlyDeleted (relativePath, isFolder));
    if (token->isEmpty())
        return false;

    auto* proc = &processor;
    processor.beginUndoStep();
    processor.recordAction (description,
        [proc, token]
        {
            if (proc->getPresetLibrary().restoreDeleted (*token))
                proc->notifyPresetsChanged();
        },
        [proc, token, relativePath, isFolder]
        {
            *token = proc->getPresetLibrary().moveToRecentlyDeleted (relativePath, isFolder);
            proc->notifyPresetsChanged();
        });
    processor.notifyPresetsChanged();
    return true;
}

void PresetsView::confirmThen (const juce::String& title, const juce::String& message, const juce::String& okText, std::function<void()> action)
{
    if (! processor.getPresetLibrary().shouldConfirmDeletes())
    {
        action();
        return;
    }

    confirmOverlay = std::make_unique<ConfirmOverlay> (title, message, okText);
    auto close = [safe = juce::Component::SafePointer<PresetsView> (this)] (bool confirmed, bool dontAsk, std::function<void()> a)
    {
        // Run after the click finishes: closing destroys the button that was clicked.
        juce::MessageManager::callAsync ([safe, confirmed, dontAsk, a]
        {
            if (safe == nullptr)
                return;
            safe->confirmOverlay.reset();
            if (! confirmed)
                return;
            if (dontAsk)
            {
                safe->processor.getPresetLibrary().setConfirmDeletes (false);
                safe->askBeforeDeleting.setToggleState (false, juce::dontSendNotification);
            }
            a();
        });
    };
    auto* o = confirmOverlay.get();
    o->ok.onClick = [o, close, action] { close (true, o->dontAsk.getToggleState(), action); };
    o->cancel.onClick = [close] { close (false, false, nullptr); };
    addAndMakeVisible (*o);
    o->setBounds (getLocalBounds());
    o->grabKeyboardFocus();
}

void PresetsView::importFile()
{
    chooser = std::make_unique<juce::FileChooser> ("Import a PATCHED preset", juce::File(), "*.patched");
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles
                              | juce::FileBrowserComponent::canSelectMultipleItems,
        [this, safe = juce::Component::SafePointer<PresetsView> (this)] (const juce::FileChooser& fc)
        {
            if (safe == nullptr)
                return;
            int imported = 0;
            juce::String last;
            for (auto& f : fc.getResults())
            {
                const auto path = processor.getPresetLibrary().importFile (f, chosenFolder());
                if (path.isNotEmpty()) { ++imported; last = path; }
            }
            processor.notifyPresetsChanged();
            if (imported > 0)
            {
                selectPreset (last);
                refreshPresetList();
                showStatus ("Imported " + juce::String (imported) + (imported == 1 ? " preset." : " presets."));
            }
            else if (! fc.getResults().isEmpty())
            {
                showStatus ("That file isn't a PATCHED preset.", true);
            }
        });
}

void PresetsView::addFolder()
{
    const auto name = PresetLibrary::sanitiseName (newFolderName.getText());
    if (name.isEmpty())
    {
        newFolderName.grabKeyboardFocus();
        return;
    }
    const auto parent = selectedFolderFilter();
    const auto folder = parent.isEmpty() ? name : parent + "/" + name;
    if (processor.getPresetLibrary().createFolder (folder))
    {
        newFolderName.clear();
        refreshAll (true);
        const int idx = folders.indexOf (folder);
        if (idx >= 0)
            folderList.selectRow (firstFolderRow + idx);
        showStatus ("Added folder \"" + folder + "\".");
    }
    else
    {
        showStatus ("Couldn't create that folder.", true);
    }
}

//==============================================================================
void PresetsView::paint (juce::Graphics& g)
{
    g.fillAll (RackLookAndFeel::railColour);

    for (auto panel : { leftPanel, middlePanel, rightPanel })
        RackLookAndFeel::drawFaceplate (g, panel.toFloat(), juce::Colour (0xff34363c));

    g.setColour (RackLookAndFeel::panelText.withAlpha (0.8f));
    g.setFont (juce::FontOptions (11.0f, juce::Font::bold));
    g.drawText ("FOLDERS", leftPanel.reduced (20, 0).withTrimmedTop (12).withHeight (16), juce::Justification::centredLeft);
    g.drawText ("PRESETS", middlePanel.reduced (20, 0).withTrimmedTop (12).withHeight (16), juce::Justification::centredLeft);
    g.drawText (juce::String (visible.size()) + " SHOWN", middlePanel.reduced (20, 0).withTrimmedTop (12).withHeight (16),
                juce::Justification::centredRight);
    g.drawText ("SELECTED PRESET", rightPanel.reduced (20, 0).withTrimmedTop (12).withHeight (16), juce::Justification::centredLeft);

    for (auto [c, text] : { std::pair<juce::Component*, const char*> { &nameBox, "NAME" }, { &folderBox, "FOLDER" },
                            { &tagsBox, "TAGS" } })
        g.drawText (text, c->getBounds().translated (0, -14).withHeight (12), juce::Justification::centredLeft);

    const auto current = processor.getCurrentPresetName();
    if (! lcdArea.isEmpty())
        RackLookAndFeel::drawLcd (g, lcdArea.toFloat(),
                              { "LOADED", current.isEmpty() ? juce::String ("(unsaved rack)") : current });
}

void PresetsView::resized()
{
    auto r = getLocalBounds().reduced (6);
    leftPanel = r.removeFromLeft (230);
    r.removeFromLeft (6);
    rightPanel = r.removeFromRight (300);
    r.removeFromRight (6);
    middlePanel = r;

    {
        auto a = leftPanel.reduced (16, 0).withTrimmedTop (34).withTrimmedBottom (16);
        askBeforeDeleting.setBounds (a.removeFromBottom (24));
        a.removeFromBottom (4);
        auto lower = a.removeFromBottom (28);
        deleteFolderButton.setBounds (lower);
        a.removeFromBottom (6);
        auto bottom = a.removeFromBottom (28);
        addFolderButton.setBounds (bottom.removeFromRight (90));
        bottom.removeFromRight (6);
        newFolderName.setBounds (bottom);
        a.removeFromBottom (8);
        folderList.setBounds (a);
    }
    {
        auto a = middlePanel.reduced (16, 0).withTrimmedTop (34).withTrimmedBottom (16);
        auto top = a.removeFromTop (30);
        showFolderButton.setBounds (top.removeFromRight (100));
        top.removeFromRight (6);
        importButton.setBounds (top.removeFromRight (100));
        top.removeFromRight (8);
        search.setBounds (top);
        a.removeFromTop (8);
        presetList.setBounds (a);
    }
    {
        auto a = rightPanel.reduced (16, 0).withTrimmedTop (34).withTrimmedBottom (16);
        // The header shows the loaded preset too, so drop this display when space is short.
        lcdArea = a.getHeight() >= 400 ? a.removeFromTop (46) : juce::Rectangle<int>();
        a.removeFromTop (lcdArea.isEmpty() ? 14 : 22);
        nameBox.setBounds (a.removeFromTop (28));
        a.removeFromTop (20);
        folderBox.setBounds (a.removeFromTop (28));
        a.removeFromTop (20);
        tagsBox.setBounds (a.removeFromTop (28));
        a.removeFromTop (12);

        auto row = [&a] { auto x = a.removeFromTop (30); a.removeFromTop (6); return x; };
        auto pair = row();
        loadButton.setBounds (pair.removeFromLeft (pair.getWidth() / 2 - 3));
        pair.removeFromLeft (6);
        saveNewButton.setBounds (pair);
        overwriteButton->setBounds (row());
        applyButton.setBounds (row());
        deleteButton.setBounds (row());
        status.setBounds (a);
    }

    if (confirmOverlay != nullptr)
        confirmOverlay->setBounds (getLocalBounds());
}

} // namespace patched

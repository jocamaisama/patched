#include "PluginPicker.h"
#include "RackLookAndFeel.h"

namespace patched
{

PluginPicker::PluginPicker (PluginHost& h, Kind k, std::vector<Action> extraActions)
    : host (h), kind (k), actions (std::move (extraActions))
{
    search.setTextToShowWhenEmpty ("Search plugins (name, maker, VST2...)", RackLookAndFeel::lcdText.withAlpha (0.45f));
    search.setFont (juce::FontOptions (15.0f));
    search.setColour (juce::TextEditor::backgroundColourId, RackLookAndFeel::lcdBackground);
    search.setColour (juce::TextEditor::textColourId, RackLookAndFeel::lcdText);
    search.setColour (juce::TextEditor::outlineColourId, juce::Colours::black);
    search.setColour (juce::TextEditor::focusedOutlineColourId, juce::Colour (0xffffb347));
    search.setEscapeAndReturnKeysConsumed (false);
    search.onTextChange = [this] { rebuildRows(); };
    search.addKeyListener (this);
    search.onReturnKey = [this]
    {
        const int row = list.getSelectedRow();
        choose (row >= 0 ? row : firstChoosableRow());
    };
    search.onEscapeKey = [this]
    {
        if (search.isEmpty())
        {
            if (auto* box = findParentComponentOfClass<juce::CallOutBox>())
                box->dismiss();
        }
        else
            search.clear(), rebuildRows();
    };
    addAndMakeVisible (search);

    list.setRowHeight (24);
    list.setColour (juce::ListBox::backgroundColourId, RackLookAndFeel::lcdBackground);
    addAndMakeVisible (list);

    host.getKnownPlugins().addChangeListener (this);
    refresh();
}

PluginPicker::~PluginPicker()
{
    host.getKnownPlugins().removeChangeListener (this);
}

void PluginPicker::refresh()
{
    plugins.clear();
    if (kind != Kind::effects)
        plugins.addArray (host.getInstruments());
    if (kind != Kind::instruments)
        plugins.addArray (host.getEffects());
    numPlugins = plugins.size();
    rebuildRows();
}

bool PluginPicker::matches (const juce::PluginDescription& d, const juce::String& text)
{
    const auto haystack = (d.name + " " + d.manufacturerName + " " + PluginHost::menuName (d) + " " + d.pluginFormatName
                           + (d.pluginFormatName == "VST" ? " vst2" : "") + " " + d.category).toLowerCase();
    for (const auto& word : juce::StringArray::fromTokens (text.toLowerCase(), " ", {}))
        if (word.isNotEmpty() && ! haystack.contains (word))
            return false;
    return true;
}

void PluginPicker::rebuildRows()
{
    const auto text = search.getText().trim();
    rows.clear();

    for (int i = 0; i < (int) actions.size(); ++i)
        if (text.isEmpty() || actions[(size_t) i].label.containsIgnoreCase (text))
            rows.push_back ({ Row::Type::action, actions[(size_t) i].label, {}, i });

    auto addPlugin = [this] (const juce::PluginDescription& d) { rows.push_back ({ Row::Type::plugin, PluginHost::menuName (d), d }); };

    if (text.isEmpty())
    {
        juce::Array<juce::PluginDescription> recent;
        if (kind != Kind::effects)     recent.addArray (host.getRecent (true));
        if (kind != Kind::instruments) recent.addArray (host.getRecent (false));
        // Keep only ones still listed (a VST2 twin hidden by its VST3 stays hidden).
        juce::Array<juce::PluginDescription> shown;
        for (const auto& r : recent)
            for (const auto& p : plugins)
                if (p.createIdentifierString() == r.createIdentifierString() && shown.size() < 8)
                    { shown.add (p); break; }

        if (! shown.isEmpty())
        {
            rows.push_back ({ Row::Type::header, "RECENT" });
            for (const auto& d : shown) addPlugin (d);
            rows.push_back ({ Row::Type::header, "ALL PLUGINS (" + juce::String (plugins.size()) + ")" });
        }
        for (const auto& d : plugins) addPlugin (d);
        if (plugins.isEmpty())
            rows.push_back ({ Row::Type::header, "NOTHING SCANNED YET: USE THE PLUGIN SCANNER TAB" });
    }
    else
    {
        int found = 0;
        for (const auto& d : plugins)
            if (matches (d, text)) { addPlugin (d); ++found; }
        if (found == 0)
            rows.push_back ({ Row::Type::header, "NO MATCHES" });
    }

    list.updateContent();
    list.deselectAllRows();
    if (text.isNotEmpty())
        if (const int first = firstChoosableRow(); first >= 0)
            list.selectRow (first);
    list.repaint();
}

int PluginPicker::firstChoosableRow() const
{
    for (int i = 0; i < (int) rows.size(); ++i)
        if (rows[(size_t) i].type == Row::Type::plugin || (rows[(size_t) i].type == Row::Type::action && search.isEmpty()))
            return i;
    for (int i = 0; i < (int) rows.size(); ++i)
        if (rows[(size_t) i].type != Row::Type::header)
            return i;
    return -1;
}

std::optional<juce::PluginDescription> PluginPicker::getSelected() const
{
    const int row = list.getSelectedRow();
    if (juce::isPositiveAndBelow (row, (int) rows.size()) && rows[(size_t) row].type == Row::Type::plugin)
        return rows[(size_t) row].desc;
    return std::nullopt;
}

void PluginPicker::focusSearch()
{
    juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<PluginPicker> (this)]
    {
        if (safe != nullptr && safe->isShowing())
            safe->search.grabKeyboardFocus();
    });
}

void PluginPicker::choose (int row)
{
    if (! juce::isPositiveAndBelow (row, (int) rows.size()))
        return;

    const auto chosen = rows[(size_t) row];   // copy: the callbacks may delete this picker
    if (chosen.type == Row::Type::header)
        return;

    auto* box = findParentComponentOfClass<juce::CallOutBox>();
    if (box != nullptr)
    {
        // Hide at once but stay in front for a moment: the second click of a double-click
        // would otherwise land on whatever is under the pop-up (the tab bar, say).
        if (picked)
            return;
        picked = true;
        box->setAlpha (0.0f);
        juce::Timer::callAfterDelay (450, [safeBox = juce::Component::SafePointer<juce::CallOutBox> (box)]
        {
            if (safeBox != nullptr)
                safeBox->dismiss();
        });
    }

    if (chosen.type == Row::Type::action)
    {
        if (auto run = actions[(size_t) chosen.action].run)
            run();
        return;
    }

    if (auto pick = onPick)
        pick (chosen.desc);
}

void PluginPicker::moveSelection (int delta)
{
    int row = list.getSelectedRow();
    for (int i = 0; i < (int) rows.size(); ++i)
    {
        row = juce::jlimit (0, (int) rows.size() - 1, row + delta);
        if (rows[(size_t) row].type != Row::Type::header)
        {
            list.selectRow (row);
            return;
        }
        if (row == 0 || row == (int) rows.size() - 1)
            return;
    }
}

bool PluginPicker::keyPressed (const juce::KeyPress& key)
{
    if (key == juce::KeyPress::downKey)   { moveSelection (1);  return true; }
    if (key == juce::KeyPress::upKey)     { moveSelection (-1); return true; }

    // Typing while the list has focus goes into the search box.
    const auto c = key.getTextCharacter();
    if (c >= ' ' && ! key.getModifiers().isCommandDown() && ! key.getModifiers().isCtrlDown() && ! search.hasKeyboardFocus (false))
    {
        search.grabKeyboardFocus();
        search.moveCaretToEnd();
        search.insertTextAtCaret (juce::String::charToString (c));
        return true;
    }
    return false;
}

void PluginPicker::selectedRowsChanged (int row)
{
    // Headers can't be selected.
    if (juce::isPositiveAndBelow (row, (int) rows.size()) && rows[(size_t) row].type == Row::Type::header)
        list.deselectRow (row);
}

void PluginPicker::listBoxItemClicked (int row, const juce::MouseEvent&)
{
    if (singleClickPicks)
        choose (row);
}

void PluginPicker::listBoxItemDoubleClicked (int row, const juce::MouseEvent&)
{
    if (! singleClickPicks)
        choose (row);
}

void PluginPicker::paintListBoxItem (int row, juce::Graphics& g, int width, int height, bool selected)
{
    if (! juce::isPositiveAndBelow (row, (int) rows.size()))
        return;
    const auto& r = rows[(size_t) row];

    if (r.type == Row::Type::header)
    {
        g.setColour (RackLookAndFeel::lcdText.withAlpha (0.08f));
        g.fillRect (0, 2, width, height - 4);
        g.setColour (juce::Colour (0xffffb347));
        g.setFont (juce::FontOptions (11.0f, juce::Font::bold));
        g.drawText (r.text, 8, 0, width - 16, height, juce::Justification::centredLeft);
        return;
    }

    if (selected)
        g.fillAll (RackLookAndFeel::lcdText.withAlpha (0.2f));

    g.setFont (RackLookAndFeel::lcdFont (14.0f));
    g.setColour (r.type == Row::Type::action ? juce::Colour (0xff59c8ff) : RackLookAndFeel::lcdText);

    auto text = r.text;
    if (r.type == Row::Type::plugin && kind == Kind::all)
        text = (r.desc.isInstrument ? "INST  " : "FX    ") + text;
    const int nameWidth = r.type == Row::Type::action ? width - 16 : (int) (width * 0.62f);
    g.drawText (text, 8, 0, nameWidth, height, juce::Justification::centredLeft, true);

    if (r.type == Row::Type::plugin)
    {
        g.setColour (RackLookAndFeel::lcdText.withAlpha (0.55f));
        g.setFont (juce::FontOptions (12.0f));
        const auto format = r.desc.pluginFormatName == "VST" ? juce::String ("VST2")
                          : r.desc.pluginFormatName == "AudioUnit" ? juce::String ("AU") : r.desc.pluginFormatName;
        g.drawText (r.desc.manufacturerName + "  " + format, nameWidth + 12, 0, width - nameWidth - 20, height,
                    juce::Justification::centredRight, true);
    }
}

void PluginPicker::paint (juce::Graphics& g)
{
    g.fillAll (RackLookAndFeel::railColour);
}

void PluginPicker::resized()
{
    auto r = getLocalBounds().reduced (6);
    search.setBounds (r.removeFromTop (28));
    r.removeFromTop (6);
    list.setBounds (r);
}

void PluginPicker::showPopup (PluginHost& host, Kind kind, juce::Component& target,
                              std::function<void (const juce::PluginDescription&)> onPick,
                              std::vector<Action> extraActions)
{
    auto picker = std::make_unique<PluginPicker> (host, kind, std::move (extraActions));
    picker->onPick = std::move (onPick);
    picker->setSize (400, 440);
    auto* raw = picker.get();

    // Shown inside PATCHED's own window, so typing works inside a DAW too.
    auto* parent = target.getTopLevelComponent();
    const auto area = parent != nullptr ? parent->getLocalArea (&target, target.getLocalBounds())
                                        : target.getScreenBounds();
    juce::CallOutBox::launchAsynchronously (std::move (picker), area, parent);
    raw->focusSearch();
}

} // namespace patched

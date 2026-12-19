#pragma once

#include "Hosting/PluginHost.h"

namespace patched
{

/** A plugin list with a search box: type to filter by name, maker or format.
    With the box empty it shows Recent first, then everything.

    Used in a pop-up for the rack LOAD button and the effect slots, and inside the
    Plugin Scanner tab. */
class PluginPicker : public juce::Component,
                     private juce::ListBoxModel,
                     private juce::ChangeListener,
                     private juce::KeyListener
{
public:
    enum class Kind { instruments, effects, all };

    struct Action
    {
        juce::String label;
        std::function<void()> run;
    };

    PluginPicker (PluginHost&, Kind, std::vector<Action> extraActions = {});
    ~PluginPicker() override;

    /** Called when a plugin is chosen (click in a pop-up, double-click or Enter in the tab). */
    std::function<void (const juce::PluginDescription&)> onPick;
    /** True: one click picks (pop-ups). False: click selects, double-click picks. */
    bool singleClickPicks = true;

    std::optional<juce::PluginDescription> getSelected() const;
    int getNumPlugins() const noexcept   { return numPlugins; }
    void focusSearch();
    void refresh();

    void paint (juce::Graphics&) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress&) override;
    bool keyPressed (const juce::KeyPress& key, juce::Component*) override   { return keyPressed (key); }   // arrows while typing

    /** Opens a picker in a pop-up next to `target`. */
    static void showPopup (PluginHost&, Kind, juce::Component& target,
                           std::function<void (const juce::PluginDescription&)> onPick,
                           std::vector<Action> extraActions = {});

    /** True if every word of the search appears in the plugin's name, maker or format. */
    static bool matches (const juce::PluginDescription&, const juce::String& search);

private:
    struct Row
    {
        enum class Type { header, action, plugin } type;
        juce::String text;
        juce::PluginDescription desc;
        int action = -1;
    };

    int getNumRows() override   { return (int) rows.size(); }
    void paintListBoxItem (int row, juce::Graphics&, int width, int height, bool selected) override;
    void listBoxItemClicked (int row, const juce::MouseEvent&) override;
    void listBoxItemDoubleClicked (int row, const juce::MouseEvent&) override;
    void returnKeyPressed (int row) override   { choose (row); }
    void selectedRowsChanged (int row) override;
    void changeListenerCallback (juce::ChangeBroadcaster*) override   { refresh(); }

    void rebuildRows();
    void choose (int row);
    void moveSelection (int delta);
    int firstChoosableRow() const;

    PluginHost& host;
    const Kind kind;
    std::vector<Action> actions;
    std::vector<Row> rows;
    juce::Array<juce::PluginDescription> plugins;
    int numPlugins = 0;
    bool picked = false;   // in a pop-up: already chose, waiting to close

    juce::TextEditor search;
    juce::ListBox list { "plugins", this };
};

} // namespace patched

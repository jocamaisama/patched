#include "EffectsView.h"
#include "Parameters.h"
#include "RackLookAndFeel.h"
#include "Hosting/PluginStateFiles.h"
#include "LevelMeter.h"
#include "PluginPicker.h"
#include "ConfirmPanel.h"

namespace patched
{

using RackState::busChainBase;
using RackState::masterChainId;

static bool isRackChain (int chainId)   { return juce::isPositiveAndBelow (chainId, RackEngine::numSlots); }

//==============================================================================
/** One insert position in a mixer strip. */
class InsertRow : public juce::Component,
                  public juce::FileDragAndDropTarget,
                  public juce::SettableTooltipClient
{
public:
    InsertRow (EffectsView& o, int chain, int pos) : owner (o), chainId (chain), position (pos)
    {
        mixKnob.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
        mixKnob.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
        mixKnob.setRange (0.0, 1.0);
        mixKnob.setDoubleClickReturnValue (true, 1.0);
        mixKnob.setColour (juce::Slider::thumbColourId, juce::Colour (0xff59c8ff));
        mixKnob.setTooltip ("Dry / wet");
        mixKnob.setPopupDisplayEnabled (true, true, nullptr);
        mixKnob.textFromValueFunction = [] (double v) { return juce::String (juce::roundToInt (v * 100)) + "% wet"; };
        mixKnob.onValueChange = [this] { if (auto* i = insert()) i->mix = (float) mixKnob.getValue(); if (onMixChanged) onMixChanged(); };
        addChildComponent (mixKnob);
        refresh();
    }

    /** Called when the mouse comes over this row (the strip shows a big MIX knob for it). */
    std::function<void (int position)> onHover;
    std::function<void()> onMixChanged;
    int getPosition() const noexcept   { return position; }

    void mouseEnter (const juce::MouseEvent&) override   { if (onHover) onHover (position); }

    // Drop a .vstpreset / .fxp / .fst on an effect to load it.
    bool isInterestedInFileDrag (const juce::StringArray& files) override
    {
        return files.size() > 0 && pluginstate::isStateFile (juce::File (files[0])) && insert() != nullptr;
    }
    void filesDropped (const juce::StringArray& files, int, int) override
    {
        dropHover = false;
        juce::String message;
        const juce::File file (files[0]);
        auto& proc = owner.getProcessor();
        bool ok = false;

        // An FL .fst names its plugin(s): an empty insert, or a whole saved mixer track, loads them.
        const bool isFst = file.hasFileExtension ("fst");
        if (isFst && (! insert()->hasPlugin() || pluginstate::parseFstAll (file).size() > 1))
            ok = proc.loadFstIntoChain (chainId, position, file, message);
        else if (! insert()->hasPlugin())
            message = "Load an effect into this slot first, then drop its preset file on it.";
        else
        {
            ok = proc.loadStateFileIntoInsert (chainId, position, file, message);
            if (ok) message = "Loaded " + file.getFileNameWithoutExtension();
        }
        showFlash (ok ? (message.isNotEmpty() ? message : "Loaded " + file.getFileNameWithoutExtension()) : message, ! ok);
    }

    /** A short message across the row (green, or red for errors); the tooltip keeps it. */
    void showFlash (const juce::String& text, bool isError)
    {
        flash = text;
        flashIsError = isError;
        setTooltip (text);
        repaint();
        juce::Timer::callAfterDelay (isError ? 6000 : 4000, [safe = juce::Component::SafePointer<InsertRow> (this), text]
        {
            if (safe != nullptr && safe->flash == text)
            {
                safe->flash.clear();
                safe->repaint();
            }
        });
    }

    void syncMix()
    {
        if (auto* i = insert(); i != nullptr && ! mixKnob.isMouseButtonDown())
            mixKnob.setValue (i->mix.load(), juce::dontSendNotification);
    }

    InsertSlot* insert() const
    {
        auto* chain = owner.getProcessor().getChain (chainId);
        return chain != nullptr ? &chain->getInsert (position) : nullptr;
    }

    void refresh()
    {
        auto* i = insert();
        const bool filled = i != nullptr && (i->hasPlugin() || i->missingPluginXml != nullptr);
        mixKnob.setVisible (filled);
        if (i != nullptr)
        {
            mixKnob.setValue (i->mix.load(), juce::dontSendNotification);
            mixKnob.attachModTarget (owner.getProcessor(), owner.getProcessor().getInsertMixId (i));
        }
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        auto* i = insert();
        auto r = getLocalBounds().toFloat().reduced (1.0f);
        const bool has = i != nullptr && i->hasPlugin();
        const bool missing = i != nullptr && ! has && i->missingPluginXml != nullptr;
        const auto* chain = owner.getProcessor().getChain (chainId);
        const bool stripOff = chain != nullptr && chain->bypassed.load();
        const bool bypassed = i != nullptr && i->bypassed.load();

        g.setColour (dragging ? juce::Colour (0xff3a4a5a) : juce::Colour (0xff121315));
        g.fillRoundedRectangle (r, 2.0f);

        // Bypass switch: a lit power button while the effect is on.
        auto power = r.removeFromLeft (17.0f).reduced (2.0f);
        if (has || missing)
        {
            const auto on = juce::Colour (0xff59ff7a);
            g.setColour (bypassed ? juce::Colour (0xff2a2c30) : on.withAlpha (0.18f));
            g.fillRoundedRectangle (power, 2.0f);
            const auto c = power.getCentre();
            const float rad = power.getWidth() * 0.3f;
            juce::Path icon;
            icon.addCentredArc (c.x, c.y, rad, rad, 0.0f, 0.65f, juce::MathConstants<float>::twoPi - 0.65f, true);
            g.setColour (bypassed ? juce::Colours::white.withAlpha (0.3f) : on);
            g.strokePath (icon, juce::PathStrokeType (1.4f));
            g.drawLine (c.x, c.y - rad - 1.0f, c.x, c.y, 1.4f);
        }
        r.removeFromLeft (2.0f);

        r.removeFromRight (mixKnob.isVisible() ? (float) getHeight() : 0.0f);
        g.setFont (RackLookAndFeel::lcdFont (10.5f));
        if (dropHover || flash.isNotEmpty())
        {
            g.setColour (flashIsError && ! dropHover ? juce::Colour (0xffff8a6a) : juce::Colour (0xff6fe0c8));
            g.drawText (dropHover ? juce::String ("Drop to load preset") : flash, r, juce::Justification::centredLeft, true);
        }
        else if (has)
        {
            g.setColour (RackLookAndFeel::lcdText.withAlpha (bypassed || stripOff ? 0.4f : 1.0f));
            g.drawText (i->getPlugin()->getName(), r, juce::Justification::centredLeft, true);
        }
        else if (missing)
        {
            g.setColour (juce::Colour (0xffff8a6a));
            g.drawText (i->missingPluginXml->getStringAttribute ("name") + " ?", r, juce::Justification::centredLeft, true);
        }
        else
        {
            g.setColour (RackLookAndFeel::lcdText.withAlpha (0.25f));
            g.drawText (juce::String (position + 1) + "  +", r, juce::Justification::centredLeft, true);
        }
    }

    void resized() override   { mixKnob.setBounds (getLocalBounds().removeFromRight (getHeight()).reduced (1)); }

    void mouseMove (const juce::MouseEvent& e) override
    {
        auto* i = insert();
        const bool filled = i != nullptr && (i->hasPlugin() || i->missingPluginXml != nullptr);
        setTooltip (! filled ? "Click to add an effect"
                    : e.x < 17 ? "Bypass on/off"
                               : "Click to open, right-click for options, drag to reorder. Drop a .fst, .vstpreset or .fxp here to load it.");
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        dragging = false;
        auto* i = insert();
        if (e.x < 17 && i != nullptr && (i->hasPlugin() || i->missingPluginXml != nullptr))
        {
            owner.toggleBypass (chainId, position);
            ignoreClick = true;
            return;
        }
        ignoreClick = false;
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        auto* i = insert();
        if (ignoreClick || i == nullptr || ! i->hasPlugin() || e.getDistanceFromDragStart() < 5)
            return;
        dragging = true;
        repaint();
    }

    void mouseUp (const juce::MouseEvent& e) override
    {
        if (ignoreClick)
            return;

        if (dragging)
        {
            dragging = false;
            const int rowH = getHeight();
            const int target = juce::jlimit (0, EffectChain::numInserts - 1, position + juce::roundToInt ((float) e.getDistanceFromDragStartY() / (float) rowH));
            if (target != position)
                owner.getProcessor().moveEffect (chainId, position, target);
            repaint();
            return;
        }

        auto* i = insert();
        if (e.mods.isPopupMenu() || i == nullptr || ! i->hasPlugin())
            owner.showInsertMenu (chainId, position, *this);
        else
            owner.openInsertEditor (chainId, position);
    }

private:
    EffectsView& owner;
    const int chainId, position;
    RackKnob mixKnob;
    bool dragging = false, ignoreClick = false, dropHover = false, flashIsError = false;
    juce::String flash;
};

//==============================================================================
class EffectsView::Strip : public juce::Component,
                           public juce::FileDragAndDropTarget
{
public:
    Strip (EffectsView& o, int chain) : owner (o), chainId (chain)
    {
        auto& p = owner.getProcessor();
        auto& state = p.getParameters();

        for (int i = 0; i < EffectChain::numInserts; ++i)
        {
            rows.push_back (std::make_unique<InsertRow> (owner, chainId, i));
            rows.back()->onHover = [this] (int pos) { selectInsert (pos); };
            rows.back()->onMixChanged = [this] { syncBigMix(); };
            addAndMakeVisible (*rows.back());
        }

        modeButton.setClickingTogglesState (true);
        modeButton.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xff59c8ff));
        modeButton.setTooltip ("Series: effects run one after another. Parallel: each effect gets the dry signal and the results are mixed.");
        modeButton.onClick = [this] { owner.getProcessor().setChainParallel (chainId, modeButton.getToggleState()); };
        addAndMakeVisible (modeButton);

        fader.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 64, 16);
        addAndMakeVisible (fader);

        // A full-size dry/wet knob for the insert under the mouse (or last pointed at).
        bigMix.setRange (0.0, 1.0);
        bigMix.setDoubleClickReturnValue (true, 1.0);
        bigMix.setColour (juce::Slider::thumbColourId, juce::Colour (0xff59c8ff));
        bigMix.textFromValueFunction = [] (double v) { return juce::String (juce::roundToInt (v * 100)) + "% wet"; };
        bigMix.setTooltip ("Dry / wet of the insert you last pointed at. Drag an LFO here to modulate it.");
        bigMix.onValueChange = [this]
        {
            if (auto* i = selectedInsert())
                i->mix = (float) bigMix.getValue();
            for (auto& r : rows) r->syncMix();
        };
        addChildComponent (bigMix);

        bypassButton.setClickingTogglesState (false);
        bypassButton.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xffff9f0a));
        bypassButton.setTooltip ("Bypass every effect on this strip. Each effect's power button turns just that one off.");
        bypassButton.onClick = [this]
        {
            if (auto* c = owner.getProcessor().getChain (chainId))
                owner.getProcessor().setChainBypassed (chainId, ! c->bypassed.load());
        };
        addAndMakeVisible (bypassButton);
        addAndMakeVisible (meter);

        if (isRackChain (chainId))
        {
            fader.attach (state, params::slotId (chainId, "gain"));
            pan.attach (state, params::slotId (chainId, "pan"));
            addAndMakeVisible (pan);

            for (auto* b : { &mute, &solo })
            {
                b->setClickingTogglesState (true);
                addAndMakeVisible (b);
            }
            mute.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xffff5a4a));
            solo.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xffffd84a));
            muteAtt = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (state, params::slotId (chainId, "mute"), mute);
            soloAtt = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (state, params::slotId (chainId, "solo"), solo);

            setMouseCursor (juce::MouseCursor::LeftRightResizeCursor);
        }
        else if (chainId == masterChainId)
            fader.attach (state, params::masterGain);
        else
            fader.attach (state, params::busReturnId (chainId - busChainBase));

        refresh();
    }

    int getChainId() const noexcept   { return chainId; }

    void refresh()
    {
        if (auto* chain = owner.getProcessor().getChain (chainId))
        {
            modeButton.setToggleState (chain->parallel.load(), juce::dontSendNotification);
            modeButton.setButtonText (chain->parallel.load() ? "Parallel" : "Series");
        }
        for (auto& r : rows)
            r->refresh();
        selectInsert (selectedPosition);
        repaint();
    }

    InsertSlot* selectedInsert() const
    {
        auto* chain = owner.getProcessor().getChain (chainId);
        if (chain == nullptr || selectedPosition < 0)
            return nullptr;
        auto* i = &chain->getInsert (selectedPosition);
        return i->hasPlugin() || i->missingPluginXml != nullptr ? i : nullptr;
    }

    void selectInsert (int position)
    {
        auto* chain = owner.getProcessor().getChain (chainId);
        if (chain != nullptr && position >= 0)
        {
            auto& candidate = chain->getInsert (position);
            if (candidate.hasPlugin() || candidate.missingPluginXml != nullptr)
                selectedPosition = position;
        }
        auto* i = selectedInsert();
        if (i == nullptr)
        {
            // Fall back to the first filled insert, if any.
            selectedPosition = -1;
            if (chain != nullptr)
                for (int p = 0; p < EffectChain::numInserts && i == nullptr; ++p)
                    if (chain->getInsert (p).hasPlugin()) { selectedPosition = p; i = selectedInsert(); }
        }
        bigMix.setVisible (i != nullptr);
        if (i != nullptr)
        {
            bigMix.attachModTarget (owner.getProcessor(), owner.getProcessor().getInsertMixId (i));
            syncBigMix();
        }
        repaint (mixLabelArea);
    }

    void syncBigMix()
    {
        if (auto* i = selectedInsert(); i != nullptr && ! bigMix.isMouseButtonDown())
            bigMix.setValue (i->mix.load(), juce::dontSendNotification);
        if (auto* c = owner.getProcessor().getChain (chainId))
        {
            const bool bypassed = c->bypassed.load();
            if (bypassButton.getToggleState() != bypassed)
            {
                bypassButton.setToggleState (bypassed, juce::dontSendNotification);
                bypassButton.setButtonText (bypassed ? "Strip bypassed" : "Bypass strip");
                for (auto& r : rows) r->repaint();
            }
        }
    }

    // Dropping a preset file anywhere on the strip: an FL mixer-track .fst fills the
    // empty inserts; other preset files go to the selected effect.
    bool isInterestedInFileDrag (const juce::StringArray& files) override
    {
        return files.size() > 0 && pluginstate::isStateFile (juce::File (files[0]));
    }
    void filesDropped (const juce::StringArray& files, int, int) override
    {
        const juce::File file (files[0]);
        const bool hasSelected = selectedInsert() != nullptr && selectedInsert()->hasPlugin();
        if (hasSelected && ! (file.hasFileExtension ("fst") && pluginstate::parseFstAll (file).size() > 1))
        {
            rows[(size_t) selectedPosition]->filesDropped (files, 0, 0);
            return;
        }

        juce::String message;
        if (file.hasFileExtension ("fst"))
        {
            const bool ok = owner.getProcessor().loadFstIntoChain (chainId, -1, file, message);
            rows.front()->showFlash (message.isNotEmpty() ? message : "Nothing to load", ! ok);
        }
        else
        {
            rows.front()->showFlash ("Load an effect first, then drop its preset file on it.", true);
        }
    }

    void updateMeter (double seconds)
    {
        auto& engine = owner.getProcessor().getEngine();
        const float level = isRackChain (chainId) ? engine.getSlot (chainId).takePeakLevel()
                          : chainId == masterChainId ? engine.takeMasterPeak()
                                                     : engine.takeBusPeak (chainId - busChainBase);
        syncBigMix();   // follows changes made on the small knobs or by restore
        meter.push (level, seconds);
    }

    void paint (juce::Graphics& g) override
    {
        RackLookAndFeel::drawFaceplate (g, plateArea.toFloat().reduced (2.0f, 0.0f), owner.chainColour (chainId));
        RackLookAndFeel::drawLcd (g, lcdArea.toFloat(), { owner.chainName (chainId).substring (0, 12).toUpperCase() });

        g.setColour (juce::Colours::black.withAlpha (0.6f));
        g.fillRoundedRectangle (insertsArea.toFloat().expanded (2.0f), 3.0f);
        g.setColour (RackLookAndFeel::panelText.withAlpha (0.7f));
        g.setFont (juce::FontOptions (9.5f, juce::Font::bold));
        g.drawText ("INSERTS", insertsArea.withY (insertsArea.getY() - 13).withHeight (12), juce::Justification::centredLeft);

        if (bigMix.isVisible() && selectedInsert() != nullptr)
        {
            g.drawText ("MIX", mixLabelArea, juce::Justification::centredTop);
            g.setColour (juce::Colour (0xff59c8ff).withAlpha (0.25f));
            auto rowBounds = rows[(size_t) selectedPosition]->getBounds().toFloat();
            g.drawRoundedRectangle (rowBounds.expanded (1.0f), 3.0f, 1.0f);
        }
        if (isRackChain (chainId) && pan.isVisible())
        {
            g.setColour (RackLookAndFeel::panelText.withAlpha (0.7f));
            g.drawText ("PAN", panLabelArea, juce::Justification::centredTop);
        }

    }

    void resized() override
    {
        // The meter runs the full height in the gap beside the faceplate, clear of its screws.
        auto all = getLocalBounds();
        meterArea = all.removeFromRight (meterWidth).reduced (1, 6);
        meter.setBounds (meterArea);
        plateArea = all;

        auto r = plateArea.reduced (8, 8);
        lcdArea = r.removeFromTop (24);
        r.removeFromTop (16);
        insertsArea = r.removeFromTop (EffectChain::numInserts * 20);
        auto ia = insertsArea;
        for (auto& row : rows)
            row->setBounds (ia.removeFromTop (20));
        r.removeFromTop (6);
        modeButton.setBounds (r.removeFromTop (20));
        r.removeFromTop (6);

        if (isRackChain (chainId))
        {
            auto knobs = r.removeFromTop (54);
            auto left = knobs.removeFromLeft (knobs.getWidth() / 2);
            panLabelArea = left.removeFromBottom (12);
            pan.setBounds (left.withSizeKeepingCentre (40, 40));
            mixLabelArea = knobs.removeFromBottom (12);
            bigMix.setBounds (knobs.withSizeKeepingCentre (42, 42));
            bypassButton.setBounds (r.removeFromTop (20).reduced (2, 0));
            r.removeFromTop (4);
            auto b = r.removeFromTop (22);
            mute.setBounds (b.removeFromLeft (b.getWidth() / 2).reduced (2, 0));
            solo.setBounds (b.reduced (2, 0));
            r.removeFromTop (6);
        }
        else
        {
            auto knobs = r.removeFromTop (58);
            mixLabelArea = knobs.removeFromBottom (12);
            bigMix.setBounds (knobs.withSizeKeepingCentre (44, 44));
            bypassButton.setBounds (r.removeFromTop (20).reduced (2, 0));
            r.removeFromTop (30);
        }

        fader.setBounds (r.withTrimmedBottom (10));   // above the bottom screws
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu())
        {
            juce::PopupMenu m;
            auto* c = owner.getProcessor().getChain (chainId);
            m.addItem (1, "Clear all effects", c != nullptr && c->hasAnyEffect());
            m.showMenuAsync (juce::PopupMenu::Options().withMousePosition(),
                             [safe = juce::Component::SafePointer<EffectsView> (&owner), id = chainId] (int r)
                             {
                                 if (safe != nullptr && r == 1)
                                     safe->confirmClearStrip (id);
                             });
            return;
        }
        if (isRackChain (chainId)) owner.beginStripDrag (*this, chainId, e.getEventRelativeTo (getParentComponent()));
    }
    void mouseDrag (const juce::MouseEvent& e) override   { if (isRackChain (chainId)) owner.continueStripDrag (e.getEventRelativeTo (getParentComponent())); }
    void mouseUp (const juce::MouseEvent& e) override     { if (isRackChain (chainId)) owner.endStripDrag (e.getEventRelativeTo (getParentComponent())); }

    static constexpr int meterWidth = 18;
    static constexpr int width = 156 + meterWidth;

private:
    EffectsView& owner;
    const int chainId;
    std::vector<std::unique_ptr<InsertRow>> rows;
    juce::TextButton modeButton { "Series" }, mute { "M" }, solo { "S" }, bypassButton { "Bypass strip" };
    LevelMeter meter;
    RackKnob fader { juce::Slider::LinearVertical, juce::Slider::TextBoxBelow };
    RackKnob pan, bigMix;
    int selectedPosition = -1;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> muteAtt, soloAtt;
    juce::Rectangle<int> plateArea, lcdArea, insertsArea, meterArea, mixLabelArea, panLabelArea;
};

//==============================================================================
/** Every chain drawn left to right in processing order. Drag an effect sideways to reorder. */
class EffectsView::FlowView : public juce::Component
{
public:
    explicit FlowView (EffectsView& o) : owner (o) {}

    void rebuild (const juce::Array<int>& chainIds)
    {
        chains = chainIds;
        int mostEffects = 0;
        for (auto id : chains)
            if (auto* c = owner.getProcessor().getChain (id))
            {
                int n = 0;
                for (int p = 0; p < EffectChain::numInserts; ++p)
                    if (c->getInsert (p).hasPlugin() || c->getInsert (p).missingPluginXml != nullptr)
                        ++n;
                mostEffects = juce::jmax (mostEffects, c->parallel.load() ? 1 : n);
            }
        const int needed = 170 + mostEffects * (int) (boxWidth + 28.0f) + 200;
        setSize (juce::jmax (getParentWidth(), needed), 24 + chains.size() * rowHeight);
        layout();
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (RackLookAndFeel::railColour);
        auto* proc = &owner.getProcessor();

        g.setFont (juce::FontOptions (10.0f, juce::Font::bold));
        g.setColour (RackLookAndFeel::panelText.withAlpha (0.6f));
        g.drawText ("SIGNAL FLOWS LEFT TO RIGHT.  DRAG AN EFFECT SIDEWAYS TO CHANGE ITS PLACE IN THE CHAIN.  CLICK IT TO OPEN.",
                    12, 4, getWidth() - 24, 16, juce::Justification::centredLeft);

        for (int row = 0; row < chains.size(); ++row)
        {
            const int chainId = chains[row];
            auto* chain = proc->getChain (chainId);
            if (chain == nullptr) continue;

            const int y = 24 + row * rowHeight;
            const float cy = (float) y + rowHeight * 0.5f;
            const bool parallel = chain->parallel.load();

            // Source
            auto src = juce::Rectangle<float> (12.0f, cy - 16.0f, 130.0f, 32.0f);
            g.setColour (owner.chainColour (chainId));
            g.fillRoundedRectangle (src, 4.0f);
            g.setColour (juce::Colours::black.withAlpha (0.6f));
            g.drawRoundedRectangle (src, 4.0f, 1.0f);
            g.setColour (RackLookAndFeel::panelText);
            g.drawText (owner.chainName (chainId).toUpperCase(), src.reduced (6, 0), juce::Justification::centred, true);

            // Effects
            float x = src.getRight();
            std::vector<juce::Rectangle<float>> rowBoxes;
            for (auto& b : boxes)
                if (b.chainId == chainId)
                    rowBoxes.push_back (b.rect);

            const float destX = getWidth() - 160.0f;
            g.setColour (RackLookAndFeel::panelText.withAlpha (0.6f));

            if (rowBoxes.empty())
            {
                arrow (g, x, cy, destX, cy);
            }
            else if (! parallel)
            {
                for (auto& r : rowBoxes)
                {
                    arrow (g, x, cy, r.getX(), cy);
                    x = r.getRight();
                }
                arrow (g, x, cy, destX, cy);
            }
            else
            {
                const float splitX = x + 14.0f, joinX = rowBoxes.front().getRight() + 14.0f;
                g.drawLine (x, cy, splitX, cy, 1.4f);
                for (auto& r : rowBoxes)
                {
                    g.drawLine (splitX, cy, splitX, r.getCentreY(), 1.4f);
                    arrow (g, splitX, r.getCentreY(), r.getX(), r.getCentreY());
                    g.drawLine (r.getRight(), r.getCentreY(), joinX, r.getCentreY(), 1.4f);
                    g.drawLine (joinX, r.getCentreY(), joinX, cy, 1.4f);
                }
                arrow (g, joinX, cy, destX, cy);
            }

            for (auto& b : boxes)
                if (b.chainId == chainId)
                    drawBox (g, b, chain->getInsert (b.position));

            // Destination
            juce::String dest;
            if (isRackChain (chainId))
            {
                auto& state = proc->getParameters();
                juce::StringArray to;
                if (state.getRawParameterValue (params::slotId (chainId, "toMaster"))->load() > 0.5f)
                    to.add ("MASTER");
                for (int bus = 0; bus < RackEngine::numBuses; ++bus)
                    if (state.getRawParameterValue (params::slotId (chainId, params::sendName (bus)))->load() > params::minGainDb)
                        to.add ("BUS " + params::busName (bus));
                dest = "FADER > " + (to.isEmpty() ? juce::String ("(nowhere)") : to.joinIntoString (", "));
            }
            else
                dest = chainId == masterChainId ? "FADER > OUTPUT" : "RETURN > MASTER";

            g.setColour (RackLookAndFeel::panelText);
            g.drawText (dest, juce::Rectangle<float> (destX + 6.0f, cy - 10.0f, 154.0f, 20.0f), juce::Justification::centredLeft, true);
            g.setColour (juce::Colours::black.withAlpha (0.4f));
            g.drawHorizontalLine (y + rowHeight - 1, 8.0f, (float) getWidth() - 8.0f);
        }
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        dragIndex = -1;
        for (int i = 0; i < (int) boxes.size(); ++i)
            if (boxes[(size_t) i].rect.contains (e.position))
                dragIndex = i;
        dragMoved = false;
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (dragIndex < 0 || e.getDistanceFromDragStart() < 5)
            return;
        dragMoved = true;
        auto& b = boxes[(size_t) dragIndex];
        b.rect.setX (b.homeX + (float) e.getDistanceFromDragStartX());
        repaint();
    }

    void mouseUp (const juce::MouseEvent& e) override
    {
        if (dragIndex < 0)
            return;

        const auto box = boxes[(size_t) dragIndex];
        dragIndex = -1;

        if (! dragMoved)
        {
            owner.openInsertEditor (box.chainId, box.position);
            return;
        }

        // Find the box in this chain whose home slot is nearest the drop point.
        int targetPos = box.position;
        float best = 1.0e9f;
        for (auto& other : boxes)
        {
            if (other.chainId != box.chainId) continue;
            const float d = std::abs ((other.homeX + other.rect.getWidth() * 0.5f) - ((float) e.x));
            if (d < best) { best = d; targetPos = other.position; }
        }

        if (targetPos != box.position)
            owner.getProcessor().moveEffect (box.chainId, box.position, targetPos);
        else
        {
            layout();
            repaint();
        }
    }

private:
    struct Box { int chainId, position; juce::Rectangle<float> rect; float homeX; };

    void layout()
    {
        boxes.clear();
        auto* proc = &owner.getProcessor();

        for (int row = 0; row < chains.size(); ++row)
        {
            auto* chain = proc->getChain (chains[row]);
            if (chain == nullptr) continue;

            const float cy = 24.0f + (float) row * rowHeight + rowHeight * 0.5f;
            const bool parallel = chain->parallel.load();
            float x = 142.0f + 28.0f;
            int n = 0;

            for (int pos = 0; pos < EffectChain::numInserts; ++pos)
            {
                const auto& insert = chain->getInsert (pos);
                if (! insert.hasPlugin() && insert.missingPluginXml == nullptr)
                    continue;

                juce::Rectangle<float> r;
                if (parallel)
                {
                    r = { x + 14.0f, cy - 11.0f + (float) (n - 1) * 0.0f, boxWidth, 22.0f };
                    r.setY (24.0f + (float) row * rowHeight + 6.0f + (float) n * 24.0f);
                }
                else
                {
                    r = { x, cy - 14.0f, boxWidth, 28.0f };
                    x += boxWidth + 28.0f;
                }
                boxes.push_back ({ chains[row], pos, r, r.getX() });
                ++n;
            }
        }
    }

    static void arrow (juce::Graphics& g, float x1, float y1, float x2, float y2)
    {
        if (x2 - x1 < 4.0f) return;
        juce::Path p;
        p.addArrow ({ x1, y1, x2, y2 }, 1.4f, 7.0f, 6.0f);
        g.fillPath (p);
    }

    void drawBox (juce::Graphics& g, const Box& b, const InsertSlot& insert)
    {
        const bool bypassed = insert.bypassed.load();
        g.setColour (juce::Colour (0xff121315));
        g.fillRoundedRectangle (b.rect, 3.0f);
        g.setColour (bypassed ? juce::Colour (0xff555555) : juce::Colour (0xff59c8ff));
        g.drawRoundedRectangle (b.rect, 3.0f, 1.2f);
        g.setFont (RackLookAndFeel::lcdFont (10.5f));
        g.setColour (RackLookAndFeel::lcdText.withAlpha (bypassed ? 0.4f : 1.0f));
        const auto name = insert.getPlugin() != nullptr ? insert.getPlugin()->getName()
                                                        : insert.missingPluginXml->getStringAttribute ("name") + " ?";
        g.drawText (juce::String (b.position + 1) + " " + name, b.rect.reduced (5, 0), juce::Justification::centredLeft, true);
    }

    EffectsView& owner;
    juce::Array<int> chains;
    std::vector<Box> boxes;
    int dragIndex = -1;
    bool dragMoved = false;
    static constexpr int rowHeight = 64;
    static constexpr float boxWidth = 130.0f;
};

//==============================================================================
/** Where each rack's signal goes: master on/off, and send levels to buses A-D. */
class EffectsView::MatrixView : public juce::Component
{
public:
    explicit MatrixView (EffectsView& o) : owner (o) {}

    void rebuild (const juce::Array<int>& racks)
    {
        rows.clear();
        auto& state = owner.getProcessor().getParameters();

        for (auto slot : racks)
        {
            auto r = std::make_unique<Row>();
            r->slot = slot;
            r->master.setClickingTogglesState (true);
            r->master.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xff59ff7a));
            r->masterAtt = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (state, params::slotId (slot, "toMaster"), r->master);
            addAndMakeVisible (r->master);

            for (int b = 0; b < RackEngine::numBuses; ++b)
            {
                r->sends[(size_t) b].attach (state, params::slotId (slot, params::sendName (b)));
                addAndMakeVisible (r->sends[(size_t) b]);
            }
            rows.push_back (std::move (r));
        }

        setSize (juce::jmax (getParentWidth(), 700), 40 + (int) rows.size() * rowHeight + 34);
        resized();
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (RackLookAndFeel::railColour);
        g.setFont (juce::FontOptions (11.0f, juce::Font::bold));
        g.setColour (RackLookAndFeel::panelText.withAlpha (0.8f));

        const juce::StringArray headers { "RACK", "MASTER", "BUS A", "BUS B", "BUS C", "BUS D" };
        for (int c = 0; c < headers.size(); ++c)
            g.drawText (headers[c], columnX (c), 10, c == 0 ? nameWidth : cellWidth, 20, juce::Justification::centred);

        for (size_t i = 0; i < rows.size(); ++i)
        {
            const int y = 40 + (int) i * rowHeight;
            g.setColour (juce::Colours::white.withAlpha (i % 2 == 0 ? 0.03f : 0.0f));
            g.fillRect (8, y, getWidth() - 16, rowHeight);
            RackLookAndFeel::drawLcd (g, juce::Rectangle<float> ((float) columnX (0), (float) y + 10, (float) nameWidth, (float) rowHeight - 20),
                                      { owner.chainName (rows[i]->slot).toUpperCase() });
        }

        g.setColour (RackLookAndFeel::panelText.withAlpha (0.5f));
        g.setFont (juce::FontOptions (10.0f));
        g.drawText ("Send levels are post-fader. Each bus has its own inserts and return fader on the Mixer view.",
                    16, 40 + (int) rows.size() * rowHeight + 8, getWidth() - 32, 14, juce::Justification::centredLeft);
    }

    void resized() override
    {
        for (size_t i = 0; i < rows.size(); ++i)
        {
            const int y = 40 + (int) i * rowHeight;
            auto& r = *rows[i];
            r.master.setBounds (columnX (1) + (cellWidth - 70) / 2, y + (rowHeight - 24) / 2, 70, 24);
            for (int b = 0; b < RackEngine::numBuses; ++b)
                r.sends[(size_t) b].setBounds (juce::Rectangle<int> (columnX (2 + b), y, cellWidth, rowHeight).withSizeKeepingCentre (rowHeight - 8, rowHeight - 8));
        }
    }

private:
    struct Row
    {
        int slot = 0;
        juce::TextButton master { "On" };
        std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> masterAtt;
        std::array<RackKnob, RackEngine::numBuses> sends;
    };

    int columnX (int c) const   { return c == 0 ? 16 : 16 + nameWidth + 16 + (c - 1) * cellWidth; }

    EffectsView& owner;
    std::vector<std::unique_ptr<Row>> rows;
    static constexpr int rowHeight = 52, nameWidth = 200, cellWidth = 110;
};

//==============================================================================
EffectsView::EffectsView (PatchedProcessor& p) : processor (p)
{
    for (auto* b : { &mixerButton, &flowButton, &matrixButton })
    {
        b->setClickingTogglesState (true);
        b->setRadioGroupId (4711);
        addAndMakeVisible (b);
    }
    mixerButton.onClick  = [this] { setMode (Mode::mixer); };
    flowButton.onClick   = [this] { setMode (Mode::flow); };
    matrixButton.onClick = [this] { setMode (Mode::matrix); };

    mixerViewport.setViewedComponent (&mixerContent, false);
    mixerViewport.setScrollBarsShown (false, true);
    addAndMakeVisible (mixerViewport);

    flowView = std::make_unique<FlowView> (*this);
    flowViewport.setViewedComponent (flowView.get(), false);
    addChildComponent (flowViewport);

    matrixView = std::make_unique<MatrixView> (*this);
    matrixViewport.setViewedComponent (matrixView.get(), false);
    addChildComponent (matrixViewport);

    processor.addRackListener (this);
    mixerButton.setToggleState (true, juce::dontSendNotification);
    rebuild();
    startTimerHz (24);
}

EffectsView::~EffectsView()
{
    processor.removeRackListener (this);
}

juce::Array<int> EffectsView::allChainIds() const
{
    auto ids = processor.getRackOrder();
    for (int b = 0; b < RackEngine::numBuses; ++b)
        ids.add (busChainBase + b);
    ids.add (masterChainId);
    return ids;
}

juce::String EffectsView::chainName (int chainId) const
{
    if (isRackChain (chainId))
    {
        const int number = processor.getRackOrder().indexOf (chainId) + 1;
        const auto& slot = processor.getEngine().getSlot (chainId);
        return juce::String (number) + " " + (slot.hasPlugin() ? slot.getDisplayName() : juce::String ("Empty"));
    }
    if (chainId == masterChainId)
        return "Master";
    return "Bus " + params::busName (chainId - busChainBase);
}

juce::Colour EffectsView::chainColour (int chainId) const
{
    if (isRackChain (chainId))
    {
        const auto& slot = processor.getEngine().getSlot (chainId);
        return RackLookAndFeel::colourForName (slot.hasPlugin() ? slot.getDisplayName() : juce::String());
    }
    return chainId == masterChainId ? juce::Colour (0xff6d6f75) : juce::Colour (0xff4f5a66);
}

void EffectsView::rebuild()
{
    const auto ids = allChainIds();

    strips.clear();
    for (auto id : ids)
    {
        strips.push_back (std::make_unique<Strip> (*this, id));
        mixerContent.addAndMakeVisible (*strips.back());
    }

    flowView->rebuild (ids);
    matrixView->rebuild (processor.getRackOrder());
    resized();
}

void EffectsView::setMode (Mode m)
{
    mode = m;
    mixerViewport.setVisible (mode == Mode::mixer);
    flowViewport.setVisible (mode == Mode::flow);
    matrixViewport.setVisible (mode == Mode::matrix);
    if (mode == Mode::flow) flowView->rebuild (allChainIds());
}

void EffectsView::timerCallback()
{
    const auto now = juce::Time::getMillisecondCounterHiRes();
    const double seconds = lastMeterTime > 0.0 ? (now - lastMeterTime) * 0.001 : 1.0 / 24.0;
    lastMeterTime = now;
    if (mode == Mode::mixer)
        for (auto& s : strips)
            s->updateMeter (seconds);
}

void EffectsView::toggleBypass (int chainId, int position)
{
    auto* chain = processor.getChain (chainId);
    if (chain == nullptr)
        return;
    auto set = [this, chainId, position] (bool bypassed)
    {
        if (auto* c = processor.getChain (chainId))
            c->getInsert (position).bypassed = bypassed;
        for (auto& s : strips)
            s->refresh();
    };
    const bool now = ! chain->getInsert (position).bypassed.load();
    set (now);
    processor.beginUndoStep();
    processor.recordAction (now ? "Bypass effect" : "Turn effect back on", [set, now] { set (! now); }, [set, now] { set (now); });
}

void EffectsView::confirmClearStrip (int chainId)
{
    auto* chain = processor.getChain (chainId);
    if (chain == nullptr || ! chain->hasAnyEffect())
        return;

    int count = 0;
    for (int p = 0; p < EffectChain::numInserts; ++p)
        if (chain->getInsert (p).hasPlugin() || chain->getInsert (p).missingPluginXml != nullptr)
            ++count;

    auto clear = [safe = juce::Component::SafePointer<EffectsView> (this), chainId]
    {
        if (safe != nullptr)
            safe->processor.clearAllEffects (chainId);
    };

    auto& library = processor.getPresetLibrary();
    auto* top = getTopLevelComponent();
    if (! library.shouldConfirmDeletes() || top == nullptr)
    {
        clear();
        return;
    }
    ConfirmPanel::show (*top, "Clear " + chainName (chainId) + "?",
                        "Removes " + juce::String (count) + (count == 1 ? " effect" : " effects")
                            + " from this strip. Ctrl+Z brings them back.",
                        "Clear all effects", clear,
                        [&library] { library.setConfirmDeletes (false); });
}

void EffectsView::insertAboutToChange (InsertSlot* insert)
{
    if (auto* windows = PluginWindows::forComponent (*this))
        windows->close (insert->getPlugin());
}

void EffectsView::showInsertMenu (int chainId, int position, juce::Component& target)
{
    auto* chain = processor.getChain (chainId);
    if (chain == nullptr)
        return;

    auto& insert = chain->getInsert (position);
    const bool filled = insert.hasPlugin() || insert.missingPluginXml != nullptr;

    juce::Component::SafePointer<juce::Component> safeTarget (&target);
    auto openPicker = [this, chainId, position, safeTarget]
    {
        if (safeTarget == nullptr)
            return;
        PluginPicker::showPopup (processor.getHost(), PluginPicker::Kind::effects, *safeTarget,
                                 [this, safe = juce::Component::SafePointer<EffectsView> (this), chainId, position] (const juce::PluginDescription& d)
                                 {
                                     if (safe != nullptr)
                                         processor.loadEffect (chainId, position, d);
                                 });
    };

    // An empty slot goes straight to the searchable list.
    if (! filled)
    {
        openPicker();
        return;
    }

    juce::PopupMenu menu;
    menu.addItem (1000, "Replace with...");

    if (filled)
    {
        menu.addSeparator();
        menu.addItem (1, "Open editor", insert.hasPlugin());
        menu.addItem (2, "Bypass", true, insert.bypassed.load());
        menu.addItem (3, "Remove");
        menu.addItem (4, "Clear all effects on this strip");
    }

    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (target),
        [this, safe = juce::Component::SafePointer<EffectsView> (this), chainId, position, openPicker] (int result)
        {
            if (safe == nullptr || result <= 0)
                return;

            auto* c = processor.getChain (chainId);
            if (result == 1000)
                openPicker();
            else if (result == 1)
                openInsertEditor (chainId, position);
            else if (result == 2 && c != nullptr)
            {
                c->getInsert (position).bypassed = ! c->getInsert (position).bypassed.load();
                triggerAsyncUpdate();
            }
            else if (result == 3)
                processor.clearEffect (chainId, position);
            else if (result == 4)
                confirmClearStrip (chainId);
        });
}

void EffectsView::openInsertEditor (int chainId, int position)
{
    auto* chain = processor.getChain (chainId);
    if (chain == nullptr)
        return;

    auto* insert = &chain->getInsert (position);
    if (insert->getPlugin() == nullptr)
        return;

    if (auto* windows = PluginWindows::forComponent (*this))
        windows->show (*insert->getPlugin());
}

//==============================================================================
void EffectsView::beginStripDrag (juce::Component& strip, int slot, const juce::MouseEvent& e)
{
    draggedStrip = &strip;
    draggedSlot = slot;
    dragOffsetX = e.getMouseDownX() - strip.getX();
    stripDropIndex = -1;
}

void EffectsView::continueStripDrag (const juce::MouseEvent& e)
{
    if (draggedStrip == nullptr || e.getDistanceFromDragStart() < 5)
        return;

    const int racks = processor.getRackOrder().size();
    const int x = juce::jlimit (0, juce::jmax (0, (racks - 1) * Strip::width), e.x - dragOffsetX);
    stripDropIndex = juce::jlimit (0, racks - 1, (x + Strip::width / 2) / Strip::width);
    draggedStrip->toFront (false);
    draggedStrip->setTopLeftPosition (x, draggedStrip->getY());
    mixerViewport.autoScroll (e.x - mixerViewport.getViewPositionX(), e.y, 30, 12);
}

void EffectsView::endStripDrag (const juce::MouseEvent&)
{
    const int target = stripDropIndex;
    draggedStrip = nullptr;
    stripDropIndex = -1;

    if (target >= 0)
        processor.moveRack (draggedSlot, target);
    else
        resized();
}

//==============================================================================
void EffectsView::paint (juce::Graphics& g)
{
    g.fillAll (RackLookAndFeel::railColour);
}

void EffectsView::resized()
{
    auto r = getLocalBounds();
    auto top = r.removeFromTop (34).reduced (8, 5);
    for (auto* b : { &mixerButton, &flowButton, &matrixButton })
    {
        b->setBounds (top.removeFromLeft (140));
        top.removeFromLeft (6);
    }

    for (auto* vp : { &mixerViewport, &flowViewport, &matrixViewport })
        vp->setBounds (r);

    const int h = juce::jmax (470, mixerViewport.getMaximumVisibleHeight());
    int x = 0;
    for (auto& s : strips)
    {
        if (! isRackChain (s->getChainId()) && x > 0 && s.get() == strips[(size_t) processor.getRackOrder().size()].get())
            x += 16; // a gap between the racks and the buses
        s->setBounds (x, 0, Strip::width, h);
        x += Strip::width;
    }
    mixerContent.setSize (x, h);

    flowView->rebuild (allChainIds());
    matrixView->rebuild (processor.getRackOrder());
}

} // namespace patched

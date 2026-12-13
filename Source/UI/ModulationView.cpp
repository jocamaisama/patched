#include "ModulationView.h"
#include "Parameters.h"
#include "RackLookAndFeel.h"

namespace patched
{

juce::String describeParameter (PatchedProcessor& p, const juce::String& id)
{
    if (id.startsWith ("s") && id.containsChar ('_'))
    {
        const int slot = id.substring (1).getIntValue() - 1;
        const auto order = p.getRackOrder();
        const int number = order.indexOf (slot) + 1;
        const auto& s = p.getEngine().getSlot (slot);
        const auto name = s.hasPlugin() ? " (" + s.getDisplayName() + ")" : juce::String();

        auto what = id.fromFirstOccurrenceOf ("_", false, false);
        if (what.startsWith ("send")) what = "Send " + what.getLastCharacters (1);
        else what = what.substring (0, 1).toUpperCase() + what.substring (1);

        return "Rack " + juce::String (number > 0 ? number : slot + 1) + name + " " + what;
    }
    int chainId = 0, position = 0;
    if (p.findInsertForMixId (id, chainId, position))
    {
        juce::String where;
        if (chainId < RackEngine::numSlots)
        {
            const int number = p.getRackOrder().indexOf (chainId) + 1;
            where = "Rack " + juce::String (number > 0 ? number : chainId + 1);
        }
        else if (chainId == RackState::masterChainId)
            where = "Master";
        else
            where = "Bus " + params::busName (chainId - RackState::busChainBase);

        juce::String effect;
        if (auto* chain = p.getChain (chainId))
            if (auto* plugin = chain->getInsert (position).getPlugin())
                effect = " (" + plugin->getName() + ")";
        return where + " insert " + juce::String (position + 1) + effect + " Mix";
    }
    if (auto* param = p.getParameters().getParameter (id))
        return param->getName (64);
    return id;
}

//==============================================================================
/** The waveform display. Draw on it when the shape is Custom. */
class WaveDisplay : public juce::Component, private juce::Timer
{
public:
    WaveDisplay (PatchedProcessor& p, int l) : processor (p), lfo (l) { startTimerHz (30); }

    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().toFloat();
        RackLookAndFeel::drawLcd (g, r, {});
        r = r.reduced (6.0f, 8.0f);

        auto& mod = processor.getModulation();
        const auto shape = currentShape();

        g.setColour (RackLookAndFeel::lcdText.withAlpha (0.2f));
        g.drawHorizontalLine ((int) r.getCentreY(), r.getX(), r.getRight());

        juce::Path path;
        const int steps = 160;
        for (int i = 0; i <= steps; ++i)
        {
            const double ph = (double) i / steps;
            float v = mod.shapeValue (lfo, shape, ph);
            if (shape == ModulationEngine::Shape::sampleAndHold || shape == ModulationEngine::Shape::smoothRandom)
                v = (shape == ModulationEngine::Shape::sampleAndHold)
                        ? (std::sin ((float) (std::floor (ph * 8.0)) * 12.9898f) * 0.8f)
                        : std::sin ((float) ph * 9.0f) * 0.6f * std::cos ((float) ph * 3.1f);
            const auto pt = juce::Point<float> (r.getX() + (float) ph * r.getWidth(), r.getCentreY() - v * r.getHeight() * 0.5f);
            if (i == 0) path.startNewSubPath (pt); else path.lineTo (pt);
        }
        g.setColour (lfoColour (lfo));
        g.strokePath (path, juce::PathStrokeType (2.0f));

        if (shape == ModulationEngine::Shape::custom)
        {
            g.setColour (lfoColour (lfo).withAlpha (0.6f));
            for (int p = 0; p < ModulationEngine::customPoints; ++p)
            {
                const float x = r.getX() + (float) p / (float) ModulationEngine::customPoints * r.getWidth();
                const float y = r.getCentreY() - mod.getCustomPoint (lfo, p) * r.getHeight() * 0.5f;
                g.fillEllipse (juce::Rectangle<float> (4.0f, 4.0f).withCentre ({ x, y }));
            }
            g.setColour (RackLookAndFeel::lcdText.withAlpha (0.6f));
            g.setFont (juce::FontOptions (9.5f, juce::Font::bold));
            g.drawText ("DRAW HERE", r.removeFromTop (12.0f), juce::Justification::topRight);
        }

        // Where the LFO is now.
        const float ph = mod.getLfoPhase (lfo);
        const float v = mod.getLfoValue (lfo);
        g.setColour (juce::Colours::white);
        g.fillEllipse (juce::Rectangle<float> (7.0f, 7.0f).withCentre ({ r.getX() + ph * r.getWidth(), r.getCentreY() - v * r.getHeight() * 0.5f }));
    }

    void mouseDown (const juce::MouseEvent& e) override   { draw (e); }
    void mouseDrag (const juce::MouseEvent& e) override   { draw (e); }

private:
    ModulationEngine::Shape currentShape() const
    {
        return (ModulationEngine::Shape) (int) processor.getParameters().getRawParameterValue (params::lfoId (lfo, "shape"))->load();
    }

    void draw (const juce::MouseEvent& e)
    {
        if (currentShape() != ModulationEngine::Shape::custom)
            return;

        auto r = getLocalBounds().toFloat().reduced (6.0f, 8.0f);
        const int p = juce::jlimit (0, ModulationEngine::customPoints - 1,
                                    (int) ((e.position.x - r.getX()) / r.getWidth() * ModulationEngine::customPoints));
        const float v = juce::jlimit (-1.0f, 1.0f, (r.getCentreY() - e.position.y) / (r.getHeight() * 0.5f));

        // Fill the points between the last and this mouse position, so fast strokes leave no gaps.
        if (lastPoint >= 0 && e.mouseWasDraggedSinceMouseDown())
        {
            const int a = juce::jmin (lastPoint, p), b = juce::jmax (lastPoint, p);
            for (int i = a; i <= b; ++i)
            {
                const float t = b == a ? 1.0f : (float) (i - lastPoint) / (float) (p - lastPoint);
                processor.getModulation().setCustomPoint (lfo, i, lastValue + (v - lastValue) * t);
            }
        }
        else
            processor.getModulation().setCustomPoint (lfo, p, v);

        lastPoint = p;
        lastValue = v;
        repaint();
    }

    void timerCallback() override   { repaint(); }

    PatchedProcessor& processor;
    const int lfo;
    int lastPoint = -1;
    float lastValue = 0.0f;
};

//==============================================================================
/** The round handle you drag onto a knob. */
LfoDragHandle::LfoDragHandle (int l, bool c) : lfo (l), compact (c)
{
    setMouseCursor (juce::MouseCursor::DraggingHandCursor);
    setTooltip ("Drag LFO " + juce::String (l + 1) + " onto any knob or fader to modulate it");
}

void LfoDragHandle::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat().reduced (2.0f);
    auto dot = r.removeFromLeft (r.getHeight());
    g.setColour (lfoColour (lfo).withAlpha (0.3f));
    g.fillEllipse (dot.expanded (1.0f));
    g.setColour (lfoColour (lfo));
    g.fillEllipse (dot.reduced (3.0f));
    g.setColour (juce::Colours::black);
    g.drawEllipse (dot.reduced (3.0f), 1.0f);

    if (r.getWidth() < 30.0f)
        return;
    g.setColour (RackLookAndFeel::panelText);
    g.setFont (juce::FontOptions (10.5f, juce::Font::bold));
    g.drawText (compact ? "LFO " + juce::String (lfo + 1) : juce::String ("DRAG TO A KNOB"),
                r.withTrimmedLeft (4.0f), juce::Justification::centredLeft);
}

void LfoDragHandle::mouseDrag (const juce::MouseEvent&)
{
    if (auto* container = juce::DragAndDropContainer::findParentDragContainerFor (this))
        if (! container->isDragAndDropActive())
        {
            juce::Image img (juce::Image::ARGB, 22, 22, true);
            {
                juce::Graphics g (img);
                g.setColour (lfoColour (lfo));
                g.fillEllipse (2.0f, 2.0f, 18.0f, 18.0f);
            }
            container->startDragging ("lfo:" + juce::String (lfo), this, juce::ScaledImage (img));
        }
}


//==============================================================================
class ModulationView::LfoPanel : public juce::Component
{
public:
    LfoPanel (PatchedProcessor& p, int l) : processor (p), lfo (l), wave (p, l), handle (l)
    {
        auto& state = processor.getParameters();

        shape.addItemList (ModulationEngine::shapeNames(), 1);
        shapeAtt = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (state, params::lfoId (lfo, "shape"), shape);
        shape.onChange = [this] { wave.repaint(); };

        division.addItemList (ModulationEngine::divisionNames(), 1);
        divisionAtt = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (state, params::lfoId (lfo, "division"), division);

        for (auto* b : { &sync, &retrig })
        {
            b->setClickingTogglesState (true);
            addAndMakeVisible (b);
        }
        sync.setColour (juce::TextButton::buttonOnColourId, lfoColour (lfo));
        retrig.setColour (juce::TextButton::buttonOnColourId, lfoColour (lfo));
        sync.setTooltip ("Off: rate in Hz. On: locked to your DAW's tempo.");
        retrig.setTooltip ("Restart the LFO on each new note");
        syncAtt   = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (state, params::lfoId (lfo, "sync"), sync);
        retrigAtt = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (state, params::lfoId (lfo, "retrig"), retrig);
        sync.onStateChange = [this] { updateRateControls(); };

        rate.attach (state, params::lfoId (lfo, "rate"));
        phase.attach (state, params::lfoId (lfo, "phase"));
        rate.setColour (juce::Slider::thumbColourId, lfoColour (lfo));
        phase.setColour (juce::Slider::thumbColourId, lfoColour (lfo));

        for (juce::Component* c : { (juce::Component*) &wave, (juce::Component*) &handle, (juce::Component*) &shape,
                                    (juce::Component*) &division, (juce::Component*) &rate, (juce::Component*) &phase })
            addAndMakeVisible (c);

        updateRateControls();
    }

    void updateRateControls()
    {
        const bool synced = sync.getToggleState();
        sync.setButtonText (synced ? "Sync" : "Hz");
        rate.setVisible (! synced);
        division.setVisible (synced);
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        RackLookAndFeel::drawFaceplate (g, getLocalBounds().toFloat().reduced (3.0f, 0.0f), juce::Colour (0xff3e4046));

        g.setColour (lfoColour (lfo));
        g.setFont (juce::FontOptions (16.0f, juce::Font::bold));
        g.drawText ("LFO " + juce::String (lfo + 1), titleArea, juce::Justification::centredLeft);

        g.setColour (RackLookAndFeel::panelText.withAlpha (0.8f));
        g.setFont (juce::FontOptions (10.0f, juce::Font::bold));
        for (auto [c, text] : { std::pair<juce::Component*, const char*> { &shape, "SHAPE" }, { &sync, "RATE MODE" },
                                { &retrig, "ON NEW NOTES" } })
            g.drawText (text, c->getBounds().translated (0, -13).withHeight (12), juce::Justification::centredLeft);

        auto cap = [&] (juce::Component& c, const char* text)
        {
            if (c.isVisible())
                g.drawText (text, c.getBounds().withY (c.getBottom()).withHeight (12), juce::Justification::centred);
        };
        cap (rate, "RATE");
        cap (phase, "PHASE");
        if (division.isVisible())
            g.drawText ("NOTE LENGTH", division.getBounds().translated (0, -13).withHeight (12), juce::Justification::centredLeft);
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (30, 12);
        auto top = r.removeFromTop (24);
        titleArea = top.removeFromLeft (70);
        handle.setBounds (top.removeFromRight (juce::jmin (150, top.getWidth())));
        r.removeFromTop (8);
        wave.setBounds (r.removeFromTop (juce::jmax (70, r.getHeight() / 3)));
        r.removeFromTop (20);

        auto row1 = r.removeFromTop (24);
        shape.setBounds (row1.removeFromLeft (row1.getWidth() / 2 - 4));
        row1.removeFromLeft (8);
        sync.setBounds (row1);
        r.removeFromTop (20);

        auto row2 = r.removeFromTop (24);
        retrig.setBounds (row2.removeFromLeft (row2.getWidth() / 2 - 4));
        row2.removeFromLeft (8);
        division.setBounds (row2);
        r.removeFromTop (8);

        auto knobs = r.withTrimmedBottom (12);
        const int k = juce::jmin (64, knobs.getHeight());
        rate.setBounds (knobs.removeFromLeft (knobs.getWidth() / 2).withSizeKeepingCentre (k, k));
        phase.setBounds (knobs.withSizeKeepingCentre (k, k));
    }

private:
    PatchedProcessor& processor;
    const int lfo;
    WaveDisplay wave;
    LfoDragHandle handle;
    juce::ComboBox shape, division;
    juce::TextButton sync { "Hz" }, retrig { "Retrigger" };
    RackKnob rate, phase;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> shapeAtt, divisionAtt;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> syncAtt, retrigAtt;
    juce::Rectangle<int> titleArea;
};

//==============================================================================
class ModulationView::AssignmentRow : public juce::Component
{
public:
    AssignmentRow (PatchedProcessor& p, int idx, const ModulationEngine::AssignmentInfo& a)
        : processor (p), index (idx), info (a)
    {
        depth.setSliderStyle (juce::Slider::LinearHorizontal);
        depth.setTextBoxStyle (juce::Slider::TextBoxRight, false, 60, 18);
        depth.setRange (-100.0, 100.0, 1.0);
        depth.setValue (a.depth * 100.0, juce::dontSendNotification);
        depth.setTextValueSuffix ("%");
        depth.setDoubleClickReturnValue (true, 50.0);
        depth.setColour (juce::Slider::thumbColourId, lfoColour (a.lfo));
        depth.setColour (juce::Slider::trackColourId, lfoColour (a.lfo).withAlpha (0.5f));
        depth.onValueChange = [this] { processor.setModulationDepth (index, (float) depth.getValue() / 100.0f); };
        addAndMakeVisible (depth);

        remove.onClick = [this] { juce::MessageManager::callAsync ([&proc = processor, i = index] { proc.removeModulation (i); }); };
        addAndMakeVisible (remove);
    }

    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().reduced (4, 2);
        g.setColour (juce::Colours::black.withAlpha (0.35f));
        g.fillRoundedRectangle (r.toFloat(), 3.0f);
        r.reduce (8, 0);
        auto dot = r.removeFromLeft (14).withSizeKeepingCentre (10, 10).toFloat();
        g.setColour (lfoColour (info.lfo));
        g.fillEllipse (dot);
        g.setColour (RackLookAndFeel::panelText);
        g.setFont (juce::FontOptions (13.0f));
        g.drawText ("LFO " + juce::String (info.lfo + 1) + juce::String::fromUTF8 ("  \xe2\x86\x92  ") + describeParameter (processor, info.parameterId),
                    r.withTrimmedLeft (6).withWidth (r.getWidth() / 2), juce::Justification::centredLeft, true);
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (12, 6);
        remove.setBounds (r.removeFromRight (70));
        r.removeFromRight (8);
        depth.setBounds (r.removeFromRight (r.getWidth() / 2 - 20));
    }

private:
    PatchedProcessor& processor;
    const int index;
    ModulationEngine::AssignmentInfo info;
    juce::Slider depth;
    juce::TextButton remove { "Remove" };
};

//==============================================================================
ModulationView::ModulationView (PatchedProcessor& p) : processor (p)
{
    for (int l = 0; l < ModulationEngine::numLfos; ++l)
    {
        panels.push_back (std::make_unique<LfoPanel> (processor, l));
        addAndMakeVisible (*panels.back());
    }

    assignmentsViewport.setViewedComponent (&assignmentsContent, false);
    assignmentsViewport.setScrollBarsShown (true, false);
    addAndMakeVisible (assignmentsViewport);

    processor.addRackListener (this);
    rebuildAssignments();
}

ModulationView::~ModulationView()
{
    processor.removeRackListener (this);
}

void ModulationView::rebuildAssignments()
{
    rows.clear();
    for (auto& [index, a] : processor.getModulation().getAssignments())
    {
        rows.push_back (std::make_unique<AssignmentRow> (processor, index, a));
        assignmentsContent.addAndMakeVisible (*rows.back());
    }
    resized();
    repaint();
}

void ModulationView::paint (juce::Graphics& g)
{
    g.fillAll (RackLookAndFeel::railColour);
    g.setColour (RackLookAndFeel::panelText.withAlpha (0.85f));
    g.setFont (juce::FontOptions (12.0f, juce::Font::bold));
    g.drawText ("MODULATION ASSIGNMENTS", assignmentsHeader, juce::Justification::centredLeft);
    g.setFont (juce::FontOptions (11.0f));
    g.setColour (RackLookAndFeel::panelText.withAlpha (0.55f));
    g.drawText (rows.empty() ? "Nothing yet. Drag an LFO's coloured handle onto any knob or fader, on any page."
                             : "Depth: how far the LFO moves the knob, either way. Negative depth flips the LFO.",
                assignmentsHeader.withTrimmedLeft (220), juce::Justification::centredLeft);
}

void ModulationView::resized()
{
    auto r = getLocalBounds().reduced (6);
    auto top = r.removeFromTop (juce::jmax (300, r.getHeight() * 3 / 5));
    const int w = top.getWidth() / ModulationEngine::numLfos;
    for (auto& panel : panels)
        panel->setBounds (top.removeFromLeft (w));

    r.removeFromTop (6);
    assignmentsHeader = r.removeFromTop (22).reduced (10, 0);
    assignmentsViewport.setBounds (r);

    const int rowH = 36;
    const int cw = assignmentsViewport.getMaximumVisibleWidth();
    for (size_t i = 0; i < rows.size(); ++i)
        rows[i]->setBounds (0, (int) i * rowH, cw, rowH);
    assignmentsContent.setSize (cw, (int) rows.size() * rowH);
}

} // namespace patched

#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "PluginProcessor.h"

namespace patched
{

/** Colour of each LFO, shared by the Modulation page and the rings on knobs. */
inline juce::Colour lfoColour (int lfo)
{
    static const juce::Colour colours[] = { juce::Colour (0xffffa53a), juce::Colour (0xff3ad2ff),
                                            juce::Colour (0xffff5ad2), juce::Colour (0xffa6ff4a) };
    return colours[juce::jlimit (0, 3, lfo)];
}

/** A knob or fader bound to a parameter.

    - Movement follows the parameter's own curve (decibels for gain, log for times).
    - Shift-drag for fine control. Double-click returns to the default.
    - Drop an LFO on it to modulate it; a coloured ring then shows how far it moves.
*/
class RackKnob : public juce::Slider,
                 public juce::DragAndDropTarget,
                 private juce::Timer
{
public:
    explicit RackKnob (SliderStyle style = RotaryHorizontalVerticalDrag, TextEntryBoxPosition box = NoTextBox)
        : juce::Slider (style, box)
    {
        setPopupDisplayEnabled (true, true, nullptr);
        setColour (thumbColourId, juce::Colour (0xffffb347));
        setVelocityModeParameters (0.15, 1, 0.0, false); // used for fine fader moves
        setSliderSnapsToMousePosition (false);
    }

    void attach (juce::AudioProcessorValueTreeState& state, const juce::String& id)
    {
        parameterId = id;
        attachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (state, id, *this);

        if (auto* p = state.getParameter (id))
            setDoubleClickReturnValue (true, p->convertFrom0to1 (p->getDefaultValue()));

        processor = dynamic_cast<PatchedProcessor*> (&state.processor);
        target = processor != nullptr ? processor->getModulation().findTarget (id) : -1;
        if (target >= 0)
            startTimerHz (20);
    }

    /** For knobs that aren't host parameters (insert dry/wet): makes the knob an LFO
        drop target and shows its mod rings, without a parameter attachment. */
    void attachModTarget (PatchedProcessor& p, const juce::String& id)
    {
        if (id == parameterId && processor == &p)
            return;
        processor = &p;
        parameterId = id;
        target = id.isNotEmpty() ? p.getModulation().findTarget (id) : -1;
        rings.clear();
        if (target >= 0) startTimerHz (20);
        else             stopTimer();
        repaint();
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        const bool fine = e.mods.isShiftDown();
        if (isRotary())
            setMouseDragSensitivity (fine ? 1600 : 250);
        else
            setVelocityBasedMode (fine);
        juce::Slider::mouseDrag (e);
    }

    //==============================================================================
    bool isInterestedInDragSource (const SourceDetails& d) override
    {
        return target >= 0 && d.description.toString().startsWith ("lfo:");
    }

    void itemDragEnter (const SourceDetails&) override   { dropHover = true; repaint(); }
    void itemDragExit (const SourceDetails&) override    { dropHover = false; repaint(); }

    void itemDropped (const SourceDetails& d) override
    {
        dropHover = false;
        if (processor != nullptr)
            processor->assignLfo (d.description.toString().fromFirstOccurrenceOf ("lfo:", false, false).getIntValue(), parameterId);
        repaint();
    }

    //==============================================================================
    void paint (juce::Graphics& g) override
    {
        juce::Slider::paint (g);

        if (dropHover)
        {
            g.setColour (juce::Colours::white.withAlpha (0.25f));
            g.fillEllipse (getLocalBounds().toFloat().reduced (2.0f));
        }

        if (rings.empty())
            return;

        const float base = (float) valueToProportionOfLength (getValue());
        const float now = processor->getModulation().getEffectiveNormalised (target);

        if (isRotary())
        {
            const auto rp = getRotaryParameters();
            const auto bounds = getLocalBounds().toFloat().reduced (1.0f);
            const float radius = juce::jmin (bounds.getWidth(), bounds.getHeight()) * 0.5f - 1.0f;
            const auto centre = bounds.getCentre();
            const auto angle = [&] (float prop) { return rp.startAngleRadians + juce::jlimit (0.0f, 1.0f, prop) * (rp.endAngleRadians - rp.startAngleRadians); };

            float r = radius;
            for (auto& ring : rings)
            {
                const float half = std::abs (ring.depth);
                juce::Path arc;
                arc.addCentredArc (centre.x, centre.y, r, r, 0.0f, angle (base - half), angle (base + half), true);
                g.setColour (lfoColour (ring.lfo).withAlpha (0.85f));
                g.strokePath (arc, juce::PathStrokeType (2.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                r -= 3.0f;
            }

            g.setColour (juce::Colours::white);
            g.fillEllipse (juce::Rectangle<float> (4.0f, 4.0f).withCentre (centre.getPointOnCircumference (radius, angle (now))));
        }
        else
        {
            // Faders: a coloured band beside the track and a dot at the current value.
            const auto layout = getLookAndFeel().getSliderLayout (*this);
            auto track = layout.sliderBounds.toFloat();
            const auto yFor = [&] (float prop) { return track.getBottom() - juce::jlimit (0.0f, 1.0f, prop) * track.getHeight(); };
            float x = track.getX() + 2.0f;
            for (auto& ring : rings)
            {
                const float half = std::abs (ring.depth);
                g.setColour (lfoColour (ring.lfo).withAlpha (0.85f));
                g.fillRect (juce::Rectangle<float>::leftTopRightBottom (x, yFor (base + half), x + 3.0f, yFor (base - half)));
                x += 4.0f;
            }
            g.setColour (juce::Colours::white);
            g.fillEllipse (juce::Rectangle<float> (5.0f, 5.0f).withCentre ({ track.getX() + 3.0f, yFor (now) }));
        }
    }

    const juce::String& getParameterId() const noexcept   { return parameterId; }

private:
    void timerCallback() override
    {
        if (processor == nullptr)
            return;

        processor->getModulation().getRings (target, scratchRings);
        const bool changed = scratchRings.size() != rings.size();
        rings = scratchRings;
        if (! rings.empty() || changed)
            repaint();
    }

    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachment;
    PatchedProcessor* processor = nullptr;
    juce::String parameterId;
    int target = -1;
    bool dropHover = false;
    std::vector<ModulationEngine::RingInfo> rings, scratchRings;
};

} // namespace patched

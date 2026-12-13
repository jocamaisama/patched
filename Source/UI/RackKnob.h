#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

namespace patched
{

/** A knob or fader bound to a parameter.

    - Movement follows the parameter's own curve (decibels for gain, log for times).
    - Shift-drag for fine control.
    - Double-click returns to the parameter's default.
*/
class RackKnob : public juce::Slider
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

    void attach (juce::AudioProcessorValueTreeState& state, const juce::String& parameterId)
    {
        attachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (state, parameterId, *this);

        if (auto* p = state.getParameter (parameterId))
            setDoubleClickReturnValue (true, p->convertFrom0to1 (p->getDefaultValue()));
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

private:
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> attachment;
};

} // namespace patched

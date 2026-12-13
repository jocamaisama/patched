#pragma once

#include <juce_audio_utils/juce_audio_utils.h>

namespace patched
{

/** The vintage studio rack look: brushed metal, knurled knobs, lit buttons, LCDs.

    Everything is drawn with vectors so it stays sharp at any window size. Phase 6
    can swap parts of it for rendered textures without touching the components.
*/
class RackLookAndFeel : public juce::LookAndFeel_V4
{
public:
    RackLookAndFeel();

    // Shared palette
    static const juce::Colour railColour, panelText, lcdBackground, lcdText, ledOff;

    static void drawFaceplate (juce::Graphics&, juce::Rectangle<float> bounds, juce::Colour baseColour);
    static void drawScrew (juce::Graphics&, juce::Point<float> centre, float radius);
    static void drawLcd (juce::Graphics&, juce::Rectangle<float> bounds, const juce::StringArray& lines);
    static void drawLed (juce::Graphics&, juce::Rectangle<float> bounds, juce::Colour onColour, float brightness);
    static void drawRackRails (juce::Graphics&, juce::Rectangle<float> bounds);

    /** Fallback faceplate colour when a plugin's UI could not be captured: stable per name. */
    static juce::Colour colourForName (const juce::String& name);

    static juce::Font lcdFont (float height);

    //==============================================================================
    void drawRotarySlider (juce::Graphics&, int x, int y, int width, int height, float sliderPosProportional,
                           float rotaryStartAngle, float rotaryEndAngle, juce::Slider&) override;

    void drawLinearSlider (juce::Graphics&, int x, int y, int width, int height, float sliderPos,
                           float minSliderPos, float maxSliderPos, juce::Slider::SliderStyle, juce::Slider&) override;

    void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour& backgroundColour,
                               bool isMouseOverButton, bool isButtonDown) override;

    void drawButtonText (juce::Graphics&, juce::TextButton&, bool isMouseOverButton, bool isButtonDown) override;

    void drawTabButton (juce::TabBarButton&, juce::Graphics&, bool isMouseOver, bool isMouseDown) override;
    int getTabButtonBestWidth (juce::TabBarButton&, int tabDepth) override;
    void drawTabbedButtonBarBackground (juce::TabbedButtonBar&, juce::Graphics&) override;
};

} // namespace patched

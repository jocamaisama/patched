#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <tuple>

namespace patched
{

/** FL-style level meter: one solid bar coloured green to yellow to red, falling
    smoothly back to nothing when the sound stops, with a peak line that holds for
    a moment and a clip light at the top. Click it to show the loudest peak in dB
    (and reset the peak and clip); click again to hide the number. */
class LevelMeter : public juce::Component,
                   public juce::SettableTooltipClient
{
public:
    static constexpr float floorDb = -60.0f, topDb = 6.0f;

    LevelMeter()
    {
        setTooltip ("Click to show the loudest peak in dB and reset the clip light");
        setRepaintsOnMouseActivity (false);
    }

    /** Call regularly (e.g. 24 times a second) with the loudest peak since the last call. */
    void push (float peakGain, double secondsSinceLast)
    {
        const float db = juce::Decibels::gainToDecibels (peakGain, floorDb - 1.0f);
        const float dt = (float) juce::jlimit (0.0, 0.25, secondsSinceLast);
        const auto old = std::make_tuple (levelDb, holdDb, clipped, maxDb);

        levelDb = juce::jmax (db, levelDb - fallDbPerSecond * dt);
        if (db >= holdDb)
        {
            holdDb = db;
            holdLeft = holdSeconds;
        }
        else if ((holdLeft -= dt) <= 0.0f)
        {
            holdDb = juce::jmax (levelDb, holdDb - fallDbPerSecond * 0.6f * dt);
        }
        maxDb = juce::jmax (maxDb, db);
        clipped = clipped || peakGain >= 1.0f;

        if (old != std::make_tuple (levelDb, holdDb, clipped, maxDb))
            repaint();
    }

    void reset()
    {
        maxDb = floorDb - 1.0f;
        clipped = false;
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        auto r = getLocalBounds().toFloat();
        auto readout = showNumber ? r.removeFromBottom (14.0f) : juce::Rectangle<float>();
        auto clipLight = r.removeFromTop (5.0f);
        r.removeFromTop (1.0f);

        g.setColour (juce::Colour (0xff0c0d0f));
        g.fillRect (r);
        g.setColour (juce::Colours::black);
        g.drawRect (r, 1.0f);

        const auto inner = r.reduced (1.5f);
        const auto yFor = [&inner] (float db)
        {
            const float t = juce::jlimit (0.0f, 1.0f, (db - floorDb) / (topDb - floorDb));
            return inner.getBottom() - t * inner.getHeight();
        };

        // The bar's colour is fixed by height: green, then yellow near -6 dB, red above 0 dB.
        juce::ColourGradient gradient (juce::Colour (0xffff3b30), 0.0f, yFor (topDb), juce::Colour (0xff2fd158), 0.0f, yFor (floorDb), false);
        gradient.addColour (1.0 - (0.0 - floorDb) / (topDb - floorDb), juce::Colour (0xffff9f0a));
        gradient.addColour (1.0 - (-6.0 - floorDb) / (topDb - floorDb), juce::Colour (0xffffd60a));
        gradient.addColour (1.0 - (-18.0 - floorDb) / (topDb - floorDb), juce::Colour (0xff7ee05a));
        const float top = yFor (levelDb);
        if (top < inner.getBottom())
        {
            g.setGradientFill (gradient);
            g.fillRect (juce::Rectangle<float> (inner.getX(), top, inner.getWidth(), inner.getBottom() - top));
        }

        // Scale ticks at 0, -6, -12, -24, -48 dB.
        g.setColour (juce::Colours::black.withAlpha (0.45f));
        for (float db : { 0.0f, -6.0f, -12.0f, -24.0f, -48.0f })
            g.fillRect (juce::Rectangle<float> (inner.getX(), yFor (db), inner.getWidth() * 0.35f, 1.0f));

        if (holdDb > floorDb)
        {
            g.setColour (juce::Colours::white.withAlpha (0.9f));
            g.fillRect (juce::Rectangle<float> (inner.getX(), yFor (holdDb) - 1.0f, inner.getWidth(), 2.0f));
        }

        g.setColour (clipped ? juce::Colour (0xffff3b30) : juce::Colour (0xff3a1a18));
        g.fillRect (clipLight.reduced (1.0f, 0.0f));

        if (showNumber)
        {
            g.setColour (juce::Colour (0xff0c0d0f));
            g.fillRoundedRectangle (readout, 2.0f);
            g.setColour (maxDb >= 0.0f ? juce::Colour (0xffff6a5a) : juce::Colour (0xffd9e7d2));
            g.setFont (juce::FontOptions (9.0f, juce::Font::bold));
            const auto text = maxDb <= floorDb ? juce::String ("-inf") : juce::String (maxDb, 1);
            g.drawFittedText (text, readout.toNearestInt(), juce::Justification::centred, 1, 0.7f);
        }
    }

    void mouseDown (const juce::MouseEvent&) override
    {
        showNumber = ! showNumber;
        reset();
    }

    bool hitTest (int, int) override   { return true; }

private:
    static constexpr float fallDbPerSecond = 36.0f, holdSeconds = 1.2f;
    float levelDb = floorDb - 1.0f, holdDb = floorDb - 1.0f, maxDb = floorDb - 1.0f, holdLeft = 0.0f;
    bool clipped = false, showNumber = false;
};

} // namespace patched

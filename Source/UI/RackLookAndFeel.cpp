#include "RackLookAndFeel.h"

namespace patched
{

const juce::Colour RackLookAndFeel::railColour    { 0xff1b1c1f };
const juce::Colour RackLookAndFeel::panelText     { 0xffe8e4da };
const juce::Colour RackLookAndFeel::lcdBackground { 0xff0f1a12 };
const juce::Colour RackLookAndFeel::lcdText       { 0xff7dffa0 };
const juce::Colour RackLookAndFeel::ledOff        { 0xff2a2a2a };

RackLookAndFeel::RackLookAndFeel()
{
    setColour (juce::ResizableWindow::backgroundColourId, railColour);
    setColour (juce::TextButton::buttonColourId, juce::Colour (0xff3a3b40));
    setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xffffb347));
    setColour (juce::TextButton::textColourOffId, panelText);
    setColour (juce::TextButton::textColourOnId, juce::Colours::black);
    setColour (juce::Slider::textBoxTextColourId, panelText);
    setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
    setColour (juce::Label::textColourId, panelText);
    setColour (juce::ComboBox::backgroundColourId, lcdBackground);
    setColour (juce::ComboBox::textColourId, lcdText);
    setColour (juce::ComboBox::outlineColourId, juce::Colours::black);
    setColour (juce::PopupMenu::backgroundColourId, juce::Colour (0xff24252a));
    setColour (juce::PopupMenu::textColourId, panelText);
    setColour (juce::PopupMenu::highlightedBackgroundColourId, juce::Colour (0xffffb347));
    setColour (juce::ListBox::backgroundColourId, lcdBackground);
    setColour (juce::ListBox::textColourId, lcdText);
    setColour (juce::ScrollBar::thumbColourId, juce::Colour (0xff55575e));
    setColour (juce::MidiKeyboardComponent::shadowColourId, juce::Colours::black.withAlpha (0.4f));
}

juce::Font RackLookAndFeel::lcdFont (float height)
{
    return juce::Font (juce::FontOptions (juce::Font::getDefaultMonospacedFontName(), height, juce::Font::bold));
}

juce::Colour RackLookAndFeel::colourForName (const juce::String& name)
{
    if (name.isEmpty())
        return juce::Colour (0xff8a8d93); // plain brushed aluminium for empty slots

    const auto hash = (juce::uint32) name.hashCode();
    const float hue = (float) (hash % 360u) / 360.0f;
    return juce::Colour::fromHSV (hue, 0.35f, 0.55f, 1.0f);
}

void RackLookAndFeel::drawFaceplate (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour base)
{
    // Body with a soft top-to-bottom sheen.
    g.setGradientFill (juce::ColourGradient (base.brighter (0.25f), r.getX(), r.getY(),
                                             base.darker (0.35f), r.getX(), r.getBottom(), false));
    g.fillRoundedRectangle (r, 3.0f);

    // Brushed-metal grain: faint horizontal hairlines.
    juce::Random rng (1234);
    for (float y = r.getY() + 1.0f; y < r.getBottom() - 1.0f; y += 1.5f)
    {
        g.setColour (juce::Colours::white.withAlpha (0.015f + 0.03f * rng.nextFloat()));
        g.drawHorizontalLine ((int) y, r.getX() + 2.0f, r.getRight() - 2.0f);
    }

    // Bevel.
    g.setColour (juce::Colours::white.withAlpha (0.25f));
    g.drawLine (r.getX() + 2, r.getY() + 1, r.getRight() - 2, r.getY() + 1, 1.0f);
    g.setColour (juce::Colours::black.withAlpha (0.6f));
    g.drawRoundedRectangle (r, 3.0f, 1.2f);

    // Rack ears with screws.
    const float screwR = juce::jmin (6.0f, r.getHeight() * 0.06f);
    const float ear = screwR * 3.0f;
    for (auto x : { r.getX() + ear * 0.5f, r.getRight() - ear * 0.5f })
        for (auto y : { r.getY() + ear * 0.6f, r.getBottom() - ear * 0.6f })
            drawScrew (g, { x, y }, screwR);
}

void RackLookAndFeel::drawScrew (juce::Graphics& g, juce::Point<float> c, float radius)
{
    auto circle = juce::Rectangle<float> (radius * 2, radius * 2).withCentre (c);
    g.setGradientFill (juce::ColourGradient (juce::Colour (0xffd9d9d9), circle.getTopLeft(),
                                             juce::Colour (0xff5d5d5d), circle.getBottomRight(), false));
    g.fillEllipse (circle);
    g.setColour (juce::Colours::black.withAlpha (0.7f));
    g.drawEllipse (circle, 0.8f);

    // Phillips head, slightly rotated so the rack does not look machine-perfect.
    const float a = 0.35f + (float) ((int) (c.x * 7 + c.y * 3) % 10) * 0.08f;
    const float l = radius * 0.65f;
    g.setColour (juce::Colours::black.withAlpha (0.75f));
    for (auto angle : { a, a + juce::MathConstants<float>::halfPi })
        g.drawLine ({ c.translated (-l * std::cos (angle), -l * std::sin (angle)),
                      c.translated ( l * std::cos (angle),  l * std::sin (angle)) }, 1.4f);
}

void RackLookAndFeel::drawLcd (juce::Graphics& g, juce::Rectangle<float> r, const juce::StringArray& lines)
{
    g.setColour (juce::Colours::black);
    g.fillRoundedRectangle (r.expanded (2.0f), 3.0f);
    g.setColour (lcdBackground);
    g.fillRoundedRectangle (r, 2.0f);

    // Faint scanlines.
    g.setColour (juce::Colours::black.withAlpha (0.25f));
    for (float y = r.getY(); y < r.getBottom(); y += 2.0f)
        g.drawHorizontalLine ((int) y, r.getX(), r.getRight());

    auto text = r.reduced (6.0f, 3.0f);
    const float lineH = juce::jmin (16.0f, text.getHeight() / (float) juce::jmax (1, lines.size()));
    g.setFont (lcdFont (lineH * 0.85f));

    for (const auto& line : lines)
    {
        auto row = text.removeFromTop (lineH);
        g.setColour (lcdText.withAlpha (0.25f)); // glow
        g.drawText (line, row.translated (0.5f, 0.5f), juce::Justification::centredLeft, true);
        g.setColour (lcdText);
        g.drawText (line, row, juce::Justification::centredLeft, true);
    }
}

void RackLookAndFeel::drawLed (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour on, float brightness)
{
    brightness = juce::jlimit (0.0f, 1.0f, brightness);
    if (brightness > 0.05f)
    {
        g.setColour (on.withAlpha (0.35f * brightness));
        g.fillEllipse (r.expanded (r.getWidth() * 0.6f));
    }
    g.setColour (ledOff.interpolatedWith (on, brightness));
    g.fillEllipse (r);
    g.setColour (juce::Colours::white.withAlpha (0.35f));
    g.fillEllipse (r.reduced (r.getWidth() * 0.3f).translated (-r.getWidth() * 0.12f, -r.getHeight() * 0.12f));
}

void RackLookAndFeel::drawRackRails (juce::Graphics& g, juce::Rectangle<float> r)
{
    g.fillAll (railColour);
    const float railW = 18.0f;
    for (auto rail : { r.withWidth (railW), r.withLeft (r.getRight() - railW) })
    {
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xff3b3d42), rail.getX(), 0,
                                                 juce::Colour (0xff222327), rail.getRight(), 0, false));
        g.fillRect (rail);
        g.setColour (juce::Colours::black);
        for (float y = rail.getY() + 8; y < rail.getBottom(); y += 22.0f)
            g.fillRoundedRectangle (juce::Rectangle<float> (7, 10).withCentre ({ rail.getCentreX(), y }), 2.0f);
    }
}

//==============================================================================
void RackLookAndFeel::drawRotarySlider (juce::Graphics& g, int x, int y, int width, int height, float pos,
                                        float startAngle, float endAngle, juce::Slider& slider)
{
    const auto bounds = juce::Rectangle<int> (x, y, width, height).toFloat().reduced (4.0f);
    const float radius = juce::jmin (bounds.getWidth(), bounds.getHeight()) * 0.5f;
    const auto centre = bounds.getCentre();
    const float angle = startAngle + pos * (endAngle - startAngle);

    // Scale ticks.
    g.setColour (panelText.withAlpha (0.6f));
    for (int i = 0; i <= 10; ++i)
    {
        const float a = startAngle + (float) i / 10.0f * (endAngle - startAngle);
        const auto p1 = centre.getPointOnCircumference (radius * 0.98f, a);
        const auto p2 = centre.getPointOnCircumference (radius * (i % 5 == 0 ? 0.80f : 0.88f), a);
        g.drawLine ({ p1, p2 }, 1.0f);
    }

    // Knurled skirt.
    const float knobR = radius * 0.74f;
    auto knob = juce::Rectangle<float> (knobR * 2, knobR * 2).withCentre (centre);
    g.setColour (juce::Colours::black.withAlpha (0.5f));
    g.fillEllipse (knob.translated (1.5f, 2.5f));
    g.setColour (juce::Colour (0xff17181b));
    g.fillEllipse (knob);
    g.setColour (juce::Colour (0xff3a3c42));
    for (int i = 0; i < 36; ++i)
    {
        const float a = (float) i / 36.0f * juce::MathConstants<float>::twoPi;
        g.drawLine ({ centre.getPointOnCircumference (knobR * 0.86f, a), centre.getPointOnCircumference (knobR, a) }, 1.0f);
    }

    // Cap with a metallic gradient.
    auto cap = knob.reduced (knobR * 0.18f);
    g.setGradientFill (juce::ColourGradient (juce::Colour (0xff6b6e75), cap.getTopLeft(),
                                             juce::Colour (0xff202125), cap.getBottomRight(), false));
    g.fillEllipse (cap);

    // Pointer.
    const auto accent = slider.findColour (juce::Slider::thumbColourId);
    g.setColour (slider.isEnabled() ? accent : panelText.withAlpha (0.3f));
    g.drawLine ({ centre.getPointOnCircumference (knobR * 0.25f, angle),
                  centre.getPointOnCircumference (knobR * 0.92f, angle) }, 2.2f);
}

void RackLookAndFeel::drawLinearSlider (juce::Graphics& g, int x, int y, int width, int height, float sliderPos,
                                        float minPos, float maxPos, juce::Slider::SliderStyle style, juce::Slider& s)
{
    if (style != juce::Slider::LinearVertical)
    {
        LookAndFeel_V4::drawLinearSlider (g, x, y, width, height, sliderPos, minPos, maxPos, style, s);
        return;
    }

    const auto r = juce::Rectangle<int> (x, y, width, height).toFloat();
    auto slot = juce::Rectangle<float> (4.0f, r.getHeight()).withCentre (r.getCentre());
    g.setColour (juce::Colours::black);
    g.fillRoundedRectangle (slot, 2.0f);

    // Fader cap.
    auto capRect = juce::Rectangle<float> (juce::jmin (r.getWidth() - 4.0f, 34.0f), 18.0f).withCentre ({ r.getCentreX(), sliderPos });
    g.setGradientFill (juce::ColourGradient (juce::Colour (0xffcfd0d4), capRect.getTopLeft(),
                                             juce::Colour (0xff6c6e74), capRect.getBottomLeft(), false));
    g.fillRoundedRectangle (capRect, 2.0f);
    g.setColour (juce::Colours::black);
    g.drawHorizontalLine ((int) capRect.getCentreY(), capRect.getX() + 3, capRect.getRight() - 3);
}

void RackLookAndFeel::drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour& bg,
                                            bool over, bool down)
{
    auto r = b.getLocalBounds().toFloat().reduced (1.0f);
    const bool lit = b.getToggleState();
    const auto litColour = b.findColour (juce::TextButton::buttonOnColourId);

    if (lit)
    {
        g.setColour (litColour.withAlpha (0.35f));
        g.fillRoundedRectangle (r.expanded (1.0f), 4.0f); // glow
    }

    auto face = lit ? litColour : bg;
    if (down)       face = face.darker (0.3f);
    else if (over)  face = face.brighter (0.1f);

    g.setGradientFill (juce::ColourGradient (face.brighter (0.2f), r.getX(), r.getY(),
                                             face.darker (0.25f), r.getX(), r.getBottom(), false));
    g.fillRoundedRectangle (r, 3.0f);
    g.setColour (juce::Colours::black.withAlpha (0.8f));
    g.drawRoundedRectangle (r, 3.0f, 1.0f);
}

void RackLookAndFeel::drawButtonText (juce::Graphics& g, juce::TextButton& b, bool, bool)
{
    g.setFont (juce::FontOptions (juce::jmin (13.0f, (float) b.getHeight() * 0.55f), juce::Font::bold));
    g.setColour (b.findColour (b.getToggleState() ? juce::TextButton::textColourOnId : juce::TextButton::textColourOffId));
    g.drawFittedText (b.getButtonText().toUpperCase(), b.getLocalBounds().reduced (3, 1), juce::Justification::centred, 1);
}

void RackLookAndFeel::drawTabButton (juce::TabBarButton& button, juce::Graphics& g, bool over, bool)
{
    auto r = button.getLocalBounds().toFloat().reduced (2.0f, 4.0f);
    const bool active = button.isFrontTab();

    g.setColour (active ? juce::Colour (0xff4a4c52) : juce::Colour (0xff2c2d32).brighter (over ? 0.1f : 0.0f));
    g.fillRoundedRectangle (r, 3.0f);
    drawLed (g, juce::Rectangle<float> (7, 7).withCentre ({ r.getX() + 12, r.getCentreY() }),
             juce::Colour (0xffffb347), active ? 1.0f : 0.0f);

    g.setColour (panelText.withAlpha (active ? 1.0f : 0.6f));
    g.setFont (juce::FontOptions (13.0f, juce::Font::bold));
    g.drawText (button.getButtonText().toUpperCase(), r.withTrimmedLeft (20), juce::Justification::centred);
}

int RackLookAndFeel::getTabButtonBestWidth (juce::TabBarButton& button, int)
{
    juce::GlyphArrangement ga;
    ga.addLineOfText (juce::Font (juce::FontOptions (13.0f, juce::Font::bold)), button.getButtonText().toUpperCase(), 0.0f, 0.0f);
    return juce::roundToInt (ga.getBoundingBox (0, -1, true).getWidth()) + 44;
}

void RackLookAndFeel::drawTabbedButtonBarBackground (juce::TabbedButtonBar&, juce::Graphics& g)
{
    g.fillAll (juce::Colour (0xff1f2024));
}

} // namespace patched

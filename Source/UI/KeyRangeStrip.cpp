#include "KeyRangeStrip.h"
#include "Parameters.h"
#include "RackLookAndFeel.h"

namespace patched
{

namespace
{
    juce::RangedAudioParameter& param (PatchedProcessor& p, int slot, const char* name)
    {
        auto* rp = p.getParameters().getParameter (params::slotId (slot, name));
        jassert (rp != nullptr);
        return *rp;
    }

    constexpr int whiteIndexInOctave[12] = { 0, 0, 1, 1, 2, 3, 3, 4, 4, 5, 5, 6 };
    constexpr int totalWhiteKeys = 75; // MIDI 0..127
}

KeyRangeStrip::KeyRangeStrip (PatchedProcessor& p, int slot)
    : processor (p),
      lowAttachment  (param (p, slot, "keyLow"),  [this] (float v) { lowValue  = (int) v; repaint(); }),
      highAttachment (param (p, slot, "keyHigh"), [this] (float v) { highValue = (int) v; repaint(); })
{
    lowAttachment.sendInitialUpdate();
    highAttachment.sendInitialUpdate();
}

bool KeyRangeStrip::isBlack (int note) noexcept
{
    return juce::MidiMessage::isMidiNoteBlack (note);
}

juce::Range<float> KeyRangeStrip::keyXRange (int note, float width)
{
    const float whiteW = width / (float) totalWhiteKeys;
    const int white = (note / 12) * 7 + whiteIndexInOctave[note % 12];

    if (! isBlack (note))
        return { white * whiteW, (white + 1) * whiteW };

    const float centre = (float) (white + 1) * whiteW;
    return { centre - whiteW * 0.32f, centre + whiteW * 0.32f };
}

int KeyRangeStrip::noteAt (juce::Point<float> pos) const
{
    const float w = (float) getWidth();
    const float keysTop = (float) flagHeight;
    const float blackBottom = keysTop + ((float) getHeight() - keysTop) * 0.6f;
    const float x = juce::jlimit (0.0f, w - 0.01f, pos.x);

    if (pos.y < blackBottom)
        for (int n = 0; n < 128; ++n)
            if (isBlack (n) && keyXRange (n, w).contains (x))
                return n;

    for (int n = 0; n < 128; ++n)
        if (! isBlack (n) && keyXRange (n, w).contains (x))
            return n;

    return x < w * 0.5f ? 0 : 127;
}

float KeyRangeStrip::flagX (int note) const
{
    return keyXRange (note, (float) getWidth()).getStart();
}

void KeyRangeStrip::setRange (int newLow, int newHigh)
{
    newLow  = juce::jlimit (0, 127, newLow);
    newHigh = juce::jlimit (0, 127, newHigh);

    if (newLow != lowValue)   lowAttachment.setValueAsPartOfGesture ((float) newLow);
    if (newHigh != highValue) highAttachment.setValueAsPartOfGesture ((float) newHigh);
    lowValue = newLow;
    highValue = newHigh;
    repaint();
}

//==============================================================================
void KeyRangeStrip::paint (juce::Graphics& g)
{
    const float w = (float) getWidth();
    auto keys = getLocalBounds().toFloat().withTrimmedTop ((float) flagHeight);
    const float blackH = keys.getHeight() * 0.6f;

    g.setColour (juce::Colours::black);
    g.fillRoundedRectangle (keys.expanded (1.5f), 2.0f);

    const int lo = low(), hi = high();

    for (int pass = 0; pass < 2; ++pass)
    {
        for (int n = 0; n < 128; ++n)
        {
            if (isBlack (n) != (pass == 1))
                continue;

            const auto xr = keyXRange (n, w);
            auto r = juce::Rectangle<float> (xr.getStart(), keys.getY(), xr.getLength(), pass == 1 ? blackH : keys.getHeight());
            const bool inRange = n >= lo && n <= hi;

            juce::Colour c = pass == 1 ? juce::Colour (0xff1a1a1c) : juce::Colour (0xffe9e6df);
            if (inRange)
                c = c.interpolatedWith (accent, pass == 1 ? 0.35f : 0.25f);
            else
                c = c.darker (pass == 1 ? 0.2f : 0.55f);

            g.setColour (c);
            g.fillRect (pass == 1 ? r : r.reduced (0.5f, 0.0f));
        }
    }

    // Octave labels on the C keys.
    g.setFont (juce::FontOptions (8.5f, juce::Font::bold));
    for (int n = 0; n < 128; n += 12)
    {
        const auto xr = keyXRange (n, w);
        g.setColour (juce::Colours::black.withAlpha (0.55f));
        g.drawText ("C" + juce::String (n / 12 - 1), juce::Rectangle<float> (xr.getStart(), keys.getBottom() - 10, xr.getLength() * 2, 10),
                    juce::Justification::centredLeft, false);
    }

    // Flags: a small label with the note name and a pointer down to the key.
    auto drawFlag = [&] (int note, bool isLow)
    {
        const auto xr = keyXRange (note, w);
        const float x = isLow ? xr.getStart() : xr.getEnd();
        const auto text = juce::MidiMessage::getMidiNoteName (note, true, true, 4);
        const float tw = 34.0f;
        auto box = juce::Rectangle<float> (isLow ? x : x - tw, 0.0f, tw, (float) flagHeight - 3.0f);
        box = box.withX (juce::jlimit (0.0f, w - tw, box.getX()));

        g.setColour (accent.withAlpha (0.9f));
        g.fillRoundedRectangle (box, 2.0f);
        g.setColour (juce::Colours::black.withAlpha (0.6f));
        g.drawRoundedRectangle (box, 2.0f, 0.8f);

        juce::Path tri;
        tri.addTriangle (x - 3.5f, box.getBottom(), x + 3.5f, box.getBottom(), x, (float) flagHeight);
        g.setColour (accent);
        g.fillPath (tri);
        g.drawVerticalLine ((int) x, (float) flagHeight, keys.getBottom());

        g.setColour (juce::Colours::white);
        g.setFont (RackLookAndFeel::lcdFont (10.0f));
        g.drawText (text, box, juce::Justification::centred, false);
    };

    drawFlag (lo, true);
    drawFlag (hi, false);

    if (learning)
    {
        g.setColour (juce::Colours::black.withAlpha (0.55f));
        g.fillRect (keys);
        g.setColour (RackLookAndFeel::lcdText);
        g.setFont (RackLookAndFeel::lcdFont (12.0f));
        g.drawText (learnFirstNote < 0 ? "LEARN: PLAY THE LOWEST KEY" : "LEARN: NOW PLAY THE HIGHEST KEY",
                    keys, juce::Justification::centred, false);
    }
}

//==============================================================================
void KeyRangeStrip::mouseMove (const juce::MouseEvent& e)
{
    const float lx = flagX (low()), hx = keyXRange (high(), (float) getWidth()).getEnd();
    const bool nearFlag = std::abs (e.position.x - lx) < 8.0f || std::abs (e.position.x - hx) < 8.0f;
    setMouseCursor (nearFlag ? juce::MouseCursor::LeftRightResizeCursor
                             : (noteAt (e.position) >= low() && noteAt (e.position) <= high() ? juce::MouseCursor::DraggingHandCursor
                                                                                                 : juce::MouseCursor::PointingHandCursor));
}

void KeyRangeStrip::mouseDown (const juce::MouseEvent& e)
{
    cancelLearn();

    const int note = noteAt (e.position);
    const float lx = flagX (low()), hx = keyXRange (high(), (float) getWidth()).getEnd();

    dragStartNote = note;
    dragStartLow = low();
    dragStartHigh = high();
    lowValue = dragStartLow;
    highValue = dragStartHigh;

    lowAttachment.beginGesture();
    highAttachment.beginGesture();

    if (std::abs (e.position.x - lx) < 8.0f || e.position.y < flagHeight && e.position.x < (lx + hx) * 0.5f && std::abs (e.position.x - lx) < 36.0f)
        drag = Drag::low;
    else if (std::abs (e.position.x - hx) < 8.0f || e.position.y < flagHeight && std::abs (e.position.x - hx) < 36.0f)
        drag = Drag::high;
    else if (note >= dragStartLow && note <= dragStartHigh && e.mods.isShiftDown() == false && e.getNumberOfClicks() == 1
             && (dragStartHigh - dragStartLow) < 127)
        drag = Drag::both;
    else
    {
        // Click outside the range: move the nearest end to that key.
        drag = std::abs (note - dragStartLow) <= std::abs (note - dragStartHigh) ? Drag::low : Drag::high;
        mouseDrag (e);
    }
}

void KeyRangeStrip::mouseDrag (const juce::MouseEvent& e)
{
    const int note = noteAt (e.position);

    switch (drag)
    {
        case Drag::low:   setRange (juce::jmin (note, high()), high()); break;
        case Drag::high:  setRange (low(), juce::jmax (note, low())); break;
        case Drag::both:
        {
            const int delta = juce::jlimit (-dragStartLow, 127 - dragStartHigh, note - dragStartNote);
            setRange (dragStartLow + delta, dragStartHigh + delta);
            break;
        }
        case Drag::none:  break;
    }
}

void KeyRangeStrip::mouseUp (const juce::MouseEvent&)
{
    if (drag != Drag::none)
    {
        lowAttachment.endGesture();
        highAttachment.endGesture();
    }
    drag = Drag::none;
}

//==============================================================================
void KeyRangeStrip::startLearn()
{
    learning = true;
    learnFirstNote = -1;
    learnCounter = processor.getMidiActivity().noteOnCounter.load();
    startTimerHz (30);
    if (onLearnStateChanged) onLearnStateChanged (true);
    repaint();
}

void KeyRangeStrip::cancelLearn()
{
    if (! learning)
        return;
    learning = false;
    stopTimer();
    if (onLearnStateChanged) onLearnStateChanged (false);
    repaint();
}

void KeyRangeStrip::timerCallback()
{
    auto& activity = processor.getMidiActivity();
    const auto counter = activity.noteOnCounter.load (std::memory_order_acquire);

    if (counter == learnCounter)
        return;

    learnCounter = counter;
    const int note = activity.lastNoteOn.load (std::memory_order_relaxed);

    if (learnFirstNote < 0)
    {
        learnFirstNote = note;
        repaint();
        return;
    }

    lowAttachment.setValueAsCompleteGesture ((float) juce::jmin (learnFirstNote, note));
    highAttachment.setValueAsCompleteGesture ((float) juce::jmax (learnFirstNote, note));
    cancelLearn();
}

} // namespace patched

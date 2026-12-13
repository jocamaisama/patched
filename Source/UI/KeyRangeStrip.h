#pragma once

#include "PluginProcessor.h"

namespace patched
{

/** A full-width mini piano with two flags marking a rack's key range.

    Drag a flag to move one end, drag inside the range to move both, or click a
    key to move the nearest end there. Learn mode takes the next two notes played.
*/
class KeyRangeStrip : public juce::Component,
                      private juce::Timer
{
public:
    KeyRangeStrip (PatchedProcessor&, int slot);

    void setAccentColour (juce::Colour c)   { accent = c; repaint(); }

    void startLearn();
    void cancelLearn();
    bool isLearning() const noexcept   { return learning; }
    std::function<void (bool)> onLearnStateChanged;

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;

    static constexpr int flagHeight = 15;

    /** Geometry shared with tests and other keyboards: x range of a key across a given width. */
    static juce::Range<float> keyXRange (int note, float width);
    static bool isBlack (int note) noexcept;

private:
    void timerCallback() override;
    int noteAt (juce::Point<float>) const;
    float flagX (int note) const;
    int low() const noexcept    { return juce::jmin (lowValue, highValue); }
    int high() const noexcept   { return juce::jmax (lowValue, highValue); }
    void setRange (int newLow, int newHigh);

    enum class Drag { none, low, high, both };

    PatchedProcessor& processor;
    juce::ParameterAttachment lowAttachment, highAttachment;
    int lowValue = 0, highValue = 127;

    Drag drag = Drag::none;
    int dragStartNote = 0, dragStartLow = 0, dragStartHigh = 0;

    bool learning = false;
    juce::uint32 learnCounter = 0;
    int learnFirstNote = -1;
    juce::Colour accent { 0xffd9473b };
};

} // namespace patched

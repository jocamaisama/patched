#pragma once

#include "Sampler/SamplerInstrument.h"
#include "RackLookAndFeel.h"

namespace patched
{

/** Waveform with draggable loop points, crossfade zones and live play heads. */
class SampleWaveform : public juce::Component,
                       private juce::Timer
{
public:
    explicit SampleWaveform (SamplerInstrument&);

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;

    /** Draws a compact overview (used on the rack faceplate too). */
    static void drawOverview (juce::Graphics&, juce::Rectangle<float>, const std::vector<std::pair<float, float>>&,
                              juce::Colour wave, int loopStart, int loopEnd, int length, bool showLoop);

private:
    void timerCallback() override;
    float xForSample (int s) const;
    int sampleForX (float x) const;
    int handleNear (juce::Point<float>) const;   // 0 none, 1/2 loop start/end, 3/4 sample start/end

    SamplerInstrument& sampler;
    int dragging = 0;
    int lastChange = -1;
    std::array<float, 8> heads {};
    int numHeads = 0;
};

/** A keyboard for picking the root note: the root key is lit, click a key to set it. */
class RootKeyboard : public juce::Component,
                     public juce::SettableTooltipClient
{
public:
    explicit RootKeyboard (SamplerInstrument& s) : sampler (s) {}
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override   { hover = -1; repaint(); }

    static constexpr int lowest = 12, highest = 119;   // C0 to B8

private:
    int noteAt (juce::Point<float>) const;
    juce::Rectangle<float> keyBounds (int note) const;
    static bool isBlack (int note) noexcept   { const int n = note % 12; return n == 1 || n == 3 || n == 6 || n == 8 || n == 10; }

    SamplerInstrument& sampler;
    int hover = -1;
};

/** FL-style envelope view: drag the points to set delay, attack, hold, decay,
    sustain and release, and the small circles between them to bend the curves. */
class EnvelopeGraph : public juce::Component,
                      public juce::SettableTooltipClient,
                      private juce::Timer
{
public:
    explicit EnvelopeGraph (SamplerInstrument&);
    void paint (juce::Graphics&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override   { hover = none; repaint(); }

private:
    enum Handle { none = 0, delayEnd, attackEnd, holdEnd, decayEnd, releaseEnd, attackCurve, decayCurve, releaseCurve };

    struct Layout
    {
        juce::Rectangle<float> area;
        float scale = 1.0f;     // pixels per square-root second (short times stay visible next to long ones)
        float x[7] {};          // start, delay end, attack end, hold end, decay end, sustain end, release end
        float yFor (float level) const   { return area.getBottom() - level * area.getHeight(); }
    };

    void timerCallback() override;
    Layout makeLayout (float scale) const;
    float autoScale() const;
    juce::Point<float> handlePosition (const Layout&, Handle) const;
    Handle handleAt (juce::Point<float>) const;
    std::vector<juce::RangedAudioParameter*> paramsFor (Handle) const;
    juce::String describe (Handle) const;

    SamplerInstrument& sampler;
    Handle hover = none, dragging = none;
    Layout dragLayout;
    float dragStartTension = 0.0f;
    juce::Point<float> dragStart;
    std::array<float, 11> lastValues {};
};

/** The sampler rack's editor window, in three pages like FL's Sampler:
    Sample (waveform, start/end, loop, tuning, root key), Envelope, and Voices
    (poly/mono/porta, slide, max polyphony, cut groups). */
class SamplerEditor : public juce::AudioProcessorEditor,
                      public juce::FileDragAndDropTarget,
                      private juce::Timer
{
public:
    explicit SamplerEditor (SamplerInstrument&);
    ~SamplerEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

    bool isInterestedInFileDrag (const juce::StringArray&) override;
    void filesDropped (const juce::StringArray&, int, int) override;
    void fileDragEnter (const juce::StringArray&, int, int) override   { dropHover = true; repaint(); }
    void fileDragExit (const juce::StringArray&) override               { dropHover = false; repaint(); }

    void chooseSample();
    static bool isAudioFile (const juce::String& path);

    enum Page { samplePage = 0, envelopePage, voicesPage, numPages };
    void showPage (int);

private:
    void timerCallback() override;
    void loadFile (const juce::File&);
    void updateModeControls();

    /** Same feel as the rack knobs: direct drag, Shift for fine moves, double-click resets. */
    struct FeelSlider : public juce::Slider
    {
        FeelSlider() : juce::Slider (RotaryHorizontalVerticalDrag, TextBoxBelow)
        {
            setMouseDragSensitivity (200);
            setVelocityBasedMode (false);
            setScrollWheelEnabled (true);
        }
        void mouseDrag (const juce::MouseEvent& e) override
        {
            setMouseDragSensitivity (e.mods.isShiftDown() ? 1600 : 200);
            juce::Slider::mouseDrag (e);
        }
    };

    struct Knob
    {
        FeelSlider slider;
        std::unique_ptr<juce::SliderParameterAttachment> attachment;
        juce::String caption;
        int page = -1;   // -1: always shown (top bar)
    };

    /** A row of lit buttons for a choice parameter (Poly / Mono / Porta). */
    struct ChoiceButtons : public juce::Component
    {
        ChoiceButtons (juce::AudioParameterChoice&, juce::UndoManager*);
        void resized() override;
        juce::AudioParameterChoice& param;
        juce::OwnedArray<juce::TextButton> buttons;
        juce::ParameterAttachment attachment;
    };

    struct Toggle
    {
        juce::TextButton button;
        std::unique_ptr<juce::ButtonParameterAttachment> attachment;
        int page = 0;
    };

    Knob* addKnob (juce::RangedAudioParameter&, const juce::String& caption, int page);
    Toggle* addToggle (juce::AudioParameterBool&, const juce::String& text, int page, const juce::String& tip);
    std::vector<juce::Component*> pageComponents (int page);

    SamplerInstrument& sampler;
    RackLookAndFeel lookAndFeel;
    SampleWaveform waveform;
    RootKeyboard rootKeys;
    EnvelopeGraph envelopeGraph;
    juce::TextButton loadButton { "Load sample..." }, smartLoopButton { "Smart Loop" }, rootButton { "Detect root" };
    std::array<juce::TextButton, numPages> pageButtons;
    juce::ComboBox modeBox, glideModeBox;
    std::unique_ptr<juce::ComboBoxParameterAttachment> modeAttachment, glideModeAttachment;
    std::unique_ptr<ChoiceButtons> voiceModeButtons;
    std::vector<std::unique_ptr<Knob>> knobs;
    std::vector<std::unique_ptr<Toggle>> toggles;
    std::map<juce::String, Knob*> knobById;
    Toggle* legatoToggle = nullptr;
    Toggle* syncToggle = nullptr;
    bool lastSync = false;
    std::unique_ptr<juce::FileChooser> chooser;
    juce::String message;
    int page = samplePage;
    int lastChange = -1, lastRoot = -1;
    bool dropHover = false;
    juce::Rectangle<int> lcdArea, keysLabelArea;
    std::vector<std::pair<juce::Rectangle<int>, juce::String>> groups;
    std::vector<std::pair<juce::Rectangle<int>, juce::String>> captions;   // labels above boxes and button rows
};

} // namespace patched

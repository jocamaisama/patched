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

/** The sampler rack's editor window: sample, loop, envelope, pitch. */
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
    };

    SamplerInstrument& sampler;
    RackLookAndFeel lookAndFeel;
    SampleWaveform waveform;
    juce::TextButton loadButton { "Load sample..." }, smartLoopButton { "Smart Loop" }, rootButton { "Detect root" };
    juce::ComboBox modeBox;
    std::unique_ptr<juce::ComboBoxParameterAttachment> modeAttachment;
    std::vector<std::unique_ptr<Knob>> knobs;
    Knob* crossfadeKnob = nullptr;
    Knob* bendKnob = nullptr;
    Knob* fadeInKnob = nullptr;
    Knob* fadeOutKnob = nullptr;
    std::unique_ptr<juce::FileChooser> chooser;
    juce::String message;
    int lastChange = -1;
    bool dropHover = false;
    juce::Rectangle<int> lcdArea, envArea, pitchArea, loopArea, outArea;
};

} // namespace patched

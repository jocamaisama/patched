#include "SamplerEditor.h"

namespace patched
{

// Lets the engine-side sampler open this editor without depending on the UI code.
static const bool samplerEditorRegistered = []
{
    SamplerInstrument::editorFactory = [] (SamplerInstrument& s) -> juce::AudioProcessorEditor* { return new SamplerEditor (s); };
    return true;
}();

namespace
{
    const juce::Colour waveColour (0xff6fe0c8), loopColour (0xffffc23d), xfadeColour (0xffff7a3d);
}

//==============================================================================
SampleWaveform::SampleWaveform (SamplerInstrument& s) : sampler (s)
{
    startTimerHz (30);
}

void SampleWaveform::drawOverview (juce::Graphics& g, juce::Rectangle<float> r, const std::vector<std::pair<float, float>>& peaks,
                                   juce::Colour wave, int loopStart, int loopEnd, int length, bool showLoop)
{
    if (peaks.empty() || length <= 0)
        return;

    if (showLoop && loopEnd > loopStart)
    {
        const float x1 = r.getX() + r.getWidth() * (float) loopStart / (float) length;
        const float x2 = r.getX() + r.getWidth() * (float) loopEnd / (float) length;
        g.setColour (loopColour.withAlpha (0.12f));
        g.fillRect (juce::Rectangle<float> (x1, r.getY(), x2 - x1, r.getHeight()));
    }

    const float mid = r.getCentreY(), half = r.getHeight() * 0.48f;
    const int columns = juce::jmax (1, (int) r.getWidth());
    g.setColour (wave);
    for (int x = 0; x < columns; ++x)
    {
        const size_t from = (size_t) ((double) x / columns * peaks.size());
        const size_t to = juce::jmax (from + 1, (size_t) ((double) (x + 1) / columns * peaks.size()));
        float lo = 0.0f, hi = 0.0f;
        for (size_t i = from; i < juce::jmin (to, peaks.size()); ++i)
        {
            lo = juce::jmin (lo, peaks[i].first);
            hi = juce::jmax (hi, peaks[i].second);
        }
        g.drawVerticalLine ((int) r.getX() + x, mid - hi * half, mid - lo * half + 1.0f);
    }
}

float SampleWaveform::xForSample (int s) const
{
    const int len = juce::jmax (1, sampler.getSampleLength());
    return (float) getWidth() * (float) s / (float) len;
}

int SampleWaveform::sampleForX (float x) const
{
    return juce::roundToInt (juce::jlimit (0.0f, 1.0f, x / (float) juce::jmax (1, getWidth())) * (float) sampler.getSampleLength());
}

int SampleWaveform::handleNear (float x) const
{
    if (sampler.mode->getIndex() != (int) SamplerInstrument::Mode::loop || ! sampler.hasSample())
        return 0;
    const float ds = std::abs (x - xForSample (sampler.getLoopStart()));
    const float de = std::abs (x - xForSample (sampler.getLoopEnd()));
    if (juce::jmin (ds, de) > 8.0f)
        return 0;
    return ds <= de ? 1 : 2;
}

void SampleWaveform::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat();
    g.setColour (juce::Colour (0xff0d1412));
    g.fillRoundedRectangle (r, 4.0f);
    g.setColour (juce::Colours::black);
    g.drawRoundedRectangle (r.reduced (0.5f), 4.0f, 1.0f);

    if (! sampler.hasSample())
    {
        g.setColour (waveColour.withAlpha (0.6f));
        g.setFont (juce::FontOptions (15.0f));
        g.drawText (sampler.getAnalysisText().isNotEmpty() ? sampler.getAnalysisText()
                                                           : juce::String ("Drop an audio file here, or press Load sample"),
                    r, juce::Justification::centred);
        return;
    }

    const bool looping = sampler.mode->getIndex() == (int) SamplerInstrument::Mode::loop;
    const int len = sampler.getSampleLength();
    const int ls = sampler.getLoopStart(), le = sampler.getLoopEnd();

    g.setColour (juce::Colours::white.withAlpha (0.06f));
    g.drawHorizontalLine ((int) r.getCentreY(), r.getX(), r.getRight());

    drawOverview (g, r.reduced (0.0f, 4.0f), sampler.getOverview(), waveColour, ls, le, len, looping);

    if (looping)
    {
        // Crossfade zones: the end of the loop fades into the audio just before its start.
        const double xfSamples = juce::jmin ((double) sampler.crossfadeMs->get() * 0.001 * sampler.getSampleRateOfSample(),
                                             (double) ls, (le - ls) * 0.5);
        const float xfw = (float) (xfSamples / juce::jmax (1, len)) * r.getWidth();
        if (xfw > 0.5f)
        {
            const float xe = xForSample (le), xs = xForSample (ls);
            g.setGradientFill (juce::ColourGradient (xfadeColour.withAlpha (0.0f), xe - xfw, 0.0f,
                                                     xfadeColour.withAlpha (0.35f), xe, 0.0f, false));
            g.fillRect (juce::Rectangle<float> (xe - xfw, r.getY(), xfw, r.getHeight()));
            g.setGradientFill (juce::ColourGradient (xfadeColour.withAlpha (0.0f), xs - xfw, 0.0f,
                                                     xfadeColour.withAlpha (0.35f), xs, 0.0f, false));
            g.fillRect (juce::Rectangle<float> (xs - xfw, r.getY(), xfw, r.getHeight()));
        }

        for (auto [pos, label] : { std::pair<int, const char*> { ls, "S" }, { le, "E" } })
        {
            const float x = xForSample (pos);
            g.setColour (loopColour);
            g.drawLine (x, r.getY(), x, r.getBottom(), 1.5f);
            auto flag = juce::Rectangle<float> (label[0] == 'S' ? x : x - 16.0f, r.getY(), 16.0f, 14.0f);
            g.fillRect (flag);
            g.setColour (juce::Colours::black);
            g.setFont (juce::FontOptions (11.0f, juce::Font::bold));
            g.drawText (label, flag, juce::Justification::centred);
        }

        g.setColour (loopColour.withAlpha (0.8f));
        g.setFont (juce::FontOptions (11.0f));
        const double seconds = (le - ls) / juce::jmax (1.0, sampler.getSampleRateOfSample());
        g.drawText ("LOOP " + juce::String (seconds, 3) + " s", r.reduced (6.0f, 4.0f), juce::Justification::bottomRight);
    }

    g.setColour (juce::Colours::white.withAlpha (0.85f));
    for (int i = 0; i < numHeads; ++i)
    {
        const float x = r.getWidth() * heads[(size_t) i];
        g.drawVerticalLine ((int) x, r.getY(), r.getBottom());
    }
}

void SampleWaveform::timerCallback()
{
    std::array<float, 8> now {};
    const int n = sampler.getPlayPositions (now.data(), (int) now.size());
    const bool changed = sampler.getChangeCount() != lastChange;
    if (changed || n != numHeads || (n > 0 && now != heads))
    {
        lastChange = sampler.getChangeCount();
        heads = now;
        numHeads = n;
        repaint();
    }
}

void SampleWaveform::mouseMove (const juce::MouseEvent& e)
{
    setMouseCursor (handleNear ((float) e.x) != 0 ? juce::MouseCursor::LeftRightResizeCursor : juce::MouseCursor::NormalCursor);
}

void SampleWaveform::mouseDown (const juce::MouseEvent& e)
{
    dragging = handleNear ((float) e.x);
}

void SampleWaveform::mouseDrag (const juce::MouseEvent& e)
{
    if (dragging == 0)
        return;
    const int s = sampleForX ((float) e.x);
    if (dragging == 1) sampler.setLoop (s, sampler.getLoopEnd());
    else               sampler.setLoop (sampler.getLoopStart(), s);
    repaint();
}

void SampleWaveform::mouseUp (const juce::MouseEvent&)
{
    dragging = 0;
}

//==============================================================================
SamplerEditor::SamplerEditor (SamplerInstrument& s)
    : juce::AudioProcessorEditor (s), sampler (s), waveform (s)
{
    setLookAndFeel (&lookAndFeel);

    addAndMakeVisible (waveform);
    for (auto* b : { &loadButton, &smartLoopButton, &rootButton })
        addAndMakeVisible (b);
    loadButton.onClick = [this] { chooseSample(); };
    smartLoopButton.setTooltip ("Find a seamless loop in the sustained part of the sample");
    smartLoopButton.onClick = [this]
    {
        if (sampler.smartLoop())
        {
            *sampler.mode = (int) SamplerInstrument::Mode::loop;
            message = "Smart Loop: found a loop. Drag S and E to adjust; Crossfade smooths the join.";
        }
        else
        {
            message = "Smart Loop: no steady part long enough to loop in this sample.";
        }
        repaint (lcdArea);
    };
    rootButton.onClick = [this] { sampler.detectRoot(); message.clear(); repaint (lcdArea); };

    modeBox.addItemList (sampler.mode->choices, 1);
    modeAttachment = std::make_unique<juce::ComboBoxParameterAttachment> (*sampler.mode, modeBox);
    addAndMakeVisible (modeBox);

    auto addKnob = [this] (juce::RangedAudioParameter& p, const juce::String& caption)
    {
        auto k = std::make_unique<Knob>();
        k->caption = caption;
        k->slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 70, 16);
        k->slider.setDoubleClickReturnValue (true, p.convertFrom0to1 (p.getDefaultValue()));
        k->attachment = std::make_unique<juce::SliderParameterAttachment> (p, k->slider);
        // Show the parameter's own text ("C4", "250 ms", "-6.0 dB") rather than raw numbers.
        k->slider.textFromValueFunction = [&p] (double v)
        {
            auto text = p.getText (p.convertTo0to1 ((float) v), 12);
            return p.getLabel().isNotEmpty() ? text + " " + p.getLabel() : text;
        };
        k->slider.valueFromTextFunction = [&p] (const juce::String& t)
        {
            return (double) p.convertFrom0to1 (p.getValueForText (t.upToFirstOccurrenceOf (" ", false, false)));
        };
        k->slider.updateText();
        addAndMakeVisible (k->slider);
        knobs.push_back (std::move (k));
        return knobs.back().get();
    };

    addKnob (*sampler.attack, "ATTACK");
    addKnob (*sampler.hold, "HOLD");
    addKnob (*sampler.decay, "DECAY");
    addKnob (*sampler.sustain, "SUSTAIN");
    addKnob (*sampler.release, "RELEASE");
    addKnob (*sampler.rootNote, "ROOT");
    addKnob (*sampler.transpose, "SEMI");
    addKnob (*sampler.fineTune, "FINE");
    bendKnob = addKnob (*sampler.bendRange, "BEND");
    crossfadeKnob = addKnob (*sampler.crossfadeMs, "CROSSFADE");
    addKnob (*sampler.velocityAmount, "VELOCITY");
    addKnob (*sampler.level, "LEVEL");

    setResizable (true, true);
    setResizeLimits (760, 440, 1800, 1000);
    setSize (900, 480);
    startTimerHz (10);
}

SamplerEditor::~SamplerEditor()
{
    setLookAndFeel (nullptr);
}

bool SamplerEditor::isAudioFile (const juce::String& path)
{
    return juce::File (path).hasFileExtension ("wav;aif;aiff;flac;ogg;mp3");
}

bool SamplerEditor::isInterestedInFileDrag (const juce::StringArray& files)
{
    return files.size() > 0 && isAudioFile (files[0]);
}

void SamplerEditor::filesDropped (const juce::StringArray& files, int, int)
{
    dropHover = false;
    if (files.size() > 0)
        loadFile (juce::File (files[0]));
}

void SamplerEditor::chooseSample()
{
    chooser = std::make_unique<juce::FileChooser> ("Load a sample", sampler.getSampleFile().getParentDirectory(),
                                                   "*.wav;*.aif;*.aiff;*.flac;*.ogg;*.mp3");
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
        [safe = juce::Component::SafePointer<SamplerEditor> (this)] (const juce::FileChooser& fc)
        {
            if (safe != nullptr && fc.getResult().existsAsFile())
                safe->loadFile (fc.getResult());
        });
}

void SamplerEditor::loadFile (const juce::File& f)
{
    juce::String error;
    message = sampler.loadSample (f, error) ? juce::String() : error;
    if (auto* w = findParentComponentOfClass<juce::DocumentWindow>())
        w->setName (sampler.getName());
    repaint();
}

void SamplerEditor::timerCallback()
{
    if (sampler.getChangeCount() != lastChange)
    {
        lastChange = sampler.getChangeCount();
        repaint (lcdArea);
    }
    updateModeControls();
}

void SamplerEditor::updateModeControls()
{
    const bool looping = sampler.mode->getIndex() == (int) SamplerInstrument::Mode::loop;
    if (crossfadeKnob != nullptr && crossfadeKnob->slider.isEnabled() != looping)
    {
        crossfadeKnob->slider.setEnabled (looping);
        crossfadeKnob->slider.setAlpha (looping ? 1.0f : 0.4f);
        repaint();
    }
    smartLoopButton.setEnabled (sampler.hasSample());
    rootButton.setEnabled (sampler.hasSample());
}

void SamplerEditor::paint (juce::Graphics& g)
{
    g.fillAll (RackLookAndFeel::railColour);
    RackLookAndFeel::drawFaceplate (g, getLocalBounds().toFloat().reduced (4.0f), juce::Colour (0xff2f4a46));

    juce::StringArray lines;
    lines.add (sampler.hasSample() ? sampler.getSampleName()
                                   : juce::String ("NO SAMPLE"));
    lines.add (message.isNotEmpty() ? message : sampler.getAnalysisText());
    RackLookAndFeel::drawLcd (g, lcdArea.toFloat(), lines);

    g.setColour (RackLookAndFeel::panelText.withAlpha (0.8f));
    g.setFont (juce::FontOptions (11.0f, juce::Font::bold));
    for (auto [area, title] : { std::pair<juce::Rectangle<int>, const char*> { envArea, "AMP ENVELOPE" }, { pitchArea, "PITCH" },
                                { loopArea, "LOOP" }, { outArea, "OUTPUT" } })
    {
        g.setColour (juce::Colours::black.withAlpha (0.25f));
        g.fillRoundedRectangle (area.toFloat(), 4.0f);
        g.setColour (RackLookAndFeel::panelText.withAlpha (0.8f));
        g.drawText (title, area.withHeight (18).reduced (8, 0), juce::Justification::centredLeft);
    }

    g.setFont (juce::FontOptions (10.0f, juce::Font::bold));
    for (auto& k : knobs)
        g.drawText (k->caption, k->slider.getBounds().withY (k->slider.getY() - 13).withHeight (12), juce::Justification::centred);
    g.drawText ("PLAY MODE", modeBox.getBounds().translated (0, -14).withHeight (12), juce::Justification::centredLeft);

    if (dropHover)
    {
        g.setColour (juce::Colour (0xff6fe0c8).withAlpha (0.25f));
        g.fillRect (getLocalBounds());
        g.setColour (juce::Colours::white);
        g.setFont (juce::FontOptions (22.0f, juce::Font::bold));
        g.drawText ("Drop to load", getLocalBounds(), juce::Justification::centred);
    }
}

void SamplerEditor::resized()
{
    auto r = getLocalBounds().reduced (22, 18);

    auto top = r.removeFromTop (46);
    auto buttons = top.removeFromRight (360);
    lcdArea = top.withTrimmedRight (10);
    buttons = buttons.withSizeKeepingCentre (buttons.getWidth(), 30);
    loadButton.setBounds (buttons.removeFromLeft (130));
    buttons.removeFromLeft (6);
    smartLoopButton.setBounds (buttons.removeFromLeft (110));
    buttons.removeFromLeft (6);
    rootButton.setBounds (buttons);

    r.removeFromTop (10);
    auto controls = r.removeFromBottom (150);
    r.removeFromBottom (10);
    waveform.setBounds (r);

    // Four groups: envelope (5 knobs), pitch (3), loop (mode + crossfade), output (velocity, level).
    const int unit = controls.getWidth() / 14;
    envArea   = controls.removeFromLeft (unit * 5).reduced (3, 0);
    pitchArea = controls.removeFromLeft (unit * 4).reduced (3, 0);
    loopArea  = controls.removeFromLeft (unit * 3).reduced (3, 0);
    outArea   = controls.reduced (3, 0);

    auto place = [] (juce::Rectangle<int> area, std::vector<Knob*> ks)
    {
        auto inner = area.withTrimmedTop (34).reduced (4, 6);
        const int w = inner.getWidth() / juce::jmax (1, (int) ks.size());
        for (auto* k : ks)
            k->slider.setBounds (inner.removeFromLeft (w).reduced (2, 0));
    };
    place (envArea,   { knobs[0].get(), knobs[1].get(), knobs[2].get(), knobs[3].get(), knobs[4].get() });
    place (pitchArea, { knobs[5].get(), knobs[6].get(), knobs[7].get(), bendKnob });
    {
        auto inner = loopArea.withTrimmedTop (34).reduced (8, 6);
        auto left = inner.removeFromLeft (inner.getWidth() / 2);
        modeBox.setBounds (left.withSizeKeepingCentre (left.getWidth() - 6, 28).translated (0, 4));
        crossfadeKnob->slider.setBounds (inner.reduced (2, 0));
    }
    place (outArea,   { knobs[10].get(), knobs[11].get() });
}

} // namespace patched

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

int SampleWaveform::handleNear (juce::Point<float> p) const
{
    if (! sampler.hasSample())
        return 0;

    // Start/end flags sit at the bottom, loop flags at the top: pick by height first.
    const bool lower = p.y > (float) getHeight() * 0.5f;
    const bool looping = sampler.mode->getIndex() == (int) SamplerInstrument::Mode::loop;

    struct Candidate { int id; int pos; };
    std::vector<Candidate> candidates { { 3, sampler.getTrimStart() }, { 4, sampler.getTrimEnd() } };
    if (looping)
    {
        candidates.push_back ({ 1, sampler.getLoopStart() });
        candidates.push_back ({ 2, sampler.getLoopEnd() });
    }

    int best = 0;
    float bestScore = 10.0f;
    for (auto& c : candidates)
    {
        float d = std::abs (p.x - xForSample (c.pos));
        if ((c.id >= 3) != lower) d += 4.0f;   // prefer the flags on this half
        if (d < bestScore) { bestScore = d; best = c.id; }
    }
    return best;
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

    // Start and end: dim what doesn't play, show the fades, flags along the bottom.
    {
        const float xs = xForSample (sampler.getTrimStart()), xe = xForSample (sampler.getTrimEnd());
        g.setColour (juce::Colours::black.withAlpha (0.55f));
        g.fillRect (juce::Rectangle<float> (r.getX(), r.getY(), xs - r.getX(), r.getHeight()));
        g.fillRect (juce::Rectangle<float> (xe, r.getY(), r.getRight() - xe, r.getHeight()));

        const double rate = juce::jmax (1.0, sampler.getSampleRateOfSample());
        const float fiW = (float) (sampler.fadeInMs->get()  * 0.001 * rate / juce::jmax (1, len)) * r.getWidth();
        const float foW = (float) (sampler.fadeOutMs->get() * 0.001 * rate / juce::jmax (1, len)) * r.getWidth();
        g.setColour (juce::Colours::white.withAlpha (0.6f));
        if (fiW > 1.0f) g.drawLine (xs, r.getBottom() - 2.0f, xs + fiW, r.getY() + 2.0f, 1.0f);
        if (foW > 1.0f && ! looping) g.drawLine (xe - foW, r.getY() + 2.0f, xe, r.getBottom() - 2.0f, 1.0f);

        for (auto [x, left] : { std::pair<float, bool> { xs, true }, { xe, false } })
        {
            g.setColour (juce::Colours::white);
            g.drawLine (x, r.getY(), x, r.getBottom(), 1.5f);
            juce::Path flag;
            const float y = r.getBottom();
            if (left) flag.addTriangle (x, y - 16.0f, x + 12.0f, y - 8.0f, x, y);
            else      flag.addTriangle (x, y - 16.0f, x - 12.0f, y - 8.0f, x, y);
            g.fillPath (flag);
        }
    }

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
    setMouseCursor (handleNear (e.position) != 0 ? juce::MouseCursor::LeftRightResizeCursor : juce::MouseCursor::NormalCursor);
}

void SampleWaveform::mouseDown (const juce::MouseEvent& e)
{
    dragging = handleNear (e.position);
    if (dragging != 0)
        sampler.beginEdit (dragging >= 3 ? "Move start/end" : "Move loop point");
}

void SampleWaveform::mouseDrag (const juce::MouseEvent& e)
{
    if (dragging == 0)
        return;
    const int s = sampleForX ((float) e.x);
    switch (dragging)
    {
        case 1: sampler.setLoop (s, sampler.getLoopEnd()); break;
        case 2: sampler.setLoop (sampler.getLoopStart(), s); break;
        case 3: sampler.setTrim (s, sampler.getTrimEnd()); break;
        case 4: sampler.setTrim (sampler.getTrimStart(), s); break;
        default: break;
    }
    repaint();
}

void SampleWaveform::mouseUp (const juce::MouseEvent&)
{
    if (dragging != 0)
        sampler.endEdit();
    dragging = 0;
}

//==============================================================================
juce::Rectangle<float> RootKeyboard::keyBounds (int note) const
{
    int whites = 0;
    for (int n = lowest; n <= highest; ++n)
        if (! isBlack (n)) ++whites;
    const float w = (float) getWidth() / (float) whites;
    int index = 0;
    for (int n = lowest; n < note; ++n)
        if (! isBlack (n)) ++index;
    const float h = (float) getHeight();
    if (isBlack (note))
        return { index * w - w * 0.32f, 0.0f, w * 0.64f, h * 0.6f };
    return { index * w, 0.0f, w, h };
}

int RootKeyboard::noteAt (juce::Point<float> p) const
{
    for (int n = lowest; n <= highest; ++n)
        if (isBlack (n) && keyBounds (n).contains (p))
            return n;
    for (int n = lowest; n <= highest; ++n)
        if (! isBlack (n) && keyBounds (n).contains (p))
            return n;
    return -1;
}

void RootKeyboard::paint (juce::Graphics& g)
{
    const int root = sampler.rootNote->get();
    const auto rootColour = juce::Colour (0xff3d8cff);
    for (int pass = 0; pass < 2; ++pass)
        for (int n = lowest; n <= highest; ++n)
        {
            if (isBlack (n) != (pass == 1))
                continue;
            auto k = keyBounds (n);
            juce::Colour c = isBlack (n) ? juce::Colour (0xff1b1d1f) : juce::Colour (0xffe8e6df);
            if (n == hover) c = c.interpolatedWith (rootColour, 0.35f);
            if (n == root)  c = rootColour;
            g.setColour (c);
            g.fillRect (k.reduced (isBlack (n) ? 0.0f : 0.5f, 0.0f));
            g.setColour (juce::Colours::black.withAlpha (0.6f));
            g.drawRect (k, 0.6f);
            if (n % 12 == 0)
            {
                g.setColour (n == root ? juce::Colours::white : juce::Colours::black.withAlpha (0.6f));
                g.setFont (juce::FontOptions (9.0f, juce::Font::bold));
                g.drawText (analysis::noteName (n), k.removeFromBottom (14.0f), juce::Justification::centred);
            }
        }
}

void RootKeyboard::mouseMove (const juce::MouseEvent& e)
{
    const int n = noteAt (e.position);
    if (n != hover)
    {
        hover = n;
        setTooltip (n >= 0 ? "Set the root note to " + analysis::noteName (n) : juce::String());
        repaint();
    }
}

void RootKeyboard::mouseDown (const juce::MouseEvent& e)
{
    const int n = noteAt (e.position);
    if (n < 0 || n == sampler.rootNote->get())
        return;
    sampler.rootNote->beginChangeGesture();
    *sampler.rootNote = n;
    sampler.rootNote->endChangeGesture();
    repaint();
}

//==============================================================================
SamplerEditor::ChoiceButtons::ChoiceButtons (juce::AudioParameterChoice& p, juce::UndoManager* um)
    : param (p),
      attachment (p, [this] (float v)
      {
          const int index = juce::roundToInt (v);
          for (int i = 0; i < buttons.size(); ++i)
              buttons[i]->setToggleState (i == index, juce::dontSendNotification);
      }, um)
{
    for (int i = 0; i < p.choices.size(); ++i)
    {
        auto* b = buttons.add (new juce::TextButton (p.choices[i]));
        b->setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xffffa53d));
        b->onClick = [this, i] { attachment.setValueAsCompleteGesture ((float) i); };
        addAndMakeVisible (b);
    }
    attachment.sendInitialUpdate();
}

void SamplerEditor::ChoiceButtons::resized()
{
    auto r = getLocalBounds();
    const int w = r.getWidth() / juce::jmax (1, buttons.size());
    for (auto* b : buttons)
        b->setBounds (r.removeFromLeft (w).reduced (2, 0));
}

//==============================================================================
SamplerEditor::Knob* SamplerEditor::addKnob (juce::RangedAudioParameter& p, const juce::String& caption, int onPage)
{
    auto k = std::make_unique<Knob>();
    k->caption = caption;
    k->page = onPage;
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
    addChildComponent (k->slider);
    knobs.push_back (std::move (k));
    knobById[p.getParameterID()] = knobs.back().get();
    return knobs.back().get();
}

SamplerEditor::Toggle* SamplerEditor::addToggle (juce::AudioParameterBool& p, const juce::String& text, int onPage, const juce::String& tip)
{
    auto t = std::make_unique<Toggle>();
    t->page = onPage;
    t->button.setButtonText (text);
    t->button.setClickingTogglesState (true);
    t->button.setTooltip (tip);
    t->button.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xffffa53d));
    t->attachment = std::make_unique<juce::ButtonParameterAttachment> (p, t->button);
    addChildComponent (t->button);
    toggles.push_back (std::move (t));
    return toggles.back().get();
}

SamplerEditor::SamplerEditor (SamplerInstrument& s)
    : juce::AudioProcessorEditor (s), sampler (s), waveform (s), rootKeys (s)
{
    setLookAndFeel (&lookAndFeel);

    addChildComponent (waveform);
    addChildComponent (rootKeys);
    for (auto* b : { &loadButton, &smartLoopButton, &rootButton })
        addChildComponent (b);
    loadButton.onClick = [this] { chooseSample(); };
    smartLoopButton.setTooltip ("Find a seamless loop in the sustained part of the sample");
    smartLoopButton.onClick = [this]
    {
        sampler.beginEdit ("Smart Loop");
        const juce::ScopeGuard done { [this] { sampler.endEdit(); } };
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
    rootButton.setTooltip ("Find the root note again from the file name or the audio");
    rootButton.onClick = [this]
    {
        sampler.beginEdit ("Detect root");
        sampler.detectRoot();
        sampler.endEdit();
        message.clear();
        repaint();
    };

    const char* pageNames[] = { "Sample", "Envelope", "Voices" };
    for (int i = 0; i < numPages; ++i)
    {
        auto& b = pageButtons[(size_t) i];
        b.setButtonText (pageNames[i]);
        b.setRadioGroupId (4711);
        b.setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xff6fe0c8));
        b.onClick = [this, i] { showPage (i); };
        addAndMakeVisible (b);
    }

    modeBox.addItemList (sampler.mode->choices, 1);
    modeAttachment = std::make_unique<juce::ComboBoxParameterAttachment> (*sampler.mode, modeBox);
    addChildComponent (modeBox);
    glideModeBox.addItemList (sampler.glideMode->choices, 1);
    glideModeBox.setTooltip ("Fixed time: every slide takes the Slide time. Fixed rate: Slide is the time to move one octave, so bigger jumps take longer.");
    glideModeAttachment = std::make_unique<juce::ComboBoxParameterAttachment> (*sampler.glideMode, glideModeBox);
    addChildComponent (glideModeBox);
    voiceModeButtons = std::make_unique<ChoiceButtons> (*sampler.voiceMode, nullptr);
    addChildComponent (*voiceModeButtons);

    // Top bar, always visible.
    addKnob (*sampler.pan, "PAN", -1);
    addKnob (*sampler.level, "VOL", -1);
    addKnob (*sampler.bendRange, "BEND RANGE", -1);
    // Sample page.
    addKnob (*sampler.transpose, "SEMI", samplePage);
    addKnob (*sampler.fineTune, "FINE", samplePage);
    addKnob (*sampler.crossfadeMs, "CROSSFADE", samplePage);
    addKnob (*sampler.fadeInMs, "FADE IN", samplePage);
    addKnob (*sampler.fadeOutMs, "FADE OUT", samplePage);
    addToggle (*sampler.reverse, "Reverse", samplePage, "Play the sample backwards");
    addToggle (*sampler.normalize, "Normalize", samplePage, "Raise the sample so its loudest peak is at full level");
    // Envelope page.
    addKnob (*sampler.attack, "ATTACK", envelopePage);
    addKnob (*sampler.hold, "HOLD", envelopePage);
    addKnob (*sampler.decay, "DECAY", envelopePage);
    addKnob (*sampler.sustain, "SUSTAIN", envelopePage);
    addKnob (*sampler.release, "RELEASE", envelopePage);
    // Voices page.
    addKnob (*sampler.maxPolyphony, "MAX VOICES", voicesPage);
    addKnob (*sampler.slide, "SLIDE", voicesPage);
    addKnob (*sampler.cutGroup, "CUT GROUP", voicesPage);
    addKnob (*sampler.velocityAmount, "VELOCITY", voicesPage);
    legatoToggle = addToggle (*sampler.legatoOnly, "Legato only", voicesPage,
                              "Only slide when the new key is pressed while another key is still held");
    addToggle (*sampler.cutSelf, "Cut self", voicesPage, "Each new note stops this rack's previous notes");

    knobById["maxpoly"]->slider.setTooltip ("How many notes can sound at once (Poly and Porta). The oldest note fades out to make room.");
    knobById["slide"]->slider.setTooltip ("How long the pitch takes to slide between notes in Mono and Porta");
    knobById["cutgroup"]->slider.setTooltip ("Racks in the same cut group stop each other: e.g. put open and closed hi-hats in group 1");

    setResizable (true, true);
    setResizeLimits (920, 500, 1900, 1100);
    setSize (1060, 560);
    showPage (samplePage);
    startTimerHz (10);
}

SamplerEditor::~SamplerEditor()
{
    setLookAndFeel (nullptr);
}

std::vector<juce::Component*> SamplerEditor::pageComponents (int p)
{
    std::vector<juce::Component*> list;
    for (auto& k : knobs)
        if (k->page == p) list.push_back (&k->slider);
    for (auto& t : toggles)
        if (t->page == p) list.push_back (&t->button);
    if (p == samplePage)
        for (juce::Component* c : { (juce::Component*) &waveform, (juce::Component*) &rootKeys, (juce::Component*) &loadButton,
                                    (juce::Component*) &smartLoopButton, (juce::Component*) &rootButton, (juce::Component*) &modeBox })
            list.push_back (c);
    if (p == voicesPage)
    {
        list.push_back (&glideModeBox);
        list.push_back (voiceModeButtons.get());
    }
    return list;
}

void SamplerEditor::showPage (int p)
{
    page = juce::jlimit (0, numPages - 1, p);
    for (int i = 0; i < numPages; ++i)
    {
        pageButtons[(size_t) i].setToggleState (i == page, juce::dontSendNotification);
        for (auto* c : pageComponents (i))
            c->setVisible (i == page);
    }
    for (auto& k : knobs)
        if (k->page < 0) k->slider.setVisible (true);
    resized();
    repaint();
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
    sampler.beginEdit ("Load sample " + f.getFileName());
    message = sampler.loadSample (f, error) ? juce::String() : error;
    sampler.endEdit();
    if (auto* w = findParentComponentOfClass<juce::DocumentWindow>())
        w->setName (sampler.getName());
    showPage (samplePage);
}

void SamplerEditor::timerCallback()
{
    if (sampler.getChangeCount() != lastChange)
    {
        lastChange = sampler.getChangeCount();
        repaint (lcdArea);
    }
    if (sampler.rootNote->get() != lastRoot)
    {
        lastRoot = sampler.rootNote->get();
        rootKeys.repaint();
        repaint (keysLabelArea);
    }
    updateModeControls();
}

void SamplerEditor::updateModeControls()
{
    auto dim = [] (juce::Component& c, bool on)
    {
        if (c.isEnabled() != on)
        {
            c.setEnabled (on);
            c.setAlpha (on ? 1.0f : 0.4f);
        }
    };
    const bool looping = sampler.mode->getIndex() == (int) SamplerInstrument::Mode::loop;
    dim (knobById["xfade"]->slider, looping);

    const auto vm = (SamplerInstrument::VoiceMode) sampler.voiceMode->getIndex();
    const bool sliding = vm != SamplerInstrument::VoiceMode::poly;
    dim (knobById["slide"]->slider, sliding);
    dim (glideModeBox, sliding);
    dim (legatoToggle->button, sliding);
    dim (knobById["maxpoly"]->slider, vm != SamplerInstrument::VoiceMode::mono);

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

    for (auto& [area, title] : groups)
    {
        g.setColour (juce::Colours::black.withAlpha (0.25f));
        g.fillRoundedRectangle (area.toFloat(), 4.0f);
        g.setColour (RackLookAndFeel::panelText.withAlpha (0.8f));
        g.setFont (juce::FontOptions (11.0f, juce::Font::bold));
        g.drawText (title, area.withHeight (18).reduced (8, 0), juce::Justification::centredLeft);
    }

    g.setColour (RackLookAndFeel::panelText.withAlpha (0.8f));
    g.setFont (juce::FontOptions (10.0f, juce::Font::bold));
    for (auto& k : knobs)
        if (k->slider.isVisible())
            g.drawText (k->caption, k->slider.getBounds().withY (k->slider.getY() - 13).withHeight (12), juce::Justification::centred);
    for (auto& [area, text] : captions)
        g.drawText (text, area, juce::Justification::centredLeft);

    if (page == samplePage)
    {
        g.setColour (RackLookAndFeel::panelText);
        g.setFont (juce::FontOptions (11.0f, juce::Font::bold));
        auto label = keysLabelArea;
        g.drawText ("ROOT NOTE", label.removeFromTop (16), juce::Justification::centredLeft);
        g.setFont (juce::FontOptions (22.0f, juce::Font::bold));
        g.setColour (juce::Colour (0xff3d8cff).brighter (0.4f));
        g.drawText (analysis::noteName (sampler.rootNote->get()), label.removeFromTop (28), juce::Justification::centredLeft);
    }
    else if (page == voicesPage)
    {
        g.setColour (RackLookAndFeel::panelText.withAlpha (0.75f));
        g.setFont (juce::FontOptions (13.0f));
        const auto help = juce::String ("Poly: every key plays its own note.\n"
                                        "Mono: one note at a time. A key pressed while another is held slides to the new pitch without restarting the sample; "
                                        "letting go slides back to the key still held.\n"
                                        "Porta: every key plays its own note, but each new note slides in from the pitch of the last one.\n"
                                        "Legato only: slide only when keys overlap.  Cut group: racks in the same group stop each other (open and closed hi-hats).");
        auto area = getLocalBounds().reduced (30, 0).withTrimmedTop (groups.empty() ? 0 : groups.back().first.getBottom() + 16).withTrimmedBottom (20);
        g.drawFittedText (help, area, juce::Justification::topLeft, 8);
    }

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
    groups.clear();
    captions.clear();
    auto r = getLocalBounds().reduced (22, 16);

    auto knobBox = [] (Knob* k, juce::Rectangle<int> area)
    {
        k->slider.setBounds (area.withSizeKeepingCentre (juce::jmin (area.getWidth(), 70), area.getHeight()));
    };

    // Top bar: display, then Pan / Vol / Bend range.
    auto top = r.removeFromTop (66);
    auto topKnobs = top.removeFromRight (240);
    lcdArea = top.withTrimmedRight (12).withSizeKeepingCentre (top.getWidth() - 12, 48);
    {
        auto area = topKnobs.withTrimmedTop (13);
        const int w = area.getWidth() / 3;
        knobBox (knobById["pan"], area.removeFromLeft (w));
        knobBox (knobById["level"], area.removeFromLeft (w));
        knobBox (knobById["bend"], area);
    }

    // Page buttons, and the sample page's actions on the right.
    r.removeFromTop (8);
    auto tabs = r.removeFromTop (30);
    for (auto& b : pageButtons)
    {
        b.setBounds (tabs.removeFromLeft (110));
        tabs.removeFromLeft (4);
    }
    r.removeFromTop (10);

    if (page == samplePage)
    {
        auto actions = tabs.withTrimmedLeft (16);
        auto place = [&actions] (juce::Component& c, int w)
        {
            c.setBounds (actions.removeFromRight (w));
            actions.removeFromRight (6);
        };
        place (toggles[1]->button, 100);   // Normalize
        place (toggles[0]->button, 90);    // Reverse
        place (smartLoopButton, 104);
        place (loadButton, 130);

        auto keys = r.removeFromBottom (72);
        keysLabelArea = keys.removeFromLeft (120);
        rootButton.setBounds (keysLabelArea.removeFromBottom (24).withTrimmedRight (10));
        rootKeys.setBounds (keys);
        r.removeFromBottom (10);

        auto controls = r.removeFromBottom (122);
        r.removeFromBottom (10);
        waveform.setBounds (r);

        const int unit = controls.getWidth() / 8;
        auto play = controls.removeFromLeft (unit * 2).reduced (3, 0);
        auto fades = controls.removeFromLeft (unit * 4).reduced (3, 0);
        auto tune = controls.reduced (3, 0);
        groups.push_back ({ play, "PLAY" });
        groups.push_back ({ fades, "LOOP / FADES" });
        groups.push_back ({ tune, "TUNE" });

        auto inner = play.withTrimmedTop (36).reduced (10, 6);
        captions.push_back ({ inner.removeFromTop (14), "PLAY MODE" });
        modeBox.setBounds (inner.removeFromTop (28));

        auto row = [&knobBox, this] (juce::Rectangle<int> area, std::vector<const char*> ids)
        {
            auto in = area.withTrimmedTop (32).reduced (4, 4);
            const int w = in.getWidth() / (int) ids.size();
            for (auto* id : ids)
                knobBox (knobById[id], in.removeFromLeft (w));
        };
        row (fades, { "xfade", "fadein", "fadeout" });
        row (tune, { "transpose", "fine" });
    }
    else if (page == envelopePage)
    {
        auto env = r.removeFromTop (150).withSizeKeepingCentre (juce::jmin (r.getWidth(), 620), 150);
        groups.push_back ({ env, "AMP ENVELOPE" });
        auto in = env.withTrimmedTop (34).reduced (8, 6);
        const int w = in.getWidth() / 5;
        for (auto* id : { "attack", "hold", "decay", "sustain", "release" })
            knobBox (knobById[id], in.removeFromLeft (w));
    }
    else
    {
        auto rowArea = r.removeFromTop (170);
        const int unit = rowArea.getWidth() / 10;
        auto poly = rowArea.removeFromLeft (unit * 5).reduced (3, 0);
        auto cut = rowArea.removeFromLeft (unit * 3).reduced (3, 0);
        auto play = rowArea.reduced (3, 0);
        groups.push_back ({ poly, "POLYPHONY / SLIDE" });
        groups.push_back ({ cut, "CUT GROUP" });
        groups.push_back ({ play, "PLAYING" });

        auto in = poly.withTrimmedTop (26).reduced (10, 6);
        voiceModeButtons->setBounds (in.removeFromTop (28).withWidth (juce::jmin (in.getWidth(), 300)));
        in.removeFromTop (20);
        const int w = in.getWidth() / 4;
        knobBox (knobById["maxpoly"], in.removeFromLeft (w));
        knobBox (knobById["slide"], in.removeFromLeft (w));
        auto side = in.reduced (6, 0);
        captions.push_back ({ side.removeFromTop (14), "SLIDE MODE" });
        glideModeBox.setBounds (side.removeFromTop (26));
        side.removeFromTop (10);
        legatoToggle->button.setBounds (side.removeFromTop (26));

        auto cutIn = cut.withTrimmedTop (36).reduced (10, 6);
        knobBox (knobById["cutgroup"], cutIn.removeFromLeft (cutIn.getWidth() / 2));
        toggles[3]->button.setBounds (cutIn.withSizeKeepingCentre (cutIn.getWidth() - 8, 28));

        knobBox (knobById["velocity"], play.withTrimmedTop (36).reduced (10, 6));
    }
    repaint();
}

} // namespace patched

#include "SamplerInstrument.h"
#include "State/PresetLibrary.h"

namespace patched
{

namespace
{
    juce::NormalisableRange<float> timeRange (float maxSeconds, float centre)
    {
        juce::NormalisableRange<float> r (0.0f, maxSeconds, 0.001f);
        r.setSkewForCentre (centre);
        return r;
    }

    juce::String formatSeconds (float v)
    {
        return v < 1.0f ? juce::String (juce::roundToInt (v * 1000.0f)) + " ms" : juce::String (v, 2) + " s";
    }

    juce::AudioParameterFloatAttributes secondsText()
    {
        return juce::AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) { return formatSeconds (v); });
    }

    /** Envelope times: seconds, or with tempo sync on, beats shown as 16th-note steps. */
    juce::AudioParameterFloatAttributes envelopeTimeText (const juce::AudioParameterBool* const* sync)
    {
        return juce::AudioParameterFloatAttributes().withStringFromValueFunction ([sync] (float v, int)
        {
            if (*sync != nullptr && (*sync)->get())
            {
                const float steps = v * 4.0f;
                return juce::String (steps, steps < 10.0f ? 2 : 1).trimCharactersAtEnd ("0").trimCharactersAtEnd (".")
                       + (std::abs (steps - 1.0f) < 0.005f ? " step" : " steps");
            }
            return formatSeconds (v);
        });
    }

    juce::AudioParameterFloatAttributes tensionText()
    {
        return juce::AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int)
        {
            return juce::String (juce::roundToInt (v * 100.0f)) + "%";
        });
    }

    inline float hermite (const float* d, int i, float frac) noexcept
    {
        const float xm1 = d[juce::jmax (0, i - 1)], x0 = d[i], x1 = d[i + 1], x2 = d[i + 2];
        const float c1 = 0.5f * (x1 - xm1);
        const float c2 = xm1 - 2.5f * x0 + 2.0f * x1 - 0.5f * x2;
        const float c3 = 0.5f * (x2 - xm1) + 1.5f * (x0 - x1);
        return ((c3 * frac + c2) * frac + c1) * frac + x0;
    }

    constexpr int padding = 3;
}

SamplerInstrument::SamplerInstrument()
    : juce::AudioPluginInstance (BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true))
{
    using PF = juce::AudioParameterFloat;
    juce::AudioProcessor::addParameter (attack  = new PF (juce::ParameterID { "attack", 1 },  "Attack",  timeRange (10.0f, 0.5f), 0.002f, envelopeTimeText (&tempoSync)));
    juce::AudioProcessor::addParameter (hold    = new PF (juce::ParameterID { "hold", 1 },    "Hold",    timeRange (10.0f, 0.5f), 0.0f, envelopeTimeText (&tempoSync)));
    juce::AudioProcessor::addParameter (decay   = new PF (juce::ParameterID { "decay", 1 },   "Decay",   timeRange (20.0f, 1.0f), 0.3f, envelopeTimeText (&tempoSync)));
    juce::AudioProcessor::addParameter (sustain = new PF (juce::ParameterID { "sustain", 1 }, "Sustain", juce::NormalisableRange<float> (0.0f, 1.0f), 1.0f,
                                    juce::AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int)
                                    { return juce::String (juce::roundToInt (v * 100.0f)) + "%"; })));
    juce::AudioProcessor::addParameter (release = new PF (juce::ParameterID { "release", 1 }, "Release", timeRange (20.0f, 1.0f), 0.25f, envelopeTimeText (&tempoSync)));
    juce::AudioProcessor::addParameter (rootNote = new juce::AudioParameterInt (juce::ParameterID { "root", 1 }, "Root note", 0, 127, 60,
                                    juce::AudioParameterIntAttributes().withStringFromValueFunction ([] (int v, int)
                                    { return analysis::noteName (v); })
                                    .withValueFromStringFunction ([] (const juce::String& t)
                                    {
                                        const int n = analysis::rootFromName (t.trim());
                                        return n >= 0 ? n : t.getIntValue();
                                    })));
    juce::AudioProcessor::addParameter (transpose = new juce::AudioParameterInt (juce::ParameterID { "transpose", 1 }, "Transpose", -24, 24, 0,
                                    juce::AudioParameterIntAttributes().withLabel ("st")));
    juce::AudioProcessor::addParameter (fineTune = new PF (juce::ParameterID { "fine", 1 }, "Fine tune", juce::NormalisableRange<float> (-100.0f, 100.0f, 0.1f), 0.0f,
                                    juce::AudioParameterFloatAttributes().withLabel ("ct").withStringFromValueFunction ([] (float v, int)
                                    { return juce::String (v, 1); })));
    juce::AudioProcessor::addParameter (mode = new juce::AudioParameterChoice (juce::ParameterID { "mode", 1 }, "Play mode",
                                    juce::StringArray { "One-shot", "Gate", "Loop" }, 0));
    juce::AudioProcessor::addParameter (crossfadeMs = new PF (juce::ParameterID { "xfade", 1 }, "Loop crossfade", timeRange (1000.0f, 60.0f), 20.0f,
                                    juce::AudioParameterFloatAttributes().withLabel ("ms").withStringFromValueFunction ([] (float v, int)
                                    { return v < 10.0f ? juce::String (v, 1) : juce::String (juce::roundToInt (v)); })));
    juce::AudioProcessor::addParameter (velocityAmount = new PF (juce::ParameterID { "velocity", 1 }, "Velocity", juce::NormalisableRange<float> (0.0f, 1.0f), 0.8f,
                                    juce::AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int)
                                    { return juce::String (juce::roundToInt (v * 100.0f)) + "%"; })));
    juce::AudioProcessor::addParameter (level = new PF (juce::ParameterID { "level", 1 }, "Volume", juce::NormalisableRange<float> (-48.0f, 12.0f, 0.1f), 0.0f,
                                    juce::AudioParameterFloatAttributes().withLabel ("dB").withStringFromValueFunction ([] (float v, int)
                                    { return juce::String (v, 1); })));

    juce::AudioProcessor::addParameter (bendRange = new juce::AudioParameterInt (juce::ParameterID { "bend", 1 }, "Bend range", 0, 24, 2,
                                    juce::AudioParameterIntAttributes().withLabel ("st")));

    auto msText = juce::AudioParameterFloatAttributes().withLabel ("ms").withStringFromValueFunction ([] (float v, int)
                  { return v < 10.0f ? juce::String (v, 1) : juce::String (juce::roundToInt (v)); });
    juce::AudioProcessor::addParameter (fadeInMs  = new PF (juce::ParameterID { "fadein", 1 },  "Fade in",  timeRange (2000.0f, 50.0f), 1.0f, msText));
    juce::AudioProcessor::addParameter (fadeOutMs = new PF (juce::ParameterID { "fadeout", 1 }, "Fade out", timeRange (2000.0f, 50.0f), 5.0f, msText));

    juce::AudioProcessor::addParameter (pan = new PF (juce::ParameterID { "pan", 1 }, "Pan", juce::NormalisableRange<float> (-1.0f, 1.0f, 0.01f), 0.0f,
                                    juce::AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int)
                                    {
                                        const int pc = juce::roundToInt (std::abs (v) * 100.0f);
                                        return pc == 0 ? juce::String ("C") : juce::String (pc) + (v < 0 ? " L" : " R");
                                    })));
    juce::AudioProcessor::addParameter (voiceMode = new juce::AudioParameterChoice (juce::ParameterID { "voicemode", 1 }, "Voice mode",
                                    juce::StringArray { "Poly", "Mono", "Porta" }, 0));
    juce::AudioProcessor::addParameter (maxPolyphony = new juce::AudioParameterInt (juce::ParameterID { "maxpoly", 1 }, "Max polyphony", 1, maxVoices, maxVoices));
    juce::AudioProcessor::addParameter (slide = new PF (juce::ParameterID { "slide", 1 }, "Slide", timeRange (5.0f, 0.3f), 0.08f, secondsText()));
    juce::AudioProcessor::addParameter (glideMode = new juce::AudioParameterChoice (juce::ParameterID { "glidemode", 1 }, "Slide mode",
                                    juce::StringArray { "Fixed time", "Fixed rate" }, 0));
    juce::AudioProcessor::addParameter (legatoOnly = new juce::AudioParameterBool (juce::ParameterID { "legato", 1 }, "Legato slide only", false));
    juce::AudioProcessor::addParameter (cutGroup = new juce::AudioParameterInt (juce::ParameterID { "cutgroup", 1 }, "Cut group", 0, CutGroupBus::numGroups, 0,
                                    juce::AudioParameterIntAttributes().withStringFromValueFunction ([] (int v, int)
                                    { return v == 0 ? juce::String ("Off") : juce::String (v); })
                                    .withValueFromStringFunction ([] (const juce::String& t) { return t.getIntValue(); })));
    juce::AudioProcessor::addParameter (cutSelf = new juce::AudioParameterBool (juce::ParameterID { "cutself", 1 }, "Cut self", false));
    juce::AudioProcessor::addParameter (reverse = new juce::AudioParameterBool (juce::ParameterID { "reverse", 1 }, "Reverse", false));
    juce::AudioProcessor::addParameter (normalize = new juce::AudioParameterBool (juce::ParameterID { "normalize", 1 }, "Normalize", false));
    juce::AudioProcessor::addParameter (delay = new PF (juce::ParameterID { "delay", 1 }, "Delay", timeRange (10.0f, 0.5f), 0.0f, envelopeTimeText (&tempoSync)));
    juce::AudioProcessor::addParameter (attackTension  = new PF (juce::ParameterID { "atension", 1 }, "Attack tension",  juce::NormalisableRange<float> (-1.0f, 1.0f, 0.01f), 0.0f, tensionText()));
    juce::AudioProcessor::addParameter (decayTension   = new PF (juce::ParameterID { "dtension", 1 }, "Decay tension",   juce::NormalisableRange<float> (-1.0f, 1.0f, 0.01f), 0.0f, tensionText()));
    juce::AudioProcessor::addParameter (releaseTension = new PF (juce::ParameterID { "rtension", 1 }, "Release tension", juce::NormalisableRange<float> (-1.0f, 1.0f, 0.01f), 0.0f, tensionText()));
    juce::AudioProcessor::addParameter (tempoSync = new juce::AudioParameterBool (juce::ParameterID { "envsync", 1 }, "Envelope tempo sync", false));

    for (auto& p : shownPositions)
        p.store (-1.0f);

    for (auto* p : getParameters())
        p->addListener (this);
}

void SamplerInstrument::beginEdit (const juce::String& name)
{
    if (editDepth++ == 0 && snapshotForUndo != nullptr)
    {
        pendingUndoName = name;
        pendingUndo = snapshotForUndo();
    }
}

void SamplerInstrument::endEdit()
{
    if (editDepth > 0 && --editDepth == 0 && recordUndo != nullptr && pendingUndo != nullptr)
        recordUndo (pendingUndoName, std::move (pendingUndo));
}

void SamplerInstrument::parameterGestureChanged (int index, bool starting)
{
    if (! juce::MessageManager::getInstance()->isThisTheMessageThread())
        return;
    if (starting)
        beginEdit ("Change sampler " + getParameters()[index]->getName (30));
    else
        endEdit();
}

SamplerInstrument::~SamplerInstrument()
{
    cancelPendingUpdate();
    for (auto* p : getParameters())
        p->removeListener (this);
}

bool SamplerInstrument::isSamplerDescription (const juce::PluginDescription& d)
{
    return d.pluginFormatName == formatName && d.fileOrIdentifier == identifier;
}

juce::PluginDescription SamplerInstrument::makeDescription()
{
    juce::PluginDescription d;
    d.name = "Sampler";
    d.descriptiveName = "PATCHED Sampler";
    d.pluginFormatName = formatName;
    d.category = "Sampler";
    d.manufacturerName = "PATCHED";
    d.version = "1.0";
    d.fileOrIdentifier = identifier;
    d.uniqueId = d.deprecatedUid = 0x50415331;   // "PAS1"
    d.isInstrument = true;
    d.numInputChannels = 0;
    d.numOutputChannels = 2;
    return d;
}

const juce::String SamplerInstrument::getName() const
{
    return sampleName.isEmpty() ? juce::String ("Sampler") : "Sampler: " + sampleName;
}

void SamplerInstrument::fillInPluginDescription (juce::PluginDescription& d) const
{
    d = makeDescription();
}

bool SamplerInstrument::isBusesLayoutSupported (const BusesLayout& layout) const
{
    return layout.getMainOutputChannelSet() == juce::AudioChannelSet::stereo()
        || layout.getMainOutputChannelSet() == juce::AudioChannelSet::mono();
}

juce::AudioProcessorEditor* SamplerInstrument::createEditor()
{
    return editorFactory != nullptr ? editorFactory (*this) : nullptr;
}

void SamplerInstrument::prepareToPlay (double sr, int)
{
    hostRate = sr > 0 ? sr : 44100.0;
    for (auto& v : voices)
    {
        v.envelope.setSampleRate (hostRate);
        v.envelope.reset();
        v.note = -1;
    }
}

//==============================================================================
bool SamplerInstrument::loadSample (const juce::File& file, juce::String& error)
{
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();

    std::unique_ptr<juce::AudioFormatReader> reader (formats.createReaderFor (file));
    if (reader == nullptr)
    {
        error = "Can't read " + file.getFileName() + " (use WAV, AIFF, FLAC, OGG or MP3)";
        return false;
    }

    const auto maxLength = (juce::int64) (reader->sampleRate * 60.0 * 5.0);   // five minutes
    if (reader->lengthInSamples > maxLength)
    {
        error = file.getFileName() + " is longer than 5 minutes";
        return false;
    }

    const int length = (int) reader->lengthInSamples;
    const int channels = (int) juce::jlimit (1u, 2u, reader->numChannels);
    juce::AudioBuffer<float> audio (channels, length);
    reader->read (&audio, 0, length, 0, true, channels > 1);

    setSample (std::move (audio), reader->sampleRate, file.getFileNameWithoutExtension(), file, true);
    return true;
}

void SamplerInstrument::setSample (juce::AudioBuffer<float> audio, double sourceRate, const juce::String& name,
                                   const juce::File& source, bool runAnalysis)
{
    auto s = std::make_unique<Sample>();
    s->length = audio.getNumSamples();
    s->sourceRate = sourceRate;
    s->audio.setSize (audio.getNumChannels(), s->length + padding);
    s->audio.clear();
    for (int c = 0; c < audio.getNumChannels(); ++c)
        s->audio.copyFrom (c, 0, audio, c, 0, s->length);

    sampleName = name;
    sampleFile = source;
    sampleSourceRate = sourceRate;
    installSample (std::move (s));
    appliedReverse = false;
    if (reverse->get())
        syncReverse();

    if (runAnalysis)
        analyse (false);
    else
    {
        overviewPeaks = analysis::overview (sample->audio, 1200);
        ++changeCount;
    }
}

void SamplerInstrument::clearSample()
{
    installSample (nullptr);
    sampleName.clear();
    sampleFile = juce::File();
    overviewPeaks.clear();
    analysisText.clear();
    ++changeCount;
}

void SamplerInstrument::parameterValueChanged (int index, float)
{
    if (getParameters()[index] == reverse)
        triggerAsyncUpdate();
}

void SamplerInstrument::syncReverse()
{
    JUCE_ASSERT_MESSAGE_THREAD
    cancelPendingUpdate();
    if (sample == nullptr || reverse->get() == appliedReverse)
        return;

    auto flipped = std::make_unique<Sample>();
    flipped->length = sample->length;
    flipped->sourceRate = sample->sourceRate;
    flipped->audio.makeCopyOf (sample->audio);
    flipped->audio.reverse (0, flipped->length);   // the padding at the end stays silent

    const int len = sample->length;
    const int ts = trimStart.load(), te = trimEnd.load(), ls = loopStart.load(), le = loopEnd.load();
    installSample (std::move (flipped));
    setTrim (len - te, len - ts);
    setLoop (len - le, len - ls);
    appliedReverse = reverse->get();
    overviewPeaks = analysis::overview (sample->audio, 1200);
    ++changeCount;
}

void SamplerInstrument::installSample (std::unique_ptr<Sample> s)
{
    JUCE_ASSERT_MESSAGE_THREAD
    const int len = s != nullptr ? s->length : 0;
    float peak = 0.0f;
    if (s != nullptr)
        for (int c = 0; c < s->audio.getNumChannels(); ++c)
            peak = juce::jmax (peak, s->audio.getMagnitude (c, 0, s->length));
    normalizeGain.store (peak > 1.0e-6f ? juce::jmin (1.0f / peak, 1000.0f) : 1.0f);
    {
        const juce::SpinLock::ScopedLockType lock (sampleLock);
        std::swap (sample, s);
        for (auto& v : voices)
        {
            v.note = -1;
            v.dying = false;
        }
        sampleLength.store (len);
        loopStart.store (0);
        loopEnd.store (len);
        trimStart.store (0);
        trimEnd.store (len);
    }
    // the previous sample is freed here, outside the lock
}

void SamplerInstrument::analyse (bool keepLoop)
{
    if (sample == nullptr)
        return;

    const auto& audio = sample->audio;
    juce::AudioBuffer<float> view (const_cast<float* const*> (audio.getArrayOfReadPointers()),
                                   audio.getNumChannels(), sample->length);

    overviewPeaks = analysis::overview (view, 1200);

    const auto pitch = analysis::detectPitch (view, sample->sourceRate);
    detectedPeriod = pitch.found ? pitch.periodSamples : 0.0;

    const int fromName = analysis::rootFromName (sampleName);
    juce::StringArray notes;
    if (fromName >= 0)
    {
        *rootNote = fromName;
        *fineTune = 0.0f;
        notes.add ("Root " + analysis::noteName (fromName) + " (from the file name)");
    }
    else if (pitch.found)
    {
        *rootNote = pitch.midiNote;
        *fineTune = (float) juce::jlimit (-100.0, 100.0, -pitch.cents);
        notes.add ("Root " + analysis::noteName (pitch.midiNote)
                   + (std::abs (pitch.cents) >= 1.0 ? juce::String::formatted (" (%+.0f ct, corrected)", pitch.cents) : juce::String())
                   + " (detected)");
    }
    else
    {
        *rootNote = 60;
        *fineTune = 0.0f;
        notes.add ("No clear pitch: root set to C4");
    }

    if (! keepLoop)
    {
        // Sustained pitched sounds get a loop; short or unpitched ones stay one-shots.
        const double seconds = sample->length / sample->sourceRate;
        if (pitch.found && seconds >= 0.4 && smartLoop())
        {
            *mode = (int) Mode::loop;
            notes.add ("Smart Loop set");
        }
        else
        {
            *mode = (int) Mode::oneShot;
        }
    }

    analysisText = notes.joinIntoString ("  |  ");
    ++changeCount;
}

void SamplerInstrument::detectRoot()
{
    const auto savedMode = mode->getIndex();
    analyse (true);
    *mode = savedMode;
}

bool SamplerInstrument::smartLoop()
{
    if (sample == nullptr)
        return false;

    juce::AudioBuffer<float> view (const_cast<float* const*> (sample->audio.getArrayOfReadPointers()),
                                   sample->audio.getNumChannels(), sample->length);
    if (detectedPeriod <= 0.0)
    {
        const auto pitch = analysis::detectPitch (view, sample->sourceRate);
        detectedPeriod = pitch.found ? pitch.periodSamples : 0.0;
    }

    const auto loop = analysis::findLoop (view, sample->sourceRate, detectedPeriod);
    if (! loop.found)
        return false;

    setLoop (loop.start, loop.end);
    return true;
}

void SamplerInstrument::setTrim (int start, int end)
{
    const int len = sampleLength.load();
    end = juce::jlimit (16, juce::jmax (16, len), end);
    start = juce::jlimit (0, juce::jmax (0, end - 16), start);
    trimStart.store (start);
    trimEnd.store (end);
    // Keep the loop inside the part that plays.
    const int ls = juce::jlimit (start, end, loopStart.load()), le = juce::jlimit (start, end, loopEnd.load());
    loopStart.store (juce::jmin (ls, juce::jmax (start, le - 16)));
    loopEnd.store (le);
    ++changeCount;
}

void SamplerInstrument::setLoop (int start, int end)
{
    const int lo = trimStart.load(), hi = juce::jmax (lo + 16, trimEnd.load());
    end = juce::jlimit (lo + 1, hi, end);
    start = juce::jlimit (lo, juce::jmax (lo, end - 16), start);
    loopStart.store (start);
    loopEnd.store (end);
    ++changeCount;
}

int SamplerInstrument::getPlayPositions (float* positions, int max) const noexcept
{
    int n = 0;
    for (int i = 0; i < juce::jmin (max, (int) shownPositions.size()); ++i)
    {
        const float p = shownPositions[(size_t) i].load (std::memory_order_relaxed);
        if (p >= 0.0f)
            positions[n++] = p;
    }
    return n;
}

//==============================================================================
SamplerEnvelope::Parameters SamplerInstrument::getEnvelopeParameters() const noexcept
{
    const float scale = tempoSync->get() ? (float) getSecondsPerBeat() : 1.0f;
    SamplerEnvelope::Parameters p;
    p.delay   = delay->get()   * scale;
    p.attack  = attack->get()  * scale;
    p.hold    = hold->get()    * scale;
    p.decay   = decay->get()   * scale;
    p.sustain = sustain->get();
    p.release = release->get() * scale;
    p.attackTension  = attackTension->get();
    p.decayTension   = decayTension->get();
    p.releaseTension = releaseTension->get();
    return p;
}

double SamplerInstrument::semisFor (int note) const noexcept
{
    return note - rootNote->get() + transpose->get() + fineTune->get() / 100.0;
}

void SamplerInstrument::updateRatio (Voice& v) const noexcept
{
    v.ratio = std::exp2 (v.semis / 12.0) * sample->sourceRate / hostRate;
}

void SamplerInstrument::setGlideTarget (Voice& v, double target) noexcept
{
    v.targetSemis = target;
    const double seconds = slide->get();
    const double distance = std::abs (target - v.semis);
    if (seconds < 0.0005 || distance < 1.0e-6)
    {
        v.semis = target;
        v.glideStep = 0.0;
    }
    else if (glideMode->getIndex() == (int) GlideMode::fixedRate)
    {
        v.glideStep = 12.0 / (seconds * hostRate);   // Slide is the time to move one octave
    }
    else
    {
        v.glideStep = distance / (seconds * hostRate);
    }
    updateRatio (v);
}

SamplerInstrument::Voice* SamplerInstrument::newestSoundingVoice() noexcept
{
    Voice* newest = nullptr;
    for (auto& v : voices)
        if (v.isSounding() && (newest == nullptr || v.age > newest->age))
            newest = &v;
    return newest;
}

void SamplerInstrument::killVoice (Voice& v) noexcept
{
    if (v.isActive())
        v.dying = true;
}

void SamplerInstrument::chokeAll() noexcept
{
    for (auto& v : voices)
        killVoice (v);
}

void SamplerInstrument::pushHeld (int note) noexcept
{
    removeHeld (note);
    if (numHeld == (int) heldNotes.size())
    {
        std::move (heldNotes.begin() + 1, heldNotes.end(), heldNotes.begin());
        --numHeld;
    }
    heldNotes[(size_t) numHeld++] = note;
}

void SamplerInstrument::removeHeld (int note) noexcept
{
    for (int i = 0; i < numHeld; ++i)
        if (heldNotes[(size_t) i] == note)
        {
            std::move (heldNotes.begin() + i + 1, heldNotes.begin() + numHeld, heldNotes.begin() + i);
            --numHeld;
            return;
        }
}

void SamplerInstrument::checkCutGroup() noexcept
{
    const int group = cutGroup->get();
    if (group != seenCutGroup)
    {
        seenCutGroup = group;
        seenCutGeneration = cutBus != nullptr ? cutBus->generation[(size_t) group].load() : 0;
        return;
    }
    if (group == 0 || cutBus == nullptr)
        return;

    const auto gen = cutBus->generation[(size_t) group].load (std::memory_order_acquire);
    if (gen != seenCutGeneration)
    {
        seenCutGeneration = gen;
        if (cutBus->lastSource[(size_t) group].load (std::memory_order_relaxed) != this)
            chokeAll();
    }
}

SamplerInstrument::Voice& SamplerInstrument::startVoice (int note, float velocity, double fromSemis, bool glide) noexcept
{
    // Keep within Max polyphony: the oldest notes fade out quickly to make room.
    const int limit = voiceMode->getIndex() == (int) VoiceMode::mono ? 1 : maxPolyphony->get();
    for (;;)
    {
        int sounding = 0;
        Voice* oldest = nullptr;
        for (auto& v : voices)
            if (v.isSounding())
            {
                ++sounding;
                if (oldest == nullptr || v.age < oldest->age)
                    oldest = &v;
            }
        if (sounding < limit || oldest == nullptr)
            break;
        killVoice (*oldest);
    }

    Voice* target = nullptr;
    for (auto& v : voices)
        if (! v.isActive()) { target = &v; break; }

    if (target == nullptr)   // all busy (some fading): take the quietest-to-lose, the oldest
        for (auto& v : voices)
            if (target == nullptr || (v.dying && ! target->dying) || (v.dying == target->dying && v.age < target->age))
                target = &v;

    const float amount = velocityAmount->get();
    const double semis = semisFor (note);

    auto& v = *target;
    v.note = note;
    v.position = (double) trimStart.load (std::memory_order_relaxed);
    v.semis = glide ? fromSemis : semis;
    v.glideStep = 0.0;
    setGlideTarget (v, semis);
    v.gain = 1.0f - amount * (1.0f - std::pow (velocity, 1.5f));
    v.killGain = 1.0f;
    v.dying = false;
    v.held = true;
    v.age = ++voiceCounter;
    v.envelope.reset();
    v.envelope.noteOn();
    return v;
}

void SamplerInstrument::noteOn (int note, float velocity) noexcept
{
    const bool otherKeysHeld = numHeld > 0;
    pushHeld (note);
    sustainedNotes[(size_t) note] = false;

    // Cut groups: tell the other racks in this group, and stop our own notes if asked.
    if (const int group = cutGroup->get(); group > 0 && cutBus != nullptr)
    {
        checkCutGroup();
        cutBus->lastSource[(size_t) group].store (this, std::memory_order_relaxed);
        seenCutGeneration = cutBus->generation[(size_t) group].fetch_add (1, std::memory_order_acq_rel) + 1;
    }
    if (cutSelf->get())
        chokeAll();

    const auto vm = (VoiceMode) voiceMode->getIndex();
    const bool glideAllowed = hasLastNote && (otherKeysHeld || ! legatoOnly->get());
    const double from = lastSemis;

    if (vm == VoiceMode::mono)
    {
        if (auto* v = newestSoundingVoice(); v != nullptr && otherKeysHeld)
        {
            // Legato: keep playing the same voice and slide to the new pitch.
            v->note = note;
            v->held = true;
            setGlideTarget (*v, semisFor (note));
            lastSemis = v->targetSemis;
            return;
        }

        const auto* previous = newestSoundingVoice();
        const double startFrom = previous != nullptr ? previous->semis : from;
        startVoice (note, velocity, startFrom, glideAllowed);
    }
    else if (vm == VoiceMode::porta)
    {
        const auto* previous = newestSoundingVoice();
        const double startFrom = previous != nullptr ? previous->semis : from;
        startVoice (note, velocity, startFrom, glideAllowed);
    }
    else
    {
        startVoice (note, velocity, 0.0, false);
    }

    lastSemis = semisFor (note);
    hasLastNote = true;
}

void SamplerInstrument::noteOff (int note) noexcept
{
    removeHeld (note);

    if (voiceMode->getIndex() == (int) VoiceMode::mono && numHeld > 0)
    {
        // Mono: letting go of the newest key slides back to the key still held.
        if (auto* v = newestSoundingVoice(); v != nullptr && v->note == note)
        {
            const int back = heldNotes[(size_t) numHeld - 1];
            v->note = back;
            setGlideTarget (*v, semisFor (back));
            lastSemis = v->targetSemis;
            return;
        }
    }

    stopNote (note);
}

void SamplerInstrument::stopNote (int note) noexcept
{
    if (mode->getIndex() == (int) Mode::oneShot)
        return;   // one-shots play to the end

    if (sustainDown)
    {
        sustainedNotes[(size_t) note] = true;
        return;
    }

    for (auto& v : voices)
        if (v.note == note && v.held && ! v.dying)
        {
            v.held = false;
            v.envelope.noteOff();
        }
}

void SamplerInstrument::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    buffer.clear();

    const juce::SpinLock::ScopedTryLockType lock (sampleLock);
    if (! lock.isLocked() || sample == nullptr || sample->length == 0)
    {
        for (auto& p : shownPositions) p.store (-1.0f, std::memory_order_relaxed);
        soundingVoices.store (0, std::memory_order_relaxed);
        return;
    }

    if (auto* head = getPlayHead())
        if (const auto position = head->getPosition())
            if (const auto tempo = position->getBpm(); tempo.hasValue() && *tempo > 0.0)
                bpm.store (*tempo, std::memory_order_relaxed);

    const auto env = getEnvelopeParameters();
    for (auto& v : voices)
        v.envelope.setParameters (env);

    checkCutGroup();

    int position = 0;
    for (const auto metadata : midi)
    {
        const auto m = metadata.getMessage();
        const int at = juce::jlimit (0, buffer.getNumSamples(), metadata.samplePosition);
        renderVoices (buffer, position, at - position);
        position = at;

        if (m.isNoteOn())
            noteOn (m.getNoteNumber(), m.getFloatVelocity());
        else if (m.isNoteOff())
            noteOff (m.getNoteNumber());
        else if (m.isPitchWheel())
        {
            const double bend = (m.getPitchWheelValue() - 8192) / 8192.0;
            bendRatio = std::pow (2.0, bend * bendRange->get() / 12.0);
        }
        else if (m.isSustainPedalOn())
            sustainDown = true;
        else if (m.isSustainPedalOff())
        {
            sustainDown = false;
            for (int n = 0; n < 128; ++n)
                if (std::exchange (sustainedNotes[(size_t) n], false))
                    stopNote (n);
        }
        else if (m.isAllNotesOff() || m.isAllSoundOff())
        {
            numHeld = 0;
            for (auto& v : voices)
                if (m.isAllSoundOff()) v.note = -1;
                else if (v.isActive()) { v.held = false; v.envelope.noteOff(); }
        }
    }
    renderVoices (buffer, position, buffer.getNumSamples() - position);

    // Volume and pan (balance: the far side turns down, the near side stays at full level).
    const float gain = juce::Decibels::decibelsToGain (level->get());
    const float p = pan->get();
    if (buffer.getNumChannels() > 1)
    {
        buffer.applyGain (0, 0, buffer.getNumSamples(), gain * juce::jmin (1.0f, 1.0f - p));
        buffer.applyGain (1, 0, buffer.getNumSamples(), gain * juce::jmin (1.0f, 1.0f + p));
    }
    else
    {
        buffer.applyGain (gain);
    }

    // Publish play positions for the waveform view.
    size_t shown = 0;
    int sounding = 0;
    for (auto& v : voices)
    {
        if (v.isSounding())
            ++sounding;
        if (v.isActive() && shown < shownPositions.size())
            shownPositions[shown++].store ((float) (v.position / sample->length), std::memory_order_relaxed);
    }
    for (; shown < shownPositions.size(); ++shown)
        shownPositions[shown].store (-1.0f, std::memory_order_relaxed);
    soundingVoices.store (sounding, std::memory_order_relaxed);
}

void SamplerInstrument::renderVoices (juce::AudioBuffer<float>& out, int start, int num) noexcept
{
    if (num <= 0)
        return;

    const auto& s = *sample;
    const int length = s.length;
    const int srcChannels = s.audio.getNumChannels();
    const bool loopMode = mode->getIndex() == (int) Mode::loop;

    const int ts = trimStart.load (std::memory_order_relaxed);
    const int te = juce::jlimit (ts + 1, length, trimEnd.load (std::memory_order_relaxed));
    const double fadeIn  = juce::jmax (0.0, (double) fadeInMs->get()  * 0.001 * s.sourceRate);
    const double fadeOut = juce::jmax (0.0, (double) fadeOutMs->get() * 0.001 * s.sourceRate);
    const int ls = loopStart.load (std::memory_order_relaxed);
    const int le = juce::jmin (loopEnd.load (std::memory_order_relaxed), te);
    const int loopLength = le - ls;
    const bool loopValid = loopMode && loopLength >= 16;
    // The crossfade blends the end of the loop with audio just before the loop start.
    const double xf = loopValid ? juce::jmin ((double) crossfadeMs->get() * 0.001 * s.sourceRate,
                                              (double) ls, loopLength * 0.5)
                                : 0.0;
    const double xfStart = le - xf;
    const float norm = normalize->get() ? normalizeGain.load (std::memory_order_relaxed) : 1.0f;
    const float killStep = (float) (1.0 / juce::jmax (1.0, hostRate * 0.004));   // 4 ms fade when choked

    float* outL = out.getWritePointer (0);
    float* outR = out.getNumChannels() > 1 ? out.getWritePointer (1) : nullptr;
    const float* srcL = s.audio.getReadPointer (0);
    const float* srcR = s.audio.getReadPointer (srcChannels > 1 ? 1 : 0);

    for (auto& v : voices)
    {
        if (! v.isActive())
            continue;

        for (int i = start; i < start + num; ++i)
        {
            if (loopValid && v.position >= le)
                v.position -= loopLength;

            if (v.position >= te)
            {
                v.note = -1;
                break;
            }

            if (v.glideStep > 0.0)
            {
                if (std::abs (v.targetSemis - v.semis) <= v.glideStep)
                {
                    v.semis = v.targetSemis;
                    v.glideStep = 0.0;
                }
                else
                {
                    v.semis += v.targetSemis > v.semis ? v.glideStep : -v.glideStep;
                }
                updateRatio (v);
            }

            const int idx = (int) v.position;
            const float frac = (float) (v.position - idx);
            float l = hermite (srcL, idx, frac);
            float r = hermite (srcR, idx, frac);

            if (loopValid && xf > 0.0 && v.position >= xfStart)
            {
                const float t = (float) ((v.position - xfStart) / xf);
                const float fadeOutGain = std::cos (t * juce::MathConstants<float>::halfPi);
                const float fadeInGain  = std::sin (t * juce::MathConstants<float>::halfPi);
                const double back = v.position - loopLength;
                const int bi = juce::jmax (0, (int) back);
                const float bf = (float) (back - bi);
                l = l * fadeOutGain + hermite (srcL, bi, bf) * fadeInGain;
                r = r * fadeOutGain + hermite (srcR, bi, bf) * fadeInGain;
            }

            float g = v.envelope.getNextSample() * v.gain * norm;
            // Short fades at the start and end points stop clicks when trimming mid-waveform.
            if (fadeIn > 0.0 && v.position - ts < fadeIn)
                g *= (float) juce::jmax (0.0, (v.position - ts) / fadeIn);
            if (fadeOut > 0.0 && ! loopValid && te - v.position < fadeOut)
                g *= (float) juce::jmax (0.0, (te - v.position) / fadeOut);
            if (v.dying)
            {
                v.killGain -= killStep;
                if (v.killGain <= 0.0f)
                {
                    v.note = -1;
                    v.dying = false;
                    break;
                }
                g *= v.killGain;
            }
            outL[i] += l * g;
            if (outR != nullptr)
                outR[i] += r * g;

            v.position += v.ratio * bendRatio;

            if (! v.envelope.isActive())
            {
                v.note = -1;
                break;
            }
        }
    }
}

//==============================================================================
void SamplerInstrument::getStateInformation (juce::MemoryBlock& dest)
{
    juce::XmlElement xml ("PATCHED_SAMPLER");
    xml.setAttribute ("version", 1);
    for (auto* p : getParameters())
        if (auto* withId = dynamic_cast<juce::HostedAudioProcessorParameter*> (p))
            xml.setAttribute (withId->getParameterID(), (double) p->getValue());
    xml.setAttribute ("sampleFile", sampleFile.getFullPathName());
    xml.setAttribute ("sampleName", sampleName);
    xml.setAttribute ("loopStart", loopStart.load());
    xml.setAttribute ("loopEnd", loopEnd.load());
    xml.setAttribute ("trimStart", trimStart.load());
    xml.setAttribute ("trimEnd", trimEnd.load());
    copyXmlToBinary (xml, dest);
}

void SamplerInstrument::setStateInformation (const void* data, int size)
{
    auto xml = getXmlFromBinary (data, size);
    if (xml == nullptr || ! xml->hasTagName ("PATCHED_SAMPLER"))
        return;

    auto file = juce::File (xml->getStringAttribute ("sampleFile"));
    // A preset made on another computer: look for its sample in this library's Samples folder.
    if (! file.existsAsFile() && file.getFileName().isNotEmpty())
        if (auto local = PresetLibrary::defaultRoot().getChildFile ("Samples").getChildFile (file.getFileName()); local.existsAsFile())
            file = local;
    if (file == sampleFile && hasSample())
    {
        // Same sample already loaded (e.g. undoing a knob move): keep it.
    }
    else if (file.existsAsFile())
    {
        juce::AudioFormatManager formats;
        formats.registerBasicFormats();
        if (std::unique_ptr<juce::AudioFormatReader> reader { formats.createReaderFor (file) })
        {
            const int length = (int) juce::jmin (reader->lengthInSamples, (juce::int64) (reader->sampleRate * 300.0));
            const int channels = (int) juce::jlimit (1u, 2u, reader->numChannels);
            juce::AudioBuffer<float> audio (channels, length);
            reader->read (&audio, 0, length, 0, true, channels > 1);
            setSample (std::move (audio), reader->sampleRate, file.getFileNameWithoutExtension(), file, false);
            analysisText.clear();
        }
    }
    else if (xml->getStringAttribute ("sampleFile").isNotEmpty())
    {
        clearSample();
        sampleFile = file;
        sampleName = xml->getStringAttribute ("sampleName");
        analysisText = "Sample file missing: " + file.getFullPathName();
    }

    // Parameters after the sample, so saved settings win over fresh analysis.
    for (auto* p : getParameters())
        if (auto* withId = dynamic_cast<juce::HostedAudioProcessorParameter*> (p))
            if (xml->hasAttribute (withId->getParameterID()))
                p->setValueNotifyingHost ((float) xml->getDoubleAttribute (withId->getParameterID()));

    syncReverse();
    if (hasSample())
    {
        setTrim (xml->getIntAttribute ("trimStart", 0), xml->getIntAttribute ("trimEnd", getSampleLength()));
        setLoop (xml->getIntAttribute ("loopStart"), xml->getIntAttribute ("loopEnd", getSampleLength()));
    }
    ++changeCount;
}

} // namespace patched

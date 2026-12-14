#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include "SamplerEnvelope.h"
#include "SampleAnalysis.h"

namespace patched
{

/** Shared by every sampler rack in one PATCHED instance: a note in cut group N
    stops the notes of every other sampler in group N (open and closed hi-hats).
    Lock-free; written and read on the audio thread. */
struct CutGroupBus
{
    static constexpr int numGroups = 16;
    std::array<std::atomic<juce::uint32>, numGroups + 1> generation {};
    std::array<std::atomic<const void*>, numGroups + 1> lastSource {};
};

/** PATCHED's own sampler, hosted in a rack exactly like a third-party plugin.

    One sample per rack, played chromatically from its root note. Full AHDSR per
    voice; play modes One-shot (plays to the end), Gate (release on key up) and
    Loop (loops between the loop points while held, with a crossfade).

    Threading: load/setLoop/analysis on the message thread; processBlock on the
    audio thread. A sample swap uses a try-lock, so the audio thread never waits.
*/
class SamplerInstrument : public juce::AudioPluginInstance,
                          private juce::AudioProcessorParameter::Listener,
                          private juce::AsyncUpdater
{
public:
    static constexpr const char* formatName = "PATCHED";
    static constexpr const char* identifier = "patched.sampler";
    static constexpr int maxVoices = 32;

    enum class Mode { oneShot = 0, gate, loop };
    enum class VoiceMode { poly = 0, mono, porta };
    enum class GlideMode { fixedTime = 0, fixedRate };

    SamplerInstrument();
    ~SamplerInstrument() override;

    static bool isSamplerDescription (const juce::PluginDescription&);
    static juce::PluginDescription makeDescription();

    /** Set by the plugin UI so the engine code has no UI dependency. A plain function
        pointer, so it is constant-initialised and safe from static-init order. */
    using EditorFactory = juce::AudioProcessorEditor* (*) (SamplerInstrument&);
    static inline EditorFactory editorFactory = nullptr;

    //==============================================================================
    /** Loads an audio file, detects the root note and, for sustained sounds, a loop. */
    bool loadSample (const juce::File&, juce::String& error);
    /** For tests and drag-and-drop of in-memory audio. */
    void setSample (juce::AudioBuffer<float> audio, double sampleRate, const juce::String& name,
                    const juce::File& source = {}, bool analyse = true);
    void clearSample();
    /** Points at a copy of the same audio (e.g. in the preset library) without reloading. */
    void relinkSampleFile (const juce::File& f)           { sampleFile = f; }

    bool hasSample() const noexcept                       { return sampleLength.load() > 0; }
    juce::String getSampleName() const                    { return sampleName; }
    juce::File getSampleFile() const                      { return sampleFile; }
    int getSampleLength() const noexcept                  { return sampleLength.load(); }
    double getSampleRateOfSample() const noexcept         { return sampleSourceRate; }
    const std::vector<std::pair<float, float>>& getOverview() const noexcept { return overviewPeaks; }
    juce::String getAnalysisText() const                  { return analysisText; }

    /** Smart Loop: finds and applies the best loop; returns false if none was found. */
    bool smartLoop();
    void setLoop (int start, int end);
    /** Sample start and end (the part that plays), with fades at both ends. */
    void setTrim (int start, int end);
    int getTrimStart() const noexcept                     { return trimStart.load(); }
    int getTrimEnd() const noexcept                       { return trimEnd.load(); }
    int getLoopStart() const noexcept                     { return loopStart.load(); }
    int getLoopEnd() const noexcept                       { return loopEnd.load(); }
    /** Re-detects the root note from the name, then the audio. */
    void detectRoot();

    /** Current play positions (0..1 of the sample) of up to 8 voices, for the UI. */
    int getPlayPositions (float* positions, int max) const noexcept;

    /** Undo support: the rack sets these. beginEdit/endEdit bracket one user edit. */
    std::function<std::unique_ptr<juce::XmlElement>()> snapshotForUndo;
    std::function<void (const juce::String&, std::unique_ptr<juce::XmlElement>)> recordUndo;
    void beginEdit (const juce::String& name);
    void endEdit();

    /** Makes the loaded audio match the Reverse switch now, mirroring start/end and loop.
        Happens by itself shortly after the switch changes. */
    void syncReverse();

    /** Cut groups reach across racks through this; the processor sets it. */
    void setCutGroupBus (std::shared_ptr<CutGroupBus> bus)   { cutBus = std::move (bus); }

    /** Number of voices sounding (not counting ones fading out), for tests and meters. */
    int getNumSoundingVoices() const noexcept             { return soundingVoices.load(); }

    /** Bumped whenever the sample, loop or analysis changes, so views can refresh. */
    int getChangeCount() const noexcept                   { return changeCount.load(); }

    // Parameters (also reachable through getParameters()).
    juce::AudioParameterFloat* attack;
    juce::AudioParameterFloat* hold;
    juce::AudioParameterFloat* decay;
    juce::AudioParameterFloat* sustain;
    juce::AudioParameterFloat* release;
    juce::AudioParameterInt*   rootNote;
    juce::AudioParameterInt*   transpose;
    juce::AudioParameterFloat* fineTune;     // cents
    juce::AudioParameterChoice* mode;
    juce::AudioParameterFloat* crossfadeMs;
    juce::AudioParameterFloat* velocityAmount;   // 0..1
    juce::AudioParameterFloat* level;            // dB
    juce::AudioParameterInt*   bendRange;        // semitones, each way
    juce::AudioParameterFloat* fadeInMs;
    juce::AudioParameterFloat* fadeOutMs;
    juce::AudioParameterFloat* pan;              // -1..1
    juce::AudioParameterChoice* voiceMode;       // Poly / Mono / Porta
    juce::AudioParameterInt*   maxPolyphony;
    juce::AudioParameterFloat* slide;            // glide time (or time per octave)
    juce::AudioParameterChoice* glideMode;       // fixed time / fixed rate
    juce::AudioParameterBool*  legatoOnly;       // glide only while another key is held
    juce::AudioParameterInt*   cutGroup;         // 0 = off
    juce::AudioParameterBool*  cutSelf;          // a new note stops this rack's previous notes
    juce::AudioParameterBool*  reverse;
    juce::AudioParameterBool*  normalize;
    juce::AudioParameterFloat* delay;
    juce::AudioParameterFloat* attackTension;    // -1..1
    juce::AudioParameterFloat* decayTension;
    juce::AudioParameterFloat* releaseTension;
    juce::AudioParameterBool*  tempoSync = nullptr;   // envelope times in beats instead of seconds

    /** The envelope as it will play now, in seconds (tempo sync applied). */
    SamplerEnvelope::Parameters getEnvelopeParameters() const noexcept;
    /** Seconds per beat at the current tempo (the DAW's, or 120 BPM). */
    double getSecondsPerBeat() const noexcept             { return 60.0 / juce::jmax (1.0, bpm.load()); }

    //==============================================================================
    const juce::String getName() const override;
    void fillInPluginDescription (juce::PluginDescription&) const override;
    void prepareToPlay (double sampleRate, int maximumBlockSize) override;
    void releaseResources() override {}
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using juce::AudioPluginInstance::processBlock;
    double getTailLengthSeconds() const override          { return getEnvelopeParameters().release; }
    bool acceptsMidi() const override                     { return true; }
    bool producesMidi() const override                    { return false; }
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    bool hasEditor() const override                       { return editorFactory != nullptr; }
    juce::AudioProcessorEditor* createEditor() override;
    int getNumPrograms() override                         { return 1; }
    int getCurrentProgram() override                      { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override      { return {}; }
    void changeProgramName (int, const juce::String&) override {}
    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

private:
    struct Sample
    {
        juce::AudioBuffer<float> audio;   // padded with 3 extra samples for interpolation
        double sourceRate = 44100.0;
        int length = 0;
    };

    struct Voice
    {
        int note = -1;
        double position = 0.0;
        double semis = 0.0, targetSemis = 0.0, glideStep = 0.0;   // pitch relative to the root
        double ratio = 1.0;                                       // playback speed before the bend
        float gain = 1.0f;
        float killGain = 1.0f;     // ramps down when the voice is stolen or choked
        bool dying = false;
        bool held = false;
        juce::uint64 age = 0;
        SamplerEnvelope envelope;
        bool isActive() const noexcept   { return note >= 0; }
        bool isSounding() const noexcept { return note >= 0 && ! dying; }
    };

    void noteOn (int note, float velocity) noexcept;
    void noteOff (int note) noexcept;
    Voice& startVoice (int note, float velocity, double fromSemis, bool glide) noexcept;
    void stopNote (int note) noexcept;
    void killVoice (Voice&) noexcept;
    void chokeAll() noexcept;
    void setGlideTarget (Voice&, double target) noexcept;
    double semisFor (int note) const noexcept;
    void updateRatio (Voice&) const noexcept;
    Voice* newestSoundingVoice() noexcept;
    void pushHeld (int note) noexcept;
    void removeHeld (int note) noexcept;
    void checkCutGroup() noexcept;

    void handleAsyncUpdate() override   { syncReverse(); }
    void renderVoices (juce::AudioBuffer<float>&, int start, int num) noexcept;
    void installSample (std::unique_ptr<Sample>);
    void analyse (bool keepLoop);

    void parameterValueChanged (int index, float) override;
    void parameterGestureChanged (int index, bool starting) override;
    std::unique_ptr<juce::XmlElement> pendingUndo;
    juce::String pendingUndoName;
    int editDepth = 0;

    std::unique_ptr<Sample> sample;
    juce::SpinLock sampleLock;
    std::array<Voice, maxVoices> voices;
    juce::uint64 voiceCounter = 0;
    bool sustainDown = false;
    double bendRatio = 1.0;   // from the pitch wheel
    std::array<int, 16> heldNotes {};   // keys down, oldest first (for mono)
    int numHeld = 0;
    double lastSemis = 0.0;             // pitch of the last note, for portamento
    bool hasLastNote = false;
    std::shared_ptr<CutGroupBus> cutBus;
    juce::uint32 seenCutGeneration = 0;
    int seenCutGroup = 0;
    bool appliedReverse = false;
    std::atomic<float> normalizeGain { 1.0f };
    std::atomic<int> soundingVoices { 0 };
    std::atomic<double> bpm { 120.0 };
    std::array<bool, 128> sustainedNotes {};
    double hostRate = 44100.0;

    std::atomic<int> sampleLength { 0 };
    std::atomic<int> loopStart { 0 }, loopEnd { 0 };
    std::atomic<int> trimStart { 0 }, trimEnd { 0 };
    std::atomic<int> changeCount { 0 };
    std::array<std::atomic<float>, 8> shownPositions;

    juce::String sampleName, analysisText;
    juce::File sampleFile;
    double sampleSourceRate = 44100.0;
    std::vector<std::pair<float, float>> overviewPeaks;
    double detectedPeriod = 0.0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SamplerInstrument)
};

} // namespace patched

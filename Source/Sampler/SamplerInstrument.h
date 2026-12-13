#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_formats/juce_audio_formats.h>
#include "Engine/Ahdsr.h"
#include "SampleAnalysis.h"

namespace patched
{

/** PATCHED's own sampler, hosted in a rack exactly like a third-party plugin.

    One sample per rack, played chromatically from its root note. Full AHDSR per
    voice; play modes One-shot (plays to the end), Gate (release on key up) and
    Loop (loops between the loop points while held, with a crossfade).

    Threading: load/setLoop/analysis on the message thread; processBlock on the
    audio thread. A sample swap uses a try-lock, so the audio thread never waits.
*/
class SamplerInstrument : public juce::AudioPluginInstance,
                          private juce::AudioProcessorParameter::Listener
{
public:
    static constexpr const char* formatName = "PATCHED";
    static constexpr const char* identifier = "patched.sampler";
    static constexpr int maxVoices = 32;

    enum class Mode { oneShot = 0, gate, loop };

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

    //==============================================================================
    const juce::String getName() const override;
    void fillInPluginDescription (juce::PluginDescription&) const override;
    void prepareToPlay (double sampleRate, int maximumBlockSize) override;
    void releaseResources() override {}
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using juce::AudioPluginInstance::processBlock;
    double getTailLengthSeconds() const override          { return release->get(); }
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
        double increment = 1.0;
        float gain = 1.0f;
        bool held = false;
        bool looping = false;
        juce::uint64 age = 0;
        Ahdsr envelope;
        bool isActive() const noexcept   { return note >= 0; }
    };

    void startVoice (int note, float velocity) noexcept;
    void stopNote (int note) noexcept;
    void renderVoices (juce::AudioBuffer<float>&, int start, int num) noexcept;
    void installSample (std::unique_ptr<Sample>);
    void analyse (bool keepLoop);

    void parameterValueChanged (int, float) override {}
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

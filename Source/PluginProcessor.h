#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_utils/juce_audio_utils.h>
#include "Engine/RackEngine.h"
#include "Hosting/PluginHost.h"

namespace patched
{

class PatchedProcessor : public juce::AudioProcessor
{
public:
    PatchedProcessor();
    ~PatchedProcessor() override;

    //==============================================================================
    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override                    { return true; }

    const juce::String getName() const override        { return "PATCHED"; }
    bool acceptsMidi() const override                  { return true; }
    bool producesMidi() const override                 { return false; }
    bool isMidiEffect() const override                 { return false; }
    double getTailLengthSeconds() const override       { return 0.0; }

    int getNumPrograms() override                      { return 1; }
    int getCurrentProgram() override                   { return 0; }
    void setCurrentProgram (int) override              {}
    const juce::String getProgramName (int) override   { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    //==============================================================================
    // Rack operations, message thread only.
    using LoadCallback = std::function<void (const juce::String& error)>;

    void loadPluginIntoSlot (int slot, const juce::PluginDescription&, LoadCallback onDone = {});
    void clearSlot (int slot);

    std::unique_ptr<juce::XmlElement> createRackXml();
    void restoreRackXml (const juce::XmlElement&);

    bool saveRackPreset (const juce::File&);
    bool loadRackPreset (const juce::File&);

    struct Listener
    {
        virtual ~Listener() = default;
        /** Close anything that refers to this slot's plugin (its editor window, for example). */
        virtual void slotAboutToChange (int /*slot*/) {}
        virtual void slotChanged (int /*slot*/) {}
    };

    void addRackListener (Listener* l)  { listeners.add (l); }
    void removeRackListener (Listener* l){ listeners.remove (l); }

    //==============================================================================
    juce::AudioProcessorValueTreeState& getParameters() noexcept   { return parameters; }
    RackEngine& getEngine() noexcept                               { return engine; }
    PluginHost& getHost() noexcept                                 { return host; }
    juce::MidiKeyboardState& getKeyboardState() noexcept           { return keyboardState; }

    /** For the on-screen pitch and mod wheels. Thread safe. */
    void addUiMidi (const juce::MidiMessage& m);

private:
    void installPlugin (int slot, std::unique_ptr<juce::AudioPluginInstance>);
    void loadPluginIntoSlot (int slot, const juce::PluginDescription&, juce::MemoryBlock state,
                             std::unique_ptr<juce::XmlElement> fallbackXml, LoadCallback onDone);

    juce::AudioProcessorValueTreeState parameters;
    RackEngine engine;
    PluginHost host;

    juce::MidiKeyboardState keyboardState;
    juce::MidiMessageCollector uiMidi;
    juce::MidiBuffer uiMidiBlock;

    /** Held while a slot's plugin is swapped or its state is read. Never taken on the audio thread. */
    juce::CriticalSection slotStructureLock;

    /** Bumped on every load or clear, so a slow async load cannot overwrite a newer choice. */
    std::array<int, RackEngine::numSlots> loadGeneration {};

    juce::ListenerList<Listener> listeners;

    /** Async callbacks hold a weak_ptr to this, so they do nothing once PATCHED is gone. */
    std::shared_ptr<int> lifetimeToken = std::make_shared<int> (0);

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PatchedProcessor)
};

} // namespace patched

#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_utils/juce_audio_utils.h>
#include <map>
#include "State/RackState.h"
#include "State/PresetLibrary.h"
#include "Engine/RackEngine.h"
#include "Engine/Modulation.h"
#include "Hosting/PluginHost.h"
#include "Sampler/SamplerInstrument.h"

namespace patched
{

class PatchedProcessor : public juce::AudioProcessor,
                         private juce::AudioProcessorParameter::Listener,
                         private juce::AsyncUpdater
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

    /** Turns the slot into a sampler rack (if it isn't one) and loads the file into it.
        An empty file just makes an empty sampler rack. */
    void loadSampleIntoSlot (int slot, const juce::File&, LoadCallback onDone = {});

    /** Modulation id of an insert's dry/wet ("fx<chain>_<slot>_mix"), empty if unknown. */
    juce::String getInsertMixId (const InsertSlot*) const;
    /** Which chain and display position an insert mix id refers to (for labels). */
    bool findInsertForMixId (const juce::String& id, int& chainId, int& position);
    class SamplerInstrument* getSampler (int slot) const;

    std::unique_ptr<juce::XmlElement> createRackXml();
    void restoreRackXml (const juce::XmlElement&);

    bool saveRackPreset (const juce::File&);
    bool loadRackPreset (const juce::File&);

    //==============================================================================
    // Preset library, message thread only.
    PresetLibrary& getPresetLibrary();
    juce::String savePresetAs (const juce::String& name, const juce::String& folder, const juce::StringArray& tags);
    bool overwritePreset (const juce::String& path);
    bool loadPreset (const juce::String& path);
    /** Loads the next (+1) or previous (-1) preset in library order, optionally only within the given list. */
    bool stepPreset (int delta, const juce::StringArray& withinPaths = {});
    const juce::String& getCurrentPresetPath() const noexcept   { return currentPresetPath; }
    juce::String getCurrentPresetName() const;
    /** Points the "loaded preset" at another file without reloading (after a rename or move). */
    void setCurrentPreset (const juce::String& path);
    /** Sample files the current rack uses. */
    juce::StringArray getSamplesInUse() const;
    /** Copies the rack's samples into the preset library and points the samplers at the copies. */
    void bringSamplesIntoLibrary();
    /** Tells listeners the library changed (renames, tags, folders...). */
    void notifyPresetsChanged();

    //==============================================================================
    // Racks shown in the UI, in display order. Display order does not change the sound:
    // racks play side by side.
    juce::Array<int> getRackOrder() const;
    /** Shows a new empty rack. Returns its slot, or -1 if all slots are in use. */
    int addRack();
    /** Removes a rack and keeps what is needed to undo it. */
    void removeRack (int slot);
    bool canUndoRemove() const noexcept    { return lastRemoved != nullptr; }
    int getRemovalCount() const noexcept   { return removalCount; }
    juce::String getUndoRemoveName() const;
    void undoRemove();
    void moveRack (int slot, int newDisplayIndex);

    //==============================================================================
    // Undo / redo (message thread). Knob moves are recorded from their drag gestures,
    // plugin/sample/effect/LFO changes from snapshots of just what changed.
    juce::UndoManager& getUndoManager() noexcept   { return undoManager; }
    /** Records a step that has already happened; undoFn/redoFn reverse and repeat it. */
    void recordAction (const juce::String& name, std::function<void()> undoFn, std::function<void()> redoFn);
    void beginUndoStep (const juce::String& name = {})   { undoManager.beginNewTransaction (name); }
    bool undo();
    bool redo();
    /** Runs `change` on a slot's instrument and records it as one undo step. */
    void performSlotChange (int slot, const juce::String& name, std::function<void()> change);

    /** Loads a .vstpreset / .fxp / .fst into a rack's plugin or an insert's effect (with undo). */
    bool loadStateFileIntoSlot (int slot, const juce::File&, juce::String& message);
    bool loadStateFileIntoInsert (int chainId, int position, const juce::File&, juce::String& message);
    /** Loads every plugin saved in an FL .fst (a whole mixer track, or one effect) into
        empty inserts of the chain, each with its saved settings. Starts at `position` if
        that insert is empty, else uses the first empty ones. */
    bool loadFstIntoChain (int chainId, int position, const juce::File&, juce::String& message);
    /** Records a sampler edit that already happened (state before it given). */
    void recordSamplerEdit (int slot, const juce::String& name, std::unique_ptr<juce::XmlElement> before);
    std::unique_ptr<juce::XmlElement> snapshotSlot (int slot);

    //==============================================================================
    // Effects. Chain ids: 0..15 rack channels, 100 + bus for buses A-D, 200 for the master.
    EffectChain* getChain (int chainId) noexcept;
    void loadEffect (int chainId, int position, const juce::PluginDescription&, LoadCallback onDone = {});
    void clearEffect (int chainId, int position);
    void clearChain (int chainId);
    void moveEffect (int chainId, int from, int to);
    void setChainParallel (int chainId, bool parallel);
    /** Removes every effect from a strip in one undo step. Each plugin's window closes
        first and plugins are unloaded one at a time, each with its audio paused. */
    void clearAllEffects (int chainId);
    /** Removes several racks in one undo step (Ctrl+Z brings them all back). */
    void removeRacks (const juce::Array<int>& slots);

    /** Turns all of a strip's effects off or on together (undoable). */
    void setChainBypassed (int chainId, bool bypassed);

    /** Resets a slot's parameters to their defaults. */
    void resetSlotParameters (int slot);

    //==============================================================================
    // What the audio thread saw on the incoming MIDI, for the UI.
    struct MidiActivity
    {
        std::atomic<int> pitchWheel { 8192 };      // 0..16383
        std::atomic<int> modWheel { 0 };           // 0..127
        std::atomic<juce::uint32> wheelCounter { 0 };
        std::atomic<int> lastNoteOn { -1 };
        std::atomic<juce::uint32> noteOnCounter { 0 };
    };
    MidiActivity& getMidiActivity() noexcept   { return midiActivity; }

    struct Listener
    {
        virtual ~Listener() = default;
        /** Close anything that refers to this slot's plugin (its editor window, for example). */
        virtual void slotAboutToChange (int /*slot*/) {}
        virtual void slotChanged (int /*slot*/) {}
        virtual void rackListChanged() {}
        /** Close the editor window of this insert before its plugin is replaced. */
        virtual void insertAboutToChange (InsertSlot*) {}
        virtual void effectsChanged (int /*chainId*/) {}
        virtual void modulationChanged() {}
        virtual void presetsChanged() {}
    };

    void addRackListener (Listener* l)  { listeners.add (l); }
    void removeRackListener (Listener* l){ listeners.remove (l); }

    //==============================================================================
    juce::AudioProcessorValueTreeState& getParameters() noexcept   { return parameters; }
    RackEngine& getEngine() noexcept                               { return engine; }
    ModulationEngine& getModulation() noexcept                     { return modulation; }

    /** Assign an LFO to a parameter (from a drag onto a knob). */
    void assignLfo (int lfo, const juce::String& parameterId);
    void removeModulation (int assignmentIndex);
    void setModulationDepth (int assignmentIndex, float depth);
    PluginHost& getHost() noexcept                                 { return host; }
    juce::MidiKeyboardState& getKeyboardState() noexcept           { return keyboardState; }

    /** The remembered window position of a loaded plugin (rack or effect), or null. Message thread. */
    juce::String* findWindowBounds (const juce::AudioProcessor* plugin);

    /** For the on-screen pitch and mod wheels. Thread safe. */
    void addUiMidi (const juce::MidiMessage& m);

private:
    /** Tells the host how late PATCHED's output is, so it can line PATCHED up with other tracks. */
    void handleAsyncUpdate() override;
    int reportedLatency = 0;   // audio thread's copy of what was last asked for

    juce::UndoManager undoManager { 0, 100 };
    bool applyingUndo = false;
    std::map<juce::AudioProcessorParameter*, float> gestureStartValues;
    void parameterValueChanged (int, float) override {}
    void parameterGestureChanged (int parameterIndex, bool starting) override;
    void applySlotSnapshot (int slot, const juce::XmlElement* xml);
    std::unique_ptr<juce::XmlElement> snapshotChain (int chainId);
    void applyChainSnapshot (int chainId, const juce::XmlElement* xml);
    void recordChainChange (int chainId, const juce::String& name, std::unique_ptr<juce::XmlElement> before);
    void recordModulationChange (const juce::String& name, std::vector<ModulationEngine::AssignmentInfo> before);
    void applyModulationSnapshot (const std::vector<ModulationEngine::AssignmentInfo>&);
    std::vector<ModulationEngine::AssignmentInfo> snapshotModulation() const;
    void clearEffectInternal (int chainId, int position);

    void installPlugin (int slot, std::unique_ptr<juce::AudioPluginInstance>);
    void loadPluginIntoSlot (int slot, const juce::PluginDescription&, juce::MemoryBlock state,
                             std::unique_ptr<juce::XmlElement> fallbackXml, LoadCallback onDone);

    juce::AudioProcessorValueTreeState parameters;
    /** Passes the DAW's play head (tempo, transport) on to every hosted plugin. */
    struct ForwardingPlayHead : public juce::AudioPlayHead
    {
        std::atomic<juce::AudioPlayHead*> source { nullptr };
        juce::Optional<PositionInfo> getPosition() const override
        {
            if (auto* s = source.load (std::memory_order_relaxed))
                return s->getPosition();
            return {};
        }
    };
    ForwardingPlayHead hostPlayHead;   // declared before the engine, so it outlives the plugins

    RackEngine engine;
    std::shared_ptr<CutGroupBus> cutGroups = std::make_shared<CutGroupBus>();
    ModulationEngine modulation;
    PluginHost host;

    juce::MidiKeyboardState keyboardState;
    juce::MidiMessageCollector uiMidi;
    juce::MidiBuffer uiMidiBlock;

    /** Held while a slot's plugin is swapped or its state is read. Never taken on the audio thread. */
    juce::CriticalSection slotStructureLock;

    /** Bumped on every load or clear, so a slow async load cannot overwrite a newer choice. */
    std::array<int, RackEngine::numSlots> loadGeneration {};

    juce::ListenerList<Listener> listeners;

    // Insert dry/wet knobs as modulation targets. Not host parameters: they live outside
    // the parameter tree, so they only exist for the LFOs to address.
    std::vector<std::unique_ptr<juce::AudioParameterFloat>> insertMixParams;
    std::map<const InsertSlot*, juce::String> insertMixIds;

    std::unique_ptr<PresetLibrary> presetLibrary;
    juce::String currentPresetPath;

    void setRackOrder (const juce::Array<int>&);
    void installEffect (int chainId, InsertSlot&, std::unique_ptr<juce::AudioPluginInstance>);
    void loadEffectInternal (int chainId, int position, const juce::PluginDescription&, juce::MemoryBlock state,
                             std::unique_ptr<juce::XmlElement> fallbackXml, LoadCallback onDone,
                             std::function<void (juce::AudioPluginInstance&)> beforeInstall = {});
    void restoreChain (int targetChainId, const juce::XmlElement& chainXml);
    std::map<InsertSlot*, int> insertGeneration;
    /** Returns true if the block holds a note-on. */
    bool scanIncomingMidi (const juce::MidiBuffer&) noexcept;

    struct RemovedRack
    {
        int slot = -1, displayIndex = 0;
        juce::String name;
        std::unique_ptr<juce::XmlElement> slotXml;
        juce::NamedValueSet parameterValues;
        std::unique_ptr<juce::XmlElement> chainXml;
        std::vector<ModulationEngine::AssignmentInfo> modulations;
    };
    std::shared_ptr<RemovedRack> lastRemoved;
    std::shared_ptr<RemovedRack> removeRackInternal (int slot);
    int restoreRemovedRack (const RemovedRack&);   // returns the slot it went back into
    int removalCount = 0;
    MidiActivity midiActivity;

    /** Async callbacks hold a weak_ptr to this, so they do nothing once PATCHED is gone. */
    std::shared_ptr<int> lifetimeToken = std::make_shared<int> (0);

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PatchedProcessor)
};

} // namespace patched

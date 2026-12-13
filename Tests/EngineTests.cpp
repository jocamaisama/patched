#include <juce_audio_processors/juce_audio_processors.h>
#include "Engine/Ahdsr.h"
#include "Engine/LayerRouter.h"
#include "Engine/Modulation.h"
#include "Engine/RackEngine.h"
#include "State/RackState.h"
#include "State/PresetLibrary.h"
#include "Parameters.h"

using namespace patched;

namespace
{
    /** Plain atomics standing in for the plugin's parameters. */
    struct TestSlotValues
    {
        std::atomic<float> gainDb { 0 }, pan { 0 }, mute { 0 }, solo { 0 },
                           keyLow { 0 }, keyHigh { 127 }, envOn { 0 }, attack { 0.01f }, release { 0.1f },
                           toMaster { 1 }, sA { -60 }, sB { -60 }, sC { -60 }, sD { -60 };

        SlotParams bind()
        {
            return { &gainDb, &pan, &mute, &solo, &keyLow, &keyHigh, &envOn, &attack, &release,
                     &toMaster, { &sA, &sB, &sC, &sD } };
        }
    };

    int countNoteOns (const juce::MidiBuffer& b)
    {
        int n = 0;
        for (const auto m : b)
            n += m.getMessage().isNoteOn() ? 1 : 0;
        return n;
    }
}

//==============================================================================
struct AhdsrTests : juce::UnitTest
{
    AhdsrTests() : juce::UnitTest ("AHDSR envelope", "PATCHED") {}

    void runTest() override
    {
        Ahdsr env;
        env.setSampleRate (1000.0);
        env.setParameters ({ 0.01f, 0.005f, 0.01f, 0.5f, 0.02f }); // 10 ms attack at 1 kHz = 10 samples

        beginTest ("Idle until note on");
        expectEquals (env.getNextSample(), 0.0f);
        expect (! env.isActive());

        beginTest ("Attack reaches full level, then holds");
        env.noteOn();
        for (int i = 0; i < 11; ++i) env.getNextSample(); // 10 steps of 0.1, plus one for rounding
        expectWithinAbsoluteError (env.getLevel(), 1.0f, 1.0e-4f);
        expect (env.getStage() == Ahdsr::Stage::hold);
        for (int i = 0; i < 5; ++i) env.getNextSample();
        expect (env.getStage() == Ahdsr::Stage::decay);

        beginTest ("Decay settles at sustain");
        for (int i = 0; i < 20; ++i) env.getNextSample();
        expect (env.getStage() == Ahdsr::Stage::sustain);
        expectWithinAbsoluteError (env.getLevel(), 0.5f, 1.0e-4f);

        beginTest ("Release returns to idle");
        env.noteOff();
        for (int i = 0; i < 25; ++i) env.getNextSample();
        expect (! env.isActive());
        expectEquals (env.getLevel(), 0.0f);
    }
};

//==============================================================================
struct LayerRouterTests : juce::UnitTest
{
    LayerRouterTests() : juce::UnitTest ("Layer router", "PATCHED") {}

    void runTest() override
    {
        constexpr LayerRouter::SlotMask slots013 = 0b1011;

        beginTest ("Layer all sends a note to every eligible slot");
        {
            LayerRouter r;
            expectEquals ((int) r.noteOn (1, 60, slots013, LayerMode::all), (int) slots013);
            expectEquals ((int) r.noteOff (1, 60), (int) slots013);
            expectEquals ((int) r.noteOff (1, 60), 0);
        }

        beginTest ("Sequential cycles through eligible slots");
        {
            LayerRouter r;
            expectEquals ((int) r.noteOn (1, 60, slots013, LayerMode::sequential), 0b0001);
            expectEquals ((int) r.noteOn (1, 61, slots013, LayerMode::sequential), 0b0010);
            expectEquals ((int) r.noteOn (1, 62, slots013, LayerMode::sequential), 0b1000);
            expectEquals ((int) r.noteOn (1, 63, slots013, LayerMode::sequential), 0b0001);
        }

        beginTest ("Note-off goes to the slot that played the note");
        {
            LayerRouter r;
            r.noteOn (1, 60, slots013, LayerMode::sequential);
            r.noteOn (1, 64, slots013, LayerMode::sequential);
            expectEquals ((int) r.noteOff (1, 64), 0b0010);
            expectEquals ((int) r.noteOff (1, 60), 0b0001);
        }

        beginTest ("Random picks exactly one eligible slot");
        {
            LayerRouter r;
            r.setRandomSeed (42);
            for (int i = 0; i < 100; ++i)
            {
                const auto m = r.noteOn (1, i, slots013, LayerMode::random);
                expect (m != 0 && (m & ~slots013) == 0 && (m & (m - 1)) == 0);
            }
        }

        beginTest ("No eligible slots, no owners");
        {
            LayerRouter r;
            expectEquals ((int) r.noteOn (1, 60, 0, LayerMode::all), 0);
            expectEquals ((int) r.allOwners(), 0);
        }
    }
};

//==============================================================================
struct RackRoutingTests : juce::UnitTest
{
    RackRoutingTests() : juce::UnitTest ("Rack routing: key splits", "PATCHED") {}

    void runTest() override
    {
        std::array<TestSlotValues, RackEngine::numSlots> values;
        RackEngine engine;
        for (int i = 0; i < RackEngine::numSlots; ++i)
            engine.setParams (i, values[(size_t) i].bind());

        // Rack 1: bass below middle C. Rack 2: middle C and up.
        // Rack 3: a pad over C3..C5 that overlaps both.
        values[0].keyHigh = 59;
        values[1].keyLow = 60;
        values[2].keyLow = 48;  values[2].keyHigh = 72;
        for (int i = 0; i < 3; ++i)
            engine.getSlot (i).setOccupiedForTesting (true);

        beginTest ("Keyboard split");
        {
            juce::MidiBuffer in;
            in.addEvent (juce::MidiMessage::noteOn (1, 40, (juce::uint8) 100), 0);
            engine.routeMidi (in);
            expectEquals (countNoteOns (engine.getRoutedMidi (0)), 1);
            expectEquals (countNoteOns (engine.getRoutedMidi (1)), 0);
            expectEquals (countNoteOns (engine.getRoutedMidi (2)), 0);
        }

        beginTest ("Overlapping ranges layer");
        {
            juce::MidiBuffer in;
            in.addEvent (juce::MidiMessage::noteOn (1, 72, (juce::uint8) 50), 0);
            in.addEvent (juce::MidiMessage::noteOn (1, 74, (juce::uint8) 120), 10);
            engine.routeMidi (in);
            expectEquals (countNoteOns (engine.getRoutedMidi (0)), 0);
            expectEquals (countNoteOns (engine.getRoutedMidi (1)), 2);
            expectEquals (countNoteOns (engine.getRoutedMidi (2)), 1);
        }

        beginTest ("Reversed handles still work");
        {
            values[3].keyLow = 70; values[3].keyHigh = 50;
            engine.getSlot (3).setOccupiedForTesting (true);
            juce::MidiBuffer in;
            in.addEvent (juce::MidiMessage::noteOn (1, 60, (juce::uint8) 100), 0);
            engine.routeMidi (in);
            expectEquals (countNoteOns (engine.getRoutedMidi (3)), 1);
            engine.getSlot (3).setOccupiedForTesting (false);
        }

        beginTest ("Empty slots receive no notes");
        {
            juce::MidiBuffer in;
            in.addEvent (juce::MidiMessage::noteOn (1, 72, (juce::uint8) 50), 0);
            engine.routeMidi (in);
            for (int i = 3; i < RackEngine::numSlots; ++i)
                expectEquals (countNoteOns (engine.getRoutedMidi (i)), 0);
        }

        beginTest ("Controllers reach every slot");
        {
            juce::MidiBuffer in;
            in.addEvent (juce::MidiMessage::controllerEvent (1, 1, 64), 0);
            engine.routeMidi (in);
            for (int i = 0; i < RackEngine::numSlots; ++i)
                expectEquals (engine.getRoutedMidi (i).getNumEvents(), 1);
        }
    }
};

//==============================================================================
struct RackStateTests : juce::UnitTest
{
    RackStateTests() : juce::UnitTest ("Rack state", "PATCHED") {}

    void runTest() override
    {
        beginTest ("Saved slot XML parses back");
        juce::PluginDescription d;
        d.name = "Test Synth";
        d.pluginFormatName = "VST3";
        d.fileOrIdentifier = "/Library/Audio/Plug-Ins/VST3/TestSynth.vst3";
        d.uniqueId = 1234;
        d.isInstrument = true;

        juce::MemoryBlock state ("hello", 5);

        juce::XmlElement slots ("SLOTS");
        auto* slot = slots.createNewChildElement ("SLOT");
        slot->setAttribute ("index", 3);
        slot->setAttribute ("name", d.name);
        slot->addChildElement (d.createXml().release());
        slot->createNewChildElement ("STATE")->addTextElement (state.toBase64Encoding());

        auto parsed = RackState::parseSlotsXml (slots);
        expectEquals ((int) parsed.size(), 1);
        expectEquals (parsed[0].index, 3);
        expectEquals (parsed[0].description.name, d.name);
        expect (parsed[0].pluginState == state);

        beginTest ("A missing plugin survives a save");
        std::array<TestSlotValues, RackEngine::numSlots> values;
        RackEngine engine;
        for (int i = 0; i < RackEngine::numSlots; ++i)
            engine.setParams (i, values[(size_t) i].bind());

        engine.getSlot (3).missingPluginXml = std::move (parsed[0].originalXml);
        auto saved = RackState::createSlotsXml (engine);
        auto reparsed = RackState::parseSlotsXml (*saved);
        expectEquals ((int) reparsed.size(), 1);
        expectEquals (reparsed[0].description.fileOrIdentifier, d.fileOrIdentifier);
        expect (reparsed[0].pluginState == state);

        beginTest ("Invalid slots are skipped");
        juce::XmlElement bad ("SLOTS");
        bad.createNewChildElement ("SLOT")->setAttribute ("index", 99);
        expectEquals ((int) RackState::parseSlotsXml (bad).size(), 0);
    }
};

//==============================================================================
struct GainLawTests : juce::UnitTest
{
    GainLawTests() : juce::UnitTest ("Gain law", "PATCHED") {}

    void runTest() override
    {
        const auto r = params::gainRange();

        beginTest ("Ends of travel");
        expectEquals (r.convertFrom0to1 (0.0f), params::minGainDb);
        expectWithinAbsoluteError (r.convertFrom0to1 (1.0f), params::maxGainDb, 0.05f);

        beginTest ("0 dB sits near 63% of the travel");
        expectWithinAbsoluteError (r.convertTo0to1 (0.0f), 0.63f, 0.01f);

        beginTest ("Round trip");
        for (float db : { -40.0f, -20.0f, -6.0f, 0.0f, 6.0f })
            expectWithinAbsoluteError (r.convertFrom0to1 (r.convertTo0to1 (db)), db, 0.01f);
    }
};

//==============================================================================
struct EffectChainTests : juce::UnitTest
{
    EffectChainTests() : juce::UnitTest ("Effect chain order", "PATCHED") {}

    void runTest() override
    {
        EffectChain chain;
        std::array<InsertSlot*, EffectChain::numInserts> original;
        for (int i = 0; i < EffectChain::numInserts; ++i)
            original[(size_t) i] = &chain.getInsert (i);

        beginTest ("Move right");
        chain.moveInsert (0, 3);   // A B C D -> B C D A
        expect (&chain.getInsert (0) == original[1]);
        expect (&chain.getInsert (2) == original[3]);
        expect (&chain.getInsert (3) == original[0]);
        expect (&chain.getInsert (4) == original[4]);

        beginTest ("Move left");
        chain.moveInsert (3, 0);   // back to A B C D
        for (int i = 0; i < EffectChain::numInserts; ++i)
            expect (&chain.getInsert (i) == original[(size_t) i]);

        beginTest ("Empty chain leaves audio untouched");
        chain.prepare (44100.0, 64);
        juce::AudioBuffer<float> b (2, 64);
        for (int i = 0; i < 64; ++i) { b.setSample (0, i, 0.5f); b.setSample (1, i, -0.25f); }
        chain.process (b, 64);
        expectEquals (b.getSample (0, 10), 0.5f);
        chain.parallel = true;
        chain.process (b, 64);
        expectEquals (b.getSample (1, 10), -0.25f);
    }
};

//==============================================================================
class ModulationTests : public juce::UnitTest
{
public:
    ModulationTests() : juce::UnitTest ("Modulation", "PATCHED") {}

    void runTest() override
    {
        juce::AudioParameterFloat target { juce::ParameterID { "t", 1 }, "T", 0.0f, 1.0f, 0.5f };
        std::atomic<float> base { 0.5f };
        std::atomic<float> rate { 1.0f }, sync { 0.0f }, division { 8.0f }, shape { 4.0f }, phase { 0.0f }, retrig { 0.0f };

        patched::ModulationEngine engine;
        auto* effective = engine.addTarget (target, &base);
        engine.setLfoParams (0, { &rate, &sync, &division, &shape, &phase, &retrig });
        engine.prepare (1000.0);

        beginTest ("Unassigned target follows its knob");
        engine.process (100, nullptr, false);
        expectWithinAbsoluteError (effective->load(), 0.5f, 1.0e-6f);

        beginTest ("Square LFO at full depth swings the full range and stays in bounds");
        expect (engine.assign (0, "t", 1.0f) >= 0);
        float lo = 1.0f, hi = 0.0f;
        for (int i = 0; i < 40; ++i)
        {
            engine.process (50, nullptr, false);
            lo = juce::jmin (lo, effective->load());
            hi = juce::jmax (hi, effective->load());
        }
        expect (lo >= 0.0f && hi <= 1.0f);
        expect (hi - lo > 0.9f, "swing " + juce::String (hi - lo));

        beginTest ("Removing the assignment returns the knob to its own value");
        auto list = engine.getAssignments();
        expectEquals ((int) list.size(), 1);
        engine.removeAssignment (list.front().first);
        engine.process (100, nullptr, false);
        expectWithinAbsoluteError (effective->load(), 0.5f, 1.0e-6f);
    }
};

//==============================================================================
class PresetLibraryTests : public juce::UnitTest
{
public:
    PresetLibraryTests() : juce::UnitTest ("Preset library", "PATCHED") {}

    void runTest() override
    {
        const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory)
                             .getNonexistentChildFile ("patched-presets-test", "");
        juce::XmlElement content ("PATCHED");
        content.setAttribute ("formatVersion", 1);

        {
            patched::PresetLibrary lib (dir);

            beginTest ("Empty library");
            expect (lib.getPresets().empty());

            beginTest ("Save into folders with tags");
            const auto a = lib.save ("Warm Strings", "Pads", { "warm", "strings" }, content);
            const auto b = lib.save ("Big Piano", "", {}, content);
            const auto c = lib.save ("Bad/Name:?", "Keys/Electric", {}, content);
            expectEquals (a, juce::String ("Pads/Warm Strings.patched"));
            expectEquals (b, juce::String ("Big Piano.patched"));
            expect (c.startsWith ("Keys/Electric/"), c);
            expectEquals ((int) lib.getPresets().size(), 3);
            expect (lib.getFolders().contains ("Pads"));
            expect (lib.getFolders().contains ("Keys/Electric"));

            beginTest ("Search matches name, folder and tags; every word must match");
            const auto* warm = lib.find (a);
            expect (warm != nullptr);
            expect (patched::PresetLibrary::matches (*warm, "warm"));
            expect (patched::PresetLibrary::matches (*warm, "pads STRINGS"));
            expect (! patched::PresetLibrary::matches (*warm, "piano"));
            expect (patched::PresetLibrary::matches (*warm, ""));

            beginTest ("Favourite and tags survive rename and move");
            expect (lib.setFavourite (a, true));
            const auto moved = lib.renameOrMove (a, "Silk Strings", "Strings");
            expectEquals (moved, juce::String ("Strings/Silk Strings.patched"));
            expect (lib.find (a) == nullptr);
            expect (lib.find (moved) != nullptr && lib.find (moved)->favourite);
            expect (lib.find (moved)->tags.contains ("warm"));

            beginTest ("Rename refuses to overwrite another preset");
            expect (lib.renameOrMove (moved, "Big Piano", "").isEmpty());

            beginTest ("Tags are parsed and lower-cased");
            expect (patched::PresetLibrary::parseTags (" Pad, warm ;WARM,, ") == juce::StringArray { "pad", "warm" });
        }

        beginTest ("Index persists across sessions");
        {
            patched::PresetLibrary again (dir);
            const auto* p = again.find ("Strings/Silk Strings.patched");
            expect (p != nullptr && p->favourite && p->tags.contains ("strings"));

            beginTest ("Remove");
            expect (again.remove ("Big Piano.patched"));
            expect (again.find ("Big Piano.patched") == nullptr);
        }

        dir.deleteRecursively();
    }
};

static AhdsrTests ahdsrTests;
static EffectChainTests effectChainTests;
static GainLawTests gainLawTests;
static LayerRouterTests layerRouterTests;
static ModulationTests modulationTests;
static PresetLibraryTests presetLibraryTests;
static RackRoutingTests rackRoutingTests;
static RackStateTests rackStateTests;

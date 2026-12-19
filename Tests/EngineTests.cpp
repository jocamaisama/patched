#include <juce_audio_processors/juce_audio_processors.h>
#include "Engine/Ahdsr.h"
#include "Engine/LayerRouter.h"
#include "Engine/Modulation.h"
#include "Engine/RackEngine.h"
#include "State/RackState.h"
#include "State/PresetLibrary.h"
#include "Sampler/SamplerInstrument.h"
#include "Parameters.h"
#include "Hosting/PluginStateFiles.h"
#include "Hosting/PluginHost.h"

using namespace patched;

namespace
{
    /** Plain atomics standing in for the plugin's parameters. */
    struct TestSlotValues
    {
        std::atomic<float> gainDb { 0 }, pan { 0 }, mute { 0 }, solo { 0 },
                           keyLow { 0 }, keyHigh { 127 }, envOn { 0 }, attack { 0.01f }, release { 0.1f },
                           toMaster { 1 }, sA { -60 }, sB { -60 }, sC { -60 }, sD { -60 }, octave { 0 };

        SlotParams bind()
        {
            return { &gainDb, &pan, &mute, &solo, &keyLow, &keyHigh, &envOn, &attack, &release,
                     &toMaster, { &sA, &sB, &sC, &sD }, &octave };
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

        beginTest ("Octave shift moves notes; a held note's key-up matches even after a change");
        {
            values[0].octave = -1;
            juce::MidiBuffer in;
            in.addEvent (juce::MidiMessage::noteOn (1, 40, (juce::uint8) 100), 0);
            engine.routeMidi (in);
            int got = -1;
            for (const auto m : engine.getRoutedMidi (0))
                if (m.getMessage().isNoteOn()) got = m.getMessage().getNoteNumber();
            expectEquals (got, 28);

            values[0].octave = 2;   // changed while the key is down
            juce::MidiBuffer up;
            up.addEvent (juce::MidiMessage::noteOff (1, 40), 0);
            engine.routeMidi (up);
            for (const auto m : engine.getRoutedMidi (0))
                if (m.getMessage().isNoteOff()) got = m.getMessage().getNoteNumber();
            expectEquals (got, 28);
            values[0].octave = 0;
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
namespace
{
    /** A stand-in effect that only delays its input, reporting that delay as latency
        (like a lookahead limiter). */
    class DelayEffect : public juce::AudioPluginInstance
    {
    public:
        explicit DelayEffect (int samples)
            : AudioPluginInstance (BusesProperties().withInput ("In", juce::AudioChannelSet::stereo())
                                                    .withOutput ("Out", juce::AudioChannelSet::stereo())),
              delaySamples (samples)
        {
            setLatencySamples (samples);
        }

        void fillInPluginDescription (juce::PluginDescription& d) const override   { d.name = getName(); }
        const juce::String getName() const override              { return "Delay " + juce::String (delaySamples); }
        void prepareToPlay (double, int) override                { line.allocate (4096); }
        void releaseResources() override                         {}
        void processBlock (juce::AudioBuffer<float>& b, juce::MidiBuffer&) override
        {
            line.process (b.getWritePointer (0), b.getWritePointer (1), b.getNumSamples(), delaySamples);
        }
        using AudioProcessor::processBlock;
        double getTailLengthSeconds() const override             { return 0; }
        bool acceptsMidi() const override                        { return false; }
        bool producesMidi() const override                       { return false; }
        juce::AudioProcessorEditor* createEditor() override      { return nullptr; }
        bool hasEditor() const override                          { return false; }
        int getNumPrograms() override                            { return 1; }
        int getCurrentProgram() override                         { return 0; }
        void setCurrentProgram (int) override                    {}
        const juce::String getProgramName (int) override         { return {}; }
        void changeProgramName (int, const juce::String&) override {}
        void getStateInformation (juce::MemoryBlock&) override   {}
        void setStateInformation (const void*, int) override     {}

    private:
        const int delaySamples;
        LatencyDelay line;
    };

    /** Runs an impulse through the chain and returns where each nonzero sample came out. */
    std::vector<std::pair<int, float>> impulseResponse (EffectChain& chain, int length)
    {
        std::vector<std::pair<int, float>> hits;
        juce::AudioBuffer<float> b (2, 64);
        for (int start = 0; start < length; start += 64)
        {
            b.clear();
            if (start == 0)
                b.setSample (0, 0, 1.0f), b.setSample (1, 0, 1.0f);
            chain.process (b, 64);
            for (int i = 0; i < 64; ++i)
                if (std::abs (b.getSample (0, i)) > 1.0e-6f)
                    hits.emplace_back (start + i, b.getSample (0, i));
        }
        return hits;
    }
}

struct LatencyTests : juce::UnitTest
{
    LatencyTests() : juce::UnitTest ("Latency compensation", "PATCHED") {}

    void runTest() override
    {
        beginTest ("Delay line delays by the asked amount and clears on change");
        {
            LatencyDelay d;
            d.allocate (100);
            std::array<float, 8> l {}, r {};
            l[0] = 1.0f; r[1] = 2.0f;
            d.process (l.data(), r.data(), 8, 3);
            expectEquals (l[3], 1.0f);
            expectEquals (r[4], 2.0f);
            expectEquals (l[0], 0.0f);
        }

        beginTest ("Series chain latency is the sum");
        {
            EffectChain chain;
            chain.prepare (44100.0, 64);
            chain.getInsert (0).setPlugin (std::make_unique<DelayEffect> (100));
            chain.getInsert (1).setPlugin (std::make_unique<DelayEffect> (50));
            expectEquals (chain.getLatency(), 150);
            auto hits = impulseResponse (chain, 512);
            expect (hits.size() == 1 && hits[0].first == 150);

            chain.getInsert (1).bypassed = true;
            expectEquals (chain.getLatency(), 100);
        }

        beginTest ("Wet/dry keeps the dry half in time with the wet half");
        {
            EffectChain chain;
            chain.prepare (44100.0, 64);
            chain.getInsert (0).setPlugin (std::make_unique<DelayEffect> (100));
            chain.getInsert (0).mix = 0.5f;
            auto hits = impulseResponse (chain, 512);
            expect (hits.size() == 1, "one echo-free impulse");
            expect (! hits.empty() && hits[0].first == 100 && std::abs (hits[0].second - 1.0f) < 1.0e-5f);
        }

        beginTest ("Strip bypass turns every effect off at once and adds no delay");
        {
            EffectChain chain;
            chain.prepare (44100.0, 64);
            chain.getInsert (0).setPlugin (std::make_unique<DelayEffect> (100));
            chain.getInsert (3).setPlugin (std::make_unique<DelayEffect> (20));
            chain.bypassed = true;
            expectEquals (chain.getLatency(), 0);
            auto hits = impulseResponse (chain, 512);
            expect (hits.size() == 1 && hits[0].first == 0);
            chain.bypassed = false;
            expectEquals (chain.getLatency(), 120);
        }

        beginTest ("Parallel branches line up with the slowest");
        {
            EffectChain chain;
            chain.prepare (44100.0, 64);
            chain.parallel = true;
            chain.getInsert (0).setPlugin (std::make_unique<DelayEffect> (30));
            chain.getInsert (1).setPlugin (std::make_unique<DelayEffect> (200));
            expectEquals (chain.getLatency(), 200);
            auto hits = impulseResponse (chain, 512);
            expect (hits.size() == 1 && hits[0].first == 200 && std::abs (hits[0].second - 1.0f) < 1.0e-5f);
        }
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

            beginTest ("Deleting a folder can be undone, tags and favourites included");
            expectEquals (again.countPresetsIn ("Strings"), 1);
            const auto token = again.moveToRecentlyDeleted ("Strings", true);
            expect (token.isNotEmpty());
            expect (again.find ("Strings/Silk Strings.patched") == nullptr);
            expect (! again.getFolders().contains ("Strings"));
            expect (again.restoreDeleted (token));
            const auto* back = again.find ("Strings/Silk Strings.patched");
            expect (back != nullptr && back->favourite && back->tags.contains ("warm"));

            beginTest ("Recently deleted entries are purged to the trash later");
            const auto t2 = again.moveToRecentlyDeleted ("Strings/Silk Strings.patched", false);
            expect (t2.isNotEmpty());
            expectEquals (again.purgeRecentlyDeleted (juce::RelativeTime::hours (1)), 0);   // too new
            expectEquals (again.purgeRecentlyDeleted (juce::RelativeTime()), 1);
            expect (! again.restoreDeleted (t2));

            beginTest ("The ask-before-deleting setting persists");
            expect (again.shouldConfirmDeletes());
            again.setConfirmDeletes (false);
            expect (! patched::PresetLibrary (dir).shouldConfirmDeletes());
            expect (! again.getFolders().contains ("Samples"));
        }

        dir.deleteRecursively();
        patched::PresetLibrary (dir).getRecentlyDeletedFolder().deleteRecursively();
    }
};

//==============================================================================
class SamplerTests : public juce::UnitTest
{
public:
    SamplerTests() : juce::UnitTest ("Sampler", "PATCHED") {}

    static juce::AudioBuffer<float> tone (double freq, double sr, double seconds, bool decayingAttack)
    {
        juce::AudioBuffer<float> b (1, (int) (sr * seconds));
        for (int i = 0; i < b.getNumSamples(); ++i)
        {
            const double t = i / sr;
            const double env = decayingAttack ? 0.5 + 0.5 * std::exp (-t * 20.0) : 1.0;
            b.setSample (0, i, (float) (0.5 * env * (std::sin (2.0 * juce::MathConstants<double>::pi * freq * t)
                                                     + 0.3 * std::sin (4.0 * juce::MathConstants<double>::pi * freq * t))));
        }
        return b;
    }

    static int countRisingCrossings (const juce::AudioBuffer<float>& b, int from, int to)
    {
        int n = 0;
        for (int i = from + 1; i < to; ++i)
            if (b.getSample (0, i - 1) < 0.0f && b.getSample (0, i) >= 0.0f)
                ++n;
        return n;
    }

    void runTest() override
    {
        using namespace patched;

        beginTest ("Root note from file names");
        expectEquals (analysis::rootFromName ("Piano_C4_soft"), 60);
        expectEquals (analysis::rootFromName ("Strings Legato A#3"), 58);
        expectEquals (analysis::rootFromName ("Bass-Eb2"), 39);
        expectEquals (analysis::rootFromName ("Kick 36"), 36);
        expectEquals (analysis::rootFromName ("Snare Tight"), -1);
        expectEquals (analysis::noteName (60), juce::String ("C4"));

        beginTest ("Pitch detection");
        {
            auto a3 = tone (220.0, 44100.0, 1.0, true);
            auto p = analysis::detectPitch (a3, 44100.0);
            expect (p.found);
            expectEquals (p.midiNote, 57);
            expectWithinAbsoluteError (p.cents, 0.0, 5.0);

            auto sharp = tone (440.0 * std::pow (2.0, 30.0 / 1200.0), 48000.0, 1.0, false);
            auto q = analysis::detectPitch (sharp, 48000.0);
            expectEquals (q.midiNote, 69);
            expectWithinAbsoluteError (q.cents, 30.0, 5.0);

            juce::AudioBuffer<float> noise (1, 44100);
            juce::Random r (1);
            for (int i = 0; i < noise.getNumSamples(); ++i)
                noise.setSample (0, i, r.nextFloat() * 2.0f - 1.0f);
            expect (! analysis::detectPitch (noise, 44100.0).found, "noise has no pitch");
        }

        beginTest ("Smart Loop finds a seamless loop of whole periods");
        {
            auto b = tone (220.0, 44100.0, 2.0, true);
            const double period = 44100.0 / 220.0;
            auto loop = analysis::findLoop (b, 44100.0, period);
            expect (loop.found);
            expect (loop.end - loop.start >= (int) (44100 * 0.08));
            const double cycles = (loop.end - loop.start) / period;
            expectWithinAbsoluteError (cycles, std::round (cycles), 0.05);
            expectWithinAbsoluteError (b.getSample (0, loop.start), b.getSample (0, loop.end), 0.05f);
        }

        const double sr = 48000.0;
        const int block = 480;

        auto renderNotes = [&] (SamplerInstrument& s, int note, int seconds10ths, int noteOffAt10ths)
        {
            juce::AudioBuffer<float> out (2, (int) (sr * seconds10ths / 10));
            out.clear();
            for (int pos = 0; pos < out.getNumSamples(); pos += block)
            {
                juce::MidiBuffer midi;
                if (pos == 0) midi.addEvent (juce::MidiMessage::noteOn (1, note, 1.0f), 0);
                if (pos == (int) (sr * noteOffAt10ths / 10)) midi.addEvent (juce::MidiMessage::noteOff (1, note), 0);
                juce::AudioBuffer<float> chunk (2, juce::jmin (block, out.getNumSamples() - pos));
                s.processBlock (chunk, midi);
                for (int c = 0; c < 2; ++c)
                    out.copyFrom (c, pos, chunk, c, 0, chunk.getNumSamples());
            }
            return out;
        };

        beginTest ("Plays at the root pitch and an octave up");
        {
            SamplerInstrument s;
            s.prepareToPlay (sr, block);
            s.setSample (tone (220.0, sr, 1.0, false), sr, "Test A3");
            expectEquals (s.rootNote->get(), 57);
            *s.mode = (int) SamplerInstrument::Mode::gate;
            *s.attack = 0.0f;

            auto atRoot = renderNotes (s, 57, 5, 5);
            expectWithinAbsoluteError (countRisingCrossings (atRoot, 2400, 2400 + 4800), 22, 1);   // 220 Hz over 0.1 s
            auto octave = renderNotes (s, 69, 5, 5);
            expectWithinAbsoluteError (countRisingCrossings (octave, 2400, 2400 + 4800), 44, 1);

            // Full pitch bend up with a 12 semitone range doubles the pitch.
            *s.bendRange = 12;
            juce::MidiBuffer bend;
            bend.addEvent (juce::MidiMessage::pitchWheel (1, 16383), 0);
            juce::AudioBuffer<float> scratch (2, block);
            s.processBlock (scratch, bend);
            auto bent = renderNotes (s, 57, 5, 5);
            expectWithinAbsoluteError (countRisingCrossings (bent, 2400, 2400 + 4800), 44, 1);
            juce::MidiBuffer centre;
            centre.addEvent (juce::MidiMessage::pitchWheel (1, 8192), 0);
            s.processBlock (scratch, centre);
        }

        beginTest ("Loop mode sustains past the end of the sample; one-shot ignores key up");
        {
            SamplerInstrument s;
            s.prepareToPlay (sr, block);
            s.setSample (tone (220.0, sr, 0.5, true), sr, "Pad");
            expect (s.smartLoop());
            *s.mode = (int) SamplerInstrument::Mode::loop;
            *s.attack = 0.0f;
            *s.sustain = 1.0f;

            auto held = renderNotes (s, 57, 20, 20);   // hold 2 s on a 0.5 s sample
            expect (held.getRMSLevel (0, (int) (sr * 1.5), (int) (sr * 0.4)) > 0.1f, "still sounding after 1.5 s");

            *s.mode = (int) SamplerInstrument::Mode::oneShot;
            auto shot = renderNotes (s, 57, 6, 1);     // key up after 0.1 s
            expect (shot.getRMSLevel (0, (int) (sr * 0.3), (int) (sr * 0.1)) > 0.1f, "one-shot keeps playing");
            expect (shot.getRMSLevel (0, (int) (sr * 0.52), (int) (sr * 0.05)) < 1.0e-4f, "and stops at the end");
        }

        beginTest ("Sample start and end trim what plays, with fades");
        {
            SamplerInstrument s;
            s.prepareToPlay (sr, block);
            s.setSample (tone (220.0, sr, 1.0, false), sr, "Trim A3", {}, false);
            *s.rootNote = 57;
            *s.mode = (int) SamplerInstrument::Mode::gate;
            *s.attack = 0.0f;
            *s.fadeInMs = 5.0f;
            s.setTrim ((int) (sr * 0.2), (int) (sr * 0.5));

            auto out = renderNotes (s, 57, 8, 8);   // plays 0.3 s of audio
            expect (std::abs (out.getSample (0, 0)) < 0.01f, "fade-in starts silent");
            expect (out.getRMSLevel (0, (int) (sr * 0.1), (int) (sr * 0.1)) > 0.1f, "sounding in the middle");
            expect (out.getRMSLevel (0, (int) (sr * 0.32), (int) (sr * 0.2)) < 1.0e-4f, "silent after the end point");
        }

        // Renders a list of timed MIDI messages through one or more samplers (summed).
        auto renderEvents = [&] (std::vector<patched::SamplerInstrument*> samplers,
                                std::vector<std::vector<std::pair<int, juce::MidiMessage>>> events, int length)
        {
            juce::AudioBuffer<float> out (2, length);
            out.clear();
            for (int pos = 0; pos < length; pos += block)
            {
                const int n = juce::jmin (block, length - pos);
                for (size_t k = 0; k < samplers.size(); ++k)
                {
                    juce::MidiBuffer midi;
                    for (auto& [at, m] : events[k])
                        if (at >= pos && at < pos + n)
                            midi.addEvent (m, at - pos);
                    juce::AudioBuffer<float> chunk (2, n);
                    samplers[k]->processBlock (chunk, midi);
                    for (int c = 0; c < 2; ++c)
                        out.addFrom (c, pos, chunk, c, 0, n);
                }
            }
            return out;
        };
        auto on  = [] (int n) { return juce::MidiMessage::noteOn (1, n, 1.0f); };
        auto off = [] (int n) { return juce::MidiMessage::noteOff (1, n); };

        beginTest ("Mono slides between held notes without restarting");
        {
            SamplerInstrument s;
            s.prepareToPlay (sr, block);
            s.setSample (tone (220.0, sr, 2.0, false), sr, "Mono A3", {}, false);
            *s.rootNote = 57;
            *s.mode = (int) SamplerInstrument::Mode::gate;
            *s.attack = 0.0f;
            *s.release = 0.0f;
            *s.voiceMode = (int) SamplerInstrument::VoiceMode::mono;
            *s.slide = 0.1f;

            const int t1 = (int) (sr * 0.3);
            auto out = renderEvents ({ &s }, { { { 0, on (57) }, { t1, on (69) }, { (int) (sr * 0.8), off (69) }, { (int) (sr * 0.8), off (57) } } },
                                     (int) sr);
            expectEquals (s.getNumSoundingVoices(), 0);
            // Before: 220 Hz. Well after the 0.1 s slide: 440 Hz, from one voice.
            expectWithinAbsoluteError (countRisingCrossings (out, (int) (sr * 0.1), (int) (sr * 0.2)), 22, 1);
            expectWithinAbsoluteError (countRisingCrossings (out, (int) (sr * 0.5), (int) (sr * 0.6)), 44, 1);
            // Mid-slide the pitch is in between.
            const int mid = countRisingCrossings (out, t1 + (int) (sr * 0.03), t1 + (int) (sr * 0.07));
            expect (mid > 9 && mid < 17, "pitch is between the notes during the slide: " + juce::String (mid));
        }

        beginTest ("Mono with legato only: a detached note does not slide");
        {
            SamplerInstrument s;
            s.prepareToPlay (sr, block);
            s.setSample (tone (220.0, sr, 2.0, false), sr, "Mono A3", {}, false);
            *s.rootNote = 57;
            *s.mode = (int) SamplerInstrument::Mode::gate;
            *s.attack = 0.0f;
            *s.release = 0.0f;
            *s.voiceMode = (int) SamplerInstrument::VoiceMode::mono;
            *s.legatoOnly = true;
            *s.slide = 0.5f;
            const int t1 = (int) (sr * 0.3);
            auto out = renderEvents ({ &s }, { { { 0, on (57) }, { t1 - 100, off (57) }, { t1, on (69) } } }, (int) (sr * 0.5));
            expectWithinAbsoluteError (countRisingCrossings (out, t1 + 200, t1 + 200 + (int) (sr * 0.1)), 44, 1);
        }

        beginTest ("Max polyphony limits sounding notes");
        {
            SamplerInstrument s;
            s.prepareToPlay (sr, block);
            s.setSample (tone (220.0, sr, 2.0, false), sr, "Poly", {}, false);
            *s.maxPolyphony = 2;
            renderEvents ({ &s }, { { { 0, on (60) }, { 100, on (62) }, { 200, on (64) }, { 300, on (65) } } }, block * 4);
            expectEquals (s.getNumSoundingVoices(), 2);
        }

        beginTest ("Cut groups choke the other rack; cut self chokes its own notes");
        {
            auto bus = std::make_shared<CutGroupBus>();
            SamplerInstrument open, closed;
            for (auto* x : { &open, &closed })
            {
                x->setCutGroupBus (bus);
                x->prepareToPlay (sr, block);
                x->setSample (tone (220.0, sr, 2.0, false), sr, "Hat", {}, false);
                *x->cutGroup = 1;
            }
            const int t1 = (int) (sr * 0.2);
            auto out = renderEvents ({ &open, &closed }, { { { 0, on (60) } }, { { t1, on (60) } } }, (int) (sr * 0.4));
            expectEquals (open.getNumSoundingVoices(), 0);
            expectEquals (closed.getNumSoundingVoices(), 1);

            *open.cutGroup = 0;
            *open.cutSelf = true;
            renderEvents ({ &open }, { { { 0, on (60) }, { 100, on (64) } } }, block * 3);
            expectEquals (open.getNumSoundingVoices(), 1);
        }

        beginTest ("Reverse flips the audio and mirrors start/end; normalize lifts the level");
        {
            SamplerInstrument s;
            s.prepareToPlay (sr, block);
            juce::AudioBuffer<float> ramp (1, 1000);
            for (int i = 0; i < 1000; ++i)
                ramp.setSample (0, i, i / 4000.0f);   // peak 0.25
            s.setSample (ramp, sr, "Ramp", {}, false);
            s.setTrim (100, 800);
            *s.reverse = true;
            s.syncReverse();
            expectEquals (s.getTrimStart(), 200);
            expectEquals (s.getTrimEnd(), 900);

            *s.rootNote = 60;
            *s.attack = 0.0f;
            *s.fadeInMs = 0.0f;
            s.setTrim (0, 1000);
            auto out = renderEvents ({ &s }, { { { 0, on (60) } } }, block * 3);   // plays to the end
            expect (out.getSample (0, 2) > out.getSample (0, 500), "reversed: loud first");
            const float before = out.getSample (0, 2);
            *s.normalize = true;
            auto louder = renderEvents ({ &s }, { { { 0, on (60) } } }, block);
            expectWithinAbsoluteError (louder.getSample (0, 2) / before, 4.0f, 0.1f);
        }

        beginTest ("Pan turns the far side down");
        {
            SamplerInstrument s;
            s.prepareToPlay (sr, block);
            s.setSample (tone (220.0, sr, 1.0, false), sr, "Pan", {}, false);
            *s.pan = -1.0f;
            auto out = renderEvents ({ &s }, { { { 0, on (60) } } }, block * 4);
            expect (out.getRMSLevel (0, 0, block * 4) > 0.1f);
            expect (out.getRMSLevel (1, 0, block * 4) < 1.0e-6f);
        }

        beginTest ("Envelope: delay, tension curves and tempo sync");
        {
            SamplerEnvelope::Parameters p;
            p.delay = 0.1f; p.attack = 0.1f; p.hold = 0.0f; p.decay = 0.2f; p.sustain = 0.5f; p.release = 0.2f;
            expectWithinAbsoluteError (SamplerEnvelope::levelAt (p, 0.05f, 1.0f), 0.0f, 1.0e-6f);    // still in the delay
            expectWithinAbsoluteError (SamplerEnvelope::levelAt (p, 0.15f, 1.0f), 0.5f, 0.01f);      // half way up, straight line
            p.attackTension = 0.8f;
            expect (SamplerEnvelope::levelAt (p, 0.15f, 1.0f) < 0.2f, "positive tension starts slowly");
            p.attackTension = -0.8f;
            expect (SamplerEnvelope::levelAt (p, 0.15f, 1.0f) > 0.8f, "negative tension starts fast");
            expectWithinAbsoluteError (SamplerEnvelope::levelAt (p, 0.6f, 1.0f), 0.5f, 1.0e-6f);     // sustain
            expectWithinAbsoluteError (SamplerEnvelope::levelAt (p, 1.25f, 1.0f), 0.0f, 1.0e-6f);    // released

            // The real-time envelope follows the same curve.
            SamplerEnvelope env;
            env.setSampleRate (1000.0);
            env.setParameters (p);
            env.noteOn();
            float level = 0.0f;
            for (int i = 0; i < 150; ++i) level = env.getNextSample();
            expectWithinAbsoluteError (level, SamplerEnvelope::levelAt (p, 0.15f, 1.0f), 0.02f);

            // Tempo sync: times are beats. At 120 BPM, 1 beat of attack = 0.5 s.
            SamplerInstrument s;
            *s.attack = 1.0f;
            *s.tempoSync = true;
            expectWithinAbsoluteError (s.getEnvelopeParameters().attack, 0.5f, 1.0e-4f);
            expectEquals (s.attack->getCurrentValueAsText(), juce::String ("4 steps"));
        }

        beginTest ("A one-shot that decays to silence frees its voice");
        {
            SamplerInstrument s;
            s.prepareToPlay (sr, block);
            s.setSample (tone (220.0, sr, 2.0, false), sr, "Hat", {}, false);
            *s.attack = 0.0f;
            *s.decay = 0.1f;
            *s.sustain = 0.0f;
            renderEvents ({ &s }, { { { 0, on (60) } } }, (int) (sr * 0.2));
            expectEquals (s.getNumSoundingVoices(), 0);
        }

        beginTest ("State round trip keeps settings and loop");
        {
            const auto file = juce::File::getSpecialLocation (juce::File::tempDirectory).getNonexistentChildFile ("patched-sample", ".wav");
            {
                juce::WavAudioFormat wav;
                auto audio = tone (220.0, sr, 0.5, true);
                std::unique_ptr<juce::OutputStream> stream = file.createOutputStream();
                if (auto out = wav.createWriterFor (stream, juce::AudioFormatWriterOptions().withSampleRate (sr)
                                                                .withNumChannels (1).withBitsPerSample (24)))
                    out->writeFromAudioSampleBuffer (audio, 0, audio.getNumSamples());
            }

            SamplerInstrument a;
            juce::String error;
            expect (a.loadSample (file, error), error);
            *a.attack = 0.5f;
            a.setTrim (500, 22000);
            a.setLoop (1000, 20000);
            juce::MemoryBlock state;
            a.getStateInformation (state);

            SamplerInstrument b;
            b.setStateInformation (state.getData(), (int) state.getSize());
            expect (b.hasSample());
            expectWithinAbsoluteError (b.attack->get(), 0.5f, 0.001f);
            expectEquals (b.getLoopStart(), 1000);
            expectEquals (b.getLoopEnd(), 20000);
            expectEquals (b.getTrimStart(), 500);
            expectEquals (b.getTrimEnd(), 22000);
            expect (SamplerInstrument::isSamplerDescription (b.getPluginDescription()));
            file.deleteFile();
        }
    }
};

//==============================================================================
class PresetSampleTests : public juce::UnitTest
{
public:
    PresetSampleTests() : juce::UnitTest ("Preset samples", "PATCHED") {}

    static juce::XmlElement presetUsing (const juce::File& sample)
    {
        juce::XmlElement samplerState ("PATCHED_SAMPLER");
        samplerState.setAttribute ("sampleFile", sample.getFullPathName());
        juce::MemoryBlock block;
        juce::AudioProcessor::copyXmlToBinary (samplerState, block);

        juce::XmlElement preset ("PATCHED");
        auto* slot = preset.createNewChildElement ("SLOTS")->createNewChildElement ("SLOT");
        slot->createNewChildElement ("STATE")->addTextElement (block.toBase64Encoding());
        return preset;
    }

    void runTest() override
    {
        const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getNonexistentChildFile ("patched-lib", "");
        const auto outside = dir.getSiblingFile (dir.getFileName() + "-outside");
        outside.createDirectory();
        const auto a = outside.getChildFile ("Kick.wav"), b = outside.getChildFile ("Snare.wav");
        a.replaceWithText ("kick audio");
        b.replaceWithText ("snare audio");

        patched::PresetLibrary lib (dir);

        beginTest ("Samples are copied once and shared");
        const auto copyA = lib.importSample (a);
        expect (lib.isLibrarySample (copyA));
        expect (copyA.loadFileAsString() == "kick audio");
        expect (lib.importSample (a) == copyA, "same audio, same copy");
        expect (lib.importSample (copyA) == copyA, "already in the library");
        const auto copyB = lib.importSample (b);

        beginTest ("Samples a preset uses are found in its state");
        auto p1 = presetUsing (copyA);
        expect (patched::PresetLibrary::samplesUsedBy (p1).contains (copyA.getFullPathName()));

        beginTest ("Deleting a preset keeps samples other presets still use");
        lib.save ("One", "", {}, presetUsing (copyA));
        lib.save ("Two", "", {}, presetUsing (copyA));
        lib.save ("Three", "", {}, presetUsing (copyB));
        expect (lib.remove ("One.patched"));
        lib.removeUnusedSamples();
        expect (copyA.existsAsFile(), "still used by Two");
        expect (lib.remove ("Two.patched"));
        lib.removeUnusedSamples ({ copyB.getFullPathName() });
        expect (! copyA.existsAsFile(), "nobody uses it now");
        expect (copyB.existsAsFile());

        beginTest ("A sample the loaded rack uses is kept");
        expect (lib.remove ("Three.patched"));
        lib.removeUnusedSamples ({ copyB.getFullPathName() });
        expect (copyB.existsAsFile());
        lib.removeUnusedSamples();
        expect (! copyB.existsAsFile());

        dir.deleteRecursively();
        outside.deleteRecursively();
    }
};

static AhdsrTests ahdsrTests;
static EffectChainTests effectChainTests;
static LatencyTests latencyTests;

struct PluginListTests : juce::UnitTest
{
    PluginListTests() : juce::UnitTest ("Plugin list", "PATCHED") {}

    static juce::PluginDescription make (const juce::String& name, const juce::String& vendor, const juce::String& format, bool instrument = false)
    {
        juce::PluginDescription d;
        d.name = name; d.manufacturerName = vendor; d.pluginFormatName = format; d.isInstrument = instrument;
        d.fileOrIdentifier = "/plugins/" + name + (format == "VST3" ? ".vst3" : ".dll");
        return d;
    }

    void runTest() override
    {
        beginTest ("Names compare loosely");
        expectEquals (PluginHost::comparableName ("LFOTool_x64"), juce::String ("lfotool"));
        expectEquals (PluginHost::comparableName ("LFO Tool"), juce::String ("lfotool"));
        expectEquals (PluginHost::comparableName ("Serum (x64)"), juce::String ("serum"));

        beginTest ("A VST2 with a VST3 twin is hidden; one without stays");
        juce::Array<juce::PluginDescription> all { make ("Kleverb", "Klevgrand", "VST3"), make ("Kleverb", "Klevgrand", "VST"),
                                                   make ("LFOTool_x64", "Xfer Records", "VST"),
                                                   make ("Pro-Q 4", "FabFilter", "VST3"), make ("Pro-Q 4", "FabFilter", "VST", true) };
        expect (PluginHost::hasVst3Twin (all[1], all));
        expect (! PluginHost::hasVst3Twin (all[0], all));    // the VST3 itself stays
        expect (! PluginHost::hasVst3Twin (all[2], all));    // VST2 only
        expect (! PluginHost::hasVst3Twin (all[4], all));    // an instrument isn't the effect's twin
    }
};
static PluginListTests pluginListTests;
static GainLawTests gainLawTests;
static LayerRouterTests layerRouterTests;
static ModulationTests modulationTests;
static PresetLibraryTests presetLibraryTests;
static SamplerTests samplerTests;
static PresetSampleTests presetSampleTests;
static RackRoutingTests rackRoutingTests;
static RackStateTests rackStateTests;

//==============================================================================
class PluginStateFileTests : public juce::UnitTest
{
public:
    PluginStateFileTests() : juce::UnitTest ("Plugin preset files", "PATCHED") {}

    static void le32 (juce::MemoryOutputStream& o, juce::uint32 v)  { o.writeInt ((int) v); }
    static void le64 (juce::MemoryOutputStream& o, juce::uint64 v)  { o.writeInt64 ((juce::int64) v); }
    static void be32 (juce::MemoryOutputStream& o, juce::uint32 v)  { o.writeIntBigEndian ((int) v); }

    void runTest() override
    {
        using namespace patched::pluginstate;

        beginTest (".vstpreset: class ID, component and controller state");
        {
            juce::MemoryOutputStream o;
            o.write ("VST3", 4);
            le32 (o, 1);
            o.write ("0123456789ABCDEF0123456789ABCDEF", 32);
            le64 (o, 48 + 5 + 4);   // the chunk list follows the data
            o.write ("hello", 5);
            o.write ("ctrl", 4);
            o.write ("List", 4);
            le32 (o, 2);
            o.write ("Comp", 4); le64 (o, 48); le64 (o, 5);
            o.write ("Cont", 4); le64 (o, 53); le64 (o, 4);
            const auto parsed = parseVstPreset (o.getMemoryBlock());
            expect (parsed.ok(), parsed.error);
            expectEquals (parsed.vst3ClassId, juce::String ("0123456789ABCDEF0123456789ABCDEF"));
            expectEquals (parsed.component.toString(), juce::String ("hello"));
            expectEquals (parsed.controller.toString(), juce::String ("ctrl"));

            // The class ID hash matches the raw-bytes form in plain order.
            juce::MemoryBlock guid;
            for (int i = 0; i < 16; ++i)
            {
                const auto b = (juce::uint8) juce::String ("0123456789ABCDEF0123456789ABCDEF").substring (i * 2, i * 2 + 2).getHexValue32();
                guid.append (&b, 1);
            }
            expectEquals (uniqueIdsForGuid (guid)[1], uniqueIdForClassId (parsed.vst3ClassId));
        }

        beginTest (".fxp: opaque chunk and parameter lists");
        {
            auto header = [] (juce::MemoryOutputStream& o, const char* magic, int numParams)
            {
                o.write ("CcnK", 4); be32 (o, 0); o.write (magic, 4); be32 (o, 1); o.write ("Abcd", 4); be32 (o, 1); be32 (o, (juce::uint32) numParams);
                char name[28] = "My Patch";
                o.write (name, 28);
            };
            juce::MemoryOutputStream chunk;
            header (chunk, "FPCh", 0);
            be32 (chunk, 3);
            chunk.write ("abc", 3);
            const auto a = parseFxp (chunk.getMemoryBlock());
            expect (a.ok(), a.error);
            expectEquals (a.component.toString(), juce::String ("abc"));

            juce::MemoryOutputStream params;
            header (params, "FxCk", 2);
            for (float f : { 0.25f, 0.75f })
            {
                juce::uint32 bits;
                std::memcpy (&bits, &f, 4);
                be32 (params, bits);
            }
            const auto b = parseFxp (params.getMemoryBlock());
            expect (b.ok(), b.error);
            expect (b.parameters == std::vector<float> { 0.25f, 0.75f });

            // Parameter lists load into any plugin; chunks need a VST3.
            patched::SamplerInstrument s;
            juce::String message;
            expect (apply (s, b, message), message);
            expectWithinAbsoluteError (s.getParameters()[0]->getValue(), 0.25f, 1.0e-6f);
            expect (! apply (s, a, message));
        }

        beginTest (".fst: finds the wrapped plugin's name and state");
        {
            juce::MemoryOutputStream data;
            le32 (data, 10);
            le32 (data, 54); le64 (data, 8); data.write ("Keyscape", 8);
            le32 (data, 53); le64 (data, 5); data.write ("STATE", 5);

            juce::MemoryOutputStream events;
            events.writeByte (65); events.writeShort (1);          // a 2-byte event to skip
            events.writeByte ((char) 213);
            const auto size = (int) data.getDataSize();
            events.writeByte ((char) ((size & 0x7f) | (size > 127 ? 0x80 : 0)));
            if (size > 127) events.writeByte ((char) (size >> 7));
            events.write (data.getData(), data.getDataSize());

            juce::MemoryOutputStream file;
            file.write ("FLhd", 4); le32 (file, 6); file.writeShort (0); file.writeShort (1); file.writeShort (96);
            file.write ("FLdt", 4); le32 (file, (juce::uint32) events.getDataSize());
            file.write (events.getData(), events.getDataSize());

            const auto parsed = parseFst (file.getMemoryBlock());
            expect (parsed.ok(), parsed.error);
            expectEquals (parsed.pluginName, juce::String ("Keyscape"));
            expectEquals (parsed.component.toString(), juce::String ("STATE"));

            // Real FL saves, when a folder of them is given (not kept in the repository).
            if (const auto dir = juce::SystemStats::getEnvironmentVariable ("PATCHED_FST_DIR", {}); dir.isNotEmpty())
                for (const auto& entry : juce::RangedDirectoryIterator (juce::File (dir), false, "*.fst"))
                {
                    const auto real = parse (entry.getFile());
                    expect (real.ok(), entry.getFile().getFileName() + ": " + real.error);
                    logMessage (entry.getFile().getFileName() + ": plugin \"" + real.pluginName + "\", component "
                                + juce::String ((int) real.component.getSize()) + " bytes, controller "
                                + juce::String ((int) real.controller.getSize()) + " bytes, starts "
                                + juce::String::toHexString (real.component.getData(), juce::jmin (16, (int) real.component.getSize())));
                }

            // A saved FL mixer track: several plugins, each after its own 212 event.
            {
                juce::MemoryOutputStream track;
                for (auto name : { "Kleverb", "LFOTool" })
                {
                    juce::MemoryOutputStream rec;
                    le32 (rec, 12);
                    const auto n = (juce::uint32) std::strlen (name);
                    le32 (rec, 54); le64 (rec, n); rec.write (name, n);
                    le32 (rec, 53); le64 (rec, 5); rec.write ("STATE", 5);
                    track.writeByte ((char) 212); track.writeByte (4); le32 (track, 2);
                    track.writeByte ((char) 213); track.writeByte ((char) rec.getDataSize());
                    track.write (rec.getData(), rec.getDataSize());
                }
                juce::MemoryOutputStream f;
                f.write ("FLhd", 4); le32 (f, 6); f.writeShort (0); f.writeShort (1); f.writeShort (96);
                f.write ("FLdt", 4); le32 (f, (juce::uint32) track.getDataSize());
                f.write (track.getData(), track.getDataSize());

                const auto all = parseFstAll (f.getMemoryBlock());
                expectEquals ((int) all.size(), 2);

                // FL's VST2 header in front of the chunk is removed; an unknown layout is refused.
                {
                    juce::MemoryOutputStream st;
                    le32 (st, 0xfffffff7u); st.writeByte (13); le32 (st, 0xfffffffeu); le64 (st, 5); le32 (st, 0);
                    st.write ("CHUNK", 5);
                    juce::MemoryOutputStream rec;
                    le32 (rec, 12);
                    le32 (rec, 51); le64 (rec, 4); rec.write ("OffX", 4);
                    le32 (rec, 54); le64 (rec, 7); rec.write ("LFOTool", 7);
                    le32 (rec, 53); le64 (rec, st.getDataSize()); rec.write (st.getData(), st.getDataSize());
                    juce::MemoryOutputStream ev;
                    ev.writeByte ((char) 213); ev.writeByte ((char) rec.getDataSize()); ev.write (rec.getData(), rec.getDataSize());
                    auto v = parseFstAll (ev.getMemoryBlock());
                    expect (v.size() == 1 && v[0].ok() && v[0].component.toString() == "CHUNK");

                    juce::MemoryOutputStream bad;
                    le32 (bad, 12);
                    le32 (bad, 51); le64 (bad, 4); bad.write ("OffX", 4);
                    le32 (bad, 53); le64 (bad, 5); bad.write ("XXXXX", 5);
                    juce::MemoryOutputStream ev2;
                    ev2.writeByte ((char) 213); ev2.writeByte ((char) bad.getDataSize()); ev2.write (bad.getData(), bad.getDataSize());
                    auto w = parseFstAll (ev2.getMemoryBlock());
                    expect (w.size() == 1 && ! w[0].ok());
                }
                if (all.size() == 2)
                {
                    expectEquals (all[0].pluginName, juce::String ("Kleverb"));
                    expectEquals (all[1].pluginName, juce::String ("LFOTool"));
                }
            }

            if (const auto dir = juce::SystemStats::getEnvironmentVariable ("PATCHED_FST_DIR", {}); dir.isNotEmpty())
                for (const auto& entry : juce::RangedDirectoryIterator (juce::File (dir), false, "*.fst"))
                    for (const auto& plugin : parseFstAll (entry.getFile()))
                        logMessage ("  in " + entry.getFile().getFileName() + ": \"" + plugin.pluginName + "\" by " + plugin.vendor
                                    + (plugin.vst2UniqueId != 0 ? " (VST2)" : "") + ", " + juce::String ((int) plugin.component.getSize())
                                    + " bytes" + (plugin.ok() ? juce::String() : ", " + plugin.error));

            patched::SamplerInstrument s;   // not Keyscape: refused before anything changes
            juce::String message;
            expect (! apply (s, parsed, message));
            expect (message.contains ("Keyscape"), message);
        }
    }
};

static PluginStateFileTests pluginStateFileTests;

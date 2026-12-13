#pragma once

#include "PluginProcessor.h"
#include "RackKnob.h"

namespace patched
{

/** A coloured chip you drag onto a knob or fader to assign an LFO. */
class LfoDragHandle : public juce::Component,
                      public juce::SettableTooltipClient
{
public:
    LfoDragHandle (int lfoIndex, bool compact = false);
    void paint (juce::Graphics&) override;
    void mouseDrag (const juce::MouseEvent&) override;

private:
    const int lfo;
    const bool compact;
};

/** The Modulation tab: four LFOs and the list of what each one moves.

    Drag an LFO's handle onto any knob or fader (on any page) to modulate it.
    Each LFO has a shape (including a drawable custom one), a rate in Hz or
    synced to the DAW tempo, a start phase and an optional retrigger on new notes.
*/
class ModulationView : public juce::Component,
                       private PatchedProcessor::Listener,
                       private juce::AsyncUpdater
{
public:
    explicit ModulationView (PatchedProcessor&);
    ~ModulationView() override;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void modulationChanged() override   { triggerAsyncUpdate(); }
    void rackListChanged() override     { triggerAsyncUpdate(); }
    void slotChanged (int) override     { triggerAsyncUpdate(); }
    void handleAsyncUpdate() override   { rebuildAssignments(); }
    void rebuildAssignments();

    class LfoPanel;
    class AssignmentRow;

    PatchedProcessor& processor;
    std::vector<std::unique_ptr<LfoPanel>> panels;
    juce::Viewport assignmentsViewport;
    juce::Component assignmentsContent;
    std::vector<std::unique_ptr<AssignmentRow>> rows;
    juce::Rectangle<int> assignmentsHeader;
};

/** Describes a parameter for people: "Rack 2 (Vital) Gain". */
juce::String describeParameter (PatchedProcessor&, const juce::String& parameterId);

} // namespace patched

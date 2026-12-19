#pragma once

#include "PluginProcessor.h"
#include "RackKnob.h"
#include "SlotFaceplate.h"

namespace patched
{

/** The Effects tab. Three views of the same signal path:

    - Mixer: one strip per rack (in rack order), then buses A-D and the master.
      Each strip has 10 inserts, series/parallel, pan, fader and meter. Drag a
      strip left or right to reorder racks; drag an insert up or down to reorder it.
    - Flow: every chain drawn left to right as it is processed. Drag an effect
      left or right to change the order.
    - Matrix: where each rack goes: master on/off and send levels to buses A-D.
*/
class EffectsView : public juce::Component,
                    private PatchedProcessor::Listener,
                    private juce::AsyncUpdater,
                    private juce::Timer
{
public:
    explicit EffectsView (PatchedProcessor&);
    ~EffectsView() override;

    void paint (juce::Graphics&) override;
    void resized() override;

    // Shared helpers used by the strips and the flow view.
    void showInsertMenu (int chainId, int position, juce::Component& target);
    void openInsertEditor (int chainId, int position);
    juce::String chainName (int chainId) const;
    juce::Colour chainColour (int chainId) const;
    PatchedProcessor& getProcessor() noexcept   { return processor; }
    /** Turns an effect's bypass on or off, with undo. */
    void toggleBypass (int chainId, int position);
    /** Asks (unless turned off), then removes every effect on a strip. */
    void confirmClearStrip (int chainId);

    void beginStripDrag (juce::Component& strip, int slot, const juce::MouseEvent&);
    void continueStripDrag (const juce::MouseEvent&);
    void endStripDrag (const juce::MouseEvent&);

private:
    enum class Mode { mixer, flow, matrix };

    void rackListChanged() override             { triggerAsyncUpdate(); }
    void slotChanged (int) override             { triggerAsyncUpdate(); }
    void effectsChanged (int) override          { triggerAsyncUpdate(); }
    void insertAboutToChange (InsertSlot*) override;
    void handleAsyncUpdate() override           { rebuild(); }
    void timerCallback() override;

    void rebuild();
    void setMode (Mode);
    juce::Array<int> allChainIds() const;

    class Strip;
    class FlowView;
    class MatrixView;

    PatchedProcessor& processor;
    Mode mode = Mode::mixer;

    juce::TextButton mixerButton { "Mixer" }, flowButton { "Signal flow" }, matrixButton { "Routing matrix" };
    juce::Viewport mixerViewport;
    juce::Component mixerContent;
    std::vector<std::unique_ptr<Strip>> strips;
    std::unique_ptr<FlowView> flowView;
    std::unique_ptr<MatrixView> matrixView;
    juce::Viewport flowViewport, matrixViewport;


    juce::Component* draggedStrip = nullptr;
    int draggedSlot = -1, dragOffsetX = 0, stripDropIndex = -1;
    double lastMeterTime = 0.0;
};

} // namespace patched

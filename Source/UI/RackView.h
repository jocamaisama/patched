#pragma once

#include "SlotFaceplate.h"

namespace patched
{

/** The Rack tab: rails with one faceplate per slot, scrollable. */
class RackView : public juce::Component,
                 private PatchedProcessor::Listener
{
public:
    explicit RackView (PatchedProcessor&);
    ~RackView() override;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void slotAboutToChange (int slot) override;
    void slotChanged (int slot) override;

    struct Content : juce::Component
    {
        void paint (juce::Graphics&) override;
    };

    PatchedProcessor& processor;
    juce::Viewport viewport;
    Content content;
    std::vector<std::unique_ptr<SlotFaceplate>> faceplates;
};

} // namespace patched

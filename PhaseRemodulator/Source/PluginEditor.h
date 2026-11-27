#pragma once
#include <memory>
#include "PluginProcessor.h"

class PhaseRemodulatorEditor : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit PhaseRemodulatorEditor (PhaseRemodulatorProcessor&);
    ~PhaseRemodulatorEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    void refreshNow();     // one UI update tick (used by the headless snapshot)
    void showSpreadDialogDemo();   // snapshot only

private:
    void timerCallback() override;
    struct Content;
    std::unique_ptr<Content> content;
    juce::ComponentBoundsConstrainer constrainer;
    PhaseRemodulatorProcessor& proc;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PhaseRemodulatorEditor)
};

// Renders the editor headlessly into a PNG (used by the test tool); returns 0 on success.
int writeEditorSnapshot (const juce::String& path, float scale, bool showSpreadDialog = false);

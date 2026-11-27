#include "PluginProcessor.h"

// Entry point for the plugin wrappers (kept out of the shared core so the test tool can link it without it).
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new PhaseRemodulatorProcessor(); }

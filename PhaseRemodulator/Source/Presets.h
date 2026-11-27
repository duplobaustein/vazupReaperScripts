#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include <vector>

namespace vd
{
struct PresetEntry
{
    juce::String name;
    bool factory = false;
    int factoryIndex = -1;
    juce::File file;
};

// Factory + user presets. A preset stores every parameter except the host meters, the engine/latency mode and the
// "link" switches. Loading resets all of those parameters to their defaults first, then applies the preset.
class PresetManager
{
public:
    explicit PresetManager (juce::AudioProcessorValueTreeState& s);

    static juce::File defaultUserFolder();                  // <Documents>/PhaseRemodulator/Presets
    void setUserFolder (const juce::File& f) { folder = f; }
    juce::File userFolder() const { return folder; }

    std::vector<PresetEntry> list() const;                  // factory presets first, then user presets (A-Z)
    bool load (const PresetEntry& e);
    bool loadFactory (int index);
    bool saveUser (const juce::String& name);               // creates / overwrites <name>.vdpreset
    bool deleteUser (const juce::String& name);
    bool userExists (const juce::String& name) const { return fileFor (name).existsAsFile(); }
    static juce::String sanitise (const juce::String& name);

    juce::String currentName() const;                       // stored in the plugin state
    bool currentIsUser() const;
    void markClean() { snapshotNow(); }                      // treat the current parameter values as "as loaded"
    bool isModified() const;                                // parameters changed since the preset was loaded / saved
    static int numFactory();
    static juce::String factoryName (int i);

private:
    struct Value { juce::String id; float real; };
    juce::File fileFor (const juce::String& name) const { return folder.getChildFile (sanitise (name) + ".vdpreset"); }
    bool includes (const juce::String& id) const;
    std::vector<Value> currentValues() const;               // real values of all included parameters
    void apply (const std::vector<Value>& overrides);       // defaults, then overrides
    void snapshotNow();
    void setCurrent (const juce::String& name, bool user);

    juce::AudioProcessorValueTreeState& apvts;
    juce::File folder;
    std::vector<float> snapshot;                            // normalised values at load / save, in parameter order
};
}

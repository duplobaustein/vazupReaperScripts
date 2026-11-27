#pragma once
#include <array>
#include <atomic>
#include <memory>
#include <juce_audio_processors/juce_audio_processors.h>
#include "Airwindows/FxRegistry.h"

namespace vd
{
constexpr int kMaxFxLatency = 256;                  // longest latency that is compensated (samples, per slot)
namespace id
{
    inline juce::String fx (int slot, const juce::String& what) { return "fx" + juce::String (slot + 1) + "_" + what; }    // fx1_type, fx1_mode, fx1_mix, fx1_p0 .. fx1_p8
}

// what the UI needs to know about the effect that is loaded in a slot
struct FxInfo
{
    int type = 0;                                   // 0 = off, otherwise 1 + index into fx::registry()
    int nParams = 0, hidden = -1;                   // hidden: the effect's own dry/wet knob (kept at 100 %, our DRY/WET replaces it)
    std::array<juce::String, fx::kMaxParams> names;
    std::array<float, fx::kMaxParams> defaults {};
    int latency = 0;                                // measured processing delay of the effect in samples (0 for the time-based categories)
};

// Signal routing of the three slots.  Every active slot has one input and one output pin:
//   input  top    = the raw wet voices (before the FX section)           input  bottom = the last earlier slot whose output is "bottom"
//   output top    = the EQ path                                           output bottom = the next slot whose input is "bottom"
// A bottom input without an earlier bottom output is hard-wired to the top input, a bottom output nobody takes is hard-wired to the EQ path.
// Slot 1 has no bottom input, slot 3 has no bottom output.  Off slots drop out of the routing.
struct FxRoute
{
    int src[3] = { -1, -1, -1 };        // -1 = raw wet voices, otherwise the slot whose output feeds this one
    bool toEq[3] = { false, false, false };
    int latOut[3] = { 0, 0, 0 };        // samples of delay accumulated at the output of each slot
    int align[3] = { 0, 0, 0 };         // extra delay for the paths that end in the EQ, so all of them arrive together
    int total = 0;                      // latency of the whole FX section
    bool anyActive = false;
};
inline FxRoute computeFxRoute (const bool on[3], const bool inBottom[3], const bool outBottom[3], const int lat[3])
{
    FxRoute r; bool consumed[3] = { false, false, false };
    for (int j = 0; j < 3; ++j)
    {
        if (! on[j]) continue;
        r.anyActive = true;
        if (j > 0 && inBottom[j])
            for (int i = j - 1; i >= 0; --i)
                if (on[i] && outBottom[i] && i < 2) { r.src[j] = i; consumed[i] = true; break; }
        const int li = r.src[j] < 0 ? 0 : r.latOut[r.src[j]];
        r.latOut[j] = li + juce::jlimit (0, kMaxFxLatency, lat[j]);
    }
    for (int i = 0; i < 3; ++i) if (on[i] && ! consumed[i]) { r.toEq[i] = true; r.total = juce::jmax (r.total, r.latOut[i]); }
    for (int i = 0; i < 3; ++i) if (r.toEq[i]) r.align[i] = r.total - r.latOut[i];
    return r;
}

// One effect slot: an Airwindows effect with our own DRY/WET (INSERT) or LEVEL (SEND).
//   the signal arriving at the input is cross-faded between dry and effect (DRY/WET) and leaves at the output
class FxSlot
{
public:
    void bind (juce::AudioProcessorValueTreeState& apvts, int slotIndex);
    void rebuild (double sampleRate, bool force);                   // message thread: (re)creates the effect when the selection changed
    bool selected() const { return (int) *pType > 0; }
    int latency() const { return inf.latency; }                     // latency of the loaded effect (message thread)
    // audio thread: in -> out (never the same buffers)
    void process (const float* inL, const float* inR, float* outL, float* outR, int n, float* tmpL, float* tmpR);

    // message thread helpers for the UI
    const FxInfo& info() const { return inf; }
    juce::String paramText (int k);                                 // value text as the effect shows it (with unit)
    void selectType (int type);                                     // set the selection and load the effect's default parameter values
    void resetToDefaults();

private:
    juce::AudioProcessorValueTreeState* apvts = nullptr; int slot = 0; double sr = 48000.0;
    std::atomic<float> *pType = nullptr, *pMix = nullptr, *pLevel = nullptr, *pBypass = nullptr; std::array<std::atomic<float>*, fx::kMaxParams> pP {};
    juce::SpinLock lock;
    std::unique_ptr<AudioEffect> effect, display;
    FxInfo inf; int loadedType = -1;
    std::array<float, fx::kMaxParams> lastP {}; float mixPrev = -1.f, levelPrev = -1.f;
    std::vector<float> delL, delR; int delPos = 0;                  // the dry / passing signal is delayed by the effect's latency so both stay aligned
};
}

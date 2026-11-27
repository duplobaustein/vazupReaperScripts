#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include <cmath>
#include <algorithm>

// Parameter definitions and the "effective value" maths shared by the audio engine and the UI
// (the UI visualiser must show exactly what the engine does).
namespace vd
{
constexpr int kVoices = 12;
constexpr float kMaxDelayMs = 200.f;      // range of the per-voice Delay knob
constexpr float kMaxDelayLineMs = 2500.f;      // delay line limit (synced Delay up to 1 s x Drift 200% + humanize)  - keep in sync with Voice.h
constexpr float kMaxSyncDelayMs = 1000.f; // longest delay the tempo-synced Delay may use
constexpr float kMaxDetuneCents = 400.f;   // hard limit for effective detune
constexpr float kMaxPhaseGapMs = 25.f;
constexpr float kLfoReserveMs = 3.0f;      // delay-line swing reserved for the LFO (part of reported latency)

// ---------------------------------------------------------------- parameter IDs
namespace id
{
    inline juce::String voice (int v, const char* name) { return "v" + juce::String (v + 1) + "_" + name; }

    constexpr const char *dry = "dry", *wet = "wet", *out = "out";
    constexpr const char *dryMute = "dry_mute", *wetMute = "wet_mute", *outMute = "out_mute";
    constexpr const char* latency = "latency_mode";
    constexpr const char *inMeter = "meter_in", *outMeter = "meter_out";
    constexpr const char* eqOn = "eq_enable";

    // per voice (use voice())
    constexpr const char *on = "on", *level = "level", *pan = "pan", *delay = "delay", *detune = "detune";
    constexpr const char *spreadEn = "spread_en", *driftEn = "drift_en", *shiftEn = "shift_en", *randEn = "rand_en";

    // group "link" buttons
    constexpr const char *linkLevel = "link_level", *linkPan = "link_pan", *linkDelay = "link_delay", *linkDetune = "link_detune";

    // global voice modifiers
    constexpr const char *spread = "stereo_spread", *drift = "time_drift", *shift = "detune_shift";

    // humanize
    constexpr const char* panGap = "pan_gap";          // minimum pan distance between the voices, in % of the full L-R width (0 = off)
    constexpr const char* phaseGap = "phase_gap";      // minimum delay distance between all voices (0 = off)
    constexpr const char *hmOn = "hm_on", *hmStatic = "hm_static", *hmAmount = "hm_amount", *hmPan = "hm_pan",
                         *hmDelay = "hm_delay", *hmDetune = "hm_detune", *hmThr = "hm_threshold", *hmTime = "hm_time";

    // tempo sync (voice Delay, detune LFO, humanize LFO) and humanize modes
    constexpr const char *delaySync = "delay_sync", *delayNote = "delay_note";
    constexpr const char *lfoSync = "lfo_sync", *lfoNote = "lfo_note";
    constexpr const char *hmMode = "hm_mode", *hmSync = "hm_sync", *hmLfoRate = "hm_lfo_rate", *hmLfoNote = "hm_lfo_note",
                         *hmLfoPhase = "hm_lfo_phase", *hmLfoOffset = "hm_lfo_offset", *hmLfoShape = "hm_lfo_shape", *hmWarp = "hm_warp";

    // detune LFO
    constexpr const char *lfoOn = "lfo_on", *lfoRate = "lfo_rate", *lfoAmount = "lfo_amount", *lfoShape = "lfo_shape",
                         *lfoPhase = "lfo_phase", *lfoOffset = "lfo_offset";

    // EQ  (bands: hp, b1, b2, b3, lp)
    inline juce::String eq (const char* band, const char* what) { return juce::String ("eq_") + band + "_" + what; }
}

enum class Group { Level = 0, Pan, Delay, Detune };
enum class Toggle { Spread = 0, Drift, Shift, Random };
enum class SpreadMode { RampUp = 0, RampDown, Random };

const char* groupParamName (Group g);          // "level", "pan", ...
const char* groupLinkId (Group g);
const char* toggleParamName (Toggle t);

juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

// ---------------------------------------------------------------- maths helpers
inline float dbToGain (float db) { return db <= -99.5f ? 0.f : std::pow (10.f, db * 0.05f); }
inline float gainToDb (float g)  { return g <= 1.0e-5f ? -100.f : 20.f * std::log10 (g); }
// JUCE prints String(x, 0) with many digits; this rounds properly
inline juce::String fmt (double v, int decimals) { return decimals <= 0 ? juce::String (juce::roundToInt (v)) : juce::String (v, decimals); }

// "fader taper": normalised 0..1 <-> -inf..maxDb  (bottom 3% = -inf..-60, rest linear in dB)
juce::NormalisableRange<float> dbRange (float maxDb);

// ---------------------------------------------------------------- note values (tempo sync)
// All note lengths, sorted by length (whole note = 4 beats; T = triplet, D = dotted).
struct NoteDef { const char* name; float beats; };
inline const NoteDef* noteDefs()
{
    static const NoteDef n[21] = { { "1/32T", 1.f / 12.f }, { "1/32", 0.125f }, { "1/16T", 1.f / 6.f }, { "1/32D", 0.1875f }, { "1/16", 0.25f },
        { "1/8T", 1.f / 3.f }, { "1/16D", 0.375f }, { "1/8", 0.5f }, { "1/4T", 2.f / 3.f }, { "1/8D", 0.75f }, { "1/4", 1.f },
        { "1/2T", 4.f / 3.f }, { "1/4D", 1.5f }, { "1/2", 2.f }, { "1T", 8.f / 3.f }, { "1/2D", 3.f }, { "1", 4.f },
        { "2T", 16.f / 3.f }, { "1D", 6.f }, { "2", 8.f }, { "2D", 12.f } };
    return n;
}
constexpr int kNumNotes = 21;
inline float noteMs (int note, float bpm) { return noteDefs()[juce::jlimit (0, kNumNotes - 1, note)].beats * 60000.f / juce::jmax (20.f, bpm); }

// Voice Delay in sync mode: step 0 = no delay, steps 1..21 = the notes (short to long). Only notes up to kMaxSyncDelayMs are offered.
constexpr int kDelaySteps = 22;
inline float delayStepMs (int step, float bpm) { return step <= 0 ? 0.f : noteMs (step - 1, bpm); }
inline int delayMaxStep (float bpm) { int m = 0; for (int s = 1; s < kDelaySteps; ++s) if (delayStepMs (s, bpm) <= kMaxSyncDelayMs) m = s; return m; }
inline int nearestDelayStep (float ms, float bpm)
{
    int best = 0; float bd = std::abs (ms);
    for (int s = 1; s <= delayMaxStep (bpm); ++s) { const float d = std::abs (ms - delayStepMs (s, bpm)); if (d < bd) { bd = d; best = s; } }
    return best;
}
inline const char* delayStepName (int step) { return step <= 0 ? "0" : noteDefs()[juce::jlimit (0, kNumNotes - 1, step - 1)].name; }

// LFO rates in sync mode: 18 steps, slow (2D) to fast (1/16T) - turning the knob up = faster, like the Hz rate
constexpr int kLfoSteps = 18;
inline int lfoNoteIndex (int step)        // step 0..17 -> index into noteDefs()
{
    static const int idx[kLfoSteps] = { 20, 19, 18, 17, 16, 15, 14, 13, 12, 11, 10, 9, 8, 7, 6, 5, 4, 2 };
    return idx[juce::jlimit (0, kLfoSteps - 1, step)];
}
inline float lfoStepBeats (int step) { return noteDefs()[lfoNoteIndex (step)].beats; }
inline float lfoStepHz (int step, float bpm) { return juce::jmax (20.f, bpm) / 60.f / lfoStepBeats (step); }
inline const char* lfoStepName (int step) { return noteDefs()[lfoNoteIndex (step)].name; }

// ---------------------------------------------------------------- effective voice values
struct VoiceValues
{
    bool on = false, spreadEn = true, driftEn = true, shiftEn = true, randEn = true;
    float levelDb = 0.f, pan = 0.f, delayMs = 0.f, detuneC = 0.f;
};
struct GlobalValues { float spread = 100.f, drift = 100.f, shift = 100.f; };   // percent
struct HumanizeOffsets { float pan = 0.f, delayMs = 0.f, detuneC = 0.f; };

struct Effective { float levelDb, pan, delayMs, detuneC; };

inline Effective effectiveValues (const VoiceValues& v, const GlobalValues& g, const HumanizeOffsets& h, bool humanizeOn)
{
    Effective e;
    e.levelDb = v.levelDb;
    float pan = v.spreadEn ? v.pan * g.spread * 0.01f : v.pan;
    float tim = v.driftEn ? v.delayMs * g.drift * 0.01f : v.delayMs;
    float det = v.shiftEn ? v.detuneC * g.shift * 0.01f : v.detuneC;
    if (humanizeOn && v.randEn) { pan += h.pan; tim += h.delayMs; det += h.detuneC; }
    e.pan = juce::jlimit (-1.f, 1.f, pan);
    e.delayMs = juce::jlimit (0.f, kMaxDelayLineMs, tim);
    e.detuneC = juce::jlimit (-kMaxDetuneCents, kMaxDetuneCents, det);
    return e;
}

// ---------------------------------------------------------------- phase gap
// Keeps the (already drifted / humanised) delays of the voices at least `gapMs` apart from each other and, optionally, from the
// dry signal (which sits at 0 ms).  Result = the delay set closest to the wanted one (least squares) that obeys the gap
// (isotonic regression on the sorted, gap-compensated values).  Works in place on a compact list of the active voices.
inline void applyPhaseGap (float* t, int n, float gapMs, bool dryAnchor, float maxMs = kMaxDelayMs, bool keepOrder = false)
{
    if (n <= 0 || gapMs <= 0.001f) return;
    int idx[kVoices]; for (int i = 0; i < n; ++i) idx[i] = i;
    if (! keepOrder) std::stable_sort (idx, idx + n, [t] (int a, int b) { return t[a] < t[b]; });   // keepOrder: t[] is already in the wanted order
    const int a0 = dryAnchor ? 1 : 0;
    float hiT = maxMs; for (int i = 0; i < n; ++i) hiT = juce::jmax (hiT, t[i]);
    hiT = juce::jmax (hiT, (float) (n - 1 + a0) * gapMs);
    // y_k = wanted_k - (k + a0) * gap  ->  must be non-decreasing, >= 0 and <= hiT - (n - 1 + a0) * gap
    float val[kVoices]; int cnt[kVoices]; int nb = 0;
    for (int k = 0; k < n; ++k)
    {
        float y = t[idx[k]] - (float) (k + a0) * gapMs; int c = 1;
        while (nb > 0 && val[nb - 1] > y) { y = (val[nb - 1] * (float) cnt[nb - 1] + y * (float) c) / (float) (cnt[nb - 1] + c); c += cnt[nb - 1]; --nb; }
        val[nb] = y; cnt[nb] = c; ++nb;
    }
    const float hiQ = hiT - (float) (n - 1 + a0) * gapMs;
    int k = 0;
    for (int b = 0; b < nb; ++b)
        for (int j = 0; j < cnt[b]; ++j, ++k)
            t[idx[k]] = juce::jlimit (0.f, juce::jmax (0.f, hiQ), val[b]) + (float) (k + a0) * gapMs;
}

// sessions / presets saved before TIMING was renamed to DELAY: translate their parameter ids ("v3_timing" -> "v3_delay", "hm_timing" -> "hm_delay", ...)
inline juce::String migrateLegacyId (const juce::String& id) { return id.contains ("timing") ? id.replace ("timing", "delay") : id; }
inline void migrateLegacyIds (juce::XmlElement& e)
{
    if (e.hasAttribute ("id")) e.setAttribute ("id", migrateLegacyId (e.getStringAttribute ("id")));
    for (auto* c : e.getChildIterator()) migrateLegacyIds (*c);
    // sessions / presets from the INSERT / SEND time: a SEND slot becomes "top input, top output" (taps the raw wet signal, feeds the EQ path)
    for (int s = 1; s <= 3; ++s)
    {
        const auto mode = "fx" + juce::String (s) + "_mode", inb = "fx" + juce::String (s) + "_inb", outb = "fx" + juce::String (s) + "_outb";
        juce::XmlElement* m = nullptr; bool has = false;
        for (auto* c : e.getChildIterator()) { if (c->getStringAttribute ("id") == mode) m = c; if (c->getStringAttribute ("id") == inb) has = true; }
        if (m == nullptr || has || m->getDoubleAttribute ("value") < 0.5) continue;
        for (const auto& nm : { inb, outb }) { auto* n = e.createNewChildElement (m->getTagName()); n->setAttribute ("id", nm); n->setAttribute ("value", 0.0); }
    }
}
} // namespace vd

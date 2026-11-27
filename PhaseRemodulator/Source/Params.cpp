#include "Params.h"
#include "FxSlot.h"

using namespace juce;

namespace vd
{
const char* groupParamName (Group g)
{
    switch (g) { case Group::Level: return id::level; case Group::Pan: return id::pan;
                 case Group::Delay: return id::delay; case Group::Detune: return id::detune; }
    return id::level;
}
const char* groupLinkId (Group g)
{
    switch (g) { case Group::Level: return id::linkLevel; case Group::Pan: return id::linkPan;
                 case Group::Delay: return id::linkDelay; case Group::Detune: return id::linkDetune; }
    return id::linkLevel;
}
const char* toggleParamName (Toggle t)
{
    switch (t) { case Toggle::Spread: return id::spreadEn; case Toggle::Drift: return id::driftEn;
                 case Toggle::Shift: return id::shiftEn; case Toggle::Random: return id::randEn; }
    return id::spreadEn;
}

NormalisableRange<float> dbRange (float maxDb)
{
    return { -100.f, maxDb,
             [maxDb] (float, float, float p) { return p < 0.03f ? -100.f + (p / 0.03f) * 40.f
                                                               : -60.f + (p - 0.03f) / 0.97f * (maxDb + 60.f); },
             [maxDb] (float, float, float db) { return db < -60.f ? jmax (0.f, (db + 100.f) / 40.f * 0.03f)
                                                                  : 0.03f + (db + 60.f) / (maxDb + 60.f) * 0.97f; },
             [] (float s, float e, float v) { return jlimit (s, e, v); } };
}

static String dbText (float v) { return v <= -99.5f ? String ("-inf") : String (v, 1); }
static float dbFromText (const String& t)
{
    auto s = t.trim().toLowerCase();
    if (s.startsWith ("-inf") || s == "inf" || s == "-" || s.isEmpty()) return -100.f;
    return s.getFloatValue();
}
static String panText (float v)
{
    if (v < -0.005f) return String (roundToInt (-v * 100.f)) + "L";
    if (v > 0.005f)  return String (roundToInt (v * 100.f)) + "R";
    return "C";
}
static float panFromText (const String& t)
{
    auto s = t.trim().toLowerCase();
    if (s.isEmpty() || s.startsWith ("c")) return 0.f;                        // "C" / "center"
    float n = s.containsAnyOf ("0123456789") ? s.retainCharacters ("0123456789.").getFloatValue() * 0.01f : 1.f;   // "L" / "R" alone = 100 %
    if (s.contains ("l") || s.startsWith ("-")) return -n;
    return n;
}

AudioProcessorValueTreeState::ParameterLayout createParameterLayout()
{
    using F = AudioParameterFloat; using B = AudioParameterBool; using C = AudioParameterChoice;
    using FA = AudioParameterFloatAttributes; using BA = AudioParameterBoolAttributes; using CA = AudioParameterChoiceAttributes;
    AudioProcessorValueTreeState::ParameterLayout L;
    auto pid = [] (const String& s) { return ParameterID { s, 1 }; };

    auto addDb = [&] (const String& i, const String& name, float maxDb, float def)
    {
        L.add (std::make_unique<F> (pid (i), name, dbRange (maxDb), def,
               FA().withLabel ("dB").withStringFromValueFunction ([] (float v, int) { return dbText (v); })
                   .withValueFromStringFunction (dbFromText)));
    };
    auto addRange = [&] (const String& i, const String& name, NormalisableRange<float> r, float def, const String& unit, int decimals)
    {
        L.add (std::make_unique<F> (pid (i), name, r, def,
               FA().withLabel (unit).withStringFromValueFunction ([decimals] (float v, int) { return fmt (v, decimals); })
                   .withValueFromStringFunction ([] (const String& t)
                   {   // accepts "3.02k" / "3.02 kHz" as well as plain numbers
                       float v = t.getFloatValue();
                       if (t.trim().toLowerCase().contains ("k")) v *= 1000.f;
                       return v;
                   })));
    };
    auto addBool = [&] (const String& i, const String& name, bool def, bool automatable = true)
    {
        L.add (std::make_unique<B> (pid (i), name, def, BA().withAutomatable (automatable)));
    };

    // ---- general
    addDb (id::dry, "Dry Level", 18.f, 0.f);
    addDb (id::wet, "Wet Level", 18.f, -6.f);
    addDb (id::out, "Output Level", 18.f, 0.f);
    addBool (id::dryMute, "Dry Mute", false);
    addBool (id::wetMute, "Wet Mute", false);
    addBool (id::outMute, "Output Mute", false);
    L.add (std::make_unique<C> (pid (id::latency), "Latency Mode", StringArray { "High Quality (120 ms)", "Low Latency (60 ms)", "Precise Shifter (15 ms)" }, 0,
                                CA().withAutomatable (false)));

    // ---- read-only meters the host can read (VST3: read-only output parameters)
    auto meterText = [] (float v, int) { return v <= -99.5f ? String ("-inf") : String (v, 1); };
    L.add (std::make_unique<F> (pid (id::inMeter), "Input Level (dBFS)", NormalisableRange<float> (-100.f, 6.f), -100.f,
                                FA().withCategory (AudioProcessorParameter::inputMeter).withAutomatable (false).withLabel ("dBFS")
                                    .withStringFromValueFunction (meterText)));
    L.add (std::make_unique<F> (pid (id::outMeter), "Output Level (dBFS)", NormalisableRange<float> (-100.f, 6.f), -100.f,
                                FA().withCategory (AudioProcessorParameter::outputMeter).withAutomatable (false).withLabel ("dBFS")
                                    .withStringFromValueFunction (meterText)));

    // ---- voices
    for (int v = 0; v < kVoices; ++v)
    {
        const String n = "Voice " + String (v + 1) + " ";
        addBool (id::voice (v, id::on), n + "On", v == 0);
        addDb (id::voice (v, id::level), n + "Level", 6.f, 0.f);
        L.add (std::make_unique<F> (pid (id::voice (v, id::pan)), n + "Pan", NormalisableRange<float> (-1.f, 1.f, 0.001f), 0.f,
                                    FA().withStringFromValueFunction ([] (float x, int) { return panText (x); })
                                        .withValueFromStringFunction (panFromText)));
        addRange (id::voice (v, id::delay), n + "Delay", NormalisableRange<float> (0.f, kMaxDelayMs, 0.1f), 0.f, "ms", 1);
        addRange (id::voice (v, id::detune), n + "Detune", NormalisableRange<float> (-50.f, 50.f, 0.1f), 0.f, "cents", 1);
        addBool (id::voice (v, id::delaySync), n + "Delay Sync", false);
        L.add (std::make_unique<F> (pid (id::voice (v, id::delayNote)), n + "Delay Note", NormalisableRange<float> (0.f, (float) (kDelaySteps - 1), 1.f), 5.f,
                                    FA().withStringFromValueFunction ([] (float x, int) { return String (delayStepName ((int) std::lround (x))); })
                                        .withValueFromStringFunction ([] (const String& t) { for (int s = 0; s < kDelaySteps; ++s) if (t.trim().equalsIgnoreCase (delayStepName (s))) return (float) s; return 5.f; })));
        addBool (id::voice (v, id::spreadEn), n + "Spread Enable", true);
        addBool (id::voice (v, id::driftEn), n + "Drift Enable", true);
        addBool (id::voice (v, id::shiftEn), n + "Shift Enable", true);
        addBool (id::voice (v, id::randEn), n + "Random Enable", true);
    }

    // ---- group link buttons (state only, not automatable)
    addBool (id::linkLevel, "Link Level", false, false);
    addBool (id::linkPan, "Link Pan", false, false);
    addBool (id::linkDelay, "Link Delay", false, false);
    addBool (id::linkDetune, "Link Detune", false, false);

    // ---- global modifiers
    addRange (id::spread, "Stereo Spread", NormalisableRange<float> (0.f, 200.f, 0.1f), 100.f, "%", 0);
    addRange (id::drift, "Time Drift", NormalisableRange<float> (0.f, 200.f, 0.1f), 100.f, "%", 0);
    addRange (id::shift, "Detune Shift", NormalisableRange<float> (0.f, 200.f, 0.1f), 100.f, "%", 0);

    // ---- phase gap (global): minimum delay distance between the voices
    L.add (std::make_unique<F> (pid (id::phaseGap), "Phase Gap", NormalisableRange<float> (0.f, kMaxPhaseGapMs, 0.1f), 0.f,
           FA().withLabel ("ms").withStringFromValueFunction ([] (float v, int) { return v < 0.05f ? String ("OFF") : String (v, 1); })
               .withValueFromStringFunction ([] (const String& t) { auto s = t.trim().toLowerCase(); return s.startsWith ("off") ? 0.f : s.getFloatValue(); })));

    L.add (std::make_unique<F> (pid (id::panGap), "Pan Gap", NormalisableRange<float> (0.f, 100.f, 1.f), 0.f,
           FA().withLabel ("%").withStringFromValueFunction ([] (float v, int) { return v < 0.5f ? String ("OFF") : String ((int) std::lround (v)); })
               .withValueFromStringFunction ([] (const String& t) { auto s = t.trim().toLowerCase(); return s.startsWith ("off") ? 0.f : s.getFloatValue(); })));

    // ---- humanize
    addBool (id::hmOn, "Humanize On", false);
    L.add (std::make_unique<C> (pid (id::hmStatic), "Humanize Sequence", StringArray { "DYNAMIC", "STATIC", "TIMECODE" }, 1, CA().withAutomatable (false)));   // old projects: 0 / 1 = DYNAMIC / STATIC
    addRange (id::hmAmount, "Humanize Amount", NormalisableRange<float> (0.f, 100.f, 0.1f), 30.f, "%", 0);
    addRange (id::hmPan, "Humanize Pan", NormalisableRange<float> (0.f, 200.f, 0.1f), 50.f, "%", 0);
    addRange (id::hmDelay, "Humanize Delay", NormalisableRange<float> (0.f, 200.f, 0.1f), 20.f, "%", 0);
    addRange (id::hmDetune, "Humanize Detune", NormalisableRange<float> (0.f, 200.f, 0.1f), 50.f, "%", 0);
    L.add (std::make_unique<C> (pid (id::hmMode), "Humanize Mode", StringArray { "Gate", "Warp", "LFO" }, 0, CA().withAutomatable (false)));
    addBool (id::hmSync, "Humanize LFO Sync", false);
    {
        NormalisableRange<float> r (0.f, 8.f, 0.001f); r.setSkewForCentre (2.f);                // up to 8 Hz, fine steps at the slow end
        addRange (id::hmLfoRate, "Humanize LFO Rate", r, 0.5f, "Hz", 3);
    }
    L.add (std::make_unique<F> (pid (id::hmLfoNote), "Humanize LFO Note", NormalisableRange<float> (0.f, (float) (kLfoSteps - 1), 1.f), 10.f,
                                FA().withStringFromValueFunction ([] (float x, int) { return String (lfoStepName ((int) std::lround (x))); })));
    L.add (std::make_unique<C> (pid (id::hmLfoShape), "Humanize LFO Shape", StringArray { "Sine", "Saw", "Triangle", "Square", "Random Step", "Random Smooth" }, 0));
    addRange (id::hmLfoPhase, "Humanize LFO Shift", NormalisableRange<float> (0.f, 100.f, 0.1f), 100.f, "%", 0);        // spreads the voices over the cycle
    addRange (id::hmLfoOffset, "Humanize LFO Phase", NormalisableRange<float> (0.f, 360.f, 1.f), 0.f, "deg", 0);       // moves the whole LFO
    L.add (std::make_unique<F> (pid (id::hmWarp), "Humanize Warp Level", NormalisableRange<float> (1.f, 10.f, 0.1f), 5.f,
                                FA().withAutomatable (false).withStringFromValueFunction ([] (float x, int) { return x > 9.95f ? String ("TRANS") : String (x, 1); })));
    addRange (id::hmThr, "Humanize Threshold", NormalisableRange<float> (-48.f, 0.f, 0.1f), -30.f, "dBFS", 1);
    {
        NormalisableRange<float> r (0.f, 5000.f, 1.f, 0.4f);
        addRange (id::hmTime, "Humanize Time", r, 300.f, "ms", 0);
    }

    // ---- detune LFO
    addBool (id::lfoOn, "Detune LFO On", false);
    addBool (id::lfoSync, "Detune LFO Sync", false);
    L.add (std::make_unique<F> (pid (id::lfoNote), "Detune LFO Note", NormalisableRange<float> (0.f, (float) (kLfoSteps - 1), 1.f), 10.f,
                                FA().withStringFromValueFunction ([] (float x, int) { return String (lfoStepName ((int) std::lround (x))); })));
    addRange (id::lfoRate, "LFO Rate", NormalisableRange<float> (0.f, 3.f, 0.001f), 0.5f, "Hz", 3);
    addRange (id::lfoAmount, "LFO Amount", NormalisableRange<float> (0.f, 50.f, 0.1f), 10.f, "cents", 1);
    L.add (std::make_unique<C> (pid (id::lfoShape), "LFO Shape", StringArray { "Sine", "Saw", "Triangle", "Square", "Random Step", "Random Smooth" }, 0));
    addRange (id::lfoPhase, "LFO Shift", NormalisableRange<float> (0.f, 100.f, 0.1f), 100.f, "%", 0);
    addRange (id::lfoOffset, "LFO Phase", NormalisableRange<float> (0.f, 360.f, 1.f), 0.f, "deg", 0);

    // ---- EQ (applied to the additional voices only)
    addBool (id::eqOn, "EQ On", true);
    auto freqRange = [] (float lo, float hi, float centre) { NormalisableRange<float> r (lo, hi, 0.01f); r.setSkewForCentre (centre); return r; };
    addBool (id::eq ("hp", "on"), "EQ HP On", false);
    addRange (id::eq ("hp", "f"), "EQ HP Freq", freqRange (20.f, 1000.f, 140.f), 100.f, "Hz", 0);
    addBool (id::eq ("lp", "on"), "EQ LP On", false);
    addRange (id::eq ("lp", "f"), "EQ LP Freq", freqRange (1000.f, 20000.f, 4500.f), 12000.f, "Hz", 0);
    const char* bands[3] = { "b1", "b2", "b3" };
    const float defF[3] = { 250.f, 1000.f, 4000.f };
    for (int b = 0; b < 3; ++b)
    {
        const String n = "EQ Band " + String (b + 1) + " ";
        addBool (id::eq (bands[b], "on"), n + "On", true);
        addRange (id::eq (bands[b], "f"), n + "Freq", freqRange (20.f, 20000.f, 632.f), defF[b], "Hz", 0);
        addRange (id::eq (bands[b], "g"), n + "Gain", NormalisableRange<float> (-15.f, 15.f, 0.1f), 0.f, "dB", 1);
        addRange (id::eq (bands[b], "q"), n + "Q", freqRange (0.1f, 10.f, 1.f), 1.f, "", 2);
    }
    // ---- FX slots (Airwindows): selection, INSERT / SEND, DRY/WET (INSERT) or LEVEL (SEND), and up to nine generic effect parameters
    {
        StringArray names; names.add ("Off");
        for (const auto& d : fx::registry()) names.add (d.label);
        for (int s = 0; s < 3; ++s)
        {
            const String n = "FX" + String (s + 1) + " ";
            L.add (std::make_unique<C> (pid (id::fx (s, "type")), n + "Effect", names, 0));
            L.add (std::make_unique<C> (pid (id::fx (s, "mode")), n + "Mode", StringArray { "Insert", "Send" }, 0));
            addRange (id::fx (s, "mix"), n + "Dry/Wet", NormalisableRange<float> (0.f, 100.f, 0.1f), 100.f, "%", 0);
            addBool (id::fx (s, "bypass"), n + "Bypass", false);
            addRange (id::fx (s, "level"), n + "Level", NormalisableRange<float> (-60.f, 12.f, 0.1f), 0.f, "dB", 1);
            addBool (id::fx (s, "inb"), n + "Input Bottom", true);                 // pins: input from the previous slot (true) or from the raw wet voices (false)
            addBool (id::fx (s, "outb"), n + "Output Bottom", true);               // output to the next slot (true) or to the EQ path (false)
            for (int k = 0; k < fx::kMaxParams; ++k)
                L.add (std::make_unique<F> (pid (id::fx (s, "p" + String (k))), n + "Param " + String (k + 1), NormalisableRange<float> (0.f, 1.f, 0.f), 0.5f,
                                            FA().withStringFromValueFunction ([] (float x, int) { return String (x, 3); })));
        }
    }
    return L;
}
} // namespace vd

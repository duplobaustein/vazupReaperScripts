#include "FxSlot.h"
#include "Params.h"

using namespace juce;

namespace vd
{
static bool isOwnDryWet (const String& n)
{
    const auto s = n.trim().toLowerCase();
    return s == "dry/wet" || s == "inv/wet" || s == "wet" || s == "wetness";
}

// Measures the processing delay of an effect: noise goes through a fresh instance (default values, 100 % wet) and the lag with the best
// normalised correlation to the input is the latency.  Only for effects that process the signal in place (dynamics, EQ, saturation, lo-fi,
// stereo): delays, reverbs and modulation effects are time-based by design and count as 0.
static int measureLatency (const fx::FxDef& def, double sr, const FxInfo& info)
{
    if (def.category == 3 || def.category == 6 || def.category == 7) return 0;       // Modulation, Delay, Reverb
    int best = 0; double bestC = 0.8;                                                // need a clear match, otherwise 0
    for (float amp : { 0.2f, 0.01f })
    {
        AirwinConsolidatedBase::defaultSampleRate = (float) sr;
        std::unique_ptr<AudioEffect> m (def.create (0)); m->setSampleRate ((float) sr);
        for (int k = 0; k < info.nParams; ++k) m->setParameter (k, k == info.hidden ? 1.f : info.defaults[(size_t) k]);
        const int N = 16384; std::vector<float> x ((size_t) N), yl ((size_t) N), yr ((size_t) N); unsigned s = 0x12345678u;
        for (auto& v : x) { s = s * 1664525u + 1013904223u; v = amp * ((float) ((s >> 8) & 0xffff) / 32767.5f - 1.f); }
        for (int pos = 0; pos < N; pos += 512)
        {
            float* in[2] = { x.data() + pos, x.data() + pos }; float* out[2] = { yl.data() + pos, yr.data() + pos };
            m->processReplacing (in, out, 512);
        }
        double ee = 0, ex = 0; for (int n = 4000; n < N - kMaxFxLatency; ++n) ex += (double) x[(size_t) n] * x[(size_t) n];
        for (int lag = 0; lag <= kMaxFxLatency; ++lag)
        {
            double a = 0, e = 0;
            for (int n = 4000; n < N - kMaxFxLatency; ++n) { a += (double) yl[(size_t) (n + lag)] * x[(size_t) n]; e += (double) yl[(size_t) (n + lag)] * yl[(size_t) (n + lag)]; }
            const double c = (e > 1.0e-12 && ex > 0.0) ? a / std::sqrt (e * ex) : 0.0;
            if (c > bestC) { bestC = c; best = lag; }
        }
        (void) ee;
    }
    return best;
}

void FxSlot::bind (AudioProcessorValueTreeState& a, int s)
{
    apvts = &a; slot = s;
    pType = a.getRawParameterValue (id::fx (s, "type")); pMix = a.getRawParameterValue (id::fx (s, "mix")); pLevel = a.getRawParameterValue (id::fx (s, "level")); pBypass = a.getRawParameterValue (id::fx (s, "bypass"));
    for (int k = 0; k < fx::kMaxParams; ++k) pP[(size_t) k] = a.getRawParameterValue (id::fx (s, "p" + String (k)));
    lastP.fill (-1.f);
}

void FxSlot::rebuild (double sampleRate, bool force)
{
    const int t = jlimit (0, (int) fx::registry().size(), (int) *pType);
    if (! force && t == loadedType && sampleRate == sr) return;
    sr = sampleRate;
    std::unique_ptr<AudioEffect> nf, nd; FxInfo ni; ni.type = t;
    if (t > 0)
    {
        const auto& def = fx::registry()[(size_t) (t - 1)];
        AirwinConsolidatedBase::defaultSampleRate = (float) sampleRate;
        nf.reset (def.create (0)); nd.reset (def.create (0));
        nf->setSampleRate ((float) sampleRate); nd->setSampleRate ((float) sampleRate);
        for (int k = 0; k < fx::kMaxParams; ++k)
        {
            char buf[kVstMaxParamStrLen + 1] = {};
            nd->getParameterName (k, buf);
            if (buf[0] == 0) break;
            ni.names[(size_t) k] = String (buf).trim(); ni.nParams = k + 1;
            ni.defaults[(size_t) k] = nd->getParameter (k);
            if (isOwnDryWet (ni.names[(size_t) k])) { ni.hidden = k; ni.defaults[(size_t) k] = 1.f; }
        }
        ni.latency = measureLatency (def, sampleRate, ni);
        for (int k = 0; k < ni.nParams; ++k)
        {
            const float v = k == ni.hidden ? 1.f : jlimit (0.f, 1.f, pP[(size_t) k]->load());
            nf->setParameter (k, v); nd->setParameter (k, v);
        }
    }
    {
        const SpinLock::ScopedLockType sl (lock);
        std::swap (effect, nf); std::swap (display, nd); inf = ni; loadedType = t;
        lastP.fill (-1.f); mixPrev = -1.f;
        delL.assign (512, 0.f); delR.assign (512, 0.f); delPos = 0;
    }
}

void FxSlot::process (const float* inL, const float* inR, float* outL, float* outR, int n, float* tmpL, float* tmpR)
{
    auto passThrough = [&] { std::copy (inL, inL + n, outL); std::copy (inR, inR + n, outR); };
    if ((int) *pType <= 0) { mixPrev = -1.f; levelPrev = -1.f; passThrough(); return; }
    const SpinLock::ScopedTryLockType tl (lock);
    if (! tl.isLocked() || effect == nullptr) { passThrough(); return; }
    for (int k = 0; k < inf.nParams; ++k)
    {
        const float v = k == inf.hidden ? 1.f : jlimit (0.f, 1.f, pP[(size_t) k]->load());
        if (v != lastP[(size_t) k]) { effect->setParameter (k, v); lastP[(size_t) k] = v; }
    }
    float* in[2] = { const_cast<float*> (inL), const_cast<float*> (inR) }; float* out[2] = { tmpL, tmpR };
    effect->processReplacing (in, out, n);
    const float g1 = *pBypass > 0.5f ? 0.f : *pMix * 0.01f, g0 = mixPrev < 0.f ? g1 : mixPrev; mixPrev = g1;
    const float lv1 = *pLevel <= -59.9f ? 0.f : std::pow (10.f, *pLevel * 0.05f), lv0 = levelPrev < 0.f ? lv1 : levelPrev; levelPrev = lv1;
    const int L = jlimit (0, kMaxFxLatency, inf.latency);
    for (int i = 0; i < n; ++i)
    {
        const float g = g0 + (g1 - g0) * (float) (i + 1) / (float) n;
        float ol = tmpL[i], orr = tmpR[i];
        if (! std::isfinite (ol)) ol = 0.f;
        if (! std::isfinite (orr)) orr = 0.f;
        float dl = inL[i], dr = inR[i];
        if (L > 0)
        {   // the passing signal waits as long as the effect needs, so dry and wet stay aligned
            delL[(size_t) delPos] = dl; delR[(size_t) delPos] = dr;
            const size_t rp = (size_t) ((delPos - L) & 511); dl = delL[rp]; dr = delR[rp]; delPos = (delPos + 1) & 511;
        }
        const float lg = lv0 + (lv1 - lv0) * (float) (i + 1) / (float) n;
        outL[i] = (dl + (ol - dl) * g) * lg; outR[i] = (dr + (orr - dr) * g) * lg;
    }
}

String FxSlot::paramText (int k)
{
    if (display == nullptr || k < 0 || k >= inf.nParams) return {};
    for (int i = 0; i < inf.nParams; ++i) display->setParameter (i, i == inf.hidden ? 1.f : jlimit (0.f, 1.f, pP[(size_t) i]->load()));
    char d[kVstMaxParamStrLen * 2 + 2] = {}, l[kVstMaxParamStrLen * 2 + 2] = {};
    display->getParameterDisplay (k, d); display->getParameterLabel (k, l);
    return (String (d).trim() + " " + String (l).trim()).trim();
}

void FxSlot::resetToDefaults()
{
    for (int k = 0; k < fx::kMaxParams; ++k)
        if (auto* p = apvts->getParameter (id::fx (slot, "p" + String (k))))
        {
            const float v = k < inf.nParams ? inf.defaults[(size_t) k] : 0.5f;
            p->beginChangeGesture(); p->setValueNotifyingHost (jlimit (0.f, 1.f, v)); p->endChangeGesture();
        }
}

void FxSlot::selectType (int type)
{
    if (auto* p = apvts->getParameter (id::fx (slot, "type")))
    { p->beginChangeGesture(); p->setValueNotifyingHost (p->convertTo0to1 ((float) type)); p->endChangeGesture(); }
    rebuild (sr, true);
    resetToDefaults();
}
}

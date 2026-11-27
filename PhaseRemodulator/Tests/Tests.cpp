// Headless tests for the Phase Remodulator: drives the real AudioProcessor with test signals and checks the results
// against the specification.   Usage:  PhaseRemodulatorTests [--snapshot out.png [scale]] [--perf]
#include "../Source/UI/Controls.h"
#include "../Source/FxSlot.h"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <juce_audio_formats/juce_audio_formats.h>
#include "PluginProcessor.h"
#include "PluginEditor.h"

using namespace juce;
namespace
{
int failures = 0, checks = 0;
void check (bool ok, const String& what, const String& detail = {})
{
    ++checks; if (! ok) ++failures;
    std::printf ("  [%s] %s %s\n", ok ? "PASS" : "FAIL", what.toRawUTF8(), detail.toRawUTF8());
}
String num (double v, int d = 2) { return String (v, d); }

struct Rig
{
    PhaseRemodulatorProcessor p; double sr; int block;
    explicit Rig (double sampleRate = 48000.0, int blockSize = 512) : sr (sampleRate), block (blockSize)
    {
        p.setHumanizeSeed (12345u);                      // deterministic tests (the plugin picks a random seed per instance)
        p.setRateAndBufferSizeDetails (sr, block); p.prepareToPlay (sr, block);
        set (vd::id::voice (0, vd::id::on), 0);          // start with every voice off
        set (vd::id::wet, 0.f);
    }
    void set (const String& id, float v) { p.setReal (id, v); }
    void reprepare() { p.prepareToPlay (sr, block); }
    int latency() { return p.getLatencySamples(); }

    void run (const std::vector<float>& inL, const std::vector<float>& inR, std::vector<float>& outL, std::vector<float>& outR)
    {
        const int n = (int) inL.size(); outL.assign ((size_t) n, 0.f); outR.assign ((size_t) n, 0.f);
        AudioBuffer<float> buf (2, block); MidiBuffer midi;
        for (int pos = 0; pos < n; pos += block)
        {
            const int m = jmin (block, n - pos);
            buf.setSize (2, m, false, false, true);
            buf.copyFrom (0, 0, inL.data() + pos, m); buf.copyFrom (1, 0, inR.data() + pos, m);
            p.processBlock (buf, midi);
            std::copy (buf.getReadPointer (0), buf.getReadPointer (0) + m, outL.begin() + pos);
            std::copy (buf.getReadPointer (1), buf.getReadPointer (1) + m, outR.begin() + pos);
        }
    }
};

std::vector<float> noise (int n, float amp = 0.3f, int seed = 7)
{
    Random r (seed); std::vector<float> x ((size_t) n); for (auto& v : x) v = amp * (r.nextFloat() * 2.f - 1.f); return x;
}
// 6-harmonic "vowel-like" tone
std::vector<float> tone (int n, double sr, double f0 = 220.0, float amp = 0.4f)
{
    std::vector<float> x ((size_t) n);
    for (int i = 0; i < n; ++i) { double s = 0; for (int k = 1; k <= 6; ++k) s += std::sin (2.0 * MathConstants<double>::pi * f0 * k * i / sr) / k; x[(size_t) i] = (float) (amp * s / 1.5); }
    return x;
}
std::vector<float> sumMono (const std::vector<float>& a, const std::vector<float>& b)
{ std::vector<float> m (a.size()); for (size_t i = 0; i < a.size(); ++i) m[i] = 0.5f * (a[i] + b[i]); return m; }

// lag (samples) of the best match of y against x within [0,maxLag]
int bestLag (const std::vector<float>& x, const std::vector<float>& y, int from, int len, int maxLag)
{
    double best = -1e300; int bl = 0;
    for (int lag = 0; lag <= maxLag; ++lag)
    {
        double a = 0; for (int i = from; i < from + len; ++i) a += (double) x[(size_t) i] * y[(size_t) (i + lag)];
        if (a > best) { best = a; bl = lag; }
    }
    return bl;
}
float peakOf (const std::vector<float>& x, int a, int b) { float p = 0; for (int i = a; i < b; ++i) p = jmax (p, std::abs (x[(size_t) i])); return p; }
double rmsOf (const std::vector<float>& x, int a, int b) { double s = 0; for (int i = a; i < b; ++i) s += (double) x[(size_t) i] * x[(size_t) i]; return std::sqrt (s / jmax (1, b - a)); }

// frequency of the strongest component near f0 (windowed DFT scan + parabolic interpolation)
double measureFreq (const std::vector<float>& x, int from, int len, double sr, double f0, double span)
{
    const double step = 0.02; const int nb = (int) (2 * span / step) + 1;
    std::vector<double> mag ((size_t) nb);
    for (int b = 0; b < nb; ++b)
    {
        const double f = f0 - span + b * step, w = 2.0 * MathConstants<double>::pi * f / sr;
        double re = 0, im = 0;
        for (int i = 0; i < len; ++i) { const double h = 0.5 - 0.5 * std::cos (2.0 * MathConstants<double>::pi * i / len); re += h * x[(size_t) (from + i)] * std::cos (w * i); im -= h * x[(size_t) (from + i)] * std::sin (w * i); }
        mag[(size_t) b] = std::hypot (re, im);
    }
    int k = (int) (std::max_element (mag.begin(), mag.end()) - mag.begin());
    double off = 0; if (k > 0 && k < nb - 1) { const double a = mag[(size_t) k - 1], b = mag[(size_t) k], c = mag[(size_t) k + 1]; off = 0.5 * (a - c) / (a - 2 * b + c); }
    return f0 - span + (k + off) * step;
}
double cents (double f, double f0) { return 1200.0 * std::log2 (f / f0); }

// Instantaneous frequency deviation (cents) of the 220 Hz fundamental via quadrature demodulation, then the amplitude of
// its component at the LFO rate.
double lfoDepthCents (const std::vector<float>& x, double sr, double f0, double rate, int from, int to)
{
    const int N = (int) x.size(); const int win = (int) std::lround (sr / f0 * 2.0);
    std::vector<double> re ((size_t) N), im ((size_t) N);
    for (int i = 0; i < N; ++i) { const double w = 2 * MathConstants<double>::pi * f0 * i / sr; re[(size_t) i] = x[(size_t) i] * std::cos (w); im[(size_t) i] = -x[(size_t) i] * std::sin (w); }
    auto ma = [&] (std::vector<double>& v) { std::vector<double> o (v.size(), 0.0); double s = 0; for (int i = 0; i < (int) v.size(); ++i) { s += v[(size_t) i]; if (i >= win) s -= v[(size_t) (i - win)]; o[(size_t) i] = s / win; } v = o; };
    ma (re); ma (im); ma (re); ma (im);
    std::vector<double> fc; std::vector<double> t;
    for (int i = from + 1; i < to; ++i)
    {
        double dph = std::atan2 (im[(size_t) i], re[(size_t) i]) - std::atan2 (im[(size_t) i - 1], re[(size_t) i - 1]);
        while (dph > MathConstants<double>::pi) dph -= 2 * MathConstants<double>::pi; while (dph < -MathConstants<double>::pi) dph += 2 * MathConstants<double>::pi;
        const double f = f0 + dph * sr / (2 * MathConstants<double>::pi); fc.push_back (cents (jmax (50.0, f), f0)); t.push_back (i / sr);
    }
    double mean = 0; for (double c : fc) mean += c; mean /= (double) fc.size();
    double s = 0, c2 = 0, ss = 0, cc = 0, sc = 0, ys = 0, yc = 0;
    for (size_t i = 0; i < fc.size(); ++i) { const double a = std::sin (2 * MathConstants<double>::pi * rate * t[i]), b = std::cos (2 * MathConstants<double>::pi * rate * t[i]), y = fc[i] - mean; ss += a * a; cc += b * b; sc += a * b; ys += y * a; yc += y * b; (void) s; (void) c2; }
    const double det = ss * cc - sc * sc, A = (ys * cc - yc * sc) / det, B = (yc * ss - ys * sc) / det;
    return std::hypot (A, B);
}
} // namespace

// =================================================================================================================
static String modeName (int m) { return m == 0 ? "HQ" : m == 1 ? "LOW" : "SHIFTER"; }

static void testLatencyAndDry()
{
    std::printf ("\n== Latency & dry path ==\n");
    for (int mode = 0; mode < 3; ++mode)
    {
        Rig r; r.set (vd::id::latency, (float) mode); r.reprepare();
        const int L = r.latency();
        std::vector<float> x ((size_t) 48000, 0.f), y ((size_t) 48000, 0.f), oL, oR;
        x[1000] = 0.5f; y[1000] = -0.25f;
        r.run (x, y, oL, oR);
        int pk = 0; for (int i = 0; i < 48000; ++i) if (std::abs (oL[(size_t) i]) > std::abs (oL[(size_t) pk])) pk = i;
        check (pk == 1000 + L, String ("mode ") + modeName (mode) + ": dry impulse delayed by reported latency", "(L=" + String (L) + " = " + num (1000.0 * L / 48000.0, 1) + " ms, found at +" + String (pk - 1000) + ")");
        check (std::abs (oL[(size_t) pk] - 0.5f) < 1e-4f && std::abs (oR[(size_t) pk] + 0.25f) < 1e-4f, "dry passes untouched at 0 dB (stereo kept)");
    }
    { Rig q; q.set (vd::id::latency, 2.f); q.reprepare(); const int Ls = q.latency();
      check (Ls > 480 && Ls < 1000, "SHIFTER latency is ~15 ms", "(" + String (Ls) + " samples = " + num (1000.0 * Ls / 48000.0, 1) + " ms)"); }
    Rig r; const int L = r.latency();
    check (L >= 2880 + 144 && L <= 5760 + 200, "HQ latency is ~120 ms engine + 3 ms LFO reserve + 3 samples", "(" + String (L) + ")");
    // dry fader / output fader / mute
    std::vector<float> x = noise (20000), oL, oR; r.set (vd::id::dry, -6.f); r.set (vd::id::out, -6.f);
    r.run (x, x, oL, oR);
    const double ratio = rmsOf (oL, L + 4000, 20000) / rmsOf (x, 4000, 20000 - L);
    check (std::abs (ratio / 0.2512 - 1.0) < 0.01, "dry -6 dB and out -6 dB => -12 dB", "(ratio " + num (ratio, 4) + ", expect 0.2512)");
    r.set (vd::id::dryMute, 1); r.run (x, x, oL, oR);
    check (rmsOf (oL, 10000, 20000) < 1e-4, "dry mute silences the dry signal");
}

static void testWetAlignment()
{
    std::printf ("\n== Wet voice alignment with the dry signal ==\n");
    for (int mode = 0; mode < 3; ++mode)
    {
        Rig r; r.set (vd::id::latency, (float) mode); r.reprepare();
        const int L = r.latency();
        r.set (vd::id::dryMute, 1); r.set (vd::id::voice (0, vd::id::on), 1);
        auto x = noise (48000); std::vector<float> oL, oR; r.run (x, x, oL, oR);
        const int lag = bestLag (x, oL, 2000, 12000, L + 600);
        check (std::abs (lag - L) <= 1, String ("mode ") + modeName (mode) + ": voice (0 detune, 0 delay) lines up with the delayed dry", "(lag " + String (lag) + ", L " + String (L) + ")");
    }
}

static void testDetune()
{
    std::printf ("\n== Detune accuracy ==\n");
    for (float c : { 25.f, 50.f, -50.f })
        for (int mode = 0; mode < 3; ++mode)
        {
            Rig r; r.set (vd::id::latency, (float) mode); r.reprepare();
            r.set (vd::id::dryMute, 1); r.set (vd::id::voice (0, vd::id::on), 1); r.set (vd::id::voice (0, vd::id::detune), c);
            auto x = tone (48000 * 6, 48000.0); std::vector<float> oL, oR; r.run (x, x, oL, oR);
            const double f = measureFreq (oL, 48000 * 2, 48000 * 3, 48000.0, 220.0 * std::pow (2.0, c / 1200.0), 6.0);
            const double got = cents (f, 220.0);
            // NB: on a pure sine (worst case) the STFT engine is only accurate to about +-20 cents for small shifts
            if (mode == 2) check (std::abs (got - c) < 3.0, String ("detune ") + String (c, 0) + " cents, SHIFTER is pitch-exact (< 3 cents error)", "(measured " + num (got, 1) + ")");
            check (std::abs (got - c) < 22.0, String ("detune ") + String (c, 0) + " cents, " + modeName (mode), "(measured " + num (got, 1) + ")");
        }
}

static void testEffectiveValues()
{
    std::printf ("\n== Spread / Drift / Shift maths ==\n");
    Rig r;
    r.set (vd::id::voice (0, vd::id::on), 1); r.set (vd::id::voice (0, vd::id::pan), 0.6f); r.set (vd::id::voice (0, vd::id::delay), 100.f); r.set (vd::id::voice (0, vd::id::detune), 40.f);
    r.set (vd::id::spread, 100.f); r.set (vd::id::drift, 100.f); r.set (vd::id::shift, 100.f);
    auto e = r.p.effectiveVoice (0);
    check (std::abs (e.pan - 0.6f) < 1e-4f && std::abs (e.delayMs - 100.f) < 1e-3f && std::abs (e.detuneC - 40.f) < 1e-3f, "100% => values exactly as set");
    r.set (vd::id::spread, 200.f); r.set (vd::id::drift, 200.f); r.set (vd::id::shift, 200.f);
    e = r.p.effectiveVoice (0);
    check (std::abs (e.pan - 1.0f) < 1e-4f, "stereo spread 200%: 0.6 -> doubled, clamped to fully right", "(" + num (e.pan, 3) + ")");
    check (std::abs (e.delayMs - 200.f) < 1e-2f, "time drift 200% doubles the delay", "(" + num (e.delayMs) + " ms)");
    check (std::abs (e.detuneC - 80.f) < 1e-2f, "detune shift 200% doubles the detune", "(" + num (e.detuneC) + " c)");
    r.set (vd::id::spread, 0.f); r.set (vd::id::drift, 0.f); r.set (vd::id::shift, 0.f);
    e = r.p.effectiveVoice (0);
    check (e.pan == 0.f && e.delayMs == 0.f && e.detuneC == 0.f, "all three at 0% => no pan / delay / detune");
    r.set (vd::id::voice (0, vd::id::spreadEn), 0); r.set (vd::id::voice (0, vd::id::driftEn), 0); r.set (vd::id::voice (0, vd::id::shiftEn), 0);
    e = r.p.effectiveVoice (0);
    check (std::abs (e.pan - 0.6f) < 1e-4f && std::abs (e.delayMs - 100.f) < 1e-3f && std::abs (e.detuneC - 40.f) < 1e-3f, "enable switches off => voice ignores the global modifiers");
}

static void testPanAndDelay()
{
    std::printf ("\n== Pan law and delay ==\n");
    auto x = noise (48000);
    for (float pan : { -1.f, 0.f, 1.f })
    {
        Rig r; const int L = r.latency();
        r.set (vd::id::dryMute, 1); r.set (vd::id::voice (0, vd::id::on), 1); r.set (vd::id::voice (0, vd::id::pan), pan);
        std::vector<float> oL, oR; r.run (x, x, oL, oR);
        const double rl = rmsOf (oL, L + 8000, 40000), rr = rmsOf (oR, L + 8000, 40000), ri = rmsOf (x, 8000, 40000);
        if (pan == 0.f) check (std::abs (rl - rr) < 0.01 * ri && std::abs (cents (rl / ri, 0.7071)) < 25, "pan centre: equal L/R, -3 dB each (constant power)", "(" + num (rl / ri, 3) + ")");
        else if (pan < 0) check (rr < 0.01 * ri && rl / ri > 0.95, "pan 100% L: left only", "(L " + num (rl / ri, 3) + ", R " + num (rr / ri, 4) + ")");
        else check (rl < 0.01 * ri && rr / ri > 0.95, "pan 100% R: right only", "(L " + num (rl / ri, 4) + ", R " + num (rr / ri, 3) + ")");
    }
    for (float drift : { 100.f, 50.f })
    {
        Rig r; const int L = r.latency();
        r.set (vd::id::dryMute, 1); r.set (vd::id::voice (0, vd::id::on), 1); r.set (vd::id::voice (0, vd::id::delay), 50.f); r.set (vd::id::drift, drift);
        std::vector<float> oL, oR; r.run (x, x, oL, oR);
        const int expect = L + (int) std::lround (50.0 * drift / 100.0 * 48.0);
        const int lag = bestLag (x, oL, 2000, 12000, expect + 300);
        check (std::abs (lag - expect) <= 1, "delay 50 ms, drift " + String (drift, 0) + "% => delayed by " + num (50.0 * drift / 100.0, 0) + " ms", "(extra lag " + String (lag - L) + " samples, expect " + String (expect - L) + ")");
    }
}

static void testLfo()
{
    std::printf ("\n== Detune LFO (delay-line + engine blend) ==\n");
    struct Case { float rate, amount; int shape; double minRatio, maxRatio; };
    const Case cases[] = { { 3.f, 20.f, 0, 0.9, 1.1 }, { 3.f, 50.f, 0, 0.9, 1.1 }, { 2.f, 50.f, 0, 0.85, 1.15 }, { 1.f, 50.f, 0, 0.7, 1.3 }, { 0.5f, 40.f, 0, 0.7, 1.3 } };
    for (int mode = 0; mode < 3; ++mode)
        for (const auto& c : cases)
        {
            Rig r; r.set (vd::id::latency, (float) mode); r.reprepare();
            r.set (vd::id::dryMute, 1); r.set (vd::id::voice (0, vd::id::on), 1);
            r.set (vd::id::lfoOn, 1); r.set (vd::id::lfoRate, c.rate); r.set (vd::id::lfoAmount, c.amount); r.set (vd::id::lfoShape, (float) c.shape);
            auto x = tone (48000 * 12, 48000.0); std::vector<float> oL, oR; r.run (x, x, oL, oR);
            const double d = lfoDepthCents (oL, 48000.0, 220.0, c.rate, 48000 * 3, 48000 * 11);
            const double expect = c.shape == 0 ? c.amount : c.amount;
            check (d > expect * c.minRatio && d < expect * c.maxRatio, modeName (mode) + ": sine LFO " + num (c.rate, 1) + " Hz +-" + num (c.amount, 0) + " c", "(measured +-" + num (d, 1) + " c)");
        }
}

static void testHumanize()
{
    std::printf ("\n== Humanize trigger logic ==\n");
    auto runScenario = [] (int seq, std::vector<float>& offsetsAtEnd, std::vector<int>& ledEvents, uint32_t seed = 4242u, int diceAt = -1, int dice = 0)
    {
        Rig r; r.p.setHumanizeSeed (seed); r.set (vd::id::hmOn, 1); r.set (vd::id::hmStatic, (float) seq); r.set (vd::id::hmAmount, 100.f);
        r.set (vd::id::hmThr, -30.f); r.set (vd::id::hmTime, 100.f);
        for (int v = 0; v < 3; ++v) r.set (vd::id::voice (v, vd::id::on), 1);
        // 1 s loud tone, 0.6 s silence, 1 s loud, 0.6 s silence
        const int sr = 48000; std::vector<float> x; auto t1 = tone (sr, sr, 220, 0.5f);
        x.insert (x.end(), t1.begin(), t1.end()); x.insert (x.end(), (size_t) (0.6 * sr), 0.f); x.insert (x.end(), t1.begin(), t1.end()); x.insert (x.end(), (size_t) (0.6 * sr), 0.f);
        AudioBuffer<float> buf (2, r.block); MidiBuffer midi; bool prev = false;
        float prevOff = 0;
        for (size_t pos = 0; pos + (size_t) r.block <= x.size(); pos += (size_t) r.block)
        {
            buf.copyFrom (0, 0, x.data() + pos, r.block); buf.copyFrom (1, 0, x.data() + pos, r.block);
            if (diceAt >= 0 && (int) (pos / (size_t) r.block) == diceAt) { if (dice == 1) r.p.rerollSeed(); else r.p.rerollHere(); }
            r.p.processBlock (buf, midi);
            const bool led = r.p.getHumanizeLed();
            if (led != prev) { ledEvents.push_back ((int) ((pos / (size_t) r.block)) * (led ? 1 : -1)); prev = led; }
            if (pos == (size_t) (1.55 * sr) / (size_t) r.block * (size_t) r.block) prevOff = r.p.getHumanizeOffsets (1).detuneC;
        }
        offsetsAtEnd = { prevOff, r.p.getHumanizeOffsets (0).pan, r.p.getHumanizeOffsets (1).delayMs, r.p.getHumanizeOffsets (2).detuneC };
    };
    std::vector<float> a, b, c; std::vector<int> la, lb, lc;
    runScenario (true, a, la); runScenario (true, b, lb); runScenario (false, c, lc);
    {   // per-instance seed, TIMECODE and the two dice
        std::vector<float> s1, s2, t1, t2, t3, t4, t5, t6; std::vector<int> l;
        runScenario (1, s1, l, 111u); runScenario (1, s2, l, 222u);
        check (s1 != s2, "STATIC: another instance seed gives another set of values");
        runScenario (2, t1, l, 111u); runScenario (2, t2, l, 111u); runScenario (2, t3, l, 222u);
        check (t1 == t2, "TIMECODE: same seed and same song position give identical values");
        check (t1 != t3, "TIMECODE: another instance seed gives other values at the same position");
        runScenario (2, t4, l, 111u, 40, 2);     // dice 2 after the first trigger (the values in effect then are re-rolled), in the 40th block (~0.43 s)
        runScenario (2, t5, l, 111u, 40, 1);     // dice 1: new seed
        runScenario (2, t6, l, 111u, 30, 2);     // dice 2 before the first trigger (nothing to re-roll at that point except the start window)
        check (t4 != t1 || t6 != t1, "TIMECODE: dice 2 re-rolls the values in effect at the current position");
        check (t5 != t1, "TIMECODE: dice 1 brings a totally new value set");
    }
    const double blk = 512.0 / 48000.0;
    bool ledOk = la.size() == 3 && la[0] > 0 && la[1] < 0 && la[2] > 0;   // on, off (signal back), on - the scenario ends in silence
    check (ledOk, "LED lights when the signal stays below the threshold and goes out when it rises again", "(events " + String (la.size()) + ")");
    if (la.size() >= 2) check (std::abs ((la[0] * blk) - (1.0 + 0.1 + 0.02)) < 0.06, "first trigger ~Humanize Time (100 ms) after the signal dropped", "(at " + num (la[0] * blk, 3) + " s)");
    check (a == b && la == lb, "static mode: two runs produce identical humanize values and delay");
    check (std::abs (a[1]) > 1e-4f || std::abs (a[2]) > 1e-4f, "humanize offsets are non-zero after a trigger", "(pan " + num (a[1], 3) + ", delay " + num (a[2], 1) + " ms, detune " + num (a[3], 1) + " c)");
    // pure maths: amount 45%, pan 100%, delay 100% -> offset <= 0.45 * range
    Rig r; r.set (vd::id::hmOn, 1); r.set (vd::id::hmAmount, 45.f); r.set (vd::id::hmThr, -20.f); r.set (vd::id::hmTime, 0.f); r.set (vd::id::voice (0, vd::id::on), 1);
    std::vector<float> sil ((size_t) 48000, 0.f), oL, oR; r.run (sil, sil, oL, oR);
    float maxPan = 0, maxT = 0, maxD = 0;
    for (int k = 0; k < 6; ++k) { auto o = r.p.getHumanizeOffsets (0); maxPan = jmax (maxPan, std::abs (o.pan)); maxT = jmax (maxT, std::abs (o.delayMs)); maxD = jmax (maxD, std::abs (o.detuneC)); }
    check (maxPan <= 0.45f + 1e-3f && maxT <= 0.45f * 200.f + 0.1f && maxD <= 0.45f * 50.f + 0.1f, "amount 45% bounds the offsets (pan <= 0.45, delay <= 90 ms, detune <= 22.5 c)", "(" + num (maxPan, 3) + " / " + num (maxT, 1) + " / " + num (maxD, 1) + ")");
}


static void testFineControl()
{
    std::printf ("\n== Shift fine control ==\n");
    Rig r;
    for (const String& id : std::initializer_list<String> { vd::id::voice (0, vd::id::level), vd::id::voice (0, vd::id::pan), String (vd::id::hmAmount), String (vd::id::hmLfoPhase), String (vd::id::lfoAmount), vd::id::voice (0, vd::id::detune) })
    {
        r.set (vd::id::hmLfoPhase, 50.f); vd::ui::Knob k (r.p, id, "X");
        const auto before = r.p.apvts.getParameter (id)->getCurrentValueAsText();
        k.nudge (1); const auto up = r.p.apvts.getParameter (id)->getCurrentValueAsText();
        k.nudge (-2); const auto down = r.p.apvts.getParameter (id)->getCurrentValueAsText();
        check (before != up && up != down && before != down, String ("one nudge changes the displayed value: ") + id, "(" + down + " | " + before + " | " + up + ")");
    }
}

static void testRandomLfo()
{
    std::printf ("\n== Random LFO shapes ==\n");
    bool stepOk = true, smoothOk = true; float mn = 1e9f, mx = -1e9f;
    for (int k = 0; k < 40; ++k)
    {
        const float a = vd::lfoValueAbs (4, k + 0.1), b = vd::lfoValueAbs (4, k + 0.9); stepOk &= a == b;
        mn = std::min (mn, a); mx = std::max (mx, a);
        smoothOk &= std::abs (vd::lfoValueAbs (5, k + 1.0 - 1e-6) - vd::lfoValueAbs (5, k + 1.0 + 1e-6)) < 1e-3f;
    }
    check (stepOk, "Random Step holds one value per cycle (sample & hold)");
    check (smoothOk, "Random Smooth is continuous at the cycle borders");
    check (mn < -0.3f && mx > 0.3f && mn >= -1.001f && mx <= 1.001f, "random values cover the range", "(" + num (mn, 2) + " .. " + num (mx, 2) + ")");
    for (int shape : { 4, 5 })
    {
        Rig r; r.set (vd::id::voice (0, vd::id::on), 1); r.set (vd::id::lfoOn, 1); r.set (vd::id::lfoShape, (float) shape); r.set (vd::id::lfoRate, 2.f); r.set (vd::id::lfoAmount, 30.f);
        r.set (vd::id::hmOn, 1); r.set (vd::id::hmMode, 2); r.set (vd::id::hmLfoShape, (float) shape); r.set (vd::id::hmAmount, 50.f);
        auto x = tone (48000 * 2, 48000.0, 220.0, 0.4f); std::vector<float> oL, oR; r.run (x, x, oL, oR);
        bool finite = true; for (float s : oL) finite &= std::isfinite (s) && std::abs (s) < 4.f;
        check (finite && rmsOf (oL, 48000, 96000) > 0.01, String ("shape ") + String (shape) + ": TUNE LFO and Humanize LFO render finite, audible output");
    }
}

static void testFx()
{
    std::printf ("\n== FX slots (Airwindows) ==\n");
    const auto& reg = vd::fx::registry();
    check (reg.size() == 78, "all 78 selected Airwindows effects are registered", "(" + String ((int) reg.size()) + ")");
    int bad = 0, hidden = 0, maxP = 0; String badNames; double worstMs = 0; String worstName;
    for (size_t i = 0; i < reg.size(); ++i)
    {
        bool ok = true;
        for (double sr : { 44100.0, 48000.0, 96000.0 })
        {
            Rig r (sr, 512); r.set (vd::id::voice (0, vd::id::on), 1); r.set (vd::id::dry, -100.f);
            auto& slot = r.p.fxSlot (0); slot.selectType ((int) i + 1);
            const auto& inf = slot.info(); maxP = std::max (maxP, inf.nParams); if (sr == 48000.0 && inf.hidden >= 0) ++hidden;
            if (inf.nParams > vd::fx::kMaxParams) ok = false;      // (Spiral, GuitarConditioner and VerbSevens have no parameters at all)
            for (int k = 0; k < inf.nParams; ++k) if (inf.names[(size_t) k].isEmpty()) ok = false;
            auto x = tone ((int) sr, sr, 220.0, 0.4f); auto n = noise ((int) sr, 0.2f, 3); for (size_t j = 0; j < x.size(); ++j) x[j] += n[j];
            std::vector<float> oL, oR;
            for (int pass = 0; pass < (sr == 48000.0 ? 3 : 1); ++pass)         // defaults, then random parameter values (INSERT), then random values as SEND
            {
                if (pass > 0) { Random rr (1234 + (int) i * 7 + pass); for (int k = 0; k < vd::fx::kMaxParams; ++k) r.set (vd::id::fx (0, "p" + String (k)), rr.nextFloat()); }
                r.set (vd::id::fx (0, "inb"), pass == 2 ? 0.f : 1.f); r.set (vd::id::fx (0, "outb"), pass == 2 ? 0.f : 1.f);
                const auto t0 = Time::getMillisecondCounterHiRes(); r.run (x, x, oL, oR);
                if (sr == 48000.0 && pass == 0) { const double ms = Time::getMillisecondCounterHiRes() - t0; if (ms > worstMs) { worstMs = ms; worstName = reg[i].label; } }
                for (size_t j = 0; j < oL.size(); ++j) if (! std::isfinite (oL[j]) || ! std::isfinite (oR[j]) || std::abs (oL[j]) > 30.f || std::abs (oR[j]) > 30.f) { ok = false; break; }
            }
        }
        if (! ok) { ++bad; badNames << reg[i].label << " "; }
    }
    check (bad == 0, "every effect: 0..9 named parameters, finite and bounded output at 44.1 / 48 / 96 kHz (defaults, random values, as INSERT and SEND)", badNames);
    check (hidden > 40 && maxP == 9, "own dry/wet knobs are detected and hidden", "(" + String (hidden) + " effects have one, max " + String (maxP) + " parameters, 1 s of audio takes at most " + num (worstMs, 0) + " ms for " + worstName + ")");

    // latency: measured per effect, reported to the host and compensated
    {
        String list; int silkenT = 0;
        for (size_t i = 0; i < reg.size(); ++i)
        {
            Rig r; r.p.fxSlot (0).selectType ((int) i + 1);
            const int L = r.p.fxSlot (0).latency(); if (L > 0) list << reg[i].id << "=" << L << " ";
            if (String (reg[i].id) == "Silken") silkenT = (int) i + 1;
            if (reg[i].category == 3 || reg[i].category == 6 || reg[i].category == 7) if (L != 0) { check (false, String ("time-based effect must report 0 latency: ") + reg[i].id); }
        }
        std::printf ("  (effects with a measured latency at 48 kHz: %s)\n", list.toRawUTF8());
        auto sig = tone (48000, 48000.0, 220.0, 0.4f);
        auto go = [&] (bool withFx, std::vector<float>& o, int& lat)
        {
            Rig r; r.set (vd::id::voice (0, vd::id::on), 1); r.set (vd::id::dry, 0.f); r.set (vd::id::eqOn, 0.f);
            if (withFx) { r.p.selectFx (0, silkenT); r.set (vd::id::fx (0, "mix"), 0.f); }
            lat = r.p.getLatencySamples(); std::vector<float> oR; r.run (sig, sig, o, oR);
        };
        std::vector<float> o0, o1; int l0 = 0, l1 = 0; go (false, o0, l0); go (true, o1, l1);
        const int dL = l1 - l0;
        double d = 0; for (int n = 12000; n < 40000; ++n) d = std::max (d, (double) std::abs (o1[(size_t) (n + dL)] - o0[(size_t) n]));
        check (dL > 0 && dL <= 64, "an effect with latency (Silken) raises the plugin latency by its measured value", "(+" + String (dL) + " samples)");
        check (d < 1e-3, "the passing signal and the dry signal are delayed by that value: nothing is misaligned (SEND at level 0)", "(max diff " + num (d, 6) + ")");
    }
    // routing
    auto base = tone (48000, 48000.0, 220.0, 0.4f);
    auto render = [&] (std::function<void (Rig&)> setup, std::vector<float>& o)
    {
        Rig r; r.set (vd::id::voice (0, vd::id::on), 1); r.set (vd::id::dry, -100.f); setup (r);
        std::vector<float> oR; r.run (base, base, o, oR);
    };
    int tubeT = 0, hyperT = 0; for (size_t i = 0; i < reg.size(); ++i) { if (String (reg[i].id) == "Tube2") tubeT = (int) i + 1; if (String (reg[i].id) == "Hypersoft") hyperT = (int) i + 1; }
    std::vector<float> none, ins0, send0, X, XY, sendX, chain;
    render ([] (Rig&) {}, none);
    render ([&] (Rig& r) { r.p.fxSlot (0).selectType (tubeT); r.set (vd::id::fx (0, "p0"), 0.9f); r.set (vd::id::fx (0, "mix"), 0.f); }, ins0);
    render ([&] (Rig& r) { r.p.fxSlot (0).selectType (tubeT); r.set (vd::id::fx (0, "p0"), 0.9f); r.set (vd::id::fx (0, "inb"), 0.f); r.set (vd::id::fx (0, "outb"), 0.f); r.set (vd::id::fx (0, "mix"), 0.f); }, send0);
    auto diff = [] (const std::vector<float>& a, const std::vector<float>& b) { double d = 0; for (size_t i = 0; i < a.size(); ++i) d = std::max (d, (double) std::abs (a[i] - b[i])); return d; };
    check (diff (none, ins0) < 1e-4, "INSERT at 0 % equals no effect", "(" + num (diff (none, ins0), 6) + ")");
    check (diff (none, send0) < 1e-4, "SEND at level 0 equals no effect", "(" + num (diff (none, send0), 6) + ")");
    std::vector<float> bypI, bypS;
    render ([&] (Rig& r) { r.p.fxSlot (0).selectType (tubeT); r.set (vd::id::fx (0, "p0"), 0.9f); r.set (vd::id::fx (0, "bypass"), 1.f); }, bypI);
    render ([&] (Rig& r) { r.p.fxSlot (0).selectType (tubeT); r.set (vd::id::fx (0, "p0"), 0.9f); r.set (vd::id::fx (0, "inb"), 0.f); r.set (vd::id::fx (0, "outb"), 0.f); r.set (vd::id::fx (0, "bypass"), 1.f); }, bypS);
    check (diff (none, bypI) < 1e-4 && diff (none, bypS) < 1e-4, "BYPASS silences the effect (chained and top-wired)", "(" + num (diff (none, bypI), 6) + " / " + num (diff (none, bypS), 6) + ")");
    render ([&] (Rig& r) { r.p.fxSlot (0).selectType (tubeT); r.set (vd::id::fx (0, "p0"), 0.9f); r.set (vd::id::fx (0, "p1"), 0.8f); }, X);
    render ([&] (Rig& r) { r.p.fxSlot (0).selectType (tubeT); r.set (vd::id::fx (0, "p0"), 0.9f); r.set (vd::id::fx (0, "p1"), 0.8f); r.set (vd::id::fx (0, "inb"), 0.f); r.set (vd::id::fx (0, "outb"), 0.f); }, sendX);
    check (diff (X, sendX) < 1e-4, "a lone slot wired top-in / top-out sounds the same as the chain wiring", "(" + num (diff (X, sendX), 6) + ")");
    check (diff (none, X) > 0.01, "the effect really changes the sound (Tube2 pushed)");
    // two slots: Tube2 in slot 1, Hypersoft in slot 2, wired in different ways
    auto wire = [&] (Rig& r, bool in2Bottom, bool out1Bottom, bool out2Bottom)
    {
        r.p.fxSlot (0).selectType (tubeT); r.set (vd::id::fx (0, "p0"), 0.9f); r.set (vd::id::fx (0, "p1"), 0.8f);
        r.p.fxSlot (1).selectType (hyperT);
        r.set (vd::id::fx (0, "outb"), out1Bottom ? 1.f : 0.f); r.set (vd::id::fx (1, "inb"), in2Bottom ? 1.f : 0.f); r.set (vd::id::fx (1, "outb"), out2Bottom ? 1.f : 0.f);
    };
    std::vector<float> serial, par1, par2, par3, Craw;
    render ([&] (Rig& r) { wire (r, true, true, true); }, serial);                       // Hypersoft(Tube2(x))
    render ([&] (Rig& r) { r.p.fxSlot (1).selectType (hyperT); }, Craw);                 // Hypersoft(x)
    render ([&] (Rig& r) { wire (r, false, false, false); }, par1);                      // both from the raw signal, both into the EQ path
    render ([&] (Rig& r) { wire (r, true, false, false); }, par2);                       // slot 2 wants slot 1, but slot 1 does not offer it: hard-wired to the raw signal
    render ([&] (Rig& r) { wire (r, false, true, false); }, par3);                       // slot 1 offers its output, nobody takes it: hard-wired to the EQ path
    std::vector<float> expP (X.size()); for (size_t i = 0; i < expP.size(); ++i) expP[i] = X[i] + Craw[i];
    check (diff (serial, par1) > 0.01, "serial wiring differs from parallel wiring");
    check (diff (expP, par1) < 3e-3, "top inputs / top outputs: both slots hear the raw signal and their outputs add up in the EQ path", "(" + num (diff (expP, par1), 6) + ")");
    check (diff (expP, par2) < 3e-3, "a bottom input without an earlier bottom output is hard-wired to the raw signal", "(" + num (diff (expP, par2), 6) + ")");
    check (diff (expP, par3) < 3e-3, "a bottom output that nobody takes is hard-wired to the EQ path", "(" + num (diff (expP, par3), 6) + ")");
    {   // latency alignment of parallel paths and the route logic
        const bool on[3] = { true, true, true }, inB[3] = { false, true, true }, outB[3] = { true, false, false }; const int lat[3] = { 10, 4, 7 };
        const auto r = vd::computeFxRoute (on, inB, outB, lat);
        check (r.src[0] == -1 && r.src[1] == 0 && r.src[2] == 0 && r.toEq[1] == true && r.toEq[2] == true && ! r.toEq[0], "route: slot 1 feeds slots 2 and 3 only when slot 1 is the last bottom output before them");
        check (r.total == 17 && r.align[1] == 3 && r.align[2] == 0, "route: the shorter path is delayed to match the longer one", "(total " + String (r.total) + ")");
        const bool off[3] = { false, false, false }; check (! vd::computeFxRoute (off, inB, outB, lat).anyActive, "route: no active slot - the raw signal goes straight on");
    }
    {   // dragging a slot: effect and settings move along with it
        Rig r; r.p.fxSlot (0).selectType (tubeT); r.set (vd::id::fx (0, "p0"), 0.9f); r.set (vd::id::fx (0, "outb"), 0.f); r.p.fxSlot (2).selectType (hyperT);
        r.p.moveFxSlot (0, 2); r.p.fxSlot (0).rebuild (48000.0, false); r.p.fxSlot (1).rebuild (48000.0, false); r.p.fxSlot (2).rebuild (48000.0, false);
        check (r.p.fxSlot (0).info().type == 0 && r.p.fxSlot (1).info().type == hyperT && r.p.fxSlot (2).info().type == tubeT
               && std::abs (r.p.getReal (vd::id::fx (2, "p0")) - 0.9f) < 1e-3f && r.p.getReal (vd::id::fx (2, "outb")) < 0.5f, "moving slot 1 to position 3 shifts the others and carries the settings and pins along");
    }
    {   // sessions from the INSERT / SEND time: SEND becomes top-in / top-out
        Rig a; a.p.fxSlot (1).selectType (hyperT);
        MemoryBlock mb; a.p.getStateInformation (mb);
        auto xml = AudioProcessor::getXmlFromBinary (mb.getData(), (int) mb.getSize());
        for (auto* c : xml->getChildIterator()) { const auto id = c->getStringAttribute ("id"); if (id == "fx2_inb" || id == "fx2_outb") c->setAttribute ("id", "unused_" + id); if (id == "fx2_mode") c->setAttribute ("value", 1.0); }
        MemoryBlock mb2; AudioProcessor::copyXmlToBinary (*xml, mb2);
        Rig b; b.p.setStateInformation (mb2.getData(), (int) mb2.getSize());
        check (b.p.getReal (vd::id::fx (1, "inb")) < 0.5f && b.p.getReal (vd::id::fx (1, "outb")) < 0.5f && b.p.getReal (vd::id::fx (0, "inb")) > 0.5f, "an old session with a SEND slot loads as top-in / top-out, INSERT slots stay chained");
    }
    {   // slot LEVEL: -6 dB at the output; the moved slot carries its level along
        std::vector<float> lv;
        render ([&] (Rig& r) { r.p.fxSlot (0).selectType (tubeT); r.set (vd::id::fx (0, "mix"), 0.f); r.set (vd::id::fx (0, "level"), -6.f); }, lv);
        double worst = 0; for (size_t i = 20000; i < none.size(); ++i) worst = std::max (worst, (double) std::abs (lv[i] - none[i] * 0.5012f));
        check (worst < 1e-3, "slot LEVEL of -6 dB lowers the slot output by 6 dB", "(" + num (worst, 6) + ")");
    }
    {   // LFO PHASE (0..360 deg) shifts the whole LFO: 180 deg sounds different, 360 deg equals 0
        auto lfoRender = [&] (float deg, bool hm)
        {
            std::vector<float> o;
            render ([&] (Rig& r) { r.set (vd::id::voice (0, vd::id::on), 1); r.set (vd::id::lfoOn, 1); r.set (vd::id::lfoRate, 2.f); r.set (vd::id::lfoAmount, 50.f); r.set (vd::id::lfoShape, 0.f);
                                   r.set (vd::id::lfoOffset, deg); (void) hm; }, o);
            return o;
        };
        auto a0 = lfoRender (0.f, false), a180 = lfoRender (180.f, false), a360 = lfoRender (360.f, false);
        check (diff (a0, a180) > 0.01, "LFO PHASE of 180 deg changes the detune movement", "(" + num (diff (a0, a180), 6) + ")");
        check (diff (a0, a360) < 1e-3, "LFO PHASE of 360 deg equals 0 deg", "(" + num (diff (a0, a360), 6) + ")");
    }
    // state
    {
        Rig a; a.p.fxSlot (1).selectType (hyperT); a.set (vd::id::fx (1, "inb"), 0.f); a.set (vd::id::fx (1, "mix"), 37.f); a.set (vd::id::fx (1, "p0"), 0.123f);
        MemoryBlock mb; a.p.getStateInformation (mb);
        Rig b; b.p.setStateInformation (mb.getData(), (int) mb.getSize()); b.p.fxSlot (1).rebuild (48000.0, false);
        check (b.p.fxSlot (1).info().type == hyperT && std::abs (b.p.getReal (vd::id::fx (1, "p0")) - 0.123f) < 1e-3f && std::abs (b.p.getReal (vd::id::fx (1, "mix")) - 37.f) < 0.1f && b.p.getReal (vd::id::fx (1, "inb")) < 0.5f,
              "effect, pins, level and parameters survive a save/restore");
    }
}

static void testSync()
{
    std::printf ("\n== Sync, WARP and Humanize LFO ==\n");
    check (std::abs (vd::noteMs (10, 120.f) - 500.f) < 0.01f && std::abs (vd::noteMs (1, 120.f) - 62.5f) < 0.01f, "note table: 1/4 = 500 ms and 1/32 = 62.5 ms at 120 BPM");
    check (std::abs (vd::delayStepMs (vd::delayMaxStep (120.f), 120.f) - 1000.f) < 0.01f && vd::delayStepMs (vd::delayMaxStep (60.f), 60.f) <= 1000.f && vd::delayMaxStep (60.f) < vd::delayMaxStep (120.f) + 1,
           "Delay offers only notes up to 1 s and the range follows the tempo");
    check (vd::nearestDelayStep (130.f, 120.f) == 5 && vd::nearestDelayStep (1.f, 120.f) == 0, "nearest note for a millisecond value (130 ms -> 1/16, ~0 -> 0)");

    // a synced voice behaves exactly like a manually set voice with the same delay
    auto render = [] (bool synced, std::vector<float>& oL, std::vector<float>& oR)
    {
        Rig r; r.set (vd::id::dry, -100.f); r.set (vd::id::voice (0, vd::id::on), 1);
        if (synced) { r.set (vd::id::voice (0, vd::id::delaySync), 1); r.set (vd::id::voice (0, vd::id::delayNote), 5.f); }     // step 5 = 1/16 (125 ms at 120 BPM)
        else r.set (vd::id::voice (0, vd::id::delay), 125.f);
        auto x = tone (48000, 48000.0, 220.0, 0.4f); r.run (x, x, oL, oR);
    };
    std::vector<float> aL, aR, bL, bR; render (true, aL, aR); render (false, bL, bR);
    double diff = 0; for (size_t i = 0; i < aL.size(); ++i) diff = std::max (diff, (double) std::abs (aL[i] - bL[i]));
    check (diff < 1e-4, "synced 1/16 equals a manual 125 ms delay", "(max diff " + num (diff, 6) + ")");

    // group tools snap synced voices to the nearest note instead of skipping them
    {
        Rig r; for (int v = 0; v < 3; ++v) r.set (vd::id::voice (v, vd::id::on), 1);
        r.set (vd::id::voice (1, vd::id::delaySync), 1);
        r.p.groupSpread (vd::Group::Delay, vd::SpreadMode::RampUp, 10.f, 90.f);
        const float t1 = r.p.voiceDelayMs (1);
        bool isNote = false; for (int s = 1; s <= vd::delayMaxStep (120.f); ++s) isNote |= std::abs (vd::delayStepMs (s, 120.f) - t1) < 0.01f;
        check (isNote && t1 > 10.f && t1 < 90.f + 40.f, "group spread moves a synced voice to the nearest note", "(" + num (t1, 1) + " ms)");
        check (std::abs (r.p.getReal (vd::id::voice (0, vd::id::delay)) - 10.f) < 0.5f, "group spread still sets the free voices in ms");
    }

    // WARP: level n moves the values by at most n/10, TRANS draws new ones
    {
        Rig r; r.set (vd::id::hmOn, 1); r.set (vd::id::hmMode, 1); r.set (vd::id::hmAmount, 100.f); r.set (vd::id::voice (0, vd::id::on), 1);
        std::vector<float> sil ((size_t) 24000, 0.f), oL, oR; r.run (sil, sil, oL, oR);
        r.p.requestWarp (10); r.run (sil, sil, oL, oR);
        const auto o1 = r.p.getHumanizeOffsets (0);
        r.p.requestWarp (1); r.run (sil, sil, oL, oR);
        const auto o2 = r.p.getHumanizeOffsets (0);
        check (std::abs (o1.pan) > 1e-4f || std::abs (o1.delayMs) > 1e-3f, "WARP TRANS draws new random offsets");
        check (std::abs (o2.pan - o1.pan) <= 0.1f + 1e-3f && std::abs (o2.detuneC - o1.detuneC) <= 5.f + 0.05f, "WARP level 1 changes the values by at most 1/10",
               "(pan " + num (o1.pan, 3) + " -> " + num (o2.pan, 3) + ")");
        MemoryBlock mb; r.p.getStateInformation (mb);
        Rig q; q.p.setStateInformation (mb.getData(), (int) mb.getSize()); q.run (sil, sil, oL, oR);
        const auto o3 = q.p.getHumanizeOffsets (0);
        check (std::abs (o3.pan - o2.pan) < 1e-3f && std::abs (o3.delayMs - o2.delayMs) < 0.3f, "humanize offsets are saved with the project", "(pan " + num (o2.pan, 3) + " / " + num (o3.pan, 3) + ", delay " + num (o2.delayMs, 3) + " / " + num (o3.delayMs, 3) + ")");
    }

    // Humanize LFO: offsets stay between 0 and the Amount, and the LFO moves them
    {
        Rig r; r.set (vd::id::hmOn, 1); r.set (vd::id::hmMode, 2); r.set (vd::id::hmAmount, 50.f); r.set (vd::id::hmLfoRate, 3.f); r.set (vd::id::hmLfoShape, 0.f); r.set (vd::id::voice (0, vd::id::on), 1);
        std::vector<float> sil ((size_t) 4800, 0.f), oL, oR; float mn = 1e9f, mx = -1e9f, maxAbs = 0.f;
        for (int k = 0; k < 120; ++k) { r.run (sil, sil, oL, oR); const auto o = r.p.getHumanizeOffsets (0); mn = std::min (mn, o.delayMs); mx = std::max (mx, o.delayMs); maxAbs = std::max (maxAbs, std::abs (o.delayMs)); }
        check (maxAbs <= 0.5f * 200.f + 0.5f && mx - mn > 0.5f, "Humanize LFO modulates the offsets within the Amount", "(delay " + num (mn, 1) + " .. " + num (mx, 1) + " ms)");
    }
    // WARP level = LFO depth: the swing of the offsets grows from level 1 to TRANS; the LFO now reaches 8 Hz
    {
        float swing[3] = {}; const float lv[3] = { 1.f, 5.f, 10.f };
        for (int j = 0; j < 3; ++j)
        {
            Rig r; r.set (vd::id::hmOn, 1); r.set (vd::id::hmMode, 2); r.set (vd::id::hmAmount, 100.f); r.set (vd::id::hmDelay, 100.f); r.set (vd::id::hmLfoRate, 8.f); r.set (vd::id::hmLfoShape, 0.f);
            r.set (vd::id::hmWarp, lv[j]); r.set (vd::id::voice (0, vd::id::on), 1); r.set (vd::id::voice (1, vd::id::on), 1);
            std::vector<float> sil ((size_t) 2400, 0.f), oL, oR; float mn = 1e9f, mx = -1e9f;
            for (int k = 0; k < 160; ++k) { r.run (sil, sil, oL, oR); if (k < 40) continue; const auto o = r.p.getHumanizeOffsets (0); mn = std::min (mn, o.delayMs); mx = std::max (mx, o.delayMs); }
            swing[j] = mx - mn;
        }
        check (swing[0] > 0.f && swing[0] < swing[1] && swing[1] < swing[2], "WARP in LFO mode: higher level = wilder LFO swing (8 Hz)", "(level 1: " + num (swing[0], 1) + " ms, 5: " + num (swing[1], 1) + " ms, TRANS: " + num (swing[2], 1) + " ms)");
    }
}

static void testGroupButtons()
{
    std::printf ("\n== Group buttons ==\n");
    {
        juce::XmlElement x ("Params"); auto* a = x.createNewChildElement ("PARAM"); a->setAttribute ("id", "v3_timing"); auto* b = x.createNewChildElement ("PARAM"); b->setAttribute ("id", "hm_timing");
        vd::migrateLegacyIds (x);
        check (a->getStringAttribute ("id") == vd::id::voice (2, vd::id::delay) && b->getStringAttribute ("id") == vd::id::hmDelay, "sessions and presets saved with the old TIMING ids still load (renamed to DELAY)");
    }
    Rig r;
    for (int v = 0; v < 5; ++v) r.set (vd::id::voice (v, vd::id::on), 1);
    r.set (vd::id::voice (0, vd::id::pan), -1.f); r.set (vd::id::voice (4, vd::id::pan), 1.f);
    r.p.groupSpread (vd::Group::Pan);
    bool ok = true; for (int v = 0; v < 5; ++v) ok &= std::abs (r.p.getReal (vd::id::voice (v, vd::id::pan)) - (-1.f + 0.5f * (float) v)) < 0.01f;
    check (ok, "SPREAD pan: evenly from lowest to highest, in voice order left -> right");
    for (int v = 0; v < 5; ++v) r.set (vd::id::voice (v, vd::id::delay), 30.f);
    r.set (vd::id::voice (0, vd::id::delay), 10.f); r.set (vd::id::voice (4, vd::id::delay), 50.f);
    r.p.groupSpread (vd::Group::Delay);
    std::vector<float> t; for (int v = 0; v < 5; ++v) t.push_back (r.p.getReal (vd::id::voice (v, vd::id::delay)));
    auto s = t; std::sort (s.begin(), s.end());
    bool even = true; for (int i = 0; i < 5; ++i) even &= std::abs (s[(size_t) i] - (10.f + 10.f * (float) i)) < 0.2f;
    check (even, "SPREAD delay: values evenly between lowest (10) and highest (50)", "(random order: " + String (t[0], 0) + "," + String (t[1], 0) + "," + String (t[2], 0) + "," + String (t[3], 0) + "," + String (t[4], 0) + ")");
    r.set (vd::id::voice (7, vd::id::delay), 150.f);   // inactive voice must be ignored
    r.p.groupRandom (vd::Group::Delay);
    bool within = true; for (int v = 0; v < 5; ++v) { const float x = r.p.getReal (vd::id::voice (v, vd::id::delay)); within &= x >= 9.9f && x <= 50.1f; }
    check (within && std::abs (r.p.getReal (vd::id::voice (7, vd::id::delay)) - 150.f) < 0.2f, "RANDOM stays between lowest and highest active value; inactive voices untouched");
    {   // spread with explicit low/high and ramp direction
        for (int v = 0; v < 5; ++v) r.set (vd::id::voice (v, vd::id::level), 0.f);
        r.p.groupSpread (vd::Group::Level, vd::SpreadMode::RampDown, -24.f, -4.f);
        bool dn = true; for (int v = 0; v < 5; ++v) dn &= std::abs (r.p.getReal (vd::id::voice (v, vd::id::level)) - (-4.f - 5.f * (float) v)) < 0.15f;
        check (dn, "SPREAD ramp down with typed low/high: -4 dB ... -24 dB in voice order");
        r.p.groupSpread (vd::Group::Delay, vd::SpreadMode::RampUp, 20.f, 100.f);
        bool up = true; for (int v = 0; v < 5; ++v) up &= std::abs (r.p.getReal (vd::id::voice (v, vd::id::delay)) - (20.f + 20.f * (float) v)) < 0.2f;
        check (up, "SPREAD ramp up with typed low/high: 20 ... 100 ms in voice order");
        r.p.groupSpread (vd::Group::Delay, vd::SpreadMode::RampUp, 10.f, 50.f);   // restore the state the following checks expect
        for (int v = 0; v < 5; ++v) r.set (vd::id::voice (v, vd::id::delay), 10.f + 10.f * (float) v);
    }
    r.p.groupReset (vd::Group::Delay);
    bool reset = true; for (int v = 0; v < 5; ++v) reset &= r.p.getReal (vd::id::voice (v, vd::id::delay)) == 0.f;
    check (reset && std::abs (r.p.getReal (vd::id::voice (7, vd::id::delay)) - 150.f) < 0.2f, "RESET sets default on active voices only");
    // relative link
    Rig q; for (int v = 0; v < 3; ++v) q.set (vd::id::voice (v, vd::id::on), 1);
    q.set (vd::id::voice (0, vd::id::level), -6.f); q.set (vd::id::voice (1, vd::id::level), -3.f); q.set (vd::id::voice (2, vd::id::level), 0.f);
    q.p.applyLinked (0, vd::Group::Level, 3.f);
    check (std::abs (q.p.getReal (vd::id::voice (1, vd::id::level)) + 3.f) < 0.01f, "LINK off: other voices unchanged");
    q.set (vd::id::linkLevel, 1);
    q.p.applyLinked (0, vd::Group::Level, 3.f);
    check (std::abs (q.p.getReal (vd::id::voice (1, vd::id::level)) - 0.f) < 0.01f && std::abs (q.p.getReal (vd::id::voice (2, vd::id::level)) - 3.f) < 0.01f, "LINK on: relative - others move by the same delta, differences kept");
    // toggles for all active voices
    q.set (vd::id::voice (0, vd::id::driftEn), 0);
    check (! q.p.allActiveHave (vd::Toggle::Drift), "toggle state: not all active voices have DRIFT on");
    q.p.groupSetAll (vd::Toggle::Drift, true);
    check (q.p.allActiveHave (vd::Toggle::Drift), "DRIFT (all voices) switches the enable on every active voice");
}

static void testStateAndMeters()
{
    std::printf("\n== State recall & host meters ==\n");
    Rig a; a.set (vd::id::voice (3, vd::id::on), 1); a.set (vd::id::voice (3, vd::id::detune), -42.5f); a.set (vd::id::spread, 137.f);
    a.set (vd::id::eq ("b2", "g"), 5.5f); a.set (vd::id::latency, 1.f); a.set (vd::id::hmStatic, 0.f); a.set (vd::id::linkPan, 1.f); a.set (vd::id::lfoShape, 3.f);
    MemoryBlock mb; a.p.getStateInformation (mb);
    Rig b; b.p.setStateInformation (mb.getData(), (int) mb.getSize());
    bool same = true;
    for (auto* pid : { "v4_on", "v4_detune", "stereo_spread", "eq_b2_g", "latency_mode", "hm_static", "link_pan", "lfo_shape" })
        same &= std::abs (a.p.getReal (pid) - b.p.getReal (pid)) < 1e-4f;
    check (same, "all parameters (incl. non-automatable switches) survive a save/restore round trip");

    Rig r; r.set (vd::id::dry, 0.f); auto x = tone (48000, 48000.0, 220.0, 0.5f); std::vector<float> oL, oR; r.run (x, x, oL, oR);
    auto* pi = r.p.apvts.getParameter (vd::id::inMeter); auto* po = r.p.apvts.getParameter (vd::id::outMeter);
    const float inDb = pi->convertFrom0to1 (pi->getValue()), outDb = po->convertFrom0to1 (po->getValue());
    const float pkDb = vd::gainToDb (peakOf (x, 40000, 47000));
    check (std::abs (inDb - pkDb) < 6.f && inDb > -30.f, "input level is reported to the host as a read-only parameter", "(" + num (inDb, 1) + " dBFS, signal peak ~" + num (pkDb, 1) + ")");
    check (std::abs (outDb - inDb) < 6.f, "output level is reported to the host as a read-only parameter", "(" + num (outDb, 1) + " dBFS)");
    check (r.p.apvts.getParameter (vd::id::inMeter)->getCategory() == AudioProcessorParameter::inputMeter, "meter parameters carry the input/output-meter category (read-only for the host)");
}

static void testEQ()
{
    std::printf ("\n== EQ (RBJ) : audio matches the drawn response ==\n");
    vd::EQParams p; p.hp.on = true; p.hp.freq = 1000.f; p.lp.on = true; p.lp.freq = 8000.f;
    p.band[0] = { true, 200.f, -9.f, 2.f }; p.band[1] = { true, 3000.f, 6.f, 1.f }; p.band[2] = { false, 5000.f, 12.f, 1.f };
    const double sr = 48000.0; double worst = 0;
    for (double f : { 100.0, 300.0, 1000.0, 1500.0, 3000.0, 6000.0, 12000.0 })
    {
        vd::WetEQ eq; eq.prepare (sr); eq.setParams (p);
        std::vector<float> l (48000), rr (48000);
        for (int i = 0; i < 48000; ++i) l[(size_t) i] = rr[(size_t) i] = (float) (0.1 * std::sin (2 * MathConstants<double>::pi * f * i / sr));
        eq.process (l.data(), rr.data(), 48000);
        const double gain = 20 * std::log10 (rmsOf (l, 24000, 48000) / (0.1 / std::sqrt (2.0)));
        worst = jmax (worst, std::abs (gain - vd::totalResponseDb (p, f, sr)));
    }
    check (worst < 0.15, "processed sine levels match totalResponseDb() at 7 frequencies (HP + 2 bands + LP)", "(worst error " + num (worst, 3) + " dB)");
    check (std::abs (vd::bandResponseDb (p, 0, 1000.0, sr) + 3.01) < 0.1, "4th-order Butterworth high-pass: -3 dB at the corner frequency");
    check (vd::bandResponseDb (p, 3, 5000.0, sr) == 0.0, "a band that is switched off has no effect");
    // master EQ on/off in the full plugin (level of the wet signal for a 1 kHz tone)
    auto wetDb = [] (bool eqOn, float gain)
    {
        Rig r; r.set (vd::id::dry, -100.f); r.set (vd::id::wet, 0.f); r.set (vd::id::voice (0, vd::id::on), 1);
        r.set (vd::id::eq ("b2", "f"), 1000.f); r.set (vd::id::eq ("b2", "g"), gain); r.set (vd::id::eqOn, eqOn ? 1.f : 0.f);
        auto x = tone (48000, 48000.0, 1000.0, 0.1f); std::vector<float> oL, oR; r.run (x, x, oL, oR);
        return 20 * std::log10 (rmsOf (oL, 36000, 47000));
    };
    const double dbOn = wetDb (true, 12.f), dbOff = wetDb (false, 12.f), dbFlat = wetDb (true, 0.f);
    check (dbOn - dbFlat > 8.0, "EQ on: the +12 dB band is audible in the plugin output", "(+" + num (dbOn - dbFlat, 2) + " dB)");
    check (std::abs (dbOff - dbFlat) < 0.3, "EQ master switch off: output equals a flat EQ (whole EQ bypassed)", "(" + num (dbOff - dbFlat, 2) + " dB)");
}

static void testPresets()
{
    std::printf ("\n== Presets ==\n");
    Rig r; const File tmp = File::getSpecialLocation (File::tempDirectory).getChildFile ("vd_preset_test"); tmp.deleteRecursively();
    r.p.presets.setUserFolder (tmp);
    auto find = [&] (const String& name) { auto all = r.p.presets.list(); for (auto& e : all) if (e.name == name) return e; return vd::PresetEntry(); };
    check (vd::PresetManager::numFactory() >= 6 && r.p.presets.list().size() == (size_t) vd::PresetManager::numFactory(), "factory presets are listed", "(" + String (vd::PresetManager::numFactory()) + ")");
    r.set (vd::id::latency, 2.f);
    check (r.p.presets.load (find ("Tight Double")), "load a factory preset");
    check (r.p.getReal (vd::id::voice (1, vd::id::on)) > 0.5f && r.p.getReal (vd::id::voice (2, vd::id::on)) < 0.5f && std::abs (r.p.getReal (vd::id::voice (0, vd::id::pan)) + 0.45f) < 0.01f
          && std::abs (r.p.getReal (vd::id::wet) + 5.f) < 0.1f, "factory preset sets its values and defaults everything else");
    check ((int) std::lround (r.p.getReal (vd::id::latency)) == 2, "loading a preset leaves the engine / latency mode alone");
    check (! r.p.presets.isModified() && r.p.presets.currentName() == "Tight Double" && ! r.p.presets.currentIsUser(), "freshly loaded preset is not 'modified'");
    r.set (vd::id::voice (0, vd::id::delay), 77.f);
    check (r.p.presets.isModified(), "changing a parameter marks the preset as modified");
    check (r.p.presets.saveUser ("My: Test/1"), "save a user preset (illegal characters are removed)");
    check (r.p.presets.userExists ("My Test1") && ! r.p.presets.isModified() && r.p.presets.currentIsUser(), "user preset file exists, state is clean");
    r.p.presets.load (find ("Init (defaults)"));
    check (r.p.getReal (vd::id::voice (1, vd::id::on)) < 0.5f && r.p.getReal (vd::id::voice (0, vd::id::delay)) == 0.f, "Init resets everything");
    check (r.p.presets.load (find ("My Test1")) && std::abs (r.p.getReal (vd::id::voice (0, vd::id::delay)) - 77.f) < 0.2f && r.p.getReal (vd::id::voice (1, vd::id::on)) > 0.5f, "user preset round trip");
    MemoryBlock mb; r.p.getStateInformation (mb); Rig r2; r2.p.setStateInformation (mb.getData(), (int) mb.getSize());
    check (r2.p.presets.currentName() == "My Test1" && ! r2.p.presets.isModified(), "preset name survives a state save / restore");
    check (r.p.presets.deleteUser ("My Test1") && ! r.p.presets.userExists ("My Test1"), "delete a user preset");
    tmp.deleteRecursively();
}

static void testPhaseGapAndTools()
{
    std::printf ("\n== Phase gap, undo, mono check ==\n");
    // ---- pure maths: random delays, gap always respected, minimal change when already fine
    {
        Random rnd (3); bool ok = true, okDry = true; float worstMove = 0.f; int infeas = 0;
        for (int trial = 0; trial < 2000; ++trial)
        {
            const int n = 1 + rnd.nextInt (12); const float gap = 0.5f + rnd.nextFloat() * 24.5f; const bool dry = rnd.nextBool();
            float t[12], orig[12];
            for (int i = 0; i < n; ++i) orig[i] = t[i] = rnd.nextFloat() * (rnd.nextBool() ? 40.f : 200.f);
            vd::applyPhaseGap (t, n, gap, dry);
            float s[12]; std::copy (t, t + n, s); std::sort (s, s + n);
            for (int i = 1; i < n; ++i) if (s[i] - s[i - 1] < gap - 1.0e-3f) ok = false;
            if (dry && s[0] < gap - 1.0e-3f) okDry = false;
            if (! dry && s[0] < -1.0e-4f) okDry = false;
            if ((n + (dry ? 1 : 0)) * gap > 200.f) ++infeas;
            for (int i = 0; i < n; ++i) worstMove = jmax (worstMove, std::abs (t[i] - orig[i]));
        }
        check (ok, "applyPhaseGap: every pair of voices ends up >= gap apart (2000 random cases, incl. cases wider than 200 ms)", "(" + String (infeas) + " cases needed >200 ms)");
        check (okDry, "applyPhaseGap: with the dry anchor no voice is closer than the gap to 0 ms");
        float a[3] = { 10.f, 30.f, 70.f }; vd::applyPhaseGap (a, 3, 5.f, true);
        check (a[0] == 10.f && a[1] == 30.f && a[2] == 70.f, "applyPhaseGap leaves delays that are already far enough apart untouched");
        float b[3] = { 20.f, 20.f, 20.f }; vd::applyPhaseGap (b, 3, 6.f, false);
        float bs[3] = { b[0], b[1], b[2] }; std::sort (bs, bs + 3);
        check (std::abs (bs[0] - 14.f) < 0.01f && std::abs (bs[1] - 20.f) < 0.01f && std::abs (bs[2] - 26.f) < 0.01f, "three voices at 20 ms, gap 6 -> 14 / 20 / 26 ms (spread symmetrically)", "(" + num (bs[0], 1) + " " + num (bs[1], 1) + " " + num (bs[2], 1) + ")");
    }
    // ---- in the engine: two voices (hard L / hard R) both at 20 ms, gap 10 ms => 15 ms and 25 ms
    {
        auto x = noise (48000);
        Rig r; const int L = r.latency();
        r.set (vd::id::dryMute, 1);
        r.set (vd::id::voice (0, vd::id::on), 1); r.set (vd::id::voice (0, vd::id::pan), -1.f); r.set (vd::id::voice (0, vd::id::delay), 20.f);
        r.set (vd::id::voice (1, vd::id::on), 1); r.set (vd::id::voice (1, vd::id::pan), 1.f);  r.set (vd::id::voice (1, vd::id::delay), 20.f);
        r.set (vd::id::phaseGap, 10.f);
        std::vector<float> oL, oR; r.run (x, x, oL, oR);
        const int lagL = bestLag (x, oL, 2000, 12000, L + 60 * 48) - L, lagR = bestLag (x, oR, 2000, 12000, L + 60 * 48) - L;
        const float eA = r.p.effectiveVoice (0).delayMs, eB = r.p.effectiveVoice (1).delayMs;
        check (std::abs (lagL - 15 * 48) <= 2 && std::abs (lagR - 25 * 48) <= 2, "engine: voices wanted at 20 ms play at 15 / 25 ms with Phase Gap 10", "(" + num (lagL / 48.0, 2) + " / " + num (lagR / 48.0, 2) + " ms)");
        check (std::abs (eA - 15.f) < 0.05f && std::abs (eB - 25.f) < 0.05f, "UI (effective values) shows the same shifted delays", "(" + num (eA, 1) + " / " + num (eB, 1) + ")");
        r.set (vd::id::phaseGap, 0.f); std::vector<float> o2L, o2R; r.run (x, x, o2L, o2R);
        check (std::abs (r.p.effectiveVoice (0).delayMs - 20.f) < 0.01f && std::abs (r.p.effectiveVoice (1).delayMs - 20.f) < 0.01f, "Phase Gap OFF: delays untouched");
        check (r.p.getParameters().size() > 0 && r.p.apvts.getParameter (vd::id::phaseGap)->getCurrentValueAsText() == "OFF", "Phase Gap reads 'OFF' at 0");
    }
    // ---- Pan Gap
    {
        Rig r; r.set (vd::id::dryMute, 1);
        std::vector<float> sil ((size_t) 4096, 0.f), oL, oR;
        for (int v = 0; v < 3; ++v) { r.set (vd::id::voice (v, vd::id::on), 1); r.set (vd::id::voice (v, vd::id::pan), 0.f); }
        r.set (vd::id::panGap, 50.f); r.run (sil, sil, oL, oR);
        std::vector<float> pn; for (int v = 0; v < 3; ++v) pn.push_back (r.p.effectiveVoice (v).pan);
        std::sort (pn.begin(), pn.end());
        check (std::abs (pn[1] - pn[0] - 0.5f) < 0.01f && std::abs (pn[2] - pn[1] - 0.5f) < 0.01f && std::abs (pn[1]) < 0.01f, "Pan Gap 50: three voices at the centre spread to -50 / 0 / +50");
        check (r.p.panGapMax() == 66, "Pan Gap maximum = 200 / active voices, rounded down (3 voices -> 66)");
        for (int v = 3; v < 4; ++v) { r.set (vd::id::voice (v, vd::id::on), 1); r.set (vd::id::voice (v, vd::id::pan), 0.f); }
        r.set (vd::id::panGap, 100.f); r.run (sil, sil, oL, oR);
        pn.clear(); for (int v = 0; v < 4; ++v) pn.push_back (r.p.effectiveVoice (v).pan);
        std::sort (pn.begin(), pn.end());
        check (r.p.panGapMax() == 50 && std::abs (pn[3] - pn[2] - 0.5f) < 0.01f && std::abs (pn[1] - pn[0] - 0.5f) < 0.01f, "Pan Gap above the maximum is limited to 200 / voices (4 voices -> 50)");
        r.set (vd::id::panGap, 0.f); r.run (sil, sil, oL, oR);
        check (std::abs (r.p.effectiveVoice (0).pan) < 0.001f && r.p.apvts.getParameter (vd::id::panGap)->getCurrentValueAsText() == "OFF", "Pan Gap OFF: pans untouched, reads 'OFF'");
    }
    // ---- order stability: voices do not flip when their wanted times only cross a little
    {
        Rig r; r.set (vd::id::dryMute, 1); r.set (vd::id::phaseGap, 10.f);
        r.set (vd::id::voice (0, vd::id::on), 1); r.set (vd::id::voice (1, vd::id::on), 1);
        std::vector<float> sil ((size_t) 4096, 0.f), oL, oR;
        r.set (vd::id::voice (0, vd::id::delay), 30.f); r.set (vd::id::voice (1, vd::id::delay), 32.f); r.run (sil, sil, oL, oR);
        const bool a = r.p.effectiveVoice (0).delayMs < r.p.effectiveVoice (1).delayMs;
        r.set (vd::id::voice (1, vd::id::delay), 28.f); r.run (sil, sil, oL, oR);        // crossed by 2 ms only
        const bool b = r.p.effectiveVoice (0).delayMs < r.p.effectiveVoice (1).delayMs && r.p.effectiveVoice (1).delayMs - r.p.effectiveVoice (0).delayMs >= 9.99f;
        r.set (vd::id::voice (1, vd::id::delay), 5.f); r.run (sil, sil, oL, oR);          // clearly before voice 1 now
        const bool c = r.p.effectiveVoice (1).delayMs < r.p.effectiveVoice (0).delayMs && r.p.effectiveVoice (0).delayMs - r.p.effectiveVoice (1).delayMs >= 9.99f;
        check (a && b && c, "Phase Gap keeps the voice order for small crossings and swaps only when a voice clearly moves past the other");
    }
    // ---- with humanize: all active voices stay >= gap apart for random offsets
    {
        Rig r; r.set (vd::id::hmOn, 1); r.set (vd::id::hmAmount, 100.f); r.set (vd::id::hmDelay, 100.f); r.set (vd::id::hmThr, -20.f); r.set (vd::id::hmTime, 0.f);
        for (int v = 0; v < 8; ++v) { r.set (vd::id::voice (v, vd::id::on), 1); r.set (vd::id::voice (v, vd::id::delay), 10.f + 3.f * (float) v); }
        r.set (vd::id::phaseGap, 12.f);
        std::vector<float> sil ((size_t) 24000, 0.f), oL, oR; float minSpacing = 1e9f;
        for (int k = 0; k < 20; ++k)
        {
            r.run (sil, sil, oL, oR);
            std::vector<float> t; for (int v = 0; v < 8; ++v) t.push_back (r.p.effectiveVoice (v).delayMs);
            std::sort (t.begin(), t.end()); for (size_t i = 1; i < t.size(); ++i) minSpacing = jmin (minSpacing, t[i] - t[i - 1]);
        }
        check (minSpacing >= 12.f - 0.05f, "humanize + Phase Gap 12 ms: 8 voices are always >= 12 ms apart", "(min " + num (minSpacing, 2) + " ms)");
    }
    // ---- undo / redo
    {
        Rig r; auto& h = r.p.history; h.reset();
        r.set (vd::id::voice (0, vd::id::delay), 10.f); h.userTouch(); h.poll();
        r.set (vd::id::voice (0, vd::id::delay), 30.f); h.userTouch(); h.poll();
        r.set (vd::id::wet, -12.f); h.userTouch(); h.poll();
        check (h.canUndo() && ! h.canRedo(), "history records finished gestures");
        h.undo(); check (std::abs (r.p.getReal (vd::id::wet) - 0.f) < 0.1f && std::abs (r.p.getReal (vd::id::voice (0, vd::id::delay)) - 30.f) < 0.11f, "undo restores the previous state (wet level)");
        h.undo(); check (std::abs (r.p.getReal (vd::id::voice (0, vd::id::delay)) - 10.f) < 0.11f, "second undo");
        h.redo(); check (std::abs (r.p.getReal (vd::id::voice (0, vd::id::delay)) - 30.f) < 0.11f, "redo");
        r.set (vd::id::voice (0, vd::id::pan), 0.5f); h.userTouch(); h.poll();
        check (! h.canRedo(), "a new change clears redo");
        r.set (vd::id::voice (0, vd::id::level), -20.f); h.poll();    // host automation: adopted silently
        const bool before = h.canUndo(); int n = 0; while (h.canUndo() && n < 50) { h.undo(); ++n; }
        check (before && n == 3 && std::abs (r.p.getReal (vd::id::voice (0, vd::id::level)) + 20.f) < 0.5f, "changes without user interaction (automation) never enter the history", "(" + String (n) + " steps)");
    }
    // ---- mono check meter
    {
        auto x = tone (48000, 48000.0);
        Rig r; r.set (vd::id::wetMute, 1); std::vector<float> a, b;
        r.run (x, x, a, b);
        check (r.p.getMonoLossDb() > -0.2f, "mono check: identical L/R reads 0 dB", "(" + num (r.p.getMonoLossDb(), 2) + ")");
        Rig r2; r2.set (vd::id::wetMute, 1); std::vector<float> nx = x; for (auto& s : nx) s = -s; r2.run (x, nx, a, b);
        check (r2.p.getMonoLossDb() < -25.f, "mono check: opposite L/R collapses in mono", "(" + num (r2.p.getMonoLossDb(), 1) + " dB)");
        Rig r3; r3.set (vd::id::wetMute, 1); auto n1 = noise (48000, 0.3f, 1), n2 = noise (48000, 0.3f, 2); r3.run (n1, n2, a, b);
        check (std::abs (r3.p.getMonoLossDb() + 3.f) < 0.7f, "mono check: unrelated L/R read about -3 dB", "(" + num (r3.p.getMonoLossDb(), 2) + ")");
    }
}

static void testRobustness()
{
    std::printf ("\n== Robustness: 12 voices, LFO + humanize, odd block sizes, other sample rates ==\n");
    for (double sr : { 44100.0, 48000.0, 96000.0 })
        for (int block : { 1, 37, 480, 4096 })
        {
            if (block == 1 && sr > 48000.0) continue;
            Rig r (sr, block);
            Random rnd (3);
            for (int v = 0; v < 12; ++v)
            {
                r.set (vd::id::voice (v, vd::id::on), 1); r.set (vd::id::voice (v, vd::id::pan), rnd.nextFloat() * 2 - 1);
                r.set (vd::id::voice (v, vd::id::delay), rnd.nextFloat() * 200); r.set (vd::id::voice (v, vd::id::detune), rnd.nextFloat() * 100 - 50);
                r.set (vd::id::voice (v, vd::id::level), -6.f);
            }
            r.set (vd::id::lfoOn, 1); r.set (vd::id::lfoRate, 3.f); r.set (vd::id::lfoAmount, 60.f); r.set (vd::id::hmOn, 1); r.set (vd::id::hmTime, 50.f);
            r.set (vd::id::eq ("hp", "on"), 1); r.set (vd::id::eq ("lp", "on"), 1); r.set (vd::id::spread, 150.f); r.set (vd::id::drift, 180.f); r.set (vd::id::shift, 150.f);
            const int n = (int) (sr * (block == 1 ? 1.0 : 6.0));
            auto x = noise (n, 0.25f); for (int i = n / 3; i < n / 2; ++i) x[(size_t) i] = 0;   // a gap to trigger humanize
            std::vector<float> oL, oR; r.run (x, x, oL, oR);
            bool finite = true; float pk = 0;
            for (int i = 0; i < n; ++i) { finite &= std::isfinite (oL[(size_t) i]) && std::isfinite (oR[(size_t) i]); pk = jmax (pk, std::abs (oL[(size_t) i]), std::abs (oR[(size_t) i])); }
            check (finite && pk < 12.f, "sr " + String (sr, 0) + ", block " + String (block) + ": finite, bounded output", "(peak " + num (pk, 2) + ", latency " + String (r.latency()) + ")");
        }
    // voices switched on/off while running: no clicks above the signal level
    Rig r; auto x = tone (48000 * 4, 48000.0, 220, 0.3f); std::vector<float> oL, oR;
    r.set (vd::id::voice (0, vd::id::on), 1);
    AudioBuffer<float> buf (2, 512); MidiBuffer midi; float pk = 0;
    for (int pos = 0, k = 0; pos + 512 <= (int) x.size(); pos += 512, ++k)
    {
        if (k % 40 == 0) r.set (vd::id::voice (1, vd::id::on), (k / 40) % 2 == 0 ? 1.f : 0.f);
        buf.copyFrom (0, 0, x.data() + pos, 512); buf.copyFrom (1, 0, x.data() + pos, 512); r.p.processBlock (buf, midi);
        for (int i = 0; i < 512; ++i) pk = jmax (pk, std::abs (buf.getSample (0, i)));
    }
    check (pk < 1.5f, "toggling a voice while playing stays bounded", "(peak " + num (pk, 2) + ")");
}

static void testPerf()
{
    std::printf ("\n== CPU (12 voices, LFO + humanize + EQ on; one core of this machine, release build) ==\n");
    for (int mode = 0; mode < 3; ++mode)
    {
        Rig r; r.set (vd::id::latency, (float) mode); r.reprepare();
        for (int v = 0; v < 12; ++v) { r.set (vd::id::voice (v, vd::id::on), 1); r.set (vd::id::voice (v, vd::id::detune), (float) (v * 8 - 44)); r.set (vd::id::voice (v, vd::id::delay), (float) (v * 12)); }
        r.set (vd::id::lfoOn, 1); r.set (vd::id::lfoAmount, 40.f); r.set (vd::id::hmOn, 1); r.set (vd::id::eq ("hp", "on"), 1);
        auto x = noise (48000 * 10, 0.2f); std::vector<float> oL, oR;
        const auto t0 = std::chrono::steady_clock::now(); r.run (x, x, oL, oR);
        const double s = std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
        std::printf ("  %s: %.1f%% of one core for all 12 voices (%.2f s to render 10 s)\n", modeName (mode).toRawUTF8(), 100.0 * s / 10.0, s);
    }
}

// --vocal in.wav outdir : objective splice statistics + A/B renders of the three engines on a real vocal
static int vocalTools (const String& inPath, const String& outDir)
{
    AudioFormatManager fm; fm.registerBasicFormats();
    std::unique_ptr<AudioFormatReader> rd (fm.createReaderFor (File (inPath)));
    if (rd == nullptr) { std::printf ("cannot read %s\n", inPath.toRawUTF8()); return 1; }
    const double sr = rd->sampleRate; const int n = (int) rd->lengthInSamples;
    AudioBuffer<float> in (2, n); rd->read (&in, 0, n, 0, true, true); if (rd->numChannels == 1) in.copyFrom (1, 0, in, 0, 0, n);
    std::vector<float> mono ((size_t) n); for (int i = 0; i < n; ++i) mono[(size_t) i] = 0.5f * (in.getSample (0, i) + in.getSample (1, i));

    std::printf ("\nSplice statistics of the SHIFTER on this vocal (NCC 1.0 = perfect waveform match at the jump)\n");
    for (float c : { 10.f, 25.f, 50.f, -25.f, -50.f })
    {
        vd::SpliceShifter sh; sh.prepare (sr); std::vector<float> o (mono.size());
        const float ratio = (float) std::pow (2.0, c / 1200.0);
        for (size_t p = 0; p < mono.size(); p += 32) sh.process (mono.data() + p, (int) std::min<size_t> (32, mono.size() - p), o.data() + p, ratio);
        std::printf ("  %+4.0f c: %3ld splices in %.1f s, mean NCC %.3f, worst %.3f\n", c, sh.stats.splices, n / sr, sh.stats.splices ? sh.stats.nccSum / (double) sh.stats.splices : 0.0, sh.stats.nccMin);
    }
    File dir (outDir); dir.createDirectory();
    WavAudioFormat wav;
    auto render = [&] (int mode, const String& tag, auto setup)
    {
        Rig r (sr, 512); r.set (vd::id::latency, (float) mode); r.reprepare(); setup (r);
        std::vector<float> xl ((size_t) n), xr ((size_t) n), oL, oR;
        for (int i = 0; i < n; ++i) { xl[(size_t) i] = in.getSample (0, i); xr[(size_t) i] = in.getSample (1, i); }
        r.run (xl, xr, oL, oR);
        const int L = r.latency();                                  // trim the reported latency so every file lines up with the input
        File f = dir.getChildFile (tag + "_" + modeName (mode) + ".wav"); f.deleteFile();
        std::unique_ptr<AudioFormatWriter> w (wav.createWriterFor (new FileOutputStream (f), sr, 2, 16, {}, 0));
        AudioBuffer<float> out (2, n - L); for (int i = 0; i < n - L; ++i) { out.setSample (0, i, jlimit (-1.f, 1.f, oL[(size_t) (i + L)])); out.setSample (1, i, jlimit (-1.f, 1.f, oR[(size_t) (i + L)])); }
        w->writeFromAudioSampleBuffer (out, 0, n - L);
    };
    for (int mode = 0; mode < 3; ++mode)
    {
        render (mode, "1_one_voice_wet_only_+25c", [] (Rig& r) { r.set (vd::id::dryMute, 1); r.set (vd::id::voice (0, vd::id::on), 1); r.set (vd::id::voice (0, vd::id::detune), 25.f); r.set (vd::id::wet, 0.f); });
        render (mode, "2_one_voice_wet_only_-40c", [] (Rig& r) { r.set (vd::id::dryMute, 1); r.set (vd::id::voice (0, vd::id::on), 1); r.set (vd::id::voice (0, vd::id::detune), -40.f); r.set (vd::id::wet, 0.f); });
        render (mode, "3_doubler_dry+2_voices", [] (Rig& r)
        {
            r.set (vd::id::voice (0, vd::id::on), 1); r.set (vd::id::voice (0, vd::id::detune), 14.f); r.set (vd::id::voice (0, vd::id::delay), 20.f); r.set (vd::id::voice (0, vd::id::pan), -0.6f);
            r.set (vd::id::voice (1, vd::id::on), 1); r.set (vd::id::voice (1, vd::id::detune), -17.f); r.set (vd::id::voice (1, vd::id::delay), 28.f); r.set (vd::id::voice (1, vd::id::pan), 0.6f);
            r.set (vd::id::wet, -4.f);
        });
        render (mode, "4_one_voice_LFO_3Hz_20c_wet_only", [] (Rig& r) { r.set (vd::id::dryMute, 1); r.set (vd::id::voice (0, vd::id::on), 1); r.set (vd::id::wet, 0.f); r.set (vd::id::lfoOn, 1); r.set (vd::id::lfoRate, 3.f); r.set (vd::id::lfoAmount, 20.f); });
    }
    return 0;
}

// --fxlat : measures the latency of every FX (impulse + noise cross-correlation)
static int fxLatencyReport()
{
    const auto& reg = vd::fx::registry();
    for (size_t i = 0; i < reg.size(); ++i)
    {
        String line = String (reg[i].id).paddedRight (' ', 18);
        for (double sr : { 44100.0, 48000.0, 96000.0 })
        {
            Rig r (sr, 512); r.set (vd::id::voice (0, vd::id::on), 1); r.set (vd::id::dry, -100.f);
            r.set (vd::id::eq ("b1", "on"), 0.f); r.set (vd::id::eq ("b2", "on"), 0.f); r.set (vd::id::eq ("b3", "on"), 0.f); r.set (vd::id::eqOn, 0.f);
            r.p.fxSlot (0).selectType ((int) i + 1);
            const int N = 32768; auto x = noise (N, 0.3f, 11); std::vector<float> oL, oR, pre;
            r.run (x, x, pre, oR);
            // reference: same chain without the effect
            Rig q (sr, 512); q.set (vd::id::voice (0, vd::id::on), 1); q.set (vd::id::dry, -100.f); q.set (vd::id::eqOn, 0.f);
            std::vector<float> refL; q.run (x, x, refL, oR);
            int best = 0; double bc = -1e300;
            for (int lag = -64; lag <= 4096; ++lag)
            {
                double a = 0; for (int n = 6000; n < 14000; ++n) a += (double) pre[(size_t) (n + lag)] * refL[(size_t) n];
                if (a > bc) { bc = a; best = lag; }
            }
            line << "  " << String (best).paddedLeft (' ', 5);
        }
        std::printf ("%s\n", line.toRawUTF8());
    }
    return 0;
}

int main (int argc, char** argv)
{
    ScopedJuceInitialiser_GUI juceInit;
    String snapshot; float scale = 1.f; bool perf = false, spreadDlg = false;
    for (int i = 1; i < argc; ++i)
    {
        String a (argv[i]);
        if (a == "--spread-dialog") spreadDlg = true;
        if (a == "--fxlat") return fxLatencyReport();
        if (a == "--vocal" && i + 2 < argc) return vocalTools (argv[i + 1], argv[i + 2]);
        if (a == "--snapshot" && i + 1 < argc) { snapshot = argv[++i]; if (i + 1 < argc && String (argv[i + 1]).containsOnly ("0123456789.")) scale = String (argv[++i]).getFloatValue(); }
        else if (a == "--perf") perf = true;
    }
    if (snapshot.isNotEmpty()) return writeEditorSnapshot (snapshot, scale, spreadDlg);
    testLatencyAndDry(); testWetAlignment(); testDetune(); testEffectiveValues(); testPanAndDelay(); testLfo();
    testHumanize(); testGroupButtons(); testStateAndMeters(); testEQ(); testPresets(); testPhaseGapAndTools(); testRobustness(); testSync(); testFineControl(); testRandomLfo(); testFx();
    if (perf) testPerf();
    std::printf ("\n%d checks, %d failed\n", checks, failures);
    return failures == 0 ? 0 : 1;
}

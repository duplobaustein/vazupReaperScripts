#pragma once
#include <array>
#include <atomic>
#include <cmath>
#include <vector>
#include <algorithm>
#include "signalsmith-stretch.h"

namespace vd
{
// ----------------------------------------------------------------------------------------------- LFO shapes
// 0 Sine, 1 Saw (up-jump then ramp down), 2 Triangle, 3 Square  ->  bipolar -1..1 for a phase in cycles [0,1)
inline float lfoShapeValue (int shape, double ph)
{
    switch (shape)
    {
        case 0:  return (float) std::sin (2.0 * 3.14159265358979323846 * ph);
        case 1:  return (float) (1.0 - 2.0 * ph);       // saw: jumps up, ramps down
        case 2:  return (float) (ph < 0.25 ? 4.0 * ph : ph < 0.75 ? 2.0 - 4.0 * ph : 4.0 * ph - 4.0);
        default: return ph < 0.5 ? 1.f : -1.f;
    }
}

// Random shapes: 4 = Random Step (sample & hold), 5 = Random Smooth (the transition between the random values is a smooth curve).
// The values come from a fixed zero-mean sequence of kRandomCycles values that repeats, so the LFO stays free of drift.
constexpr int kRandomCycles = 16;
inline bool lfoIsRandom (int shape) { return shape >= 4; }
inline double lfoPeriod (int shape) { return lfoIsRandom (shape) ? (double) kRandomCycles : 1.0; }     // length of the repeating pattern in cycles
inline float lfoRandomValue (int n)
{
    static const std::array<float, kRandomCycles> seq = []
    {
        std::array<float, kRandomCycles> a {}; unsigned s = 0x9e3779b9u; double mean = 0;
        for (auto& x : a) { s = s * 1664525u + 1013904223u; x = (float) ((s >> 8) & 0xffff) / 32767.5f - 1.f; mean += x; }
        mean /= kRandomCycles; float m = 0.f;
        for (auto& x : a) { x -= (float) mean; m = std::max (m, std::abs (x)); }
        for (auto& x : a) x /= m;
        return a;
    }();
    return seq[(size_t) (((n % kRandomCycles) + kRandomCycles) % kRandomCycles)];
}
// value for an absolute phase in cycles (for the random shapes the pattern position matters, for the others only the fraction)
inline float lfoValueAbs (int shape, double cycles)
{
    if (! lfoIsRandom (shape)) return lfoShapeValue (shape, cycles - std::floor (cycles));
    const double fl = std::floor (cycles); const int n = (int) fl; const double f = cycles - fl;
    const float a = lfoRandomValue (n);
    if (shape == 4) return a;
    const float b = lfoRandomValue (n + 1), s = (float) (0.5 - 0.5 * std::cos (3.14159265358979323846 * f));
    return a + (b - a) * s;
}

// The Detune LFO is rendered as a modulated delay line: pitch ratio = 1 - d(delay)/dt. This table holds the
// zero-mean delay curve (in seconds) for one LFO pattern at 1 cycle/s; divide by the rate to get the curve at another rate.
struct LfoTable
{
    static constexpr int NMax = 4096;
    std::array<float, NMax + 1> d {};
    float maxAbs = 0.f;
    int shape = -1, n = 2048; double period = 1.0; float cents = -1.f;

    void build (int s, float amountCents)
    {
        if (s == shape && amountCents == cents) return;
        shape = s; cents = amountCents; period = lfoPeriod (s); n = lfoIsRandom (s) ? NMax : 2048;
        std::array<double, NMax> dev {};
        double mean = 0;
        for (int i = 0; i < n; ++i)
        {
            dev[(size_t) i] = std::pow (2.0, amountCents * lfoValueAbs (s, (i + 0.5) / n * period) / 1200.0) - 1.0;
            mean += dev[(size_t) i];
        }
        mean /= n;
        std::array<double, NMax> acc {};
        double a = 0, sum = 0;
        const double dt = period / n;                          // time step in cycles
        for (int i = 0; i < n; ++i) { acc[(size_t) i] = a; sum += a; a += -(dev[(size_t) i] - mean) * dt; }
        sum /= n;
        maxAbs = 0.f;
        for (int i = 0; i < n; ++i) { d[(size_t) i] = (float) (acc[(size_t) i] - sum); maxAbs = std::max (maxAbs, std::abs (d[(size_t) i])); }
        d[(size_t) n] = d[0];
    }
    float lookup (double ph) const         // ph in cycles, 0 .. period
    {
        const double x = ph / period * n; int i = (int) x; if (i >= n) i = n - 1; if (i < 0) i = 0;
        const float f = (float) (x - i);
        return d[(size_t) i] + f * (d[(size_t) i + 1] - d[(size_t) i]);
    }
};

// ----------------------------------------------------------------------------------------------- delay line
class DelayLine
{
public:
    void prepare (int maxDelaySamples)
    {
        int n = 1; while (n < maxDelaySamples + 16) n <<= 1;
        buf.assign ((size_t) n, 0.f); mask = n - 1; w = 0;
    }
    void clear() { std::fill (buf.begin(), buf.end(), 0.f); }
    void push (float x) { buf[(size_t) (w & mask)] = x; ++w; }
    long writeIndex() const { return w; }                                        // index of the next sample to be written
    float atAbs (long p) const { return buf[(size_t) (p & mask)]; }            // sample by absolute index (must be in the past)
    // delay in samples, must be >= 2 relative to the newest sample (d = 0 -> newest)
    float read (double d) const
    {
        const double pos = (double) (w - 1) - d;
        const long ip = (long) std::floor (pos);
        const float x = (float) (pos - (double) ip);
        const float y0 = buf[(size_t) ((ip - 1) & mask)], y1 = buf[(size_t) (ip & mask)],
                    y2 = buf[(size_t) ((ip + 1) & mask)], y3 = buf[(size_t) ((ip + 2) & mask)];
        const float c1 = 0.5f * (y2 - y0), c2 = y0 - 2.5f * y1 + 2.f * y2 - 0.5f * y3, c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
        return ((c3 * x + c2) * x + c1) * x + y1;
    }
private:
    std::vector<float> buf; long w = 0; long mask = 0;
};

// ----------------------------------------------------------------------------------------------- splice shifter
// Third pitch engine ("precise shifter"): one read tap whose delay drifts at (1 - ratio) samples per sample, which shifts
// the pitch exactly. When the delay leaves its window the read position jumps by one window length to the best-matching
// waveform position (normalised cross-correlation search, WSOLA style) and cross-fades over a few ms. With the small
// ratios a doubler needs (+-3 %) that happens only every few hundred ms, so artefacts stay rare; latency is ~15 ms.
class SpliceShifter
{
public:
    static constexpr double kFadeMs = 6.0, kMatchMs = 8.0, kSearchMs = 5.0, kJumpMs = 10.0;
    void prepare (double sr)
    {
        F = (int) std::lround (sr * kFadeMs * 0.001); C = (int) std::lround (sr * kMatchMs * 0.001);
        S = (int) std::lround (sr * kSearchMs * 0.001); J = (int) std::lround (sr * kJumpMs * 0.001);
        dLo = std::max (F, C) + S + (int) std::lround (sr * 0.0006) + 4; dHi = dLo + J; d0 = 0.5 * (dLo + dHi);
        line.prepare (dHi + J + S + C + 64);
        reset();
    }
    struct Stats { long splices = 0; double nccSum = 0.0, nccMin = 1.0; } stats;        // diagnostics: waveform match quality at the splices
    int latency() const { return (int) std::lround (d0); }
    void reset() { line.clear(); dA = d0; dB = d0; fading = false; fadePos = 0; }

    void process (const float* in, int n, float* out, float ratio)
    {
        const double delta = 1.0 - (double) ratio;
        for (int i = 0; i < n; ++i)
        {
            line.push (in[i]);
            dA += delta;
            float y;
            if (fading)
            {
                dB += delta;
                const float g = 0.5f - 0.5f * std::cos (3.14159265f * (float) fadePos / (float) F);
                const float gA = equalPower ? std::cos (1.5707963f * g) : 1.f - g, gB = equalPower ? std::sin (1.5707963f * g) : g;   // poorly matched splice: constant power
                y = gA * line.read (dA) + gB * line.read (dB);
                if (++fadePos >= F) { dA = dB; fading = false; }
            }
            else
            {
                if (dA > (double) dHi || dA < (double) dLo) startSplice();
                y = line.read (dA);
            }
            out[i] = y;
        }
    }
private:
    void startSplice()
    {
        const int dAi = (int) std::lround (dA);
        const int dT = dA > (double) dHi ? dAi - J : dAi + J;
        const long w = line.writeIndex(), pA = w - 1 - dAi;
        double eA = 0; for (int k = 0; k < C; ++k) { const double a = line.atAbs (pA + k); eA += a * a; }
        int best = 0; double bestScore = -1.0e30;
        for (int step = 0; step <= 2 * S; ++step)
        {
            const int o = (step & 1) ? -((step + 1) / 2) : step / 2;            // 0, -1, +1, -2, ... (ties favour the nominal jump)
            const int dc = dT + o;
            if (dc < C + 3) continue;
            const long pB = w - 1 - dc;
            double c = 0, e = 0;
            for (int k = 0; k < C; ++k) { const double a = line.atAbs (pA + k), b = line.atAbs (pB + k); c += a * b; e += b * b; }
            const double score = (eA < 1.0e-9 || e < 1.0e-9) ? -1.0e-3 * std::abs (o) : c / std::sqrt (e + 1.0e-12);
            if (score > bestScore + 1.0e-12) { bestScore = score; best = o; }
        }
        if (eA > 1.0e-9)
        {
            const long pB = w - 1 - (dT + best); double c = 0, e = 0;
            for (int k = 0; k < C; ++k) { const double a = line.atAbs (pA + k), b = line.atAbs (pB + k); c += a * b; e += b * b; }
            const double ncc = e > 1.0e-12 ? c / std::sqrt (eA * e) : 0.0;
            ++stats.splices; stats.nccSum += ncc; stats.nccMin = std::min (stats.nccMin, ncc);
            equalPower = ncc < 0.5;
        }
        else equalPower = false;
        dB = (double) (dT + best) + (dA - (double) dAi);
        fading = true; fadePos = 0;
    }
    DelayLine line;
    int F = 288, C = 384, S = 240, J = 480, dLo = 650, dHi = 1130;
    double d0 = 890.0, dA = 890.0, dB = 890.0;
    bool fading = false, equalPower = false; int fadePos = 0;
};

// ----------------------------------------------------------------------------------------------- one voice
constexpr int kMinDelaySamples = 3;       // Hermite look-ahead; part of the reported latency
constexpr int kEngineChunk = 32;          // pitch is updated every 32 samples

struct VoiceTarget
{
    bool active = false;
    float levelGain = 1.f, panL = 0.7071f, panR = 0.7071f;
    float delaySamples = 0.f, detuneCents = 0.f;
};

struct LfoContext
{
    bool on = false;
    int shape = 0;
    double phase0 = 0.0;       // global phase (cycles) at block start
    double phaseInc = 0.0;     // cycles per sample
    double voiceOffset = 0.0;  // phase offset of this voice (cycles)
    float amountCents = 0.f;
    float delayScale = 0.f;    // table (seconds @1 Hz) -> samples, already multiplied by the delay-path weight
    float engineWeight = 1.f;  // share of the LFO carried by the pitch engine (1 - w)
    double period = 1.0;       // length of the LFO pattern in cycles (16 for the random shapes)
    const LfoTable* table = nullptr;
};

class Voice
{
public:
    // (re)configure: allocates. Call from a non-audio thread only.
    void prepare (double sampleRate, int maxBlock, double blockMs, double intervalMs, int reserveSamples, bool useShifter = false)
    {
        sr = sampleRate; reserve = reserveSamples; shifterMode = useShifter;
        if (useShifter) { shifter.prepare (sr); latency = shifter.latency(); }
        else
        {
            const int blockS = (int) (sr * blockMs / 1000.0), intS = (int) (sr * intervalMs / 1000.0);
            stretch.configure (1, blockS, intS, false);
            latency = (int) (stretch.inputLatency() + stretch.outputLatency());
        }
        engineOut.assign ((size_t) std::max (maxBlock, kEngineChunk) + kEngineChunk, 0.f);
        delay.prepare ((int) (sr * 0.001 * 2500.0) + reserveSamples + kMinDelaySamples + 64);
        kG = 1.f - std::exp (-1.f / (0.005f * (float) sr));
        kOn = 1.f - std::exp (-1.f / (0.010f * (float) sr));
        kTim = 1.f - std::exp (-1.f / (0.060f * (float) sr));
        kLfoD = 1.f - std::exp (-1.f / (0.005f * (float) sr));
        kLfoOn = 1.f - std::exp (-1.f / (0.050f * (float) sr));
        kDet = 1.f - std::exp (-(float) kEngineChunk / (0.030f * (float) sr));
        reset();
    }
    int engineLatency() const { return latency; }

    void reset()
    {
        resetEngine(); delay.clear();
        onEnv = 0.f; wasActive = false; lfoAmt = 0.f; lfoDelay = 0.f;
    }

    std::atomic<float> meter { 0.f };

    void process (const float* mono, int n, float* wetL, float* wetR, const VoiceTarget& t, const LfoContext& lfo)
    {
        if (t.active && ! wasActive)
        {   // (re)start: fresh state, snap the smoothers so nothing sweeps in from stale values
            resetEngine(); delay.clear();
            lvl = t.levelGain; pL = t.panL; pR = t.panR; timSm = t.delaySamples; detSm = t.detuneCents; lfoAmt = 0.f; lfoDelay = 0.f;
        }
        wasActive = t.active;
        if (! t.active && onEnv < 1.0e-4f) { onEnv = 0.f; return; }

        // ---- 1) pitch engine in small chunks so the transpose can follow detune + LFO
        double ph = lfo.phase0;
        for (int pos = 0; pos < n; pos += kEngineChunk)
        {
            const int m = std::min (kEngineChunk, n - pos);
            detSm += (t.detuneCents - detSm) * kDet;
            float cents = detSm;
            if (lfo.on || lfoAmt > 1.0e-4f)
            {
                float lt = 0.f;
                if (lfo.table != nullptr)
                {
                    double pm = ph + lfo.phaseInc * m * 0.5 + lfo.voiceOffset; pm -= std::floor (pm / lfo.period) * lfo.period;
                    lt = lfoValueAbs (lfo.shape, pm);
                }
                cents += lfoAmt * lfo.engineWeight * lfo.amountCents * lt;
            }
            const float ratio = (float) std::pow (2.0, (double) cents / 1200.0);
            if (shifterMode) shifter.process (mono + pos, m, engineOut.data() + pos, ratio);
            else
            {
                stretch.setTransposeFactor (ratio);
                const float* in[1] = { mono + pos }; float* out[1] = { engineOut.data() + pos };
                stretch.process (in, m, out, m);
            }
            ph += lfo.phaseInc * m;
        }

        // ---- 2) delay (delay + LFO delay-line vibrato), level, pan
        ph = lfo.phase0;
        float peak = 0.f;
        const float lfoTarget = lfo.on ? 1.f : 0.f;
        const bool lfoDelayActive = lfo.table != nullptr && lfo.delayScale > 0.f;
        for (int i = 0; i < n; ++i)
        {
            delay.push (engineOut[(size_t) i]);
            timSm += (t.delaySamples - timSm) * kTim;
            lfoAmt += (lfoTarget - lfoAmt) * kLfoOn;
            float lt = 0.f;
            if (lfoDelayActive && lfoAmt > 1.0e-4f)
            {
                double pv = ph + lfo.voiceOffset; pv -= std::floor (pv / lfo.period) * lfo.period;
                lt = lfoAmt * lfo.delayScale * lfo.table->lookup (pv);
            }
            lfoDelay += (lt - lfoDelay) * kLfoD;
            ph += lfo.phaseInc;

            const float y = delay.read ((double) timSm + (double) reserve + (double) lfoDelay + (double) kMinDelaySamples);
            lvl += (t.levelGain - lvl) * kG; pL += (t.panL - pL) * kG; pR += (t.panR - pR) * kG;
            onEnv += ((t.active ? 1.f : 0.f) - onEnv) * kOn;
            const float g = y * lvl * onEnv;
            wetL[i] += g * pL; wetR[i] += g * pR;
            peak = std::max (peak, std::abs (g));
        }
        if (peak > meter.load (std::memory_order_relaxed)) meter.store (peak, std::memory_order_relaxed);
    }

private:
    void resetEngine() { if (shifterMode) shifter.reset(); else stretch.reset(); }
    signalsmith::stretch::SignalsmithStretch<float> stretch;
    SpliceShifter shifter; bool shifterMode = false;
    DelayLine delay;
    std::vector<float> engineOut;
    double sr = 48000.0; int latency = 0, reserve = 0;
    bool wasActive = false;
    float onEnv = 0.f, lvl = 1.f, pL = 0.7071f, pR = 0.7071f, timSm = 0.f, detSm = 0.f, lfoAmt = 0.f, lfoDelay = 0.f;
    float kG = 0.01f, kOn = 0.01f, kTim = 0.001f, kLfoD = 0.01f, kLfoOn = 0.001f, kDet = 0.1f;
};

inline void panGains (float pan, float& l, float& r)   // constant power
{
    const float a = (pan + 1.f) * 0.78539816339f;       // 0 .. pi/2
    l = std::cos (a); r = std::sin (a);
}
} // namespace vd

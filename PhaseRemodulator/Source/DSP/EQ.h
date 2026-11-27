#pragma once
#include <cmath>
#include <complex>
#include <cstring>

// 5-band EQ for the wet voices: 4th-order Butterworth high-pass, 3 RBJ peaking bands, 4th-order Butterworth low-pass.
// The same coefficient code is used for audio and for drawing the response curve in the UI.
namespace vd
{
struct EQBandParams
{
    bool on = false; float freq = 1000.f, gainDb = 0.f, q = 1.f;
    bool operator== (const EQBandParams& o) const { return on == o.on && freq == o.freq && gainDb == o.gainDb && q == o.q; }
};
struct EQParams
{
    EQBandParams hp { false, 100.f }, lp { false, 12000.f }, band[3] { { true, 250.f }, { true, 1000.f }, { true, 4000.f } };
    bool operator== (const EQParams& o) const { return hp == o.hp && lp == o.lp && band[0] == o.band[0] && band[1] == o.band[1] && band[2] == o.band[2]; }
    bool operator!= (const EQParams& o) const { return ! (*this == o); }
};

struct Coeffs { double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0; };

inline double clampFreq (double f, double sr) { return f < 5.0 ? 5.0 : (f > sr * 0.45 ? sr * 0.45 : f); }

inline Coeffs rbjPeak (double sr, double f, double gainDb, double q)
{
    const double A = std::pow (10.0, gainDb / 40.0), w0 = 2.0 * 3.14159265358979323846 * clampFreq (f, sr) / sr;
    const double alpha = std::sin (w0) / (2.0 * q), c = std::cos (w0);
    const double a0 = 1.0 + alpha / A;
    return { (1.0 + alpha * A) / a0, -2.0 * c / a0, (1.0 - alpha * A) / a0, -2.0 * c / a0, (1.0 - alpha / A) / a0 };
}
inline Coeffs rbjHighpass (double sr, double f, double q)
{
    const double w0 = 2.0 * 3.14159265358979323846 * clampFreq (f, sr) / sr, alpha = std::sin (w0) / (2.0 * q), c = std::cos (w0), a0 = 1.0 + alpha;
    return { (1.0 + c) / 2.0 / a0, -(1.0 + c) / a0, (1.0 + c) / 2.0 / a0, -2.0 * c / a0, (1.0 - alpha) / a0 };
}
inline Coeffs rbjLowpass (double sr, double f, double q)
{
    const double w0 = 2.0 * 3.14159265358979323846 * clampFreq (f, sr) / sr, alpha = std::sin (w0) / (2.0 * q), c = std::cos (w0), a0 = 1.0 + alpha;
    return { (1.0 - c) / 2.0 / a0, (1.0 - c) / a0, (1.0 - c) / 2.0 / a0, -2.0 * c / a0, (1.0 - alpha) / a0 };
}

// Q values of the two cascaded sections of a 4th-order Butterworth filter
constexpr double kButterQ1 = 0.5411961, kButterQ2 = 1.3065630;

inline double magnitudeDb (const Coeffs& c, double f, double sr)
{
    const double w = 2.0 * 3.14159265358979323846 * f / sr;
    const std::complex<double> z1 = std::polar (1.0, -w), z2 = std::polar (1.0, -2.0 * w);
    const auto num = c.b0 + c.b1 * z1 + c.b2 * z2, den = 1.0 + c.a1 * z1 + c.a2 * z2;
    return 20.0 * std::log10 (std::max (1.0e-9, std::abs (num / den)));
}

// Response of one band (0 = HP, 1..3 = parametric, 4 = LP) in dB; 0 when the band is off.
inline double bandResponseDb (const EQParams& p, int band, double f, double sr)
{
    if (band == 0) { if (! p.hp.on) return 0; return magnitudeDb (rbjHighpass (sr, p.hp.freq, kButterQ1), f, sr) + magnitudeDb (rbjHighpass (sr, p.hp.freq, kButterQ2), f, sr); }
    if (band == 4) { if (! p.lp.on) return 0; return magnitudeDb (rbjLowpass (sr, p.lp.freq, kButterQ1), f, sr) + magnitudeDb (rbjLowpass (sr, p.lp.freq, kButterQ2), f, sr); }
    const auto& b = p.band[band - 1];
    return b.on ? magnitudeDb (rbjPeak (sr, b.freq, b.gainDb, b.q), f, sr) : 0.0;
}
inline double totalResponseDb (const EQParams& p, double f, double sr)
{
    double s = 0; for (int b = 0; b < 5; ++b) s += bandResponseDb (p, b, f, sr); return s;
}

// Stereo processor (7 biquad sections per channel, disabled sections are skipped)
class WetEQ
{
public:
    void prepare (double sampleRate) { sr = sampleRate; reset(); params = {}; dirty = true; }
    void reset() { for (auto& s : sec) for (int c = 0; c < 2; ++c) s.z1[c] = s.z2[c] = 0.0; }

    void setParams (const EQParams& p)
    {
        if (! dirty && p == params) return;
        // clear the state of sections that get (re-)enabled to avoid stale ringing
        auto upd = [&] (int idx, bool wasOn, bool isOn, const Coeffs& c)
        { if (isOn && ! wasOn) { sec[idx].z1[0] = sec[idx].z1[1] = sec[idx].z2[0] = sec[idx].z2[1] = 0; } sec[idx].c = c; sec[idx].on = isOn; };
        upd (0, sec[0].on, p.hp.on, rbjHighpass (sr, p.hp.freq, kButterQ1));
        upd (1, sec[1].on, p.hp.on, rbjHighpass (sr, p.hp.freq, kButterQ2));
        for (int b = 0; b < 3; ++b) upd (2 + b, sec[2 + b].on, p.band[b].on, rbjPeak (sr, p.band[b].freq, p.band[b].gainDb, p.band[b].q));
        upd (5, sec[5].on, p.lp.on, rbjLowpass (sr, p.lp.freq, kButterQ1));
        upd (6, sec[6].on, p.lp.on, rbjLowpass (sr, p.lp.freq, kButterQ2));
        params = p; dirty = false;
    }

    void process (float* l, float* r, int n)
    {
        for (auto& s : sec)
        {
            if (! s.on) continue;
            const double b0 = s.c.b0, b1 = s.c.b1, b2 = s.c.b2, a1 = s.c.a1, a2 = s.c.a2;
            float* ch[2] = { l, r };
            for (int c = 0; c < 2; ++c)
            {
                double z1 = s.z1[c], z2 = s.z2[c];
                for (int i = 0; i < n; ++i)
                {
                    const double x = ch[c][i], y = b0 * x + z1;
                    z1 = b1 * x - a1 * y + z2; z2 = b2 * x - a2 * y;
                    ch[c][i] = (float) y;
                }
                s.z1[c] = z1; s.z2[c] = z2;
            }
        }
    }

private:
    struct Section { Coeffs c; double z1[2] {}, z2[2] {}; bool on = false; };
    Section sec[7];
    EQParams params;
    double sr = 48000.0;
    bool dirty = true;
};
} // namespace vd

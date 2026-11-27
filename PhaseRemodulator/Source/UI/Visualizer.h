#pragma once
#include <array>
#include <vector>
#include "Controls.h"

namespace vd::ui
{
// Time (x, ms) / pan (y, R on top) field showing every active voice as a dot. Level = dot saturation, red line = detune.
// Drag a dot: Pan + Delay. Drag the end of the red line: Detune. Mouse wheel on a dot: Level. Ctrl+click resets.
// Shows the *effective* values (after Stereo Spread, Time Drift, Detune Shift and Humanize).
class Visualizer : public juce::Component
{
public:
    explicit Visualizer (PhaseRemodulatorProcessor& p)
        : proc (p), phaseGap (p, vd::id::phaseGap, "PH GAP"), panGap (p, vd::id::panGap, "PAN GAP")
    {
        setMouseCursor (juce::MouseCursor::NormalCursor);
        phaseGap.setAccent (cTime); panGap.setAccent (cPan);
        for (auto* k : { &phaseGap, &panGap }) { k->setCompact (true); addAndMakeVisible (*k); }
        panGap.textFn = [this] { const int mx = proc.panGapMax(); const int v = (int) std::lround (panGap.getValue()); return v < 1 ? juce::String ("OFF") : juce::String (juce::jmin (v, mx)) + (v > mx ? " (max)" : ""); };
    }
    void resized() override
    {   // both little knobs sit left of the vertical (pan) axis: PHASE GAP between 0 and R, PAN GAP between L and the centre
        const auto p = plot(); const int w = 44, h = 44, x = 1;
        phaseGap.setBounds (x, (int) (p.getY() + p.getHeight() * 0.25f) - h / 2 + 4, w, h);
        panGap.setBounds (x, (int) (p.getY() + p.getHeight() * 0.75f) - h / 2 - 4, w, h);
    }

    void paint (juce::Graphics& g) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override { hover = {}; repaint(); }
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    bool isOverHandle (juce::Point<float> pt) const { return hitTest (pt).voice >= 0; }      // false = free space

private:
    enum class Kind { None, Dot, Detune };
    struct Hit { int voice = -1; Kind kind = Kind::None; };

    juce::Rectangle<float> plot() const;
    // fixed time axis 0..1000 ms.  The labelled ticks are evenly spaced; a smooth (monotone cubic) curve runs through them, so the
    // first 200 ms get more room and there are no jumps in the scale.
    static constexpr float kTMax = 1000.f;
    static constexpr int kKnots = 11;
    static constexpr float kKnotT[kKnots] = { 0.f, 25.f, 50.f, 100.f, 150.f, 200.f, 300.f, 400.f, 500.f, 750.f, 1000.f };
    static float knotY (int k) { return (float) k / (float) (kKnots - 1); }
    static float knotSlope (int k)
    {
        auto d = [] (int i) { return (knotY (i + 1) - knotY (i)) / (kKnotT[i + 1] - kKnotT[i]); };
        if (k == 0) return d (0);
        if (k == kKnots - 1) return d (kKnots - 2);
        const float a = d (k - 1), b = d (k);
        return 2.f * a * b / (a + b);
    }
    static float fracOfTime (float t)
    {
        t = juce::jlimit (0.f, kTMax, t);
        int k = 0; while (k < kKnots - 2 && t > kKnotT[k + 1]) ++k;
        const float h = kKnotT[k + 1] - kKnotT[k], s = (t - kKnotT[k]) / h, s2 = s * s, s3 = s2 * s;
        return (2 * s3 - 3 * s2 + 1) * knotY (k) + (s3 - 2 * s2 + s) * h * knotSlope (k) + (-2 * s3 + 3 * s2) * knotY (k + 1) + (s3 - s2) * h * knotSlope (k + 1);
    }
    static float timeOfFrac (float f)
    {
        f = juce::jlimit (0.f, 1.f, f); float lo = 0.f, hi = kTMax;
        for (int i = 0; i < 28; ++i) { const float m = 0.5f * (lo + hi); (fracOfTime (m) < f ? lo : hi) = m; }
        return 0.5f * (lo + hi);
    }
    juce::Point<float> dotPos (const vd::Effective&) const;
    juce::Point<float> detuneEnd (juce::Point<float> dot, float detuneC) const;
    Hit hitTest (juce::Point<float>) const;
    void setBase (const juce::String& id, float real);
    void applyDotDrag (juce::Point<float> pos);


    PhaseRemodulatorProcessor& proc;
    Knob phaseGap, panGap;
    Hit hover, drag;
    struct Trail { std::vector<std::pair<juce::Point<float>, double>> pts; };      // afterglow: recent positions of a dot
    std::array<Trail, vd::kVoices> trails;
    static constexpr float kLineLen = 34.f, kDotR = 10.f;
};
}

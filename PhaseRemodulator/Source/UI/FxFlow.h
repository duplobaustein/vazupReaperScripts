#pragma once
#include "Controls.h"
#include "FxView.h"

namespace vd::ui
{
// Signal flow and routing pins of the three FX slots, drawn in the free lanes above and below the slot boxes (EFFECTS view).
//   top lane    : upper wire = the raw wet voices (feeds every slot whose TOP input is selected)
//                 lower wire = the EQ path (fed by every slot whose TOP output is selected)
//   bottom lane : upper wire = slot -> slot connections (BOTTOM output -> BOTTOM input of a later slot)
//                 (a bottom output that nobody takes goes to the EQ and is drawn as the top output)
// Pins sit on the box edges: left = input, right = output.  Filled = in use, ring = free (click to use), dim ring = no partner (hard-wired).
class FxFlowView : public juce::Component
{
public:
    static constexpr int kLane = 38;                 // height of the free lane above and below the slot boxes
    static constexpr float kPitch = 275.f, kSlotW = 268.f;

    explicit FxFlowView (PhaseRemodulatorProcessor& p) : proc (p) {}

    int stateKey() const
    {
        int k = 0;
        for (int s = 0; s < 3; ++s)
        {
            const auto& sl = proc.fxSlot (s);
            k = k * 7919 + sl.info().type; k = k * 31 + (proc.getReal (vd::id::fx (s, "bypass")) > 0.5f ? 1 : 0);
            k = k * 31 + (proc.getReal (vd::id::fx (s, "inb")) > 0.5f ? 1 : 0); k = k * 31 + (proc.getReal (vd::id::fx (s, "outb")) > 0.5f ? 1 : 0);
        }
        return k;
    }

    bool hitTest (int x, int y) override { return pinAt ({ (float) x, (float) y }) != nullptr; }
    void mouseMove (const juce::MouseEvent& e) override
    {
        const auto* p = pinAt (e.position);
        setMouseCursor (p != nullptr && p->clickable ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
    }
    void mouseDown (const juce::MouseEvent& e) override
    {
        if (const auto* p = pinAt (e.position); p != nullptr && p->clickable)
            proc.setReal (vd::id::fx (p->slot, p->input ? "inb" : "outb"), p->bottom ? 1.f : 0.f);
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        const auto pins = collect();
        const float w = (float) getWidth(), h = (float) getHeight();
        const float boxTop = (float) kLane, boxBot = h - (float) kLane;
        const float eqTopY = 9.f, rawY = 25.f, chainY = h - 25.f, eqBotY = h - 9.f;
        const juce::Colour bus (0xff8ff7f4), wet (0xfff0a35e);          // cyan = chain / EQ path, orange = the wet voices as they come out of the voice section
        const auto rt = proc.fxRoute();

        auto seg = [&] (juce::Point<float> a, juce::Point<float> b, juce::Colour c, bool dotted = false, float th = 2.f)
        {
            juce::Path p; p.startNewSubPath (a); p.lineTo (b); g.setColour (c);
            if (dotted) { juce::Path d; const float dash[2] = { 3.f, 3.f }; juce::PathStrokeType (th * 0.8f).createDashedStroke (d, p, dash, 2); g.fillPath (d); }
            else g.strokePath (p, juce::PathStrokeType (th));
        };
        auto head = [&] (juce::Point<float> tip, float dx, float dy, juce::Colour c)
        {
            const juce::Point<float> back = tip - juce::Point<float> (dx, dy) * 6.f, side (-dy, dx);
            juce::Path t; t.addTriangle (tip, back + side * 3.4f, back - side * 3.4f); g.setColour (c); g.fillPath (t);
        };
        auto dot = [&] (juce::Point<float> c, juce::Colour col) { g.setColour (col); g.fillEllipse (c.x - 2.5f, c.y - 2.5f, 5.f, 5.f); };

        float rawMax = -1.f, eqTopMin = 1e9f, eqBotMin = 1e9f;
        for (int s = 0; s < 3; ++s)
        {
            if (proc.fxSlot (s).info().type <= 0) continue;
            const float x0 = (float) s * kPitch, xin = x0 + 46.f, xout = x0 + kSlotW - 46.f;
            const bool byp = proc.getReal (vd::id::fx (s, "bypass")) > 0.5f;
            const auto cat = fxCategoryColour (vd::fx::registry()[(size_t) (proc.fxSlot (s).info().type - 1)].category).withAlpha (byp ? 0.5f : 1.f);
            if (rt.src[s] < 0) { rawMax = juce::jmax (rawMax, xin); seg ({ xin, rawY }, { xin, boxTop }, cat, byp); if (! byp) head ({ xin, boxTop }, 0.f, 1.f, cat); dot ({ xin, rawY }, wet); }
            else
            {
                const float xs = (float) rt.src[s] * kPitch + kSlotW - 46.f;
                seg ({ xs, boxBot }, { xs, chainY }, cat, byp); seg ({ xs, chainY }, { xin, chainY }, bus, byp);
                seg ({ xin, chainY }, { xin, boxBot }, cat, byp); if (! byp) head ({ xin, boxBot }, 0.f, -1.f, cat);
            }
            if (rt.toEq[s])
            {
                // an output nobody takes goes to the EQ: it is always the top output (a "bottom" output without a taker makes no difference)
                eqTopMin = juce::jmin (eqTopMin, xout); seg ({ xout, boxTop }, { xout, eqTopY }, cat, byp); dot ({ xout, eqTopY }, bus);
            }
        }
        if (rawMax >= 0.f)
        {
            dot ({ 3.f, rawY }, wet); seg ({ 3.f, rawY }, { rawMax, rawY }, wet);
            g.setColour (wet); g.setFont (font (9.5f, true)); g.drawText ("WET VOICES", juce::Rectangle<float> (9.f, rawY - 15.f, 90.f, 12.f).toNearestInt(), juce::Justification::centredLeft, false);
        }
        g.setColour (bus); g.setFont (font (9.5f, true));
        if (eqTopMin < 1e8f) g.drawText ("TO EQ", juce::Rectangle<float> (w - 46.f, eqTopY + 3.f, 36.f, 12.f).toNearestInt(), juce::Justification::centredRight, false);
        if (eqBotMin < 1e8f) g.drawText ("TO EQ", juce::Rectangle<float> (w - 46.f, eqBotY - 15.f, 36.f, 12.f).toNearestInt(), juce::Justification::centredRight, false);
        if (eqTopMin < 1e8f) { seg ({ eqTopMin, eqTopY }, { w - 1.f, eqTopY }, bus); head ({ w, eqTopY }, 1.f, 0.f, bus); }
        if (eqBotMin < 1e8f) { seg ({ eqBotMin, eqBotY }, { w - 1.f, eqBotY }, bus); head ({ w, eqBotY }, 1.f, 0.f, bus); }

        for (const auto& p : pins)
        {
            const float r = 4.6f; const auto c = p.pos;
            g.setColour (juce::Colours::black); g.fillEllipse (c.x - r - 1.f, c.y - r - 1.f, 2 * r + 2.f, 2 * r + 2.f);
            if (p.active) { g.setColour (bus); g.fillEllipse (c.x - r, c.y - r, 2 * r, 2 * r); }
            else { g.setColour (p.partner ? bus.withAlpha (0.8f) : bus.withAlpha (0.35f)); g.drawEllipse (c.x - r, c.y - r, 2 * r, 2 * r, 1.4f); }
        }
        juce::ignoreUnused (rt);
    }

private:
    struct Pin { int slot; bool input, bottom; juce::Point<float> pos; bool active, clickable, partner; };

    std::vector<Pin> collect() const
    {
        std::vector<Pin> v; const auto rt = proc.fxRoute(); const float h = (float) getHeight();
        bool on[3]; for (int s = 0; s < 3; ++s) on[s] = proc.fxSlot (s).info().type > 0;
        for (int s = 0; s < 3; ++s)
        {
            const float x0 = (float) s * kPitch, xin = x0 + 46.f, xout = x0 + kSlotW - 46.f;
            bool earlier = false, later = false;
            for (int i = 0; i < s; ++i) earlier |= on[i] && i < 2;
            for (int j = s + 1; j < 3; ++j) later |= on[j];
            v.push_back ({ s, true, false, { xin, (float) kLane }, on[s] && rt.src[s] < 0, s > 0, true });                                           // top input
            if (s > 0) v.push_back ({ s, true, true, { xin, h - (float) kLane }, on[s] && rt.src[s] >= 0, true, earlier });                         // bottom input
            v.push_back ({ s, false, false, { xout, (float) kLane }, on[s] && rt.toEq[s], s < 2, true });                     // top output
            if (s < 2) v.push_back ({ s, false, true, { xout, h - (float) kLane }, on[s] && ! rt.toEq[s], true, later });                          // bottom output
        }
        return v;
    }
    const Pin* pinAt (juce::Point<float> pt)
    {
        pins = collect();
        for (const auto& p : pins) if (p.pos.getDistanceFrom (pt) <= 9.f) return &p;
        return nullptr;
    }

    PhaseRemodulatorProcessor& proc; std::vector<Pin> pins;
};
}

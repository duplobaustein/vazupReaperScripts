#include "PluginEditor.h"
#include "UI/Controls.h"
#include "UI/FxView.h"
#include "UI/FxFlow.h"
#include "UI/Visualizer.h"
#include "UI/EQView.h"

using namespace juce;
using namespace vd::ui;

namespace
{
const char* groupLabel (vd::Group g)
{
    switch (g) { case vd::Group::Level: return "LEVEL"; case vd::Group::Pan: return "PAN"; case vd::Group::Delay: return "DELAY"; case vd::Group::Detune: return "DETUNE"; }
    return "";
}
void panelBorder (Graphics& g, Rectangle<float> r, bool dim = false, bool cyan = false)
{
    if (cyan) { g.setColour (outline); g.drawRoundedRectangle (r.reduced (1.f), 6.f, 2.f); return; }
    g.setColour (dim ? borderDim : border); g.drawRoundedRectangle (r.reduced (0.75f), 5.f, 1.5f);
}
}

// =================================================================================================================
// one column: on/off label (DRY / WET / OUT), value read-out and an Ableton-style fader with its level meter
class FaderColumn : public Component
{
public:
    FaderColumn (PhaseRemodulatorProcessor& p, const String& name, const char* faderId, const char* muteId)
        : label (p, muteId, name), fader (p, faderId)
    {
        addAndMakeVisible (label); addAndMakeVisible (fader);
    }
    void resized() override
    {
        label.setBounds (5, 6, getWidth() - 10, 22);
        fader.setBounds (0, 38, getWidth(), getHeight() - 38 - 6);          // all the remaining height belongs to the fader / meter
    }
    void tick (float peak, float dt) { label.tick(); fader.setMuted (label.isMuted()); fader.setPeak (peak, dt); }
private:
    MuteLabel label; FaderMeter fader;
};

// =================================================================================================================
class VoiceStrip : public Component
{
public:
    VoiceStrip (PhaseRemodulatorProcessor& p, int v)
        : proc (p), idx (v), num (String (v + 1)),
          level (p, vd::id::voice (v, vd::id::level), ""), pan (p, vd::id::voice (v, vd::id::pan), "", Knob::Mode::Bipolar),
          delay (p, vd::id::voice (v, vd::id::delay), ""), delayN (p, vd::id::voice (v, vd::id::delayNote), ""), detune (p, vd::id::voice (v, vd::id::detune), "", Knob::Mode::Bipolar),   // the row names live in the right column
          sprd ("SPRD"), drift ("DRIFT"), shift ("SHIFT"), rndm ("HMNZ"), meter (-60.f, 6.f, true)
    {
        num.bind (p, vd::id::voice (v, vd::id::on)); num.setFontSize (24.f);
        num.setLit (lcOrange);
        sync.bind (p, vd::id::voice (v, vd::id::delaySync)); sync.setAccent (cTime);
        delayN.setAccent (cTime); delayN.setShowUnit (false); delayN.setLinkInfo (v, vd::Group::Delay);
        delayN.maxStep = [this] { return vd::delayMaxStep (proc.getHostBpm()); };
        delayN.stepMs = [this] (int st) { return vd::delayStepMs (juce::jmin (st, vd::delayMaxStep (proc.getHostBpm())), proc.getHostBpm()); };
        delayN.textFn = [this] { return String (vd::delayStepName (juce::jmin ((int) std::lround (delayN.getValue()), vd::delayMaxStep (proc.getHostBpm())))); };
        level.setAccent (cLevel); pan.setAccent (cPan); delay.setAccent (cTime); detune.setAccent (cDetune);
        for (auto* k : { &level, &pan, &delay, &detune }) k->setShowUnit (false);      // dB / ms / cents are obvious
        level.setLinkInfo (v, vd::Group::Level); pan.setLinkInfo (v, vd::Group::Pan);
        delay.setLinkInfo (v, vd::Group::Delay); detune.setLinkInfo (v, vd::Group::Detune);
        sprd.bind (p, vd::id::voice (v, vd::id::spreadEn)); drift.bind (p, vd::id::voice (v, vd::id::driftEn));
        shift.bind (p, vd::id::voice (v, vd::id::shiftEn)); rndm.bind (p, vd::id::voice (v, vd::id::randEn));
        for (auto* b : { &sprd, &drift, &shift, &rndm }) { b->setLit (teal); b->setFontSize (12.5f); }
        {   // Alt + click: all active voices get the same state for that switch
            struct { FlatButton* b; vd::Toggle t; } sw[4] = { { &sprd, vd::Toggle::Spread }, { &drift, vd::Toggle::Drift }, { &shift, vd::Toggle::Shift }, { &rndm, vd::Toggle::Random } };
            for (auto& s : sw)
            {
                auto* btn = s.b; const auto t = s.t;
                btn->onClick = [this, btn, t] { if (ModifierKeys::currentModifiers.isAltDown()) proc.groupSetAll (t, btn->getToggleState()); };
            }
        }
        sync.onClick = [this] { if (ModifierKeys::currentModifiers.isAltDown()) proc.setAllSync (sync.getToggleState()); };      // Alt + SYNC: all active voices
        num.onClick = [this] { if (ModifierKeys::currentModifiers.isAltDown()) proc.setAllVoicesOn (num.getToggleState()); };   // Alt + voice switch: all voices together
        meter.setSeed (101u + (unsigned) v * 977u);
        for (Component* c : std::initializer_list<Component*> { &num, &level, &pan, &delay, &delayN, &sync, &detune, &sprd, &drift, &shift, &rndm, &meter }) addAndMakeVisible (c);
        delayN.setVisible (false);
    }
    void resized() override
    {
        num.setBounds (6, 7, getWidth() - 12, 52);
        level.setBounds (10, 68, 64, 64); pan.setBounds (10, 135, 64, 64); delay.setBounds (10, 202, 64, 64); delayN.setBounds (10, 202, 64, 64); sync.setBounds (62, 201, 14, 13); detune.setBounds (10, 269, 64, 64);
        meter.setBounds (getWidth() - 23, 80, 15, 250);
        const int bw = 44, bh = 36;
        sprd.setBounds (6, 360, bw, bh); drift.setBounds (getWidth() - 6 - bw, 360, bw, bh);
        shift.setBounds (6, 402, bw, bh); rndm.setBounds (getWidth() - 6 - bw, 402, bw, bh);
    }
    void paint (Graphics& g) override
    {
        const auto r = getLocalBounds().toFloat();
        g.setColour (lcOrange.withAlpha (active ? 0.65f : 0.16f)); g.drawRoundedRectangle (r.reduced (1.f), 9.f, 1.6f);
        // orange line (same as the frame) between the knobs and the switches
        g.setColour (lcOrange.withAlpha (active ? 0.65f : 0.16f)); g.fillRect (1.f, 346.f, (float) getWidth() - 2.f, 1.6f);
    }
    bool isActive() const { return active; }
    void tick (float dt)
    {
        meter.setPeak (proc.takeVoicePeak (idx), dt);
        const bool sy = proc.delaySynced (idx);
        if (sy != lastSync) { lastSync = sy; delay.setVisible (! sy); delayN.setVisible (sy); }
        if (sy) delayN.repaint();
        const bool on = proc.getReal (vd::id::voice (idx, vd::id::on)) > 0.5f;
        if (on != active)
        {
            active = on;
            for (Knob* k : { &level, &pan, &delay, (Knob*) &delayN, &detune }) k->setDimmed (! on);
            sync.setDimmed (! on);
            for (auto* b : { &sprd, &drift, &shift, &rndm }) b->setDimmed (! on);
            meter.setDimmed (! on); repaint();
        }
    }
private:
    PhaseRemodulatorProcessor& proc; int idx; bool active = true, lastSync = false;
    FlatButton num; Knob level, pan, delay; StepKnob delayN; NoteToggle sync; Knob detune; FlatButton sprd, drift, shift, rndm; LevelMeter meter;
};

// =================================================================================================================
// Algorithm selector: a ring split in three equal parts (HQ / LOW LAT / SHIFTER), the active part lit in its colour
class AlgoWheel : public Component
{
public:
    explicit AlgoWheel (PhaseRemodulatorProcessor& p) : proc (p) {}
    void refresh()
    {
        const int m = (int) std::lround (proc.getReal (vd::id::latency));
        const int ms = roundToInt (proc.getLatencyForUI() * 1000.0 / proc.getSampleRate_());          // total plugin latency, engine + FX
        if (m != mode || ms != latMs) { mode = m; latMs = ms; repaint(); }
    }
    void paint (Graphics& g) override
    {
        const auto c = getLocalBounds().toFloat().getCentre(); const float R = (float) jmin (getWidth(), getHeight()) * 0.5f, hub = 0.30f;
        const Colour cols[3] = { meterOrange, Colour (0xff2fd0cf), Colour (0xff3fd16a) };
        const char* names[3] = { "HQ", "LOW", "SHIFT" };
        const float pi = MathConstants<float>::pi, third = 2.f * pi / 3.f;
        Path ring; ring.addEllipse (c.x - R, c.y - R, 2 * R, 2 * R);
        {
            Graphics::ScopedSaveState ss (g); g.reduceClipRegion (ring);                       // everything stays inside one circle: all parts share the same outer edge
            for (int i = 0; i < 3; ++i)
            {
                const float a0 = -third * 0.5f + (float) i * third, a1 = a0 + third;
                Path seg; seg.addPieSegment (c.x - R, c.y - R, 2 * R, 2 * R, a0, a1, hub);
                const bool on = i == mode, hov = i == hoverSeg;
                if (on)
                {
                    g.setColour (cols[i].withAlpha (0.10f)); g.strokePath (seg, PathStrokeType (9.f, PathStrokeType::curved));     // soft glow
                    g.setColour (cols[i].withAlpha (0.16f)); g.strokePath (seg, PathStrokeType (4.5f, PathStrokeType::curved));
                    g.setGradientFill (ColourGradient (cols[i].brighter (0.3f), c.x, c.y - R, cols[i].darker (0.2f), c.x, c.y + R, false));
                }
                else g.setColour (cols[i].withMultipliedBrightness (hov ? 0.3f : 0.18f));
                g.fillPath (seg);
            }
            g.setColour (Colours::black);                                                          // seams of constant width
            for (int i = 0; i < 3; ++i)
            {
                const float a = -third * 0.5f + (float) i * third;
                g.drawLine (c.x + std::sin (a) * R * hub, c.y - std::cos (a) * R * hub, c.x + std::sin (a) * (R + 2.f), c.y - std::cos (a) * (R + 2.f), 3.f);
            }
        }
        for (int i = 0; i < 3; ++i)
        {
            const float am = -third * 0.5f + ((float) i + 0.5f) * third, rm = R * (1.f + hub) * 0.5f + 1.f;
            const Point<float> tp (c.x + std::sin (am) * rm, c.y - std::cos (am) * rm);
            const bool on = i == mode;
            g.setFont (font (10.f, true)); g.setColour (on ? Colours::black.withAlpha (0.85f) : cols[i].withMultipliedBrightness (0.85f));
            g.drawText (names[i], Rectangle<float> (tp.x - 17.f, tp.y - 7.f, 34.f, 14.f).toNearestInt(), Justification::centred, false);
        }
        g.setColour (textDim); g.setFont (font (11.f, true));                                     // latency in ms, in the hub
        g.drawFittedText (String (latMs), Rectangle<float> (R * hub * 1.7f, 14.f).withCentre (c).toNearestInt(), Justification::centred, 1, 0.6f);
    }
    void mouseMove (const MouseEvent& e) override { const int s = segAt (e.position); if (s != hoverSeg) { hoverSeg = s; repaint(); } }
    void mouseExit (const MouseEvent&) override { hoverSeg = -1; repaint(); }
    void mouseDown (const MouseEvent& e) override { const int s = segAt (e.position); if (s >= 0) { proc.history.userTouch (200); proc.setReal (vd::id::latency, (float) s); refresh(); } }
private:
    int segAt (Point<float> pt) const
    {
        const auto c = getLocalBounds().toFloat().getCentre(); const float R = (float) jmin (getWidth(), getHeight()) * 0.5f;
        const float dx = pt.x - c.x, dy = pt.y - c.y, d = std::hypot (dx, dy);
        if (d > R || d < R * 0.3f) return -1;
        const float pi = MathConstants<float>::pi; float a = std::atan2 (dx, -dy) + pi / 3.f;      // 0 at the left edge of the HQ part, clockwise
        while (a < 0.f) a += 2.f * pi;
        return jlimit (0, 2, (int) (a / (2.f * pi / 3.f)));
    }
    PhaseRemodulatorProcessor& proc; int mode = -1, hoverSeg = -1, latMs = -1;
};

// =================================================================================================================
class GroupColumn : public Component
{
public:
    GroupColumn (PhaseRemodulatorProcessor& p, ConfirmOverlay& ov) : proc (p), vsl ("VSLZR"), eff ("EFFECTS"), wheel (p)
    {
        const vd::Group groups[4] = { vd::Group::Level, vd::Group::Pan, vd::Group::Delay, vd::Group::Detune };
        for (int i = 0; i < 4; ++i)
        {
            auto& b = blocks[(size_t) i]; b.g = groups[i]; const auto g0 = groups[i];
            b.rdm = std::make_unique<FlatButton> ("RDM");
            b.sprd = std::make_unique<FlatButton> ("SPRD");
            for (auto* f : { b.rdm.get(), b.sprd.get() }) { f->setFontSize (12.5f); addAndMakeVisible (*f); }
            { const Colour gc = g0 == vd::Group::Level ? cLevel : g0 == vd::Group::Pan ? cPan : g0 == vd::Group::Delay ? cTime : cDetune;
              for (auto* f : { b.rdm.get(), b.sprd.get() }) f->setLit (gc); }
            const String name = groupLabel (b.g); const auto g = b.g;
            b.rdm->onClick = [this, &ov, name, g]
            {
                auto s = rangeSetup (g, "Random " + name + " values on all active voices", false);
                ov.askRange (s, [this, g] (vd::SpreadMode, float lo, float hi) { proc.groupRandom (g, lo, hi); });
            };
            b.sprd->onClick = [this, &ov, name, g]
            {
                auto s = rangeSetup (g, "Spread " + name + " across all active voices", true);
                ov.askRange (s, [this, g] (vd::SpreadMode m, float lo, float hi) { proc.groupSpread (g, m, lo, hi); });
            };
        }
        addAndMakeVisible (wheel);
        for (auto* f : { &vsl, &eff }) { f->setFontSize (12.5f); f->setLit (teal); f->setToggleLook (true); addAndMakeVisible (*f); }
        vsl.setToggleState (true, dontSendNotification);
        vsl.onClick = [this] { setView (0); }; eff.onClick = [this] { setView (1); };
    }
    std::function<void (int)> onView;                              // 0 = VSLZR, 1 = EFFECTS (top panel)
    void setView (int v) { view = v; vsl.setToggleState (v == 0, dontSendNotification); eff.setToggleState (v == 1, dontSendNotification); if (onView) onView (v); }
    void resized() override
    {
        const int w = getWidth(); const int ys[4] = { 68, 135, 202, 269 };
        vsl.setBounds (7, 3, 89, 22); eff.setBounds (7, 28, 89, 22);        // centred in the cyan cell (its top is the top panel's border, about 7 px above this column)
        for (int i = 0; i < 4; ++i)
        {
            auto& b = blocks[(size_t) i]; const int y = ys[i], bw = 42, bh = 29;
            b.rdm->setBounds (6, y + 33, bw, bh);               // RES is gone (Alt + Ctrl + click resets the whole row); RDM sits where LINK used to be
            b.sprd->setBounds (52, y + 33, bw, bh);
            labelRect[(size_t) i] = Rectangle<int> (6, y + 2, 88, 30);
        }
        wheel.setBounds (6, 355, 88, 88);                  // same outer edges as the buttons above, centred vertically in the orange box
    }
    void paint (Graphics& g) override
    {
        // cyan frame of the switch cell only, open at the top (it hangs from the top panel's bottom border)
        const float x0 = 1.2f, x1 = (float) getWidth() - 1.2f, r = 9.f, c1 = 59.f;
        Path p; p.startNewSubPath (x0, 0.f); p.lineTo (x0, c1 - r); p.quadraticTo (x0, c1, x0 + r, c1); p.lineTo (x1 - r, c1); p.quadraticTo (x1, c1, x1, c1 - r); p.lineTo (x1, 0.f);
        g.setColour (outline); g.strokePath (p, PathStrokeType (2.f, PathStrokeType::curved));
        for (int i = 0; i < 4; ++i)   // row names above the RDM / SPRD buttons, in the title font
        {
            const auto gr = blocks[(size_t) i].g;
            g.setColour (gr == vd::Group::Level ? cLevel : gr == vd::Group::Pan ? cPan : gr == vd::Group::Delay ? cTime : cDetune);
            g.setFont (titleFont (21.f).withExtraKerningFactor (0.06f));
            const auto lr = labelRect[(size_t) i];
            for (float dx : { -0.6f, 0.f, 0.6f })                                          // faux bold: the title font has one weight only
                g.drawText (groupLabel (gr), lr.toFloat().translated (dx, 0.f), Justification::centred, false);
        }
    }
    void tick()
    {
        wheel.refresh();
    }
private:
    ConfirmOverlay::RangeSetup rangeSetup (vd::Group g, const String& title, bool modes) const
    {
        ConfirmOverlay::RangeSetup s; s.title = title; s.withModes = modes;
        s.param = proc.apvts.getParameter (vd::id::voice (0, vd::groupParamName (g)));
        const auto r = proc.groupRange (g); s.lo = r.first; s.hi = r.second;
        s.defMode = g == vd::Group::Pan ? vd::SpreadMode::RampUp : vd::SpreadMode::Random;
        switch (g)   // how far the SPREAD knob may reach around the center
        {
            case vd::Group::Level:  s.spreadMax = 30.f;  s.displayScale = 1.f;   s.unit = "dB"; break;
            case vd::Group::Pan:    s.spreadMax = 1.f;   s.displayScale = 100.f; s.unit = "";  break;
            case vd::Group::Delay: s.spreadMax = 100.f; s.displayScale = 1.f;   s.unit = "ms"; break;
            case vd::Group::Detune: s.spreadMax = 50.f;  s.displayScale = 1.f;   s.unit = "c";  break;
        }
        return s;
    }
    struct Block { vd::Group g = vd::Group::Level; std::unique_ptr<FlatButton> rdm, sprd; };
    std::array<Rectangle<int>, 4> labelRect;
    PhaseRemodulatorProcessor& proc; std::array<Block, 4> blocks; AlgoWheel wheel; FlatButton vsl, eff; int view = 0;
};

// =================================================================================================================
// a small die: "new seed" (all pips) or "new values at this position" (a single pip and a target ring)
class DiceButton : public juce::Button
{
public:
    DiceButton (bool here) : juce::Button ("dice"), single (here) {}
    void paintButton (juce::Graphics& g, bool over, bool down) override
    {
        auto b = getLocalBounds().toFloat().reduced (1.5f);
        const auto c = lcViolet.brighter (0.25f);
        g.setColour (c.withAlpha (down ? 0.55f : over ? 0.3f : 0.14f)); g.fillRoundedRectangle (b, 4.5f);
        g.setColour (c.withAlpha (over ? 1.f : 0.85f)); g.drawRoundedRectangle (b, 4.5f, 1.6f);
        const float r = 1.7f, cx = b.getCentreX(), cy = b.getCentreY(), dx = b.getWidth() * 0.27f, dy = b.getHeight() * 0.27f;
        auto pip = [&] (float x, float y) { g.fillEllipse (x - r, y - r, 2 * r, 2 * r); };
        g.setColour (c.brighter (0.3f));
        if (single) { pip (cx, cy); g.drawEllipse (cx - 5.f, cy - 5.f, 10.f, 10.f, 1.1f); }
        else { pip (cx - dx, cy - dy); pip (cx + dx, cy - dy); pip (cx, cy); pip (cx - dx, cy + dy); pip (cx + dx, cy + dy); }
    }
private:
    bool single;
};

// LCARS-style drawer in the Humanize header: a cap bar, up to two cells that grow out of it in steps (one for each dice) and a ticker row.
// slots: 0 = closed (DYNAMIC), 1 = dice 1 (STATIC), 2 = both dice (TIMECODE)
class LcarsDiceDrawer : public juce::Component
{
public:
    DiceButton d1 { false }, d2 { true };
    LcarsDiceDrawer() { addChildComponent (d1); addChildComponent (d2); setInterceptsMouseClicks (false, true); }
    void update (float dt, int slots)
    {
        target = slots; phase += dt;
        const float sp = 5.f * dt;
        // growing: dice 1 first, then dice 2; shrinking: dice 2 first
        const float t1 = slots >= 1 ? 1.f : 0.f, t2 = slots >= 2 ? 1.f : 0.f;
        const bool g1 = t1 > r1, g2 = t2 > r2;
        auto move = [&] (float& v, float t) { v += juce::jlimit (-sp, sp, t - v); };
        if (g2 || t2 < r2) { if (t2 > r2) { if (r1 >= 0.99f) move (r2, t2); } else move (r2, t2); }
        if (t1 > r1) move (r1, t1); else if (t1 < r1) { if (r2 <= 0.01f) move (r1, t1); }
        const bool moving = std::abs (r1 - t1) > 0.001f || std::abs (r2 - t2) > 0.001f;
        const int stepsNow = (int) (r1 * 6) * 10 + (int) (r2 * 6) + (moving ? (int) (phase * 24.f) : (int) (phase * 1.6f)) * 1000;
        d1.setVisible (r1 > 0.995f); d2.setVisible (r2 > 0.995f);
        if (stepsNow != lastKey) { lastKey = stepsNow; repaint(); }
    }
    void resized() override { d1.setBounds (0, kCellY, kCellW, kCellH); d2.setBounds (getWidth() - kCellW, kCellY, kCellW, kCellH); }
    void paint (juce::Graphics& g) override
    {
        const auto c = lcViolet.brighter (0.25f);
        const float w = (float) getWidth();
        // cap bar (always there) with a rounded end on the left
        g.setColour (c.withAlpha (0.9f)); g.fillRoundedRectangle (0.f, 0.f, w, 7.f, 3.5f);
        g.setColour (juce::Colours::black.withAlpha (0.55f)); g.fillRect (w - 9.f, 0.f, 2.f, 7.f);
        auto cell = [&] (float x, float r, bool leading)
        {
            const float q = std::floor (r * 6.f) / 6.f;                                // grows in steps, like a digital readout
            if (q <= 0.f) return;
            const float hh = kCellH * q;
            g.setColour (c.withAlpha (0.12f)); g.fillRoundedRectangle (x, (float) kCellY, (float) kCellW, hh, 4.f);
            g.setColour (c.withAlpha (0.8f)); g.drawRoundedRectangle (x + 0.6f, kCellY + 0.6f, kCellW - 1.2f, hh - 1.2f, 4.f, 1.2f);
            if (q < 1.f && leading) { g.setColour (juce::Colours::white.withAlpha (0.85f)); g.fillRect (x + 3.f, kCellY + hh - 2.f, kCellW - 6.f, 2.f); }   // lit leading edge
        };
        cell (0.f, r1, true); cell (w - kCellW, r2, true);
        // ticker row: segments flicker while the drawer moves, otherwise one slow blink
        const bool moving = std::abs (r1 - (target >= 1 ? 1.f : 0.f)) > 0.001f || std::abs (r2 - (target >= 2 ? 1.f : 0.f)) > 0.001f;
        const float segW[3] = { 13.f, 13.f, 14.f }; float x = 0.f; const float y = (float) getHeight() - 8.f;
        for (int i = 0; i < 3; ++i)
        {
            bool lit;
            if (moving) lit = ((int) (phase * 24.f) * 7 + i * 5) % 3 != 0;
            else lit = i < juce::jmax (1, target) && (i != 2 || ((int) (phase * 1.6f) & 1));
            g.setColour (lit ? c.brighter (0.2f) : c.withAlpha (0.25f)); g.fillRoundedRectangle (x, y, segW[i], 6.f, 3.f);
            x += segW[i] + 2.f;
        }
    }
private:
    static constexpr int kCellY = 11, kCellW = 21, kCellH = 27;
    float r1 = 0.f, r2 = 0.f, phase = 0.f; int target = 0, lastKey = -1;
};

class HumanizePanel : public Component
{
public:
    explicit HumanizePanel (PhaseRemodulatorProcessor& p)
        : proc (p), on ("HUMANIZE"), stat ("STATIC"),
          amount (p, vd::id::hmAmount, "AMOUNT"), gap (p, vd::id::phaseGap, "PHASE GAP"),
          panH (p, vd::id::hmPan, "PAN"), timH (p, vd::id::hmDelay, "DELAY"), detH (p, vd::id::hmDetune, "DETUNE"),
          spread (p, vd::id::spread, "SPREAD"), drift (p, vd::id::drift, "DRIFT"), shift (p, vd::id::shift, "SHIFT"),
          gate (p), warp (p), warp2 (p),
          hRate (p, vd::id::hmLfoRate, "RATE"), hRateN (p, vd::id::hmLfoNote, "RATE"), hPhase (p, vd::id::hmLfoPhase, "SHIFT"), hOff (p, vd::id::hmLfoOffset, "PHASE"), hShape (p, vd::id::hmLfoShape),
          lfoSync ("SYNC"), lfoOn ("TUNE LFO"), rate (p, vd::id::lfoRate, "RATE"), rateN (p, vd::id::lfoNote, "RATE"),
          lfoAmt (p, vd::id::lfoAmount, "AMOUNT"), phase (p, vd::id::lfoPhase, "SHIFT"), off (p, vd::id::lfoOffset, "PHASE"), shape (p, vd::id::lfoShape)
    {
        on.bind (p, vd::id::hmOn); on.setFontSize (15.f); on.setLit (lcViolet);
        hmSync.bind (p, vd::id::hmSync); hmSync.setAccent (lcViolet);
        for (auto* k : { &amount, &panH, &timH, &detH }) k->setAccent (lcViolet);
        gap.setAccent (cTime); spread.setAccent (cPan); drift.setAccent (cTime); shift.setAccent (cDetune);
        for (Knob* k : { &rate, (Knob*) &rateN, &lfoAmt, &phase, &off }) k->setAccent (lcPink);
        for (Knob* k : { &hRate, (Knob*) &hRateN, &hPhase, &hOff }) k->setAccent (lcViolet);
        for (Knob* k : { &hRate, (Knob*) &hRateN, &hPhase, &hOff }) k->setCompact (true);
        for (Knob* k : { &rate, (Knob*) &rateN, &lfoAmt, &phase, &off }) k->setCompact (true);
        for (auto* k : { &rateN, &hRateN })
            k->textFn = [k, this] { const auto* kk = k; return String (vd::lfoStepName ((int) std::lround (kk->getValue()))); };
        hShape.setAccent (lcViolet); warp.setAccent (lcViolet); warp2.setAccent (lcViolet);
        stat.setToggleLook (true); stat.setFontSize (10.f);                       // STATIC (blue) -> TIMECODE (green) -> DYNAMIC (orange)
        stat.onClick = [this] { proc.setReal (vd::id::hmStatic, (float) ((int) std::lround (proc.getReal (vd::id::hmStatic)) % 3 == 1 ? 2 : (int) std::lround (proc.getReal (vd::id::hmStatic)) == 2 ? 0 : 1)); };
        drawer.d1.onClick = [this] { proc.rerollSeed(); };
        drawer.d2.onClick = [this] { proc.rerollHere(); };
        drawer.d1.setTooltip ("New seed: a totally new set of random values"); drawer.d2.setTooltip ("New values for the position that is in effect now (TIMECODE)");
        lfoSync.bind (p, vd::id::lfoSync); lfoSync.setFontSize (11.f); lfoSync.setLit (lcPink);
        lfoOn.bind (p, vd::id::lfoOn); lfoOn.setFontSize (13.f); lfoOn.setLit (lcPink);
        for (Component* c : std::initializer_list<Component*> { &on, &stat, &drawer, &amount, &panH, &timH, &detH, &spread, &drift, &shift, &gate, &warp, &warp2,
                                                                &hRate, &hRateN, &hPhase, &hOff, &hmSync, &hShape, &lfoSync, &lfoOn, &rate, &rateN, &lfoAmt, &phase, &off, &shape }) addAndMakeVisible (c);
        spread.setSiblings ({ &spread, &drift, &shift }); drift.setSiblings ({ &spread, &drift, &shift }); shift.setSiblings ({ &spread, &drift, &shift });
        panH.setSiblings ({ &panH, &timH, &detH }); timH.setSiblings ({ &panH, &timH, &detH }); detH.setSiblings ({ &panH, &timH, &detH });
        applyMode (0, false, false, true);
    }
    void resized() override
    {
        // same geometry as a voice strip: header button row, four knob rows at y 68 / 135 / 202 / 269, divider at 346, switch area below
        const int cx[3] = { 2, 60, 128 };
        on.setBounds (7, 7, 76, 52); stat.setBounds (87, 7, 46, 52); drawer.setBounds (137, 7, 44, 52);
        gate.setBounds (cx[0], 68, 56, 265);                         // gate display (threshold + release handles) / mode label
        warp.setBounds (cx[0] + 2, 94, 52, 239);                     // WARP mode: the whole meter area
        hRate.setBounds (cx[0], 92, 28, 40); hRateN.setBounds (cx[0], 92, 28, 40); hPhase.setBounds (cx[0] + 28, 92, 28, 40);   // LFO mode: tiny knobs, waveform, re-seed button
        hOff.setBounds (cx[0], 132, 28, 40); hmSync.setBounds (cx[0] + 32, 143, 20, 18);          // PHASE under RATE, the sync switch (note) under SHIFT                         // new: PHASE shifts the whole LFO (0-360 deg), below RATE and SHIFT
        hShape.setBounds (cx[0], 178, 56, 30); warp2.setBounds (cx[0] + 2, 214, 52, 131);       // shape button as big as the tune LFO's, WARP at the bottom of the humanize section
        amount.setBounds (cx[1], 66, 56, 60);                        // (the slot at cx[2] / 66 stays free: the Phase Gap knob now lives in the visualizer)
        const int ry[3] = { 135, 202, 269 };                         // = Pan / Delay / Detune rows of the voices
        panH.setBounds (cx[1], ry[0], 56, 64); timH.setBounds (cx[1], ry[1], 56, 64); detH.setBounds (cx[1], ry[2], 56, 64);
        spread.setBounds (cx[2], ry[0], 58, 64); drift.setBounds (cx[2], ry[1], 58, 64); shift.setBounds (cx[2], ry[2], 58, 64);
        // TUNE LFO block: SYNC left of the on-button, which starts at the left end of the rate knob
        lfoSync.setBounds (8, 358, 54, 26); lfoOn.setBounds (66, 358, 116, 26); shape.setBounds (6, 402, 48, 30);
        rate.setBounds (55, 392, 32, 50); rateN.setBounds (55, 392, 32, 50); lfoAmt.setBounds (87, 392, 32, 50); phase.setBounds (119, 392, 32, 50); off.setBounds (151, 392, 32, 50);
    }
    void paint (Graphics& g) override
    {
        // cyan frame like the voice strips, with a notch on the right: the orange spread / drift / shift box belongs to voice 1 and is kept apart from the cyan line
        const float x0 = 1.2f, x1 = (float) getWidth() - 1.2f, y0 = 1.2f, y3 = (float) getHeight() - 1.2f, r = 9.f, nx = 118.f, ny = 127.f, dv = 351.8f, R = 14.f;   // R = orange corner radius (9) + gap
        Path p;
        p.startNewSubPath (x0 + r, y0); p.lineTo (x1 - r, y0); p.quadraticTo (x1, y0, x1, y0 + r);
        p.lineTo (x1, ny - r); p.quadraticTo (x1, ny, x1 - r, ny);                                  // down the right edge, then smoothly round the orange box
        p.lineTo (nx + R, ny); p.quadraticTo (nx, ny, nx, ny + R);
        p.lineTo (nx, dv - R); p.quadraticTo (nx, dv, nx + R, dv); p.lineTo (x1, dv);
        p.lineTo (x1, y3 - r); p.quadraticTo (x1, y3, x1 - r, y3); p.lineTo (x0 + r, y3); p.quadraticTo (x0, y3, x0, y3 - r);
        p.lineTo (x0, y0 + r); p.quadraticTo (x0, y0, x0 + r, y0); p.closeSubPath();
        g.setColour (outline); g.strokePath (p, PathStrokeType (2.f, PathStrokeType::curved));
        g.fillRect (x0, dv - 1.f, nx - x0, 2.f);                                                 // divider between humanize and LFO
    }
    void tick (float dt)
    {
        const int mode = juce::jlimit (0, 2, (int) std::lround (proc.getReal (vd::id::hmMode)));
        const bool hs = proc.getReal (vd::id::hmSync) > 0.5f, ls = proc.getReal (vd::id::lfoSync) > 0.5f;
        applyMode (mode, hs, ls, false);
        gate.setLed (proc.getHumanizeLed());
        gate.setPeak (vd::dbToGain (proc.getHumanizeEnvDb()), dt);
        {
            const int seq = juce::jlimit (0, 2, (int) std::lround (proc.getReal (vd::id::hmStatic)));
            stat.setText (seq == 2 ? "TIME\nCODE" : seq == 1 ? "STATIC" : "DYNAMIC");
            stat.setLit (seq == 2 ? juce::Colour (0xff3ddc97) : seq == 1 ? lcViolet.brighter (0.25f) : meterOrange);
            stat.setToggleState (true, juce::dontSendNotification);
            drawer.update (dt, mode == 0 ? seq : 0);
        }
        shape.setPhase (proc.getLfoPhase(), proc.getReal (vd::id::lfoOn) > 0.5f);
        hShape.setPhase (proc.getHmLfoPhase(), mode == 2 && proc.humanizeOn());
        if (mode == 1) warp.repaint();
        if (mode == 2) warp2.repaint();
        if (ls) rateN.repaint();
        if (mode == 2 && hs) hRateN.repaint();
    }
private:
    void applyMode (int mode, bool hs, bool ls, bool force)
    {
        if (force || mode != lastMode) { lastMode = mode; gate.setMode (mode); warp.setVisible (mode == 1); for (auto* c : std::initializer_list<Component*> { &hPhase, &hOff, &hShape, &warp2, &hmSync }) c->setVisible (mode == 2); }
        if (force || mode != lastMode2 || hs != lastHs) { lastMode2 = mode; lastHs = hs; hRate.setVisible (mode == 2 && ! hs); hRateN.setVisible (mode == 2 && hs); }
        if (force || ls != lastLs) { lastLs = ls; rate.setVisible (! ls); rateN.setVisible (ls); }
    }
    PhaseRemodulatorProcessor& proc; int lastMode = -1, lastMode2 = -1; bool lastHs = false, lastLs = false;
    FlatButton on, stat; NoteToggle hmSync; LcarsDiceDrawer drawer; Knob amount, gap, panH, timH, detH, spread, drift, shift; GateMeter gate; WarpButton warp, warp2;
    Knob hRate; StepKnob hRateN; Knob hPhase, hOff; ShapeSelector hShape;
    FlatButton lfoSync, lfoOn; Knob rate; StepKnob rateN; Knob lfoAmt, phase, off; ShapeSelector shape;
};

// =================================================================================================================
// preset bar in the header strip:  [<] [ preset name v ] [>]  [SAVE] [SAVE AS]
// menu row of a user preset: a click loads it, the small x at the right end asks to delete it
class PresetRow : public PopupMenu::CustomComponent
{
public:
    PresetRow (const String& n, bool ticked, std::shared_ptr<int> pend, int idx) : PopupMenu::CustomComponent (false), name (n), isCurrent (ticked), pending (std::move (pend)), index (idx) {}
    void getIdealSize (int& w, int& h) override { w = name.length() * 8 + 90; h = 24; }
    void paint (Graphics& g) override
    {
        auto r = getLocalBounds().toFloat();
        if (isItemHighlighted()) { g.setColour (teal.withAlpha (0.35f)); g.fillRect (r); }
        g.setColour (isItemHighlighted() ? Colours::white : text); g.setFont (fontPlain (13.f, false));
        g.drawText (name, getLocalBounds().withTrimmedLeft (24).withTrimmedRight (30), Justification::centredLeft, true);
        if (isCurrent) { g.setColour (teal); g.fillEllipse (9.f, r.getCentreY() - 3.f, 6.f, 6.f); }
        const auto xr = xRect().toFloat();                                                        // delete button: a small x at the very right
        if (overX) { g.setColour (meterRed.withAlpha (0.85f)); g.fillRoundedRectangle (xr, 3.f); }
        g.setColour (overX ? Colours::white : textDim.withAlpha (isItemHighlighted() ? 1.f : 0.6f));
        const auto c = xr.getCentre(); Path x; x.startNewSubPath (c.x - 3.5f, c.y - 3.5f); x.lineTo (c.x + 3.5f, c.y + 3.5f); x.startNewSubPath (c.x + 3.5f, c.y - 3.5f); x.lineTo (c.x - 3.5f, c.y + 3.5f);
        g.strokePath (x, PathStrokeType (1.6f));
    }
    void mouseMove (const MouseEvent& e) override { const bool o = xRect().contains (e.getPosition()); if (o != overX) { overX = o; repaint(); } }
    void mouseExit (const MouseEvent&) override { if (overX) { overX = false; repaint(); } }
    void mouseUp (const MouseEvent& e) override
    {
        if (! getLocalBounds().contains (e.getPosition())) return;
        if (xRect().contains (e.getPosition())) *pending = index;                                // x = ask to delete this preset
        triggerMenuItem();
    }
private:
    Rectangle<int> xRect() const { return Rectangle<int> (getWidth() - 24, (getHeight() - 18) / 2, 18, 18); }
    String name; bool isCurrent; std::shared_ptr<int> pending; int index; bool overX = false;
};

class PresetBar : public Component
{
public:
    PresetBar (PhaseRemodulatorProcessor& p, ConfirmOverlay& o) : proc (p), ov (o), prev ("<"), next (">"), save ("SAVE"), saveAs ("SAVE AS")
    {
        for (auto* b : { &prev, &next, &save, &saveAs }) { b->setFontSize (13.f); b->setClassic (teal, btnOffHi, text); addAndMakeVisible (*b); }
        prev.onClick = [this] { step (-1); }; next.onClick = [this] { step (+1); };
        save.onClick = [this]
        {
            if (! proc.presets.currentIsUser()) { askName(); return; }
            SafePointer<PresetBar> sp (this); const auto name = proc.presets.currentName();
            ov.ask ("Overwrite the preset \"" + name + "\" with the current settings?", [sp, name] { if (sp != nullptr) sp->doSave (name); });
        };
        saveAs.onClick = [this] { askName(); };
    }
    void resized() override
    {
        auto b = getLocalBounds().reduced (0, 4);
        prev.setBounds (b.removeFromLeft (30)); b.removeFromLeft (4);
        saveAs.setBounds (b.removeFromRight (84)); b.removeFromRight (4); save.setBounds (b.removeFromRight (64)); b.removeFromRight (4);
        next.setBounds (b.removeFromRight (30)); b.removeFromRight (4);
        nameRect = b;
    }
    void paint (Graphics& g) override
    {
        const auto r = nameRect.toFloat();
        g.setColour (Colours::black); g.fillRoundedRectangle (r, 4.f);
        g.setColour (hover ? teal : border); g.drawRoundedRectangle (r.reduced (0.5f), 4.f, 1.2f);
        g.setColour (text); g.setFont (fontPlain (14.f, true));
        auto name = proc.presets.currentName() + (proc.presets.isModified() ? "  *" : "");
        g.drawText (name, nameRect.reduced (12, 0), Justification::centredLeft, true);
        g.setColour (textDim); g.drawText (proc.presets.currentIsUser() ? "USER" : "FACTORY", nameRect.reduced (30, 0), Justification::centredRight, false);
        Path chev; const float cx = r.getRight() - 14.f, cy = r.getCentreY(); chev.startNewSubPath (cx - 4.f, cy - 2.f); chev.lineTo (cx, cy + 2.f); chev.lineTo (cx + 4.f, cy - 2.f);
        g.strokePath (chev, PathStrokeType (1.5f));
    }
    void tick() { const auto s = proc.presets.currentName() + (proc.presets.isModified() ? "*" : "") + (proc.presets.currentIsUser() ? "u" : "f"); if (s != lastShown) { lastShown = s; repaint(); } }
    void mouseEnter (const MouseEvent& e) override { hover = nameRect.contains (e.getPosition()); repaint(); }
    void mouseMove (const MouseEvent& e) override { const bool h = nameRect.contains (e.getPosition()); if (h != hover) { hover = h; repaint(); } }
    void mouseExit (const MouseEvent&) override { hover = false; repaint(); }
    void mouseDown (const MouseEvent& e) override { if (nameRect.contains (e.getPosition())) showMenu(); }

private:
    void showMenu()
    {
        const auto all = proc.presets.list();
        auto pending = std::make_shared<int> (-1);
        PopupMenu m; m.addSectionHeader ("FACTORY");
        bool userHeader = false;
        for (size_t i = 0; i < all.size(); ++i)
        {
            if (! all[i].factory && ! userHeader) { m.addSeparator(); m.addSectionHeader ("USER"); userHeader = true; }
            const bool cur = all[i].name == proc.presets.currentName() && all[i].factory == ! proc.presets.currentIsUser();
            if (all[i].factory) m.addItem (1000 + (int) i, all[i].name, true, cur);
            else { PopupMenu::Item it (all[i].name); it.itemID = 1000 + (int) i; it.setCustomComponent (new PresetRow (all[i].name, cur, pending, (int) i)); m.addItem (it); }
        }
        if (! userHeader) { m.addSeparator(); m.addSectionHeader ("USER"); m.addItem (1, "(no user presets yet - use SAVE AS)", false); }
        m.addSeparator();
        m.addItem (2, "Open preset folder");
        m.addItem (3, "Delete current user preset", proc.presets.currentIsUser());
        SafePointer<PresetBar> sp (this);
        m.showMenuAsync (PopupMenu::Options().withTargetComponent (this).withMinimumWidth (nameRect.getWidth()), [sp, all, pending] (int r)
        {
            if (sp == nullptr || r == 0) return;
            sp->proc.history.userTouch (150);
            if (r >= 1000 && *pending >= 0 && *pending < (int) all.size() && ! all[(size_t) *pending].factory)      // x clicked on a user preset
            {
                const auto name = all[(size_t) *pending].name;
                sp->ov.ask ("Delete the user preset \"" + name + "\"?", [sp, name] { if (sp != nullptr) { sp->proc.presets.deleteUser (name); sp->repaint(); } });
            }
            else if (r >= 1000) { sp->proc.presets.load (all[(size_t) (r - 1000)]); sp->repaint(); }
            else if (r == 2) { sp->proc.presets.userFolder().createDirectory(); sp->proc.presets.userFolder().revealToUser(); }
            else if (r == 3)
            {
                const auto name = sp->proc.presets.currentName();
                sp->ov.ask ("Delete the user preset \"" + name + "\"?", [sp, name] { if (sp != nullptr) { sp->proc.presets.deleteUser (name); sp->repaint(); } });
            }
        });
    }
    void step (int dir)
    {
        const auto all = proc.presets.list(); if (all.empty()) return;
        int cur = -1; for (size_t i = 0; i < all.size(); ++i) if (all[i].name == proc.presets.currentName() && all[i].factory == ! proc.presets.currentIsUser()) cur = (int) i;
        const int n = (int) all.size(); const int idx = cur < 0 ? (dir > 0 ? 0 : n - 1) : (cur + dir + n) % n;
        proc.history.userTouch (150); proc.presets.load (all[(size_t) idx]); repaint();
    }
    void doSave (const String& name) { proc.presets.saveUser (name); repaint(); }
    void askName()
    {
        const String suggestion = proc.presets.currentIsUser() ? proc.presets.currentName() : String ("My Preset");
        SafePointer<PresetBar> sp (this);
        ov.askText ("Save preset as", suggestion, [sp] (const String& t)
        {
            if (sp == nullptr || t.trim().isEmpty()) return;
            if (sp->proc.presets.userExists (t) && t != sp->proc.presets.currentName())
                sp->ov.ask ("A preset named \"" + t + "\" already exists. Overwrite it?", [sp, t] { if (sp != nullptr) sp->doSave (t); });
            else sp->doSave (t);
        });
    }
    PhaseRemodulatorProcessor& proc; ConfirmOverlay& ov; FlatButton prev, next, save, saveAs;
    Rectangle<int> nameRect; bool hover = false; String lastShown;
};

// =================================================================================================================
// "does it survive mono?"  level change when the output is folded to mono (0 dB = fully compatible, -3 dB = uncorrelated, lower = phase problems)
class MonoMeter : public Component
{
public:
    explicit MonoMeter (PhaseRemodulatorProcessor& p) : proc (p) { setInterceptsMouseClicks (false, false); }
    void tick() { const float v = proc.getMonoLossDb(); if (std::abs (v - shown) > 0.05f) { shown = v; repaint(); } }
    void paint (Graphics& g) override
    {
        auto bar = getLocalBounds().toFloat().reduced (0.f, 6.f);
        g.setColour (Colour (0xff060708)); g.fillRoundedRectangle (bar, 3.f);
        const float prop = jlimit (0.f, 1.f, (shown + 8.f) / 8.f);
        const Colour c = shown > -2.f ? meterGreen : shown > -4.f ? meterOrange : meterRed;
        {   // idle tint: green / orange / red zones, the level lights them up
            Graphics::ScopedSaveState ss (g);
            Path clip; clip.addRoundedRectangle (bar, 3.f); g.reduceClipRegion (clip);
            auto xOf = [&] (float db) { return bar.getX() + bar.getWidth() * jlimit (0.f, 1.f, (db + 8.f) / 8.f); };
            g.setColour (meterRed.withAlpha (0.2f));    g.fillRect (Rectangle<float> (xOf (-8.f), bar.getY(), xOf (-4.f) - xOf (-8.f), bar.getHeight()));
            g.setColour (meterOrange.withAlpha (0.2f)); g.fillRect (Rectangle<float> (xOf (-4.f), bar.getY(), xOf (-2.f) - xOf (-4.f), bar.getHeight()));
            g.setColour (meterGreen.withAlpha (0.2f));  g.fillRect (Rectangle<float> (xOf (-2.f), bar.getY(), xOf (0.f) - xOf (-2.f), bar.getHeight()));
        }
        {
            auto fill = bar.withWidth (jmax (3.f, bar.getWidth() * prop));
            meterGlow (g, fill, c);
            g.setColour (c.withAlpha (0.92f)); g.fillRoundedRectangle (fill, 3.f);
        }
        g.setColour (Colours::white.withAlpha (0.55f)); g.fillRect (bar.getX() + bar.getWidth() * (5.f / 8.f), bar.getY(), 1.f, bar.getHeight());   // -3 dB: uncorrelated material
        meterSpots (g, bar.reduced (1.f), 91u);
        g.setColour (Colour (0xff25c4dd).withAlpha (0.8f)); g.drawRoundedRectangle (bar, 3.f, 1.f);
        const float lineX = bar.getX() + bar.getWidth() * (5.f / 8.f);
        auto label = [&g] (const String& s, Rectangle<float> r, Justification j)
        {
            g.setFont (font (10.5f, true));
            g.setColour (Colours::black.withAlpha (0.8f)); g.drawFittedText (s, r.translated (1.f, 1.f).toNearestInt(), j, 1, 0.8f);
            g.setColour (Colours::white); g.drawFittedText (s, r.toNearestInt(), j, 1, 0.8f);
        };
        label ("MONO CHECK", { bar.getX() + 3.f, bar.getY(), lineX - bar.getX() - 7.f, bar.getHeight() }, Justification::centredRight);   // ends at the white line
        label (String (shown, 1) + " dB", { lineX + 4.f, bar.getY(), bar.getRight() - lineX - 6.f, bar.getHeight() }, Justification::centredLeft);
    }
private:
    PhaseRemodulatorProcessor& proc; float shown = 0.f;
};

// =================================================================================================================
struct PhaseRemodulatorEditor::Content : public Component
{
    explicit Content (PhaseRemodulatorProcessor& p)
        : proc (p), dryCol (p, "DRY", vd::id::dry, vd::id::dryMute), wetCol (p, "WET", vd::id::wet, vd::id::wetMute),
          outCol (p, "OUT", vd::id::out, vd::id::outMute), visualizer (p), eqView (p), humanize (p), groups (p, overlay), eqOnBtn ("ON"), presetBar (p, overlay),
          undoBtn ("UNDO"), redoBtn ("REDO"), mono (p)
    {
        eqOnBtn.bind (p, vd::id::eqOn); eqOnBtn.setFontSize (15.f); eqOnBtn.setLit (teal);
        for (int v = 0; v < vd::kVoices; ++v) { strips.push_back (std::make_unique<VoiceStrip> (p, v)); addAndMakeVisible (*strips.back()); }
        for (Component* c : std::initializer_list<Component*> { &dryCol, &wetCol, &outCol, &visualizer, &eqView, &humanize, &groups }) addAndMakeVisible (c);
        addAndMakeVisible (eqOnBtn);   // after eqView so it sits on top
        addChildComponent (fxFlow);                                                                  // under the slot boxes
        for (int s = 0; s < 3; ++s) { fxViews[(size_t) s] = std::make_unique<FxSlotView> (p, s); addChildComponent (*fxViews[(size_t) s]);
            fxViews[(size_t) s]->onDrag = [this] (int slot, int dx, bool finished)
            {
                const int target = juce::jlimit (0, 2, slot + (int) std::lround (dx / 275.0));
                auto& v = *fxViews[(size_t) slot];
                if (! finished) { v.toFront (false); v.setTopLeftPosition (fxHomeX + slot * 275 + dx, v.getY()); return; }
                v.setTopLeftPosition (fxHomeX + slot * 275, v.getY());
                proc.moveFxSlot (slot, target);
            }; }
        groups.onView = [this] (int v) { view = v; resized(); };
        if (SystemStats::getEnvironmentVariable ("VD_VIEW", {}).isNotEmpty()) groups.setView (1);   // test hook for the snapshot tool
        addAndMakeVisible (presetBar);
        for (auto* b : { &undoBtn, &redoBtn }) { b->setFontSize (12.f); b->setClassic (teal, btnOffHi, text); addAndMakeVisible (*b); }
        undoBtn.onClick = [this] { doUndo(); }; redoBtn.onClick = [this] { doRedo(); };
        addAndMakeVisible (mono);
        addChildComponent (overlay);
        setWantsKeyboardFocus (true);
        addMouseListener (this, true);
        setSize (kBaseW, kBaseH);
    }
    void resized() override
    {
        const int T = kHeaderH;                                  // everything below the header strip is the original sketch layout
        presetBar.setBounds (204, 0, 666, T);
        undoBtn.setBounds (884, 5, 58, T - 10); redoBtn.setBounds (946, 5, 58, T - 10);
        mono.setBounds (kBaseW - 10 - 124, 0, 124, T);
        for (int v = 0; v < vd::kVoices; ++v) strips[(size_t) v]->setBounds (200 + (int) std::lround (v * 103.1), T + 438, 102, 452);
        masterRect = Rectangle<int> (10, T + 10, 188, 422);                                       // master section: dry / wet / out, framed in cyan
        dryCol.setBounds (19, T + 14, 54, 414); wetCol.setBounds (77, T + 14, 54, 414); outCol.setBounds (135, T + 14, 54, 414);
        const int vizL = strips[0]->getX(), vizR = strips[7]->getRight(), eqL = strips[8]->getX(); fxHomeX = vizL;   // aligned with the voice strips below
        (void) vizR;
        const bool vz = view == 0;                                                                // VSLZR: the visualizer fills the whole top panel, EFFECTS: EQ only
        visualizer.setVisible (vz); eqView.setVisible (! vz); eqOnBtn.setVisible (! vz);
        for (int s = 0; s < 3; ++s) { fxViews[(size_t) s]->setVisible (! vz); fxViews[(size_t) s]->setBounds (vizL + s * 275, T + 10 + FxFlowView::kLane, 268, 422 - 2 * FxFlowView::kLane); }   // three equal slots left of the EQ; the lanes above / below carry the signal flow
        fxFlow.setVisible (! vz); fxFlow.setBounds (vizL, T + 10, eqL - vizL, 422);
        visualizer.setBounds (vizL, T + 10, kBaseW - 10 - vizL, 422);
        eqView.setBounds (eqL, T + 10, kBaseW - 10 - eqL, 422);                                  // EQ: diagram + info strip
        humanize.setBounds (10, T + 438, 188, 452);
        groups.setBounds (1440, T + 438, 103, 452);
        eqOnBtn.setBounds (eqView.getRight() - 2 - 86, eqView.getY() + (int) EQView::kDiagH + 4 + 40, 70, 30);
        overlay.setBounds (getLocalBounds());
    }
    void paint (Graphics& g) override
    {
        g.fillAll (bg);
        g.setColour (teal); g.setFont (titleFont (23.f).withExtraKerningFactor (0.06f)); g.drawText ("PHASE REMODULATOR", Rectangle<int> (14, 0, 185, kHeaderH), Justification::centredLeft, false);
        g.setColour (outline); g.drawRoundedRectangle (masterRect.toFloat().reduced (1.2f), 9.f, 2.f);
        g.setColour (borderDim); g.fillRect (0, kHeaderH - 1, getWidth(), 1);
    }
    void paintOverChildren (Graphics& g) override
    {   // orange box (spread / drift / shift) attached to voice 1: shares voice 1's left edge; its bottom line is the voice divider continued to the left
        const auto& s0 = *strips[0];
        const float ex = (float) s0.getX() + 1.f, yTop = (float) humanize.getY() + 132.f, yBot = (float) s0.getY() + 346.8f, xl = (float) humanize.getX() + 123.f;
        Path p; p.startNewSubPath (ex, yTop); p.lineTo (xl + 9.f, yTop); p.quadraticTo (xl, yTop, xl, yTop + 9.f); p.lineTo (xl, yBot - 9.f); p.quadraticTo (xl, yBot, xl + 9.f, yBot); p.lineTo (ex, yBot);
        g.setColour (lcOrange.withAlpha (s0.isActive() ? 0.65f : 0.16f)); g.strokePath (p, PathStrokeType (1.6f));
        {   // right: one orange box around the group buttons and the algorithm wheel, attached to voice 12; its right edge is level with the cyan switch cell above
            const auto& s11 = *strips[(size_t) vd::kVoices - 1];
            const float ex2 = (float) s11.getRight() - 1.f, yT = (float) groups.getY() + 64.f, yD = (float) s11.getY() + 346.8f, yB = (float) s11.getBottom() - 1.f, xr = (float) groups.getRight() - 1.2f;
            Path q; q.startNewSubPath (ex2, yT); q.lineTo (xr - 9.f, yT); q.quadraticTo (xr, yT, xr, yT + 9.f); q.lineTo (xr, yB - 9.f); q.quadraticTo (xr, yB, xr - 9.f, yB); q.lineTo (ex2, yB);
            q.startNewSubPath (ex2, yD); q.lineTo (xr, yD);
            g.setColour (lcOrange.withAlpha (s11.isActive() ? 0.65f : 0.16f)); g.strokePath (q, PathStrokeType (1.6f));
        }
        g.setColour (outline);   // the right column hangs from the top panel: bridge its two side lines up to the panel's bottom border
        g.fillRect ((float) groups.getX() + 0.2f, (float) groups.getY() - 8.f, 2.f, 9.f); g.fillRect ((float) groups.getRight() - 2.2f, (float) groups.getY() - 8.f, 2.f, 9.f);
    }
    void tick (float dt)
    {
        dryCol.tick (proc.takeDryPeak(), dt); wetCol.tick (proc.takeWetPeak(), dt); outCol.tick (proc.takeOutPeak(), dt);
        for (auto& s : strips) s->tick (dt);
        humanize.tick (dt); groups.tick(); presetBar.tick(); mono.tick();
        proc.history.poll();
        undoBtn.setDimmed (! proc.history.canUndo()); redoBtn.setDimmed (! proc.history.canRedo());
        if (view == 0) visualizer.repaint(); else { for (auto& f : fxViews) f->tick(); const int fk = fxFlow.stateKey(); if (fk != lastFlowKey) { lastFlowKey = fk; fxFlow.repaint(); } }
        const auto eqNow = proc.readEQ();
        const bool eqOnNow = proc.getReal (vd::id::eqOn) > 0.5f;
        if (eqNow != lastEQ || eqOnNow != lastEqOn) { lastEQ = eqNow; lastEqOn = eqOnNow; eqView.repaint(); }
    }

    // ---- undo / redo (whole parameter set)
    void doUndo() { proc.history.undo(); repaint(); }
    void doRedo() { proc.history.redo(); repaint(); }
    void mouseDown (const MouseEvent& e) override
    {
        proc.history.userTouch(); proc.history.setMouseBusy (true);
        if (dynamic_cast<TextEditor*> (e.originalComponent) == nullptr && ! overlay.isVisible()) grabKeyboardFocus();
    }
    void mouseUp (const MouseEvent&) override { proc.history.setMouseBusy (false); proc.history.userTouch (150); }
    void mouseDoubleClick (const MouseEvent& e) override
    {   // double-click on free space of the visualizer / the FX section switches between the two views
        bool free = false;
        if (view == 0 && e.originalComponent == &visualizer) free = ! visualizer.isOverHandle (e.getEventRelativeTo (&visualizer).position);
        else if (view == 1)
            for (auto& f : fxViews)
                if (e.originalComponent == f.get()) free = f->isFreeSpot (e.getEventRelativeTo (f.get()).getPosition());
        if (free) groups.setView (view == 0 ? 1 : 0);
    }
    void mouseWheelMove (const MouseEvent&, const MouseWheelDetails&) override { proc.history.userTouch (400); }
    bool keyPressed (const KeyPress& k) override
    {
        if (! k.getModifiers().isCommandDown() && ! k.getModifiers().isCtrlDown()) return false;
        const auto ch = CharacterFunctions::toUpperCase ((juce_wchar) k.getKeyCode());
        if (ch == 'Z') { if (k.getModifiers().isShiftDown()) doRedo(); else doUndo(); return true; }
        if (ch == 'Y') { doRedo(); return true; }
        return false;
    }

    PhaseRemodulatorProcessor& proc; int view = 0;
    Rectangle<int> masterRect;
    FaderColumn dryCol, wetCol, outCol; Visualizer visualizer; EQView eqView; HumanizePanel humanize;
    FxFlowView fxFlow { proc }; int lastFlowKey = 0;
    std::array<std::unique_ptr<FxSlotView>, 3> fxViews;
    int fxHomeX = 0;
    ConfirmOverlay overlay; GroupColumn groups; std::vector<std::unique_ptr<VoiceStrip>> strips; vd::EQParams lastEQ; bool lastEqOn = true; FlatButton eqOnBtn; PresetBar presetBar; FlatButton undoBtn, redoBtn; MonoMeter mono;
};

// =================================================================================================================
PhaseRemodulatorEditor::PhaseRemodulatorEditor (PhaseRemodulatorProcessor& p) : AudioProcessorEditor (p), proc (p)
{
    content = std::make_unique<Content> (p);
    addAndMakeVisible (*content);
    constrainer.setFixedAspectRatio ((double) kBaseW / kBaseH);
    constrainer.setMinimumSize (kBaseW / 3, kBaseH / 3);
    constrainer.setMaximumSize (kBaseW * 2, kBaseH * 2);
    setConstrainer (&constrainer);
    setResizable (true, true);
    setSize (kBaseW * 85 / 100, kBaseH * 85 / 100);
    startTimerHz (30);
}
PhaseRemodulatorEditor::~PhaseRemodulatorEditor() { stopTimer(); setConstrainer (nullptr); }

void PhaseRemodulatorEditor::paint (Graphics& g) { g.fillAll (bg); }
void PhaseRemodulatorEditor::resized()
{
    const float s = (float) getWidth() / (float) kBaseW;
    content->setTransform (AffineTransform::scale (s));
    content->setBounds (0, 0, kBaseW, kBaseH);
}
void PhaseRemodulatorEditor::timerCallback() { content->tick (1.f / 30.f); }
void PhaseRemodulatorEditor::refreshNow() { content->tick (1.f / 30.f); }
void PhaseRemodulatorEditor::showSpreadDialogDemo()
{
    ConfirmOverlay::RangeSetup s; s.title = "Spread DELAY across all active voices"; s.param = proc.apvts.getParameter (vd::id::voice (0, vd::id::delay));
    const auto r = proc.groupRange (vd::Group::Delay); s.lo = r.first; s.hi = r.second; s.spreadMax = 100.f; s.unit = "ms"; s.startCentre = true;
    content->overlay.askRange (s, [] (vd::SpreadMode, float, float) {});
}

// =================================================================================================================
// headless snapshot for the test tool: demo settings similar to the sketch
int writeEditorSnapshot (const String& path, float scale, bool showSpreadDialog)
{
    PhaseRemodulatorProcessor p; p.setRateAndBufferSizeDetails (48000.0, 512); p.prepareToPlay (48000.0, 512);
    const float pan[12] = { -0.9f, -0.35f, -0.7f, -0.1f, -0.6f, 0.1f, -0.55f, 0.65f, 0.25f, 0.5f, 0.8f, 0.3f };
    const float tim[12] = { 12.f, 42.f, 12.f, 55.f, 38.f, 128.f, 27.f, 60.f, 66.f, 88.f, 84.f, 100.f };
    const float det[12] = { -4.f, 12.f, 40.f, -33.f, 17.f, 28.f, -12.f, 6.f, -20.f, 35.f, 45.f, 9.f };
    for (int v = 0; v < 12; ++v)
    {
        p.setReal (vd::id::voice (v, vd::id::on), 1.f); p.setReal (vd::id::voice (v, vd::id::pan), pan[v]);
        p.setReal (vd::id::voice (v, vd::id::delay), tim[v]); p.setReal (vd::id::voice (v, vd::id::detune), det[v]);
        p.setReal (vd::id::voice (v, vd::id::level), -9.f + (float) ((v * 7) % 11));
    }
    p.setReal (vd::id::voice (7, vd::id::on), 0.f);
    p.setReal (vd::id::hmOn, 1.f); p.setReal (vd::id::lfoOn, 1.f); p.setReal (vd::id::lfoShape, 0.f);
    p.setReal (vd::id::eq ("hp", "on"), 1.f); p.setReal (vd::id::eq ("hp", "f"), 80.f); p.setReal (vd::id::eq ("lp", "on"), 1.f); p.setReal (vd::id::eq ("lp", "f"), 10000.f);
    p.setReal (vd::id::eq ("b1", "g"), -6.f); p.setReal (vd::id::eq ("b1", "f"), 200.f); p.setReal (vd::id::eq ("b2", "g"), 4.f); p.setReal (vd::id::eq ("b2", "f"), 800.f);
    p.setReal (vd::id::eq ("b3", "g"), -1.3f); p.setReal (vd::id::eq ("b3", "f"), 3020.f);
    if (SystemStats::getEnvironmentVariable ("VD_FX", {}).isNotEmpty())      // test hook: three demo effects (Dynamics, Reverb, Modulation)
    {
        const char* demo[3] = { "Pressure6", "kPlate140", "StereoChorus" };
        for (int s = 0; s < 3; ++s) { for (size_t i = 0; i < vd::fx::registry().size(); ++i) if (String (vd::fx::registry()[i].id) == demo[s]) p.fxSlot (s).selectType ((int) i + 1); }
        p.setReal (vd::id::fx (1, "inb"), 0.f); p.setReal (vd::id::fx (1, "outb"), 0.f); p.setReal (vd::id::fx (1, "mix"), 30.f);
    }
    if (auto m = SystemStats::getEnvironmentVariable ("VD_SHAPE", {}); m.isNotEmpty()) { p.setReal (vd::id::lfoShape, (float) m.getIntValue()); p.setReal (vd::id::hmLfoShape, (float) m.getIntValue() + 1.f); }
    if (auto m = SystemStats::getEnvironmentVariable ("VD_MODE", {}); m.isNotEmpty()) p.setReal (vd::id::hmMode, (float) m.getIntValue());
    if (auto m = SystemStats::getEnvironmentVariable ("VD_SEQ", {}); m.isNotEmpty()) p.setReal (vd::id::hmStatic, (float) m.getIntValue());
    if (SystemStats::getEnvironmentVariable ("VD_SYNC", {}).isNotEmpty())
    {
        p.setReal (vd::id::lfoSync, 1.f); p.setReal (vd::id::hmSync, 1.f); p.setReal (vd::id::voice (1, vd::id::delaySync), 1.f); p.setReal (vd::id::voice (1, vd::id::delayNote), 5.f);
        p.setReal (vd::id::voice (3, vd::id::delaySync), 1.f); p.setReal (vd::id::voice (3, vd::id::delayNote), 8.f);
    }
    p.setReal (vd::id::dry, 0.f); p.setReal (vd::id::wet, -9.f); p.setReal (vd::id::out, -4.1f);
    p.setReal (vd::id::linkPan, 1.f);
    // some audio so the meters have something to show
    AudioBuffer<float> buf (2, 512); MidiBuffer midi; double ph = 0;
    for (int b = 0; b < 400; ++b)
    {
        for (int i = 0; i < 512; ++i) { float s = 0; for (int k = 1; k <= 5; ++k) s += (float) std::sin (ph * k) / (float) k; buf.setSample (0, i, 0.28f * s * (b < 330 ? 1.f : 0.f)); buf.setSample (1, i, buf.getSample (0, i)); ph += 2 * MathConstants<double>::pi * 190.0 / 48000.0; }
        p.processBlock (buf, midi);
    }
    std::unique_ptr<AudioProcessorEditor> ed (p.createEditor());
    const int w = (int) std::lround (kBaseW * scale), h = (int) std::lround (kBaseH * scale);
    ed->setSize (w, h);
    for (int f = 0, nf = jmax (1, SystemStats::getEnvironmentVariable ("VD_ANIM", "1").getIntValue()); f < nf; ++f) static_cast<PhaseRemodulatorEditor*> (ed.get())->refreshNow();   // VD_ANIM = number of 1/30 s frames to run (animation test)
    if (showSpreadDialog) static_cast<PhaseRemodulatorEditor*> (ed.get())->showSpreadDialogDemo();
    Image img = ed->createComponentSnapshot (ed->getLocalBounds(), true, 1.0f);
    File f (path); f.deleteFile();
    FileOutputStream os (f);
    if (! os.openedOk()) return 1;
    PNGImageFormat png; return png.writeImageToStream (img, os) ? 0 : 1;
}

#include "Visualizer.h"

using namespace juce;

namespace vd::ui
{
Rectangle<float> Visualizer::plot() const
{
    return getLocalBounds().toFloat().withTrimmedLeft (46.f).withTrimmedRight (28.f).withTrimmedTop (30.f).withTrimmedBottom (18.f);
}

Point<float> Visualizer::dotPos (const vd::Effective& e) const
{
    const auto p = plot();
    return { p.getX() + fracOfTime (e.delayMs) * p.getWidth(), p.getCentreY() - e.pan * p.getHeight() * 0.5f };
}

Point<float> Visualizer::detuneEnd (Point<float> dot, float detuneC) const
{
    const float th = jlimit (-1.f, 1.f, detuneC / 50.f) * MathConstants<float>::halfPi;     // full angle = 50 cents
    return { dot.x + kLineLen * std::cos (th), dot.y - kLineLen * std::sin (th) };
}

Visualizer::Hit Visualizer::hitTest (Point<float> pt) const
{
    auto act = proc.activeVoices();
    for (int i = (int) act.size() - 1; i >= 0; --i)
    {
        const int v = act[(size_t) i];
        const auto e = proc.effectiveVoice (v);
        const auto d = dotPos (e);
        if (pt.getDistanceFrom (detuneEnd (d, e.detuneC)) <= 8.f) return { v, Kind::Detune };
        if (pt.getDistanceFrom (d) <= kDotR + 3.f) return { v, Kind::Dot };
    }
    return {};
}

void Visualizer::paint (Graphics& g)
{
    auto b = getLocalBounds().toFloat();
    g.setColour (Colours::black); g.fillPath (panelShape (b, 9.f));
    {   // uneven back light: faint teal glow with darker blotches at random (but fixed) places
        Path clip; clip.addRoundedRectangle (b, 4.f); Graphics::ScopedSaveState ss (g); g.reduceClipRegion (clip);
        g.setGradientFill (ColourGradient (Colour (0xff0b2227), 0.f, b.getY(), Colour (0xff04090b), 0.f, b.getBottom(), false)); g.fillRect (b);
        Random rr (20271027);
        for (int i = 0; i < 9; ++i)
        {
            const float cx = b.getX() + rr.nextFloat() * b.getWidth(), cy2 = b.getY() + rr.nextFloat() * b.getHeight(), R = 60.f + rr.nextFloat() * 150.f, a = 0.35f + rr.nextFloat() * 0.4f;
            g.setGradientFill (ColourGradient (Colours::black.withAlpha (a), cx, cy2, Colours::black.withAlpha (0.f), cx + R, cy2, true)); g.fillRect (b);
        }
    }
    g.setColour (outline); g.strokePath (panelShape (b.reduced (1.2f), 9.f), PathStrokeType (2.f));
    const auto p = plot();
    const float cy = p.getCentreY();

    // faint pan grid
    g.setColour (Colours::white.withAlpha (0.06f));
    for (float pan : { -1.f, -0.5f, 0.5f, 1.f }) g.fillRect (p.getX(), cy - pan * p.getHeight() * 0.5f, p.getWidth(), 1.f);

    // time axis (yellow) with ticks - glowing
    g.setFont (font (10.f));
    auto glowRect = [&g] (Rectangle<float> r, Colour c)
    {
        g.setColour (c.withAlpha (0.07f)); g.fillRoundedRectangle (r.expanded (6.f), 6.f);
        g.setColour (c.withAlpha (0.14f)); g.fillRoundedRectangle (r.expanded (3.f), 4.f);
        g.setColour (c); g.fillRect (r);
    };
    for (float t : { 0.f, 25.f, 50.f, 100.f, 150.f, 200.f, 300.f, 400.f, 500.f, 750.f, 1000.f })
    {
        const float x = p.getX() + fracOfTime (t) / 1.f * p.getWidth();
        g.setColour (Colours::white.withAlpha (0.05f)); g.fillRect (x - 0.5f, p.getY(), 1.f, p.getHeight());
        glowRect (Rectangle<float> (x - 0.5f, cy - 4.f, 1.f, 8.f), axisTime);
        g.setColour (axisTime.brighter (0.5f).withAlpha (0.9f));
        g.drawText (String ((int) t) + (t >= 1000.f ? " ms" : "ms"), Rectangle<float> (x - 22.f, cy + 7.f, 44.f, 12.f).toNearestInt(), Justification::centred, false);
    }
    glowRect (Rectangle<float> (p.getX(), cy - 1.f, p.getWidth(), 2.5f), axisTime);
    {   // note values at the host tempo, above the axis
        const float bpm = proc.getHostBpm();
        g.setFont (font (9.5f, true));
        for (int n : { 1, 4, 7, 10, 13, 16 })
        {
            const float ms = vd::noteMs (n, bpm); if (ms > kTMax) continue;
            const float x = p.getX() + fracOfTime (ms) * p.getWidth();
            g.setColour (axisTime.withAlpha (0.8f)); g.fillRect (x - 0.5f, cy - 11.f, 1.f, 9.f);
            g.setColour (axisTime.brighter (0.4f).withAlpha (0.85f));
            g.drawText (vd::noteDefs()[n].name, Rectangle<float> (x - 18.f, cy - 24.f, 36.f, 12.f).toNearestInt(), Justification::centred, false);
        }
    }
    // pan axis (blue)
    glowRect (Rectangle<float> (p.getX() - 1.f, p.getY() - 6.f, 2.5f, p.getHeight() + 12.f), axisPan);
    g.setFont (font (12.f, true)); g.setColour (axisPan.brighter (0.4f));
    g.drawText ("R", Rectangle<float> (p.getX() - 30.f, p.getY() - 8.f, 22.f, 14.f).toNearestInt(), Justification::centredRight, false);
    g.drawText ("L", Rectangle<float> (p.getX() - 30.f, p.getBottom() - 6.f, 22.f, 14.f).toNearestInt(), Justification::centredRight, false);
    g.setColour (axisTime); g.setFont (font (11.f, true));
    g.drawText ("ms", Rectangle<float> (p.getX() - 34.f, cy - 8.f, 26.f, 14.f).toNearestInt(), Justification::centredRight, false);

    {   // faint "VISUALIZER" label in the console font, like a switched-off lamp: no box
        g.setColour (axisPan.brighter (0.2f).withAlpha (0.3f)); g.setFont (titleFont (21.f).withExtraKerningFactor (0.06f));
        g.drawText ("VISUALIZER", Rectangle<int> ((int) p.getX() + 12, 3, 160, 26), Justification::centredLeft, false);
    }

    const auto act = proc.activeVoices();
    if (act.empty())
    {
        g.setColour (textDim); g.setFont (font (14.f));
        g.drawText ("no active voices - switch a voice on", getLocalBounds().withTrimmedLeft (50), Justification::centred);
        return;
    }

    // detune lines first, dots on top
    struct V { int v; vd::Effective e; Point<float> d; };
    std::vector<V> vs;
    for (int v : act) { const auto e = proc.effectiveVoice (v); vs.push_back ({ v, e, dotPos (e) }); }
    for (const auto& x : vs)
    {
        const auto end = detuneEnd (x.d, x.e.detuneC);
        const bool act_ = (hover.voice == x.v && hover.kind == Kind::Detune) || (drag.voice == x.v && drag.kind == Kind::Detune);
        const auto lc = act_ ? detuneRed.brighter (0.4f) : detuneRed;
        g.setColour (lc.withAlpha (0.10f)); g.drawLine (x.d.x, x.d.y, end.x, end.y, 9.f);
        g.setColour (lc.withAlpha (0.20f)); g.drawLine (x.d.x, x.d.y, end.x, end.y, 5.5f);
        g.setColour (lc); g.drawLine (x.d.x, x.d.y, end.x, end.y, 2.f);
        g.setGradientFill (ColourGradient (lc.withAlpha (0.45f), end.x, end.y, lc.withAlpha (0.f), end.x + 9.f, end.y, true)); g.fillEllipse (end.x - 9.f, end.y - 9.f, 18.f, 18.f);
        g.setColour (lc.brighter (0.3f)); g.fillEllipse (end.x - 3.f, end.y - 3.f, 6.f, 6.f);
    }
    // afterglow trails
    const double now = Time::getMillisecondCounterHiRes(); constexpr double kTrailMs = 520.0;
    for (size_t i = 0; i < trails.size(); ++i) { bool on = false; for (const auto& x : vs) if (x.v == (int) i) on = true; if (! on) trails[i].pts.clear(); }
    for (const auto& x : vs)
    {
        auto& tr = trails[(size_t) x.v];
        if (tr.pts.empty() || tr.pts.back().first.getDistanceFrom (x.d) > 0.8f) tr.pts.push_back ({ x.d, now });
        while (! tr.pts.empty() && now - tr.pts.front().second > kTrailMs) tr.pts.erase (tr.pts.begin());
        const float sat = jmap (jlimit (-30.f, 6.f, x.e.levelDb), -30.f, 6.f, 0.12f, 1.f);
        const auto dc = Colour::fromHSV (0.30f, sat, 0.80f, 1.f);
        for (size_t i = 1; i < tr.pts.size(); ++i)
        {
            const float age = (float) ((now - tr.pts[i].second) / kTrailMs), al = 0.38f * (1.f - age) * (1.f - age);
            if (al < 0.01f) continue;
            const float fo = jmax (0.f, 1.f - age * 2.1f);                                 // the outer glow dies out sooner than the core
            g.setColour (dc.withAlpha (0.19f * fo * fo)); g.drawLine (Line<float> (tr.pts[i - 1].first, tr.pts[i].first), kDotR * 3.2f);
            g.setColour (dc.withAlpha (al)); g.drawLine (Line<float> (tr.pts[i - 1].first, tr.pts[i].first), kDotR * 1.5f);
        }
    }
    for (const auto& x : vs)
    {
        const float sat = jmap (jlimit (-30.f, 6.f, x.e.levelDb), -30.f, 6.f, 0.12f, 1.f);
        const bool lit = (hover.voice == x.v && hover.kind == Kind::Dot) || (drag.voice == x.v && drag.kind == Kind::Dot);
        const auto dc = Colour::fromHSV (0.30f, sat, 0.80f, 1.f);
        const float hr = kDotR * (1.25f + 1.4f * sat);                                   // halo shrinks with the level
        g.setGradientFill (ColourGradient (dc.withAlpha (0.5f * (0.4f + 0.6f * sat)), x.d.x, x.d.y, dc.withAlpha (0.f), x.d.x + hr, x.d.y, true));
        g.fillEllipse (x.d.x - hr, x.d.y - hr, hr * 2.f, hr * 2.f);
        g.setGradientFill (ColourGradient (dc.brighter (0.45f), x.d.x - kDotR * 0.4f, x.d.y - kDotR * 0.5f, dc.darker (0.1f), x.d.x + kDotR, x.d.y + kDotR, true));
        g.fillEllipse (x.d.x - kDotR, x.d.y - kDotR, kDotR * 2, kDotR * 2);
        if (lit) { g.setColour (Colours::white); g.drawEllipse (x.d.x - kDotR, x.d.y - kDotR, kDotR * 2, kDotR * 2, 2.f); }
        g.setColour (Colours::black.withAlpha (0.85f)); g.setFont (font (11.f, true));
        g.drawText (String (x.v + 1), Rectangle<float> (x.d.x - kDotR, x.d.y - kDotR, kDotR * 2, kDotR * 2).toNearestInt(), Justification::centred, false);
    }

    // read-out for the voice under the mouse / being dragged
    const int rv = drag.voice >= 0 ? drag.voice : hover.voice;
    if (rv >= 0)
    {
        const auto e = proc.effectiveVoice (rv);
        const String pan = e.pan < -0.005f ? String (roundToInt (-e.pan * 100)) + "L" : e.pan > 0.005f ? String (roundToInt (e.pan * 100)) + "R" : "C";
        const String s = "Voice " + String (rv + 1) + "   Pan " + pan + "   Delay " + String (e.delayMs, 1) + " ms   Detune " + String (e.detuneC, 1) + " c   Level " + (e.levelDb <= -99.5f ? String ("-inf") : String (e.levelDb, 1)) + " dB";
        g.setColour (Colours::black.withAlpha (0.7f)); g.fillRoundedRectangle (Rectangle<float> (p.getX() + 6.f, b.getBottom() - 24.f, 470.f, 18.f), 3.f);
        g.setColour (teal); g.setFont (font (11.f)); g.drawText (s, Rectangle<int> ((int) p.getX() + 12, (int) b.getBottom() - 24, 460, 18), Justification::centredLeft, false);
    }
}

void Visualizer::mouseMove (const MouseEvent& e)
{
    const auto h = hitTest (e.position);
    if (h.voice != hover.voice || h.kind != hover.kind)
    {
        hover = h; repaint();
        setMouseCursor (h.kind == Kind::Dot ? MouseCursor::UpDownLeftRightResizeCursor : h.kind == Kind::Detune ? MouseCursor::UpDownResizeCursor : MouseCursor::NormalCursor);
    }
}

void Visualizer::setBase (const String& pid, float real)
{
    auto* p = proc.apvts.getParameter (pid);
    p->setValueNotifyingHost (p->convertTo0to1 (real));
}

void Visualizer::mouseDown (const MouseEvent& e)
{
    const auto h = hitTest (e.position);
    if (h.voice < 0) return;
    if (e.mods.isCommandDown() || e.mods.isCtrlDown())
    {
        auto reset = [this, &h] (const char* name)
        { const auto pid = vd::id::voice (h.voice, name); auto* p = proc.apvts.getParameter (pid); p->beginChangeGesture(); p->setValueNotifyingHost (p->getDefaultValue()); p->endChangeGesture(); };
        if (h.kind == Kind::Dot) { reset (vd::id::pan); reset (vd::id::delay); } else reset (vd::id::detune);
        return;
    }
    drag = h;
    if (h.kind == Kind::Dot) { for (auto* n : { vd::id::pan, vd::id::delay, vd::id::delayNote }) proc.apvts.getParameter (vd::id::voice (h.voice, n))->beginChangeGesture(); }
    else proc.apvts.getParameter (vd::id::voice (h.voice, vd::id::detune))->beginChangeGesture();
    repaint();
}

void Visualizer::mouseDrag (const MouseEvent& e)
{
    if (drag.voice < 0) return;
    const int v = drag.voice;
    const auto vv = proc.readVoice (v); const auto g = proc.readGlobal(); const auto off = proc.getHumanizeOffsets (v);
    if (drag.kind == Kind::Dot) applyDotDrag (e.position);
    else
    {
        const auto d = dotPos (proc.effectiveVoice (v));
        const float th = jlimit (-MathConstants<float>::halfPi, MathConstants<float>::halfPi, std::atan2 (d.y - e.position.y, jmax (2.f, e.position.x - d.x)));
        const float effD = th / MathConstants<float>::halfPi * 50.f;
        const float sS = vv.shiftEn ? g.shift * 0.01f : 1.f;
        if (sS > 0.01f) setBase (vd::id::voice (v, vd::id::detune), jlimit (-50.f, 50.f, (effD - (vv.randEn ? off.detuneC : 0.f)) / sS));
    }
    repaint();
}

void Visualizer::applyDotDrag (Point<float> pos)
{
    const int v = drag.voice; if (v < 0) return;
    const auto vv = proc.readVoice (v); const auto g = proc.readGlobal(); const auto off = proc.getHumanizeOffsets (v);
    const auto p = plot();
    const float effPan = jlimit (-1.f, 1.f, (p.getCentreY() - pos.y) / (p.getHeight() * 0.5f) - proc.getPanGapDelta (v));
    const float effT = timeOfFrac ((pos.x - p.getX()) / p.getWidth());
    const float sP = vv.spreadEn ? g.spread * 0.01f : 1.f, sT = vv.driftEn ? g.drift * 0.01f : 1.f;
    if (sP > 0.01f) setBase (vd::id::voice (v, vd::id::pan), jlimit (-1.f, 1.f, (effPan - (vv.randEn ? off.pan : 0.f)) / sP));
    if (sT > 0.01f)
    {
        const float baseT = (effT - proc.getGapDelta (v) - (vv.randEn ? off.delayMs : 0.f)) / sT;
        if (proc.delaySynced (v))      // synced: the dot snaps to the note values
            setBase (vd::id::voice (v, vd::id::delayNote), (float) vd::nearestDelayStep (jmax (0.f, baseT), proc.getHostBpm()));
        else setBase (vd::id::voice (v, vd::id::delay), jlimit (0.f, vd::kMaxDelayMs, baseT));
    }
}

void Visualizer::mouseUp (const MouseEvent& e)
{
    if (drag.voice >= 0)
    {
        if (drag.kind == Kind::Dot) { for (auto* n : { vd::id::pan, vd::id::delay, vd::id::delayNote }) proc.apvts.getParameter (vd::id::voice (drag.voice, n))->endChangeGesture(); }
        else proc.apvts.getParameter (vd::id::voice (drag.voice, vd::id::detune))->endChangeGesture();
    }
    drag = {}; hover = hitTest (e.position); repaint();
}

void Visualizer::mouseWheelMove (const MouseEvent& e, const MouseWheelDetails& w)
{
    const auto h = hitTest (e.position);
    if (h.kind != Kind::Dot) return;
    const auto pid = vd::id::voice (h.voice, vd::id::level);
    const float step = jlimit (-1.f, 1.f, w.deltaY * 10.f) * (e.mods.isShiftDown() ? 0.1f : 0.5f);
    float cur = proc.getReal (pid); if (cur <= -99.5f) cur = -60.f;
    proc.setReal (pid, cur + step);
    repaint();
}
}

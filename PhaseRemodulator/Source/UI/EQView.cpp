#include "EQView.h"

using namespace juce;

namespace vd::ui
{
static constexpr float kFMin = 20.f, kFMax = 20000.f, kGMax = 15.f, kRail = -13.0f;

EQView::EQView (PhaseRemodulatorProcessor& p) : proc (p)
{
    static const char* names[5] = { "HP", "2", "3", "4", "LP" };
    for (int b = 0; b < 5; ++b)
    {
        auto& u = ui[(size_t) b];
        u.btn = std::make_unique<FlatButton> (names[b]); u.btn->bind (p, pid (b, "on")); u.btn->setFontSize (15.f); u.btn->setLit (bandColour (b));
        addChildComponent (*u.btn);
        auto add = [&] (const char* what, const char* label, Knob::Mode m)
        {
            auto k = std::make_unique<Knob> (p, pid (b, what), label, m); k->setAccent (bandColour (b)); k->setLabelSize (12.5f); addChildComponent (*k); u.knobs.push_back (std::move (k));
        };
        if (b >= 1 && b <= 3) add ("g", "GAIN", Knob::Mode::Bipolar);
        add ("f", "FREQ", Knob::Mode::Unipolar);
        if (b >= 1 && b <= 3) add ("q", "Q", Knob::Mode::Unipolar);
    }
    refreshControls();
}
EQView::~EQView() = default;
void EQView::resized() { refreshControls(); }

void EQView::refreshControls()
{
    const auto ib = infoBox();
    for (int b = 0; b < 5; ++b)
    {
        auto& u = ui[(size_t) b]; const bool sel = b == selected;
        u.btn->setVisible (sel); u.btn->setBounds ((int) ib.getX() + 14, (int) ib.getY() + 24, 70, 30);
        for (size_t i = 0; i < u.knobs.size(); ++i) { u.knobs[i]->setVisible (sel); u.knobs[i]->setBounds ((int) ib.getX() + 106 + (int) i * 78, (int) ib.getY() + 6, 68, 66); }
    }
}

Colour EQView::bandColour (int b)
{
    static const Colour c[5] = { Colour (0xff2fd0cf), Colour (0xff2fd0cf), Colour (0xff2fd0cf), Colour (0xff2fd0cf), Colour (0xff2fd0cf) };
    return c[b];
}

Rectangle<float> EQView::plot() const { return getLocalBounds().toFloat().withHeight (kDiagH).withTrimmedLeft (40.f).withTrimmedRight (16.f).withTrimmedTop (14.f).withTrimmedBottom (24.f); }
float EQView::xOfFreq (float f) const { const auto p = plot(); return p.getX() + std::log (jlimit (kFMin, kFMax, f) / kFMin) / std::log (kFMax / kFMin) * p.getWidth(); }
float EQView::freqOfX (float x) const { const auto p = plot(); return kFMin * std::pow (kFMax / kFMin, jlimit (0.f, 1.f, (x - p.getX()) / p.getWidth())); }
float EQView::yOfGain (float g) const { const auto p = plot(); return jmap (jlimit (-kGMax, kGMax, g), kGMax, -kGMax, p.getY(), p.getBottom()); }
float EQView::gainOfY (float y) const { const auto p = plot(); return jmap (jlimit (p.getY(), p.getBottom(), y), p.getY(), p.getBottom(), kGMax, -kGMax); }

float EQView::handleGain (int b) const
{
    if (b == 0 || b == 4) return kRail;
    return proc.getReal (pid (b, "g"));
}
Point<float> EQView::handlePos (int b) const { return { xOfFreq (proc.getReal (pid (b, "f"))), yOfGain (handleGain (b)) }; }

int EQView::hitHandle (Point<float> pt) const
{
    int best = -1; float bd = 13.f;
    for (int b = 0; b < 5; ++b) { const float d = pt.getDistanceFrom (handlePos (b)); if (d <= bd) { bd = d; best = b; } }
    return best;
}

void EQView::paint (Graphics& g)
{
    const auto b = getLocalBounds().toFloat(); const auto p = plot();
    g.setGradientFill (ColourGradient (Colour (0xff101214), 0.f, b.getY(), Colour (0xff1b1e21), 0.f, kDiagH, false));
    g.fillPath (panelShape (b, 9.f));

    // grid
    g.setFont (font (10.f));
    for (float gdb = -15.f; gdb <= 15.f; gdb += 5.f)
    {
        const float y = yOfGain (gdb);
        g.setColour (Colours::white.withAlpha (gdb == 0.f ? 0.35f : 0.12f)); g.fillRect (p.getX(), y - 0.5f, p.getWidth(), 1.f);
        g.setColour (textDim); g.drawText (String ((int) gdb), Rectangle<float> (b.getX() + 2.f, y - 6.f, 34.f, 12.f).toNearestInt(), Justification::centredRight, false);
    }
    const float fl[] = { 20, 30, 40, 50, 60, 80, 100, 200, 300, 400, 500, 600, 800, 1000, 2000, 3000, 4000, 5000, 6000, 8000, 10000, 20000 };
    const char* lb[] = { "20", "", "40", "", "60", "", "100", "200", "", "400", "", "600", "", "1k", "2k", "", "4k", "5k", "6k", "", "10k", "20k" };
    for (int i = 0; i < 22; ++i)
    {
        const float x = xOfFreq (fl[i]);
        g.setColour (Colours::white.withAlpha (fl[i] == 100 || fl[i] == 1000 || fl[i] == 10000 ? 0.2f : 0.09f)); g.fillRect (x - 0.5f, p.getY(), 1.f, p.getHeight());
        g.setColour (textDim); g.drawText (lb[i], Rectangle<float> (x - 14.f, p.getBottom() + 4.f, 28.f, 12.f).toNearestInt(), Justification::centred, false);
    }

    const auto eq = proc.readEQ();
    const double sr = jmax (44100.0, proc.getSampleRate_());
    const int N = 360;
    auto freqAt = [&] (int i) { return kFMin * std::pow ((double) kFMax / kFMin, (double) i / N); };

    // per-band filled areas (between the band's own response and the 0 dB line)
    const float y0 = yOfGain (0.f);
    for (int band = 0; band < 5; ++band)
    {
        const bool on = band == 0 ? eq.hp.on : band == 4 ? eq.lp.on : eq.band[band - 1].on;
        if (! on) continue;
        Path fill; fill.startNewSubPath (p.getX(), y0);
        for (int i = 0; i <= N; ++i) fill.lineTo (p.getX() + p.getWidth() * (float) i / N, yOfGain ((float) bandResponseDb (eq, band, freqAt (i), sr)));
        fill.lineTo (p.getRight(), y0); fill.closeSubPath();
        g.setColour (bandColour (band).withAlpha (selected == band ? 0.42f : 0.27f)); g.fillPath (fill);
    }
    // total curve
    Path total;
    for (int i = 0; i <= N; ++i)
    {
        const float x = p.getX() + p.getWidth() * (float) i / N, y = yOfGain ((float) totalResponseDb (eq, freqAt (i), sr));
        if (i == 0) total.startNewSubPath (x, y); else total.lineTo (x, y);
    }
    g.setColour (Colour (0xff8ff7f4)); g.strokePath (total, PathStrokeType (2.2f, PathStrokeType::curved));

    // handles
    for (int band = 0; band < 5; ++band)
    {
        const bool on = band == 0 ? eq.hp.on : band == 4 ? eq.lp.on : eq.band[band - 1].on;
        const auto h = handlePos (band); const auto c = bandColour (band);
        const float r = (hoverBand == band || dragBand == band) ? 7.5f : 6.5f;
        if (on) { g.setColour (c); g.fillEllipse (h.x - r, h.y - r, 2 * r, 2 * r); }
        else { g.setColour (c.withAlpha (0.18f)); g.fillEllipse (h.x - r, h.y - r, 2 * r, 2 * r); g.setColour (c.withAlpha (0.7f)); g.drawEllipse (h.x - r, h.y - r, 2 * r, 2 * r, 1.4f); }
        if (selected == band) { g.setColour (Colours::white.withAlpha (0.9f)); g.drawEllipse (h.x - r - 3.f, h.y - r - 3.f, 2 * r + 6.f, 2 * r + 6.f, 1.6f); }
    }

    if (proc.getReal (vd::id::eqOn) < 0.5f)            // whole EQ bypassed: grey out the diagram
    {
        const auto dia = b.withHeight (kDiagH);
        g.setColour (Colour (0xff101214).withAlpha (0.62f)); g.fillRoundedRectangle (dia, 4.f);
        g.setColour (textDim); g.setFont (font (22.f, true)); g.drawText ("EQ OFF", dia.toNearestInt(), Justification::centred, false);
    }

    // info strip below the diagram: selected band, values (double-click to type, wheel to change), band on/off
    {
        const auto ib = infoBox();
        g.setColour (Colours::black.withAlpha (0.55f)); g.fillRoundedRectangle (ib, 4.f);
        g.setColour (bandColour (selected).withAlpha (0.9f)); g.drawRoundedRectangle (ib, 4.f, 1.2f);
        g.setColour (textDim); g.setFont (font (10.f));
        g.drawFittedText ("drag point | wheel on point: Q\ndouble-click point: on/off", Rectangle<int> ((int) ib.getRight() - 200, (int) ib.getY() + 6, 192, 28), Justification::topRight, 2, 1.f);
    }
    g.setColour (outline); g.strokePath (panelShape (b.reduced (1.2f), 9.f), PathStrokeType (2.f));
}

void EQView::setParamReal (const String& id, float real)
{
    auto* p = proc.apvts.getParameter (id); p->setValueNotifyingHost (p->convertTo0to1 (real));
}

void EQView::mouseMove (const MouseEvent& e)
{
    const int h = hitHandle (e.position);
    if (h != hoverBand) { hoverBand = h; repaint(); }
    setMouseCursor (h >= 0 ? MouseCursor::UpDownLeftRightResizeCursor : MouseCursor::NormalCursor);
}

void EQView::mouseDown (const MouseEvent& e)
{
    const int h = hitHandle (e.position);
    if (h < 0) return;
    setSelected (h); dragBand = h; downPos = e.position; qDragMoved = false;
    ctrlDown = e.mods.isCommandDown() || e.mods.isCtrlDown();
    qDrag = ctrlDown && h >= 1 && h <= 3; qStart = h >= 1 && h <= 3 ? proc.getReal (pid (h, "q")) : 1.f;
    proc.apvts.getParameter (pid (h, "f"))->beginChangeGesture();
    if (h >= 1 && h <= 3) { proc.apvts.getParameter (pid (h, "g"))->beginChangeGesture(); proc.apvts.getParameter (pid (h, "q"))->beginChangeGesture(); }
    repaint();
}

void EQView::mouseDrag (const MouseEvent& e)
{
    if (dragBand < 0) return;
    if (ctrlDown && ! qDragMoved && e.position.getDistanceFrom (downPos) < 3.f) return;   // maybe a ctrl+click (reset)
    if (ctrlDown) qDragMoved = true;
    if (qDrag) { setParamReal (pid (dragBand, "q"), jlimit (0.1f, 10.f, qStart * std::pow (2.f, (downPos.y - e.position.y) / 45.f))); repaint(); return; }
    if (ctrlDown) return;   // ctrl on a filter point: nothing to do
    setParamReal (pid (dragBand, "f"), freqOfX (e.position.x));
    if (dragBand >= 1 && dragBand <= 3) setParamReal (pid (dragBand, "g"), gainOfY (e.position.y));
    repaint();
}

void EQView::mouseUp (const MouseEvent&)
{
    if (dragBand < 0) return;
    const int b = dragBand; dragBand = -1;
    if (ctrlDown && ! qDragMoved)   // ctrl+click: reset the band to its defaults
    {
        const std::vector<const char*> what = (b == 0 || b == 4) ? std::vector<const char*> { "f" } : std::vector<const char*> { "f", "g", "q" };
        for (auto* w : what) { auto* p = proc.apvts.getParameter (pid (b, w)); p->setValueNotifyingHost (p->getDefaultValue()); }
    }
    proc.apvts.getParameter (pid (b, "f"))->endChangeGesture();
    if (b >= 1 && b <= 3) { proc.apvts.getParameter (pid (b, "g"))->endChangeGesture(); proc.apvts.getParameter (pid (b, "q"))->endChangeGesture(); }
    ctrlDown = qDrag = false; repaint();
}

void EQView::mouseWheelMove (const MouseEvent& e, const MouseWheelDetails& w)
{
    const float n = jlimit (-1.f, 1.f, w.deltaY * 10.f);
    const int h = hitHandle (e.position);
    if (h < 1 || h > 3) return;
    const float q = proc.getReal (pid (h, "q"));
    proc.setReal (pid (h, "q"), jlimit (0.1f, 10.f, q * std::exp (jlimit (-1.f, 1.f, w.deltaY * 6.f) * 0.18f)));
    setSelected (h);
}

void EQView::mouseDoubleClick (const MouseEvent& e)
{
    if (const int hb = hitHandle (e.position); hb >= 0)         // double-click on a band point switches that band on / off
    {
        const auto id = pid (hb, "on"); auto* p = proc.apvts.getParameter (id);
        setSelected (hb); p->beginChangeGesture(); p->setValueNotifyingHost (proc.getReal (id) > 0.5f ? 0.f : 1.f); p->endChangeGesture(); repaint();
    }
}
}

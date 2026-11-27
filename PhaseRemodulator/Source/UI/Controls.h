#pragma once
#include <functional>
#include <juce_audio_processors/juce_audio_processors.h>
#include "../PluginProcessor.h"
#include "Theme.h"

namespace vd::ui
{
// =============================================================================================================
// Slider bound to a parameter, with the behaviours the spec asks for on every control:
//   * Ctrl/Cmd+click      -> reset to default
//   * double-click        -> type in a value
//   * (optional) relative LINK across voices for the Level/Pan/Delay/Detune groups
class ParamSlider : public juce::Slider
{
public:
    ParamSlider (PhaseRemodulatorProcessor& p, const juce::String& paramId)
        : proc (p), param (p.apvts.getParameter (paramId))
    {
        jassert (param != nullptr);
        attachment = std::make_unique<juce::SliderParameterAttachment> (*param, *this);
        setTextBoxStyle (juce::Slider::NoTextBox, true, 0, 0);
        setPopupMenuEnabled (false);
        setDoubleClickReturnValue (false, 0.0);          // JUCE would reset on Alt+click: Alt is the link modifier here, Ctrl+click resets
        prevReal = (float) getValue();
    }
    ~ParamSlider() override { attachment.reset(); }

    void setLinkInfo (int voice, vd::Group g) { linkVoice = voice; linkGroup = g; prevReal = (float) getValue(); }
    std::function<void (bool)> onHover;
    void setSiblings (std::vector<ParamSlider*> s) { sibs = std::move (s); }         // Alt + move (or Alt + Ctrl + click) acts on all of these as well, relatively

    juce::String valueText() const
    {
        auto t = param->getCurrentValueAsText(), u = param->getLabel();
        return u.isNotEmpty() ? t + " " + u : t;
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (e.mods.isCommandDown() || e.mods.isCtrlDown())
        {
            const float def = param->convertFrom0to1 (param->getDefaultValue());
            applyUserChange (def);
            param->beginChangeGesture(); param->setValueNotifyingHost (param->getDefaultValue()); param->endChangeGesture();
            if (linkVoice >= 0 && e.mods.isAltDown()) proc.groupReset (linkGroup);        // Alt + Ctrl + click: the same reset on all active voices
            if (e.mods.isAltDown())
                for (auto* o : sibs) if (o != this)
                { o->param->beginChangeGesture(); o->param->setValueNotifyingHost (o->param->getDefaultValue()); o->param->endChangeGesture(); }
            return;
        }
        fineMode = false; fineAcc = 0.f; fineY = e.position.y;
        juce::Slider::mouseDown (e);
    }
    // Shift + drag / wheel = fine control: one smallest step of the parameter at a time
    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (e.mods.isShiftDown() && ! (e.mods.isCtrlDown() || e.mods.isCommandDown()))
        {
            if (! fineMode) { fineMode = true; fineAcc = 0.f; fineY = e.position.y; }
            fineAcc += fineY - e.position.y; fineY = e.position.y;
            const int n = (int) (fineAcc / 5.f);                                     // 5 px per step
            if (n != 0) { fineAcc -= (float) n * 5.f; nudge (n); }
            return;
        }
        if (fineMode) return;                                                         // after a fine move the rest of the drag stays fine (no jump)
        juce::Slider::mouseDrag (e);
    }
    void mouseDoubleClick (const juce::MouseEvent&) override { if (typedEntry) showEditor(); }
    void setTypedEntry (bool b) { typedEntry = b; }
    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
    {
        juce::ScopedValueSetter<bool> s (userAction, true);
        if (e.mods.isShiftDown())
        {
            const float d = std::abs (w.deltaY) > std::abs (w.deltaX) ? w.deltaY : w.deltaX;          // Windows may turn Shift+wheel into a horizontal wheel
            if (d != 0.f) { proc.history.userTouch (400); nudge (d > 0.f ? 1 : -1); }
            return;
        }
        juce::Slider::mouseWheelMove (e, w);
    }
    void mouseEnter (const juce::MouseEvent& e) override { juce::Slider::mouseEnter (e); hover = true; repaint(); if (onHover) onHover (true); }
    void mouseExit (const juce::MouseEvent& e) override { juce::Slider::mouseExit (e); hover = false; repaint(); if (onHover) onHover (false); }
    void valueChanged() override
    {
        if (userAction || isMouseButtonDown()) applyUserChange ((float) getValue());
        else prevReal = (float) getValue();
        repaint();
    }

    void showEditor()
    {
        if (editor != nullptr) return;
        editor = std::make_unique<juce::TextEditor>();
        editor->setFont (font (13.f));
        editor->setJustification (juce::Justification::centred);
        editor->setColour (juce::TextEditor::backgroundColourId, juce::Colour (0xff000000));
        editor->setColour (juce::TextEditor::textColourId, teal);
        editor->setColour (juce::TextEditor::outlineColourId, border);
        editor->setColour (juce::TextEditor::focusedOutlineColourId, teal);
        editor->setText (param->getCurrentValueAsText(), false);
        addAndMakeVisible (*editor);
        editor->setBounds (editorBounds());
        editor->selectAll(); editor->grabKeyboardFocus();
        editor->onReturnKey = [this] { commitEditor(); };
        editor->onEscapeKey = [this] { closeEditorAsync(); };
        editor->onFocusLost = [this] { closeEditorAsync(); };
    }

    void nudge (int steps)           // move by whole smallest steps of what the control displays (e.g. 1 % / 0.1 dB), never less than its interval
    {
        if (steps == 0) return;
        const int dir = steps > 0 ? 1 : -1;
        double real = getValue();
        for (int i = 0; i < std::abs (steps); ++i)
        {
            const float n0 = param->convertTo0to1 ((float) real);
            const auto t0 = param->getText (n0, 32);
            float hi = 1.0e-5f; bool found = false;
            while (hi <= 1.f) { const float n1 = n0 + (float) dir * hi; if (n1 < 0.f || n1 > 1.f) break; if (param->getText (n1, 32) != t0) { found = true; break; } hi *= 2.f; }
            double target = real;
            if (found)
            {
                float lo = hi * 0.5f;
                for (int k = 0; k < 18; ++k) { const float m = 0.5f * (lo + hi); if (param->getText (n0 + (float) dir * m, 32) != t0) hi = m; else lo = m; }
                target = param->convertFrom0to1 (n0 + (float) dir * hi);
            }
            else target = dir > 0 ? getMaximum() : getMinimum();
            const double iv = getInterval();
            if (iv > 0.0 && std::abs (target - real) < iv * 0.999) target = real + (double) dir * iv;
            real = juce::jlimit (getMinimum(), getMaximum(), target);
        }
        setValue (real, juce::sendNotificationSync);
    }

protected:
    bool fineMode = false; float fineAcc = 0.f, fineY = 0.f;
    virtual juce::Rectangle<int> editorBounds() const { return getLocalBounds().withSizeKeepingCentre (juce::jmin (64, getWidth()), 20); }

    void commitEditor()
    {
        if (editor == nullptr) return;
        const float norm = param->getValueForText (editor->getText());
        proc.history.userTouch (200);
        applyUserChange (param->convertFrom0to1 (norm));
        param->beginChangeGesture(); param->setValueNotifyingHost (norm); param->endChangeGesture();
        closeEditorAsync();
    }
    void closeEditorAsync()
    {
        juce::Component::SafePointer<ParamSlider> sp (this);
        juce::MessageManager::callAsync ([sp] { if (sp != nullptr) sp->editor.reset(); });
    }
    virtual void applyUserChange (float newReal)
    {
        const float delta = newReal - prevReal;
        const float dNorm = param->convertTo0to1 (newReal) - param->convertTo0to1 (prevReal);
        prevReal = newReal;
        if (! sibs.empty() && dNorm != 0.f && juce::ModifierKeys::currentModifiers.isAltDown())
            for (auto* o : sibs) if (o != this)
            {
                o->param->beginChangeGesture();
                o->param->setValueNotifyingHost (juce::jlimit (0.f, 1.f, o->param->getValue() + dNorm));
                o->param->endChangeGesture();
            }
        if (linkVoice >= 0 && delta != 0.f && juce::ModifierKeys::currentModifiers.isAltDown()) proc.applyLinked (linkVoice, linkGroup, delta, true);   // Alt + any voice control = linked move
    }

    PhaseRemodulatorProcessor& proc;
    juce::RangedAudioParameter* param;
    std::unique_ptr<juce::SliderParameterAttachment> attachment;
    std::unique_ptr<juce::TextEditor> editor;
    bool hover = false, userAction = false, typedEntry = true;
    int linkVoice = -1; vd::Group linkGroup = vd::Group::Level; float prevReal = 0.f;
    std::vector<ParamSlider*> sibs;
};

// =============================================================================================================
class Knob : public ParamSlider
{
public:
    enum class Mode { Unipolar, Bipolar };
    Knob (PhaseRemodulatorProcessor& p, const juce::String& paramId, const juce::String& labelText, Mode m = Mode::Unipolar)
        : ParamSlider (p, paramId), label (labelText), mode (m)
    {
        setSliderStyle (juce::Slider::RotaryVerticalDrag);
        setRotaryParameters (juce::MathConstants<float>::pi * 1.25f, juce::MathConstants<float>::pi * 2.75f, true);
        setMouseDragSensitivity (180);
    }
    void setDimmed (bool d) { if (d != dimmed) { dimmed = d; repaint(); } }
    void setAccent (juce::Colour c) { accentC = c; repaint(); }
    void setShowUnit (bool b) { showUnitLabel = b; repaint(); }
    void setLabel (const juce::String& t) { if (t != label) { label = t; repaint(); } }
    void setLabelSize (float pt) { labelPt = pt; repaint(); }                  // name above the disc (default 10.5 pt; the strip above the disc grows with it)
    void setCompact (bool c) { compact = c; repaint(); }                       // tiny knob: small label, the value replaces the label while hovered / dragged
    std::function<juce::String()> textFn;                                       // optional replacement for the value text
    juce::String valueString() const { return textFn ? textFn() : param->getCurrentValueAsText(); }

    // Ableton-like: black disc, cyan value arc, the value in the middle, the name always visible above
    void paint (juce::Graphics& g) override
    {
        auto b = getLocalBounds().toFloat();
        auto top = b.removeFromTop (juce::jmax (13.f, labelPt + 2.5f));
        const bool active = hover || isMouseButtonDown();
        g.setColour (dimmed ? accentC.withMultipliedBrightness (0.4f) : (active ? accentC.brighter (0.3f) : accentC.withMultipliedBrightness (0.85f)));
        g.setFont (font (compact ? 9.f : labelPt, true));
        g.drawText ((compact && active) ? valueString() : label, top.toNearestInt(), juce::Justification::centred, false);

        const float d = juce::jmin (b.getWidth(), b.getHeight()) - 2.f;
        auto kb = juce::Rectangle<float> (d, d).withCentre ({ b.getCentreX(), b.getY() + 1.f + d * 0.5f });      // disc sits right under its label
        const auto c = kb.getCentre(); const float R = d * 0.5f;
        const float a0 = getRotaryParameters().startAngleRadians, a1 = getRotaryParameters().endAngleRadians;
        const float prop = (float) valueToProportionOfLength (getValue());
        const float ang = a0 + prop * (a1 - a0);
        const auto accent = dimmed ? accentC.withMultipliedBrightness (0.3f) : (active ? accentC.brighter (0.25f) : accentC);

        g.setColour (juce::Colours::black); g.fillEllipse (kb);
        juce::Path trk; trk.addCentredArc (c.x, c.y, R - 2.5f, R - 2.5f, 0.f, a0, a1, true);
        g.setColour (track); g.strokePath (trk, juce::PathStrokeType (3.f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        juce::Path val;
        const float from = mode == Mode::Bipolar ? (a0 + 0.5f * (a1 - a0)) : a0;
        val.addCentredArc (c.x, c.y, R - 2.5f, R - 2.5f, 0.f, juce::jmin (from, ang), juce::jmax (from, ang), true);
        if (! dimmed)
        {   // soft glow under the value arc
            g.setColour (accent.withAlpha (0.14f)); g.strokePath (val, juce::PathStrokeType (8.f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            g.setColour (accent.withAlpha (0.22f)); g.strokePath (val, juce::PathStrokeType (5.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
        g.setColour (accent); g.strokePath (val, juce::PathStrokeType (3.f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

        if (compact) return;
        const auto unit = param->getLabel();
        const bool showUnit = showUnitLabel && unit.isNotEmpty() && d >= 44.f;
        const float fs = juce::jlimit (9.f, 12.5f, d * 0.25f);
        const float tw = d * 0.78f;
        g.setColour (dimmed ? text.withAlpha (0.55f) : (active ? juce::Colours::white : text));
        g.setFont (font (fs, true));
        g.drawFittedText (valueString(), juce::Rectangle<float> (tw, 15.f).withCentre ({ c.x, c.y - (showUnit ? 4.f : 0.f) }).toNearestInt(), juce::Justification::centred, 1, 0.7f);
        if (showUnit)
        {
            g.setColour (textDim); g.setFont (font (8.5f));
            g.drawText (unit, juce::Rectangle<float> (tw, 10.f).withCentre ({ c.x, c.y + 9.f }).toNearestInt(), juce::Justification::centred, false);
        }
    }

protected:
    juce::Rectangle<int> editorBounds() const override { return getLocalBounds().withSizeKeepingCentre (juce::jmin (62, getWidth()), 20).withY (0); }

private:
    juce::String label; Mode mode; bool dimmed = false, showUnitLabel = true, compact = false; float labelPt = 10.5f; juce::Colour accentC = teal;
};

// uneven back light on a meter: a few soft dark blotches (positions derived from `seed`)
inline void meterSpots (juce::Graphics& g, juce::Rectangle<float> r, unsigned seed)
{
    juce::Graphics::ScopedSaveState ss (g); g.reduceClipRegion (r.toNearestInt());
    const bool vert = r.getHeight() >= r.getWidth();
    const float len = vert ? r.getHeight() : r.getWidth(), sh = vert ? r.getWidth() : r.getHeight();
    const int n = juce::jlimit (1, 5, (int) (len / 75.f));
    juce::Random rnd ((juce::int64) seed * 7919 + 13);
    for (int i = 0; i < n; ++i)
    {
        const float along = (i + 0.15f + 0.7f * rnd.nextFloat()) / (float) n * len, across = (0.15f + 0.7f * rnd.nextFloat()) * sh;
        const juce::Point<float> c = vert ? juce::Point<float> (r.getX() + across, r.getY() + along) : juce::Point<float> (r.getX() + along, r.getY() + across);
        const float R = 7.f + 9.f * rnd.nextFloat() + sh * 0.25f, a = 0.2f + 0.2f * rnd.nextFloat();
        g.setGradientFill (juce::ColourGradient (juce::Colours::black.withAlpha (a), c.x, c.y, juce::Colours::black.withAlpha (0.f), c.x + R, c.y, true));
        g.fillEllipse (c.x - R, c.y - R, 2.f * R, 2.f * R);
    }
}

// soft console glow around a lit meter segment
inline void meterGlow (juce::Graphics& g, juce::Rectangle<float> r, juce::Colour c, bool dim = false)
{
    if (r.isEmpty()) return;
    const float k = dim ? 0.4f : 1.f;
    g.setColour (c.withAlpha (0.07f * k)); g.fillRoundedRectangle (r.expanded (3.5f), 3.f);
    g.setColour (c.withAlpha (0.10f * k)); g.fillRoundedRectangle (r.expanded (2.f), 2.f);
}

// Knob over a stepped parameter (note values).  `maxStep` limits the selectable steps (tempo dependent); `stepMs` makes a linked Delay
// group follow in milliseconds.
class StepKnob : public Knob
{
public:
    using Knob::Knob;
    std::function<int()> maxStep;
    std::function<float (int)> stepMs;
    void valueChanged() override
    {
        ParamSlider::valueChanged();
        if (maxStep && ! clamping && (int) std::lround (getValue()) > maxStep())
        { clamping = true; setValue ((double) maxStep(), juce::sendNotificationSync); clamping = false; }
    }
protected:
    void applyUserChange (float newReal) override
    {
        if (stepMs && linkVoice >= 0)
        {
            const float d = stepMs ((int) std::lround (newReal)) - stepMs ((int) std::lround (prevReal));
            prevReal = newReal;
            if (d != 0.f && juce::ModifierKeys::currentModifiers.isAltDown()) proc.applyLinked (linkVoice, linkGroup, d, true);
        }
        else ParamSlider::applyUserChange (newReal);
    }
private:
    bool clamping = false;
};

// =============================================================================================================
class LevelMeter : public juce::Component
{
public:
    LevelMeter (float minDbIn = -60.f, float maxDbIn = 18.f, bool showTicks = false) : minDb (minDbIn), maxDb (maxDbIn), ticks (showTicks) { setInterceptsMouseClicks (false, false); }

    void setPeak (float linear, float dt)
    {
        const float db = vd::gainToDb (linear);
        levelDb = juce::jmax (db, levelDb - 26.f * dt);
        if (db >= holdDb) { holdDb = db; holdTime = 1.6f; }
        else { holdTime -= dt; if (holdTime < 0.f) holdDb -= 20.f * dt; }
        repaint();
    }
    void setThreshold (float db) { thresholdDb = db; }
    void setDimmed (bool d) { dimmed = d; }
    void setSeed (unsigned s) { seed = s; }

    void paint (juce::Graphics& g) override
    {
        auto b = getLocalBounds().toFloat().reduced (3.f, 0.f);
        g.setColour (juce::Colour (0xff060708)); g.fillRoundedRectangle (b, 1.5f);
        auto bar = b.reduced (1.f);
        auto yOf = [&] (float db) { return juce::jmap (juce::jlimit (minDb, maxDb, db), minDb, maxDb, bar.getBottom(), bar.getY()); };
        const float yL = yOf (levelDb);
        {   // idle tint (back light off)
            const float da = dimmed ? 0.10f : 0.2f;
            auto dz = [&] (float lo, float hi, juce::Colour c) { const float y0 = yOf (hi), y1 = yOf (lo); if (y1 > y0) { g.setColour (c.withAlpha (da)); g.fillRect (bar.getX(), y0, bar.getWidth(), y1 - y0); } };
            dz (minDb, -18.f, meterGreen); dz (-18.f, 0.f, meterOrange); dz (0.f, maxDb, meterRed);
        }
        auto zone = [&] (float lo, float hi, juce::Colour c)
        {
            const float y0 = yOf (juce::jmin (hi, levelDb)), y1 = yOf (lo);
            if (levelDb > lo && y1 > y0)
            {
                meterGlow (g, { bar.getX(), y0, bar.getWidth(), y1 - y0 }, c, dimmed);
                g.setColour (dimmed ? c.withAlpha (0.45f) : c); g.fillRect (bar.getX(), y0, bar.getWidth(), y1 - y0);
            }
        };
        zone (minDb, -18.f, meterGreen); zone (-18.f, 0.f, meterOrange); zone (0.f, maxDb, meterRed);
        meterSpots (g, bar, seed);
        (void) yL;
        if (ticks)
        {
            g.setColour (juce::Colours::white.withAlpha (0.25f));
            for (float t : { 12.f, 6.f, 0.f, -6.f, -12.f, -24.f, -36.f, -48.f })
                if (t > minDb && t < maxDb) g.fillRect (bar.getX(), yOf (t), bar.getWidth(), 1.f);
        }
        if (holdDb > minDb) { g.setColour (holdDb > 0.f ? meterRed : juce::Colours::white.withAlpha (0.75f)); g.fillRect (bar.getX(), yOf (holdDb), bar.getWidth(), 1.5f); }
        if (thresholdDb > -900.f)
        {
            const float y = yOf (thresholdDb);
            g.setColour (juce::Colours::white); g.fillRect (b.getX() - 3.f, y - 0.5f, b.getWidth() + 6.f, 1.5f);
            juce::Path tri; tri.addTriangle (b.getX() - 6.f, y - 4.f, b.getX() - 6.f, y + 5.f, b.getX() - 1.f, y + 0.5f);
            g.setColour (teal); g.fillPath (tri);
        }
    }
private:
    float minDb, maxDb, levelDb = -100.f, holdDb = -100.f, holdTime = 0.f, thresholdDb = -1000.f; bool ticks, dimmed = false; unsigned seed = 1;
};

// uneven back light: a soft darker blotch inside a lit panel (position derived from `seed`, so every button looks a little different)
inline void drawBacklightSpots (juce::Graphics& g, juce::Rectangle<float> b, float radius, unsigned seed)
{
    juce::Path clip; clip.addRoundedRectangle (b, radius);
    juce::Graphics::ScopedSaveState ss (g); g.reduceClipRegion (clip);
    const float fx = 0.18f + 0.64f * (float) ((seed * 2654435761u) >> 24) / 255.f;
    const float fy = 0.25f + 0.5f * (float) ((seed * 40503u + 977u) % 255u) / 255.f;
    const juce::Point<float> c (b.getX() + fx * b.getWidth(), b.getY() + fy * b.getHeight());
    const float R = juce::jmax (b.getHeight() * 0.95f, b.getWidth() * 0.34f);
    g.setGradientFill (juce::ColourGradient (juce::Colours::black.withAlpha (0.34f), c.x, c.y, juce::Colours::black.withAlpha (0.f), c.x + R, c.y, true));
    g.fillRect (b);
    const float fx2 = 1.f - fx;     // a fainter second blotch on the other side
    g.setGradientFill (juce::ColourGradient (juce::Colours::black.withAlpha (0.16f), b.getX() + fx2 * b.getWidth(), b.getBottom() - 2.f, juce::Colours::black.withAlpha (0.f), b.getX() + fx2 * b.getWidth() + R * 0.7f, b.getBottom() - 2.f, true));
    g.fillRect (b);
}

// =============================================================================================================
class FaderMeter : public ParamSlider
{
public:
    FaderMeter (PhaseRemodulatorProcessor& p, const juce::String& paramId) : ParamSlider (p, paramId)
    {
        setSliderStyle (juce::Slider::LinearVertical);
        setSliderSnapsToMousePosition (false); setName (paramId);
    }
    void setPeak (float linear, float dt)
    {
        const float db = vd::gainToDb (linear);
        levelDb = juce::jmax (db, levelDb - 26.f * dt);
        if (db >= holdDb) { holdDb = db; holdTime = 1.6f; }
        else { holdTime -= dt; if (holdTime < 0.f) holdDb -= 20.f * dt; }
        repaint();
    }
    void setMuted (bool m) { muted = m; }

    // Ableton-style: scale on the left, thin level bar, the fader is just the triangle at the side
    void paint (juce::Graphics& g) override
    {
        auto b = getLocalBounds().toFloat();
        const float shiftX = 9.f;                                      // scale + bar + handle sit closer to the middle of the column (under the button)
        g.addTransform (juce::AffineTransform::translation (shiftX, 0.f));
        const float yTop = (float) getPositionOfValue (getMaximum()), yBot = (float) getPositionOfValue (getMinimum());
        auto yOf = [this] (float db) { return (float) getPositionOfValue ((double) juce::jlimit ((float) getMinimum(), (float) getMaximum(), db)); };
        const float barX = 13.f, barW = 11.f;
        const auto bar = juce::Rectangle<float> (barX, yTop, barW, yBot - yTop);
        g.setColour (juce::Colour (0xff060708)); g.fillRoundedRectangle (bar.expanded (1.f, 0.f), 1.5f);

        // level (zones coloured like the other meters)
        auto zone = [&] (float lo, float hi, juce::Colour c)
        {
            if (levelDb <= lo) return;
            const float y0 = yOf (juce::jmin (hi, levelDb)), y1 = yOf (lo);
            if (y1 > y0) { meterGlow (g, { barX, y0, barW, y1 - y0 }, c, muted); g.setColour (muted ? c.withAlpha (0.3f) : c); g.fillRect (barX, y0, barW, y1 - y0); }
        };
        {   // the whole bar is tinted (back light off), the level lights it up
            const float da = muted ? 0.10f : 0.2f;
            auto dz = [&] (float lo, float hi, juce::Colour c) { const float y0 = yOf (hi), y1 = yOf (lo); if (y1 > y0) { g.setColour (c.withAlpha (da)); g.fillRect (barX, y0, barW, y1 - y0); } };
            dz (-100.f, -18.f, meterGreen); dz (-18.f, 0.f, meterOrange); dz (0.f, 100.f, meterRed);
        }
        zone (-100.f, -18.f, meterGreen); zone (-18.f, 0.f, meterOrange); zone (0.f, 100.f, meterRed);
        meterSpots (g, bar, (unsigned) getName().hashCode() * 31u + 5u);
        if (holdDb > -90.f) { g.setColour (holdDb > 0.f ? meterRed : juce::Colours::white.withAlpha (0.75f)); g.fillRect (barX, yOf (holdDb), barW, 1.5f); }

        // scale
        g.setFont (font (8.5f));
        for (int db : { 12, 6, 0, -6, -12, -24, -36, -48, -60 })
        {
            if ((float) db > (float) getMaximum()) continue;
            const float y = yOf ((float) db);
            g.setColour (db == 0 ? teal : textDim.withAlpha (0.85f));
            g.fillRect (barX - 4.f, y - 0.5f, 3.f, 1.f);
            g.fillRect (barX + barW + 1.f, y - 0.5f, 2.f, 1.f);
            g.drawFittedText (juce::String (db), juce::Rectangle<float> (0.f, y - 5.f, barX - 4.f, 10.f).toNearestInt(), juce::Justification::centredRight, 1, 0.75f);
        }
        // the triangle handle (+ thin line across the bar)
        const float y = (float) getPositionOfValue (getValue());
        const float tipX = barX + barW + 3.f;
        g.setColour (juce::Colours::white.withAlpha (0.55f)); g.fillRect (barX, y - 0.5f, barW + 3.f, 1.f);
        juce::Path tri; tri.addTriangle (tipX, y, tipX + 10.f, y - 6.f, tipX + 10.f, y + 6.f);
        g.setColour (hover || isMouseButtonDown() ? teal : juce::Colour (0xffe3e6e8)); g.fillPath (tri);
        {   // value read-out right below the handle (next to the bar, moves with the handle)
            const double dv = getValue();
            const auto vt = (std::abs (dv) >= 10.0 && dv > getMinimum() + 0.05) ? juce::String (juce::roundToInt (dv)) : valueText().replace (" dB", "");   // two digits: no decimals, so it stays large enough
            const float tx = barX + barW + 2.f, ty = juce::jmin (y + 7.f, (float) getHeight() - 15.f);
            const auto rc = juce::Rectangle<float> (tx, ty, (float) getWidth() - tx - shiftX, 15.f).toNearestInt();
            g.setFont (font (12.f, true));
            g.setColour (juce::Colours::black.withAlpha (0.8f)); g.drawFittedText (vt, rc.translated (1, 1), juce::Justification::centred, 1, 0.9f);
            g.setColour (text); g.drawFittedText (vt, rc, juce::Justification::centred, 1, 0.9f);
        }
        (void) b;
    }
protected:
    juce::Rectangle<int> editorBounds() const override { return { 0, 0, getWidth(), 20 }; }
private:
    float levelDb = -100.f, holdDb = -100.f, holdTime = 0.f; bool muted = false;
};

// Track on/off label (DRY / WET / OUT): lit = signal passes, dark = muted.  Bound to a "mute" parameter, so it is inverted.
class MuteLabel : public juce::Component
{
public:
    MuteLabel (PhaseRemodulatorProcessor& p, const juce::String& muteId, const juce::String& t) : proc (p), param (p.apvts.getParameter (muteId)), name (t) { }
    bool isMuted() const { return param->getValue() > 0.5f; }
    void tick() { const bool m = isMuted(); if (m != shown) { shown = m; repaint(); } }
    void paint (juce::Graphics& g) override
    {
        const bool m = isMuted(); shown = m;
        auto r = getLocalBounds().toFloat().reduced (0.5f);
        const float rad = juce::jmin (r.getHeight() * 0.5f, 11.f);
        if (! m)
        {
            g.setGradientFill (juce::ColourGradient (lcOrange.brighter (hover ? 0.35f : 0.2f), 0.f, r.getY(), lcOrange.darker (0.14f), 0.f, r.getBottom(), false));
            g.fillRoundedRectangle (r, rad); drawBacklightSpots (g, r, rad, (unsigned) (name.hashCode() + 5)); g.setColour (juce::Colours::black.withAlpha (0.88f));
        }
        else
        {
            g.setColour (lcOrange.withMultipliedBrightness (0.16f)); g.fillRoundedRectangle (r, rad);
            g.setColour (lcOrange.withAlpha (0.28f)); g.drawRoundedRectangle (r, rad, 1.f);
            g.setColour (lcOrange.withMultipliedBrightness (0.62f));
        }
        g.setFont (font (12.f, true));
        g.drawText (name, getLocalBounds(), juce::Justification::centred, false);
    }
    void mouseDown (const juce::MouseEvent&) override
    {
        param->beginChangeGesture(); param->setValueNotifyingHost (isMuted() ? 0.f : 1.f); param->endChangeGesture(); repaint();
    }
    void mouseEnter (const juce::MouseEvent&) override { hover = true; repaint(); }
    void mouseExit (const juce::MouseEvent&) override { hover = false; repaint(); }
private:
    PhaseRemodulatorProcessor& proc; juce::RangedAudioParameter* param; juce::String name; bool hover = false, shown = false;
};

// =============================================================================================================
// Tiny tempo-sync switch with a quarter-note symbol (sits next to a Delay label)
class NoteToggle : public juce::Button
{
public:
    NoteToggle() : juce::Button ("sync") { setClickingTogglesState (true); }
    void bind (PhaseRemodulatorProcessor& p, const juce::String& paramId)
    { param = p.apvts.getParameter (paramId); attachment = std::make_unique<juce::ButtonParameterAttachment> (*param, *this); }
    void setAccent (juce::Colour c) { accent = c; repaint(); }
    void setDimmed (bool d) { if (d != dimmed) { dimmed = d; repaint(); } }
    void paintButton (juce::Graphics& g, bool over, bool) override
    {
        auto b = getLocalBounds().toFloat().reduced (0.5f);
        const bool on = getToggleState();
        const float a = dimmed ? 0.45f : 1.f;
        if (on)
        {
            g.setGradientFill (juce::ColourGradient (accent.brighter (over ? 0.35f : 0.2f).withMultipliedAlpha (a), 0.f, b.getY(), accent.darker (0.14f).withMultipliedAlpha (a), 0.f, b.getBottom(), false));
            g.fillRoundedRectangle (b, 4.f);
        }
        else
        {
            g.setColour (accent.withMultipliedBrightness (over ? 0.24f : 0.16f).withMultipliedAlpha (a)); g.fillRoundedRectangle (b, 4.f);
            g.setColour (accent.withAlpha (0.4f * a)); g.drawRoundedRectangle (b, 4.f, 1.f);
        }
        g.setColour (on ? juce::Colours::black.withAlpha (0.88f * a) : accent.withMultipliedBrightness (0.8f).withMultipliedAlpha (a));
        const auto c = b.getCentre();
        juce::Path head; head.addEllipse (-2.7f, -1.9f, 5.4f, 3.8f);
        g.fillPath (head, juce::AffineTransform::rotation (-0.35f).translated (c.x - 1.6f, c.y + 2.7f));      // note head
        g.fillRect (c.x + 0.7f, c.y - 4.6f, 1.2f, 7.4f);                                                      // stem
    }
private:
    juce::RangedAudioParameter* param = nullptr; std::unique_ptr<juce::ButtonParameterAttachment> attachment;
    juce::Colour accent = cTime; bool dimmed = false;
};

// =============================================================================================================
// Humanize WARP button: the height of the click decides how far the new random values move away from the current ones
// (1 .. 9 = small to large, TRANS = completely new).  The orange marker shows the last level (not draggable).
class WarpButton : public juce::Component, private juce::Timer
{
public:
    explicit WarpButton (PhaseRemodulatorProcessor& p) : proc (p), level (p.apvts.getParameter (vd::id::hmWarp)) {}
    void setAccent (juce::Colour c) { accent = c; repaint(); }
    void paint (juce::Graphics& g) override
    {   // a strongly back-lit scale: blue-violet at the bottom, more and more violet towards TRANS
        auto b = getLocalBounds().toFloat().reduced (0.5f);
        const float rad = 7.f;
        g.setColour (juce::Colours::black); g.fillRoundedRectangle (b, rad);
        const float pad = 4.f, sh = (b.getHeight() - 2.f * pad) / 10.f;
        auto slotY = [&] (int k) { return b.getBottom() - pad - (float) k * sh; };            // top edge of slot k (1..10)
        (void) 0;
        const auto lo = lcSky.withMultipliedBrightness (0.95f), hi = lcViolet;
        {
            juce::Graphics::ScopedSaveState ss (g); juce::Path clip; clip.addRoundedRectangle (b, rad); g.reduceClipRegion (clip);
            for (int k = 1; k <= 10; ++k)
            {
                const float t = (float) (k - 1) / 9.f; const auto col = lo.interpolatedWith (hi, t).withMultipliedBrightness (0.95f + 0.3f * t);
                auto r = juce::Rectangle<float> (b.getX() + 3.f, slotY (k) + 1.f, b.getWidth() - 6.f, sh - 1.f);
                g.setColour (col.withAlpha (0.10f)); g.fillRoundedRectangle (r.expanded (3.f), 3.f);
                g.setGradientFill (juce::ColourGradient (col.withAlpha (hoverSlot == k ? 1.f : 0.92f), r.getCentreX(), r.getY(), col.darker (0.35f).withAlpha (0.85f), r.getCentreX(), r.getBottom(), false));
                g.fillRect (r);
            }
            meterSpots (g, b, 9101u);
        }
        g.setFont (font (9.5f, true));
        for (int k = 1; k <= 10; ++k)
        {
            g.setColour (juce::Colours::black.withAlpha (0.78f));
            g.drawText (k == 10 ? juce::String ("TRANS") : juce::String (k), juce::Rectangle<float> (b.getX() + 6.f, slotY (k) + 1.f, 34.f, sh - 1.f).toNearestInt(), juce::Justification::centredLeft, false);
        }
        const float lvf = juce::jlimit (1.f, 10.f, proc.getReal (vd::id::hmWarp));                  // one decimal digit: the handle sits between the digits
        const float yc = b.getBottom() - pad - (lvf - 0.5f) * sh;
        if (flash > 0.f) { g.setColour (juce::Colours::white.withAlpha (0.3f * flash)); g.fillRect (b.getX() + 3.f, yc - 2.f, b.getWidth() - 6.f, 4.f); }
        juce::Path tri; tri.addTriangle (b.getRight() - 3.f, yc, b.getRight() - 14.f, yc - 6.5f, b.getRight() - 14.f, yc + 6.5f);
        g.setColour (meterOrange); g.fillPath (tri);
        g.setColour (juce::Colours::black.withAlpha (0.7f)); g.strokePath (tri, juce::PathStrokeType (1.f));
        g.setColour (juce::Colours::black); g.drawRoundedRectangle (b, rad, 1.f);
    }
    void mouseMove (const juce::MouseEvent& e) override { setHover ((int) std::lround (levelAt (e.position.y))); }
    void mouseDown (const juce::MouseEvent& e) override
    {
        const float lv = levelAt (e.position.y);
        proc.history.userTouch (200);
        proc.requestWarp (lv);
        flash = 1.f; startTimerHz (40); repaint();
    }
    void mouseExit (const juce::MouseEvent&) override { setHover (0); }
private:
    float levelAt (float y) const      // click height -> level 1.0 .. 9.9 in steps of 0.1; the top slot is TRANS (10)
    {
        const float pad = 4.f, sh = ((float) getHeight() - 2.f * pad) / 10.f;
        const float l = ((float) getHeight() - pad - y) / sh + 0.5f;
        if (l >= 9.5f) return 10.f;
        return juce::jlimit (1.f, 9.9f, std::round (l * 10.f) * 0.1f);
    }
    void setHover (int s) { if (s != hoverSlot) { hoverSlot = s; repaint(); } }
    void timerCallback() override { flash -= 0.12f; if (flash <= 0.f) { flash = 0.f; stopTimer(); } repaint(); }
    PhaseRemodulatorProcessor& proc; juce::RangedAudioParameter* level; juce::Colour accent = lcPeri; float flash = 0.f; int hoverSlot = 0;
};

// =============================================================================================================
// Humanize gate display: level bar with two handles - THRESHOLD (left, dB) and RELEASE (right, ms), both on the same vertical axis
class GateMeter : public juce::Component
{
public:
    explicit GateMeter (PhaseRemodulatorProcessor& p) : proc (p), thr (p.apvts.getParameter (vd::id::hmThr)), rel (p.apvts.getParameter (vd::id::hmTime)) {}

    void setPeak (float linear, float dt)
    {
        const float db = vd::gainToDb (linear);
        levelDb = juce::jmax (db, levelDb - 26.f * dt);
        repaint();
    }
    void setLed (bool l) { if (l != led) { led = l; repaint(); } }
    void setMode (int m) { if (m != mode) { mode = m; hotL = hotR = false; repaint(); } }

    void paint (juce::Graphics& g) override
    {
        const auto bar = barRect();
        {   // the GATE label lights up red while the gate has triggered
            g.setFont (font (14.f, true));
            if (led && mode == 0)
            {   // red glow around white letters
                for (auto [d, a] : { std::pair<float, float> { 3.f, 0.10f }, { 2.f, 0.16f }, { 1.f, 0.30f } })
                {
                    g.setColour (juce::Colour (0xffff3b30).withAlpha (a));
                    for (auto o : { juce::Point<float> (-d, 0.f), { d, 0.f }, { 0.f, -d }, { 0.f, d }, { -d, -d }, { d, d }, { -d, d }, { d, -d } })
                        g.drawText ("GATE", juce::Rectangle<float> (bar.getCentreX() - 28.f + o.x, o.y, 56.f, 19.f), juce::Justification::centred, false);
                }
            }
            g.setColour (juce::Colours::white);
            g.drawText (mode == 0 ? "GATE" : mode == 1 ? "WARP" : "LFO", juce::Rectangle<float> (bar.getCentreX() - 28.f, 0.f, 56.f, 19.f).toNearestInt(), juce::Justification::centred, false);
        }
        if (mode != 0) return;                                  // WARP / LFO: the area below the label belongs to other controls
        g.setColour (juce::Colour (0xff060708)); g.fillRoundedRectangle (bar.expanded (1.f), 1.5f);
        auto yDb = [&] (float db) { return juce::jmap (juce::jlimit (-60.f, 0.f, db), -60.f, 0.f, bar.getBottom(), bar.getY()); };
        auto zone = [&] (float lo, float hi, juce::Colour c)
        {
            if (levelDb <= lo) return;
            const float y0 = yDb (juce::jmin (hi, levelDb)), y1 = yDb (lo);
            if (y1 > y0) { meterGlow (g, { bar.getX(), y0, bar.getWidth(), y1 - y0 }, c); g.setColour (c); g.fillRect (bar.getX(), y0, bar.getWidth(), y1 - y0); }
        };
        {   // whole bar tinted (back light off)
            g.setColour (meterGreen.withAlpha (0.22f)); g.fillRect (bar.getX(), yDb (-18.f), bar.getWidth(), yDb (-60.f) - yDb (-18.f));
            g.setColour (meterOrange.withAlpha (0.22f)); g.fillRect (bar.getX(), yDb (0.f), bar.getWidth(), yDb (-18.f) - yDb (0.f));
        }
        zone (-100.f, -18.f, meterGreen); zone (-18.f, 0.f, meterOrange);
        meterSpots (g, bar, 77u);
        g.setColour (juce::Colours::white.withAlpha (0.22f));
        for (float t : { -6.f, -12.f, -24.f, -36.f, -48.f }) g.fillRect (bar.getX(), yDb (t), bar.getWidth(), 1.f);

        // threshold: line + triangle on the left
        const float yT = yDb (thrDb());
        g.setColour (juce::Colours::white); g.fillRect (bar.getX() - 3.f, yT - 0.5f, bar.getWidth() + 3.f, 1.5f);
        juce::Path t1; t1.addTriangle (bar.getX() - 3.f, yT, bar.getX() - 13.f, yT - 6.f, bar.getX() - 13.f, yT + 6.f);
        g.setColour (hotL ? teal : juce::Colour (0xffe3e6e8)); g.fillPath (t1);
        // release: triangle on the right (position = value on its own range)
        const float yR = relY();
        juce::Path t2; t2.addTriangle (bar.getRight() + 3.f, yR, bar.getRight() + 13.f, yR - 6.f, bar.getRight() + 13.f, yR + 6.f);
        g.setColour (hotR ? juce::Colour (0xff7fe8e6) : meterOrange); g.fillPath (t2);
        g.setColour (meterOrange.withAlpha (0.5f)); g.fillRect (bar.getRight() - 2.f, yR - 0.5f, 5.f, 1.f);

        // read-outs, centred under the meter
        g.setFont (font (10.5f, true));
        const int rx = juce::roundToInt (bar.getCentreX()) - 27;
        g.setColour (juce::Colours::white);
        g.drawFittedText (thr->getCurrentValueAsText() + " dB", juce::Rectangle<int> (rx, getHeight() - 31, 54, 14), juce::Justification::centred, 1, 0.75f);
        g.setColour (meterOrange);
        g.drawFittedText (rel->getCurrentValueAsText() + " ms", juce::Rectangle<int> (rx, getHeight() - 16, 54, 14), juce::Justification::centred, 1, 0.75f);
    }

    void mouseMove (const juce::MouseEvent& e) override { setMouseCursor (e.position.y < 24.f ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor); if (mode != 0) return; const int h = handleAt (e.position); const bool l = h == 1, r = h == 2; if (l != hotL || r != hotR) { hotL = l; hotR = r; repaint(); } }
    void mouseExit (const juce::MouseEvent&) override { hotL = hotR = false; repaint(); }
    void mouseDown (const juce::MouseEvent& e) override
    {
        if (e.position.y < 24.f)                                  // the label switches the Humanize mode: GATE -> WARP -> LFO
        {
            auto* m = proc.apvts.getParameter (vd::id::hmMode);
            m->beginChangeGesture(); m->setValueNotifyingHost (m->convertTo0to1 ((float) ((mode + 1) % 3))); m->endChangeGesture();
            return;
        }
        if (mode != 0) return;
        const int h = handleAt (e.position);                      // only the handles can be grabbed, clicking on the meter does nothing
        if (h == 0) return;
        auto* p = h == 1 ? thr : rel;
        if (e.mods.isCommandDown() || e.mods.isCtrlDown()) { p->beginChangeGesture(); p->setValueNotifyingHost (p->getDefaultValue()); p->endChangeGesture(); return; }
        active = p; grabDy = e.position.y - (h == 1 ? yOfThr() : relY());
        p->beginChangeGesture();
    }
    void mouseDrag (const juce::MouseEvent& e) override { if (active != nullptr) drag (e.position); }
    void mouseUp (const juce::MouseEvent&) override { if (active != nullptr) { active->endChangeGesture(); active = nullptr; } }
    void mouseDoubleClick (const juce::MouseEvent& e) override { if (mode == 0 && e.position.y >= 24.f) showEditor (isLeft (e.position)); }
    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w) override
    {
        if (mode != 0) return;
        auto* p = isLeft (e.position) ? thr : rel;
        const float step = juce::jlimit (-1.f, 1.f, w.deltaY * 10.f) * (e.mods.isShiftDown() ? 0.004f : 0.02f);
        p->beginChangeGesture(); p->setValueNotifyingHost (juce::jlimit (0.f, 1.f, p->getValue() + step)); p->endChangeGesture();
    }

private:
    juce::Colour dimText() const { return textDim; }
    juce::Rectangle<float> barRect() const { return { 23.f, 27.f, 14.f, (float) getHeight() - 27.f - 40.f }; }
    bool isLeft (juce::Point<float> p) const { return p.x < barRect().getCentreX(); }
    float yOfThr() const { const auto b = barRect(); return juce::jmap (juce::jlimit (-60.f, 0.f, thrDb()), -60.f, 0.f, b.getBottom(), b.getY()); }
    int handleAt (juce::Point<float> p) const      // 0 = none, 1 = threshold (left), 2 = release (right)
    {
        const bool left = isLeft (p);
        if (left && std::abs (p.y - yOfThr()) <= 9.f) return 1;
        if (! left && std::abs (p.y - relY()) <= 9.f) return 2;
        return 0;
    }
    float thrDb() const { return thr->convertFrom0to1 (thr->getValue()); }
    float relY() const { const auto b = barRect(); return juce::jmap (rel->getValue(), b.getBottom(), b.getY()); }
    void drag (juce::Point<float> pos)
    {
        const auto b = barRect();
        const float prop = juce::jlimit (0.f, 1.f, (b.getBottom() - (pos.y - grabDy)) / b.getHeight());
        if (active == thr) active->setValueNotifyingHost (thr->convertTo0to1 (juce::jmap (prop, -60.f, 0.f)));
        else active->setValueNotifyingHost (prop);
    }
    void showEditor (bool left)
    {
        if (editor != nullptr) return;
        auto* p = left ? thr : rel;
        editor = std::make_unique<juce::TextEditor>();
        editor->setFont (font (12.f));
        editor->setJustification (juce::Justification::centred);
        editor->setColour (juce::TextEditor::backgroundColourId, juce::Colours::black);
        editor->setColour (juce::TextEditor::textColourId, left ? juce::Colours::white : meterOrange);
        editor->setColour (juce::TextEditor::outlineColourId, border);
        editor->setColour (juce::TextEditor::focusedOutlineColourId, teal);
        editor->setText (p->getCurrentValueAsText(), false);
        addAndMakeVisible (*editor);
        editor->setBounds (0, getHeight() - (left ? 32 : 17), getWidth(), 16);
        editor->selectAll(); editor->grabKeyboardFocus();
        juce::Component::SafePointer<GateMeter> sp (this);
        editor->onReturnKey = [sp, p]
        {
            if (sp == nullptr || sp->editor == nullptr) return;
            const float n = p->getValueForText (sp->editor->getText());
            p->beginChangeGesture(); p->setValueNotifyingHost (n); p->endChangeGesture();
            sp->proc.history.userTouch (200);
            juce::MessageManager::callAsync ([sp] { if (sp != nullptr) sp->editor.reset(); });
        };
        editor->onEscapeKey = [sp] { juce::MessageManager::callAsync ([sp] { if (sp != nullptr) sp->editor.reset(); }); };
        editor->onFocusLost = editor->onEscapeKey;
    }
    PhaseRemodulatorProcessor& proc; juce::RangedAudioParameter *thr, *rel, *active = nullptr;
    float levelDb = -100.f, grabDy = 0.f; int mode = 0; bool led = false, hotL = false, hotR = false;
    std::unique_ptr<juce::TextEditor> editor;
};

// =============================================================================================================
class FlatButton : public juce::Button
{
public:
    explicit FlatButton (const juce::String& t) : juce::Button (t) { text = t; }

    // Console look: a lit button is a glowing gradient pill with black text; "off" means the back light is off
    // (dark body, dim coloured text).  Buttons that only trigger an action are always lit.
    void bind (PhaseRemodulatorProcessor& p, const juce::String& paramId)
    {
        param = p.apvts.getParameter (paramId);
        setClickingTogglesState (true); toggles = true;
        attachment = std::make_unique<juce::ButtonParameterAttachment> (*param, *this);
    }
    void setToggleLook (bool t) { toggles = t; }                 // for buttons whose state is set from code
    void setTwoState (bool t) { twoState = t; }                  // both states lit (on colour / off colour)
    // on = lit colour; off / onText / offText are kept for call compatibility (two-state buttons use `off` as their second colour)
    void setColours (juce::Colour on, juce::Colour off, juce::Colour = juce::Colours::black, juce::Colour = juce::Colours::white) { onC = on; offC = off; repaint(); }
    void setLit (juce::Colour c) { onC = c; offC = c; repaint(); }
    void setClassic (juce::Colour on, juce::Colour off, juce::Colour offText) { classic = true; onC = on; offC = off; offT = offText; rounding = 3.f; }   // flat grey button (header)
    void setFontSize (float s) { fontSize = s; }
    void setDimmed (bool d) { if (d != dimmed) { dimmed = d; repaint(); } }
    void setText (const juce::String& t) { text = t; repaint(); }
    void setRounding (float r) { rounding = r; }

    void paintButton (juce::Graphics& g, bool over, bool down) override
    {
        auto b = getLocalBounds().toFloat().reduced (0.5f);
        const bool on = getToggleState();
        if (classic)
        {
            auto cc = on ? onC : (over ? offC.brighter (0.15f) : offC);
            if (down) cc = cc.brighter (0.2f);
            if (dimmed) cc = cc.withMultipliedAlpha (0.55f);
            g.setColour (cc); g.fillRoundedRectangle (b, rounding);
            g.setColour (on ? onC.brighter (0.25f).withAlpha (0.8f) : juce::Colour (0xff3a4147).withAlpha (dimmed ? 0.5f : 1.f)); g.drawRoundedRectangle (b, rounding, 1.f);
            g.setColour ((on ? juce::Colours::black : offT).withMultipliedAlpha (dimmed ? 0.6f : 1.f));
            g.setFont (fontPlain (fontSize, true));
            g.drawFittedText (text, getLocalBounds().reduced (2, 1), juce::Justification::centred, 2, 0.8f);
            return;
        }
        const bool lit = ! dimmed && (twoState || ! toggles || on);
        const juce::Colour base = (twoState && toggles && ! on) ? offC : onC;
        const float r = rounding >= 0.f ? rounding : juce::jmin (b.getHeight() * 0.5f, 11.f);
        if (! toggles && ! twoState && ! down)
        {   // momentary action button: outline + coloured text, lights up while it is pressed
            if (over) { g.setColour (base.withAlpha (0.14f)); g.fillRoundedRectangle (b, r); }
            g.setColour (base.withAlpha (over ? 1.f : 0.9f)); g.drawRoundedRectangle (b.reduced (1.f), r, 2.f);
            g.setColour (base.brighter (over ? 0.25f : 0.f));
            g.setFont (font (fontSize, true));
            g.drawFittedText (text, getLocalBounds().reduced (3, 1), juce::Justification::centred, 2, 0.8f);
            return;
        }
        if (lit)
        {
            auto top = base.brighter (over ? 0.35f : 0.2f), bot = base.darker (0.14f);
            if (down) { top = top.brighter (0.2f); bot = bot.brighter (0.2f); }
            g.setGradientFill (juce::ColourGradient (top, 0.f, b.getY(), bot, 0.f, b.getBottom(), false));
            g.fillRoundedRectangle (b, r);
            drawBacklightSpots (g, b, r, (unsigned) (text.hashCode() + getX() * 31 + getY() * 17));
            g.setColour (juce::Colours::black.withAlpha (0.88f));
        }
        else
        {
            g.setColour (base.withMultipliedBrightness (over ? 0.24f : 0.16f).withMultipliedSaturation (0.9f)); g.fillRoundedRectangle (b, r);
            g.setColour (base.withAlpha (0.28f)); g.drawRoundedRectangle (b, r, 1.f);
            g.setColour (base.withMultipliedBrightness (dimmed ? 0.45f : 0.62f));
        }
        g.setFont (font (fontSize, true));
        g.drawFittedText (text, getLocalBounds().reduced (3, 1), juce::Justification::centred, 2, 0.8f);
    }
    void mouseDown (const juce::MouseEvent& e) override
    {
        if (param != nullptr && (e.mods.isCommandDown() || e.mods.isCtrlDown()))
        { param->beginChangeGesture(); param->setValueNotifyingHost (param->getDefaultValue()); param->endChangeGesture(); return; }
        juce::Button::mouseDown (e);
    }
private:
    juce::String text; float fontSize = 11.f, rounding = -1.f; bool dimmed = false, toggles = false, twoState = false, classic = false;
    juce::Colour onC = lcSky, offC = lcSky, offT = ui::text;
    juce::RangedAudioParameter* param = nullptr;
    std::unique_ptr<juce::ButtonParameterAttachment> attachment;
};

// =============================================================================================================
// Choice parameter as a stepped switch that shows the LFO waveform (click = next waveform) and the current LFO phase on it
class ShapeSelector : public juce::Component
{
public:
    ShapeSelector (PhaseRemodulatorProcessor& p, const juce::String& paramId) : param (p.apvts.getParameter (paramId))
    {
        attachment = std::make_unique<juce::ParameterAttachment> (*param, [this] (float v) { index = (int) std::lround (v); repaint(); });
        attachment->sendInitialUpdate();
    }
    void setPhase (float ph, bool running)
    {
        if (running != active || (running && std::abs (ph - phase) > 0.002f)) { active = running; phase = ph; repaint(); }
    }
    void setAccent (juce::Colour c) { accent = c; repaint(); }
    void paint (juce::Graphics& g) override
    {
        auto b = getLocalBounds().toFloat().reduced (0.5f);
        const float rad = 11.f;
        g.setGradientFill (juce::ColourGradient (accent.brighter (hover ? 0.35f : 0.2f), 0.f, b.getY(), accent.darker (0.14f), 0.f, b.getBottom(), false));
        g.fillRoundedRectangle (b, rad); drawBacklightSpots (g, b, rad, 4711u);
        drawShape (g, b.reduced (9.f, 5.f), index, juce::Colours::black.withAlpha (0.88f), active, phase);
    }
    static void drawShape (juce::Graphics& g, juce::Rectangle<float> r, int shape, juce::Colour c, bool showPhase, float phase)
    {
        auto pt = [&] (double ph, float v) { return juce::Point<float> (r.getX() + r.getWidth() * (float) ph, r.getCentreY() - v * r.getHeight() * 0.5f); };
        if (vd::lfoIsRandom (shape))
        {   // random waves: just a horizontal line (dashed = stepped, solid = smooth) with the phase riding on it
            g.setColour (c);
            if (shape == 4) { const int seg = 7; for (int k = 0; k < seg; ++k) { const double a = (k + 0.1) / seg, b = (k + 0.9) / seg; g.drawLine ({ pt (a, 0.f), pt (b, 0.f) }, 1.7f); } }
            else g.drawLine ({ pt (0.0, 0.f), pt (1.0, 0.f) }, 1.7f);
            if (showPhase)
            {
                const double ph = juce::jlimit (0.0, 0.9999, (double) phase);
                const int M = 7; const double dp = 0.014;
                for (int k = M; k >= 1; --k)
                {
                    const double p1 = ph - k * dp, p0 = ph - (k - 1) * dp; if (p1 < 0.0) continue;
                    const float f = 1.f - (float) k / (float) (M + 1);
                    g.setColour (juce::Colours::white.withAlpha (0.5f * f * f)); g.drawLine ({ pt (p1, 0.f), pt (p0, 0.f) }, 2.f + 1.8f * f);
                }
                const auto d = pt (ph, 0.f);
                g.setGradientFill (juce::ColourGradient (juce::Colours::white.withAlpha (0.55f), d.x, d.y, juce::Colours::white.withAlpha (0.f), d.x + 6.5f, d.y, true));
                g.fillEllipse (d.x - 6.5f, d.y - 6.5f, 13.f, 13.f);
                g.setColour (juce::Colours::white); g.fillEllipse (juce::Rectangle<float> (5.f, 5.f).withCentre (d));
            }
            return;
        }
        juce::Path p; const int N = 96; bool first = true; float prev = 0.f;
        for (int i = 0; i <= N; ++i)
        {
            const double ph = (double) i / N;
            const float v = vd::lfoShapeValue (shape, i == N ? 0.99999 : (i == 0 ? 1.0e-5 : ph));
            const auto q = pt (ph, v);
            if (first)
            {   // start at the end-of-cycle value: a jump at the cycle start (saw, square) is drawn as a vertical edge
                const float vEnd = vd::lfoShapeValue (shape, 0.99999);
                p.startNewSubPath (pt (0.0, vEnd)); if (std::abs (v - vEnd) > 1.2f) p.lineTo (q); else p.lineTo (q);
                first = false;
            }
            else if (std::abs (v - prev) > 1.2f) { p.lineTo (pt (ph, prev)); p.lineTo (q); }     // vertical edge (saw, square)
            else p.lineTo (q);
            prev = v;
        }
        g.setColour (c); g.strokePath (p, juce::PathStrokeType (1.7f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        if (showPhase)
        {   // small dot riding the line, with a minimal afterglow
            const double ph = juce::jlimit (0.0, 0.9999, (double) phase);
            const int M = 7; const double dp = 0.014;
            for (int k = M; k >= 1; --k)
            {
                const double p1 = ph - k * dp, p0 = ph - (k - 1) * dp;
                if (p1 < 0.0) continue;
                const float v1 = vd::lfoShapeValue (shape, p1), v0 = vd::lfoShapeValue (shape, p0);
                if (std::abs (v1 - v0) > 1.2f) continue;
                const float f = 1.f - (float) k / (float) (M + 1);
                g.setColour (juce::Colours::white.withAlpha (0.5f * f * f));
                g.drawLine ({ pt (p1, v1), pt (p0, v0) }, 2.f + 1.8f * f);
            }
            const auto d = pt (ph, vd::lfoShapeValue (shape, ph));
            g.setGradientFill (juce::ColourGradient (juce::Colours::white.withAlpha (0.55f), d.x, d.y, juce::Colours::white.withAlpha (0.f), d.x + 6.5f, d.y, true));
            g.fillEllipse (d.x - 6.5f, d.y - 6.5f, 13.f, 13.f);
            g.setColour (juce::Colours::white); g.fillEllipse (juce::Rectangle<float> (5.f, 5.f).withCentre (d));
        }
    }
    void mouseEnter (const juce::MouseEvent&) override { hover = true; repaint(); }
    void mouseExit (const juce::MouseEvent&) override { hover = false; repaint(); }
    void mouseDown (const juce::MouseEvent& e) override
    {
        if (e.mods.isCommandDown() || e.mods.isCtrlDown()) { attachment->setValueAsCompleteGesture (param->convertFrom0to1 (param->getDefaultValue())); return; }
        const int n = param->getNumSteps();
        attachment->setValueAsCompleteGesture ((float) ((index + (e.mods.isRightButtonDown() ? n - 1 : 1)) % n));
    }
private:
    juce::RangedAudioParameter* param; std::unique_ptr<juce::ParameterAttachment> attachment;
    int index = 0; float phase = 0.f; bool hover = false, active = false; juce::Colour accent = lcPink;
};

// =============================================================================================================
// Small sliding two-state switch with a caption on each side
class SlideSwitch : public juce::Component
{
public:
    SlideSwitch (const juce::String& l, const juce::String& r) : left (l), right (r) {}
    std::function<void (bool)> onChange;
    bool state() const { return right_; }
    void setState (bool r) { right_ = r; repaint(); }
    void paint (juce::Graphics& g) override
    {
        auto b = getLocalBounds().toFloat(); const float pw = 46.f;
        auto pill = juce::Rectangle<float> (pw, 22.f).withCentre (b.getCentre());
        g.setFont (font (12.f, true));
        g.setColour (! right_ ? teal : textDim); g.drawText (left, juce::Rectangle<float> (b.getX(), b.getY(), pill.getX() - b.getX() - 8.f, b.getHeight()).toNearestInt(), juce::Justification::centredRight, false);
        g.setColour (right_ ? teal : textDim); g.drawText (right, juce::Rectangle<float> (pill.getRight() + 8.f, b.getY(), b.getRight() - pill.getRight() - 8.f, b.getHeight()).toNearestInt(), juce::Justification::centredLeft, false);
        g.setColour (btnOff); g.fillRoundedRectangle (pill, 11.f);
        g.setColour (teal.withAlpha (0.7f)); g.drawRoundedRectangle (pill, 11.f, 1.2f);
        const float tx = right_ ? pill.getRight() - 11.f : pill.getX() + 11.f;
        g.setColour (teal); g.fillEllipse (juce::Rectangle<float> (16.f, 16.f).withCentre ({ tx, pill.getCentreY() }));
    }
    void mouseDown (const juce::MouseEvent&) override { right_ = ! right_; repaint(); if (onChange) onChange (right_); }
private:
    juce::String left, right; bool right_ = false;
};

// =============================================================================================================
// "Are you sure?" overlay used by the momentary group buttons (Reset / Random / Spread).
// Spread and Random open a dialog: (optional) Ramp up / Ramp down / Random, and the range as either
// LOW / HIGH values or CENTER value + SPREAD (+- around the center, set with a knob).
class ConfirmOverlay : public juce::Component
{
public:
    struct RangeSetup
    {
        juce::String title; juce::RangedAudioParameter* param = nullptr; float lo = 0.f, hi = 0.f;
        bool withModes = true, startCentre = false; vd::SpreadMode defMode = vd::SpreadMode::Random;
        float spreadMax = 50.f, displayScale = 1.f; juce::String unit;     // for the SPREAD knob (display scale: pan is shown in %)
    };

    ConfirmOverlay() : yes ("YES"), no ("NO"), mUp ("RAMP UP"), mDown ("RAMP DOWN"), mRand ("RANDOM"), sw ("LOW / HIGH", "CENTER / SPREAD")
    {
        yes.setLit (lcSky); yes.onClick = [this] { confirm(); };
        no.setLit (lcSalmon); no.onClick = [this] { hide(); };
        FlatButton* ms[3] = { &mUp, &mDown, &mRand };
        for (int i = 0; i < 3; ++i)
        {
            ms[i]->setFontSize (12.f); ms[i]->setLit (lcLav); ms[i]->setToggleLook (true);
            ms[i]->onClick = [this, i] { setMode ((vd::SpreadMode) i); };
            addChildComponent (*ms[i]);
        }
        for (auto* e : { &lowEd, &highEd })
        {
            e->setFont (font (14.f)); e->setJustification (juce::Justification::centred); e->setSelectAllWhenFocused (true);
            e->setColour (juce::TextEditor::backgroundColourId, juce::Colours::black); e->setColour (juce::TextEditor::textColourId, teal);
            e->setColour (juce::TextEditor::outlineColourId, border); e->setColour (juce::TextEditor::focusedOutlineColourId, teal);
            e->onReturnKey = [this] { confirm(); };
            addChildComponent (*e);
        }
        knob.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
        knob.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 84, 20);
        knob.setColour (juce::Slider::rotarySliderFillColourId, teal); knob.setColour (juce::Slider::rotarySliderOutlineColourId, track);
        knob.setColour (juce::Slider::thumbColourId, text); knob.setColour (juce::Slider::textBoxTextColourId, teal);
        knob.setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::black); knob.setColour (juce::Slider::textBoxOutlineColourId, border);
        knob.setMouseDragSensitivity (150);
        addChildComponent (knob); addChildComponent (sw);
        sw.onChange = [this] (bool) { switchPressed(); };
        addAndMakeVisible (yes); addAndMakeVisible (no); setVisible (false);
    }

    // a one-line text prompt (preset names)
    void askText (const juce::String& title, const juce::String& initial, std::function<void (const juce::String&)> onOk)
    {
        range = false; textMode = true; message = title; textAction = std::move (onOk); action = nullptr;
        showRangeControls (false); lowEd.setText (initial, false); lowEd.setVisible (true);
        resized(); setVisible (true); toFront (true); repaint(); lowEd.grabKeyboardFocus(); lowEd.selectAll();
    }
    void ask (const juce::String& msg, std::function<void()> onYes)
    {
        range = false; textMode = false; message = msg; action = std::move (onYes); showRangeControls (false); resized(); setVisible (true); toFront (true); repaint();
    }

    // lo / hi are real parameter values; the callback gets the final range (and mode) back
    void askRange (const RangeSetup& s, std::function<void (vd::SpreadMode, float, float)> onYes)
    {
        range = true; textMode = false; setup = s; message = s.title; rangeAction = std::move (onYes); action = nullptr;
        knob.setRange (0.0, (double) s.spreadMax, 0.0);
        knob.textFromValueFunction = [this] (double v) { return juce::String (juce::roundToInt (v * setup.displayScale * 10.0) / 10.0, 1) + " " + setup.unit; };
        knob.valueFromTextFunction = [this] (const juce::String& t) { return (double) t.retainCharacters ("0123456789.").getFloatValue() / setup.displayScale; };
        lowHigh = { s.lo, s.hi };
        sw.setState (s.startCentre); applyFields (s.startCentre);
        setMode (s.defMode); showRangeControls (true); resized(); setVisible (true); toFront (true); repaint();
        lowEd.grabKeyboardFocus();
    }
    void hide() { setVisible (false); }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (juce::Colours::black.withAlpha (0.55f));
        g.setColour (panelBg); g.fillRoundedRectangle (box().toFloat(), 6.f);
        g.setColour (border); g.drawRoundedRectangle (box().toFloat(), 6.f, 1.5f);
        g.setColour (text); g.setFont (font (15.f, true));
        g.drawFittedText (message, box().reduced (16, 14).withHeight (range ? 40 : 56), juce::Justification::centred, 3);
        if (range)
        {
            const bool c = sw.state();
            g.setColour (textDim); g.setFont (font (11.f, true));
            g.drawText (c ? "CENTER" : "LOW", lowEd.getBounds().withY (lowEd.getY() - 16).withHeight (14), juce::Justification::centred, false);
            g.drawText (c ? "SPREAD  (+/-)" : "HIGH", (c ? knob.getBounds() : highEd.getBounds()).withY (lowEd.getY() - 16).withHeight (14), juce::Justification::centred, false);
            g.drawText ("typed values, e.g. -12, 30L, L, R, 45, -3.5", box().withY (box().getBottom() - 70).withHeight (14), juce::Justification::centred, false);
        }
    }
    void resized() override
    {
        auto b = box();
        yes.setBounds (b.getX() + 50, b.getBottom() - 46, 110, 30);
        no.setBounds (b.getRight() - 160, b.getBottom() - 46, 110, 30);
        if (textMode) lowEd.setBounds (b.getX() + 50, b.getY() + 64, b.getWidth() - 100, 30);
        if (range)
        {
            int y = b.getY() + 62;
            if (setup.withModes)
            {
                const int bw = 112, gap = 10, x0 = b.getCentreX() - (3 * bw + 2 * gap) / 2;
                mUp.setBounds (x0, y, bw, 30); mDown.setBounds (x0 + bw + gap, y, bw, 30); mRand.setBounds (x0 + 2 * (bw + gap), y, bw, 30);
                y += 42;
            }
            sw.setBounds (b.getCentreX() - 160, y, 320, 26); y += 52;
            lowEd.setBounds (b.getCentreX() - 130, y + 12, 110, 28); highEd.setBounds (b.getCentreX() + 20, y + 12, 110, 28);
            knob.setBounds (b.getCentreX() + 30, y + 10, 90, 76);
        }
    }
    void mouseDown (const juce::MouseEvent& e) override { if (! box().contains (e.getPosition())) hide(); }
    bool keyPressed (const juce::KeyPress& k) override { if (k == juce::KeyPress::escapeKey) { hide(); return true; } return false; }

private:
    juce::Rectangle<int> box() const { return getLocalBounds().withSizeKeepingCentre (range ? 460 : 400, range ? (setup.withModes ? 330 : 288) : textMode ? 170 : 150); }
    void showRangeControls (bool v)
    {
        for (Component* c : std::initializer_list<Component*> { &mUp, &mDown, &mRand }) c->setVisible (v && setup.withModes);
        sw.setVisible (v); lowEd.setVisible (v); highEd.setVisible (v && ! sw.state()); knob.setVisible (v && sw.state());
    }
    void setMode (vd::SpreadMode m)
    {
        mode = m; mUp.setToggleState (m == vd::SpreadMode::RampUp, juce::dontSendNotification);
        mDown.setToggleState (m == vd::SpreadMode::RampDown, juce::dontSendNotification); mRand.setToggleState (m == vd::SpreadMode::Random, juce::dontSendNotification);
    }
    float parseValue (const juce::String& t) const { return setup.param->convertFrom0to1 (juce::jlimit (0.f, 1.f, setup.param->getValueForText (t))); }
    juce::String valueText (float real) const { return setup.param->getText (setup.param->convertTo0to1 (real), 0); }
    std::pair<float, float> currentRange() const
    {
        return sw.state() ? currentRangeFromCentre() : currentRangeFromLowHigh();
    }
    std::pair<float, float> currentRangeFromCentre() const { const float c = parseValue (lowEd.getText()), sp = (float) knob.getValue(); return { c - sp, c + sp }; }
    // fill the fields for LOW/HIGH (false) or CENTER/SPREAD (true) from the current values
    void applyFields (bool centre)
    {
        if (centre)
        {
            const float c = 0.5f * (lowHigh.first + lowHigh.second);
            lowEd.setText (valueText (c), false);
            knob.setValue (juce::jlimit (0.0, (double) setup.spreadMax, (double) (0.5f * (lowHigh.second - lowHigh.first))), juce::dontSendNotification);
        }
        else { lowEd.setText (valueText (lowHigh.first), false); highEd.setText (valueText (lowHigh.second), false); }
    }
    void switchPressed()
    {
        const bool toCentre = sw.state();
        const auto r = toCentre ? currentRangeFromLowHigh() : currentRangeFromCentre();      // convert what is typed so far
        lowHigh = r; applyFields (toCentre);
        highEd.setVisible (! toCentre); knob.setVisible (toCentre); repaint();
    }
    std::pair<float, float> currentRangeFromLowHigh() const { return { parseValue (lowEd.getText()), parseValue (highEd.getText()) }; }
    void confirm()
    {
        if (range && setup.param != nullptr)
        {
            auto f = rangeAction; const auto m = mode; auto r = currentRange();
            hide(); if (f) f (m, r.first, r.second);
        }
        else if (textMode) { auto f = textAction; const auto t = lowEd.getText(); hide(); if (f) f (t); }
        else { auto f = action; hide(); if (f) f(); }
    }
    juce::String message; std::function<void()> action; std::function<void (vd::SpreadMode, float, float)> rangeAction;
    FlatButton yes, no, mUp, mDown, mRand; SlideSwitch sw; juce::TextEditor lowEd, highEd; juce::Slider knob;
    bool range = false, textMode = false; std::function<void (const juce::String&)> textAction; RangeSetup setup; std::pair<float, float> lowHigh { 0.f, 0.f };
    vd::SpreadMode mode = vd::SpreadMode::RampUp;
};
} // namespace vd::ui

#pragma once
#include "Controls.h"
#include "../FxSlot.h"

namespace vd::ui
{
inline juce::Colour fxCategoryColour (int cat)
{
    static const juce::Colour c[vd::fx::kNumCategories] = { cLevel, cPan, cDetune, lcPink, lcOrange, teal, cTime, lcViolet };   // Dynamics, EQ, Saturation, Modulation, Lo-Fi, Stereo, Delay, Reverb
    return c[juce::jlimit (0, vd::fx::kNumCategories - 1, cat)];
}

// one effect slot: effect menu, INSERT / SEND, the effect's own knobs (names and values come from the effect) and DRY/WET (INSERT) or LEVEL (SEND)
class FxSlotView : public juce::Component
{
public:
    FxSlotView (PhaseRemodulatorProcessor& p, int s)
        : proc (p), slot (s), bypassBtn ("BYPASS"), mix (p, vd::id::fx (s, "mix"), "DRY/WET"), level (p, vd::id::fx (s, "level"), "LEVEL")
    {
        bypassBtn.bind (p, vd::id::fx (s, "bypass")); bypassBtn.setFontSize (13.f); bypassBtn.setLit (lcSalmon); addAndMakeVisible (bypassBtn);
        mix.setAccent (teal); mix.setShowUnit (false); mix.setLabelSize (kLabelPt); addAndMakeVisible (mix);
        level.setAccent (teal); level.setShowUnit (false); level.setLabelSize (kLabelPt); addAndMakeVisible (level);
        setMouseCursor (juce::MouseCursor::DraggingHandCursor);
        for (int k = 0; k < vd::fx::kMaxParams; ++k)
        {
            knobs[(size_t) k] = std::make_unique<Knob> (p, vd::id::fx (s, "p" + juce::String (k)), "");
            auto& kn = *knobs[(size_t) k];
            kn.setShowUnit (false); kn.setTypedEntry (false); kn.setLabelSize (kLabelPt);
            kn.textFn = [this, k] { return shortNumber (proc.fxSlot (slot).paramText (k)); };
            addChildComponent (kn);
        }
        refresh (true);
    }
    void resized() override
    {
        const int w = getWidth();
        selectRect = juce::Rectangle<int> (8, 8, w - 16, 34);
        const int knobW = 72, bypW = 72, gap = 6, x0 = (w - (2 * knobW + bypW + 2 * gap)) / 2, my = getHeight() - kKnobH - 12;
        mix.setBounds (x0, my, knobW, kKnobH);                                                          // DRY/WET - BYPASS - LEVEL
        bypassBtn.setBounds (x0 + knobW + gap, my + (kKnobH - 30) / 2 + 7, bypW, 30);                   // centred on the knob disc
        level.setBounds (x0 + knobW + gap + bypW + gap, my, knobW, kKnobH);
        layoutKnobs();
    }
    void paint (juce::Graphics& g) override
    {
        const auto r = getLocalBounds().toFloat();
        g.setColour (juce::Colours::black); g.fillRoundedRectangle (r, 9.f);
        g.setColour (outline); g.drawRoundedRectangle (r.reduced (1.2f), 9.f, 2.f);
        const auto& d = proc.fxSlot (slot).info();
        const bool off = d.type <= 0;
        const auto col = off ? textDim : fxCategoryColour (vd::fx::registry()[(size_t) (d.type - 1)].category);
        auto sr = selectRect.toFloat();
        g.setColour (juce::Colour (0xff0b0e10)); g.fillRoundedRectangle (sr, 6.f);
        g.setColour (hoverSel ? col.brighter (0.3f) : col.withAlpha (0.8f)); g.drawRoundedRectangle (sr.reduced (0.5f), 6.f, 1.4f);
        g.setColour (off ? textDim : juce::Colours::white); g.setFont (fontPlain (14.f, true));
        g.drawText (off ? "FX " + juce::String (slot + 1) + "  -  select effect" : juce::String (vd::fx::registry()[(size_t) (d.type - 1)].label), selectRect.reduced (12, 0).withTrimmedRight (60), juce::Justification::centredLeft, true);
        if (! off) { g.setColour (col); g.setFont (font (10.f, true)); g.drawText (juce::String (vd::fx::categoryName (vd::fx::registry()[(size_t) (d.type - 1)].category)).toUpperCase(), selectRect.reduced (24, 0), juce::Justification::centredRight, false); }
        juce::Path chev; const float cx = sr.getRight() - 12.f, cy = sr.getCentreY(); chev.startNewSubPath (cx - 4.f, cy - 2.f); chev.lineTo (cx, cy + 2.f); chev.lineTo (cx + 4.f, cy - 2.f);
        g.setColour (juce::Colours::white); g.strokePath (chev, juce::PathStrokeType (1.5f));
        if (d.latency > 0) { g.setColour (textDim); g.setFont (font (10.f)); g.drawText ("latency " + juce::String (d.latency) + " smp", bypassBtn.getBounds().withY (bypassBtn.getBottom() + 3).withHeight (13), juce::Justification::centred, false); }
        if (off) { g.setColour (textDim); g.setFont (font (12.f)); g.drawText ("click the box above to pick an effect", getLocalBounds().withTrimmedTop (60).withTrimmedBottom (100), juce::Justification::centred, false); }
        else if (d.nParams - (d.hidden >= 0 ? 1 : 0) <= 0) { g.setColour (textDim); g.setFont (font (12.f)); g.drawText ("this effect has no controls", getLocalBounds().withTrimmedTop (60).withTrimmedBottom (100), juce::Justification::centred, false); }
    }
    void mouseMove (const juce::MouseEvent& e) override { const bool h = selectRect.contains (e.getPosition()); if (h != hoverSel) { hoverSel = h; repaint(); } }
    void mouseExit (const juce::MouseEvent&) override { if (hoverSel) { hoverSel = false; repaint(); } }
    // drag a slot by its free space (not the selector, not the knobs) to move it to another position
    std::function<void (int slot, int dx, bool finished)> onDrag;
    void mouseDown (const juce::MouseEvent& e) override
    {
        if (selectRect.contains (e.getPosition())) { showMenu(); return; }
        dragging = false; dragStartX = e.getScreenX();
    }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (selectRect.contains (e.getMouseDownPosition())) return;
        const int dx = e.getScreenX() - dragStartX;
        if (! dragging && std::abs (dx) < 6) return;                                   // a click is not a drag
        dragging = true; if (onDrag) onDrag (slot, dx, false);
    }
    void mouseUp (const juce::MouseEvent& e) override
    {
        if (! dragging) return;
        dragging = false; if (onDrag) onDrag (slot, e.getScreenX() - dragStartX, true);
    }
    bool isFreeSpot (juce::Point<int> pt) const { return ! selectRect.contains (pt); }          // for the double-click view switch

    void tick() { refresh (false); }

    // "0.5000" -> "0.50", "-12.3456 dB" -> "-12.35 dB": the effects print four digits, the knob has room for fewer
    static juce::String shortNumber (const juce::String& t)
    {
        const auto first = t.upToFirstOccurrenceOf (" ", false, false); const auto rest = t.fromFirstOccurrenceOf (" ", false, false);
        if (first.containsOnly ("-+.0123456789") && first.containsChar ('.') && first.fromFirstOccurrenceOf (".", false, false).length() > 2)
            return (juce::String (first.getDoubleValue(), std::abs (first.getDoubleValue()) >= 100.0 ? 0 : 2) + (rest.isEmpty() ? "" : " " + rest)).trim();
        return t;
    }

private:
    void showMenu()
    {
        const auto& reg = vd::fx::registry(); const int cur = proc.fxSlot (slot).info().type;
        juce::PopupMenu m; m.addItem (1000, "Off", true, cur == 0); m.addSeparator();
        for (int c = 0; c < vd::fx::kNumCategories; ++c)
        {
            juce::PopupMenu sub;
            for (size_t i = 0; i < reg.size(); ++i) if (reg[i].category == c) sub.addItem ((int) i + 1, reg[i].label, true, cur == (int) i + 1);
            m.addSubMenu (vd::fx::categoryName (c), sub, true, nullptr, c == (cur > 0 ? reg[(size_t) cur - 1].category : -1));
        }
        juce::Component::SafePointer<FxSlotView> sp (this);
        m.showMenuAsync (juce::PopupMenu::Options().withTargetScreenArea (localAreaToGlobal (selectRect)).withMinimumWidth (selectRect.getWidth()), [sp] (int r)
        {
            if (sp == nullptr || r == 0) return;
            sp->proc.history.userTouch (200);
            sp->proc.selectFx (sp->slot, r == 1000 ? 0 : r);
            sp->refresh (true);
        });
    }
    void layoutKnobs()
    {
        const auto& d = proc.fxSlot (slot).info();
        std::vector<int> vis; for (int k = 0; k < d.nParams; ++k) if (k != d.hidden) vis.push_back (k);
        for (auto& k : knobs) k->setVisible (false);
        const int cols = 3, cw = (getWidth() - 16) / cols, rh = kKnobH + 2, n = (int) vis.size();
        const int top = 50;                                                      // knobs always fill from the top row
        for (int i = 0; i < n; ++i)
        {
            const int r = i / cols, inRow = juce::jmin (cols, n - r * cols), c = i % cols;
            const int x0 = 8 + (cols - inRow) * cw / 2;
            auto& kn = *knobs[(size_t) vis[(size_t) i]];
            kn.setBounds (x0 + c * cw + 2, top + r * rh, cw - 4, kKnobH); kn.setVisible (true);
        }
    }
    void refresh (bool force)
    {
        auto& s = proc.fxSlot (slot); const auto& d = s.info();
        const bool byp = proc.getReal (vd::id::fx (slot, "bypass")) > 0.5f;
        if (force || byp != lastByp)
        {   // a bypassed slot greys out its knobs
            lastByp = byp;
            for (auto& k : knobs) k->setDimmed (byp);
            mix.setDimmed (byp); level.setDimmed (byp);
        }
        if (force || d.type != lastType)
        {
            const bool relayout = force || d.type != lastType;
            lastType = d.type;
            const bool off = d.type <= 0;
            const auto col = off ? textDim : fxCategoryColour (vd::fx::registry()[(size_t) (d.type - 1)].category);
            for (int k = 0; k < vd::fx::kMaxParams; ++k)
            {
                knobs[(size_t) k]->setLabel (k < d.nParams ? d.names[(size_t) k].toUpperCase().substring (0, 11) : juce::String());
                knobs[(size_t) k]->setAccent (col);
            }
            mix.setVisible (! off); level.setVisible (! off); bypassBtn.setVisible (! off);
            if (relayout) layoutKnobs();
            repaint();
        }
    }

    PhaseRemodulatorProcessor& proc; int slot;
    static constexpr float kLabelPt = 12.5f;       // knob names as large as the button texts
    static constexpr int kKnobH = 66;               // label strip + a disc as big as the voice knobs (49 px)
    FlatButton bypassBtn; Knob mix, level; std::array<std::unique_ptr<Knob>, vd::fx::kMaxParams> knobs;
    juce::Rectangle<int> selectRect; bool hoverSel = false; int lastType = -2; bool lastByp = false, dragging = false; int dragStartX = 0;
};
}

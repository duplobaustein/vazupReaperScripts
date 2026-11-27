#pragma once
#include "Controls.h"

namespace vd::ui
{
// 5-band EQ drawn as a response diagram. Bands: 0 = high-pass, 1..3 = parametric, 4 = low-pass.
//  * drag a point: frequency (+ gain for parametric bands)
//  * mouse wheel on a point, or Ctrl+drag up/down: Q        * Ctrl+click on a point: reset the band
//  * the box in the top-left corner shows the selected band: values (double-click to type) and an ON/OFF switch
class EQView : public juce::Component
{
public:
    explicit EQView (PhaseRemodulatorProcessor& p);
    ~EQView() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    void refreshControls();
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override { hoverBand = -1; repaint(); }
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    void selectBand (int b) { setSelected (b); }

private:
    void setSelected (int b) { selected = b; refreshControls(); repaint(); }
    static const char* bandId (int b) { static const char* ids[5] = { "hp", "b1", "b2", "b3", "lp" }; return ids[b]; }
    static juce::String bandName (int b) { return b == 0 ? "High-pass" : b == 4 ? "Low-pass" : "Band " + juce::String (b + 1); }
    static juce::Colour bandColour (int b);
    juce::String pid (int b, const char* what) const { return vd::id::eq (bandId (b), what); }

    juce::Rectangle<float> plot() const;
    float xOfFreq (float f) const; float freqOfX (float x) const; float yOfGain (float g) const; float gainOfY (float y) const;
    float handleGain (int b) const;                                   // y position value of a band's handle
    juce::Point<float> handlePos (int b) const;
    int hitHandle (juce::Point<float>) const;
public:
    static constexpr float kDiagH = 338.f;                                      // height of the response diagram; the strip below holds the band info
private:
    juce::Rectangle<float> infoBox() const { return { 2.f, kDiagH + 4.f, (float) getWidth() - 4.f, (float) getHeight() - kDiagH - 6.f }; }
    struct BandUI { std::unique_ptr<FlatButton> btn; std::vector<std::unique_ptr<Knob>> knobs; };   // band button (HP / 2 / 3 / 4 / LP) + gain / freq / Q knobs
    std::array<BandUI, 5> ui;
    void setParamReal (const juce::String& id, float real);

    PhaseRemodulatorProcessor& proc;
    int selected = 3, hoverBand = -1, dragBand = -1;
    bool qDrag = false, qDragMoved = false, ctrlDown = false; float qStart = 1.f; juce::Point<float> downPos;
    juce::Rectangle<float> cachedPlot;
};
}

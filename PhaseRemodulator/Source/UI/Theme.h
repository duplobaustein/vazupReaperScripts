#pragma once
#include <BinaryData.h>
#include <juce_gui_basics/juce_gui_basics.h>

namespace vd::ui
{
using juce::Colour;

inline const Colour bg        { 0xff000000 };
inline const Colour panelBg   { 0xff15181b };
inline const Colour border    { 0xff1d8fa6 };   // teal outlines like in the sketch
inline const Colour outline   { 0xff25c4dd };   // distinct cyan frame of the big display panels
inline const Colour borderDim { 0xff14505c };
inline const Colour teal      { 0xff2fd0cf };
inline const Colour tealDark  { 0xff0d5a66 };
inline const Colour text      { 0xffd6dadd };
inline const Colour textDim   { 0xff8b9399 };
inline const Colour btnOff    { 0xff262a2e };
inline const Colour btnOffHi  { 0xff30353a };
inline const Colour knobBody  { 0xff22262a };
inline const Colour track     { 0xff2f353a };
inline const Colour muteOff   { 0xff4a1d1d };
inline const Colour muteOn    { 0xffe04a45 };
inline const Colour meterGreen{ 0xff39c24a };
inline const Colour meterOrange{ 0xffec9a1f };
inline const Colour meterRed  { 0xffe5352f };
inline const Colour axisTime  { 0xfff2b631 };   // yellow time axis
inline const Colour axisPan   { 0xff2f8fe0 };   // blue pan axis
inline const Colour detuneRed { 0xffd8443c };

// parameter colours (same as in the visualizer): level green, pan blue, delay yellow, detune red
inline const Colour cLevel  { 0xff4fd65a };
inline const Colour cPan    { 0xff3f95ff };
inline const Colour cTime   { 0xfff5c53a };
inline const Colour cDetune { 0xffff5a50 };

// console palette (backlit panels): each colour is the lit state, the unlit state is derived from it
inline const Colour lcOrange  { 0xffff9c33 };
inline const Colour lcPeach   { 0xffffcc99 };
inline const Colour lcLav     { 0xffcc99ff };
inline const Colour lcPeri    { 0xff9c9cff };
inline const Colour lcViolet { 0xffb070ff };
inline const Colour lcSky     { 0xff7fbfff };
inline const Colour lcSalmon  { 0xffff8f8f };
inline const Colour lcPink   { 0xffff7fd0 };
inline const Colour lcSand    { 0xffffcc66 };

// rounded panel whose bottom-right corner is square: the right-hand control column hangs below it
inline juce::Path panelShape (juce::Rectangle<float> r, float rad)
{
    juce::Path p; p.addRoundedRectangle (r.getX(), r.getY(), r.getWidth(), r.getHeight(), rad, rad, true, true, true, false); return p;
}

inline juce::Font font (float h, bool bold = false)
{
    return juce::Font (juce::FontOptions (h, bold ? juce::Font::bold : juce::Font::plain).withHorizontalScale (0.9f));   // slightly condensed, console-like
}

inline juce::Font fontPlain (float h, bool bold = false)
{
    return juce::Font (juce::FontOptions (h, bold ? juce::Font::bold : juce::Font::plain));
}

// console title font (Antonio Bold, embedded)
inline juce::Font titleFont (float h)
{
    static const juce::Typeface::Ptr tf = juce::Typeface::createSystemTypefaceFor (BinaryData::AntonioBold_ttf, (size_t) BinaryData::AntonioBold_ttfSize);
    return tf != nullptr ? juce::Font (juce::FontOptions (tf).withHeight (h)) : fontPlain (h, true);
}

constexpr int kHeaderH = 34;                 // preset bar strip on top
constexpr int kBaseW = 1553, kBaseH = 898 + kHeaderH;   // design size (the sketch)
}

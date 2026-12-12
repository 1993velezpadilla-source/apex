#pragma once

#include <JuceHeader.h>

namespace Col { namespace VocalTune {

// ---- Surfaces & chrome ------------------------------------------------------
inline juce::Colour background()        { return juce::Colour::fromRGB ( 14,  12,  23); }
inline juce::Colour toolbarBg()         { return juce::Colour::fromRGB ( 28,  22,  40); }
inline juce::Colour panelDivider()      { return juce::Colour::fromRGB ( 65,  50,  81); }
inline juce::Colour text()              { return juce::Colour::fromRGB (220, 220, 225); }
inline juce::Colour textDim()           { return juce::Colour::fromRGB (140, 140, 150); }

// ---- Piano keys -------------------------------------------------------------
inline juce::Colour pianoKeyWhite()     { return juce::Colour::fromRGB ( 66,  55,  81); }
inline juce::Colour pianoKeyBlack()     { return juce::Colour::fromRGB ( 18,  20,  24); }
inline juce::Colour pianoKeyEdge()      { return juce::Colour::fromRGB (  8,  10,  14); }
inline juce::Colour pianoKeyLabel()     { return juce::Colour::fromRGB (170, 170, 180); }
inline juce::Colour pianoKeyHighlight() { return juce::Colour::fromRGB (150, 200, 255); }

// ---- Pitch grid -------------------------------------------------------------
inline juce::Colour scaleLine()         { return juce::Colour::fromRGB ( 48,  40,  60); }
inline juce::Colour scaleLineOctave()   { return juce::Colour::fromRGB ( 80,  82,  88); }

// ---- Waveform & pitch trace -------------------------------------------------
inline juce::Colour waveform()          { return juce::Colour::fromRGB ( 60,  65,  75).withAlpha (0.55f); }
inline juce::Colour pitchTrace()        { return juce::Colour::fromRGB (157, 236, 230); }
inline juce::Colour targetLine()        { return juce::Colour::fromRGB (200, 200, 220).withAlpha (0.55f); }

// ---- Note blocks (color-coded by deviation, Vovious-style) ------------------
inline juce::Colour noteInTune()        { return juce::Colour::fromRGB ( 157, 130, 250); }
inline juce::Colour noteSlight()        { return juce::Colour::fromRGB (209, 126, 223); }
inline juce::Colour noteOff()           { return juce::Colour::fromRGB (249, 105, 171); }
inline juce::Colour noteFarOff()        { return juce::Colour::fromRGB (255, 117, 101); }

// ---- Note states ------------------------------------------------------------
inline juce::Colour noteSelectedRing()  { return juce::Colour::fromRGB (255, 255, 255); }
inline juce::Colour noteOutline()       { return juce::Colour::fromRGB ( 20,  20,  25).withAlpha (0.5f); }
inline juce::Colour noteSibilantTint()  { return juce::Colour::fromRGB (160, 130, 230); }

// ---- Misc -------------------------------------------------------------------
inline juce::Colour playhead()          { return juce::Colour::fromRGB (255, 255, 255).withAlpha (0.7f); }

// ---- Helper: pick a note color from |cents off| ------------------------------
inline juce::Colour noteForCentsOff (float absCents)
{
    if (absCents < 15.0f) return noteInTune();
    if (absCents < 35.0f) return noteSlight();
    if (absCents < 60.0f) return noteOff();
    return noteFarOff();
}

}} // namespace Col::VocalTune

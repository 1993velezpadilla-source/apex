#pragma once

#include <JuceHeader.h>

namespace Col { namespace VocalTune {

// ---- Surfaces & chrome ------------------------------------------------------
inline juce::Colour background()        { return juce::Colour::fromRGB ( 12,  13,  24); }
inline juce::Colour toolbarBg()         { return juce::Colour::fromRGB ( 19,  19,  33); }
inline juce::Colour panelDivider()      { return juce::Colour::fromRGB ( 65,  50,  81); }
inline juce::Colour text()              { return juce::Colour::fromRGB (220, 220, 225); }
inline juce::Colour textDim()           { return juce::Colour::fromRGB (140, 140, 150); }

// ---- Piano keys -------------------------------------------------------------
inline juce::Colour pianoKeyWhite()     { return juce::Colour::fromRGB ( 49,  46,  68); }
inline juce::Colour pianoKeyBlack()     { return juce::Colour::fromRGB ( 25,  24,  40); }
inline juce::Colour pianoKeyEdge()      { return juce::Colour::fromRGB (  8,  10,  14); }
inline juce::Colour pianoKeyLabel()     { return juce::Colour::fromRGB (211, 209, 228); }
inline juce::Colour pianoKeyHighlight() { return juce::Colour::fromRGB (150, 200, 255); }

// ---- Pitch grid -------------------------------------------------------------
inline juce::Colour scaleLine()         { return juce::Colour::fromRGB ( 47,  44,  68); }
inline juce::Colour scaleLineOctave()   { return juce::Colour::fromRGB ( 73,  66, 100); }

// ---- Waveform & pitch trace -------------------------------------------------
inline juce::Colour waveform()          { return juce::Colour::fromRGB ( 60,  65,  75).withAlpha (0.55f); }
inline juce::Colour pitchTrace()        { return juce::Colour::fromRGB (157, 236, 230); }
inline juce::Colour targetLine()        { return juce::Colour::fromRGB (200, 200, 220).withAlpha (0.55f); }

// Stable, opaque fills. Selection, contour and consonant protection
// never change a note's scale classification.
inline juce::Colour noteFill(bool inScale, bool offset=false)
{
    return juce::Colour(!inScale ? 0xffcf465e : offset ? 0xffbf7410 : 0xff416fce);
}
inline juce::Colour noteSlight()        { return juce::Colour(0xffff73ad); }

// ---- Note states ------------------------------------------------------------
inline juce::Colour noteSelectedRing()  { return juce::Colour::fromRGB (255, 255, 255); }
inline juce::Colour noteOutline()       { return juce::Colour::fromRGB ( 20,  20,  25).withAlpha (0.5f); }

// ---- Misc -------------------------------------------------------------------
inline juce::Colour playhead()          { return juce::Colour::fromRGB (255, 105, 166).withAlpha (0.94f); }

}} // namespace Col::VocalTune

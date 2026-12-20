// =============================================================================
//  ApexTunePianoGridComponent.cpp
//  Full implementation: piano-key rows, octave labels, highlighted-key tint.
//
//  Drop-in: Source/VocalTuneUI/ApexTunePianoGridComponent.cpp
//  REPLACES the Phase 6a stub.
//
//  Key Y math is shared with ApexTunePitchTraceComponent (identical formula
//  so rows line up pixel-perfect). If you ever change midiToY here, change
//  it in PitchTrace too.
// =============================================================================

#include "ApexTunePianoGridComponent.h"
#include "ApexTuneColors.h"

namespace apex { namespace vocaltune {

namespace
{
    bool isBlackKey (int pitchClass) noexcept
    {
        // C# D# F# G# A#  -> 1 3 6 8 10
        return pitchClass == 1 || pitchClass == 3
            || pitchClass == 6 || pitchClass == 8 || pitchClass == 10;
    }

    juce::String noteName (int midi)
    {
        static const char* names[12] = { "C", "C#", "D", "D#", "E", "F",
                                         "F#", "G", "G#", "A", "A#", "B" };
        const int pc     = ((midi % 12) + 12) % 12;
        const int octave = (midi / 12) - 1;
        return juce::String (names[pc]) + juce::String (octave);
    }
}

// -----------------------------------------------------------------------------
ApexTunePianoGridComponent::ApexTunePianoGridComponent()
{
    setTitle("Piano keys. Drag up or down to scroll pitch.");
}
ApexTunePianoGridComponent::~ApexTunePianoGridComponent() = default;

// -----------------------------------------------------------------------------
void ApexTunePianoGridComponent::setMidiRange (int lowMidi, int highMidi, float offset)
{
    if (highMidi <= lowMidi) return;
    if (lowMidi == lowMidi_ && highMidi == highMidi_ && offset == rowOffset_) return;
    if (highMidi-lowMidi+1 != panRows_) cancelPan();
    rowOffset_ = offset;
    lowMidi_  = lowMidi;
    highMidi_ = highMidi;
    repaint();
}

void ApexTunePianoGridComponent::setHighlightedMidi (int midi)
{
    if (midi == highlightedMidi_) return;
    highlightedMidi_ = midi;
    repaint();
}

// -----------------------------------------------------------------------------
//  Shared Y mapping. MUST match ApexTunePitchTraceComponent::midiToY().
//  The fractional translation is identical for keys, labels and note hits.
// -----------------------------------------------------------------------------
float ApexTunePianoGridComponent::midiToY (float midi) const noexcept
{
    const int   numRows = highMidi_ - lowMidi_ + 1;
    const float h       = (float) getHeight();
    if (numRows <= 0 || h <= 0.0f) return 0.0f;

    const float topMidi = highMidi_ + rowOffset_ + 0.5f;
    const float frac    = (topMidi - midi) / numRows;
    return h * juce::jlimit (0.0f, 1.0f, frac);
}

float ApexTunePianoGridComponent::yToMidi (float y) const noexcept
{
    const int   numRows = highMidi_ - lowMidi_ + 1;
    const float h       = (float) getHeight();
    if (numRows <= 0 || h <= 0.0f) return (float) lowMidi_;

    const float topMidi = highMidi_ + rowOffset_ + 0.5f;
    const float frac    = juce::jlimit (0.0f, 1.0f, y / h);
    return topMidi - frac * numRows;
}

// -----------------------------------------------------------------------------
void ApexTunePianoGridComponent::mouseDown(const juce::MouseEvent& e)
{
    beginPan(e.source.getIndex(), e.source.isTouch());
}

void ApexTunePianoGridComponent::mouseDrag(const juce::MouseEvent& e)
{
    dragPan(e.source.getIndex(), e.source.isTouch(), e.position.y - e.mouseDownPosition.y);
}

void ApexTunePianoGridComponent::mouseUp(const juce::MouseEvent& e)
{
    endPan(e.source.getIndex(), e.source.isTouch());
}

void ApexTunePianoGridComponent::beginPan(int source, bool touch)
{
    if (panSource_ >= 0 && (source != panSource_ || touch != panTouch_)) return;
    glide_.stop();
    panSource_ = source;
    panTouch_ = touch;
    panMoved_ = false;
    panLow_ = lowMidi_ + rowOffset_;
    panRows_ = highMidi_ - lowMidi_ + 1;
    if (touch) glide_.y.begin(0., glide_.now());
}

void ApexTunePianoGridComponent::dragPan(int source, bool touch, float dy)
{
    if (panSource_ != source || panTouch_ != touch || !onPan || getHeight() <= 0
        || panRows_ != highMidi_-lowMidi_+1 || panRows_ > 128) return;
    if (touch && !panMoved_ && std::abs(dy) <= 4.f) return;
    panMoved_ = true;
    const float bottom = juce::jlimit(0.f, float(128-panRows_), panLow_ + dy * panRows_ / getHeight());
    if (touch) glide_.y.sample((bottom-panLow_) * getHeight() / panRows_, glide_.now());
    if (bottom != lowMidi_+rowOffset_) onPan(bottom, panRows_);
}

void ApexTunePianoGridComponent::endPan(int source, bool touch)
{
    if (panSource_ != source || panTouch_ != touch) return;
    panSource_ = -1;
    if (touch) glide_.release();
}

void ApexTunePianoGridComponent::cancelPan()
{
    glide_.stop();
    panSource_ = -1;
}

void ApexTunePianoGridComponent::continuePan(double now)
{
    if (!onPan || getHeight() <= 0 || panRows_ != highMidi_-lowMidi_+1) return cancelPan();
    const double scale = double(getHeight()) / panRows_;
    const double current = (double(lowMidi_) + rowOffset_ - panLow_) * scale;
    const double next = glide_.y.advance(current, -panLow_*scale, (128.-panRows_-panLow_)*scale, now);
    if (next != current) onPan(float(panLow_ + next / scale), panRows_);
}

void ApexTunePianoGridComponent::paint (juce::Graphics& g)
{
    g.fillAll (Col::VocalTune::background());

    const float w = (float) getWidth();
    if (w <= 0.0f || getHeight() <= 0) return;

    // -------------------------------------------------------------------------
    // Draw a row per MIDI value, from low to high.
    // -------------------------------------------------------------------------
    const int lastRow = highMidi_ + (rowOffset_ > 0.f ? 1 : 0);
    for (int midi = lowMidi_; midi <= lastRow; ++midi)
    {
        const float ytop = midiToY ((float) midi + 0.5f);
        const float ybot = midiToY ((float) midi - 0.5f);
        const float rowH = ybot - ytop;
        if (rowH <= 0.0f) continue;

        const int  pc      = ((midi % 12) + 12) % 12;
        const bool black   = isBlackKey (pc);
        const bool octaveC = (pc == 0);

        const bool tonic=pc==tonic_;
        const bool selected=midi==highlightedMidi_;
        const auto accent=juce::Colour(selected ? 0xffff83b9 : 0xff7fe4dd);
        g.setColour(black ? Col::VocalTune::pianoKeyBlack() : Col::VocalTune::pianoKeyWhite());
        g.fillRect(0.f,ytop,w,rowH);
        if (rowH>=4.f)
        {
            g.setColour(Col::VocalTune::pianoKeyEdge());
            g.drawHorizontalLine((int)ybot,0.f,w);
        }
        if (selected || tonic)
        {
            g.setColour(accent.withAlpha(selected?.28f:.12f));
            g.fillRect(0.f,ytop,w,rowH);
            g.setColour(accent);
            g.fillRect(w-3.f,ytop,3.f,rowH);
        }
        // Never squeeze a label into a sliver of a key at the viewport edge.
        if (rowH<10.f && (midi==lowMidi_ || midi==lastRow) && rowOffset_>0.f) continue;
        const bool sparse=rowH<12.f;
        const bool landmark=tonic || (tonic_<0 && octaveC);
        const float cy=(ytop+ybot)*.5f;
        const float size=juce::jlimit(9.5f,13.f,rowH-1.f);
        const auto centre=juce::jlimit(size*.5f,juce::jmax(size*.5f,getHeight()-size*.5f),cy);
        const bool clear=highlightedMidi_<lowMidi_ || highlightedMidi_>lastRow
            || std::abs(midiToY((float)highlightedMidi_)-centre)>size+2.f;
        if (selected || !sparse || (landmark && clear && rowH>=1.5f))
        {
            if (sparse)
            {
                g.setColour(juce::Colour(selected?0xff6e3659:0xff173442));
                g.fillRoundedRectangle(2.f,centre-size*.5f-1,w-6.f,size+2,3.f);
            }
            g.setColour(selected ? juce::Colours::white : tonic ? accent : Col::VocalTune::pianoKeyLabel());
            g.setFont(juce::FontOptions(size,selected||landmark?juce::Font::bold:juce::Font::plain));
            g.drawText(noteName(midi),juce::Rectangle<float>(3.f,centre-size*.5f,w-7.f,size),
                       juce::Justification::centred,false);
        }
    }

    // Right-edge divider (separates the piano strip from the pitch trace canvas)
    g.setColour (Col::VocalTune::pianoKeyEdge());
    g.drawVerticalLine (getWidth() - 1, 0.0f, (float) getHeight());
}

// -----------------------------------------------------------------------------
void ApexTunePianoGridComponent::resized()
{
    cancelPan();
}

}} // namespace apex::vocaltune

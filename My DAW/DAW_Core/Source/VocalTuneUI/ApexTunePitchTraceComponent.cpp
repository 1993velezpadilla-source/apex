// =============================================================================
//  ApexTunePitchTraceComponent.cpp
//  Full implementation: scale grid, waveform, pitch trace, scale-coded note
//  blocks, drag-to-retune, double-click scale snap.
//
//  Drop-in: Source/VocalTuneUI/ApexTunePitchTraceComponent.cpp
//  REPLACES the Phase 6a stub.
//
//  Paint layer order (bottom -> top):
//   1. Background fill
//   2. Scale grid lines (every semitone; thicker on octaves; tinted on
//      in-scale degrees)
//   3. Waveform (faint)
//   4. Pitch trace (detected F0 line over time)
//   5. Note blocks (current target in/out of scale;
//      selected ring)
//
//  Y math MUST match ApexTunePianoGridComponent::midiToY().
// =============================================================================

#include "../UICore/GraphicsQuality.h"
#include "ApexTunePitchTraceComponent.h"
#include "ApexTuneColors.h"
#include "../VocalTuneCore/ApexPitchCurveCore.h"
#include "../VocalTuneCore/ApexScaleSnapCore.h"
#include "../UICore/CursorThemeCore.h"
#ifdef small
 #undef small
#endif
#include "../UICore/ApexRadialContextMenu.h"
#include <algorithm>
#include <cmath>

namespace apex { namespace vocaltune {

// -----------------------------------------------------------------------------
ApexTunePitchTraceComponent::ApexTunePitchTraceComponent()
{
    setMouseCursor (DAW::CursorThemeCore::getStandard (juce::MouseCursor::NormalCursor));
}

ApexTunePitchTraceComponent::~ApexTunePitchTraceComponent() = default;

// -----------------------------------------------------------------------------
void ApexTunePitchTraceComponent::setClipState (ApexTuneClipState* state)
{
    cancelEditGesture();
    state_ = state;
    selectedNoteIndices_.clear();
    selectedNoteIndex_ = -1;
    draggedNoteIndex_  = -1;
    repaint();
}

void ApexTunePitchTraceComponent::setAnalysis (const ApexTuneAnalysis* analysis)
{
    analysis_ = analysis;
    contours_.clear();
    repaint();
}

void ApexTunePitchTraceComponent::setSourceAudio (const float* mono, int numSamples, double sampleRate)
{
    sourceAudio_ = mono;
    sourceLen_   = numSamples;
    sourceSr_    = sampleRate;
    waveformBins_.clear();
    if (mono && numSamples > 0)
    {
        const int bins = std::min(numSamples, 8192);
        waveformBins_.reserve((size_t) bins);
        for (int i = 0; i < bins; ++i)
        {
            const auto first = mono + (int64_t)i * numSamples / bins;
            const auto last = mono + (int64_t)(i + 1) * numSamples / bins;
            const auto extremes = std::minmax_element(first, last);
            waveformBins_.emplace_back(*extremes.first, *extremes.second);
        }
    }
    repaint();
}

void ApexTunePitchTraceComponent::setMidiRange (int lowMidi, int highMidi)
{
    if (highMidi > lowMidi) setPitchWindow((float)lowMidi, highMidi-lowMidi+1);
}

void ApexTunePitchTraceComponent::setPitchWindow(float bottom, int rows)
{
    rows = juce::jlimit(minimumRows, 128, rows);
    bottom = juce::jlimit(0.f, (float)(128-rows), bottom);
    lowMidi_ = (int)std::floor(bottom);
    highMidi_ = lowMidi_ + rows - 1;
    rowOffset_ = bottom - lowMidi_;
    if (onMidiRangeChanged) onMidiRangeChanged(lowMidi_, highMidi_, rowOffset_);
    repaint();
}

void ApexTunePitchTraceComponent::setScaleInfo (const juce::String& scaleRoot, const juce::String& scaleType)
{
    scaleMask_ = ApexScaleSnapCore::scaleMask(scaleRoot, scaleType);
    scaleRoot_ = scaleRoot;
    scaleType_ = scaleType;
    repaint();
}

void ApexTunePitchTraceComponent::setPlayheadSample (int64_t sample)
{
    if (playheadSample_ == sample) return;
    playheadSample_ = sample;
    repaint();
}

void ApexTunePitchTraceComponent::setRenderInProgress (bool inProgress)
{
    if (renderInProgress_ == inProgress) return;
    renderInProgress_ = inProgress;
    repaint();
}

bool ApexTunePitchTraceComponent::hasSelectedNotes() const
{
    return ! selectedNoteIndices_.empty();
}

bool ApexTunePitchTraceComponent::allVoicedNotesSelected() const
{
    if (!state_ || selectedNoteIndices_.empty()) return false;
    const auto count = std::count_if(state_->notes.begin(), state_->notes.end(), [](const auto& n){return n.voiced;});
    const auto selectedVoiced = std::count_if(selectedNoteIndices_.begin(), selectedNoteIndices_.end(), [&](int i) {
        return juce::isPositiveAndBelow(i, (int)state_->notes.size()) && state_->notes[(size_t)i].voiced;
    });
    return count > 0 && count == selectedVoiced;
}

bool ApexTunePitchTraceComponent::isNoteSelected (int noteIndex) const
{
    return noteIndexSelected (noteIndex);
}

std::vector<int> ApexTunePitchTraceComponent::getSelectedNoteIndices() const
{
    return selectedNoteIndices_;
}

void ApexTunePitchTraceComponent::selectAllNotes()
{
    if (state_ == nullptr) return;
    selectedNoteIndices_.clear();
    for (int i = 0; i < (int) state_->notes.size(); ++i)
        if (state_->notes[(size_t) i].voiced)
            selectedNoteIndices_.push_back (i);
    selectedNoteIndex_ = selectedNoteIndices_.empty() ? -1 : selectedNoteIndices_.front();
    if (onNoteSelected) onNoteSelected (selectedNoteIndex_);
    repaint();
}

void ApexTunePitchTraceComponent::clearSelectedNotes()
{
    clearSelection();
    if (onNoteSelected) onNoteSelected (-1);
    repaint();
}

float ApexTunePitchTraceComponent::editPitch(float midi) const
{
    midi = juce::jlimit(0.f, 127.f, midi);
    return scaleType_.equalsIgnoreCase("Chromatic") ? midi
        : ApexScaleSnapCore::snapToScale(midi, scaleRoot_, scaleType_);
}

bool ApexTunePitchTraceComponent::nudgeSelectedNotes (float deltaMidi, bool fine)
{
    if (state_ == nullptr) return false;
    if (selectedNoteIndices_.empty()) return false;

    const float scaled = fine ? deltaMidi * 0.1f : deltaMidi;
    bool changed = false;
    if (onNoteEditStarted) onNoteEditStarted();
    for (int idx : selectedNoteIndices_)
    {
        if (idx < 0 || idx >= (int) state_->notes.size()) continue;
        auto& note = state_->notes[(size_t) idx];
        float newTarget = editPitch(note.targetMidi + scaled);
        if (!scaleType_.equalsIgnoreCase("Chromatic"))
        {
            const float direction = deltaMidi > 0 ? 1.f : -1.f;
            for (int step = 1; step <= 12 && direction * (newTarget - note.targetMidi) <= 0; ++step)
                newTarget = editPitch(note.targetMidi + direction * step);
        }
        if (std::abs (newTarget - note.targetMidi) < 1.0e-4f) continue;
        note.targetMidi = newTarget;
        if (idx == selectedNoteIndex_ && onAudition) onAudition(note, true);
        note.centsOffset = (note.targetMidi - note.detectedMidi) * 100.0f;
        changed = true;
    }
    if (changed && onNoteEdited) onNoteEdited();
    if (changed) repaint();
    return changed;
}

bool ApexTunePitchTraceComponent::splitSelectedNotes()
{
    if (state_ == nullptr || selectedNoteIndices_.empty()) return false;

    auto indices = selectedNoteIndices_;
    std::sort (indices.begin(), indices.end(), std::greater<int>());

    bool changed = false;
    if (onNoteEditStarted) onNoteEditStarted();
    for (int idx : indices)
    {
        if (idx < 0 || idx >= (int) state_->notes.size()) continue;
        auto& note = state_->notes[(size_t) idx];
        const int64_t len = note.endSample - note.startSample;
        if (len < 8) continue;

        ApexTuneNote right = note;
        const int64_t mid = note.startSample + len / 2;
        note.splitContour(right, mid);
        note.endSample = mid;
        right.startSample = mid;
        right.noteId = note.noteId + "_b";
        state_->notes.insert (state_->notes.begin() + idx + 1, right);
        changed = true;
    }

    if (! changed) return false;

    selectedNoteIndices_.clear();
    for (int originalIdx : indices)
    {
        if (originalIdx < 0) continue;
        selectedNoteIndices_.push_back (originalIdx);
        if (originalIdx + 1 < (int) state_->notes.size())
            selectedNoteIndices_.push_back (originalIdx + 1);
    }
    std::sort (selectedNoteIndices_.begin(), selectedNoteIndices_.end());
    selectedNoteIndices_.erase (std::unique (selectedNoteIndices_.begin(), selectedNoteIndices_.end()), selectedNoteIndices_.end());
    selectedNoteIndex_ = selectedNoteIndices_.empty() ? -1 : selectedNoteIndices_.front();
    if (onNoteEdited) onNoteEdited();
    if (onNoteSelected) onNoteSelected (selectedNoteIndex_);
    repaint();
    return true;
}

bool ApexTunePitchTraceComponent::mergeSelectedNotes()
{
    if (state_ == nullptr || selectedNoteIndices_.size() < 2) return false;

    auto indices = selectedNoteIndices_;
    std::sort (indices.begin(), indices.end());
    indices.erase (std::unique (indices.begin(), indices.end()), indices.end());

    std::vector<ApexTuneNote> mergedNotes;
    mergedNotes.reserve (state_->notes.size());

    const int firstSelected = indices.front();
    const int lastSelected  = indices.back();
    for (size_t i = 1; i < indices.size(); ++i)
        if (indices[i] != indices[i - 1] + 1)
            return false;
    bool changed = false;

    if (onNoteEditStarted) onNoteEditStarted();
    for (int i = 0; i < (int) state_->notes.size(); ++i)
    {
        if (i == firstSelected)
        {
            ApexTuneNote merged = state_->notes[(size_t) i];
            for (int j = firstSelected + 1; j <= lastSelected; ++j)
            {
                if (std::find (indices.begin(), indices.end(), j) == indices.end())
                    continue;
                const auto& next = state_->notes[(size_t) j];
                merged.pitchAnchors.insert(next.pitchAnchors.begin(), next.pitchAnchors.end());
                merged.endSample = juce::jmax (merged.endSample, next.endSample);
                merged.targetMidi = editPitch((merged.targetMidi + next.targetMidi) * 0.5f);
                merged.detectedMidi = (merged.detectedMidi + next.detectedMidi) * 0.5f;
                merged.centsOffset = (merged.targetMidi - merged.detectedMidi) * 100.0f;
                merged.sibilantProtected = merged.sibilantProtected && next.sibilantProtected;
                changed = true;
            }
            mergedNotes.push_back (merged);
            i = lastSelected;
            continue;
        }

        if (std::find (indices.begin(), indices.end(), i) == indices.end())
            mergedNotes.push_back (state_->notes[(size_t) i]);
    }

    if (! changed) return false;

    state_->notes = std::move (mergedNotes);
    selectSingleNote (juce::jlimit (0, juce::jmax (0, (int) state_->notes.size() - 1), firstSelected));
    if (onNoteEdited) onNoteEdited();
    if (onNoteSelected) onNoteSelected (selectedNoteIndex_);
    repaint();
    return true;
}

// -----------------------------------------------------------------------------
//  Edge-trim hit testing.  Returns note index or -1.
//  isLeft is set to true if the left edge was hit, false for right.
// -----------------------------------------------------------------------------
int ApexTunePitchTraceComponent::findEdgeAt (juce::Point<float> p, bool& isLeft) const
{
    if (state_ == nullptr || !insideTake(p.x)) return -1;
    constexpr float kEdgeZone = 7.0f;   // pixels

    for (int i = (int) state_->notes.size() - 1; i >= 0; --i)
    {
        const auto& n = state_->notes[(size_t) i];
        if (! n.voiced) continue;

        const float x1   = sampleToX (n.startSample);
        const float x2   = sampleToX (n.endSample);
        const float ytop = midiToY ((float) n.targetMidi + 0.5f);
        const float ybot = midiToY ((float) n.targetMidi - 0.5f);

        if (p.y < ytop || p.y > ybot) continue;

        if (std::abs (p.x - x1) <= kEdgeZone) { isLeft = true;  return i; }
        if (std::abs (p.x - x2) <= kEdgeZone) { isLeft = false; return i; }
    }
    return -1;
}

void ApexTunePitchTraceComponent::mouseMove (const juce::MouseEvent& e)
{
    if (state_ == nullptr) { setMouseCursor (DAW::CursorThemeCore::getStandard (juce::MouseCursor::NormalCursor)); return; }
    using C = DAW::CursorThemeCore;
    if (e.position.y < rulerHeight && sourceLen_ > 0)
        return setMouseCursor(C::getDefaultArrow());
    if (getScrollbarThumbBounds().contains(e.position) || e.mods.isMiddleButtonDown())
        return setMouseCursor(C::getHand());
    if (boxSelection_ || tool_ == Tool::select)
        return setMouseCursor(C::getDefaultArrow());
    if (tool_ == Tool::pan) return setMouseCursor(C::getHand());
    const bool onNote = findNoteAt(e.position) >= 0;
    if (tool_ == Tool::contour && insideTake(e.position.x))
        return setMouseCursor(C::getCrosshair());
    if (!onNote) return setMouseCursor(C::getHand());
    if (tool_ == Tool::cut) return setMouseCursor(C::getCrosshair());
    if (tool_ == Tool::modulation || tool_ == Tool::drift)
        return setMouseCursor(C::getResizeNS());
    bool isLeft = false;
    setMouseCursor(findEdgeAt(e.position, isLeft) >= 0 ? C::getResizeWE() : C::getHand());
}

// -----------------------------------------------------------------------------
//  Coordinate mapping. midiToY/yToMidi formula MUST match ApexTunePianoGrid.
// -----------------------------------------------------------------------------
float ApexTunePitchTraceComponent::midiToY (float midi) const noexcept
{
    const int   numRows = highMidi_ - lowMidi_ + 1;
    const float h       = (float) (getHeight() - rulerHeight);
    if (numRows <= 0 || h <= 0.0f) return 0.0f;

    const float topMidi = highMidi_ + rowOffset_ + 0.5f;
    const float frac    = (topMidi - midi) / numRows;
    return rulerHeight + h * frac;
}

float ApexTunePitchTraceComponent::yToMidi (float y) const noexcept
{
    const int   numRows = highMidi_ - lowMidi_ + 1;
    const float h       = (float) (getHeight() - rulerHeight);
    if (numRows <= 0 || h <= 0.0f) return (float) lowMidi_;

    const float topMidi = highMidi_ + rowOffset_ + 0.5f;
    const float frac    = juce::jlimit (0.0f, 1.0f, (y - rulerHeight) / h);
    return topMidi - frac * numRows;
}

double ApexTunePitchTraceComponent::axisFraction(int64_t source) const noexcept
{
    if (trackSeconds_ <= 0) return (double)source / juce::jmax(1,sourceLen_);
    const double offset = rulerMap_.reverse ? rulerMap_.sourceEnd-source : source-rulerMap_.sourceBegin;
    return (rulerStartSeconds_ + offset / (rulerMap_.sourcePerSample * projectRate())) / trackSeconds_;
}

float ApexTunePitchTraceComponent::sampleToX(int64_t source) const noexcept
{
    const double x = (axisFraction(source)-viewStartFrac_) * getWidth()
                     / std::max(1.e-10, viewEndFrac_-viewStartFrac_);
    // Avoid overflowing integer clip rectangles far beyond a zoomed viewport.
    return (float)juce::jlimit(-8.e6, 8.e6, x);
}

int64_t ApexTunePitchTraceComponent::xToSample(float x) const noexcept
{
    const double frac = viewStartFrac_ + (double)x / juce::jmax(1,getWidth()) * (viewEndFrac_-viewStartFrac_);
    if (trackSeconds_ <= 0) return (int64_t)(juce::jlimit(0.,1.,frac)*sourceLen_);
    const double offset = (frac*trackSeconds_-rulerStartSeconds_) * projectRate() * rulerMap_.sourcePerSample;
    return std::llround(juce::jlimit((double)rulerMap_.sourceBegin,(double)rulerMap_.sourceEnd,
                        rulerMap_.reverse ? rulerMap_.sourceEnd-offset : rulerMap_.sourceBegin+offset));
}

bool ApexTunePitchTraceComponent::insideTake(float x) const
{
    if (trackSeconds_ <= 0) return true;
    const double t = (viewStartFrac_ + (double)x / juce::jmax(1,getWidth()) * (viewEndFrac_-viewStartFrac_))*trackSeconds_;
    return t>=rulerStartSeconds_ && t<=rulerStartSeconds_+rulerDuration_;
}

int64_t ApexTunePitchTraceComponent::rulerSampleAt(float x) const noexcept
{
    if (trackSeconds_ <= 0) return xToSample(x);
    const double f=viewStartFrac_ + (double)x/juce::jmax(1,getWidth())*(viewEndFrac_-viewStartFrac_);
    return std::llround(juce::jlimit(0.,1.,f)*trackSeconds_*projectRate());
}

float ApexTunePitchTraceComponent::rulerSampleX(int64_t pos) const noexcept
{
    if (trackSeconds_<=0) return sampleToX(pos);
    const double x=(pos/(trackSeconds_*projectRate())-viewStartFrac_)*getWidth()/(viewEndFrac_-viewStartFrac_);
    return (float)juce::jlimit(-8.e6, 8.e6, x);
}

juce::Rectangle<float> ApexTunePitchTraceComponent::getScrollbarThumbBounds() const noexcept
{
    const float w = (float) getWidth();
    const float h = (float) getHeight();
    const float barH = 9.0f;
    const float y = h - barH - 2.0f;
    const double span = viewEndFrac_ - viewStartFrac_;
    // Map the full project to available thumb travel, not to track width.
    const float thumbW = juce::jmin(w, juce::jmax(36.f, (float)(w*span)));
    const float x = span < 1. ? (float)((w-thumbW)*viewStartFrac_/(1.-span)) : 0.f;
    return { juce::jlimit(0.f,w-thumbW,x), y, thumbW, barH };
}

void ApexTunePitchTraceComponent::selectSingleNote (int noteIndex)
{
    selectedNoteIndex_ = noteIndex;
    selectedNoteIndices_.clear();
    if (noteIndex >= 0) selectedNoteIndices_.push_back (noteIndex);
}

void ApexTunePitchTraceComponent::toggleNoteSelection (int noteIndex)
{
    if (noteIndex < 0) return;
    auto it = std::find (selectedNoteIndices_.begin(), selectedNoteIndices_.end(), noteIndex);
    if (it != selectedNoteIndices_.end())
        selectedNoteIndices_.erase (it);
    else
        selectedNoteIndices_.push_back (noteIndex);

    selectedNoteIndex_ = selectedNoteIndices_.empty() ? -1 : selectedNoteIndices_.back();
}

void ApexTunePitchTraceComponent::clearSelection()
{
    selectedNoteIndex_ = -1;
    selectedNoteIndices_.clear();
}

bool ApexTunePitchTraceComponent::noteIndexSelected (int noteIndex) const
{
    return std::find (selectedNoteIndices_.begin(), selectedNoteIndices_.end(), noteIndex) != selectedNoteIndices_.end();
}

void ApexTunePitchTraceComponent::updateMarqueeSelection (bool additive)
{
    if (state_ == nullptr) return;
    const juce::Rectangle<float> marquee = juce::Rectangle<float>::leftTopRightBottom (
        juce::jmin (marqueeStart_.x, marqueeCurrent_.x),
        juce::jmin (marqueeStart_.y, marqueeCurrent_.y),
        juce::jmax (marqueeStart_.x, marqueeCurrent_.x),
        juce::jmax (marqueeStart_.y, marqueeCurrent_.y));

    std::vector<int> newSelection = additive ? selectedNoteIndices_ : std::vector<int>{};
    for (int i = 0; i < (int) state_->notes.size(); ++i)
    {
        const auto& n = state_->notes[(size_t) i];
        if (! n.voiced) continue;
        const juce::Rectangle<float> rect (std::min(sampleToX(n.startSample),sampleToX(n.endSample)),
                                           midiToY ((float) n.targetMidi + 0.5f),
                                           juce::jmax (1.0f, std::abs(sampleToX(n.endSample)-sampleToX(n.startSample))),
                                           juce::jmax (1.0f, midiToY ((float) n.targetMidi - 0.5f) - midiToY ((float) n.targetMidi + 0.5f)));
        if (marquee.intersects (rect) && std::find (newSelection.begin(), newSelection.end(), i) == newSelection.end())
            newSelection.push_back (i);
    }

    selectedNoteIndices_ = std::move (newSelection);
    selectedNoteIndex_ = selectedNoteIndices_.empty() ? -1 : selectedNoteIndices_.front();
}

// -----------------------------------------------------------------------------
int ApexTunePitchTraceComponent::findNoteAt (juce::Point<float> p, bool touch) const
{
    if (state_ == nullptr || !insideTake(p.x)) return -1;

    int nearest = -1;
    float best = 1.f;
    for (int i = (int)state_->notes.size() - 1; i >= 0; --i)
    {
        const auto& n = state_->notes[(size_t)i];
        if (!n.voiced || (trackSeconds_ > 0 && (n.endSample <= rulerMap_.sourceBegin || n.startSample >= rulerMap_.sourceEnd))) continue;
        const float x1 = sampleToX(n.startSample), x2 = sampleToX(n.endSample);
        const float top = midiToY(n.targetMidi + .5f), bottom = midiToY(n.targetMidi - .5f);
        const float dx = std::max({std::min(x1,x2) - p.x, 0.f, p.x - std::max(x1,x2)});
        const float dy = std::max({top - p.y, 0.f, p.y - bottom});
        if (dx == 0 && dy == 0) return i;
        if (!touch) continue;
        const float distance = dx * dx / 144.f + dy * dy / 100.f;
        if (distance < best) { best = distance; nearest = i; }
    }
    return nearest;
}

// -----------------------------------------------------------------------------
std::pair<float, float> ApexTunePitchTraceComponent::peaksBetween(int64_t start, int64_t end) const
{
    const int bins = (int)waveformBins_.size();
    if (bins == 0 || sourceLen_ <= 0) return {};
    // At high magnification a cached peak bin may cover the entire window.
    // The session owns this immutable PCM until setSourceAudio(nullptr,...).
    if (sourceAudio_ && end>=start && end-start<=64)
    {
        const auto lo=juce::jlimit<int64_t>(0,sourceLen_-1,start);
        const auto hi=juce::jlimit<int64_t>(lo+1,sourceLen_,end);
        const auto peaks=std::minmax_element(sourceAudio_+lo,sourceAudio_+hi);
        return {std::min(0.f,*peaks.first),std::max(0.f,*peaks.second)};
    }
    const int first = juce::jlimit(0, bins - 1, (int)(start * bins / sourceLen_));
    const int last = juce::jlimit(first + 1, bins, (int)((end * bins + sourceLen_ - 1) / sourceLen_));
    std::pair<float, float> peak{};
    for (int i = first; i < last; ++i)
    {
        peak.first = std::min(peak.first, waveformBins_[i].first);
        peak.second = std::max(peak.second, waveformBins_[i].second);
    }
    return peak;
}

double ApexTunePitchTraceComponent::minimumSpan() const noexcept
{
    const double seconds = trackSeconds_>0. ? trackSeconds_ :
        (sourceSr_>0. ? sourceLen_/sourceSr_ : 0.);
    // Keep at least 32 PCM samples in a short source. Resolve a 12 ms
    // interval on a full recording or song, independent of clip count.
    if (seconds<=0.) return .02;
    const double minimumSeconds = std::max(std::min(.012,.02*seconds), 32./std::max(1.,sourceSr_));
    return juce::jlimit(1.e-9,1.,minimumSeconds/seconds);
}

void ApexTunePitchTraceComponent::setTimeWindow(double start, double span) noexcept
{
    span = juce::jlimit(minimumSpan(),1.,span);
    viewStartFrac_ = juce::jlimit(0.,1.-span,start);
    viewEndFrac_ = viewStartFrac_ + span;
}

void ApexTunePitchTraceComponent::fitZoom(bool selection)
{
    panGlide_.stop();
    if (!state_ || sourceLen_<=0 || pinchActive_ || dragMode_!=DragMode::None) return;
    const int64_t first = rulerMap_.length>0 ? rulerMap_.sourceBegin : 0;
    const int64_t last = rulerMap_.length>0 ? rulerMap_.sourceEnd : sourceLen_;
    if (last<=first) return;
    int64_t left=last, right=first;
    int low=127,high=0;
    const size_t count=selection ? selectedNoteIndices_.size() : state_->notes.size();
    for (size_t i=0;i<count;++i)
    {
        const auto index=selection ? (size_t)selectedNoteIndices_[i] : i;
        if (index>=state_->notes.size()) continue;
        const auto& n=state_->notes[index];
        if (!n.voiced || n.endSample<=first || n.startSample>=last) continue;
        left=std::min(left,std::max(first,n.startSample));
        right=std::max(right,std::min(last,n.endSample));
        low=std::min(low,(int)std::floor(n.targetMidi));
        high=std::max(high,(int)std::ceil(n.targetMidi));
    }
    if (selection && left>=right) { fitZoom(false); return; }
    const double a=axisFraction(selection ? left : first), b=axisFraction(selection ? right : last);
    const double span=juce::jlimit(minimumSpan(),1.,std::abs(b-a)*(selection?1.24:1.04));
    setTimeWindow((a+b-span)*.5,span);
    if (low<=high)
    {
        const int rows=juce::jlimit(selection?3:9,128,high-low+(selection?3:5));
        const int bottom=juce::jlimit(0,128-rows,(low+high+1-rows)/2);
        setMidiRange(bottom,bottom+rows-1);
    }
    repaint();
}

void ApexTunePitchTraceComponent::zoomPitchAt(float factor,float anchor)
{
    const int previous=highMidi_-lowMidi_+1;
    int rows=juce::roundToInt(previous*factor);
    if (factor<1.f) rows=std::min(rows,previous-1);
    if (factor>1.f) rows=std::max(rows,previous+1);
    rows=juce::jlimit(minimumRows,128,rows);
    if (previous==rows) return;
    const float relative=(anchor-lowMidi_-rowOffset_+.5f)/previous;
    setPitchWindow(anchor+.5f-relative*rows,rows);
}

void ApexTunePitchTraceComponent::zoomPitch(float factor)
{
    panGlide_.stop();
    float anchor = (lowMidi_ + highMidi_) * .5f + rowOffset_;
    if (state_ && juce::isPositiveAndBelow(selectedNoteIndex_, (int)state_->notes.size()))
    {
        const auto pitch = state_->notes[(size_t)selectedNoteIndex_].targetMidi;
        if (pitch >= lowMidi_+rowOffset_-.5f && pitch <= highMidi_+rowOffset_+.5f) anchor = pitch;
    }
    zoomPitchAt(factor,anchor);
}

bool ApexTunePitchTraceComponent::touchDown(int id, juce::Point<float> position)
{
    touches_[id] = position;
    if (touches_.size() == 2) beginPinch();
    return pinchActive_;
}

bool ApexTunePitchTraceComponent::touchDrag(int id, juce::Point<float> position)
{
    const auto finger = touches_.find(id);
    if (finger == touches_.end()) return true; // stale contact after resize, dismissal or tool switch
    finger->second = position;
    if (pinchActive_) updatePinch();
    return pinchActive_;
}

bool ApexTunePitchTraceComponent::touchUp(int id)
{
    if (touches_.erase(id) == 0) return true;
    if (!pinchActive_) return false;
    if (touches_.size() == 2) beginPinch();
    if (touches_.empty()) pinchActive_ = false;
    return true;
}

void ApexTunePitchTraceComponent::beginPinch()
{
    panGlide_.stop();
    holdRipple_.cancel();
    pendingTouch_ = allowTouchDoubleClick_ = false;
    holdCandidate_ = false;
    dragUndoStarted_ = false;
    tappedNote_ = -1;
    pinchActive_ = true;
    repaint();
    dragMode_ = DragMode::None;
    draggedNoteIndex_ = trimNoteIndex_ = -1;
    marqueeActive_ = false;
    const auto a = touches_.begin()->second, b = std::next(touches_.begin())->second;
    const auto centre = (a + b) * 0.5f;
    pinchSeparation_ = {std::abs(a.x - b.x), std::abs(a.y - b.y)};
    pinchSpan_ = viewEndFrac_ - viewStartFrac_;
    pinchRows_ = highMidi_ - lowMidi_ + 1;
    pinchAnchor_ = viewStartFrac_ + pinchSpan_ * centre.x / juce::jmax(1, getWidth());
    pinchMidi_ = yToMidi(centre.y);
}

void ApexTunePitchTraceComponent::updatePinch()
{
    if (touches_.size() != 2) return;
    const auto a = touches_.begin()->second, b = std::next(touches_.begin())->second;
    const auto centre = (a + b) * 0.5f;
    // Near-coincident fingers on one axis must not magnify jitter on that axis.
    const auto ratio = [](float initial, float current, float other)
    {
        if (initial < std::max(18.f, other*.20f) || std::abs(current-initial)<3.f) return 1.f;
        return initial / juce::jmax(8.f, current);
    };
    const auto sep=pinchSeparation_;
    const double span = juce::jlimit(minimumSpan(), 1., pinchSpan_*ratio(sep.x,std::abs(a.x-b.x),sep.y));
    setTimeWindow(pinchAnchor_-span*centre.x/juce::jmax(1,getWidth()),span);
    const int rows = juce::jlimit(minimumRows,128,juce::roundToInt(pinchRows_*ratio(sep.y,std::abs(a.y-b.y),sep.x)));
    const float y=juce::jlimit(0.f,1.f,(centre.y-rulerHeight)/juce::jmax(1,getHeight()-rulerHeight));
    setPitchWindow(pinchMidi_+.5f-(1.f-y)*rows,rows);
}

void ApexTunePitchTraceComponent::zoomTime(float factor)
{
    panGlide_.stop();
    const double previous = viewEndFrac_ - viewStartFrac_;
    double anchor = (viewStartFrac_ + viewEndFrac_) * .5;
    if (sourceLen_ > 0 && state_ && juce::isPositiveAndBelow(selectedNoteIndex_, (int)state_->notes.size()))
    {
        const auto& note = state_->notes[(size_t)selectedNoteIndex_];
        const double centre = axisFraction(note.startSample+(note.endSample-note.startSample)/2);
        if (centre >= viewStartFrac_ && centre <= viewEndFrac_) anchor = centre;
    }
    const double relative = (anchor-viewStartFrac_)/std::max(1.e-10,previous);
    const double span = juce::jlimit(minimumSpan(), 1., previous * factor);
    setTimeWindow(anchor - span * relative,span);
    repaint();
}

bool ApexTunePitchTraceComponent::isInScale(int midi) const noexcept
{
    return ApexScaleSnapCore::contains(scaleMask_, midi);
}

void ApexTunePitchTraceComponent::paint (juce::Graphics& g)
{
    g.fillAll (Col::VocalTune::background());

    const float w = (float) getWidth();
    const float h = (float) getHeight();
    if (w <= 0.0f || h <= 0.0f) return;

    // Read the project tonic even when the keyboard is too dense for every label.
    const int tonic=scaleType_.equalsIgnoreCase("Chromatic") ? -1 :
        ApexScaleSnapCore::pitchClassFromRoot(scaleRoot_);
    const float rowHeight=(h-rulerHeight)/juce::jmax(1,highMidi_-lowMidi_+1);
    // 1. Scale grid lines.
    // -------------------------------------------------------------------------
    const int lastRow = highMidi_ + (rowOffset_ > 0.f ? 1 : 0);
    for (int midi = lowMidi_; midi <= lastRow; ++midi)
    {
        const float y      = midiToY ((float) midi);
        const int   pc     = ((midi % 12) + 12) % 12;
        const bool  octave = (pc == 0);
        const bool  inScale = isInScale(midi);

        juce::Colour col;
        if (pc==tonic && rowHeight>=1.5f)
        {
            g.setColour(juce::Colour(0x1026cfc7));
            g.fillRect(0.f,y-rowHeight*.5f,w,rowHeight);
            col=juce::Colour(0xff345054);
        }
        else if (octave)   col = Col::VocalTune::scaleLineOctave();
        else if (inScale)  col = Col::VocalTune::scaleLine();
        else               col = Col::VocalTune::scaleLine().withAlpha (0.25f);

        g.setColour (col);
        g.drawHorizontalLine ((int) y, 0.0f, w);
    }

    // -------------------------------------------------------------------------
    if (paintOtherTakes_) paintOtherTakes_(g,false);
    paintNotes(g);
    paintEditGuide(g);
    paintRuler(g);
    if (playheadSample_ >= 0 && sourceLen_ > 0)
    {
        const float x = rulerSampleX (playheadSample_);
        if (x >= 0.0f && x <= w)
        {
            g.setColour (Col::VocalTune::playhead());
            g.drawVerticalLine ((int) std::round (x), 0.0f, h);
        }
    }

    if (marqueeActive_)
    {
        const juce::Rectangle<float> marquee = juce::Rectangle<float>::leftTopRightBottom (
            juce::jmin (marqueeStart_.x, marqueeCurrent_.x),
            juce::jmin (marqueeStart_.y, marqueeCurrent_.y),
            juce::jmax (marqueeStart_.x, marqueeCurrent_.x),
            juce::jmax (marqueeStart_.y, marqueeCurrent_.y));
        g.setColour (Col::VocalTune::noteSelectedRing().withAlpha (0.12f));
        g.fillRect (marquee);
        g.setColour (Col::VocalTune::noteSelectedRing().withAlpha (0.65f));
        g.drawRect (marquee, 1.0f);
    }

    // Visible horizontal scrollbar / zoom locator
    const auto thumb = getScrollbarThumbBounds();
    g.setColour (Col::VocalTune::panelDivider().withAlpha (0.45f));
    g.fillRoundedRectangle (juce::Rectangle<float> (0.0f, thumb.getY(), w, thumb.getHeight()), 3.0f);
    g.setColour(juce::Colour(0xff998ead));
    g.fillRoundedRectangle(thumb.reduced(0.f,1.5f),3.0f);

    if (renderInProgress_)
    {
        const juce::Rectangle<float> badge (w - 126.0f, 8.0f, 118.0f, 22.0f);
        g.setColour (Col::VocalTune::toolbarBg().withAlpha (0.88f));
        g.fillRoundedRectangle (badge, 5.0f);
        g.setColour (Col::VocalTune::noteSlight());
        g.drawRoundedRectangle (badge, 5.0f, 1.0f);
        g.setColour (Col::VocalTune::text());
        g.setFont (juce::Font (12.0f, juce::Font::plain));
        g.drawText ("Rendering...", badge, juce::Justification::centred, false);
    }
}

// -----------------------------------------------------------------------------
void ApexTunePitchTraceComponent::cancelEditGesture()
{
    panGlide_.stop();
    holdRipple_.cancel();
    holdCandidate_ = false;
    eraserDown_ = false;
    pinchActive_ = marqueeActive_ = dragUndoStarted_ = false;
    touches_.clear();
    pendingTouch_ = allowTouchDoubleClick_ = false;
    dragMode_ = DragMode::None;
    tappedNote_ = pendingTouchTrim_ = draggedNoteIndex_ = trimNoteIndex_ = -1;
}

void ApexTunePitchTraceComponent::visibilityChanged()
{
    if (!isShowing()) cancelEditGesture();
}

// Empty contours get light insertion handles, never stored in the project.
// Keep them fixed to the note, not to the viewport, through pan and pinch.
template<class Visitor>
void ApexTunePitchTraceComponent::visitCurvePoints(size_t index, Visitor&& visit) const
{
    const auto& n=state_->notes[index];
    if (!n.voiced || n.endSample<=n.startSample+1) return;
    const float a=sampleToX(n.startSample), b=sampleToX(n.endSample);
    if (std::min(a,b)>getWidth() || std::max(a,b)<0.f) return;
    const auto point=[&](int64_t sample,bool real)
    {
        if (trackSeconds_>0 && (sample<rulerMap_.sourceBegin || sample>rulerMap_.sourceEnd)) return;
        const auto x=sampleToX(sample);
        if (x<0 || x>getWidth()) return;
        const auto y=contourY(index,sample);
        if (y>=rulerHeight && y<getHeight()-11) visit(sample,juce::Point<float>{x,y},real);
    };
    if (n.pitchAnchors.empty())
    {
        const float width=std::abs(a-b);
        if (width<44.f && (int)index!=selectedNoteIndex_) return;
        const int pieces=width>=160.f && n.endSample-n.startSample>=4 ? 4 : 2;
        for (int j=1;j<pieces;++j)
            point(n.startSample+(n.endSample-n.startSample)*j/pieces,false);
        return;
    }
    const auto l=xToSample(0.f), r=xToSample((float)getWidth());
    const auto last=std::min(n.endSample,std::max(l,r));
    for (auto it=n.pitchAnchors.lower_bound(std::max(n.startSample,std::min(l,r)));
         it!=n.pitchAnchors.end() && it->first<=last; ++it)
        point(it->first,true);
}

int ApexTunePitchTraceComponent::nearestCurvePoint(juce::Point<float> p,bool touch,int64_t& sample) const
{
    int best=-1;
    float radius=touch ? 23.f : 10.f;
    for (size_t i=0;i<state_->notes.size();++i)
        visitCurvePoints(i,[&](int64_t s,juce::Point<float> centre,bool real)
        {
            const float d=p.getDistanceFrom(centre);
            // Insertion handles should not steal touches on nearby real anchors.
            const float cost=d+(real ? 0.f : (touch ? 6.f : 2.f));
            if (cost<radius) { radius=cost; best=(int)i; sample=s; }
        });
    return best;
}

void ApexTunePitchTraceComponent::editCurvePoint(int index,int64_t sample,bool remove)
{
    if (!state_ || !juce::isPositiveAndBelow(index,(int)state_->notes.size())) return;
    auto& points=state_->notes[(size_t)index].pitchAnchors;
    const auto it=points.find(sample);
    if (it==points.end() || (!remove && it->second==0.f)) return;
    if (onNoteEditStarted) onNoteEditStarted();
    if (remove) points.erase(it); else it->second=0.f;
    if (onNoteEdited) onNoteEdited();
    repaint();
}

void ApexTunePitchTraceComponent::showPointOptions(int index,int64_t sample,juce::Point<int> at)
{
    if (!state_ || !juce::isPositiveAndBelow(index,(int)state_->notes.size())) return;
    const auto& note=state_->notes[(size_t)index];
    if (!note.pitchAnchors.count(sample)) return;
    juce::PopupMenu menu;
    menu.addItem(1,"Reset to 0 ct",note.contourOffsetAt(sample)!=0.f);
    menu.addItem(2,"Delete point");
    juce::Component::SafePointer<ApexTunePitchTraceComponent> safe(this);
    DAW::ApexRadialContextMenu::show(std::move(menu),this,at,
        [safe,clip=state_,id=note.noteId,index,sample](int action)
        {
            if (!safe || !clip || safe->state_!=clip || safe->tool_!=Tool::contour
                || !juce::isPositiveAndBelow(index,(int)clip->notes.size())
                || clip->notes[(size_t)index].noteId!=id) return;
            if (action==1 || action==2) safe->editCurvePoint(index,sample,action==2);
        },"Curve",getParentComponent());
}

namespace
{
    // Each neighbouring take paints into the same roll. Read its own playback
    // state on each paint, keeping the selection and edit handles legible in OFF.
    juce::Colour offInk()   { return juce::Colour(0xffd0cfd8); }
    juce::Colour offTrace() { return juce::Colour(0xffada9bf); }
}

void ApexTunePitchTraceComponent::paintEditGuide(juce::Graphics& g)
{
    const bool trim=dragMode_==DragMode::TrimLeft || dragMode_==DragMode::TrimRight;
    const int index=trim ? trimNoteIndex_ : draggedNoteIndex_;
    if (!state_ || !juce::isPositiveAndBelow(index,(int)state_->notes.size())
        || (!trim && dragMode_!=DragMode::Shape && dragMode_!=DragMode::NotePitch && dragMode_!=DragMode::NoteTime)) return;
    const auto& n=state_->notes[(size_t)index];
    const float w=(float)getWidth(), bottom=(float)getHeight()-12.f, top=(float)rulerHeight+2.f;
    if (w<108.f || bottom<top+25.f) return;
    const bool curve=tool_==Tool::contour;
    const bool time=trim || dragMode_==DragMode::NoteTime;
    const auto sample=curve ? anchorSample_ : dragMode_==DragMode::TrimRight ? n.endSample
        : time ? n.startSample : n.startSample+(n.endSample-n.startSample)/2;
    const float x=juce::jlimit(0.f,w,sampleToX(sample));
    const float y=juce::jlimit(top,bottom,curve ? contourY((size_t)index,sample) : midiToY(n.targetMidi));
    const auto colour=state_->bypassed ? offInk() : curve ? Col::VocalTune::pitchTrace() : juce::Colour(0xffffa9d9);
    g.setColour(colour.withAlpha(.45f));
    if (curve || time) g.drawLine(x,top,x,bottom,1.f);
    if (!time) g.drawLine(0.f,y,w,y,1.f);

    const double rate=trackSeconds_>0 ? projectRate()*rulerMap_.sourcePerSample : sourceSr_;
    const double seconds=rulerMap_.length>0
        ? rulerStartSeconds_+(rulerMap_.toProject(sample,true)-rulerMap_.projectStart)*rulerDuration_/rulerMap_.length
        : sample/std::max(1.,sourceSr_);
    const int midi=juce::roundToInt(n.targetMidi);
    const int cents=juce::roundToInt(100.f*(curve ? n.contourOffsetAt(sample) : n.targetMidi-midi));
    const auto delta=juce::String(cents>0 ? "+" : "")+juce::String(cents)+" ct";
    const auto stamp=juce::String(seconds,3)+" s";
    const auto duration=juce::String(juce::roundToInt((n.endSample-n.startSample)*1000./std::max(1.,rate)))+" ms";
    const auto label=curve ? stamp+"    "+delta
        : time ? stamp+"    "+duration
        : tool_==Tool::drift ? "Drift   "+juce::String(juce::roundToInt(n.driftAmount*100))+"%"
        : tool_==Tool::modulation ? "Vibrato   "+juce::String(juce::roundToInt(n.modulationAmount*100))+"%"
        : juce::MidiMessage::getMidiNoteName(juce::jlimit(0,127,midi),true,true,4)+"   "+delta+"   "+duration;
    const float width=std::min(w-4.f,158.f);
    const float bx=juce::jlimit(2.f,w-width-2.f,x>width+30.f ? x-width-30.f : x+30.f);
    const float by=juce::jlimit(top,bottom-24.f,y>=top+57.f ? y-57.f : y+33.f);
    const juce::Rectangle<float> badge(bx,by,width,24.f);
    g.setColour(juce::Colour(0xf5141222));
    g.fillRoundedRectangle(badge,7.f);
    g.setColour(colour);
    g.drawRoundedRectangle(badge,7.f,1.f);
    g.setFont(juce::FontOptions(12.f,juce::Font::bold));
    g.drawFittedText(label,badge.reduced(5.f,0.f).toNearestInt(),juce::Justification::centred,1,.8f);
}

void ApexTunePitchTraceComponent::paintNotes(juce::Graphics& g)
{
    const float w=(float)getWidth(), h=(float)getHeight();
    juce::Graphics::ScopedSaveState clip(g);
    if (trackSeconds_>0)
    {
        const auto a=sampleToX(rulerMap_.sourceBegin), b=sampleToX(rulerMap_.sourceEnd);
        if (!g.reduceClipRegion(juce::Rectangle<float>(std::min(a,b),(float)rulerHeight,std::abs(b-a),
                                                        std::max(0.f,h-rulerHeight)).getSmallestIntegerContainer())) return;
    }
    // 4. Note blocks (color-coded by detected deviation, sibilant tint,
    //    selected ring).
    // -------------------------------------------------------------------------
    if (state_ != nullptr)
    {
        const bool off = state_->bypassed;
        // Pitch transition curves between adjacent notes.
        for (size_t i = 1; i < state_->notes.size(); ++i)
        {
            const auto& a = state_->notes[i - 1];
            const auto& b = state_->notes[i];
            if (! a.voiced || ! b.voiced) continue;
            const int64_t gap = b.startSample - a.endSample;
            if (gap < 0 || gap > (int64_t) (sourceSr_ * 0.25)) continue;
            const float x1 = sampleToX (a.endSample);
            const float y1 = midiToY (a.targetMidi);
            const float x2 = sampleToX (b.startSample);
            const float y2 = midiToY (b.targetMidi);
            if (std::max(x1,x2)<-1.f || std::min(x1,x2)>w+1.f) continue;
            juce::Path transition;
            transition.startNewSubPath (x1, y1);
            transition.cubicTo (x1 + (x2 - x1) * 0.35f, y1,
                                x1 + (x2 - x1) * 0.65f, y2,
                                x2, y2);
            g.setColour (off ? offTrace().withAlpha(.35f) : Col::VocalTune::targetLine().withAlpha (0.50f));
            g.strokePath (transition, juce::PathStrokeType (1.0f));
        }

        const auto leftSample = xToSample(0), rightSample = xToSample(w);
        const auto firstSample = std::min(leftSample,rightSample);
        const auto lastSample = std::max(leftSample,rightSample);
        for (size_t i = 0; i < state_->notes.size(); ++i)
        {
            const auto& n = state_->notes[i];
            if (!n.voiced || n.endSample <= firstSample || n.startSample >= lastSample) continue;

            const float startX = sampleToX(n.startSample), endX = sampleToX(n.endSample);
            const float x1 = std::min(startX,endX);
            const float x2 = std::max(startX,endX);
            const float ytop = midiToY ((float) n.targetMidi + 0.5f);
            const float ybot = midiToY ((float) n.targetMidi - 0.5f);
            const juce::Rectangle<float> rect (x1, ytop,
                                               juce::jmax (1.0f, x2 - x1),
                                               juce::jmax (1.0f, ybot - ytop));

            const bool selected = noteIndexSelected ((int) i);
            const auto reading = readingFor(n);
            g.setColour(off ? juce::Colour(0xff444450) : Col::VocalTune::noteFill(reading.inScale,reading.offset()));
            const float corner = juce::jmin(7.f, rect.getHeight() * .45f);
            g.fillRoundedRectangle(rect, corner);
            if (sourceLen_ > 0 && rect.getBottom() >= 0 && rect.getY() < h)
            {
                const float centre = rect.getCentreY(), radius = .45f * rect.getHeight();
                g.setColour(juce::Colours::white.withAlpha(off ? .085f : .14f));
                for (int x = std::max(0, (int)x1); x < std::min(getWidth(), (int)std::ceil(x2)); x += 2)
                {
                    const auto a=xToSample((float)x), b=xToSample((float)x+2);
                    const auto peak=peaksBetween(std::max(n.startSample,std::min(a,b)),std::min(n.endSample,std::max(a,b)));
                    g.drawVerticalLine(x, centre - radius * juce::jlimit(0.f,1.f,peak.second),
                                          centre - radius * juce::jlimit(-1.f,0.f,peak.first));
                }
            }

            // A short underline also identifies exceptions without relying on hue.
            if (!reading.inScale && rect.getWidth() > 6.f && rect.getHeight() > 7.f)
            {
                g.setColour(off ? offInk() : juce::Colour(0xffffe3e8));
                g.fillRoundedRectangle(rect.getX()+2.f,rect.getBottom()-3.f,
                                       juce::jmin(12.f,rect.getWidth()-4.f),1.5f,.75f);
            }

            if (reading.offset() && rect.getWidth()>=15.f && rect.getHeight()>=10.f)
            {
                const float x=rect.getRight()-8.f, y=rect.getCentreY();
                const float d=reading.cents>0 ? 2.f : -2.f;
                g.setColour(off ? offInk() : juce::Colour(0xfffff2d6));
                g.drawLine(x-3.5f,y+d,x,y-d,1.7f);
                g.drawLine(x,y-d,x+3.5f,y+d,1.7f);
            }
            if (rect.getWidth() >= 58 && rect.getHeight() >= 27)
            {
                g.setColour(off ? offInk() : juce::Colours::white.withAlpha(.90f));
                g.setFont(juce::FontOptions(10.f, juce::Font::bold));
                const auto label = juce::MidiMessage::getMidiNoteName(
                    juce::jlimit(0, 127, reading.midi), true, true, 4);
                auto textBox=rect.getIntersection(juce::Rectangle<float>(0.f,0.f,w,h)).reduced(6.f,1.f).removeFromTop(12.f);
                juce::String detail=label;
                if (textBox.getWidth() >= 104.f && rect.getHeight()>=38.f && sourceSr_>0)
                {
                    const double rate=trackSeconds_>0 ? projectRate()*rulerMap_.sourcePerSample : sourceSr_;
                    detail += "   " + juce::String(juce::roundToInt((n.endSample-n.startSample)*1000./rate)) + " ms";
                    if (textBox.getWidth()>=155.f)
                        detail += juce::String(reading.cents>0 ? "   +" : "   ") + juce::String(reading.cents) + " ct";
                }
                if (textBox.getWidth()>26.f) g.drawText(detail,textBox,juce::Justification::centredLeft,false);
            }

            const bool primary = selected && (int)i == selectedNoteIndex_;
            g.setColour(primary ? (off ? offInk() : Col::VocalTune::noteSelectedRing())
                                : selected ? (off ? offTrace() : juce::Colour(0xffe2c8fa))
                                           : Col::VocalTune::noteOutline());
            g.drawRoundedRectangle(rect.reduced(.5f), corner, primary ? 2.f : 1.f);

            paintContour(g, i, n);

            if (primary && tool_ == Tool::pitch && rect.getWidth() >= 23)
            {
                g.setColour(off ? offTrace() : juce::Colours::white.withAlpha(.74f));
                const float grip = std::min(8.f, rect.getHeight()*.5f);
                for (auto x : {rect.getX()+3.f, rect.getRight()-4.f})
                    g.fillRoundedRectangle(x, rect.getCentreY()-grip*.5f, 1.5f, grip, .75f);
            }
        }
        // Place handles above neighbouring note blocks, including when analysis
        // has gaps. Hit-testing shares these exact source samples and centres.
        if (tool_ == Tool::contour && !boxSelection_)
            for (size_t i=0; i<state_->notes.size(); ++i)
                visitCurvePoints(i, [&](int64_t sample, juce::Point<float> p, bool real)
                {
                    const bool active = dragMode_==DragMode::Shape && draggedNoteIndex_==(int)i && sample==anchorSample_;
                    const float radius=active ? 9.f : real ? 6.8f : 5.5f;
                    const auto ring=juce::Rectangle<float>(2*radius,2*radius).withCentre(p);
                    const auto ink=off ? (active ? offInk() : offTrace())
                                       : (active ? juce::Colours::white : Col::VocalTune::pitchTrace());
                    g.setColour(ink.withAlpha(active ? .28f : .13f));
                    g.fillEllipse(ring.expanded(active ? 6.f : 3.f));
                    g.setColour(juce::Colour(0xff151426));
                    g.fillEllipse(ring);
                    g.setColour(ink);
                    g.drawEllipse(ring,real ? 2.f : 1.5f);
                    if (real) g.fillEllipse(ring.reduced(radius*.56f));
                    else
                    {
                        g.drawLine(p.x-2.5f,p.y,p.x+2.5f,p.y,1.25f);
                        g.drawLine(p.x,p.y-2.5f,p.x,p.y+2.5f,1.25f);
                    }
                });
    }

}

void ApexTunePitchTraceComponent::paintContour(juce::Graphics& g, size_t index, const ApexTuneNote& note)
{
    if (!analysis_ || analysis_->frames.empty() || analysis_->hopSamples <= 0 || analysis_->sampleRate <= 0) return;
    const int hop = analysis_->hopSamples;
    const int first = juce::jlimit(0, (int)analysis_->frames.size(), (int)(note.startSample / hop));
    const int end = juce::jlimit(first, (int)analysis_->frames.size(), (int)((note.endSample + hop - 1) / hop));
    if (first == end) return;
    if (contours_.size() <= index) contours_.resize(index + 1);
    auto& contour = contours_[index];
    if (contour.start != note.startSample || contour.end != note.endSample || contour.median != note.detectedMidi)
    {
        contour.start = note.startSample;
        contour.end = note.endSample;
        contour.median = note.detectedMidi;
        contour.drift.resize((size_t)(end - first));
        const float alpha = std::exp(-juce::MathConstants<float>::twoPi * 4.f * hop / analysis_->sampleRate);
        float prior = 0;
        for (int i = first; i < end; ++i)
        {
            const auto& frame = analysis_->frames[(size_t)i];
            const float offset = frame.voiced && frame.f0Hz >= 30.f ? hzToMidi(frame.f0Hz) - note.detectedMidi : 0.f;
            prior = i == first ? offset : alpha * prior + (1.f - alpha) * offset;
            contour.drift[(size_t)(i - first)] = prior;
        }
    }
    const auto a=xToSample(0), b=xToSample((float)getWidth());
    const int left = std::max(first,(int)(std::min(a,b)/hop)-1);
    const int right = std::min(end,(int)(std::max(a,b)/hop)+2);
    juce::Path path;
    bool connected = false;
    float previousX = -2.f;
    for (int i = left; i < right; ++i)
    {
        const auto& frame = analysis_->frames[(size_t)i];
        if (!frame.voiced || frame.f0Hz < 30.f) { connected = false; continue; }
        const auto sample=std::max(note.startSample,(int64_t)i*hop);
        const float x = sampleToX(sample);
        if (connected && std::abs(x-previousX) < 1.f && i + 1 < right) continue;
        const float y = contourY(index,sample);
        if (connected) path.lineTo(x,y); else path.startNewSubPath(x,y);
        // A single analysis hop can span hundreds of pixels at fine zoom.
        // Include exact envelope knots between hops so the trace stays on the grip.
        if (!note.pitchAnchors.empty() && i+1<end)
        {
            const auto next=(int64_t)(i+1)*hop;
            for (auto it=note.pitchAnchors.upper_bound(sample);
                 it!=note.pitchAnchors.end() && it->first<next; ++it)
                path.lineTo(sampleToX(it->first),contourY(index,it->first));
        }
        connected = true;
        previousX = x;
    }
    if (!::DAW::graphics::isLite())
    {
        g.setColour(juce::Colour(0xff201525).withAlpha(.8f));
        g.strokePath(path, juce::PathStrokeType(3.1f, juce::PathStrokeType::curved));
    }
    g.setColour(state_->bypassed ? offTrace() : Col::VocalTune::pitchTrace());
    g.strokePath(path, juce::PathStrokeType(1.7f, juce::PathStrokeType::curved));

}

float ApexTunePitchTraceComponent::contourY(size_t index, int64_t sample) const
{
    const auto& n = state_->notes[index];
    if (analysis_ && analysis_->hopSamples > 0)
    {
        const int frame = (int)(sample / analysis_->hopSamples);
        if (juce::isPositiveAndBelow(frame, (int)analysis_->frames.size()))
        {
            const auto& f = analysis_->frames[(size_t)frame];
            const int local = frame - (int)(n.startSample / analysis_->hopSamples);
            if (f.voiced && f.f0Hz >= 30.f)
            {
                const auto driftAt=[&](int j,float fallback)
                {
                    return index < contours_.size() && juce::isPositiveAndBelow(j,(int)contours_[index].drift.size())
                         ? contours_[index].drift[(size_t)j] : fallback;
                };
                float pitch=hzToMidi(f.f0Hz);
                float drift=driftAt(local,pitch-n.detectedMidi);
                const auto hop=analysis_->hopSamples;
                if (sample%hop!=0 && frame+1<(int)analysis_->frames.size() && (int64_t)(frame+1)*hop<n.endSample)
                {
                    const auto& next=analysis_->frames[(size_t)(frame+1)];
                    if (next.voiced && next.f0Hz>=30.f)
                    {
                        const float mix=(float)(sample%hop)/hop;
                        const float nextPitch=hzToMidi(next.f0Hz);
                        pitch += mix*(nextPitch-pitch);
                        drift += mix*(driftAt(local+1,nextPitch-n.detectedMidi)-drift);
                    }
                }
                return midiToY(ApexPitchCurveCore::editedMidi(n,pitch,drift,sample));
            }
        }
    }
    return midiToY(n.targetMidi + n.contourOffsetAt(sample));
}

void ApexTunePitchTraceComponent::beginPan(juce::Point<float> at, bool touch)
{
    if (touch)
    {
        const double now = panGlide_.now();
        panGlide_.x.begin(0., now);
        panGlide_.y.begin(0., now);
    }
    dragMode_ = DragMode::Pan;
    panMoved_ = false;
    panOrigin_ = at;
    panStart_ = viewStartFrac_;
    panLow_ = lowMidi_ + rowOffset_;
}

void ApexTunePitchTraceComponent::panTo(juce::Point<float> at)
{
    const double span = viewEndFrac_ - viewStartFrac_;
    const int rows = highMidi_ - lowMidi_ + 1;
    const auto delta = at - panOrigin_;
    setTimeWindow(panStart_ - delta.x * span / juce::jmax(1,getWidth()),span);
    const auto height = juce::jmax(1, getHeight()-rulerHeight);
    setPitchWindow(panLow_ + delta.y * rows / height, rows);
    // Feed only applied movement. Even at deep zoom a clamped drag at a
    // pitch/time limit cannot acquire speed in the blocked direction.
    const double now = panGlide_.now();
    panGlide_.x.sample((viewStartFrac_ - panStart_) * getWidth() / span, now);
    panGlide_.y.sample(((double)lowMidi_ + rowOffset_ - panLow_) * height / rows, now);
}

void ApexTunePitchTraceComponent::continuePan(double now)
{
    if (!state_ || pinchActive_ || dragMode_ != DragMode::None || getWidth() <= 0 || getHeight() <= rulerHeight)
        return panGlide_.stop();
    const double span = viewEndFrac_ - viewStartFrac_;
    const int rows = highMidi_ - lowMidi_ + 1;
    if (span <= 0. || rows <= 0) return panGlide_.stop();
    if (panGlide_.x.active())
    {
        const double dx = getWidth() / span;
        const double next = panGlide_.x.advance((viewStartFrac_ - panStart_) * dx,
            -panStart_*dx, (1. - span - panStart_)*dx, now);
        setTimeWindow(panStart_ + next / dx, span);
        repaint();
    }
    if (panGlide_.y.active())
    {
        const double dy = double(getHeight()-rulerHeight) / rows;
        const double next = panGlide_.y.advance(((double)lowMidi_ + rowOffset_ - panLow_) * dy,
            -panLow_*dy, (128. - rows - panLow_)*dy, now);
        setPitchWindow(float(panLow_ + next / dy), rows);
    }
}

void ApexTunePitchTraceComponent::resized()
{
    if (!touches_.empty()) cancelEditGesture();
    else panGlide_.stop();
}

// -----------------------------------------------------------------------------
//  Mouse interaction.
// -----------------------------------------------------------------------------
void ApexTunePitchTraceComponent::paintWave(juce::Graphics& g)
{
    if (sourceAudio_ != nullptr)
    {
        g.setColour(state_ && state_->bypassed ? offTrace().withAlpha(.16f) : Col::VocalTune::waveform().withAlpha(.55f));
        for (int x = 0; x < getWidth(); x += 2)
        {
            if (!insideTake((float)x)) continue;
            const auto a=xToSample((float)x), b=xToSample((float)x+2);
            const auto peak=peaksBetween(std::min(a,b),std::max(a,b));
            g.drawVerticalLine(x, 23.f - 6.f * juce::jlimit(0.f, 1.f, peak.second),
                                  23.f - 6.f * juce::jlimit(-1.f, 0.f, peak.first));
        }
    }
}

void ApexTunePitchTraceComponent::paintRuler(juce::Graphics& g)
{
    g.setColour(juce::Colour(0xff1b192b));
    g.fillRect(0,0,getWidth(),rulerHeight);
    if (!sourceLen_ || sourceSr_ <= 0 || getWidth() <= 0) return;
    if (paintOtherTakes_) paintOtherTakes_(g,true);
    paintWave(g);
    const auto span = dragMode_ == DragMode::Ruler && rulerStart_ != rulerEnd_
        ? std::make_pair(std::min(rulerStart_,rulerEnd_),std::max(rulerStart_,rulerEnd_)) : loopRange_;
    if (span.second > span.first)
    {
        const auto x = rulerSampleX(span.first), end = rulerSampleX(span.second);
        g.setColour(juce::Colour(0xff594366)); g.fillRect(x,0.f,end-x,(float)rulerHeight);
        g.setColour(juce::Colour(0xffdb99dc)); g.fillRect(x,0.f,end-x,2.f);
    }
    const bool track=trackSeconds_>0;
    const double rate=track ? projectRate() : sourceSr_;
    const double start=rulerSampleAt(0)/rate, end=rulerSampleAt((float)getWidth())/rate;
    const double nominal = std::max(.0001, (end-start)*84.0/getWidth());
    const double decade = std::pow(10.0,std::floor(std::log10(nominal)));
    const double unit = nominal / decade;
    const double step = decade * (unit <= 1 ? 1 : unit <= 2 ? 2 : unit <= 5 ? 5 : 10);
    g.setColour(juce::Colour(0xff4b495f));
    for (double t=std::floor(start/step)*step; t<end; t+=step)
        for (int i=1;i<4;++i)
        {
            const int x=juce::roundToInt(rulerSampleX(std::llround((t+step*i*.25)*rate)));
            if (x>=0 && x<getWidth()) g.drawVerticalLine(x,rulerHeight-(i==2?5:3),rulerHeight);
        }
    g.setFont(juce::FontOptions(11.5f));
    for (double t = std::ceil(start/step)*step; t <= end; t += step)
    {
        const int x = juce::roundToInt(rulerSampleX(std::llround(t*rate)));
        g.setColour(juce::Colour(0xff777080)); g.drawVerticalLine(x,rulerHeight-7,rulerHeight);
        g.setColour(juce::Colour(0xffd7cedf));
        const double display = !track && rulerMap_.length > 0
            ? rulerStartSeconds_ + (rulerMap_.toProject(std::llround(t*sourceSr_),true)-rulerMap_.projectStart)
                * rulerDuration_/rulerMap_.length : t;
        const int decimals=step<.001 ? 4 : step<.01 ? 3 : (step<.1 || rulerMap_.length>0) ? 2 : step<1 ? 1 : 0;
        // Don't leave a truncated label at the viewport edge.
        const auto label=juce::String(display,decimals)+"s";
        if (x>=0 && x+4+label.length()*7<=getWidth())
            g.drawText(label,x+4,3,78,18,juce::Justification::centredLeft,false);
    }
    if (playheadSample_ >= 0)
    {
        const float x = rulerSampleX(playheadSample_);
        if (x >= 0.f && x <= getWidth())
        {
            g.setColour(Col::VocalTune::playhead());
            juce::Path marker;
            marker.addTriangle(x - 6.f, 0.f, x + 6.f, 0.f, x, 9.f);
            g.fillPath(marker);
        }
    }
}

void ApexTunePitchTraceComponent::toggleLoop()
{
    if (!onLoop || !sourceLen_) return;
    if (loopRange_.second > loopRange_.first) { onLoop({}); return; }
    int64_t a = sourceLen_, b = 0;
    if (state_) for (int index : selectedNoteIndices_)
        if (juce::isPositiveAndBelow(index, (int)state_->notes.size()))
        {
            const auto& n = state_->notes[(size_t)index];
            a = std::min(a,n.startSample); b = std::max(b,n.endSample);
        }
    if (a >= b) { a = rulerSampleAt(0); b = rulerSampleAt((float)getWidth()); }
    else if (trackSeconds_>0)
    {
        a=rulerMap_.toProject(a,true); b=rulerMap_.toProject(b,true);
        if (a>b) std::swap(a,b);
    }
    if (a < b) onLoop({a,b});
}

void ApexTunePitchTraceComponent::mouseDown (const juce::MouseEvent& e)
{
    if (state_ == nullptr || eraserDown_) return;
    if (!e.source.isTouch()) mouseMove(e);
    if (pointEraser_ && e.source.isPen() && canSwitchPencilTool())
    {
        panGlide_.stop();
        eraserDown_ = true;
        return;
    }

    if (e.source.isTouch())
    {
        if (touches_.empty() && dragMode_ != DragMode::None) return;
        if (!touchDown(e.source.getIndex(), e.position)) beginTouchPress(e);
        return;
    }
    if (!touches_.empty()) return;
    panGlide_.stop();
    beginPointerEdit(e, false);
}

void ApexTunePitchTraceComponent::beginTouchPress(const juce::MouseEvent& e)
{
    // A tap brakes a moving view. Continuing the same stroke can only pan.
    const bool braking = isGliding();
    panGlide_.stop();
    pendingTouch_ = allowTouchDoubleClick_ = false;
    if (braking)
    {
        beginPan(e.position, true);
        return;
    }

    // Let the second finger claim a pinch before changing the selection,
    // auditioning a note or opening an undo transaction. Navigation starts
    // immediately so the first motion sample is available for a fling.
    if (e.position.y >= rulerHeight
        && !getScrollbarThumbBounds().expanded(0.f, 7.f).contains(e.position))
    {
        const bool box = boxSelection_ || tool_ == Tool::select;
        const auto hit = findNoteAt(e.position, true);
        if (hit >= 0 || box || tool_ == Tool::contour)
        {
            pendingTouch_ = true;
            int64_t sample = 0;
            if (!box && tool_ != Tool::cut && (hit >= 0 || (tool_ == Tool::contour
                && insideTake(e.position.x) && nearestCurvePoint(e.position,true,sample) >= 0)))
                holdRipple_.begin(e, holdMs, holdSlop);
            return;
        }
    }
    beginPointerEdit(e, true);
}

void ApexTunePitchTraceComponent::beginPointerEdit(const juce::MouseEvent& e, bool touch)
{
    holdRipple_.cancel();
    holdCandidate_ = false;
    editStartSample_ = xToSample(e.position.x);
    lastEdgeStep_ = 0;
    tappedNote_ = pendingTouchTrim_ = -1;
    if (e.position.y < rulerHeight && sourceLen_ > 0)
    {
        dragMode_ = DragMode::Ruler;
        rulerStart_ = rulerEnd_ = rulerSampleAt(e.position.x);
        return;
    }
    const float touchMargin = touch ? 7.f : 0.f;
    if (getScrollbarThumbBounds().expanded(0.f, touchMargin).contains(e.position))
    {
        dragMode_ = DragMode::Scrollbar;
        scrollbarDragStartX_ = e.position.x;
        scrollbarDragStartViewStart_ = viewStartFrac_;
        scrollbarDragStartViewEnd_ = viewEndFrac_;
        return;
    }

    int64_t pointSample=0;
    const int pointNote=tool_==Tool::contour && !boxSelection_ && insideTake(e.position.x)
        ? nearestCurvePoint(e.position,touch,pointSample) : -1;
    const int hitNote = pointNote>=0 ? pointNote : findNoteAt(e.position, touch);
    if (e.mods.isPopupMenu() && hitNote >= 0)
    {
        if (!noteIndexSelected(hitNote)) selectSingleNote(hitNote);
        if (onNoteSelected) onNoteSelected(hitNote);
        if (pointNote>=0 && state_->notes[(size_t)pointNote].pitchAnchors.count(pointSample))
            showPointOptions(pointNote,pointSample,e.getScreenPosition());
        else if (onNoteOptions) onNoteOptions(e.getScreenPosition());
        return;
    }
    if (e.mods.isMiddleButtonDown() || (!boxSelection_ && (tool_ == Tool::pan
        || (tool_ != Tool::select && hitNote < 0 && (tool_ != Tool::contour || !insideTake(e.position.x))))))
    {
        // With no editing wedge selected, dragging any note navigates.
        // A stationary hold can still bring back the note wheel.
        if (tool_ == Tool::pan && hitNote >= 0 && !e.mods.isMiddleButtonDown())
        {
            tappedNote_ = hitNote;
            holdCandidate_ = touch;
        }
        beginPan(e.position, touch);
        return;
    }
    if (boxSelection_ || tool_ == Tool::select)
    {
        dragMode_ = DragMode::Marquee;
        marqueeActive_ = true;
        marqueeStart_ = marqueeCurrent_ = e.position;
        const int hit = hitNote;
        if (hit >= 0) selectSingleNote(hit); else clearSelection();
        if (onNoteSelected) onNoteSelected(selectedNoteIndex_);
        repaint();
        return;
    }
    tappedNote_ = hitNote;
    const auto startHold = [&]
    {
        holdCandidate_ = true;
        if (touch && !pendingTouch_) holdRipple_.begin(e,holdMs,holdSlop);
    };
    if (hitNote>=0 && tool_!=Tool::contour && tool_!=Tool::cut && touch) startHold();
    if (tool_ == Tool::contour)
    {
        const auto underFinger = xToSample(e.position.x);
        int idx = hitNote;
        float nearest = pointNote>=0 ? 0.f : touch ? 23.f : 14.f;
        for (size_t i = 0; i < state_->notes.size(); ++i)
        {
            const auto& n = state_->notes[i];
            if (!n.voiced || underFinger < n.startSample || underFinger >= n.endSample) continue;
            const float d = std::abs(e.position.y - contourY(i, underFinger));
            if (d < nearest) { nearest = d; idx = (int)i; }
        }
        if (idx >= 0)
        {
            auto& n = state_->notes[(size_t)idx];
            if (n.endSample <= n.startSample + 1) return;
            selectSingleNote(idx);
            if (onNoteSelected) onNoteSelected(idx);
            anchorSample_ = juce::jlimit(n.startSample+1, n.endSample-1, underFinger);
            if (pointNote>=0) anchorSample_=pointSample;
            tappedNote_=idx;
            startHold();
            anchorStart_ = anchorSample_;
            anchorExists_ = n.pitchAnchors.count(anchorStart_) != 0;
            const auto after = n.pitchAnchors.upper_bound(anchorStart_);
            const auto at = n.pitchAnchors.lower_bound(anchorStart_);
            anchorMin_ = at == n.pitchAnchors.begin() ? n.startSample+1 : std::max(n.startSample+1, std::prev(at)->first+1);
            anchorMax_ = after == n.pitchAnchors.end() ? n.endSample-1 : std::min(n.endSample-1, after->first-1);
            if (!anchorExists_)
            {
                const auto span = std::max<int64_t>(1, std::min<int64_t>((n.endSample-n.startSample)/2, std::llround(sourceSr_*.145)));
                anchorMin_ = std::max(anchorMin_, anchorStart_-span+1);
                anchorMax_ = std::min(anchorMax_, anchorStart_+span-1);
            }
            anchorOffset_ = n.contourOffsetAt(anchorStart_);
            draggedNoteIndex_ = idx;
            dragMode_ = DragMode::Shape;
            dragUndoStarted_ = false;
            panOrigin_ = e.position;
            repaint();
            return;
        }
        beginPan(e.position, touch);
        return;
    }
    if (tool_ == Tool::cut || tool_ == Tool::modulation || tool_ == Tool::drift)
    {
        const int hit = hitNote;
        if (hit < 0) { beginPan(e.position, touch); return; }
        if (!noteIndexSelected(hit)) selectSingleNote(hit);
        if (onNoteSelected) onNoteSelected(hit);
        if (tool_ == Tool::cut)
        {
            auto& left = state_->notes[(size_t)hit];
            const auto cut = xToSample(e.position.x);
            if (cut - left.startSample < 8 || left.endSample - cut < 8) return;
            draggedNoteIndex_ = hit;
            dragMode_ = DragMode::Cut;
            return;
        }
        draggedNoteIndex_=hit;
        initialShape_.clear();
        for (int idx : selectedNoteIndices_)
        {
            const auto& n = state_->notes[(size_t)idx];
            initialShape_.push_back(tool_ == Tool::drift ? n.driftAmount : n.modulationAmount);
        }
        panOrigin_ = e.position;
        dragUndoStarted_ = false;
        dragMode_ = DragMode::Shape;
        return;
    }
    // ---- Edge trim takes priority over pitch dragging ----
    bool isLeft = false;
    const int edgeIdx = findEdgeAt (e.position, isLeft);
    if (touch && hitNote >= 0)
    {
        const auto& n = state_->notes[(size_t)hitNote];
        const float x1 = sampleToX(n.startSample), x2 = sampleToX(n.endSample);
        const float left = std::abs(e.position.x-x1), right = std::abs(e.position.x-x2);
        if (std::min(left,right) <= 12.f)
        {
            pendingTouchTrim_ = hitNote;
            pendingLeft_ = left < right;
        }
    }
    else if (edgeIdx >= 0)
    {
        dragMode_      = isLeft ? DragMode::TrimLeft : DragMode::TrimRight;
        trimNoteIndex_ = edgeIdx;
        trimOrigStart_ = state_->notes[(size_t) edgeIdx].startSample;
        trimOrigEnd_   = state_->notes[(size_t) edgeIdx].endSample;
        trimStartX_    = e.position.x;
        selectSingleNote (edgeIdx);
        if (onNoteSelected) onNoteSelected (selectedNoteIndex_);
        repaint();
        return;
    }

    const int idx = hitNote;
    if (idx < 0)
    {
        dragMode_ = DragMode::Marquee;
        marqueeActive_ = true;
        marqueeStart_ = e.position;
        marqueeCurrent_ = e.position;
        if (! (e.mods.isCommandDown() || e.mods.isCtrlDown() || e.mods.isShiftDown()))
            clearSelection();
        if (onNoteSelected) onNoteSelected (selectedNoteIndex_);
        repaint();
        return;
    }

    dragMode_ = e.mods.isAltDown() ? DragMode::NoteTime : DragMode::NotePitch;
    if (e.mods.isCommandDown() || e.mods.isCtrlDown())
        toggleNoteSelection (idx);
    else if (e.mods.isShiftDown() && selectedNoteIndex_ >= 0)
    {
        const int a = juce::jmin (selectedNoteIndex_, idx);
        const int b = juce::jmax (selectedNoteIndex_, idx);
        selectedNoteIndices_.clear();
        for (int i = a; i <= b; ++i) selectedNoteIndices_.push_back (i);
        selectedNoteIndex_ = idx;
    }
    else if (! noteIndexSelected (idx))
        selectSingleNote (idx);

    if (dragMode_ == DragMode::NotePitch && onAudition) onAudition(state_->notes[(size_t) idx], true);
    draggedNoteIndex_      = idx;
    dragStartTargetMidi_   = state_->notes[(size_t) idx].targetMidi;
    dragStartMouseMidi_    = yToMidi (e.position.y);
    dragUndoStarted_       = false;
    dragStartTargetMidis_.clear();
    dragStartNoteStarts_.clear();
    dragStartNoteEnds_.clear();
    for (int selected : selectedNoteIndices_)
        if (selected >= 0 && selected < (int) state_->notes.size())
        {
            dragStartTargetMidis_.push_back (state_->notes[(size_t) selected].targetMidi);
            dragStartNoteStarts_.push_back (state_->notes[(size_t) selected].startSample);
            dragStartNoteEnds_.push_back (state_->notes[(size_t) selected].endSample);
        }


    if (onNoteSelected) onNoteSelected (selectedNoteIndex_);
    repaint();
}

// -----------------------------------------------------------------------------
void ApexTunePitchTraceComponent::mouseDrag (const juce::MouseEvent& e)
{
    if (eraserDown_) return;
    if (e.source.isTouch() ? touchDrag(e.source.getIndex(), e.position) : !touches_.empty()) return;
    dragPointerEdit(e, e.source.isTouch());
}

void ApexTunePitchTraceComponent::scrollAtDragEdge(const juce::MouseEvent& e)
{
    if (pinchActive_ || e.getDistanceFromDragStart() < 5) return;
    const bool pitch = dragMode_ == DragMode::NotePitch;
    const bool time = dragMode_ == DragMode::NoteTime || dragMode_ == DragMode::TrimLeft || dragMode_ == DragMode::TrimRight;
    if (!pitch && !time) return;
    const auto now = juce::Time::getMillisecondCounterHiRes();
    if (now - lastEdgeStep_ < 48.) return;
    const auto edge = [](float pos, float begin, float end) {
        const float margin = juce::jmin(30.f, (end-begin)*.16f);
        if (margin <= 0) return 0.f;
        return juce::jlimit(-1.f,1.f,(pos-begin-margin)/margin)
             * (pos < begin+margin ? 1.f : 0.f)
             + juce::jlimit(0.f,1.f,(pos-end+margin)/margin);
    };
    const float x = edge(e.position.x, 0, (float)getWidth());
    const float y = edge(e.position.y, (float)rulerHeight, (float)getHeight()-8);
    if (x == 0 && y == 0) return;
    lastEdgeStep_ = now;
    beginDragAutoRepeat(50);
    const double span = viewEndFrac_ - viewStartFrac_;
    setTimeWindow(viewStartFrac_ + span*.032*x,span);
    const int rows = highMidi_ - lowMidi_ + 1;
    // At deep zoom a full row can occupy half of the viewport.
    const float step = juce::jmin(1.f,12.f*rows/juce::jmax(1,getHeight()-rulerHeight));
    if (y != 0.f) setPitchWindow(lowMidi_ + rowOffset_ - y*step, rows);
    repaint();
}

void ApexTunePitchTraceComponent::dragPointerEdit(const juce::MouseEvent& e, bool touch)
{
    if (pendingTouch_)
    {
        if (e.position.getDistanceFrom(e.mouseDownPosition) <= holdSlop) return;
        if (tool_ == Tool::cut && !boxSelection_)
            beginPan(e.mouseDownPosition, true);
        else
            beginPointerEdit(e.withNewPosition(e.mouseDownPosition), true);
        pendingTouch_ = false;
    }
    if (holdCandidate_)
    {
        if (e.position.getDistanceFrom(e.mouseDownPosition) <= (touch ? (float)holdSlop : 2.f)) return;
        holdCandidate_=false;
        holdRipple_.cancel();
    }
    if (pendingTouchTrim_ >= 0 && dragMode_ == DragMode::NotePitch && state_)
    {
        const auto movement = e.position - e.mouseDownPosition;
        if (std::max(std::abs(movement.x), std::abs(movement.y)) < 5.f) return;
        if (std::abs(movement.x) > 1.35f * std::abs(movement.y))
        {
            trimNoteIndex_ = pendingTouchTrim_;
            const auto& n = state_->notes[(size_t)trimNoteIndex_];
            trimOrigStart_ = n.startSample; trimOrigEnd_ = n.endSample;
            trimStartX_ = e.mouseDownPosition.x;
            dragMode_ = pendingLeft_ ? DragMode::TrimLeft : DragMode::TrimRight;
        }
        pendingTouchTrim_ = -1;
    }
    if (touch && dragMode_ == DragMode::NotePitch && !dragUndoStarted_)
    {
        const auto travel = e.position - e.mouseDownPosition;
        if (std::abs(travel.x) >= 8 && std::abs(travel.x) > 1.5f * std::abs(travel.y))
            dragMode_ = DragMode::NoteTime;
    }
    scrollAtDragEdge(e);
    if (dragMode_ == DragMode::Ruler)
    {
        if (std::abs(e.position.x-e.mouseDownPosition.x) >= 6.f) rulerEnd_ = rulerSampleAt(e.position.x);
        repaint();
        return;
    }
    if (dragMode_ == DragMode::Pan)
    {
        if (touch && !panMoved_ && e.position.getDistanceFrom(panOrigin_) <= 4.f) return;
        panMoved_ = true;
        panTo(e.position);
        return;
    }
    if (dragMode_ == DragMode::Shape && state_)
    {
        if (tool_ == Tool::contour && draggedNoteIndex_ >= 0)
        {
            auto& n = state_->notes[(size_t)draggedNoteIndex_];
            const float value = juce::jlimit(-12.f, 12.f, anchorOffset_ + yToMidi(e.position.y) - yToMidi(panOrigin_.y));
            const float dx = e.position.x - panOrigin_.x;
            const bool movable = anchorStart_ > n.startSample && anchorStart_ < n.endSample && anchorMin_ <= anchorMax_;
            const int64_t next = movable && std::abs(dx) > (touch ? 6.f : 2.f)
                ? juce::jlimit(anchorMin_, anchorMax_, anchorStart_ + xToSample(e.position.x) - xToSample(panOrigin_.x)) : anchorStart_;
            if (!dragUndoStarted_ && touch && e.position.getDistanceFrom(panOrigin_) < 4.f) return;
            if (next == anchorSample_ && std::abs(value - n.contourOffsetAt(anchorSample_)) < .005f) return;
            if (!dragUndoStarted_)
            {
                if (onNoteEditStarted) onNoteEditStarted();
                if (!anchorExists_)
                {
                    const float left = n.contourOffsetAt(anchorMin_-1), right = n.contourOffsetAt(anchorMax_+1);
                    n.pitchAnchors.emplace(anchorMin_-1, left);
                    n.pitchAnchors.emplace(anchorMax_+1, right);
                }
            }
            dragUndoStarted_ = true;
            if (anchorSample_ != next) n.pitchAnchors.erase(anchorSample_);
            anchorSample_ = next;
            n.pitchAnchors[anchorSample_] = value;
            if (onNoteEdited) onNoteEdited();
            repaint();
            return;
        }
        if (!dragUndoStarted_ && std::abs(panOrigin_.y - e.position.y) < (touch ? 4.f : 2.f)) return;
        const float travel = juce::jlimit(64.f, 120.f, (getHeight()-rulerHeight) * .36f);
        const float delta = (panOrigin_.y - e.position.y) / travel * (e.mods.isShiftDown() ? .1f : 1.f);
        bool changed = false;
        for (size_t i = 0; i < selectedNoteIndices_.size() && i < initialShape_.size(); ++i)
        {
            auto& n = state_->notes[(size_t)selectedNoteIndices_[i]];
            float& amount = tool_ == Tool::drift ? n.driftAmount : n.modulationAmount;
            const float value = juce::jlimit(0.f, 2.f, initialShape_[i] + delta);
            if (value == amount) continue;
            if (!dragUndoStarted_ && onNoteEditStarted) onNoteEditStarted();
            dragUndoStarted_ = changed = true;
            amount = value;
        }
        if (changed && onNoteEdited) onNoteEdited();
        if (changed) repaint();
        return;
    }
    if (dragMode_ == DragMode::Scrollbar)
    {
        const double visible = scrollbarDragStartViewEnd_ - scrollbarDragStartViewStart_;
        const float travel = juce::jmax(1.f,getWidth()-getScrollbarThumbBounds().getWidth());
        const double shift = (e.position.x-scrollbarDragStartX_)*(1.-visible)/travel;
        setTimeWindow(scrollbarDragStartViewStart_+shift,visible);
        repaint();
        return;
    }

    if (dragMode_ == DragMode::TrimLeft || dragMode_ == DragMode::TrimRight)
    {
        if (state_ == nullptr || trimNoteIndex_ < 0 || trimNoteIndex_ >= (int) state_->notes.size()) return;
        auto& note = state_->notes[(size_t) trimNoteIndex_];
        const float dx = e.position.x - trimStartX_;
        const int64_t deltaSamples = xToSample (std::max (0.0f, trimStartX_ + dx)) - editStartSample_;

        if (dragMode_ == DragMode::TrimLeft)
        {
            const int64_t newStart = juce::jlimit ((int64_t) 0, trimOrigEnd_ - 8, trimOrigStart_ + deltaSamples);
            if (newStart == note.startSample) return;
            if (!dragUndoStarted_ && onNoteEditStarted) onNoteEditStarted();
            dragUndoStarted_ = true;
            note.startSample = newStart;
        }
        else
        {
            const int64_t newEnd = juce::jlimit (trimOrigStart_ + 8, (int64_t) sourceLen_, trimOrigEnd_ + deltaSamples);
            if (newEnd == note.endSample) return;
            if (!dragUndoStarted_ && onNoteEditStarted) onNoteEditStarted();
            dragUndoStarted_ = true;
            note.endSample = newEnd;
        }
        if (onNoteEdited) onNoteEdited();
        repaint();
        return;
    }

    if (dragMode_ == DragMode::Marquee)
    {
        marqueeCurrent_ = e.position;
        updateMarqueeSelection (e.mods.isCommandDown() || e.mods.isCtrlDown() || e.mods.isShiftDown());
        if (onNoteSelected) onNoteSelected (selectedNoteIndex_);
        repaint();
        return;
    }

    if (state_ == nullptr || draggedNoteIndex_ < 0) return;
    if (draggedNoteIndex_ >= (int) state_->notes.size()) return;

    if (dragMode_ == DragMode::NoteTime)
    {
        bool changed = false;
        const int64_t deltaSamples = xToSample (e.position.x) - editStartSample_;
        if (selectedNoteIndices_.empty()) selectSingleNote (draggedNoteIndex_);
        for (size_t i = 0; i < selectedNoteIndices_.size(); ++i)
        {
            const int idx = selectedNoteIndices_[i];
            if (idx < 0 || idx >= (int) state_->notes.size()) continue;
            auto& note = state_->notes[(size_t) idx];
            const int64_t start0 = i < dragStartNoteStarts_.size() ? dragStartNoteStarts_[i] : note.startSample;
            const int64_t end0   = i < dragStartNoteEnds_.size()   ? dragStartNoteEnds_[i]   : note.endSample;
            const int64_t len = juce::jmax ((int64_t) 8, end0 - start0);
            const int64_t newStart = juce::jlimit ((int64_t) 0, (int64_t) sourceLen_ - len, start0 + deltaSamples);
            if (newStart == note.startSample) continue;
            if (! changed && ! dragUndoStarted_ && onNoteEditStarted)
            {
                onNoteEditStarted();
                dragUndoStarted_ = true;
            }
            if (!note.pitchAnchors.empty())
            {
                std::map<int64_t,float> shifted;
                for (auto anchor : note.pitchAnchors) shifted[anchor.first + newStart - note.startSample] = anchor.second;
                note.pitchAnchors.swap(shifted);
            }
            note.startSample = newStart;
            note.endSample = newStart + len;
            changed = true;
        }
        if (changed && onNoteEdited) onNoteEdited();
        repaint();
        return;
    }

    // A dragged cut is never a pitch edit, including when using a mouse.
    if (dragMode_ != DragMode::NotePitch) return;
    const float currentMouseMidi = yToMidi (e.position.y);
    const float delta            = currentMouseMidi - dragStartMouseMidi_;

    // Shift held = fine drag (cents-level precision)
    const bool fine = e.mods.isShiftDown();
    const float scaledDelta = fine ? delta * 0.10f : delta;

    bool changed = false;
    if (selectedNoteIndices_.empty()) selectSingleNote (draggedNoteIndex_);
    for (size_t i = 0; i < selectedNoteIndices_.size(); ++i)
    {
        const int idx = selectedNoteIndices_[i];
        if (idx < 0 || idx >= (int) state_->notes.size()) continue;

        auto& note = state_->notes[(size_t) idx];
        const float startTarget = i < dragStartTargetMidis_.size()
            ? dragStartTargetMidis_[i]
            : note.targetMidi;
        if (!dragUndoStarted_ && std::abs(e.position.y - e.mouseDownPosition.y) < (touch ? 4.f : 2.f)) continue;
        const float newTarget = editPitch(startTarget + scaledDelta);

        if (std::abs (newTarget - note.targetMidi) < 1.0e-4f) continue;

        if (! changed && ! dragUndoStarted_ && onNoteEditStarted)
        {
            onNoteEditStarted();
            dragUndoStarted_ = true;
        }
        note.targetMidi  = newTarget;
        if (idx == draggedNoteIndex_ && onAudition) onAudition(note, false);
        note.centsOffset = (note.targetMidi - note.detectedMidi) * 100.0f;
        changed = true;
    }

    if (changed && onNoteEdited) onNoteEdited();
    repaint();
}

// -----------------------------------------------------------------------------
void ApexTunePitchTraceComponent::mouseUp (const juce::MouseEvent& e)
{
    if (eraserDown_)
    {
        if (!e.source.isPen()) return;
        eraserDown_ = false;
        if (!state_ || e.getDistanceFromDragStart() > 5 || e.mouseWasDraggedSinceMouseDown()
            || e.position.y < rulerHeight || e.position.y > getHeight() - 13 || !insideTake(e.position.x)) return;
        for (auto* c = static_cast<juce::Component*>(this); c; c = c->getParentComponent())
            if (bool(c->getProperties()["apexPencilCancelled"])) return;
        int64_t sample = 0;
        const int note = nearestCurvePoint(e.position, false, sample);
        if (note >= 0) editCurvePoint(note, sample, true);
        return;
    }
    if (e.source.isTouch() ? touchUp(e.source.getIndex()) : !touches_.empty()) return;
    endPointerEdit(e, e.source.isTouch());
}

void ApexTunePitchTraceComponent::endPointerEdit(const juce::MouseEvent& e, bool touch)
{
    holdRipple_.cancel();
    if (pendingTouch_)
    {
        const bool tap = e.position.getDistanceFrom(e.mouseDownPosition) <= holdSlop;
        if (tap) beginPointerEdit(e.withNewPosition(e.mouseDownPosition), true);
        pendingTouch_ = false;
        allowTouchDoubleClick_ = tap && e.getLengthOfMousePress() < holdMs && !boxSelection_;
        if (!tap) return;
    }
    const bool held = holdCandidate_ && e.getLengthOfMousePress()>=holdMs
        && e.position.getDistanceFrom(e.mouseDownPosition)<=(touch ? (float)holdSlop : 2.f);
    holdCandidate_=false;
    if (dragMode_ == DragMode::Pan && touch && !pinchActive_) panGlide_.release();
    if (dragMode_ == DragMode::Ruler)
    {
        if (rulerStart_ != rulerEnd_)
        {
            if (onLoop) onLoop({std::min(rulerStart_,rulerEnd_), std::max(rulerStart_,rulerEnd_)});
        }
        else if (onSeek) onSeek(rulerStart_);
        dragMode_ = DragMode::None;
        repaint();
        return;
    }
    const int noteAtRelease = tappedNote_;
    const bool pointPress=tool_==Tool::contour && dragMode_==DragMode::Shape && anchorExists_;
    const bool optionsPress = (touch || tool_==Tool::contour) ? held : !e.mouseWasDraggedSinceMouseDown();
    const bool noteMenu = tappedNote_ >= 0 && optionsPress && !dragUndoStarted_
        && dragMode_ != DragMode::Cut && !e.mods.isAnyModifierKeyDown();
    if (dragMode_ == DragMode::Cut && state_ && draggedNoteIndex_ >= 0 && !e.mouseWasDraggedSinceMouseDown())
    {
        auto& left = state_->notes[(size_t)draggedNoteIndex_];
        const auto cut = xToSample(e.position.x);
        if (cut-left.startSample >= 8 && left.endSample-cut >= 8)
        {
            if (onNoteEditStarted) onNoteEditStarted();
            auto right = left;
            right.noteId = juce::Uuid().toString();
            left.splitContour(right, cut);
            right.startSample = left.endSample = cut;
            state_->notes.insert(state_->notes.begin()+draggedNoteIndex_+1, right);
            selectSingleNote(draggedNoteIndex_);
            if (onNoteEdited) onNoteEdited();
        }
    }
    if (dragMode_ == DragMode::Marquee || marqueeActive_)
    {
        marqueeActive_ = false;
        dragMode_ = DragMode::None;
        repaint();
        return;
    }
    dragMode_ = DragMode::None;
    trimNoteIndex_ = -1;
    draggedNoteIndex_ = -1;
    dragUndoStarted_ = false;
    dragStartTargetMidis_.clear();
    dragStartNoteStarts_.clear();
    dragStartNoteEnds_.clear();
    tappedNote_ = -1;
    repaint();
    if (noteMenu && pointPress)
    {
        showPointOptions(noteAtRelease,anchorStart_,e.getScreenPosition());
        return;
    }
    if (noteMenu && onNoteOptions)
    {
        if (noteAtRelease >= 0)
        {
            selectSingleNote(noteAtRelease);
            if (onNoteSelected) onNoteSelected(noteAtRelease);
        }
        onNoteOptions(e.getScreenPosition());
    }
}

// -----------------------------------------------------------------------------
void ApexTunePitchTraceComponent::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (!touches_.empty() || (e.source.isTouch() && !allowTouchDoubleClick_)) return;
    if (!pinchActive_ && state_ && (tool_ == Tool::drift || tool_ == Tool::modulation))
    {
        const int hit = findNoteAt(e.position, e.source.isTouch());
        if (hit < 0) return;
        if (!noteIndexSelected(hit)) selectSingleNote(hit);
        bool changed = false;
        for (int index : selectedNoteIndices_)
        {
            auto& n = state_->notes[(size_t)index];
            float& amount = tool_ == Tool::drift ? n.driftAmount : n.modulationAmount;
            if (amount == 1.f) continue;
            if (!changed && onNoteEditStarted) onNoteEditStarted();
            amount = 1.f;
            changed = true;
        }
        if (onNoteSelected) onNoteSelected(hit);
        if (changed && onNoteEdited) onNoteEdited();
        repaint();
        return;
    }
    if (pinchActive_ || (tool_ != Tool::automatic && tool_ != Tool::pitch)
        || (e.source.isTouch() && tool_ == Tool::automatic)) return;
    if (state_ == nullptr) return;

    const int idx = findNoteAt (e.position);
    if (idx < 0) return;

    auto& note = state_->notes[(size_t) idx];
    if (onNoteEditStarted) onNoteEditStarted();
    ApexScaleSnapCore::snapNote (note, scaleRoot_, scaleType_);

    selectSingleNote (idx);
    if (onNoteSelected) onNoteSelected (selectedNoteIndex_);
    if (onNoteEdited)   onNoteEdited();
    repaint();
}

// -----------------------------------------------------------------------------
void ApexTunePitchTraceComponent::mouseWheelMove (const juce::MouseEvent& e,
                                                  const juce::MouseWheelDetails& wheel)
{
    if (sourceLen_ <= 0 || !touches_.empty() || dragMode_!=DragMode::None) return;
    panGlide_.stop();
    if (wheel.deltaY==0.f && wheel.deltaX==0.f) return;
    if (e.mods.isCommandDown() || e.mods.isCtrlDown())
    {
        if (wheel.deltaY!=0.f) zoomPitchAt(wheel.deltaY>0.f?.82f:1.f/.82f,yToMidi(e.position.y));
        return;
    }
    const double visible=viewEndFrac_-viewStartFrac_;
    if (std::abs(wheel.deltaY)>=std::abs(wheel.deltaX))
    {
        const double relative=juce::jlimit(0.,1.,(double)e.position.x/juce::jmax(1,getWidth()));
        const double span=juce::jlimit(minimumSpan(),1.,visible*(wheel.deltaY>0.f?.82:1./.82));
        setTimeWindow(viewStartFrac_+relative*(visible-span),span);
    }
    else setTimeWindow(viewStartFrac_-wheel.deltaX*visible,visible);
    repaint();
}

}} // namespace apex::vocaltune

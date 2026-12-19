// =============================================================================
//  ApexTunePitchTraceComponent.h
//  Main canvas: waveform background, detected pitch trace, note blocks
//  (color-coded by scale membership), scale grid, drag-to-retune.
//
//  Drop-in: Source/VocalTuneUI/ApexTunePitchTraceComponent.h
//  Depends on: JUCE, ApexTuneTypes.h (for ApexTuneClipState / ApexTuneAnalysis).
//  Touches:    nothing else in the APEX codebase.
//
//  Phase 6a: header is full. cpp is a stub that paints a labeled placeholder.
//  Phase 6b: cpp gets full painting + mouse interaction.
//
//  Coordinate system:
//    x = time (left = clip start, right = clip end)
//    y = pitch (top = high MIDI, bottom = low MIDI)
//
//  The Y mapping must match ApexTunePianoGridComponent's range so that
//  detected notes sit on the correct horizontal piano-key row.
// =============================================================================

#pragma once
#include "../VocalTuneCore/IApexTuneEngineAdapter.h"

#include <JuceHeader.h>
#include <map>
#include "../VocalTuneCore/ApexTuneTypes.h"

namespace apex { namespace vocaltune {

class ApexTunePitchTraceComponent : public juce::Component
{
public:
    ApexTunePitchTraceComponent();
    ~ApexTunePitchTraceComponent() override;

    // ---- State injection (component does NOT own these) -------------------
    void setClipState   (ApexTuneClipState* state);
    void setAnalysis    (const ApexTuneAnalysis* analysis);
    void setSourceAudio (const float* mono, int numSamples, double sampleRate);

    // ---- View configuration ------------------------------------------------
    std::function<void(int, int)> onMidiRangeChanged;
    void setProjectTime(const TuneTimeline& map,double start,double length)
    {
        rulerMap_=map; rulerStartSeconds_=start; rulerDuration_=length;
        viewStartFrac_=juce::jlimit(0.f,1.f,(float)((double)map.sourceBegin/juce::jmax(1,sourceLen_)));
        viewEndFrac_=juce::jlimit(viewStartFrac_,1.f,(float)((double)map.sourceEnd/juce::jmax(1,sourceLen_)));
        repaint();
    }
    void zoomTime(float factor);
    void zoomPitch(float factor);
    std::function<void(const ApexTuneNote&, bool restart)> onAudition;
    void setMidiRange   (int lowMidi, int highMidi);
    bool isInScale(int midi) const noexcept;
    struct Reading
    {
        int midi, cents;
        bool inScale;
        bool offset() const noexcept { return inScale && std::abs(cents)>=15; }
    };
    Reading readingFor(const ApexTuneNote& n) const noexcept
    {
        // Classify the edited centre, not each frame of expressive vibrato.
        const float centre=n.detectedMidi + juce::jlimit(0.f,1.f,n.correctionAmount)*(n.targetMidi-n.detectedMidi);
        const auto midi=(int)std::lround(centre);
        return {midi,(int)std::lround((centre-(float)midi)*100.f),isInScale(midi)};
    }
    void setScaleInfo   (const juce::String& scaleRoot, const juce::String& scaleType);
    void setPlayheadSample (int64_t sample);
    void setRenderInProgress (bool inProgress);

    enum class Tool { automatic, pan, pitch, select, cut, modulation, drift, contour };
    void setTool(Tool tool) { tool_ = tool; }
    void setBoxSelection(bool enabled) { boxSelection_ = enabled; }
    static constexpr int rulerHeight = 32;
    bool boxSelection() const { return boxSelection_; }
    void setTransportLoop(std::pair<int64_t,int64_t> range)
    {
        if (loopRange_ != range) { loopRange_ = range; repaint(); }
    }
    void toggleLoop();
    std::function<void(int64_t)> onSeek;
    std::function<void(std::pair<int64_t,int64_t>)> onLoop;
    std::function<void(juce::Point<int>)> onNoteOptions;
    bool hasSelectedNotes() const;
    bool allVoicedNotesSelected() const;
    bool isNoteSelected (int noteIndex) const;
    std::vector<int> getSelectedNoteIndices() const;
    void selectAllNotes();
    void clearSelectedNotes();
    bool nudgeSelectedNotes (float deltaMidi, bool fine);
    bool splitSelectedNotes();
    bool mergeSelectedNotes();

    // ---- Callbacks ---------------------------------------------------------
    // Fired when the user changes any note (drag, double-click snap, etc.).
    // Caller should bump renderVersion and trigger a re-render.
    std::function<void ()> onNoteEditStarted;
    std::function<void ()> onNoteEdited;

    // Fired when the user selects a note (or deselects with -1).
    std::function<void (int /*noteIndex*/)> onNoteSelected;

    int getSelectedNoteIndex() const { return selectedNoteIndex_; }

    // ---- juce::Component ---------------------------------------------------
    void paint           (juce::Graphics&) override;
    void resized         () override;
    void mouseDown       (const juce::MouseEvent&) override;
    void mouseDrag       (const juce::MouseEvent&) override;
    void mouseUp         (const juce::MouseEvent&) override;
    void mouseDoubleClick(const juce::MouseEvent&) override;
    void mouseWheelMove  (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    void mouseMove       (const juce::MouseEvent&) override;

private:
    ApexTuneClipState*       state_       = nullptr;
    const ApexTuneAnalysis*  analysis_    = nullptr;
    const float*             sourceAudio_ = nullptr;
    int                      sourceLen_   = 0;
    double                   sourceSr_    = 0.0;

    std::vector<std::pair<float, float>> waveformBins_;
    std::pair<float, float> peaksBetween(int64_t start, int64_t end) const;
    int lowMidi_   = 36;
    int highMidi_  = 84;

    juce::String scaleRoot_ = "C";
    juce::String scaleType_ = "Chromatic";
    unsigned scaleMask_ = 0xfffu;

    int   selectedNoteIndex_     = -1;
    std::vector<int> selectedNoteIndices_;
    int   draggedNoteIndex_      = -1;
    float dragStartTargetMidi_   = 0.0f;
    float dragStartMouseMidi_    = 0.0f;
    bool  dragIsFine_            = false;   // set true on shift-drag
    bool  dragUndoStarted_       = false;
    std::vector<float> dragStartTargetMidis_;
    bool  marqueeActive_         = false;
    juce::Point<float> marqueeStart_;
    juce::Point<float> marqueeCurrent_;

    Tool tool_ = Tool::automatic;
    bool boxSelection_ = false;
    std::pair<int64_t,int64_t> loopRange_{};
    int64_t rulerStart_ = 0, rulerEnd_ = 0;
    int tappedNote_ = -1;
    friend class ApexTuneTrackView;
    // View fractions measure the whole arrangement in track mode and the PCM in clip mode.
    double trackSeconds_ = 0;
    double axisFraction(int64_t source) const noexcept;
    int64_t rulerSampleAt(float x) const noexcept;
    float rulerSampleX(int64_t pos) const noexcept;
    double projectRate() const { return rulerMap_.length / rulerDuration_; }
    float minimumSpan() const { return trackSeconds_>0 ? (float)std::min(.02,.12/trackSeconds_) : .02f; }
    bool insideTake(float x) const;
    void paintNotes(juce::Graphics&);
    void paintWave(juce::Graphics&);
    std::function<void(juce::Graphics&,bool wave)> paintOtherTakes_;
    TuneTimeline rulerMap_;
    double rulerStartSeconds_=0, rulerDuration_=0;
    void paintRuler(juce::Graphics&);
    struct NoteContour
    {
        int64_t start = -1, end = -1;
        float median = 0;
        std::vector<float> drift;
    };
    std::vector<NoteContour> contours_;
    void paintContour(juce::Graphics&, size_t, const ApexTuneNote&);
    void beginPan(juce::Point<float>);
    void panTo(juce::Point<float>);
    juce::Point<float> panOrigin_;
    float panStart_ = 0;
    int panLow_ = 0;
    int64_t anchorSample_ = 0;
    float anchorOffset_ = 0;
    int64_t anchorStart_ = 0, anchorMin_ = 0, anchorMax_ = 0;
    bool anchorExists_ = false;
    int pendingTouchTrim_ = -1;
    bool pendingLeft_ = false;
    std::vector<float> initialShape_;
    enum class DragMode { None, Ruler, Pan, Shape, Cut, NotePitch, NoteTime, TrimLeft, TrimRight, Marquee, Scrollbar };
    DragMode  dragMode_      = DragMode::None;
    int       trimNoteIndex_ = -1;
    int64_t   trimOrigStart_ = 0;
    int64_t   trimOrigEnd_   = 0;
    float     trimStartX_    = 0.0f;
    std::vector<int64_t> dragStartNoteStarts_;
    std::vector<int64_t> dragStartNoteEnds_;
    int64_t editStartSample_ = 0;
    double lastEdgeStep_ = 0;
    void scrollAtDragEdge(const juce::MouseEvent&);

    int findEdgeAt (juce::Point<float> p, bool& isLeft) const;

    std::map<int, juce::Point<float>> touches_;
    bool pinchActive_ = false;
    juce::Point<float> pinchSeparation_, pinchAnchor_;
    float pinchSpan_ = 1.0f;
    int pinchRows_ = 0;
    friend class VocalTuneInteractionTests;
    bool touchDown(int id, juce::Point<float> position);
    bool touchDrag(int id, juce::Point<float> position);
    bool touchUp(int id);
    void beginPointerEdit(const juce::MouseEvent&, bool touch);
    void endPointerEdit(const juce::MouseEvent&, bool touch);
    void dragPointerEdit(const juce::MouseEvent&, bool touch);
    void beginPinch();
    void updatePinch();
    float editPitch(float midi) const;

    float viewStartFrac_ = 0.0f;
    float viewEndFrac_   = 1.0f;
    int64_t playheadSample_ = -1;
    bool renderInProgress_ = false;
    float scrollbarDragStartX_ = 0.0f;
    float scrollbarDragStartViewStart_ = 0.0f;
    float scrollbarDragStartViewEnd_ = 1.0f;

    // ---- Coordinate mapping (used in Phase 6b painting + hit testing) -----
    float midiToY    (float midi) const noexcept;
    float yToMidi    (float y)    const noexcept;
    float sampleToX  (int64_t s)  const noexcept;
    int64_t xToSample(float x)    const noexcept;
    juce::Rectangle<float> getScrollbarThumbBounds() const noexcept;

    // Returns index of note under (x,y), or -1.
    int findNoteAt (juce::Point<float> p, bool touch = false) const;
    float contourY(size_t index, int64_t sample) const;
    void selectSingleNote (int noteIndex);
    void toggleNoteSelection (int noteIndex);
    void clearSelection();
    bool noteIndexSelected (int noteIndex) const;
    void updateMarqueeSelection (bool additive);

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ApexTunePitchTraceComponent)
};

}} // namespace apex::vocaltune

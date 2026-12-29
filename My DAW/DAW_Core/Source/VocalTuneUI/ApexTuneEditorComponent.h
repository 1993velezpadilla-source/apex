// =============================================================================
//  ApexTuneEditorComponent.h
//  Top-level vocal tune editor. Owns toolbar + piano grid + pitch trace,
//  wires their callbacks together, and mutates the ApexTuneClipState.
//
//  Drop-in: Source/VocalTuneUI/ApexTuneEditorComponent.h
//  Depends on: JUCE, ApexTuneTypes.h, the three child component headers.
//  Touches:    nothing else in the APEX codebase.
//
//  Lifecycle: the editor does NOT own ApexTuneClipState. The caller (Phase 7
//  glue code: right-click menu handler) constructs the state, hands a pointer
//  to the editor, hosts the editor in a window, and listens for callbacks
//  to know when to bump renderVersion + trigger a render.
// =============================================================================

#pragma once

#include <JuceHeader.h>
#include "../VocalTuneCore/ApexTuneTypes.h"
#include "../PluginHostCore/ApexSpaceLookAndFeel.h"
#include "ApexTuneToolBarComponent.h"
#include "ApexTunePianoGridComponent.h"
#include "ApexTunePitchTraceComponent.h"

namespace apex { namespace vocaltune {

class ApexTuneEditorComponent : public juce::Component,
                                private juce::Timer
{
public:
    ApexTuneEditorComponent();
    ~ApexTuneEditorComponent() override;

    // ---- State / data injection (editor does NOT own these) ----------------
    void closeEditor();
    void setReplaceClipAction(std::function<void()> action) { toolbar_->setReplaceClipAction(std::move(action)); }
    void setWritingClip(bool busy) { toolbar_->setWritingClip(busy); }
    void setHostTransportOnly(bool hide)
    {
        hostTransportOnly_ = hide;
        for (juce::Button* b : std::array<juce::Button*, 5>{&start_, &play_, &stop_, &loop_, &done_})
            b->setVisible(!hide);
        resized();
        repaint();
    }
    void handleCommandMessage(int) override;
    void setProjectKey(const juce::String& key);
    std::function<void()> onSourceStatus;
    void sourceChanged(bool keepPrevious)
    {
        if (!keepPrevious) { undoStack_.clear(); redoStack_.clear(); }
        undoStack_.swap(otherUndo_);
        redoStack_.swap(otherRedo_);
        syncChildStateViews();
        setBypassed(state_->bypassed);
        setRenderInProgress(false);
    }
    void discardInactiveHistory() { otherUndo_.clear(); otherRedo_.clear(); }
    std::function<void(bool)> onScaleMetadataChanged;
    void setProjectTime(const TuneTimeline& map,double start,double length)
    {
        pitchTrace_->setProjectTime(map,start,length);
    }
    void setClipState   (ApexTuneClipState* state);
    void setOriginalNotes(std::vector<ApexTuneNote> notes) { originalNotes_ = std::move(notes); }
    void setAnalysis    (const ApexTuneAnalysis* analysis);
    void setSourceAudio (const float* mono, int numSamples, double sampleRate);
    void setTransportPositionProvider (std::function<int64_t()> provider);
    void setRenderInProgress (bool inProgress);

    // Set/get bypass state without firing onBypassChanged.
    void setBypassed (bool b);
    bool isBypassed() const;

    // ---- Callbacks (caller binds these) ------------------------------------
    // Fired any time the user changes something that requires a re-render.
    // Caller should: clipState->renderVersion++; project marked dirty; render.
    std::function<void ()> onStateModified;

    // Fired when the user explicitly clicks Render/Apply.
    std::function<void ()> onRenderRequested;
    std::function<void(int64_t)> onSeek;
    std::function<void(std::pair<int64_t,int64_t>)> onLoop;
    std::function<std::pair<int64_t,int64_t>()> readLoop;
    std::function<void ()> onPlay, onStop, onReturnToStart, onCloseEditor;
    std::function<void(const ApexTuneNote&, bool restart)> onAudition;

    // Fired when the user toggles Bypass.
    std::function<void (bool)> onBypassChanged;

    // ---- juce::Component ---------------------------------------------------
    void paint   (juce::Graphics&) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress& key) override;

private:
    friend class ApexTuneTrackView;
    friend class VocalTuneInteractionTests;
    APEX::SpaceUI::LookAndFeel skin_;
    class TransportButton : public TuneHintButton
    {
    public:
        using TuneHintButton::TuneHintButton;
        void paintButton(juce::Graphics&, bool over, bool down) override;
    };
    TransportButton play_{"Play"}, stop_{"Stop"}, start_{"|<"};
    using Tool = ApexTunePitchTraceComponent::Tool;
    class ToolButton : public TuneHintButton
    {
    public:
        ToolButton() : TuneHintButton("Pitch") {}
        Tool active = Tool::pitch;
        void paintButton(juce::Graphics&,bool,bool) override;
    } tools_;
    class ModeButton : public TuneHintButton
    {
    public:
        using TuneHintButton::TuneHintButton;
        void paintButton(juce::Graphics&, bool, bool) override;
    };
    ModeButton select_{"Box"}, all_{"All"}, loop_{"Loop"}, controls_{"Controls"};
    ModeButton undo_{"Undo"}, zoomIn_{"T+"}, zoomOut_{"T-"},
                     pitchIn_{"P+"}, pitchOut_{"P-"}, done_{"Done"}, fit_{"Fit"};
    void showTools();
    void showNoteOptions(juce::Point<int>);
    void applyAction(int);
    void toggleBox();
    void restoreRecording();
    void setTool(ApexTunePitchTraceComponent::Tool);
    std::vector<ApexTuneNote> originalNotes_;
    bool hostTransportOnly_ = false;
    Tool previousTool_ = Tool::contour;
    bool controlsExpanded_ = false;
    int overviewInset_=0;
    int selectionCount_=0;
    juce::String projectRoot_{"C"}, projectMode_{"Chromatic"};
    void applyScaleReference(bool project, const juce::String& root, const juce::String& type);
    void syncLinkedScale();
    ApexTuneClipState* state_ = nullptr;

    std::unique_ptr<ApexTuneToolBarComponent>    toolbar_;
    std::unique_ptr<ApexTunePianoGridComponent>  pianoGrid_;
    std::unique_ptr<ApexTunePitchTraceComponent> pitchTrace_;
    std::function<int64_t()> transportPositionProvider_;
    struct HistoryItem
    {
        ApexTuneClipState state;
        bool scaleOnly = false;
    };
    using History = std::vector<HistoryItem>;
    History undoStack_, redoStack_, otherUndo_, otherRedo_;
    HistoryItem checkpoint(bool scaleOnly) const;
    bool restoreHistory(History& source, History& destination);
    bool applyingHistory_ = false;
    bool toolbarGestureActive_ = false;
    bool toolbarGestureChanged_ = false;
    void beforeParameterChange();

    void wireToolbar();
    void applyToAllNotes (std::function<void (ApexTuneNote&)> fn);
    void applyToTargetNotes (std::function<void (ApexTuneNote&)> fn);
    void beginUndoableChange(bool scaleOnly = false);
    bool undo();
    bool redo();
    void syncToolbarFromState();
    void syncChildStateViews();
    void markGestureUndoStarted();
    void markGestureUndoEnded();
    void notifyModified(bool original = false);
    void timerCallback() override;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ApexTuneEditorComponent)
};

}} // namespace apex::vocaltune

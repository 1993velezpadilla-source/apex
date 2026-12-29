// =============================================================================
//  IApexTuneEngineAdapter.h
//  Pure-virtual interface APEX implements so the VocalTune system can run
//  without knowing anything about APEX's clip system, threading model,
//  window hosting, or project model.
//
//  Drop-in: Source/VocalTuneCore/IApexTuneEngineAdapter.h
//  Depends on: JUCE.
//  Touches:    nothing else in the APEX codebase.
//
//  APEX-side responsibility:
//   Implement ONE class that derives from this interface and forwards each
//   call into the appropriate existing APEX subsystem (ClipCore, worker
//   pool, window manager, project model). Hand that instance to
//   ApexTuneIntegrationCore on construction.
//
//  Threading contract:
//   - loadClipMonoAudio() called on the worker thread that runs analysis.
//   - scheduleBackgroundJob() must NOT block; it queues a job.
//   - postToMessageThread() must arrange the lambda to run on the message
//     thread (juce::MessageManager::callAsync is the canonical impl).
//   - showEditorWindow(), markProjectDirty(), showError() called on the
//     message thread.
// =============================================================================

#pragma once

#include <JuceHeader.h>
#include <functional>
#include <vector>

namespace apex { namespace vocaltune {

// -----------------------------------------------------------------------------
//  Mono audio buffer handed from APEX to the VocalTune pipeline.
//  Empty `samples` indicates a load failure.
// -----------------------------------------------------------------------------
enum class TuneTransport { play, stop, returnToStart };
struct ApexTuneNote;
struct TuneTimeline
{
    int64_t projectStart = 0, length = 0, sourceBegin = 0, sourceEnd = 0;
    double sourcePerSample = 1.;
    bool reverse = false;
    int64_t toProject(int64_t source, bool boundary = false) const
    {
        const auto offset = reverse ? sourceEnd - source - (boundary ? 0 : 1) : source - sourceBegin;
        return projectStart + juce::jlimit<int64_t>(0, length - (boundary ? 0 : 1),
                                                   std::llround(offset / sourcePerSample));
    }
    int64_t toSource(int64_t project, bool boundary = false) const
    {
        const auto offset = std::llround((project-projectStart) * sourcePerSample);
        return juce::jlimit<int64_t>(sourceBegin, sourceEnd - (boundary ? 0 : 1),
            reverse ? sourceEnd - offset - (boundary ? 0 : 1) : sourceBegin + offset);
    }
};
using TuneLoopRange = std::pair<int64_t, int64_t>;

struct TuneTrackClip
{
    juce::String id, name;
    double startSeconds = 0, durationSeconds = 0;
};

struct ApexTuneAudioPayload
{
    std::vector<float> samples;       // mono, -1..+1
    double             sampleRate = 0.0;
    juce::File         sourceFile;    // for cache fingerprinting + UI display
};

// -----------------------------------------------------------------------------
class IApexTuneEngineAdapter
{
public:
    virtual ~IApexTuneEngineAdapter() = default;

    // -------------------------------------------------------------------------
    //  Resolve a clip ID to its mono audio + sample rate + source file.
    //  Called from the analysis worker thread. May do blocking disk I/O.
    //  Return an ApexTuneAudioPayload with empty samples on failure.
    // -------------------------------------------------------------------------
    virtual ApexTuneAudioPayload loadClipMonoAudio (const juce::String& clipId) = 0;

    // -------------------------------------------------------------------------
    //  Queue `job` to run on a background worker. Must not block. The job
    //  may take seconds (full clip analysis + render).
    //
    //  Canonical implementation:
    //      myThreadPool.addJob (new LambdaJob (std::move (job)), true);
    // -------------------------------------------------------------------------
    virtual void scheduleBackgroundJob (std::function<void()> job) = 0;

    // -------------------------------------------------------------------------
    //  Arrange `task` to run on the message thread. Used by analysis workers
    //  to deliver results / show editor windows.
    //
    //  Canonical implementation:
    //      juce::MessageManager::callAsync (std::move (task));
    // -------------------------------------------------------------------------
    virtual void postToMessageThread (std::function<void()> task) = 0;

    // -------------------------------------------------------------------------
    //  Host the supplied editor component. APEX decides the window strategy
    //  (DialogWindow, dockable panel, modal, etc.) and takes ownership of
    //  the component for the duration of its visibility.
    //
    //  The component must be deleted when the user closes the window.
    //  Returning ownership via setOwned() on a DialogWindow content holder
    //  is the simplest implementation.
    //
    //  `title` is a suggested window title -- APEX may override.
    // -------------------------------------------------------------------------
    virtual void showEditorWindow (std::unique_ptr<juce::Component> editor,
                                   const juce::String& title) = 0;

    // -------------------------------------------------------------------------
    //  Mark APEX's current project as dirty (has unsaved changes).
    //  Called after any user edit that mutates clip state.
    // -------------------------------------------------------------------------
    virtual void markProjectDirty() = 0;

    // -------------------------------------------------------------------------
    //  Show a non-blocking error to the user. Used when analysis or load
    //  fails. APEX decides the UI (AlertWindow, toast, status bar).
    // -------------------------------------------------------------------------
    virtual void showError (const juce::String& title,
                            const juce::String& message) = 0;

    // -------------------------------------------------------------------------
    //  Current transport/playhead sample position for editor display. Returning
    //  a negative value hides the editor playhead.
    // -------------------------------------------------------------------------
    virtual void confirmClipReplacement(juce::Component& editor, const juce::String& message,
                                        std::function<void(bool)> done)
    {
        const auto options = juce::MessageBoxOptions()
            .withIconType(juce::MessageBoxIconType::WarningIcon)
            .withAssociatedComponent(&editor)
            .withTitle("Replace Clip").withMessage(message)
            .withButton("Replace Clip").withButton("Cancel");
        juce::AlertWindow::showAsync(options, [done = std::move(done)](int result) { done(result == 1); });
    }
    virtual void closeForShutdown() {}
    virtual void closeProjectEditors() {}
    virtual void revealEditor(juce::Component& child) { child.getTopLevelComponent()->toFront(true); }
    virtual void dismissEditor(juce::Component& child)
    {
        if (auto* window = child.findParentComponentOfClass<juce::DialogWindow>()) window->closeButtonPressed();
    }
    virtual TuneTimeline timeline(const juce::String&, double, int64_t) const { return {}; }

    virtual void transportCommand(TuneTransport) {}
    virtual void audition(const std::shared_ptr<const std::vector<float>>&, double,
                          const ApexTuneNote&, bool) {}
    virtual void endAudition(const std::shared_ptr<const std::vector<float>>&) {}
    virtual int64_t getClipPlayhead(const juce::String&, double, int64_t) const { return getTransportSamplePosition(); }
    virtual void seekProject(int64_t) {}
    virtual void loopProject(TuneLoopRange) {}
    virtual TuneLoopRange projectLoop() const { return {}; }
    virtual void seekInClip(const juce::String&, double, int64_t, int64_t) {}
    virtual void loopInClip(const juce::String&, double, int64_t, TuneLoopRange) {}
    virtual TuneLoopRange clipLoop(const juce::String&, double, int64_t) const { return {}; }
    virtual int64_t getTransportSamplePosition() const { return -1; }
};

}} // namespace apex::vocaltune

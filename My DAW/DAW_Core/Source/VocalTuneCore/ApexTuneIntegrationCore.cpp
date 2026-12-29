// =============================================================================
//  ApexTuneIntegrationCore.cpp
//  See header. Orchestrates analyze -> session -> render -> cache flow.
//
//  Drop-in: Source/VocalTuneCore/ApexTuneIntegrationCore.cpp
// =============================================================================

#include "ApexTuneIntegrationCore.h"
#include "ApexTuneSessionCore.h"
#include "ApexTuneSourceScan.h"
#include "ApexScaleSnapCore.h"
#include "../VocalTuneUI/ApexTuneTrackView.h"

#include "ApexPitchDetectionCore.h"
#include "ApexNoteSegmentationCore.h"
#include "ApexSibilantDetectorCore.h"
#include "ApexTuneProcessor.h"
#include "ApexTuneProjectStateCore.h"

namespace apex { namespace vocaltune {

// =============================================================================
//  SessionHost: a tiny juce::Component that owns the ApexTuneSessionCore and
//  lays out the editor to fill itself. Handed to the adapter for window
//  display; destruction of the host destructs the session.
// =============================================================================
namespace
{
    class SessionHost : public juce::Component
    {
    public:
        explicit SessionHost (std::unique_ptr<ApexTuneSessionCore> session)
            : session_ (std::move (session))
        {
            addAndMakeVisible (session_->getEditor());
            setSize (960, 480);
        }

        void resized() override
        {
            if (getWidth() <= 0 || getHeight() <= 0) return;
            if (session_) session_->getEditor().setBounds (getLocalBounds());
        }

        ApexTuneSessionCore& session() { return *session_; }
        std::unique_ptr<ApexTuneSessionCore> release()
        {
            if (session_) removeChildComponent(&session_->getEditor());
            return std::move(session_);
        }

    private:
        std::unique_ptr<ApexTuneSessionCore> session_;

        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SessionHost)
    };
}

// =============================================================================
//  ApexTuneIntegrationCore
// =============================================================================
ApexTuneIntegrationCore::ApexTuneIntegrationCore (IApexTuneEngineAdapter& adapter)
    : adapter_ (adapter)
{
}

ApexTuneIntegrationCore::~ApexTuneIntegrationCore() = default;

void ApexTuneIntegrationCore::logAvailabilityTransition (ClipRecord& rec,
                                                         const juce::String& clipId,
                                                         const juce::String& reason)
{
    if (rec.lastAvailabilityReason == reason)
        return;

    FORENSIC_LOG("[VOCAL TUNE AVAILABILITY] clipId=" << clipId << " state=" << reason);
    rec.lastAvailabilityReason = reason;
}

void ApexTuneIntegrationCore::logMissingAvailabilityTransition (std::unordered_map<juce::String, juce::String>& reasons,
                                                                const juce::String& clipId,
                                                                const juce::String& reason)
{
    auto it = reasons.find (clipId);
    if (it != reasons.end() && it->second == reason)
        return;

    FORENSIC_LOG("[VOCAL TUNE AVAILABILITY] clipId=" << clipId << " state=" << reason);
    reasons[clipId] = reason;
}

// -----------------------------------------------------------------------------
ApexTuneIntegrationCore::ClipRecord&
ApexTuneIntegrationCore::getOrCreateRecord (const juce::String& clipId)
{
    // Caller holds recordsMutex_.
    missingAvailabilityReasons_.erase (clipId);
    auto it = records_.find (clipId);
    if (it == records_.end())
    {
        it = records_.emplace (clipId, ClipRecord{}).first;
        it->second.generation = nextGeneration_++;
    }
    return it->second;
}

ApexTuneIntegrationCore::ClipRecord*
ApexTuneIntegrationCore::findRecord (const juce::String& clipId)
{
    auto it = records_.find (clipId);
    return (it == records_.end()) ? nullptr : &it->second;
}

const ApexTuneIntegrationCore::ClipRecord*
ApexTuneIntegrationCore::findRecord (const juce::String& clipId) const
{
    auto it = records_.find (clipId);
    return (it == records_.end()) ? nullptr : &it->second;
}

// -----------------------------------------------------------------------------
void ApexTuneIntegrationCore::setProjectKey(const juce::String& key)
{
    if (key == projectKey_) return;
    projectKey_ = key;
    // Never hold the records lock across UI updates. The scale is an
    // editing reference, so there is no render ticket or audio invalidation.
    std::vector<juce::Component::SafePointer<ApexTuneEditorComponent>> editors;
    {
        std::lock_guard<std::mutex> lock(recordsMutex_);
        for (auto& entry : records_)
            if (auto* session = entry.second.activeSession)
                editors.emplace_back(&session->getEditor());
    }
    for (auto& editor : editors)
        if (editor) editor->setProjectKey(key);
}

void ApexTuneIntegrationCore::openEditorForClip (const juce::String& clipId)
{
    juce::Component::SafePointer<ApexTuneEditorComponent> active;
    {
        std::lock_guard<std::mutex> lock(recordsMutex_);
        if (auto* rec=findRecord(clipId))
            if (rec->activeSession) active=&rec->activeSession->getEditor();
    }
    if (active)
    {
        if (auto* track=active->findParentComponentOfClass<ApexTuneTrackView>()) track->focusClip(clipId);
        adapter_.revealEditor(*active);
        return;
    }

    // Schedule analysis on a worker; presentEditor() runs on the message
    // thread after the worker finishes.
    runAnalysisJob (clipId);
}

// -----------------------------------------------------------------------------
void ApexTuneIntegrationCore::openEditorForTrack(const juce::String& trackId, std::vector<TuneTrackClip> takes,
                                                  const juce::String& selected)
{
    if (takes.empty()) return;
    std::stable_sort(takes.begin(), takes.end(), [](const auto& a, const auto& b) { return a.startSeconds < b.startSeconds; });
    auto& existing = trackWindows_[trackId];
    if (existing)
    {
        auto* track=dynamic_cast<ApexTuneTrackView*>(existing.getComponent());
        if (track && track->matches(takes))
        {
            adapter_.revealEditor(*existing);
            track->focusClip(selected);
            return;
        }
        if (track) track->releaseSessions();
        adapter_.dismissEditor(*existing);
    }
    auto view = std::make_unique<ApexTuneTrackView>(takes, selected);
    juce::Component::SafePointer<ApexTuneTrackView> safe(view.get());
    int newCount=0;
    for (const auto& take : takes) if (!hasEditingState(take.id)) ++newCount;
    view->setNewCount(newCount);
    view->onTrackPower = [this](const juce::String& id) { toggleTrackPower(id); };
    existing = view.get();
    view->dismiss = [this,safe] { if (safe) adapter_.dismissEditor(*safe); };
    adapter_.showEditorWindow(std::move(view), "Vocal Tune");
    for (size_t i=0; safe && i<takes.size(); ++i)
    {
        const auto take = takes[i];
        auto deliver = [this,safe,i,take](std::unique_ptr<ApexTuneSessionCore> session) {
            if (!safe || !safe->acceptsSessions()) return;
            TuneTimeline map;
            if (session)
            {
                auto& editor = session->getEditor();
                editor.onCloseEditor = [safe] { if (safe && safe->dismiss) safe->dismiss(); };
                map = adapter_.timeline(take.id,session->getSampleRate(),(int64_t)session->getMono().size());
                editor.setTransportPositionProvider([this] { return adapter_.getTransportSamplePosition(); });
                editor.onSeek=[this](int64_t at) { adapter_.seekProject(at); };
                editor.onLoop=[this](TuneLoopRange range) { adapter_.loopProject(range); };
                editor.readLoop=[this] { return adapter_.projectLoop(); };
            }
            safe->received(i,std::move(session),map);
        };
        // On desktop a clip inspector may still own this very session.
        // Transfer it, including undo history, rather than opening a duplicate.
        juce::Component::SafePointer<SessionHost> host;
        {
            std::lock_guard<std::mutex> lock(recordsMutex_);
            if (auto* rec=findRecord(take.id))
                if (rec->activeSession)
                    host=rec->activeSession->getEditor().findParentComponentOfClass<SessionHost>();
        }
        if (host)
        {
            auto held=host->release();
            adapter_.dismissEditor(*host);
            deliver(std::move(held));
        }
        else runAnalysisJob(take.id, std::move(deliver), [safe] { return safe && safe->acceptsSessions(); });
    }
}

void ApexTuneIntegrationCore::runAnalysisJob(const juce::String& clipId, SessionReady ready, std::function<bool()> wanted)
{
    std::uint64_t generation = 0, ticket = 0;
    {
        std::lock_guard<std::mutex> lock(recordsMutex_);
        auto& rec=getOrCreateRecord(clipId);
        if (rec.analysisPending && rec.pendingEditorWanted && !rec.pendingEditorWanted())
        {
            rec.analysisPending=false;
        }
        if (!rec.analysisPending && !rec.activeSession)
        {
            rec.analysisPending=true;
            rec.pendingEditorWanted=wanted;
            generation=rec.generation;
            ticket=++rec.analysisTicket;
        }
    }
    if (!generation) { if (ready) ready(nullptr); return; }
    adapter_.scheduleBackgroundJob ([this, clipId, generation, ticket, ready, wanted]
    {
        // Skip work already superseded by a reopened editor or deleted take.
        ApexTuneSourceScan::Ptr prior;
        bool pending = false;
        {
            std::lock_guard<std::mutex> lock(recordsMutex_);
            const auto* rec = findRecord(clipId);
            pending = rec && rec->generation == generation && rec->analysisTicket == ticket
                      && rec->analysisPending;
            if (pending) prior = rec->detected;
        }
        if (!pending)
        {
            // Let a still-visible track finish loading if a clip was removed.
            if (ready) adapter_.postToMessageThread ([ready, wanted]
            {
                if (!wanted || wanted()) ready(nullptr);
            });
            return;
        }
        auto payload = adapter_.loadClipMonoAudio(clipId);
        const bool valid = !payload.samples.empty() && payload.sampleRate > 0;
        auto scan = valid ? ApexTuneSourceScan::acquire (payload.sourceFile, payload.samples,
                                                         payload.sampleRate, prior) : nullptr;

        adapter_.postToMessageThread (
            [this, clipId, generation, ticket, ready, wanted, valid, scan,
             payload = std::move (payload)] () mutable
            {
                bool current = false;
                {
                    std::lock_guard<std::mutex> lock(recordsMutex_);
                    auto* rec=findRecord(clipId);
                    if (rec && rec->generation==generation && rec->analysisTicket==ticket && rec->analysisPending)
                    {
                        current=true;
                        rec->analysisPending=false;
                        rec->pendingEditorWanted={};
                        if (valid) rec->detected = scan;
                    }
                }
                if (wanted && !wanted()) return;
                if (!current || !valid)
                {
                    if (ready) ready(nullptr);
                    else if (current) adapter_.showError("Vocal Tune","Could not load audio for clip "+clipId);
                    return;
                }
                auto title = "Vocal Tune - " + payload.sourceFile.getFileName();
                auto session = makeSession(clipId, std::move(payload), std::move(scan));
                if (ready) ready(std::move(session));
                else adapter_.showEditorWindow(std::make_unique<SessionHost>(std::move(session)),title);
            });
    });
}

// -----------------------------------------------------------------------------
std::unique_ptr<ApexTuneSessionCore> ApexTuneIntegrationCore::makeSession (const juce::String& clipId,
                                             ApexTuneAudioPayload payload,
                                             ApexTuneSourceScan::Ptr scan)
{
    // Pull (or create) the persistent record. If we already have edits saved
    // for this clip from a previous session or a project load, keep them;
    // otherwise seed from the fresh analysis-derived notes.
    ApexTuneClipState initialState;
    bool newEffect = false, localRequested = false;
    {
        std::lock_guard<std::mutex> lock (recordsMutex_);
        auto& rec = getOrCreateRecord (clipId);

        const bool sourceMatches = rec.state.sourceFile == juce::File()
            || rec.state.sourceFile.getFullPathName() == payload.sourceFile.getFullPathName();

        if (rec.state.analyzed && ! rec.state.notes.empty() && sourceMatches)
        {
            // Existing edits -- preserve them.
            initialState = rec.state;
            ApexSibilantDetectorCore::markOverlappingNotes(initialState.notes, scan->sibilants);
        }
        else
        {
            // First analysis, or source audio changed -- seed with fresh notes.
            newEffect = !rec.state.analyzed;
            initialState.clipId      = clipId;
            initialState.sourceFile  = payload.sourceFile;
            initialState.notes       = scan->originalNotes;
            initialState.useOriginalAudio = true;
            initialState.analyzed    = true;
            initialState.analysisVersion = rec.state.analysisVersion + 1;
            initialState.renderVersion   = 0;
            initialState.bypassed        = rec.bypassed;
        }
    }

    auto session = std::make_unique<ApexTuneSessionCore> (
        clipId, payload.sourceFile,
        std::move (payload.samples), payload.sampleRate,
        std::shared_ptr<const ApexTuneAnalysis> (scan, &scan->analysis),
        std::shared_ptr<const std::vector<ApexSibilantRegion>> (scan, &scan->sibilants),
        std::move (initialState));

    auto& editor = session->getEditor();
    editor.setProjectKey(projectKey_);
    editor.onScaleMetadataChanged = [this, clipId, owner=session.get()](bool manualEdit)
    {
        {
            std::lock_guard<std::mutex> lock(recordsMutex_);
            auto* rec = findRecord(clipId);
            if (!rec || rec->activeSession != owner) return;
            const auto& state = owner->getState();
            rec->state.scaleRoot = state.scaleRoot;
            rec->state.scaleType = state.scaleType;
            rec->state.followProjectScale = state.followProjectScale;
        }
        if (manualEdit) adapter_.markProjectDirty();
    };
    editor.setOriginalNotes(scan->originalNotes);
    const auto sr = session->getSampleRate();
    const auto samples = (int64_t) session->getMono().size();
    editor.setTransportPositionProvider([this, clipId, sr, samples] { return adapter_.getClipPlayhead(clipId, sr, samples); });
    editor.onSeek = [this, clipId, sr, samples](int64_t at) { adapter_.seekInClip(clipId, sr, samples, at); };
    editor.onLoop = [this, clipId, sr, samples](auto range) { adapter_.loopInClip(clipId, sr, samples, range); };
    editor.readLoop = [this, clipId, sr, samples] { return adapter_.clipLoop(clipId, sr, samples); };
    editor.onPlay = [this] { adapter_.transportCommand(TuneTransport::play); };
    editor.onStop = [this] { adapter_.transportCommand(TuneTransport::stop); };
    editor.onReturnToStart = [this] { adapter_.transportCommand(TuneTransport::returnToStart); };
    editor.onAudition = [this, mono = session->getMonoPtr(), sr](const ApexTuneNote& note, bool restart)
    {
        adapter_.audition(mono, sr, note, restart);
    };

    if (onReplaceClip)
        editor.setReplaceClipAction([this, owner = session.get()] { requestReplacement(*owner); });
    attachSessionCallbacks (*session);

    // Push the persisted bypass state into the editor so the toolbar reflects it.
    {
        std::lock_guard<std::mutex> lock (recordsMutex_);
        auto* rec = findRecord (clipId);
        if (rec != nullptr)
            session->getEditor().setBypassed (rec->bypassed);
    }

    // Register the active session so we don't open a second editor.
    {
        std::lock_guard<std::mutex> lock (recordsMutex_);
        auto& rec = getOrCreateRecord (clipId);
        rec.activeSession = session.get();
        rec.state         = session->getState();   // initial sync
        localRequested=rec.requestLocal;
        rec.requestLocal=false;
    }
    if (localRequested && !session->getState().clipLocal)
        changeSource(clipId,true,!newEffect);

    if (newEffect) adapter_.markProjectDirty();
    return session;
}

// -----------------------------------------------------------------------------
void ApexTuneIntegrationCore::requestReplacement(ApexTuneSessionCore& session)
{
    const auto& state = session.getState();
    if (state.bypassed || state.useOriginalAudio || state.notes.empty())
    {
        adapter_.showError("Replace Clip", state.bypassed ? "Turn off Bypass to hear and apply your tuning."
                                                          : "Make a tuning edit first.");
        return;
    }

    auto& editor = session.getEditor();
    const auto message = juce::String("Replace this clip with its tuned audio and remove ")
        + (state.alternate ? "both sets of Vocal Tune edits?" : "its editable tuning?")
        + "\n\nSaving removes the original audio file from the project package unless another clip uses it. "
          "External recordings are untouched.\n\nUse Undo in the arrangement to restore the take and edits.";
    adapter_.confirmClipReplacement(editor, message,
        [this, safe = juce::Component::SafePointer<ApexTuneEditorComponent>(&editor),
         owner = &session, version = state.renderVersion, local = state.clipLocal](bool confirmed)
        {
            if (!confirmed || !safe) return;
            const auto& current = owner->getState();
            if (current.bypassed || current.useOriginalAudio || current.clipLocal != local
                || current.renderVersion != version || current.notes.empty()) return;
            bool ready = false;
            {
                std::lock_guard<std::mutex> lock(recordsMutex_);
                auto* rec = findRecord(owner->getClipId());
                if (!rec || rec->activeSession != owner) return;
                ready = rec->tunedAudio && rec->cachedRenderVersion == version;
            }
            // A tap can arrive during the note editor's render debounce. Never
            // commit the previous revision just because it is still audible.
            owner->cancelDeferredRender();
            if (ready) replaceRenderedClip(*owner);
            else renderForSession(*owner, true);
        });
}

void ApexTuneIntegrationCore::replaceRenderedClip(ApexTuneSessionCore& session)
{
    EditSnapshot snapshot;
    if (!onReplaceClip || !captureEditSnapshot(session.getClipId(), snapshot, true)
        || snapshot.state.bypassed || snapshot.state.useOriginalAudio || !snapshot.render.valid()
        || snapshot.render.audio->size() != session.getMono().size()
        || snapshot.render.sampleRate != session.getSampleRate())
        return;
    onReplaceClip(std::move(snapshot), session.getEditor());
}

void ApexTuneIntegrationCore::renderForSession (ApexTuneSessionCore& session, bool replaceWhenReady)
{
    if (session.getState().useOriginalAudio) return;
    // Snapshot data on the message thread. Heavy buffers are shared_ptr so
    // the worker can safely outlive the editor window if the user closes it
    // mid-render. Notes are copied by value (small). Sample rate + version
    // are primitives.
    const juce::String clipId       = session.getClipId();
    const double       sr           = session.getSampleRate();
    const int          ver          = session.getState().renderVersion;
    const auto         notes        = session.getState().notes;
    auto               monoPtr      = session.getMonoPtr();
    auto               analysisPtr  = session.getAnalysisPtr();
    auto               sibilantsPtr = session.getSibilantsPtr();
    std::uint64_t generation, ticket;
    {
        std::lock_guard<std::mutex> lock(recordsMutex_);
        auto* rec=findRecord(clipId);
        if(!rec || rec->activeSession!=&session) return;
        generation=rec->generation;
        ticket=++rec->renderTicket;
    }
    session.getEditor().setRenderInProgress (true);

    // A new editor can attach to the same clip while this job runs.
    // Confirmation belongs only to the window that requested this render.
    juce::Component::SafePointer<ApexTuneEditorComponent> requester;
    if (replaceWhenReady) requester = &session.getEditor();
    adapter_.scheduleBackgroundJob (
        [this, clipId, sr, ver, notes, monoPtr, analysisPtr, sibilantsPtr, generation, ticket, requester]
        {
            auto res = ApexTuneProcessor::renderRegion (
                monoPtr->data(), (int) monoPtr->size(), sr,
                *analysisPtr, notes, *sibilantsPtr);

            if (! res.success)
            {
                adapter_.postToMessageThread ([this, clipId, generation, ticket, error = res.errorMessage]
                {
                    bool current = false;
                    {
                        std::lock_guard<std::mutex> lock (recordsMutex_);
                        if (auto* rec = findRecord (clipId))
                            if (rec->generation==generation && rec->renderTicket==ticket)
                            {
                                current = true;
                                if (rec->activeSession != nullptr)
                                    rec->activeSession->getEditor().setRenderInProgress (false);
                            }
                    }
                    if (current) adapter_.showError ("Vocal Tune", "Pitch render failed: " + error);
                });
                return;
            }

            // Publish to the record. Lock briefly to swap buffers atomically.
            {
                std::lock_guard<std::mutex> lock (recordsMutex_);
                auto* current=findRecord(clipId);
                if(!current || current->generation!=generation || current->renderTicket!=ticket
                    || current->state.renderVersion!=ver) return;
                auto& rec=*current;
                rec.tunedAudio          = std::make_shared<const std::vector<float>> (std::move (res.audio));
                rec.tunedSampleRate     = res.sampleRate;
                rec.cachedRenderVersion = ver;
            }
            // Publish snapshot outside recordsMutex_ to avoid deadlock with snapshotMutex_.
            publishAudioSnapshot();

            adapter_.postToMessageThread ([this, clipId, generation, ticket, ver, requester]
            {
                ApexTuneSessionCore* active = nullptr;
                {
                    std::lock_guard<std::mutex> lock (recordsMutex_);
                    auto* rec = findRecord(clipId);
                    if (!rec || rec->generation != generation || rec->renderTicket != ticket
                        || rec->state.renderVersion != ver) return;
                    active = rec->activeSession;
                }
                if (!active) return;
                active->getEditor().setRenderInProgress(false);
                if (requester.getComponent() == &active->getEditor()) replaceRenderedClip(*active);
            });
        });
}

// -----------------------------------------------------------------------------
// RT-safe audio-thread accessors — read from prebuilt snapshot, no recordsMutex_
// -----------------------------------------------------------------------------

ApexTuneIntegrationCore::TunedAudioRead
ApexTuneIntegrationCore::readTunedAudio (const juce::String& clipId) const noexcept
{
    auto published=std::atomic_load_explicit(&publishedAudioSnapshot_,std::memory_order_acquire);
    if (!published) return {};
    auto it=published->clips.find(clipId);
    if(it==published->clips.end()) return {};
    TunedAudioRead result{it->second.tunedAudio,it->second.tunedSampleRate};
    result.renderRequired = it->second.renderRequired;
    if (!result.valid()) return result;
    result.hasRenderedSource = true;
    // Bypass still selects the dry source, but does not reintroduce the
    // artificial per-fragment gain attack on a committed tuned source.
    if (it->second.bypassed)
    {
        result.audio.reset();
        result.sampleRate = 0.0;
    }
    return result;
}

std::shared_ptr<const std::vector<float>>
ApexTuneIntegrationCore::getTunedAudioForClip (const juce::String& clipId) const noexcept
{
    return readTunedAudio(clipId).audio;
}

double ApexTuneIntegrationCore::getTunedAudioSampleRate (const juce::String& clipId) const
{
    return readTunedAudio(clipId).sampleRate;
}

bool ApexTuneIntegrationCore::captureEditSnapshot(const juce::String& clipId, EditSnapshot& out,
                                                  bool allowOpenEditor) const
{
    std::lock_guard<std::mutex> lock(recordsMutex_);
    const auto* rec=findRecord(clipId);
    if(!rec || rec->analysisPending || (!allowOpenEditor && rec->activeSession) || !rec->state.analyzed) return false;
    TunedAudioRead render{rec->tunedAudio,rec->tunedSampleRate};
    // A non-bypassed edited clip must never become dry during copy/undo.
    if(!rec->bypassed && !rec->state.useOriginalAudio && !rec->state.notes.empty()
        && (!render.valid() || rec->cachedRenderVersion!=rec->state.renderVersion)) return false;
    out={rec->state,std::move(render),rec->cachedRenderVersion};
    return true;
}

bool ApexTuneIntegrationCore::restoreEditSnapshot(const juce::String& clipId,const EditSnapshot& snapshot)
{
    if(clipId.isEmpty() || !snapshot.state.analyzed
        || (!snapshot.state.bypassed && !snapshot.state.useOriginalAudio && !snapshot.state.notes.empty()
            && (!snapshot.render.valid() || snapshot.cachedRenderVersion!=snapshot.state.renderVersion)))
        return false;
    {
        std::lock_guard<std::mutex> lock(recordsMutex_);
        auto* existing=findRecord(clipId);
        if(existing && (existing->activeSession || existing->analysisPending)) return false;
        auto& rec=getOrCreateRecord(clipId);
        rec.generation=nextGeneration_++;
        rec.renderTicket=0;
        rec.otherAudio.reset(); rec.otherVersion=-1; rec.otherRate=0.; rec.requestLocal=false;
        rec.state=snapshot.state;
        rec.state.clipId=clipId;
        rec.bypassed=rec.state.bypassed;
        rec.tunedAudio=snapshot.render.audio;
        rec.tunedSampleRate=snapshot.render.sampleRate;
        rec.cachedRenderVersion=snapshot.cachedRenderVersion;
        rec.lastAvailabilityReason={};
    }
    publishAudioSnapshot();
    return true;
}

bool ApexTuneIntegrationCore::matchesEditSnapshot(const juce::String& clipId,
                                                  const EditSnapshot& snapshot,
                                                  bool allowOpenEditor) const
{
    EditSnapshot current;
    if (!captureEditSnapshot(clipId, current, allowOpenEditor)) return false;
    auto expected = snapshot.state;
    expected.clipId = clipId;
    return ApexTuneProjectStateCore::toValueTree(current.state).isEquivalentTo(
               ApexTuneProjectStateCore::toValueTree(expected))
        && current.render.audio == snapshot.render.audio
        && current.render.sampleRate == snapshot.render.sampleRate
        && current.cachedRenderVersion == snapshot.cachedRenderVersion;
}

bool ApexTuneIntegrationCore::cloneEditSnapshotForSplit(const juce::String& sourceId,
    const juce::String& destinationId, const EditSnapshot& snapshot)
{
    if (destinationId.isEmpty() || sourceId == destinationId) return false;
    {
        std::lock_guard<std::mutex> lock(recordsMutex_);
        const auto* source = findRecord(sourceId);
        if (!source || findRecord(destinationId) || source->activeSession
            || source->analysisPending || !source->state.analyzed
            || source->bypassed != snapshot.state.bypassed
            || source->tunedAudio != snapshot.render.audio
            || source->tunedSampleRate != snapshot.render.sampleRate
            || source->cachedRenderVersion != snapshot.cachedRenderVersion
            || (!source->bypassed && !source->state.useOriginalAudio && !source->state.notes.empty()
                && (!snapshot.render.valid()
                    || source->cachedRenderVersion != source->state.renderVersion)))
            return false;
        auto expected = snapshot.state;
        expected.clipId = sourceId;
        if (!ApexTuneProjectStateCore::toValueTree(source->state).isEquivalentTo(
                ApexTuneProjectStateCore::toValueTree(expected))) return false;

        // Independent note values; immutable full-source PCM shared by ownership.
        auto& dest = getOrCreateRecord(destinationId);
        dest.detected = source->detected; // independently validated on the next source read
        dest.generation = nextGeneration_++;
        dest.state = snapshot.state;
        dest.state.clipId = destinationId;
        dest.bypassed = dest.state.bypassed;
        dest.tunedAudio = snapshot.render.audio;
        dest.tunedSampleRate = snapshot.render.sampleRate;
        dest.cachedRenderVersion = snapshot.cachedRenderVersion;
    }
    publishAudioSnapshot();
    return true;
}

// -----------------------------------------------------------------------------
// Message-thread snapshot publisher
// -----------------------------------------------------------------------------

void ApexTuneIntegrationCore::publishAudioSnapshot()
{
    auto snap = std::make_shared<AudioSnapshot>();
    std::unique_lock<std::mutex> lock (recordsMutex_);
    snap->clips.reserve (records_.size());
    for (const auto& [id, rec] : records_)
    {
        ClipAudioSnapshot cs;
        cs.tunedAudio       = (rec.tunedAudio == nullptr || rec.tunedAudio->empty()) ? nullptr : rec.tunedAudio;
        cs.tunedSampleRate  = rec.tunedSampleRate;
        cs.bypassed         = rec.bypassed || rec.state.useOriginalAudio;
        cs.renderRequired   = rec.state.analyzed && !cs.bypassed && !rec.state.notes.empty();
        snap->clips[id] = cs;
    }
    // Publish with a release store — the audio thread acquires lock-free.
    // Serialize the publication with record changes: unlocking before the
    // store allowed a delayed worker to overwrite a newer deletion snapshot.
    const std::shared_ptr<const AudioSnapshot> immutableSnap = std::move (snap);
    std::atomic_store_explicit (&publishedAudioSnapshot_, std::move (immutableSnap), std::memory_order_release);
}

// -----------------------------------------------------------------------------
const ApexTuneClipState*
ApexTuneIntegrationCore::getClipState (const juce::String& clipId) const
{
    std::lock_guard<std::mutex> lock (recordsMutex_);
    const auto* rec = findRecord (clipId);
    if (rec == nullptr || ! rec->state.analyzed) return nullptr;
    return &rec->state;
}

// -----------------------------------------------------------------------------
bool ApexTuneIntegrationCore::hasEditingState (const juce::String& clipId) const
{
    std::lock_guard<std::mutex> lock(recordsMutex_);
    const auto* rec=findRecord(clipId);
    return rec && (rec->state.analyzed || rec->analysisPending || rec->activeSession || rec->bypassed);
}

void ApexTuneIntegrationCore::restoreClipState (const juce::String& clipId,
                                                ApexTuneClipState state)
{
    {
        std::lock_guard<std::mutex> lock (recordsMutex_);
        auto& rec = getOrCreateRecord (clipId);
        rec.generation          = nextGeneration_++;
        rec.renderTicket        = 0;
        rec.analysisPending     = false;
        rec.activeSession       = nullptr;
        rec.detected.reset();
        rec.otherAudio.reset(); rec.otherVersion=-1; rec.otherRate=0.; rec.requestLocal=false;
        rec.state               = std::move (state);
        rec.state.clipId        = clipId;
        rec.bypassed            = rec.state.bypassed;  // restore persisted bypass
        rec.tunedAudio.reset();
        rec.tunedSampleRate     = 0.0;
        rec.cachedRenderVersion = -1;
        rec.lastAvailabilityReason = {};
    }
    publishAudioSnapshot();
}

// -----------------------------------------------------------------------------
void ApexTuneIntegrationCore::scheduleRerenderAfterLoad (const juce::String& clipId)
{
    // Bind the worker to the exact restored record and latest render request.
    std::uint64_t generation, ticket;
    {
        std::lock_guard<std::mutex> lock (recordsMutex_);
        auto* rec = findRecord (clipId);
        if (rec == nullptr || rec->state.useOriginalAudio || rec->state.notes.empty()) return;
        generation=rec->generation;
        ticket=++rec->renderTicket;
    }

    adapter_.scheduleBackgroundJob ([this, clipId, generation, ticket]
    {
        auto reportFailure = [this, clipId, generation, ticket](juce::String message)
        {
            adapter_.postToMessageThread([this, clipId, generation, ticket, message = std::move(message)]
            {
                bool current = false;
                {
                    std::lock_guard<std::mutex> lock(recordsMutex_);
                    if (auto* rec = findRecord(clipId))
                        current = rec->generation == generation && rec->renderTicket == ticket;
                }
                if (current) adapter_.showError("Vocal Tune", message);
            });
        };
        auto payload = adapter_.loadClipMonoAudio (clipId);
        if (payload.samples.empty() || payload.sampleRate <= 0.0)
        {
            reportFailure("Could not load the vocal audio for pitch rendering.");
            return;
        }

        // Re-use the restored notes (not fresh analysis) so the render exactly
        // matches the user's last edit session.
        std::vector<ApexTuneNote>     notes;
        ApexTuneSourceScan::Ptr prior;
        int renderVer = 0;
        {
            std::lock_guard<std::mutex> lock (recordsMutex_);
            auto* rec = findRecord (clipId);
            if (!rec || rec->generation!=generation || rec->renderTicket!=ticket) return;
            prior     = rec->detected;
            notes     = rec->state.notes;
            renderVer = rec->state.renderVersion;
        }

        const auto scan = ApexTuneSourceScan::acquire (payload.sourceFile, payload.samples,
                                                        payload.sampleRate, prior);
        ApexSibilantDetectorCore::markOverlappingNotes(notes, scan->sibilants);

        auto res = ApexTuneProcessor::renderRegion (
                       payload.samples.data(), (int) payload.samples.size(),
                       payload.sampleRate, scan->analysis, notes, scan->sibilants);

        if (! res.success)
        {
            reportFailure("Pitch render failed: " + res.errorMessage);
            return;
        }

        {
            std::lock_guard<std::mutex> lock (recordsMutex_);
            auto* current=findRecord(clipId);
            if(!current || current->generation!=generation || current->renderTicket!=ticket
                || current->state.renderVersion!=renderVer) return;
            auto& rec=*current;
            rec.tunedAudio          = std::make_shared<const std::vector<float>> (std::move (res.audio));
            rec.tunedSampleRate     = res.sampleRate;
            rec.cachedRenderVersion = renderVer;
            // A newer editor may have already published its own scan.
            if (rec.detected == prior) rec.detected = scan;
            DBG ("[VOCAL TUNE] scheduleRerenderAfterLoad: clip=" + clipId
                 + " samples=" + juce::String ((int) (rec.tunedAudio != nullptr ? rec.tunedAudio->size() : 0))
                 + " version=" + juce::String (renderVer));
        }
        publishAudioSnapshot();
    });
}

// -----------------------------------------------------------------------------
juce::StringArray ApexTuneIntegrationCore::installedClips() const
{
    juce::StringArray ids;
    std::lock_guard<std::mutex> lock(recordsMutex_);
    for (const auto& [id, record] : records_)
        if (record.state.analyzed || record.analysisPending) ids.add(id);
    ids.sort(false);
    return ids;
}

int ApexTuneIntegrationCore::localTuneStatus(const juce::String& id) const
{
    std::lock_guard<std::mutex> lock(recordsMutex_);
    auto* rec=findRecord(id);
    if (!rec || !rec->state.hasLocalTune()) return -1;
    return rec->state.clipLocal && !rec->bypassed ? 1 : 0;
}

juce::StringArray ApexTuneIntegrationCore::trackTuneClips(bool includeLocal) const
{
    juce::StringArray ids;
    std::lock_guard<std::mutex> lock(recordsMutex_);
    for (const auto& [id,rec] : records_)
        if (rec.state.analyzed && rec.state.hasTrackTune() && (includeLocal || !rec.state.clipLocal))
            ids.add(id);
    return ids;
}

void ApexTuneIntegrationCore::openClipPropertiesTune(const juce::String& id)
{
    if (id.isEmpty()) return;
    bool switchNow=false;
    {
        std::lock_guard<std::mutex> lock(recordsMutex_);
        auto& rec=getOrCreateRecord(id);
        if (!rec.activeSession) rec.requestLocal=true;
        else switchNow=!rec.state.clipLocal;
    }
    if (switchNow) changeSource(id,true);
    openEditorForClip(id);
}

void ApexTuneIntegrationCore::toggleLocalTune(const juce::String& id)
{
    bool local=false;
    {
        std::lock_guard<std::mutex> lock(recordsMutex_);
        auto* rec=findRecord(id);
        if (!rec || !rec->state.hasLocalTune()) return;
        local=rec->state.clipLocal;
    }
    if (local) toggleEffectBypass(id);
    else changeSource(id,true);
}

void ApexTuneIntegrationCore::toggleTrackPower(const juce::String& id)
{
    bool local=false, hasOther=false;
    {
        std::lock_guard<std::mutex> lock(recordsMutex_);
        auto* rec=findRecord(id);
        if (!rec || !rec->state.analyzed) return;
        local=rec->state.clipLocal;
        hasOther=rec->state.alternate!=nullptr;
    }
    if (local) changeSource(id,false);
    else if (hasOther && !isBypassedForClip(id)) changeSource(id,true);
    else toggleEffectBypass(id);
}

void ApexTuneIntegrationCore::changeSource(const juce::String& id,bool local,bool keepPrevious)
{
    ApexTuneSessionCore* session=nullptr;
    bool needsRender=false;
    {
        std::lock_guard<std::mutex> lock(recordsMutex_);
        auto* rec=findRecord(id);
        if (!rec || !rec->state.analyzed || rec->state.clipLocal==local) return;
        session=rec->activeSession;
        ApexTuneClipState next;
        if (rec->state.alternate) next=*rec->state.alternate;
        else
        {
            // First use starts with this take's original detection, never
            // another source's corrected audio or edited note targets.
            if (!rec->detected) return;
            next.notes=rec->detected->originalNotes;
            next.analyzed=true;
            next.analysisVersion=rec->state.analysisVersion;
            next.useOriginalAudio=true;
        }
        if (next.followProjectScale)
            ApexScaleSnapCore::parseProjectKey(projectKey_,next.scaleRoot,next.scaleType);
        if (keepPrevious) next.bypassed=false;
        ++rec->renderTicket;
        if (session) session->cancelDeferredRender();
        rec->state.switchSource(std::move(next),keepPrevious);
        rec->bypassed=rec->state.bypassed;
        std::swap(rec->tunedAudio,rec->otherAudio);
        std::swap(rec->tunedSampleRate,rec->otherRate);
        std::swap(rec->cachedRenderVersion,rec->otherVersion);
        if (!keepPrevious)
        {
            rec->otherAudio.reset(); rec->otherVersion=-1; rec->otherRate=0.;
        }
        if (rec->cachedRenderVersion!=rec->state.renderVersion || rec->state.useOriginalAudio)
        {
            rec->tunedAudio.reset(); rec->cachedRenderVersion=-1; rec->tunedSampleRate=0.;
        }
        needsRender=!rec->tunedAudio && !rec->state.useOriginalAudio && !rec->state.notes.empty();
        if (session) session->getMutableState()=rec->state;
    }
    publishAudioSnapshot();
    if (session)
    {
        session->getEditor().sourceChanged(keepPrevious);
        session->getEditor().setProjectKey(projectKey_);
        if (needsRender) renderForSession(*session);
    }
    else if (needsRender) scheduleRerenderAfterLoad(id);
    adapter_.markProjectDirty();
}

void ApexTuneIntegrationCore::removeTuneSource(const juce::String& id,bool local)
{
    bool both=false,active=false;
    {
        std::lock_guard<std::mutex> lock(recordsMutex_);
        auto* rec=findRecord(id);
        if (!rec) return;
        both=rec->state.alternate!=nullptr;
        active=rec->state.clipLocal==local;
        if (!active && !both) return;
        if (!active)
        {
            rec->state.alternate.reset();
            rec->otherAudio.reset(); rec->otherVersion=-1; rec->otherRate=0.;
            if (auto* s=rec->activeSession)
            {
                s->getMutableState().alternate.reset();
                s->getEditor().discardInactiveHistory();
            }
        }
    }
    if (!active) adapter_.markProjectDirty();
    else if (both) changeSource(id,!local,false);
    else removeEffect(id);
}

void ApexTuneIntegrationCore::removeEffect(const juce::String& clipId)
{
    if (!hasEditingState(clipId)) return;
    onClipDeleted(clipId);
    adapter_.markProjectDirty();
}

void ApexTuneIntegrationCore::toggleEffectBypass(const juce::String& clipId)
{
    if (!hasEditingState(clipId)) return;
    setBypassedForClip(clipId, !isBypassedForClip(clipId));
    adapter_.markProjectDirty();
}

void ApexTuneIntegrationCore::clearProject()
{
    // The project restore gate has suspended live playback. Invalidate old
    // worker tickets before any session destructor can flush a deferred edit.
    {
        std::lock_guard<std::mutex> lock(recordsMutex_);
        records_.clear();
        missingAvailabilityReasons_.clear();
    }
    trackWindows_.clear();
    adapter_.closeProjectEditors();
    publishAudioSnapshot();
}

void ApexTuneIntegrationCore::onClipDeleted (const juce::String& clipId)
{
    juce::Component::SafePointer<ApexTuneEditorComponent> editor;
    {
        std::lock_guard<std::mutex> lock(recordsMutex_);
        missingAvailabilityReasons_.erase(clipId);
        auto it = records_.find(clipId);
        if (it == records_.end()) return;
        if (auto* session = it->second.activeSession) editor = &session->getEditor();
        records_.erase(it);
    }
    publishAudioSnapshot();
    // Closing the view can call handleSessionClosed, which also needs the lock.
    if (editor) editor->closeEditor();
}

// -----------------------------------------------------------------------------
void ApexTuneIntegrationCore::setBypassedForClip (const juce::String& clipId, bool b)
{
    {
        std::lock_guard<std::mutex> lock (recordsMutex_);
        auto& rec = getOrCreateRecord (clipId);
        rec.bypassed       = b;
        rec.state.bypassed = b;
        if (rec.activeSession)
        {
            rec.activeSession->getMutableState().bypassed = b;
            rec.activeSession->getEditor().setBypassed(b);
        }
        logAvailabilityTransition (rec, clipId, b ? "bypassed" : "bypass_disabled");
    }
    publishAudioSnapshot();
}

bool ApexTuneIntegrationCore::isBypassedForClip (const juce::String& clipId) const
{
    std::lock_guard<std::mutex> lock (recordsMutex_);
    const auto* rec = findRecord (clipId);
    return (rec != nullptr) && rec->bypassed;
}

// -----------------------------------------------------------------------------
void ApexTuneIntegrationCore::handleSessionStateModified (ApexTuneSessionCore& session)
{
    {
        std::lock_guard<std::mutex> lock (recordsMutex_);
        auto* current=findRecord(session.getClipId());
        if(!current || current->activeSession!=&session) return;
        auto& rec=*current;
        rec.state = session.getState();
        if (rec.state.useOriginalAudio)
        {
            ++rec.renderTicket;
            rec.tunedAudio.reset();
            rec.tunedSampleRate = 0;
            rec.cachedRenderVersion = -1;
        }
        rec.lastAvailabilityReason = {};
    }

    // Publish the edit immediately so the audio callback sees that a render
    // is required even before the deferred worker has produced its first PCM.
    publishAudioSnapshot();

    if (session.getState().useOriginalAudio)
    {
        session.getEditor().setRenderInProgress(false);
    }
    else session.requestDeferredRender();
    adapter_.markProjectDirty();
}

void ApexTuneIntegrationCore::attachSessionCallbacks (ApexTuneSessionCore& session)
{
    session.onStateModified = [this] (ApexTuneSessionCore& s)
    {
        handleSessionStateModified (s);
    };

    session.onRenderRequested = [this] (ApexTuneSessionCore& s)
    {
        handleSessionRenderRequested (s);
    };

    session.onBypassChanged = [this] (ApexTuneSessionCore& s, bool bypassed)
    {
        handleSessionBypassChanged (s, bypassed);
    };

    session.onSessionClosed = [this] (ApexTuneSessionCore& s)
    {
        handleSessionClosed (s);
    };
}

void ApexTuneIntegrationCore::handleSessionRenderRequested (ApexTuneSessionCore& session)
{
    renderForSession (session);
}

void ApexTuneIntegrationCore::handleSessionBypassChanged (ApexTuneSessionCore& session, bool bypassed)
{
    session.getMutableState().bypassed = bypassed;
    session.getEditor().setBypassed(bypassed);
    {
        std::lock_guard<std::mutex> lock (recordsMutex_);
        auto* current=findRecord(session.getClipId());
        if(!current || current->activeSession!=&session) return;
        auto& rec=*current;
        rec.bypassed       = bypassed;
        rec.state.bypassed = bypassed;
        adapter_.markProjectDirty();
    }
    publishAudioSnapshot();
}

void ApexTuneIntegrationCore::handleSessionClosed (ApexTuneSessionCore& session)
{
    adapter_.endAudition(session.getMonoPtr());
    std::lock_guard<std::mutex> lock (recordsMutex_);
    auto* rec = findRecord (session.getClipId());
    if (rec != nullptr && rec->activeSession==&session)
    {
        rec->state         = session.getState();
        rec->activeSession = nullptr;
    }
}

}} // namespace apex::vocaltune

// =============================================================================
//  ApexTuneIntegrationCore.h
//  The single entry point APEX calls to integrate vocal tune.
//
//  Drop-in: Source/VocalTuneCore/ApexTuneIntegrationCore.h
//  Depends on: JUCE, ApexTuneTypes.h, IApexTuneEngineAdapter.h.
//  Touches:    nothing else in the APEX codebase.
//
//  Lifecycle:
//   APEX creates ONE instance at app startup, hands it an IEngineAdapter,
//   and calls into it from various subsystems. Destruction happens at app
//   shutdown.
//
//  APEX integration checklist (each is a SINGLE call site in APEX code):
//
//   [1] App startup:
//         integrationCore_ = std::make_unique<ApexTuneIntegrationCore>(adapter);
//
//   [2] Right-click clip menu builder:
//         menu.addItem ("Vocal Tune", [this, clipId]
//             { integrationCore_->openEditorForClip (clipId); });
//
//   [3] Playback audio fetch (per clip, per processBlock):
//         if (auto* tuned = integrationCore_->getTunedAudioForClip (clipId))
//             playFromBuffer (*tuned);     // use tuned audio
//         else
//             playFromOriginal();          // dry source -- bypass, missing,
//                                          // or no edits yet
//
//   [4] Offline export -- if the export path uses the same clip-fetch as
//       playback, no extra call is needed (export gets tuned audio for free).
//
//   [5] Project save (in your project serializer, for each audio clip):
//         if (auto state = integrationCore_->getClipState (clipId))
//             clipTree.appendChild (
//                 ApexTuneProjectStateCore::toValueTree (*state), nullptr);
//
//   [6] Project load (in your project deserializer, for each audio clip):
//         if (auto stateTree = clipTree.getChildWithName (
//                 ApexTuneProjectStateCore::idRoot); stateTree.isValid())
//         {
//             ApexTuneClipState s;
//             if (ApexTuneProjectStateCore::fromValueTree (stateTree, s))
//                 integrationCore_->restoreClipState (clipId, std::move (s));
//         }
//
//   [7] Clip deletion (if your clip model has explicit delete):
//         integrationCore_->onClipDeleted (clipId);
//
//  All other behavior -- analysis worker scheduling, editor window display,
//  render caching, dirty-marking -- is handled inside IntegrationCore via
//  the adapter.
// =============================================================================

#pragma once

#include "ApexTuneTypes.h"
#include "ApexSibilantDetectorCore.h"
#include "IApexTuneEngineAdapter.h"
#include "../UICore/ForensicAuditWindow.h"

#include <unordered_map>
#include <mutex>
#include <cstdint>

namespace apex { namespace vocaltune {

class ApexTuneSessionCore;
class ApexTuneEditorComponent;
struct ApexTuneSourceScan;

class ApexTuneIntegrationCore
{
public:
    explicit ApexTuneIntegrationCore (IApexTuneEngineAdapter& adapter);
    ~ApexTuneIntegrationCore();

    // -------------------------------------------------------------------------
    //  Entry point [2]: user picked "Vocal Tune" on a clip.
    //  Idempotent -- safe to call multiple times for the same clip; only
    //  one editor opens.
    // -------------------------------------------------------------------------
    void setProjectKey(const juce::String& key);
    void openEditorForClip (const juce::String& clipId);
    void openClipPropertiesTune(const juce::String& clipId);
    int localTuneStatus(const juce::String& clipId) const;
    void toggleLocalTune(const juce::String& clipId);
    void toggleTrackPower(const juce::String& clipId);
    void removeTuneSource(const juce::String& clipId, bool local);
    juce::StringArray trackTuneClips(bool includeLocal = false) const;
    void openEditorForTrack(const juce::String& trackId, std::vector<TuneTrackClip>, const juce::String& selected);

    // -------------------------------------------------------------------------
    //  Entry point [3]: playback / export wants the clip's audio.
    //  A missing tuned buffer can mean bypass (play dry) or an edited clip
    //  awaiting its first render (do not play dry). Use readTunedAudio() to
    //  distinguish these states. Both accessors read a published snapshot
    //  without a mutex on the audio thread.
    // -------------------------------------------------------------------------
    //  The shared_ptr keeps the tuned PCM alive for the duration of the block.
    std::shared_ptr<const std::vector<float>> getTunedAudioForClip (const juce::String& clipId) const noexcept;

    // The audio and its sample rate MUST come from the same published version.
    struct TunedAudioRead
    {
        std::shared_ptr<const std::vector<float>> audio;
        double sampleRate = 0.0;
        // A committed render exists even when bypass selects dry playback.
        // Used only for stable initial clip gain, never to select PCM.
        bool hasRenderedSource = false;
        bool renderRequired = false;
        bool valid() const noexcept { return audio && !audio->empty() && sampleRate > 0.0; }
    };
    TunedAudioRead readTunedAudio (const juce::String& clipId) const noexcept;

    // Full-source coordinates: never shift note positions by timeline offset.
    struct EditSnapshot
    {
        ApexTuneClipState state;
        TunedAudioRead render;
        int cachedRenderVersion = -1;
    };
    // Supplied only by the project host. Transfer plug-ins have no clip identity.
    std::function<void(EditSnapshot, ApexTuneEditorComponent&)> onReplaceClip;
    bool captureEditSnapshot (const juce::String& clipId, EditSnapshot& out,
                              bool allowOpenEditor = false) const;
    bool restoreEditSnapshot (const juce::String& clipId, const EditSnapshot& snapshot);
    bool matchesEditSnapshot (const juce::String& clipId, const EditSnapshot& snapshot,
                              bool allowOpenEditor = false) const;
    // Clone only to an unused ID; do not overwrite a session or newer edits.
    bool cloneEditSnapshotForSplit (const juce::String& sourceId, const juce::String& destinationId,
                                    const EditSnapshot& snapshot);


    // Sample rate of the cached tuned audio for `clipId`.
    // Returns 0.0 if no tuned audio is available.
    double getTunedAudioSampleRate (const juce::String& clipId) const;

    // -------------------------------------------------------------------------
    //  Entry point [5]: project save asks for serializable state.
    //  Returns the stored state or nullopt if this clip has none.
    // -------------------------------------------------------------------------
    const ApexTuneClipState* getClipState (const juce::String& clipId) const;
    bool hasEditingState (const juce::String& clipId) const;

    // -------------------------------------------------------------------------
    //  Entry point [6]: project load restores per-clip state.
    // -------------------------------------------------------------------------
    void restoreClipState (const juce::String& clipId, ApexTuneClipState state);

    // -------------------------------------------------------------------------
    //  Called by ProjectManager after restoring state for a clip that already
    //  has notes (was previously analyzed + rendered). Schedules a background
    //  load → analyze → render so tuned audio is warm without opening the editor.
    // -------------------------------------------------------------------------
    void scheduleRerenderAfterLoad (const juce::String& clipId);

    // -------------------------------------------------------------------------
    //  Entry point [7]: clip deleted in APEX.
    // -------------------------------------------------------------------------
    juce::StringArray installedClips() const;
    void removeEffect(const juce::String& clipId);
    void toggleEffectBypass(const juce::String& clipId);
    void onClipDeleted (const juce::String& clipId);
    void clearProject();

    // -------------------------------------------------------------------------
    //  Bypass control. When true, getTunedAudioForClip() always returns
    //  nullptr regardless of renders cached, so APEX plays the dry source.
    //  Per-clip.
    // -------------------------------------------------------------------------
    void setBypassedForClip (const juce::String& clipId, bool bypassed);
    bool isBypassedForClip  (const juce::String& clipId) const;

private:
    // Per-clip persistent record kept across editor sessions.
    struct ClipRecord
    {
        ApexTuneClipState   state;
        std::uint64_t generation = 0;
        std::uint64_t renderTicket = 0;
        std::uint64_t analysisTicket = 0;
        bool analysisPending = false;
        bool requestLocal = false;
        std::shared_ptr<const std::vector<float>> otherAudio;
        double otherRate = 0.;
        int otherVersion = -1;
        std::function<bool()> pendingEditorWanted; // read and written on message thread
        std::shared_ptr<const ApexTuneSourceScan> detected;
        std::shared_ptr<const std::vector<float>> tunedAudio;   // last render output (shared ownership)
        double              tunedSampleRate = 0.0;
        int                 cachedRenderVersion = -1;
        bool                bypassed = false;
        juce::String         lastAvailabilityReason;

        // Set while an editor session is active for this clip; null otherwise.
        ApexTuneSessionCore* activeSession = nullptr;
    };

    IApexTuneEngineAdapter& adapter_;

    mutable std::mutex                            recordsMutex_;
    std::uint64_t nextGeneration_ = 1; // guarded by recordsMutex_
    std::unordered_map<juce::String, ClipRecord>  records_;
    juce::String projectKey_; // message thread
    mutable std::unordered_map<juce::String, juce::String> missingAvailabilityReasons_;

    // ── RT-safe snapshot for audio thread (avoids recordsMutex_ on audio thread) ──
    struct ClipAudioSnapshot
    {
        std::shared_ptr<const std::vector<float>> tunedAudio;   // shared ownership — never dangles
        double tunedSampleRate = 0.0;
        bool bypassed = false;
        bool renderRequired = false;
    };
    struct AudioSnapshot
    {
        std::unordered_map<juce::String, ClipAudioSnapshot> clips;
    };
    // Published with a release store, acquired lock-free on the audio thread
    // (previously guarded by snapshotMutex_ — a std::mutex taken up to 3x per
    // clip per audio block).
    std::shared_ptr<const AudioSnapshot> publishedAudioSnapshot_;

    /** Build and publish an immutable audio snapshot from the records map.
     *  MUST be called from the message thread after any render/bypass/state change. */
    void publishAudioSnapshot();

    // --- Internal helpers ---------------------------------------------------
    ClipRecord& getOrCreateRecord  (const juce::String& clipId);
    ClipRecord* findRecord         (const juce::String& clipId);
    const ClipRecord* findRecord   (const juce::String& clipId) const;

    using SessionReady = std::function<void(std::unique_ptr<ApexTuneSessionCore>)>;
    std::unordered_map<juce::String, juce::Component::SafePointer<juce::Component>> trackWindows_;
    void runAnalysisJob(const juce::String& clipId, SessionReady ready = {}, std::function<bool()> wanted = {});
    std::unique_ptr<ApexTuneSessionCore> makeSession(const juce::String& clipId,
                           ApexTuneAudioPayload payload,
                           std::shared_ptr<const ApexTuneSourceScan> scan);
    void attachSessionCallbacks (ApexTuneSessionCore& session);
    void changeSource(const juce::String& id, bool local, bool keepPrevious=true);
    void requestReplacement(ApexTuneSessionCore& session);
    void replaceRenderedClip(ApexTuneSessionCore& session);
    void renderForSession (ApexTuneSessionCore& session, bool replaceWhenReady = false);
    void handleSessionStateModified (ApexTuneSessionCore& session);
    void handleSessionRenderRequested (ApexTuneSessionCore& session);
    void handleSessionBypassChanged (ApexTuneSessionCore& session, bool bypassed);
    void handleSessionClosed (ApexTuneSessionCore& session);
    static void logAvailabilityTransition (ClipRecord& rec,
                                           const juce::String& clipId,
                                           const juce::String& reason);
    static void logMissingAvailabilityTransition (std::unordered_map<juce::String, juce::String>& reasons,
                                                  const juce::String& clipId,
                                                  const juce::String& reason);

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ApexTuneIntegrationCore)
};

}} // namespace apex::vocaltune

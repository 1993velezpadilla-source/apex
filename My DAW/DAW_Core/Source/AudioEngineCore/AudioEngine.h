#pragma once
#include "../UtilityCore/PluginDspPolicy.h"
#include <JuceHeader.h>
#include "../TrackCore/Track.h"
#include "../ClipCore/Clip.h"
#include "../TransportCore/TransportController.h"
#include "../RoutingCore/RoutingGraph.h"
#include "../RoutingCore/RoutingSnapshot.h"
#include "../RoutingCore/RoutingSnapshotPublisher.h"
#include "../SoundEngineCore/ApexSoundEngineNucleus.h"
#include "../SoundEngineCore/ApexClipGainFadeCore.h"
#include "../SoundEngineCore/PlaylistCallbackAudit.h"
#include "../SoundEngineCore/PlaylistAuditSession.h"
#include <array>
#include "AudioFileManager.h"
#include "VolumeRampCore.h"
#include "TrackFreezeCore.h"
#include "ConnectionGainRampCore.h"
#include "MuteFadeCore.h"
#if JUCE_ANDROID
#include "ClipReadEdge.h"
#include "../SoundEngineCore/PlaybackReadAhead.h"
#include "../SoundEngineCore/AnticipativeClips.h"
#include "../UICore/GraphicsQuality.h"
#endif
#include "../MasterCore/MasterPdcCore.h"
#include "../PDCCore/LiveMonitoringBypassCore.h"
#if defined(APEX_ENABLE_EXPERIMENTAL_GRAPH_PDC_PREFLIGHT) && APEX_ENABLE_EXPERIMENTAL_GRAPH_PDC_PREFLIGHT
#include "../PDCCore/ProgrammeRoutePdcSnapshotHandoffResearchCore.h"
#endif
#include "../MeteringCore/MeteringFacadeCore.h"
#include "../PluginHostCore/PluginChainCore.h"
#include "../PluginHostCore/VocalPlaybackScope.h"
#include "../PluginHostCore/PluginPlayheadInfoCore.h"
#include "../PluginHostCore/ClipRegionPluginCore.h"
#include "../FolderBusCore/FolderBusStateModel.h"
#include "../MidiCore/MidiInputCore.h"
#include "../InputMonitorCore/TrackInputProcessorCore.h"
#include "../RecordingCore/RecordingInputValidityCore.h"
#include "../RenderCore/StemRouteMaskCore.h"
#include "../AutomationCore/AutomationManagerCore.h"
#include "../Automation/AutomationSystemCore.h"
#include "../Automation/AutomationTrackVolumePlaybackCore.h"
#include "../Automation/AutomationTrackPanPlaybackCore.h"
#include "../Automation/AutomationTrackMutePlaybackCore.h"
#include "../Automation/AutomationTrackSoloPlaybackCore.h"
#include "../TapeStop/TapeStopProcessorCore.h"
#include "../VocalTuneCore/ApexTuneIntegrationCore.h"
// TimePitch DSP nuclei
#include "../../Builds/VisualStudio2026/ArrangementEditor/TimePitchDSPCore.h"
#include "../../Builds/VisualStudio2026/ArrangementEditor/ClipIndependentPitchCore.h"
#include "../../Builds/VisualStudio2026/ArrangementEditor/PitchSmootherCore.h"
#include "../../Builds/VisualStudio2026/ArrangementEditor/VoiceTransformDSPCore.h"
#include "../MidiCore/PianoRollPlaybackCore.h"
#include "../MidiCore/VirtualMidiKeyboardCore.h"
#include "../StepSequencerCore/StepSequencerModel.h"
#include "../StepSequencerCore/StepSequencerPlaybackCore.h"
#include "../ClipCore/PatternClip.h"
#include "../../Builds/VisualStudio2026/ArrangementEditor/VoiceTransformMapperCore.h"
#include "../UICore/ForensicAuditWindow.h"
#include <cstdint>
#include <map>
#include <memory>
#include <atomic>
#include <unordered_map>
#include <unordered_set>
#include <unordered_set>
#include <limits>
#include <optional>

// Audio-thread logging must be OFF in Release builds.
// Set to 1 only for targeted debug sessions, then revert to 0.
#ifndef APEX_AUDIO_DEBUG_LOGS
#define APEX_AUDIO_DEBUG_LOGS 0
#endif

#if ! APEX_AUDIO_DEBUG_LOGS
#undef DBG
#define DBG(x) do {} while (false)
#endif

// ═══════════════════════════════════════════════════════════════════════════
// FORENSIC AUDIT — Path Counters
// Track which audio processing path is actually being used at runtime.
// ═══════════════════════════════════════════════════════════════════════════
namespace PitchAuditCore {
    inline std::atomic<int> normalPathHits{0};
    inline std::atomic<int> independentPitchPathHits{0};
    inline std::atomic<int> stretchOnlyPathHits{0};
    inline std::atomic<int> oldTimePitchDSPHits{0};
    inline std::atomic<int> resampleTapeHits{0};
}

namespace DAW {

static inline float applyClipFadeCurve(float x, int curve = 0) noexcept
{
    return SoundEngine::ApexClipGainFadeCore::curve(x, curve);
}

static inline void sanitizeStereoBuffer(juce::AudioBuffer<float>& buffer, int numSamples) noexcept
{
    const int channels = juce::jmin(2, buffer.getNumChannels());
    constexpr float subnormalFloor = 1.0e-30f;

    for (int ch = 0; ch < channels; ++ch)
    {
        auto* data = buffer.getWritePointer(ch);
        for (int s = 0; s < numSamples; ++s)
        {
            float v = data[s];
            if (!std::isfinite(v) || std::abs(v) < subnormalFloor)
                data[s] = 0.0f;
        }
    }
}

/**
 * AudioEngine — real-time audio processor.
 *
 * Processes nodes in routing-graph topological order:
 *   Track nodes → Bus nodes → Master node → hardware output.
 *
 * Per-node: source rendering, plugin inserts, volume, pan, mute/solo,
 *           send taps (pre/post), peak metering.
 *
 * All audio MUST pass through the Master node before reaching hardware.
 * NO track or bus may bypass Master in default routing.
 *
 * Thread safety: process() runs on the audio thread.
 * All shared state uses atomics or lock-free reads.
 */
class AudioEngine : public juce::Timer
{
public:
    using PostFaderRecordTap = void (*)(void* context,
                                        const TrackID& trackId,
                                        const juce::AudioBuffer<float>& postFaderBuffer,
                                        int numSamples,
                                        bool captureThisBlock) noexcept;

    AudioEngine() = default;
    TrackFreezeStore& freezes() noexcept { return freezes_; }

    // Called only by the offline worker, with the device callback drained.
    void setFreezeCapture(TrackFreezeAudio* capture) noexcept { freezeCapture_ = capture; }

    std::unique_ptr<TrackFreezeAudio> prepareTrackFreeze(const TrackID& target,
        int64_t projectFrames, juce::String& error, size_t budget = TrackFreezeStore::byteLimit,
        int through = 0)
    {
        const auto fail = [&](const juce::String& message) -> std::unique_ptr<TrackFreezeAudio>
        {
            error = message;
            return {};
        };
        if (!tracks_ || !routing_ || !std::isfinite(sampleRate_) || sampleRate_ <= 0 || projectFrames <= 0)
            return fail("Load a project with audio before freezing.");
        auto result = std::make_unique<TrackFreezeAudio>();
        result->graph = routing_->getSnapshotPublisher().get();
        const auto chains = getPluginChainsSnapshotRT();
        if (!result->graph || target.isEmpty())
            return fail("The track is not available.");
        const PluginChainCore* targetChain = nullptr;
        if (chains)
            if (auto it = chains->find(target); it != chains->end())
                targetChain = it->second.get();
        if (through != 0)
        {
            if (!targetChain || !targetChain->canFreezeThrough(through))
                return fail("Select a loaded audio effect in a compatible chain.");
            // A cache past the last insert must include the global wet/dry
            // mix. There is no next slot at which to capture a prefix.
            if (!targetChain->hasInsertAfter(through)) through = 0;
        }
        result->through = through;
        const auto& graph = *result->graph;
        std::vector<juce::String> sources;
        for (const auto& node : graph.nodes)
            if (node.trackId == target && node.active) { sources.push_back(node.id); break; }
        if (sources.empty()) return fail("The selected track is not routed.");
        // Follow the graph backwards. Include sends, shared inputs and sidechains
        // regardless of whether a source is also routed to the master.
        for (size_t i=0; i<sources.size(); ++i)
            for (const auto& edge : graph.edges)
            {
                if (edge.destNodeId != sources[i] || !edge.active || edge.bypassed) continue;
                if (edge.retiring) return fail("Let the routing change finish, then try again.");
                if (std::find(sources.begin(), sources.end(), edge.sourceNodeId) == sources.end())
                    sources.push_back(edge.sourceNodeId);
            }
        result->target = target;
        result->rate = sampleRate_;
        result->tempo = transport_ ? transport_->getTempo() : getCurrentTempo();
        result->media = audioFiles_ ? audioFiles_->getChangeGeneration() : 0;
        result->lanes = apex::automation::AutomationLaneStore::getInstance().getChangeGeneration();
        if (automationManager_)
            if (const auto snap = automationManager_->getSnapshotPublisher().get())
                result->automation = snap->version;
        for (int i=0; i<tracks_->getNumTracks(); ++i)
            if (auto* track = tracks_->getTrack(i); track && track->isSoloed())
                return fail("Turn off Solo before freezing to include the whole input mix.");
        double tail = 0.0;
        for (const auto& id : sources)
        {
            auto node = std::find_if(graph.nodes.begin(),graph.nodes.end(),
                [&](const auto& value) { return value.id == id; });
            if (node == graph.nodes.end() || !node->active || node->type == RoutingNodeType::Master
                || node->type == RoutingNodeType::Hardware)
                return fail("Freeze needs a recorded source. Check hardware and master routing.");
            auto* t = tracks_->getTrack(node->trackId);
            if (!t || t->isMaster() || t->getRole() == TrackRole::MIDI || t->getRole() == TrackRole::Instrument)
                return fail("Freeze is available for audio tracks and buses with recorded inputs.");
            if (t->isArmed() || t->getMonitoringState().getMode() == InputMonitorMode::On)
                return fail("Disarm " + t->getName() + " and turn off live monitoring before freezing.");
            TrackFreezeAudio::Input in;
            in.track = node->trackId;
            in.node = id;
            in.bucket = TrackFreezeEdits::index(in.track);
            const bool partial = through > 0 && in.track == target;
            if (partial)
            {
                in.revision = TrackFreezeEdits::inputRevision(in.bucket);
                for (int index=0; index<through; ++index)
                    result->insertRevisions.push_back(TrackFreezeEdits::slotRevision(in.bucket, static_cast<size_t>(index)));
            }
            else in.revision = TrackFreezeEdits::revision(in.bucket);
            in.trim = t->getInputTrim().getTargetGainDb();
            in.role = static_cast<int>(t->getRole());
            in.automationMuted = t->isAutomationMuted();
            in.volume = t->getVolume();
            in.pan = t->getPan();
            in.muted = t->isMuted();
            in.inverted = t->isPolarityInverted();
            result->inputs.push_back(in);
            if (in.track == target && node->type == RoutingNodeType::Track)
                result->clipsOnly = !targetChain || targetChain->getNumActiveSlots() == 0;
            if (!chains) continue;
            auto chain = chains->find(in.track);
            if (chain == chains->end() || !chain->second) continue;
            // A live suffix owns its own latency and tails. Include only
            // upstream and baked inserts in the cache length calculation.
            const int limit = partial ? through : chain->second->getNumSlots();
            for (int index=0; index<limit; ++index)
                if (auto* slot = chain->second->getSlot(index))
                {
                    tail += slot->getLatencySamples() / sampleRate_;
                    if (slot->isEffectBypassed()) continue;
                    if (auto* processor = slot->getProcessor())
                    {
                        const double seconds = processor->getTailLengthSeconds();
                        if (!std::isfinite(seconds) || seconds < 0.)
                            return fail("This effect does not report a finite tail.");
                        tail += seconds;
                    }
                }
        }
        if (clips_)
        {
            juce::ScopedLock guard(clips_->getLock());
            bool hasSource = false;
            for (auto* clip : clips_->getAllClips())
                if (clip && !clip->isMuted() && clip->isPlaylistAudible() &&
                    result->dependsOn(clip->getTrackID()))
                {
                    if (clip->getType() != ClipType::Audio)
                        return fail("Render MIDI or patterns to audio before freezing.");
                    result->observeClip(clip->getID());
                    hasSource = true;
                }
            if (!hasSource) return fail("No active audio clips feed this track or bus.");
        }
        const double extra = std::ceil(sampleRate_ * std::max(2.0, tail));
        const auto limit = std::min(budget, TrackFreezeStore::byteLimit) / (sizeof(float)*2);
        if (!(extra <= static_cast<double>(limit)) || static_cast<uint64_t>(projectFrames) > limit
            || !result->allocate(projectFrames + static_cast<int64_t>(extra), limit * sizeof(float)*2))
            return fail("Not enough freeze memory for this duration and effects tail. Unfreeze another track first.");
        return result;
    }


   #if JUCE_ANDROID
    int getClipRecoveryCount() const noexcept { return clipRecoveries_.load(std::memory_order_relaxed); }
   #endif

    // Research/QA only: configure or remove after device callbacks drain.
    // No application feature enables this path. Publication is single-writer.
    using PlaylistAudit=SoundEngine::PlaylistCallbackAudit;
    void setPlaylistCallbackAuditForTests(std::unique_ptr<PlaylistAudit> audit) noexcept
    {
        playlistAuditSession_.reset();
        playlistAuditTrack_=nullptr;
        playlistAuditTrackId_.clear();
        playlistAuditProofKnown_=false;
        playlistAuditProofEligible_=false;
        playlistAuditClipStamps_.clear();
        playlistCallbackAudit_=std::move(audit);
    }

    // Research/QA only: caller must drain the existing audio callback gate
    // before configuration or destruction, and before deleting the track.
    bool configurePlaylistAuditSessionForTests(const TrackID& id,int capacity)
    {
        setPlaylistCallbackAuditForTests(nullptr);
        if(!tracks_ || !clips_ || !audioFiles_ || capacity<=0)return false;
        auto* track=tracks_->getTrack(id);
        if(!track)return false;
        auto audit=std::make_unique<PlaylistAudit>(id,capacity);
        auto session=std::make_unique<SoundEngine::PlaylistAuditSession>(
            *track,*clips_,*audioFiles_,*audit);
        playlistCallbackAudit_=std::move(audit);
        playlistAuditSession_=std::move(session);
        playlistAuditTrack_=track;
        playlistAuditTrackId_=id;
        return true;
    }

    template<class Proof>
    SoundEngine::PlaylistAuditSession::Status tickPlaylistAuditSessionForTests(
        uint64_t revision,bool stable,Proof&& proof)
    {
        using Status=SoundEngine::PlaylistAuditSession::Status;
        if(!playlistAuditSession_)return Status::Suspended;
        if(!tracks_ || tracks_->getTrack(playlistAuditTrackId_)!=playlistAuditTrack_)
        {
            playlistAuditSession_->invalidate();
            return Status::Suspended;
        }
        return playlistAuditSession_->tick(revision,sampleRate_,stable,
                                            std::forward<Proof>(proof));
    }
    // Conservative real-engine eligibility for a drained diagnostic tick.
    // Never inspect the audio-thread ramp maps while callbacks can run.
    // Check per-clip processing attachments in a stable, drained interval.
    // Recheck track-wide attachment/steady-ramp eligibility each drained tick.
    // Compare exact render parameters and audible order, not UI metadata.
    SoundEngine::PlaylistAuditSession::Status tickDrainedPlaylistAuditForTests(
        uint64_t revision,bool callbacksDrained,bool stable)
    {
        using Status=SoundEngine::PlaylistAuditSession::Status;
        if(!callbacksDrained || !stable)
        {
            invalidatePlaylistAuditSessionForTests();
            return Status::Suspended;
        }
        if(!playlistAuditSession_ || !tracks_ || !clips_ ||
           tracks_->getTrack(playlistAuditTrackId_)!=playlistAuditTrack_)
        {
            invalidatePlaylistAuditSessionForTests();
            return Status::Suspended;
        }
        auto proof=[this](const AudioClip& clip)
        {
            using Eligibility=SoundEngine::PlaylistIdentityRenderDescriptor::Eligibility;
            const auto id=clip.getID();
            if(clipRegionPlugins_ && clipRegionPlugins_->hasPluginsForClip(id))
                return Eligibility{};
            if(vocalTuneIntegration_)
            {
                const auto tuned=vocalTuneIntegration_->readTunedAudio(id);
                if(vocalTuneIntegration_->hasEditingState(id) ||
                   tuned.hasRenderedSource || tuned.audio)
                    return Eligibility{};
            }
            if(automationManager_)
            {
                const auto snapshot=automationManager_->getSnapshotPublisher().get();
                if(!snapshot)return Eligibility{};
                const auto trackId=clip.getTrackID();
                // Reject even disabled attachments: a later enable is an
                // eligibility-changing edit, not a new identity descriptor.
                const juce::String parameters[]={
                    AutomationLaneCore::makeClipGainParameterId(id),
                    AutomationLaneCore::makeClipPanParameterId(id),
                    AutomationLaneCore::makeClipFadeInParameterId(id),
                    AutomationLaneCore::makeClipFadeOutParameterId(id),
                    AutomationLaneCore::makeClipPitchParameterId(id),
                    AutomationLaneCore::makeClipStretchParameterId(id),
                    AutomationLaneCore::makeClipTapeStopParameterId(id),
                    AutomationLaneCore::trackTapeStopParameterId
                };
                for(const auto& parameter:parameters)
                    if(snapshot->findLaneRT(trackId,parameter))
                        return Eligibility{};
            }
            const auto gain=clip.getGain(),pan=clip.getClipPan();
            if(!std::isfinite(gain) || !std::isfinite(pan))return Eligibility{};
            const auto gainIt=lastClipGain_.find(clip.getID());
            const auto panIt=clipPanRampMap_.find(clip.getID());
            const auto targetPan=juce::jlimit(-1.0f,1.0f,pan);
            const bool gainSteady=gainIt!=lastClipGain_.end()
               #if APEX_DSP_OPTIMIZED
                && gainIt->second.has_value()
               #endif
                ? gainIt->second==gain
                : SoundEngine::ApexClipGainFadeCore::initialGain(
                    gain,clip.hasBakedStereoMix(),clip.hasPrintedVocalTune())==gain;
            const bool panSteady=panIt==clipPanRampMap_.end()
                || !panIt->second.initialised || panIt->second.smoothedPan==targetPan;
            return Eligibility{true,gainSteady && panSteady};
        };
        // Entire track must be eligible. A change in this aggregate proof
        // forces a fresh capture even if editor/visibility/cache revisions
        // did not advance (e.g. Vocal Tune or automation attachment edits).
        bool eligible=true;
        std::vector<PlaylistAuditClipStamp> stamps;
        {
            const juce::ScopedLock lock(clips_->getLock());
            for(auto* item:clips_->getClipsOnTrack(playlistAuditTrackId_))
            {
                if(!item){eligible=false;break;}
                if(item->isMuted() || !item->isPlaylistAudible())continue;
                const auto* clip=dynamic_cast<const AudioClip*>(item);
                if(!clip){eligible=false;break;}
                stamps.push_back(playlistAuditClipStamp(*clip));
                const auto result=proof(*clip);
                if(!result.attachmentsAbsent || !result.steadyGainAndPan)
                {eligible=false;break;}
            }
        }
        if(!playlistAuditProofKnown_ || eligible!=playlistAuditProofEligible_ ||
           stamps!=playlistAuditClipStamps_)
            playlistAuditSession_->invalidate();
        playlistAuditClipStamps_=std::move(stamps);
        playlistAuditProofKnown_=true;
        playlistAuditProofEligible_=eligible;
        // If eligibility is absent, the complete capture must fail; a
        // previous eligible generation must never be treated as current.
        return tickPlaylistAuditSessionForTests(revision,true,
            [&](const AudioClip& clip)
            {
                return eligible?proof(clip):
                    SoundEngine::PlaylistIdentityRenderDescriptor::Eligibility{};
            });
    }
    PlaylistAudit::Counts playlistAuditCountsForTests() const noexcept
    {
        return playlistCallbackAudit_?playlistCallbackAudit_->counts():PlaylistAudit::Counts{};
    }
    void invalidatePlaylistAuditSessionForTests() noexcept
    {
        playlistAuditProofKnown_=false;
        if(playlistAuditSession_)playlistAuditSession_->invalidate();
    }
    void setSubsystems(TrackManager* tracks, ClipManager* clips,
                       TransportController* transport, RoutingGraph* routing,
                       AudioFileManager* audioFiles = nullptr)
    {
        // The audit is project-specific and must not retain an old project's PCM.
        setPlaylistCallbackAuditForTests(nullptr);
        tracks_     = tracks;
        clips_      = clips;
        transport_  = transport;
        routing_    = routing;
        audioFiles_ = audioFiles;
    }

#if defined(APEX_ENABLE_EXPERIMENTAL_GRAPH_PDC_PREFLIGHT) && APEX_ENABLE_EXPERIMENTAL_GRAPH_PDC_PREFLIGHT
    // CONTROL THREAD ONLY. Allocate and publish an immutable graph PDC plan.
    // This does not enable the planner on the audio route.
    bool stageProgrammeGraphPdcPreflightOnControlThread(
        const RoutingSnapshot& graph,const std::map<TrackID,int>* latencies,
        int channels,double sampleRate)
    {
        const auto revision=graphPdcLatencyRevision_.load(std::memory_order_acquire);
        const auto timelineEpoch=graphPdcTimelineEpoch_.load(std::memory_order_acquire);
        const bool newTimeline=timelineEpoch!=
            graphPdcPreparedTimelineEpoch_.load(std::memory_order_acquire);
        // Control gate publishes preallocated routing bank. A monitoring gap
        // leaves the old V2 edge history stale, even when routing is identical.
        if(!graphPdcPreflight_.publishPrepared(
               graph,latencies,channels,sampleRate,newTimeline))
            return false;
        graphPdcPreparedLatencyRevision_.store(revision,std::memory_order_release);
        graphPdcPreparedTimelineEpoch_.store(timelineEpoch,std::memory_order_release);
        return true;
    }
    struct GraphPdcPreflightCounters {
        std::uint64_t matchingBlocks=0;
        std::uint64_t rejectedBlocks=0;
        std::uint64_t renderedBlocks=0;
        std::uint64_t monitoringFallbackBlocks=0;
        std::uint64_t legacyResyncs=0;
    };
    GraphPdcPreflightCounters getGraphPdcPreflightCounters() const noexcept
    {
        return {
            graphPdcMatchedBlocks_.load(std::memory_order_relaxed),
            graphPdcRejectedBlocks_.load(std::memory_order_relaxed),
            graphPdcRenderedBlocks_.load(std::memory_order_relaxed),
            graphPdcMonitoringFallbackBlocks_.load(std::memory_order_relaxed),
            graphPdcLegacyResyncs_.load(std::memory_order_relaxed)
        };
    }

    // Test-only source injection into the ACTUAL track, plugin and bus loops.
    // In the shipping desktop build this callback and its storage do not exist.
    using GraphPdcTrackInputForTests=void(*)(void*,const TrackID&,
                                            juce::AudioBuffer<float>&,int) noexcept;
    void setGraphPdcTrackInputForTests(void* context,
                                      GraphPdcTrackInputForTests callback) noexcept
    {
        graphPdcTrackInputContext_=context;
        graphPdcTrackInputForTests_=callback;
    }
    // Test-only insert latency DSP in ACTUAL Track/Bus render loops, after
    // plugin processing and before fader/mute/send routing. Removed entirely
    // from the shipping Desktop build by the compile-time research flag.
    using GraphPdcInsertForTests=void(*)(void*,const TrackID&,
                                        juce::AudioBuffer<float>&,int) noexcept;
    void setGraphPdcInsertForTests(void* context,
                                  GraphPdcInsertForTests callback) noexcept
    {
        graphPdcInsertContext_=context;
        graphPdcInsertForTests_=callback;
    }
    // Default OFF, never enabled by product code. Test runtime opt-in can
    // render programme PDC through actual Track/Bus route loops.
    void setExperimentalGraphPdcRenderEnabledForTests(bool enabled) noexcept
    {
        graphPdcRenderEnabled_.store(enabled,std::memory_order_release);
    }
    // The same delay dispatch used in track/bus loops, exposed for focused
    // JUCE sample-level testing without requiring an ASIO device.
    bool renderOnePreparedGraphEdgeForTests(const RoutingSnapshot& graph,
                                            std::size_t edgePosition,
                                            juce::AudioBuffer<float>& stereo) noexcept
    {
        if(stereo.getNumChannels()!=2 || stereo.getNumSamples()<=0)
            return false;
        auto reader=graphPdcPreflight_.readRealtime();
        // Mirror the render-block eligibility gate. A test helper must not
        // accept stale plugin-latency or sample-rate snapshots.
        if(!reader ||
           reader->sampleRate!=sampleRate_ ||
           reader->dispatch.channels()!=2 ||
           graphPdcPreparedLatencyRevision_.load(std::memory_order_acquire)!=
               graphPdcLatencyRevision_.load(std::memory_order_acquire) ||
           graphPdcPreparedTimelineEpoch_.load(std::memory_order_acquire)!=
               graphPdcTimelineEpoch_.load(std::memory_order_acquire) ||
           !DAW::PdcResearch::ProgrammeRoutePdcSnapshotHandoffResearchCore::
               sameProgrammeRoutingRealtime(graph,reader->graph) ||
           !reader->dispatch.coversAllActiveProgrammeEdges(graph) ||
           edgePosition>=graph.edges.size())return false;
        // Match the live monitor-safety rule: the experimental programme
        // delay must never be tested as eligible while an active track is
        // record-armed (that path uses the legacy monitoring authority).
        if(tracks_!=nullptr)
            for(const auto& meta:graph.nodes)
                if(meta.type==RoutingNodeType::Track && meta.active)
                    if(auto* source=tracks_->getTrack(meta.trackId))
                        if(source->isArmed())return false;
        return reader->dispatch.processEdge(
            graph.version,edgePosition,stereo.getArrayOfWritePointers(),2,
            stereo.getNumSamples());
    }

    // Test-only accessor: each routed sidechain must own an independent
    // delay history, even when two sends target the SAME compressor/track.
    int getSidechainPdcDelayForTests(const RouteID& route) const noexcept
    {
        const auto it=pdcLines_.find(route);
        return it!=pdcLines_.end()?it->second.getDelaySamples():-1;
    }
    bool processSidechainPdcForTests(const RouteID& route,
                                    juce::AudioBuffer<float>& audio) noexcept
    {
        const int frames=audio.getNumSamples();
        if(audio.getNumChannels()!=2 || frames<=0 ||
           static_cast<std::size_t>(frames)>pdcScratchL_.size() ||
           static_cast<std::size_t>(frames)>pdcScratchR_.size())
            return false;
        const auto it=pdcLines_.find(route);
        if(it==pdcLines_.end() || it->second.getDelaySamples()<=0)
            return false;
        auto& line=it->second;
        line.push(audio.getReadPointer(0),audio.getReadPointer(1),frames);
        line.read(pdcScratchL_.data(),pdcScratchR_.data(),frames);
        audio.copyFrom(0,0,pdcScratchL_.data(),frames);
        audio.copyFrom(1,0,pdcScratchR_.data(),frames);
        return true;
    }

    std::size_t collectGraphPdcRetiredOnControlThread()
    {
        return graphPdcPreflight_.collectRetiredOnControlThread();
    }
#endif
    /** C3: publish the immutable plugin-chain map snapshot (MESSAGE THREAD,
     *  ApplicationCore). The audio thread reads ONLY this snapshot — never
     *  the live std::map (RB-tree rotation during a concurrent find is UB). */
    using PluginChainSnapshotMap = std::map<TrackID, std::shared_ptr<PluginChainCore>>;
    void publishPluginChainsSnapshot(std::shared_ptr<const PluginChainSnapshotMap> snap) noexcept
    {
        playlistChainPublication_.fetch_add(1,std::memory_order_acq_rel);
        std::atomic_store_explicit(&pluginChainsSnapshot_, std::move(snap), std::memory_order_release);
        playlistChainPublication_.fetch_add(1,std::memory_order_release);
    }
    std::shared_ptr<const PluginChainSnapshotMap> getPluginChainsSnapshotRT() const noexcept
    {
        return std::atomic_load_explicit(&pluginChainsSnapshot_, std::memory_order_acquire);
    }

    /**
     * Release the previous block's chain-map snapshot at a control-plane
     * lifecycle boundary.  The caller must have stopped/gated device callbacks
     * and waited for admitted callbacks to drain before invoking this method;
     * it exists so chain destruction cannot be deferred until AudioEngine's
     * member teardown after the application's final retirement drain.
     */
    void releasePluginChainsSnapshotForControlPlane() noexcept
    {
        pluginChainsBlockSnap_.reset();
    }

    /** Supply MIDI playback core for MIDI tracks. */
    void setMidiPlayback(DAW::PianoRollPlaybackCore* pb) noexcept { midiPlayback_ = pb; }
    void setMidiInput(DAW::MidiInputCore* input) noexcept { midiInput_ = input; }
    void setVirtualKeyboard(DAW::VirtualMidiKeyboardCore* kb) noexcept { virtualKeyboard_ = kb; }
    void setStepSequencerModel(DAW::StepSequencerModel* model) noexcept { stepSequencerModel_ = model; }
    void setPluginPlayheadInfoCore(PluginPlayheadInfoCore* playheadInfo) noexcept { pluginPlayheadInfo_ = playheadInfo; }
    void setClipRegionPluginCore(ClipRegionPluginCore* clipRegionPlugins) noexcept { clipRegionPlugins_ = clipRegionPlugins; }
    void setAutomationManager(AutomationManagerCore* automationManager) noexcept { automationManager_ = automationManager; }
    void setVocalTuneIntegration(apex::vocaltune::ApexTuneIntegrationCore* integration) noexcept { vocalTuneIntegration_ = integration; }
    void setLiveInputBuffer(const juce::AudioBuffer<float>* inputBuffer,
                            int numSamples,
                            int validInputChannels) noexcept
    {
        liveInputBuffer_ = inputBuffer;
        liveInputOffset_ = 0;
        liveInputNumSamples_ = numSamples;
        liveInputValidChannels_ = inputBuffer != nullptr
            ? juce::jmin(inputBuffer->getNumChannels(), juce::jmax(0, validInputChannels))
            : 0;
    }
    // A non-owning window into one hardware callback. The caller must
    // keep the original input alive and restore/clear the view after use.
    // No copy, allocation or pointer arithmetic until all bounds are valid.
    bool setLiveInputBufferWindow(const juce::AudioBuffer<float>* inputBuffer,
                                  int validSamples,int validInputChannels,
                                  int offset,int count) noexcept
    {
        if(inputBuffer==nullptr || validSamples<=0 ||
           validSamples>inputBuffer->getNumSamples() || offset<0 ||
           offset>validSamples || count<=0 || count>validSamples-offset)
        {
            clearLiveInputBuffer();
            return false;
        }
        setLiveInputBuffer(inputBuffer,count,validInputChannels);
        liveInputOffset_=offset;
        return true;
    }
    void clearLiveInputBuffer() noexcept
    {
        liveInputBuffer_ = nullptr;
        liveInputOffset_ = 0;
        liveInputNumSamples_ = 0;
        liveInputValidChannels_ = 0;
    }

    void setPostFaderRecordTap(void* context, PostFaderRecordTap tap) noexcept
    {
        postFaderRecordContext_ = context;
        postFaderRecordTap_ = tap;
    }

    void setPostFaderRecordCaptureEnabled(bool enabled) noexcept
    {
        postFaderRecordCaptureEnabled_ = enabled;
    }
    /** Publish per-track plugin-chain latencies (MESSAGE THREAD only).
     *  Called by ApplicationCore whenever a chain is created, structurally
     *  changed, cleared, or prepared. Lets the audio thread recompute PDC
     *  entirely from published state — it never iterates the live
     *  RoutingGraph or the pluginChains_ map for PDC. */
    using ChainLatencyMap = std::map<TrackID, int>;
    void publishChainLatencies(std::shared_ptr<const ChainLatencyMap> latencies) noexcept
    {
        playlistLatencyPublication_.fetch_add(1,std::memory_order_acq_rel);
        std::atomic_store_explicit(&chainLatencies_, std::move(latencies), std::memory_order_release);
#if defined(APEX_ENABLE_EXPERIMENTAL_GRAPH_PDC_PREFLIGHT) && APEX_ENABLE_EXPERIMENTAL_GRAPH_PDC_PREFLIGHT
        graphPdcLatencyRevision_.fetch_add(1,std::memory_order_release);
#endif
        playlistLatencyPublication_.fetch_add(1,std::memory_order_release);
    }
    /** Acquire the current latency map (audio-thread safe, lock-free). */
    std::shared_ptr<const ChainLatencyMap> getChainLatenciesRT() const noexcept
    {
        return std::atomic_load_explicit(&chainLatencies_, std::memory_order_acquire);
    }

    // Release so the latency-map release-store above is visible to any thread
    // that observes this dirty flag (publication happens before dirty-marking
    // on the message thread).
    void markMasterPdcDirty() noexcept { masterPdcDirty_.store(true, std::memory_order_release); }

    /** C6: monitoring-PDC mode for record-armed tracks with live monitoring
     *  enabled. Bypass (product default) skips master-edge compensation for
     *  those tracks so the performer hears only their own chain's latency;
     *  Reduced caps the compensation at max(2*blockSize, 1024) samples;
     *  Full preserves the previous behaviour. Effective-delay transitions
     *  crossfade via the C7 delay-line machinery. */
    void setMonitoringPdcMode(DAW::LiveMonitoringBypassCore::Mode m) noexcept
    {
        monitoringPdcMode_.store((int) m, std::memory_order_release);
    }
    DAW::LiveMonitoringBypassCore::Mode getMonitoringPdcMode() const noexcept
    {
        return (DAW::LiveMonitoringBypassCore::Mode) monitoringPdcMode_.load(std::memory_order_acquire);
    }

    /** C9: per-sample transport fade ramp applied to the engine output in
     *  the last processed block — nullptr when no fade was applied. The
     *  click/metronome sum uses this to join the exact same fade curve.
     *  Audio-thread read only (written in process()). */
    const float* getTransportFadeRamp(int numSamples) const noexcept
    {
        return (transportFadeRampActive_ && numSamples <= (int) transportFadeRamp_.size())
            ? transportFadeRamp_.data() : nullptr;
    }

    double getSampleRate() const noexcept { return sampleRate_; }
    int getBlockSize() const noexcept { return blockSize_; }

    // QA diagnostic only. The caller must own or drain the audio callback;
    // pdcLines_ is mutable audio-thread state, not a published snapshot.
    SoundEngine::ApexPluginPdcContractCore::PreparedLineStatus
    inspectPreparedSidechainLineForTests(const RouteID& route, int expectedDelay,
                                         int numSamples) const noexcept
    {
        using Contract = SoundEngine::ApexPluginPdcContractCore;
        if (numSamples <= 0) return Contract::PreparedLineStatus::InvalidRequest;
        const auto it = pdcLines_.find(route);
        const bool exists = it != pdcLines_.end();
        const int safeBlock = juce::jmax(juce::jmax(blockSize_, 8192), numSamples);
        return Contract::inspectPreparedLine(expectedDelay, safeBlock, exists,
            exists ? it->second.getCapacity() : 0,
            exists ? it->second.getDelaySamples() : 0);
    }

    // QA/control-only prerequisite. The caller must own an exclusive,
    // stopped, drained engine interval (including any offline renderer)
    // and serialize graph/latency publishers. Transport stop is NOT a gate.
    // Do not call from the device callback or a live graph listener.
    bool prepareDrainedPlaylistRoutingForTests(int requestedFrames)
    {
        using Contract = SoundEngine::ApexPluginPdcContractCore;
        if (!routing_ || !transport_ || transport_->isPlaying() ||
            transport_->isRecording() || playlistGraphPin_ != nullptr ||
            liveInputBuffer_ != nullptr || postFaderRecordCaptureEnabled_ ||
            !std::isfinite(sampleRate_) || sampleRate_ <= 0.0 ||
            blockSize_ <= 0 || requestedFrames <= 0) return false;
        const int capacity = juce::jmax(blockSize_, 8192);
        if (requestedFrames > capacity || capacity > trackBuffer_.getNumSamples())
            return false;
        const auto graph = routing_->getSnapshotPublisher().get();
        const auto revision = playlistLatencyPublication_.load(std::memory_order_acquire);
        const auto latencies = getChainLatenciesRT();
        if (!graph || (revision & 1u) ||
            !SoundEngine::ApexSoundEngineCore::isSnapshotUsable(graph.get()))
            return false;
        const auto latencyOf = [&](const juce::String& nodeId)
        {
            const auto node = graph->nodeIndexById.find(nodeId);
            if (!latencies || node == graph->nodeIndexById.end() ||
                node->second >= graph->nodes.size()) return 0;
            const auto it = latencies->find(graph->nodes[node->second].trackId);
            return it == latencies->end() ? 0 : juce::jmax(0, it->second);
        };
        for (const auto& node : graph->nodes)
            if (node.id.isEmpty()) return false;
        for (const auto& edge : graph->edges)
        {
            if (edge.type != ConnectionType::Sidechain) continue;
            if (edge.id.isEmpty()) return false;
            const int delay = Contract::computeSidechainDelaySamples(
                latencyOf(edge.sourceNodeId), latencyOf(edge.destNodeId));
            int required = 0;
            if (!Contract::tryPreparedDelayLineCapacity(delay, capacity, required))
                return false;
        }
        const auto stable = [&]()
        {
            return routing_->getSnapshotPublisher().get() == graph &&
                playlistLatencyPublication_.load(std::memory_order_acquire) == revision &&
                getChainLatenciesRT() == latencies;
        };
        if (!stable()) return false;
        // Existing engine-owned banks; prepare only in the exclusive interval.
        // Do not acknowledge graph adoption or suppress later PDC resync.
        markMasterPdcDirty();
        routingBuffers_.syncFromSnapshot(*graph, capacity);
        SoundEngine::reserveRoutingMapAtLeast(pdcLines_, graph->edges.size() + 4);
        rebuildPdcLines(*graph, latencies.get(), capacity);
        if (!routingBuffers_.inspectPreparedCapacity(*graph, capacity).ready())
            return false;
        for (const auto& edge : graph->edges)
        {
            if (edge.type != ConnectionType::Sidechain) continue;
            const int delay = Contract::computeSidechainDelaySamples(
                latencyOf(edge.sourceNodeId), latencyOf(edge.destNodeId));
            if (inspectPreparedSidechainLineForTests(edge.id, delay, capacity) !=
                Contract::PreparedLineStatus::Ready) return false;
        }
        return stable();
    }

#if APEX_ENABLE_TEST_HOOKS
    struct DeviceLifecycleSnapshotForTesting
    {
        int blockSize = 0;
        uint64_t processCounter = 0;
        bool engineWasPlaying = false;
        SamplePosition stopFadePosition = 0;
        size_t clipAudioCacheCount = 0;
        size_t clipDspCount = 0;
        size_t clipPitchCount = 0;
        size_t clipTapeStopCount = 0;
        size_t clipRenderCursorCount = 0;
        size_t trackVolumeRampCount = 0;
        size_t trackMuteFadeCount = 0;
        size_t connectionRampCount = 0;
        size_t pdcLineCount = 0;
        size_t pluginChainCount = 0;
        uint64_t routingSnapshotVersion = 0;
    };

    // Owner-thread/drained fixture inspection only; never concurrent with DSP.
    // Explicitly report every engine-owned per-clip resource independently.
    std::array<size_t, 11> getClipResourceCountsForTesting() const
    {
        return {clipRenderHistory_.size(), resampleReadStateMap_.size(),
            clipDspMap_.size(), clipPitchCoreMap_.size(), clipPitchSmootherMap_.size(),
            clipTapeStopProcessorMap_.size(), clipTapeStopParameterIdMap_.size(),
            clipTapeStopStateMap_.size(), clipPanRampMap_.size(),
            lastClipGain_.size(), clipAudioCacheMap_.size()};
    }

    std::pair<size_t, size_t> getResampleReadStateCountsForTesting() const
    {
        size_t valid=0;
        for (const auto& entry : resampleReadStateMap_)
            if (entry.second.valid) ++valid;
        return {resampleReadStateMap_.size(), valid};
    }

    std::pair<size_t, size_t> getClipRenderHistoryCountsForTesting() const
    {
        size_t valid=0;
        for (const auto& entry : clipRenderHistory_)
            if (entry.second.sourceValid) ++valid;
        return {clipRenderHistory_.size(), valid};
    }

    DeviceLifecycleSnapshotForTesting getDeviceLifecycleSnapshotForTesting() const
    {
        DeviceLifecycleSnapshotForTesting s;
        s.blockSize = blockSize_;
        s.processCounter = processCounter_;
        s.engineWasPlaying = engineWasPlaying_;
        s.stopFadePosition = engineStopFadePosition_;
        s.clipAudioCacheCount = clipAudioCacheMap_.size();
        s.clipDspCount = clipDspMap_.size();
        s.clipPitchCount = clipPitchCoreMap_.size();
        s.clipTapeStopCount = clipTapeStopProcessorMap_.size();
        // Identity direct reads invalidate the logical cursor with a path sentinel.
        // Count only live continuity entries; keep map nodes allocated on the audio thread.
        for (const auto& entry : clipRenderHistory_)
        {
            const auto& h=entry.second;
            if (h.cursorValid && (!h.pathValid || h.path != kIdentityDirectRenderPath))
                ++s.clipRenderCursorCount;
        }
        s.trackVolumeRampCount = trackVolumeRampMap_.size();
        s.trackMuteFadeCount = muteFadeMap_.size();
        s.connectionRampCount = connectionGainRamps_.size();
        s.pdcLineCount = pdcLines_.size();
        if (const auto chains = getPluginChainsSnapshotRT())
            s.pluginChainCount = chains->size();
        s.routingSnapshotVersion = lastRoutingSnapshotVersion_;
        return s;
    }
#endif

    /** Set the current project BPM (called from transport tempo changes). */
    void setCurrentTempo(double bpm) noexcept
    {
        currentBpm_.store(juce::jlimit(20.0, 999.0, bpm), std::memory_order_relaxed);
    }

    /** Get the current project BPM for tempo-relative playback. */
    double getCurrentTempo() const noexcept
    {
        return currentBpm_.load(std::memory_order_relaxed);
    }

   #if APEX_DSP_OPTIMIZED
    // Control thread only. Never reset these on ordinary seek/play/pause,
    // a change of device period or an automated mute during a pass.
    void beginIndependentMutePass() noexcept
    {
        for (auto& entry : muteFadeMap_)
            if (entry.second) entry.second->beginIndependentPass();
    }
   #endif

    void resetOfflineRenderBuffers(int blockSize)
    {
       #if APEX_DSP_OPTIMIZED
        beginIndependentMutePass();
       #endif
        const int capacity = juce::jmax(blockSize, blockSize_);
        if (mixBuffer_.getNumSamples() < capacity || mixBuffer_.getNumChannels() < 2)
            mixBuffer_.setSize(2, capacity);
        if (trackBuffer_.getNumSamples() < capacity || trackBuffer_.getNumChannels() < 2)
            trackBuffer_.setSize(2, capacity);
        if (preFxBuffer_.getNumSamples() < capacity || preFxBuffer_.getNumChannels() < 2)
            preFxBuffer_.setSize(2, capacity);
        if ((int) tapeStopRamp_.size() < capacity)
            tapeStopRamp_.resize((size_t) capacity, 0.0f);

        mixBuffer_.clear();
        trackBuffer_.clear();
        preFxBuffer_.clear();
        clipRegionPluginBuffer_.clear();
        routingBuffers_.clearAllAudio();
        resetAllClipDSPState();
        // Offline blocks may be larger than the live device block.  Reprepare
        // the already-owned clip tape heads on this control/render thread so
        // their prepared capacity and channel contract match the buffer that
        // renderClip() will use; no callback-side growth is permitted.
        for (auto& [id, core] : clipTapeStopProcessorMap_)
            if (core)
                core->prepare(sampleRate_, capacity, 2);
        masterPdc_.reset();
#if defined(APEX_ENABLE_EXPERIMENTAL_GRAPH_PDC_PREFLIGHT) && APEX_ENABLE_EXPERIMENTAL_GRAPH_PDC_PREFLIGHT
        // Offline export begins a fresh timeline just like MasterPdcCore.
        const bool offlineGraphPdcResetOk=
            graphPdcPreflight_.resetPreparedHistoriesAfterReadersDrainOnControlThread();
        jassert(offlineGraphPdcResetOk);
        if(!offlineGraphPdcResetOk)
            graphPdcRenderEnabled_.store(false,std::memory_order_release);
#endif
        for (auto& [id, line] : pdcLines_)
            line.prepare(line.getCapacity() > 0 ? line.getCapacity() : 1);
        masterWasProcessed_ = false;

        // Grow per-block scratch buffers if the export block size exceeds the
        // live device block size so renderClip() never indexes past their end.
        if ((int) scratchBuf_.size() < blockSize * 8)
            scratchBuf_.assign((size_t)(blockSize * 8), 0.f);
        if ((int) pitchRamp_.size() < blockSize * 2)
            pitchRamp_.assign((size_t)(blockSize * 2), 0.f);
        if ((int) resampleRateRamp_.size() < blockSize * 2)
            resampleRateRamp_.assign((size_t)(blockSize * 2), 0.0);
        if ((int) pdcScratchL_.size() < blockSize)
        {
            pdcScratchL_.assign((size_t) blockSize, 0.f);
            pdcScratchR_.assign((size_t) blockSize, 0.f);
        }
        if ((int) masterPdcScratchL_.size() < blockSize)
        {
            masterPdcScratchL_.assign((size_t) blockSize, 0.f);
            masterPdcScratchR_.assign((size_t) blockSize, 0.f);
        }
        const int inputPrimeCapacity =
            ArrangementEditor::ClipIndependentPitchCore::maxInputPreRollSamplesForSampleRate(sampleRate_);
        if (pitchInputBuffer_.getNumSamples() < blockSize * 10 + inputPrimeCapacity)
            pitchInputBuffer_.setSize(2, blockSize * 10 + inputPrimeCapacity);
        if (pitchOutputBuffer_.getNumSamples() < blockSize)
            pitchOutputBuffer_.setSize(2, blockSize);
    }

    void resetOfflineDebugLogging(int blocks) noexcept
    {
        offlineRouteDebugBlocksRemaining_ = juce::jmax(0, blocks);
    }

    /** Immutable per-pass stem route policy. It is installed only after the
        realtime callback barrier is owned and cleared before realtime resumes. */
    using OfflineStemRenderMask = DAW::OfflineStemRenderMask;

    void setOfflineStemRenderMask(std::shared_ptr<const OfflineStemRenderMask> mask)
    {
        offlineStemRenderMask_ = std::move(mask);
    }

    void clearOfflineStemRenderMask() { offlineStemRenderMask_.reset(); }

    bool renderOfflineBlock(juce::AudioBuffer<float>& output,
                            int numSamples,
                            int64_t timelineSample)
    {
        juce::ScopedNoDenormals noDenormals;
        if (!tracks_ || !routing_ || output.getNumChannels() < 1 || numSamples <= 0)
            return false;
        const juce::ScopedValueSetter<bool> offlineScope(inOfflineVocalRender_,true);
        // In direct engine export paths, pin independently; when launched
        // through ApplicationCore, inherit its outer bounce/master pin.
        const apex::automation::AutomationLaneStore::ScopedRtPin exportPpqPin(
            apex::automation::AutomationLaneStore::getInstance());

        const int safeSamples = juce::jmin(numSamples, output.getNumSamples());
        auto renderContext = apexSoundEngineCore_.makeContext(safeSamples, (SamplePosition) timelineSample, true, SoundEngine::RenderMode::Offline);
        if (!apexSoundEngineCore_.validateContext(renderContext))
            return false;

        output.clear(0, safeSamples);

        // The live callback is gated during offline bounce, so publish its
        // independent timeline for all native PPQ automation before DSP reads.
        const double exportBpm = transport_ != nullptr ? transport_->getTempo() : 120.0;
        const double exportPpqPerSample = sampleRate_ > 0.0
            ? exportBpm / (60.0 * sampleRate_) : 0.0;
        apex::automation::AutomationSystem::getInstance().onAudioBlockStart(
            (double)timelineSample * exportPpqPerSample, exportPpqPerSample, true);

        PluginTransportSnapshot previousPlayheadSnapshot;
        if (pluginPlayheadInfo_ != nullptr)
        {
            previousPlayheadSnapshot = buildPluginTransportSnapshot((SamplePosition)timelineSample, false);
            auto offlineSnapshot = buildPluginTransportSnapshot((SamplePosition)timelineSample, true);
            offlineSnapshot.isRecording = false;
            offlineSnapshot.isLooping = false;
            offlineSnapshot.loopStartSamples = 0;
            offlineSnapshot.loopEndSamples = 0;
            pluginPlayheadInfo_->updateSnapshot(offlineSnapshot);
        }

        bool anySolo = false;
        std::shared_ptr<const FolderBusSnapshot> fbSnap;
        if (folderBusStateModel_)
            fbSnap = folderBusStateModel_->get();
        if (!fbSnap || fbSnap->effectiveSoloSet.empty())
            for (int i = 0; i < tracks_->getNumTracks(); ++i)
                if (tracks_->getTrack(i)->isSoloed()) { anySolo = true; break; }

        auto snap = routing_->getSnapshotPublisher().get();
        auto automationSnap = automationManager_ != nullptr
            ? automationManager_->getSnapshotPublisher().get()
            : std::shared_ptr<const AutomationSnapshot>();
        if (!apexSoundEngineCore_.validateSnapshot(snap.get()))
            return false;

        juce::AudioSourceChannelInfo info(&output, 0, safeSamples);
        masterWasProcessed_ = false;
        processWithSnapshot(snap.get(), info, safeSamples, true, (SamplePosition)timelineSample, anySolo, fbSnap.get(), automationSnap.get());
        const bool masterContractOk = apexSoundEngineCore_.finalizeMasterContract(masterWasProcessed_, renderContext, info);
        juce::ignoreUnused(masterContractOk);
        apexSoundEngineCore_.sanitizeOutput(output, 0, safeSamples);

        // If the master node was not processed, bus contributions are still valid —
        // do NOT clear. Assert in debug so a future snapshot-ordering regression
        // is caught immediately rather than shipping silently-corrupted exports.
        jassert(masterWasProcessed_); // offline render: publishSnapshotOnly() must precede renderOfflineBlock()

        if (pluginPlayheadInfo_ != nullptr && transport_ != nullptr)
            pluginPlayheadInfo_->updateSnapshot(buildPluginTransportSnapshot(transport_->getPosition(), transport_->isPlaying()));

        return true;
    }

    /** Supply the FolderBus state model so the audio thread reads pre-baked mute/solo. */
    void setFolderBusStateModel(FolderBusStateModel* model) { folderBusStateModel_ = model; }

   #if APEX_DSP_OPTIMIZED
    // Called only while project restore has drained the device and barred
    // offline renders. IDs can be reused by a completely unrelated song.
    void releaseClipSourcesForProjectChange() noexcept
    {
        clipAudioCacheMap_.clear();
        lastClipGain_.clear();
        clipPanRampMap_.clear();
    }
   #endif

    void prepare(double sampleRate, int blockSize)
    {
        if(playlistAuditSession_)setPlaylistCallbackAuditForTests(nullptr);
        if(playlistCallbackAudit_)playlistCallbackAudit_->reset();
        // prepare() is entered only after the device/project callback gate has
        // drained admitted realtime work. Retire the previous block's chain
        // snapshot here so replacing it in processWithSnapshot() can never
        // become the last-owner release of an old project on the audio thread.
        pluginChainsBlockSnap_.reset();
        pruneRetiredClipResourcesAfterDrain();
#if defined(APEX_ENABLE_EXPERIMENTAL_GRAPH_PDC_PREFLIGHT) && APEX_ENABLE_EXPERIMENTAL_GRAPH_PDC_PREFLIGHT
        // New device timeline: stale delayed samples must not survive a
        // restart, including a restart at the SAME sample rate.
        const bool graphPdcResetOk=
            graphPdcPreflight_.resetPreparedHistoriesAfterReadersDrainOnControlThread();
        jassert(graphPdcResetOk);
        if(!graphPdcResetOk)
            graphPdcRenderEnabled_.store(false,std::memory_order_release);
#endif

        sampleRate_ = sampleRate;
        blockSize_  = blockSize;
       #if JUCE_ANDROID
        for (auto& edge : clipEdges_) edge.valid = false;
        if (!readAhead_) readAhead_ = std::make_unique<SoundEngine::PlaybackReadAhead>();
        readAhead_->invalidate();
        if (!clipWorker_ && juce::SystemStats::getNumCpus() > 1)
        {
            auto worker = std::make_unique<ClipWorker>();
            if (worker->startThread(juce::Thread::Priority::low))
                clipWorker_ = std::move(worker);
        }
        if (clipWorker_) clipWorker_->clips.invalidate();
       #endif
        // Pre-allocate all buffers for the worst-case block size (8192).
        // This prevents crashes when ASIO4ALL or other drivers reconfigure
        // to a larger buffer mid-session — the allocated capacity never shrinks.
        const int worstCaseBlock = juce::jmax(blockSize, 8192);

        apexSoundEngineCore_.prepare(sampleRate, blockSize);
        clipRenderCore_.prepare(sampleRate, worstCaseBlock);
        mixBuffer_.setSize(2, worstCaseBlock);
        trackBuffer_.setSize(2, worstCaseBlock);
        preFxBuffer_.setSize(2, worstCaseBlock);
        routingBuffers_.prepare(worstCaseBlock, routing_ != nullptr ? routing_->getNodeCount() + 4 : 128);
        SoundEngine::reserveRoutingMapAtLeast(pdcLines_, 64);
        scratchBuf_.assign(worstCaseBlock * 8, 0.f); // 8x for stretch overrun
        pitchRamp_.assign(worstCaseBlock * 2, 0.f);
        resampleRateRamp_.assign(worstCaseBlock * 2, 0.0);  // per-sample Resample-mode read-rate trajectory
        clipGainRamp_.assign(worstCaseBlock, 0.f);   // per-sample clip gain ramp  // 2x headroom for sub-block partial renders
        clipPanLeftRamp_.assign(worstCaseBlock, 1.0f);
        clipPanRightRamp_.assign(worstCaseBlock, 1.0f);
        tapeStopRamp_.assign(worstCaseBlock, 0.0f);

        // Reserve map capacity to prevent rehash during audio callback.
        // New inserts after this point must never trigger a rehash.
        constexpr size_t kMaxTracks = 256;
        constexpr size_t kMaxClips  = 1024;
        trackVolumeRampMap_.reserve(kMaxTracks);
        muteFadeMap_.reserve(kMaxTracks);
        clipTapeStopProcessorMap_.reserve(kMaxClips);
        clipTapeStopParameterIdMap_.reserve(kMaxClips);
        clipDspMap_.reserve(kMaxClips);
        clipPitchCoreMap_.reserve(kMaxClips);
        clipPitchSmootherMap_.reserve(kMaxClips);
        clipPanRampMap_.reserve(kMaxClips);
        lastClipGain_.reserve(kMaxClips);
        clipTapeStopStateMap_.reserve(kMaxClips);
        resampleReadStateMap_.reserve(kMaxClips);
        clipRenderHistory_.reserve(kMaxClips);
        liveInputMonitorGainByTrack_.reserve(kMaxTracks);
        // Routing edges: reserve buckets so first-use inserts never rehash
        // inside the audio callback. (Per-node first-use allocation is still
        // possible and documented; rehash is the unbounded operation.)
        constexpr size_t kMaxEdges = 4096;
        connectionGainRamps_.reserve(kMaxEdges);
        clipAudioCacheMap_.reserve(kMaxClips);
       #if !APEX_DSP_OPTIMIZED
        if (audioFiles_) audioFiles_->collectRetiredAudioOnControlThread();
       #endif

        constexpr double liveInputTauSeconds = 0.005;
        liveInputMonitorSmoothingCoeff_ = (float) (1.0 - std::exp(-1.0 / juce::jmax(1.0, sampleRate_ * liveInputTauSeconds)));

        // Bug 17 fix: re-prepare ALL existing per-clip DSP cores at the new
        // sample rate and block size. prepare() is called on every device start
        // and restart (including sample rate changes). Without this, cores created
        // at 44100 Hz remain calibrated to that rate when the device reopens at
        // 48000 Hz, causing pitch offsets, filter frequency errors, and smoother
        // time-constant drift.
        for (auto& [id, dsp] : clipDspMap_)
            if (dsp) dsp->prepare(sampleRate, blockSize);
        for (auto& [id, core] : clipPitchCoreMap_)
            if (core) core->prepare(sampleRate, blockSize, 2);
        for (auto& [id, smoother] : clipPitchSmootherMap_)
            if (smoother) smoother->prepare(sampleRate, 0.050);
        // C2-device-lifecycle: releaseResources() destroys every per-clip DSP
        // core on device stop (Bug 16 stale-state semantics). Re-create the
        // full set for every loaded audio clip HERE on the message thread so
        // the first realtime block after a device reconfiguration (or project
        // restore, which also funnels through prepare()) never allocates
        // inside getOrCreateClipDSP()/getOrCreateClipPitchCore()/
        // getOrCreateClipPitchSmoother(). Cores are freshly constructed (no
        // stale ring/filter state) and receive their render state on the
        // audio thread exactly as before.
       #if JUCE_ANDROID && APEX_DSP_OPTIMIZED
        // Touch the large pitch buffers while the callback gate is drained.
        // Leave a running device reconfiguration and its stop fade alone.
        const bool primeClipResets = transport_ && !transport_->isPlaying()
            && !transport_->isRecording() && !engineWasPlaying_
            && !inOfflineVocalRender_ && !offlineStemRenderMask_;
       #endif
        if (clips_ != nullptr)
        {
            for (auto* clip : clips_->getAllClips())
                if (clip != nullptr && dynamic_cast<AudioClip*>(clip) != nullptr)
                {
                    const auto id = clip->getID();
                    prewarmClipDSP(id);
                   #if JUCE_ANDROID && APEX_DSP_OPTIMIZED
                    if (primeClipResets)
                    {
                        getOrCreateClipDSP(id).reset();
                        getOrCreateClipPitchCore(id).reset();
                    }
                   #endif
                   #if APEX_DSP_OPTIMIZED
                    // The device/project gate is drained here. reserve() alone
                    // does not create map nodes, and the first source snapshot
                    // takes a read lock. Do both before a stack of clips starts.
                    // Gain must still be initialised at its first audible block.
                    clipPanRampMap_.try_emplace(id);
                    lastClipGain_.try_emplace(id);
                    if (audioFiles_) (void) resolveClipAudio(id);
                   #endif
                }
        }
       #if APEX_DSP_OPTIMIZED
        // Retire replaced sources after the last prewarmed handle with the
        // same clip ID was refreshed, even for muted or unplayed clips.
        if (audioFiles_) audioFiles_->collectRetiredAudioOnControlThread();
       #endif
        for (auto& [id, core] : trackVolumeRampMap_)
            if (core) core->prepare(sampleRate, worstCaseBlock);
        stepSequencerPlayback_.prepareToPlay(sampleRate, blockSize);
        if (routing_)
        {
            SoundEngine::reserveRoutingMapAtLeast(pdcLines_, (size_t) juce::jmax(8, routing_->getConnectionCount() + 4));
        }
        // A new device/export timeline starts with its own saved gains.
        // Never carry the previous project's partial gestures into these IDs.
        connectionGainRamps_.clear();
        for (auto& [id, core] : muteFadeMap_)
            if (core) core->prepare(sampleRate, worstCaseBlock);
        for (auto& [id, core] : clipTapeStopProcessorMap_)
            if (core) core->prepare(sampleRate, worstCaseBlock, 2);
        // Per-clip independent pitch cores are created on demand in getOrCreateClipPitchCore()
        pitchInputBuffer_.setSize(2, worstCaseBlock * 10
            + ArrangementEditor::ClipIndependentPitchCore::maxInputPreRollSamplesForSampleRate(sampleRate));
        pitchOutputBuffer_.setSize(2, worstCaseBlock);
        clipRegionPluginBuffer_.setSize(2, worstCaseBlock);
        pdcScratchL_.assign(worstCaseBlock, 0.f);
        pdcScratchR_.assign(worstCaseBlock, 0.f);
        masterPdcScratchL_.assign(worstCaseBlock, 0.f);
        masterPdcScratchR_.assign(worstCaseBlock, 0.f);
        transportFadeRamp_.assign(worstCaseBlock, 1.0f);
        monitoringPdcReducedCap_ = juce::jmax(blockSize_ * 2, 1024);   // C6 Reduced-mode cap
        // Sidechain PDC lines from the published snapshot + latency map
        // (message thread here, so the publisher read is safe).
        if (routing_)
        {
            if (auto prepSnap = routing_->getSnapshotPublisher().get())
            {
                // Prepare each existing route outside the callback. Capacity
                // is deliberately larger than the device period used for slew.
                for (const auto& edge : prepSnap->edges)
                {
                    auto& ramp = connectionGainRamps_[edge.id];
                    ramp.prepare(sampleRate, worstCaseBlock, blockSize);
                    ramp.reset(edge.gain);
                }
                auto latencies = getChainLatenciesRT();
                rebuildPdcLines(*prepSnap, latencies.get(), worstCaseBlock);
                // C2-device-lifecycle: pre-size every per-node routing buffer
                // on THIS (message) thread. syncNodeBuffers() runs on the
                // audio thread for the first block after reconfiguration
                // (lastRoutingSnapshotVersion_ is reset to 0 below), and
                // ApexRoutingBufferCore::syncFromSnapshot grows any buffer
                // whose capacity is below jmax(numSamples, blockSize_). With
                // worstCaseBlock (>= 8192) capacity prepared here, that first
                // audio-thread sync is a capacity check only — never an
                // allocation. Previously every device reconfiguration
                // (e.g. 512 -> 2048) cleared all node buffers in
                // releaseResources() and reallocated them inside the first
                // audio callback, stalling the callback and producing audible
                // cracking at large block sizes.
                routingBuffers_.syncFromSnapshot(*prepSnap, worstCaseBlock);
#if defined(APEX_ENABLE_EXPERIMENTAL_GRAPH_PDC_PREFLIGHT) && APEX_ENABLE_EXPERIMENTAL_GRAPH_PDC_PREFLIGHT
                // Diagnostic staging during device preparation (control).
                (void)stageProgrammeGraphPdcPreflightOnControlThread(
                    *prepSnap,latencies.get(),2,sampleRate_);
#endif
            }
        }
        lastRoutingSnapshotVersion_ = 0;
        // MasterPdcCore::processEdge may allocate when a callback exceeds
        // its prepared scratch capacity. Allocate to the same 8192-frame
        // worst-case block as the engine on the control thread, not at the
        // first 256/512-frame export or device-sized render callback.
        masterPdc_.prepare(sampleRate, worstCaseBlock);
        // Device preparation is a control-plane lifecycle boundary: reserve
        // legacy monitor/fallback rings for the published graph before the
        // first realtime callback. Later topology changes must never insert
        // or resize those rings on the audio thread.
        if(routing_!=nullptr)
            if(auto prepSnap=routing_->getSnapshotPublisher().get())
            {
                const auto latencies=getChainLatenciesRT();
                masterPdc_.sync(*prepSnap,latencies.get(),worstCaseBlock);
            }
        prepareTrackInputProcessors(sampleRate, blockSize);

        // RC7.16: construct the same initially lazy ramp cores on the drained
        // control thread. Do not advance ramps or consume transport samples.
        if (tracks_ != nullptr)
        {
            for (int i = 0; i < tracks_->getNumTracks(); ++i)
                if (auto* track = tracks_->getTrack(i))
                {
                    (void)getOrCreateVolumeRamp(track->getID());
                    (void)getOrCreateMuteFade(track->getID());
                }
            if (auto* master = tracks_->getMasterTrack())
            {
                (void)getOrCreateVolumeRamp(master->getID());
                (void)getOrCreateMuteFade(master->getID());
            }
        }

        // ═══════════════════════════════════════════════════════════════
        // FORENSIC AUDIT — Start Counter Report Timer
        // ═══════════════════════════════════════════════════════════════
        startTimer(2000); // Report every 2 seconds
    }

    void releaseResources()
    {
        setPlaylistCallbackAuditForTests(nullptr);
        // A device stop destroys this execution lifetime. If transport.stop()
        // happened after the last callback, engineWasPlaying_ still describes
        // the previous session and would otherwise synthesize its stop-fade on
        // the first callback after reprepare. That callback can touch freshly
        // rebuilt clip/plugin/routing state while the real transport is stopped.
        engineWasPlaying_ = false;
        engineStopFadePosition_ = 0;
        transportFadeGain_ = 1.0f;
        transportFadeRampActive_ = false;

        mixBuffer_.setSize(0, 0);
        trackBuffer_.setSize(0, 0);
        clipRegionPluginBuffer_.setSize(0, 0);
        apexSoundEngineCore_.releaseResources();
        routingBuffers_.releaseResources();
        clipRenderCore_.releaseResources();
        liveInputMonitorGainByTrack_.clear();
        // Bug 16 fix: clear ALL per-clip DSP state on device close.
        // Without this, cores survive the release/prepare cycle and carry stale
        // ring-buffer and filter state into the next device session.
        clipDspMap_.clear();
        clipPitchCoreMap_.clear();
        clipPitchSmootherMap_.clear();
        clipTapeStopProcessorMap_.clear();
        clipTapeStopParameterIdMap_.clear();
        clipTapeStopStateMap_.clear();
        resampleReadStateMap_.clear();
        clipPanRampMap_.clear();
        lastClipGain_.clear();
        trackVolumeRampMap_.clear();
        muteFadeMap_.clear();
        clipRenderHistory_.clear();
       #if JUCE_ANDROID
        clipWorker_.reset();
        readAhead_.reset();
       #endif
    }

    // Optional owner-thread-only diagnostic sink; null for normal playback.
    // QA-only bounded record of the actual independent render route.
    // Clip pointers are borrowed identities for a stable, fixture-owned graph;
    // never retain across graph edits or pass to another thread.
    struct PlaylistNativeDspDiscoveryForTests
    {
        struct Entry { const Clip* clip=nullptr; int preRoll=0, frames=0; };
        std::array<Entry,64> entries{};
        unsigned count=0, overflow=0;
        void record(const Clip* clip,int preRoll,int frames) noexcept
        {
            if(count>=entries.size()){++overflow;return;}
            entries[count++]={clip,preRoll,frames};
        }
    };
    // Owner-thread-only QA ticket. Buffers and standby core are prepared
    // outside graph processing. No production producer, lifetime or RT
    // scheduling contract is implied. Captured clip identity is fixture-local.
    struct PlaylistPreparedGraphDispatchForTests
    {
        const Clip* target=nullptr;
        int64_t position=0;
        std::uint64_t sourceRevision=0;
        std::uint32_t epoch=0;
        int frames=0,preRoll=0;
        bool captureRequested=false,armed=false;
        int captures=0,hits=0,rejected=0;
        juce::AudioBuffer<float> input;
        // Opt-in diagnostic boundary render: entire safe input is captured
        // and the standby's first block is advanced outside dispatch.
        bool cacheBoundary=false,cachedReady=false;
        int capturedSafe=0;
        std::uint64_t cachedSeal=0;
        std::array<float,512> cachedLeft{},cachedRight{};
        // Owner-only diagnostic integrity seal, not a production trust boundary.
        std::uint64_t computeCachedSeal() const noexcept
        {
            std::uint64_t hash=14695981039346656037ull;
            for(int j=0;j<frames;++j)
            {
                std::uint32_t l=0,r=0;
                std::memcpy(&l,&cachedLeft[static_cast<std::size_t>(j)],sizeof(l));
                std::memcpy(&r,&cachedRight[static_cast<std::size_t>(j)],sizeof(r));
                hash=(hash^l)*1099511628211ull;
                hash=(hash^r)*1099511628211ull;
            }
            return hash;
        }
        bool hasIntactCachedPCM() const noexcept
        {
            return cachedReady&&frames>0&&frames<=512&&cachedSeal==computeCachedSeal();
        }
        std::array<float,512> ramp{};
        ArrangementEditor::ClipPitchProcessParams params{};
        std::unique_ptr<ArrangementEditor::ClipIndependentPitchCore> standby;
        ArrangementEditor::ClipPitchProcessParams capturedParams() const noexcept
        {
            auto p=params;
            p.pitchRampData=p.pitchRampLength>0?ramp.data():nullptr;
            return p;
        }
        bool capture(const float* const* in,int channels,int count,int safe,
                     const ArrangementEditor::ClipPitchProcessParams& p,
                     std::uint64_t revision,std::uint32_t transportEpoch) noexcept
        {
            if(channels!=2||p.startupPreRollSamples<=0||p.startupPreRollSamples>safe
                ||input.getNumChannels()<2||input.getNumSamples()<p.startupPreRollSamples
                ||p.pitchRampLength<0||p.pitchRampLength>count||p.pitchRampLength>512
                ||(p.pitchRampLength>0&&!p.pitchRampData))return false;
            if(cacheBoundary&&(count<=0||count>512||safe<=p.startupPreRollSamples
                ||input.getNumSamples()<safe))return false;
            cachedReady=false;
            capturedSafe=cacheBoundary?safe:p.startupPreRollSamples;
            params=p;params.pitchRampData=nullptr;params.startupSeekProfileForTests=nullptr;
            if(p.pitchRampLength>0)std::copy_n(p.pitchRampData,p.pitchRampLength,ramp.data());
            for(int ch=0;ch<2;++ch)std::copy_n(in[ch],capturedSafe,input.getWritePointer(ch));
            frames=count;preRoll=p.startupPreRollSamples;sourceRevision=revision;epoch=transportEpoch;
            ++captures;captureRequested=false;return true;
        }
        // Called only by the exclusive standby owner, outside dispatch.
        // The same captured input and ramp are used for startup and first block.
        bool prepareCachedBoundaryForTests()
        {
            cachedReady=false;
            if(!cacheBoundary||!standby||captures<=0||frames<=0||frames>512
                ||preRoll<=0||capturedSafe<=preRoll||capturedSafe>input.getNumSamples()
                ||input.getNumChannels()<2)return false;
            auto p=capturedParams();
            if(!std::isfinite(p.stretchRatio)||p.stretchRatio<0.1||p.stretchRatio>10.0)return false;
            // Bound the actual core read, including its rounded sub-blocks.
            const int tail=capturedSafe-preRoll;
            const double ratio=std::max(0.01,p.stretchRatio);
            const int need=std::max(1,static_cast<int>(std::llround(double(frames)/ratio)));
            if(tail<need)return false;
            for(int offset=0;offset<frames;offset+=32)
                if(tail<std::max(1,static_cast<int>(std::llround(double(std::min(32,frames-offset))/ratio))))return false;
            if(standby->prepareStartupSeekForTests(input.getArrayOfReadPointers(),2,p)!=preRoll)return false;
            p.startupPreRollSamples=0;
            const float* advanced[]{input.getReadPointer(0)+preRoll,input.getReadPointer(1)+preRoll};
            float* output[]{cachedLeft.data(),cachedRight.data()};
            standby->processBlock(advanced,output,2,frames,p);
            for(int j=0;j<frames;++j)
                if(!std::isfinite(cachedLeft[static_cast<std::size_t>(j)])||
                    !std::isfinite(cachedRight[static_cast<std::size_t>(j)]))return false;
            cachedSeal=computeCachedSeal();cachedReady=true;return true;
        }
        bool matchesCachedInput(const float* const* in,int safe) const noexcept
        {
            if(!cacheBoundary||!cachedReady||safe!=capturedSafe||capturedSafe<=preRoll||
                capturedSafe>input.getNumSamples())return false;
            for(int ch=0;ch<2;++ch)
                if(!std::equal(input.getReadPointer(ch)+preRoll,
                    input.getReadPointer(ch)+capturedSafe,in[ch]+preRoll))return false;
            return true;
        }
        bool matches(const float* const* in,int channels,int count,int safe,
                     const ArrangementEditor::ClipPitchProcessParams& p,
                     std::uint64_t revision,std::uint32_t transportEpoch) const noexcept
        {
            if(!standby||captures<=0||channels!=2||frames!=count||preRoll<=0||preRoll>safe
                ||p.startupPreRollSamples!=preRoll||sourceRevision!=revision||epoch!=transportEpoch
                ||standby->activeInputLeadSamples()!=preRoll
                ||standby->requiredStartupPreRollSamples(p.stretchRatio)!=0
                ||p.pitchSemitones!=params.pitchSemitones||p.fineTuneCents!=params.fineTuneCents
                ||p.formantSemitones!=params.formantSemitones||p.preserveFormants!=params.preserveFormants
                ||p.sampleRate!=params.sampleRate||p.channels!=params.channels
                ||p.stretchRatio!=params.stretchRatio||p.pitchRampLength!=params.pitchRampLength
                ||p.reuseConstantPitchFactorForTests!=params.reuseConstantPitchFactorForTests
                ||(p.pitchRampLength>0&&(!p.pitchRampData||
                    !std::equal(ramp.begin(),ramp.begin()+p.pitchRampLength,p.pitchRampData))))return false;
            for(int ch=0;ch<2;++ch)
                if(!std::equal(input.getReadPointer(ch),input.getReadPointer(ch)+preRoll,in[ch]))return false;
            return true;
        }
    };
    // V12.16.1 owner-only, bounded QA resource pool. All standby cores and
    // input buffers are prepared outside dispatch. Binding is immutable during
    // graph processing; workers must be drained before destruction or reuse.
    struct PlaylistPreparedGraphPoolForTests
    {
        static constexpr std::size_t capacity=4; // legacy fixture default
        static constexpr std::size_t maxCapacity=8;
        std::array<PlaylistPreparedGraphDispatchForTests,maxCapacity> tickets{};
        std::size_t used=0;
    private:
        std::size_t limit_=capacity;
    public:
        std::size_t limit() const noexcept {return limit_;}
        // Control/fixture owner only, before binding or starting workers.
        // Use conservative aggregate work estimate, not a device RT promise.
        // Division avoids multiplication overflow. No heap growth here.
        bool configureBudget(std::size_t requested,std::size_t available,
                             std::uint64_t window,std::uint64_t reserve,
                             std::uint64_t perCandidate) noexcept
        {
            if(used!=0)return false;
            limit_=0;
            if(!perCandidate||window<=reserve)return true;
            const auto affordable=(window-reserve)/perCandidate;
            limit_=std::min(std::min(requested,available),maxCapacity);
            if(affordable<limit_)limit_=static_cast<std::size_t>(affordable);
            return true;
        }
        PlaylistPreparedGraphDispatchForTests* find(const Clip* clip) noexcept
        {
            if(!clip)return nullptr;
            for(std::size_t i=0;i<used;++i)
                if(tickets[i].target==clip)return &tickets[i];
            return nullptr;
        }
        PlaylistPreparedGraphDispatchForTests* bind(const Clip* clip,int64_t position) noexcept
        {
            if(!clip||used>=limit_||find(clip))return nullptr;
            auto& ticket=tickets[used++];
            ticket.target=clip;ticket.position=position;
            return &ticket;
        }
    };
    // QA-only shadow transaction: native audio is authoritative for the
    // boundary block. Validate and advance every standby before a group swap.
    // Fixture must own a stable graph and completed worker payloads.
    struct PlaylistAtomicGraphGroupForTests
    {
        using Pool=PlaylistPreparedGraphPoolForTests;
        using Core=ArrangementEditor::ClipIndependentPitchCore;
        bool requested=false,invalid=false;
        bool useCachedBoundary=false;
        int attempts=0,commits=0,aborts=0,shadowRenders=0,validated=0,cachedChecks=0;
        std::array<bool,Pool::maxCapacity> seen{},matched{};
        std::array<Core*,Pool::maxCapacity> original{};
        std::array<float,512> left{},right{};
    };
    // Production-path observation only. No clip pointers, tickets, worker
    // scheduling or PCM mutation. Owned by the processing thread.
    struct PlaylistNativeShadowCounters
    {
        uint32_t independentCalls=0, startupCalls=0, startupSamples=0;
        void record(int preRoll) noexcept
        {
            ++independentCalls;
            if(preRoll>0){++startupCalls;startupSamples+=static_cast<uint32_t>(preRoll);}
        }
    };
    class ScopedPlaylistNativeShadow final
    {
    public:
        ScopedPlaylistNativeShadow(AudioEngine& engine,PlaylistNativeShadowCounters* sink) noexcept
            : engine_(engine), previous_(engine.playlistNativeShadow_)
        { engine_.playlistNativeShadow_=sink; }
        ~ScopedPlaylistNativeShadow() noexcept {engine_.playlistNativeShadow_=previous_;}
        ScopedPlaylistNativeShadow(const ScopedPlaylistNativeShadow&)=delete;
        ScopedPlaylistNativeShadow& operator=(const ScopedPlaylistNativeShadow&)=delete;
    private:
        AudioEngine& engine_;
        PlaylistNativeShadowCounters* previous_;
    };
    struct PlaylistGraphProfileForTests
    {
        int resets=0, routes=0, clipRenders=0;
        int timePitchResetRequests=0, timePitchResetsSkipped=0;
        int64_t resetTicks=0, routeTicks=0, clipTicks=0;
        int independentResets=0, independentCalls=0, fallbackCalls=0, startupCalls=0;
        int64_t independentResetTicks=0, inputReadTicks=0, independentTicks=0, fallbackTicks=0;
        int64_t startupTicks=0, startupSamples=0, independentMaxTicks=0, fallbackMaxTicks=0;
        // Explicit QA-only opt-in; never used by the device callback.
        bool directCachedPCM=false;
        // QA-only: applies solely to native renders after cached ticket admission.
        bool optimizeNativeRenderForTests=false;
        ArrangementEditor::ClipDirectBufferProfileForTests nativeBufferProfile{};
        int directCachedHits=0,directCachedRejects=0;
        PlaylistNativeDspDiscoveryForTests* nativeDiscovery=nullptr;
        PlaylistPreparedGraphDispatchForTests* preparedDispatch=nullptr;
        PlaylistPreparedGraphPoolForTests* preparedPool=nullptr;
        PlaylistAtomicGraphGroupForTests* atomicGroup=nullptr;
    };
    void finishPlaylistAtomicGraphGroupForTests(PlaylistGraphProfileForTests& profile,
                                                int64_t position) noexcept
    {
        auto* group=profile.atomicGroup;
        if(!group||!group->requested)return;
        group->requested=false;++group->attempts;
        auto* pool=profile.preparedPool;
        bool valid=pool&&pool->limit()>0&&pool->used==pool->limit()
            &&!group->invalid&&audioFiles_&&transport_;
        using Core=ArrangementEditor::ClipIndependentPitchCore;
        std::array<std::unique_ptr<Core>*,PlaylistPreparedGraphPoolForTests::maxCapacity> live{};
        if(valid)
            for(std::size_t k=0;k<pool->used;++k)
            {
                auto& t=pool->tickets[k];
                if(!group->matched[k]||!group->seen[k]||!t.target||!t.standby
                    ||t.position!=position||t.sourceRevision!=audioFiles_->getChangeGeneration()
                    ||t.epoch!=transport_->playlistTransportEpoch())
                {valid=false;break;}
                auto it=clipPitchCoreMap_.find(t.target->getID());
                if(it==clipPitchCoreMap_.end()||it->second.get()!=group->original[k])
                {valid=false;break;}
                live[k]=&it->second;
                for(std::size_t j=0;j<k;++j)
                    if(live[j]==live[k]){valid=false;break;}
                if(!valid)break;
            }
        if(valid)
        {
            for(std::size_t k=0;k<pool->used;++k)
            {
                live[k]->swap(pool->tickets[k].standby);
                ++pool->tickets[k].hits;
            }
            ++group->commits;
        }
        else
        {
            if(pool)for(std::size_t k=0;k<pool->used;++k)++pool->tickets[k].rejected;
            ++group->aborts;
        }
        if(pool)for(std::size_t k=0;k<pool->used;++k)pool->tickets[k].armed=false;
    }
    void setPlaylistGraphProfileForTests(PlaylistGraphProfileForTests* sink) noexcept
    {
        playlistGraphProfileForTests_=sink;
    }

    void setPlaylistResetReuseForTests(bool enabled) noexcept
    {
        playlistResetReuseForTests_=enabled;
    }

    // QA-only full-engine segmented dispatch. No ApplicationCore callback,
    // input/recording, external transport mutation or master bus processing.
    // The fixture owns the engine and all transport/routing/plugin state.
    // Reuse process() so each segment receives the real graph, PDC, clock,
    // output offset and transport discontinuity handling. Never call this
    // from the production device callback: its outer contracts differ.
    bool processPlaylistLoopForTests(const juce::AudioSourceChannelInfo& output,
                                     int segmentBudget)
    {
        return processPlaylistLoopWithStagesForTests(output, segmentBudget,
            [](int64_t, int) {}, [](const juce::AudioSourceChannelInfo&, int) {});
    }

    // Read-only owner-thread observation, not a dispatch ticket. A positive
    // scratch/buffer result is only partial capacity evidence: plugin and
    // delay-line readiness and mutable object lifetimes are not proven here.
    struct PlaylistPreflightObservation
    {
        bool planKnown = false;
        bool planSupported = false;
        bool scratchKnown = false;
        bool scratchReady = false;
        int segments = 0;
        int largestSlice = 0;
    };

    PlaylistPreflightObservation inspectPlaylistPreflight(
        const juce::AudioSourceChannelInfo& output, int segmentBudget) const noexcept
    {
        PlaylistPreflightObservation result;
        if (!transport_) return result;
        const auto epoch = transport_->playlistTransportEpoch();
        const bool looping = transport_->isLooping();
        const auto range = transport_->getLoopRange();
        const auto position = transport_->getPosition();
        const auto* out = output.buffer;
        const bool validRange = out && out->getNumChannels() == 2 &&
            output.startSample >= 0 && output.numSamples > 0 &&
            output.startSample <= out->getNumSamples() &&
            output.numSamples <= out->getNumSamples() - output.startSample;
        result.planKnown = true;
        // Bound work even if a diagnostic caller supplies an excessive budget.
        if (looping && validRange && position < range.second &&
            segmentBudget > 0 && segmentBudget <= 64)
        {
            auto plan = SoundEngine::PlaylistLoopSegmentPlan::make(position,
                output.numSamples, true, range.first, range.second, segmentBudget);
            result.planSupported = plan.status() == SoundEngine::PlaylistLoopSegmentPlan::Status::Ready;
            if (result.planSupported)
            {
                result.segments = plan.segmentCount();
                SoundEngine::PlaylistLoopSegmentPlan::Segment slice;
                while (plan.next(slice))
                    result.largestSlice = juce::jmax(result.largestSlice, slice.count);
                const auto n = static_cast<size_t>(result.largestSlice);
                result.scratchKnown = true;
                result.scratchReady = std::isfinite(sampleRate_) && sampleRate_ > 0.0 &&
                    trackBuffer_.getNumChannels() >= 2 &&
                    trackBuffer_.getNumSamples() >= result.largestSlice &&
                    masterPdcScratchL_.size() >= n && masterPdcScratchR_.size() >= n &&
                    pdcScratchL_.size() >= n && pdcScratchR_.size() >= n;
            }
        }
        // Observations are discarded if the transport changes while sampled.
        // Equality is not a pin and must never authorize future dispatch.
        if (epoch != transport_->playlistTransportEpoch() ||
            looping != transport_->isLooping() || range != transport_->getLoopRange() ||
            position != transport_->getPosition()) return {};
        return result;
    }

    // QA-only stage hooks: run click generation before each graph slice and
    // master/click output immediately after it, while the slice clock/fade is current.
    // Fixture owns all stage lifetimes; no shipping caller or count-in support.
    template <typename Before, typename After>
    bool processPlaylistLoopWithStagesForTests(const juce::AudioSourceChannelInfo& output,
                                              int segmentBudget, Before before, After after)
    {
        if(!transport_ || !tracks_ || !routing_ || !transport_->isPlaying() ||
           transport_->isRecording() || liveInputBuffer_!=nullptr ||
           postFaderRecordCaptureEnabled_ || !transport_->isLooping() ||
           output.buffer==nullptr || output.buffer->getNumChannels()!=2 ||
           output.startSample<0 || output.numSamples<=0 ||
           output.startSample>output.buffer->getNumSamples() ||
           output.numSamples>output.buffer->getNumSamples()-output.startSample)
            return false;
        const auto [start,end]=transport_->getLoopRange();
        const auto position=transport_->getPosition();
        if(position>=end)return false; // do not silently reposition transport
        auto plan=SoundEngine::PlaylistLoopSegmentPlan::make(
            position,output.numSamples,true,start,end,segmentBudget);
        if(plan.status()!=SoundEngine::PlaylistLoopSegmentPlan::Status::Ready)
            return false;
        // QA-only immutable publication pin. This does not freeze mutable
        // Track/PluginChain objects or make independent publishers atomic.
        if(playlistGraphPin_!=nullptr)return false;
        const auto chainRevision=playlistChainPublication_.load(std::memory_order_acquire);
        const auto latencyRevision=playlistLatencyPublication_.load(std::memory_order_acquire);
        if((chainRevision&1u) || (latencyRevision&1u))return false;
        const auto graph=routing_->getSnapshotPublisher().get();
        if(!graph || !apexSoundEngineCore_.validateSnapshot(graph.get()) ||
           !std::isfinite(sampleRate_) || sampleRate_<=0.0)return false;
        const auto chains=getPluginChainsSnapshotRT();
        const auto latencies=getChainLatenciesRT();
        const auto epoch=transport_->playlistTransportEpoch();
        const auto rate=sampleRate_;
        const auto stable=[&]()
        {
            return transport_->isPlaying() && !transport_->isRecording() &&
                transport_->isLooping() && transport_->getLoopRange()==std::make_pair(start,end) &&
                transport_->playlistTransportEpoch()==epoch && sampleRate_==rate &&
                liveInputBuffer_==nullptr && !postFaderRecordCaptureEnabled_ &&
                routing_->getSnapshotPublisher().get()==graph &&
                getPluginChainsSnapshotRT()==chains && getChainLatenciesRT()==latencies &&
                playlistChainPublication_.load(std::memory_order_acquire)==chainRevision &&
                playlistLatencyPublication_.load(std::memory_order_acquire)==latencyRevision;
        };
        // Check every slice's prepared capacity BEFORE modifying output.
        auto preflight=plan;
        SoundEngine::PlaylistLoopSegmentPlan::Segment segment;
        while(preflight.next(segment))
            if(segment.count>trackBuffer_.getNumSamples() ||
               static_cast<std::size_t>(segment.count)>masterPdcScratchL_.size() ||
               static_cast<std::size_t>(segment.count)>masterPdcScratchR_.size())
                return false;
        if(!stable())return false;
        const PlaylistGraphPin pin{graph,chains,latencies};
        struct ResetPin
        {
            AudioEngine& engine;
            bool completed=false;
            ~ResetPin()
            {
                engine.playlistGraphPin_=nullptr;
                if(!completed)engine.markMasterPdcDirty();
            }
        } resetPin{*this};
        playlistGraphPin_=&pin;
        // Pin the automation lane generation across all subcallbacks.
        const apex::automation::AutomationLaneStore::ScopedRtPin outerPin(
            apex::automation::AutomationLaneStore::getInstance());
#if defined(APEX_ENABLE_EXPERIMENTAL_GRAPH_PDC_PREFLIGHT) && APEX_ENABLE_EXPERIMENTAL_GRAPH_PDC_PREFLIGHT
        int observedAuthority=-1;
#endif
        while(plan.next(segment))
        {
            if(!stable() || transport_->getPosition()!=segment.position)return false;
#if defined(APEX_ENABLE_EXPERIMENTAL_GRAPH_PDC_PREFLIGHT) && APEX_ENABLE_EXPERIMENTAL_GRAPH_PDC_PREFLIGHT
            const auto beforePdc=graphPdcRenderedBlocks_.load(std::memory_order_relaxed);
#endif
            const juce::AudioSourceChannelInfo slice(
                output.buffer,output.startSample+segment.offset,segment.count);
            before(segment.position, segment.count);
            // The before stage may itself trigger a publication or seek.
            // Do not enter graph DSP with an invalidated callback ticket.
            if(!stable() || transport_->getPosition()!=segment.position)return false;
            process(slice);
            // A mid-dispatch failure may have produced partial QA output.
            // Never treat false as permission to re-render the whole buffer.
            if(!stable())return false;
#if defined(APEX_ENABLE_EXPERIMENTAL_GRAPH_PDC_PREFLIGHT) && APEX_ENABLE_EXPERIMENTAL_GRAPH_PDC_PREFLIGHT
            const auto rendered=graphPdcRenderedBlocks_.load(std::memory_order_relaxed)-beforePdc;
            if(rendered>1)return false;
            const int authority=rendered==1?1:0;
            if(observedAuthority!=-1 && observedAuthority!=authority)return false;
            observedAuthority=authority;
#endif
            after(slice, segment.offset);
            if(!stable())return false;
        }
        resetPin.completed=stable() && transport_->getPosition()==plan.nextPosition();
        return resetPin.completed;
    }

    /** Called on the audio thread. Fills the output buffer. */
    void process(const juce::AudioSourceChannelInfo& output, bool publishMasterStrip = true)
    {
        juce::ScopedNoDenormals noDenormals;
        // Standalone engine invocation and ApplicationCore callbacks use
        // the same PPQ generation for every route, track and bus.
        const apex::automation::AutomationLaneStore::ScopedRtPin enginePpqPin(
            apex::automation::AutomationLaneStore::getInstance());

        struct PlaybackPitchWriteScope
        {
            PlaybackPitchWriteScope() noexcept
            {
                DAW::PitchWriteAudit::playbackActive.store(true, std::memory_order_relaxed);
            }

            ~PlaybackPitchWriteScope() noexcept
            {
                DAW::PitchWriteAudit::playbackActive.store(false, std::memory_order_relaxed);
            }
        } playbackPitchWriteScope;

        output.clearActiveBufferRegion();

        if (!tracks_ || !transport_) return;

        bool playlistExplicitSeek=false;
        if (pluginPlayheadInfo_ != nullptr)
        {
            int64_t requestedPosition = 0;
            if (pluginPlayheadInfo_->consumePendingSeek(requestedPosition))
            {
                transport_->setPositionFromAudioThread((SamplePosition)requestedPosition);
                playlistExplicitSeek=true;
                DBG("[PluginPlayhead] plugin requested playhead seek samples=" << requestedPosition);
            }
        }

        // Snapshot the command generation before reading the block's cursor.
        // User seeks arriving during DSP own the next block, even when this
        // callback takes longer than a display frame.
        const auto playbackEpoch = transport_->playlistTransportEpoch();
        const bool isPlaying = transport_->isPlaying();
        const auto position  = transport_->getPosition();
        int  numSamples = output.numSamples;

        // ── Transport fade state machine (click-free start/stop/seek) ────
        // Professional engines never hard-cut the master mix on transport
        // changes. Two mechanisms:
        //   1. Play start → master fade-in from silence (~5 ms soft start).
        //   2. Stop       → render ONE extra block from the engine's
        //      continuation position with a linear fade-out to exact zero,
        //      so the waveform lands at 0.0 instead of truncating mid-cycle.
        // Correct at ANY buffer size and sample rate: the fade-in step is
        // derived from the sample rate; the stop fade always completes
        // within the block regardless of block length.
        bool stopFadeThisBlock = false;
        bool effectivePlaying  = isPlaying;
        SamplePosition effectivePosition = position;

        if (!isPlaying && engineWasPlaying_)
        {
            // Stop pressed between callbacks: play one final faded block.
            stopFadeThisBlock = true;
            effectivePlaying  = true;
            effectivePosition = engineStopFadePosition_;
        }
        else if (isPlaying && !engineWasPlaying_)
        {
            transportFadeGain_ = 0.0f; // soft start on play
        }

        auto renderContext = apexSoundEngineCore_.makeContext(numSamples, effectivePosition, effectivePlaying, SoundEngine::RenderMode::Live);
        if (!apexSoundEngineCore_.validateContext(renderContext))
            return;

        ++processCounter_;

        // Publish one timeline snapshot for automation and hosted plugins.
        // Preserve the real transport view for the legacy stop-fade block.
        const auto playheadSnapshot=publishLiveSegmentTimeline(position,isPlaying);

        pluginPlayheadDebugSampleCounter_ += numSamples;
        const int64_t debugIntervalSamples = (int64_t)juce::jmax(1.0, sampleRate_);
        if (pluginPlayheadDebugSampleCounter_ >= debugIntervalSamples)
        {
            pluginPlayheadDebugSampleCounter_ %= debugIntervalSamples;
            DBG("[PluginPlayhead] samples=" + juce::String(playheadSnapshot.timeInSamples)
                + " seconds=" + juce::String(playheadSnapshot.timeInSeconds)
                + " bpm=" + juce::String(playheadSnapshot.bpm)
                + " playing=" + juce::String(playheadSnapshot.isPlaying ? "true" : "false")
                + " recording=" + juce::String(playheadSnapshot.isRecording ? "true" : "false")
                + " ppq=" + juce::String(playheadSnapshot.ppqPosition));
        }

        // Use the EFFECTIVE transport view so the stop-fade block renders as a
        // seamless continuation (no DSP reset mid-fade). The real play→stop
        // discontinuity fires on the NEXT block, when output is already silent.
        const bool transportDiscontinuous = clipRenderCore_.consumeTransportDiscontinuity(effectivePosition, effectivePlaying, numSamples);

        if (transportDiscontinuous)
            clipRenderCore_.noteDspResetRequest();
        if (transportDiscontinuous)
        {
            auto* profile=playlistGraphProfileForTests_;
            const auto start=profile ? juce::Time::getHighResolutionTicks() : 0;
           #if JUCE_ANDROID && APEX_DSP_OPTIMIZED
            resetAllClipDSPState(profile == nullptr && !inOfflineVocalRender_
                && !offlineStemRenderMask_ && transport_ && !transport_->isRecording());
           #else
            resetAllClipDSPState();
           #endif
            if(profile)
            {
                ++profile->resets;
                profile->resetTicks+=juce::Time::getHighResolutionTicks()-start;
            }
        }

        // Seek while playing (position jump): the waveform is about to jump
        // mid-cycle. Re-arm the soft start so the jump is masked by a ~5 ms
        // ramp instead of producing a hard discontinuity (click/zipper).
        if (transportDiscontinuous && effectivePlaying && !stopFadeThisBlock)
            transportFadeGain_ = 0.0f;

        // ── Read FolderBus snapshot (mute/solo, built on message thread) ────
        std::shared_ptr<const FolderBusSnapshot> fbSnap;
        if (folderBusStateModel_)
            fbSnap = folderBusStateModel_->get();

        // Legacy flat solo detection (used when no FolderBus snapshot available)
        bool anySolo = false;
        if (!fbSnap || fbSnap->effectiveSoloSet.empty())
            for (int i = 0; i < tracks_->getNumTracks(); ++i)
                if (tracks_->getTrack(i)->isSoloed()) { anySolo = true; break; }

        // ── Route-aware processing ───────────────────────────────────────
        // Read the pre-built atomic snapshot published by the message thread.
        // The audio thread NEVER touches the live RoutingGraph directly.
        // Zero locks in this path.
        if (routing_)
        {
            // The QA pin already owns the graph for the whole hardware block.
            // Only the unpinned path needs an additional shared owner here.
            const auto* pin = playlistGraphPin_;
            const auto ownedSnap = pin ? std::shared_ptr<const RoutingSnapshot>{}
                                       : routing_->getSnapshotPublisher().get();
            const auto* snap = pin ? pin->graph.get() : ownedSnap.get();
            auto automationSnap = automationManager_ != nullptr
                ? automationManager_->getSnapshotPublisher().get()
                : std::shared_ptr<const AutomationSnapshot>();
            // The QA loop preflight validates this exact immutable graph before
            // installing the pin. Publication/transport checks remain at every
            // stage boundary; unpinned production callbacks still validate normally.
            if (snap && (pin != nullptr || apexSoundEngineCore_.validateSnapshot(snap)))
            {
                masterWasProcessed_ = false;
                if(playlistCallbackAudit_)
                {
                    bool crosses=false;
                    if(isPlaying && transport_->isLooping())
                    {
                        const auto [start,end]=transport_->getLoopRange();
                        crosses=PlaylistAudit::crossesLoopBoundary(
                            effectivePosition,numSamples,start,end);
                    }
                    if(crosses)playlistCallbackAudit_->skipLoopBoundary();
                    else playlistCallbackAudit_->begin(effectivePosition,numSamples,sampleRate_,
                        effectivePlaying,transportDiscontinuous || playlistExplicitSeek,
                        playbackEpoch);
                }
                auto* profile=playlistGraphProfileForTests_;
                const auto routeStart=profile ? juce::Time::getHighResolutionTicks() : 0;
                processWithSnapshot(snap, output, numSamples, effectivePlaying, effectivePosition, anySolo, fbSnap.get(), automationSnap.get());
                if(profile&&profile->atomicGroup)
                    finishPlaylistAtomicGraphGroupForTests(*profile,effectivePosition);
                if(profile)
                {
                    ++profile->routes;
                    profile->routeTicks+=juce::Time::getHighResolutionTicks()-routeStart;
                }
                if(playlistCallbackAudit_)playlistCallbackAudit_->end();
                apexSoundEngineCore_.finalizeMasterContract(masterWasProcessed_, renderContext, output);
                apexSoundEngineCore_.sanitizeOutput(*output.buffer, output.startSample, numSamples);
            }
            else
            {
                if(playlistCallbackAudit_)playlistCallbackAudit_->reset();
                output.clearActiveBufferRegion();
            }
        }
        else
        {
            // No routing graph wired — output silence.
            if(playlistCallbackAudit_)playlistCallbackAudit_->reset();
            output.clearActiveBufferRegion();
        }

        // ── Transport fade application (click-free start/stop) ──────────
        // Applied at the FINAL master output so every source (clips, live
        // monitoring, plugins, metronome) is covered by one gate.
        {
            const int  numCh = juce::jmin(2, output.buffer->getNumChannels());
            float* outL = output.buffer->getWritePointer(0, output.startSample);
            float* outR = numCh > 1 ? output.buffer->getWritePointer(1, output.startSample) : nullptr;

            if (stopFadeThisBlock)
            {
                // Linear fade from the current gain down to exactly 0.0 across
                // this block — works for any block length. Ends at true zero so
                // the next (silent) block cannot click.
                const float g0 = transportFadeGain_;
                const float step = numSamples > 0 ? g0 / (float) numSamples : 0.0f;
                const bool storeRamp = numSamples <= (int) transportFadeRamp_.size();
                float g = g0;
                for (int s = 0; s < numSamples; ++s)
                {
                    g -= step;
                    const float gain = juce::jmax(0.0f, g);
                    outL[s] *= gain;
                    if (outR) outR[s] *= gain;
                    if (storeRamp) transportFadeRamp_[(size_t) s] = gain;   // C9
                }
                transportFadeRampActive_ = storeRamp;
                transportFadeGain_ = 0.0f;
            }
            else if (isPlaying && transportFadeGain_ < 0.9999f)
            {
                // One-pole soft start (~5 ms). Sample-rate aware: coefficient
                // derives from sampleRate_, so fade time is constant at 44.1k,
                // 48k, 96k, 192k and any buffer size.
                const float coeff = (float)(1.0 - std::exp(-1.0 / juce::jmax(1.0, sampleRate_ * 0.005)));
                const bool storeRamp = numSamples <= (int) transportFadeRamp_.size();
                float g = transportFadeGain_;
                for (int s = 0; s < numSamples; ++s)
                {
                    g += (1.0f - g) * coeff;
                    outL[s] *= g;
                    if (outR) outR[s] *= g;
                    if (storeRamp) transportFadeRamp_[(size_t) s] = g;      // C9
                }
                transportFadeRampActive_ = storeRamp;
                transportFadeGain_ = (g > 0.9999f) ? 1.0f : g;
            }
            else
            {
                transportFadeRampActive_ = false;
                if (isPlaying)
                    transportFadeGain_ = 1.0f;
            }
        }

        // Persist transport-edge state for next callback.
        engineWasPlaying_ = isPlaying;
        if (isPlaying)
            engineStopFadePosition_ = position + numSamples; // continuation point if stop comes next

        // ── Advance transport ────────────────────────────────────────────
        if (isPlaying)
        {
            auto newPos = position + numSamples;

            if (transport_->isLooping())
            {
                auto [ls, le] = transport_->getLoopRange();
                if (le > ls && newPos >= le)
                    newPos = ls + (newPos - le) % juce::jmax((SamplePosition)1, le - ls);
            }

            transport_->tryAdvancePlayback(position, newPos, playbackEpoch);
        }

        // ── Master peak metering (for legacy compatibility) ─────────────
        float masterPeakL = output.buffer->getMagnitude(0, output.startSample, numSamples);
        float masterPeakR = output.buffer->getMagnitude(
            juce::jmin(1, output.buffer->getNumChannels() - 1), output.startSample, numSamples);
        masterPeakLevel_.store(juce::jmax(masterPeakL, masterPeakR), std::memory_order_relaxed);

        // Standalone and mono paths have no downstream MasterBusEngine.
        if (publishMasterStrip && tracks_->hasMasterTrack())
        {
            auto* master = tracks_->getMasterTrack();
            const auto seconds = float(numSamples / sampleRate_);
            master->setPeakLevels(masterPeakL, masterPeakR, seconds);
            const auto* l = output.buffer->getReadPointer(0, output.startSample);
            const auto* r = output.buffer->getNumChannels() > 1
                ? output.buffer->getReadPointer(1, output.startSample) : l;
            master->publishFxOutput(l, r, numSamples, seconds);
            master->trackLens().publish(l, r, numSamples, seconds, masterPeakL, masterPeakR);
        }
    }

    float getMasterPeakLevel() const { return masterPeakLevel_.load(std::memory_order_relaxed); }

    // ═══════════════════════════════════════════════════════════════════════
    // FORENSIC AUDIT — Timer Callback for Path Counter Report
    // ═══════════════════════════════════════════════════════════════════════
    void timerCallback() override
    {
        FORENSIC_LOG("===============================================================");
        FORENSIC_LOG("[FORENSIC AUDIT] Path Counter Report (every 2 seconds)");
        FORENSIC_LOG("===============================================================");
        FORENSIC_LOG("  normalPathHits:           " << juce::String(PitchAuditCore::normalPathHits.load()));
        FORENSIC_LOG("  independentPitchPathHits: " << juce::String(PitchAuditCore::independentPitchPathHits.load()));
        FORENSIC_LOG("  stretchOnlyPathHits:      " << juce::String(PitchAuditCore::stretchOnlyPathHits.load()));
        FORENSIC_LOG("  oldTimePitchDSPHits:      " << juce::String(PitchAuditCore::oldTimePitchDSPHits.load()));
        FORENSIC_LOG("  resampleTapeHits:         " << juce::String(PitchAuditCore::resampleTapeHits.load()));
        FORENSIC_LOG("===============================================================");

        // If independentPitchPathHits == 0 while moving pitch knob → SUSPECT 1 CONFIRMED
        if (PitchAuditCore::independentPitchPathHits.load() == 0 &&
            PitchAuditCore::oldTimePitchDSPHits.load() > 0)
        {
            FORENSIC_LOG("!!! SUSPECT 1 CONFIRMED !!!");
            FORENSIC_LOG("Independent pitch path is NEVER executed!");
            FORENSIC_LOG("Old TimePitchDSPCore is being used instead.");
        }
    }

private:
    TrackManager*        tracks_     = nullptr;
    ClipManager*         clips_      = nullptr;
    TransportController* transport_  = nullptr;
    RoutingGraph*        routing_    = nullptr;
    AudioFileManager*    audioFiles_ = nullptr;
    std::unique_ptr<PlaylistAudit> playlistCallbackAudit_;
    // Reverse destruction order: session must retire before its audit.
    std::unique_ptr<SoundEngine::PlaylistAuditSession> playlistAuditSession_;
    const Track* playlistAuditTrack_=nullptr;
    TrackID playlistAuditTrackId_;
    bool playlistAuditProofKnown_=false;
    bool playlistAuditProofEligible_=false;
    // Exact, control-thread-only identity input stamp. No hashes, no
    // serializing UI properties, and no reads from the audio callback.
    struct PlaylistAuditClipStamp
    {
        ClipID id;
        juce::String lane;
        std::array<int64_t,10> geometry;
        std::array<float,6> parameters;
        std::array<bool,5> flags;
        bool operator==(const PlaylistAuditClipStamp& other) const noexcept
        {
            return id==other.id && lane==other.lane &&
                   geometry==other.geometry && parameters==other.parameters &&
                   flags==other.flags;
        }
    };
    static PlaylistAuditClipStamp playlistAuditClipStamp(const AudioClip& clip)
    {
        return {clip.getID(),clip.getPlaylistId(),
            {clip.getStartPosition(),clip.getLength(),clip.getSourceOffset(),
             clip.getSourceStartSample(),clip.getSourceEndSample(),
             clip.getFadeInLength(),clip.getFadeOutLength(),
             clip.getFadeInCurve(),clip.getFadeOutCurve(),clip.getTimePitchMode()},
            {clip.getGain(),clip.getClipPan(),clip.getPitch(),clip.getTimeStretch(),
             clip.getFineTuneCents(),clip.getFormantSemitones()},
            {clip.isReversed(),clip.hasBakedStereoMix(),clip.getPreserveFormants(),
             clip.isPeakNormalizeActive(),clip.getAutoCrossfadeState().hasAnyRange()}};
    }
    std::vector<PlaylistAuditClipStamp> playlistAuditClipStamps_;
    // Published plugin-chain map (C3). pluginChainsBlockSnap_ is refreshed
    // once per block in processWithSnapshot() and used by all chain lookups.
    std::shared_ptr<const PluginChainSnapshotMap> pluginChainsSnapshot_;
    std::shared_ptr<const PluginChainSnapshotMap> pluginChainsBlockSnap_;
    std::shared_ptr<const OfflineStemRenderMask> offlineStemRenderMask_;
    FolderBusStateModel* folderBusStateModel_ = nullptr;
    DAW::PianoRollPlaybackCore* midiPlayback_ = nullptr;
    DAW::MidiInputCore* midiInput_ = nullptr;
    DAW::VirtualMidiKeyboardCore* virtualKeyboard_ = nullptr;
    DAW::StepSequencerModel* stepSequencerModel_ = nullptr;
    DAW::StepSequencerPlaybackCore stepSequencerPlayback_;
    PluginPlayheadInfoCore* pluginPlayheadInfo_ = nullptr;
    ClipRegionPluginCore* clipRegionPlugins_ = nullptr;
    AutomationManagerCore* automationManager_ = nullptr;
    apex::vocaltune::ApexTuneIntegrationCore* vocalTuneIntegration_ = nullptr;
    const juce::AudioBuffer<float>* liveInputBuffer_ = nullptr;
    int liveInputNumSamples_ = 0;
    int liveInputOffset_ = 0;
    int liveInputValidChannels_ = 0;
    void* postFaderRecordContext_ = nullptr;
    PostFaderRecordTap postFaderRecordTap_ = nullptr;
    bool postFaderRecordCaptureEnabled_ = false; // set on the device callback thread

    // Hash functor for juce::String keys in unordered_map — O(1) average lookup.
    struct JuceStringHash
    {
        size_t operator()(const juce::String& s) const noexcept { return (size_t) s.hashCode64(); }
    };

    std::unordered_map<TrackID, float, JuceStringHash> liveInputMonitorGainByTrack_;

    // Generation-validated per-clip audio resolution (see resolveClipAudio).
    struct ClipAudioCacheRef
    {
        AudioFileManager::CachedAudioHandle handle;
        const juce::AudioBuffer<float>* buffer = nullptr;
        double sourceRate = 44100.0;
        std::uint64_t generation = ~0ull;
    };
    std::unordered_map<ClipID, ClipAudioCacheRef, JuceStringHash> clipAudioCacheMap_;
    float liveInputMonitorSmoothingCoeff_ = 1.0f;
    static constexpr float liveInputMonitorEpsilon_ = 1.0e-5f;
    struct MonitorJumpDiagState
    {
        float prevLast = 0.0f;
        float maxJumpThisSec = 0.0f;
        double jumpSumThisSec = 0.0;
        int blocksThisSec = 0;
        bool hasPrevLast = false;
        double lastLogMs = 0.0;
    };
    std::atomic<int64_t> diagMonitorBlocks_ { 0 };
    std::atomic<int64_t> diagMonitorMixedBlocks_ { 0 };
    std::atomic<int64_t> diagMonitorShortRejects_ { 0 };
    std::atomic<int64_t> diagMonitorZeroInputRejects_ { 0 };
    std::atomic<float> diagLastMonitorSmoothedGain_ { 0.0f };
    std::atomic<int64_t> diagLastMonitorTrackHash_ { 0 };
    int64_t diagMonitorSamplesAccum_ = 0;
    double diagLastMonitorFxLogMs_ = 0.0;
    int diagLastMonitorFxPrepareResetTotal_ = 0;
    std::unordered_map<TrackID, MonitorJumpDiagState, JuceStringHash> monitorJumpDiagByTrack_;

    double sampleRate_ = 44100.0;
    int    blockSize_  = 512;
    SoundEngine::ApexSoundEngineCore apexSoundEngineCore_;
    SoundEngine::ApexRoutingBufferCore routingBuffers_;
    SoundEngine::ApexClipRenderCore clipRenderCore_;

    juce::AudioBuffer<float> mixBuffer_;
    juce::AudioBuffer<float> trackBuffer_;
    std::atomic<float> masterPeakLevel_{0.f};
    std::atomic<double> currentBpm_{120.0}; // Project BPM for tempo-relative clip playback

    // Per-clip DSP cores for Mode 1-6 processing (one per unique ClipID)
    std::unordered_map<ClipID, std::unique_ptr<ArrangementEditor::TimePitchDSPCore>, JuceStringHash> clipDspMap_;
    static constexpr int kIdentityDirectRenderPath = std::numeric_limits<int>::min();
    // One retained node per clip; validity is independent for source metadata,
    // fallback cursor and render path. A reset invalidates all three without
    // destroying nodes or treating an old cursor as current.
    struct ClipRenderHistory
    {
        SamplePosition endOffset = 0;
        uint64_t block = 0;
        int mode = 0, path = 0;
        double sourceRate = 0.0;
        bool tuned = false, sourceValid = false;
        bool cursorValid = false, pathValid = false;
       #if JUCE_ANDROID
        SoundEngine::PlaybackReadAhead::Cursor playback;
        SoundEngine::AnticipativeClips::Cursor anticipated;
       #endif
        void setPath(int value) noexcept { path=value; pathValid=true; }
    };
    std::unordered_map<ClipID, ClipRenderHistory, JuceStringHash> clipRenderHistory_;
   #if JUCE_ANDROID
    struct ClipWorker final : juce::Thread
    {
        ClipWorker() : juce::Thread("APEX clip read ahead") {}
        ~ClipWorker() override { stopThread(-1); }
        SoundEngine::AnticipativeClips clips;
        void run() override
        {
            juce::ScopedNoDenormals denormals;
            int warm = 0;
            while (!threadShouldExit())
            {
                if (clips.produce()) warm = 64;
                wait(warm > 0 ? 3 : 64);
                if (warm > 0) --warm;
            }
        }
    };
    std::unique_ptr<ClipWorker> clipWorker_;
    std::unique_ptr<SoundEngine::PlaybackReadAhead> readAhead_;
    std::array<ClipReadEdge, 256> clipEdges_{};
    std::atomic<int> clipRecoveries_{0};
   #endif
    uint64_t                         processCounter_ = 0;
    int64_t                          pluginPlayheadDebugSampleCounter_ = 0;
    bool                             masterWasProcessed_ = false;
    TrackFreezeStore freezes_;
    TrackFreezeAudio* freezeCapture_ = nullptr;

    // Publish the samples actually routed from a strip, including the mute
    // envelope. Its gain is monotone, so a unity block can reuse the exact
    // peaks already computed during the fader multiply. No second DSP pass.
    void publishStripOutput(Track& track, const juce::AudioBuffer<float>& data,
                            int count, VolumeRampCore::StereoPeaks peaks,
                            const float* mute, bool silent = false) noexcept
    {
        if (inOfflineVocalRender_ || offlineStemRenderMask_ || count < 1) return;
        const int other = juce::jmin(1, data.getNumChannels() - 1);
        if (silent) peaks = {};
        else if (mute && (mute[0] != 1.f || mute[count - 1] != 1.f))
            peaks = { data.getMagnitude(0, 0, count), data.getMagnitude(other, 0, count) };
        const auto seconds = static_cast<float>(count / sampleRate_);
        track.setPeakLevels(peaks.left, peaks.right, seconds);
        const float scale = silent ? 0.f : 1.f;
        track.trackLens().publish(data.getReadPointer(0), data.getReadPointer(other),
                                  count, seconds, peaks.left, peaks.right, false, scale, scale);
    }

    bool freezeMatches(const TrackFreezeAudio& asset, const RoutingSnapshot& graph,
                       const AutomationSnapshot* automation) const noexcept
    {
        if (asset.rate != sampleRate_ || asset.tempo != (transport_ ? transport_->getTempo() : getCurrentTempo())
            || asset.media != (audioFiles_ ? audioFiles_->getChangeGeneration() : 0)
            || asset.automation != (automation ? automation->version : 0)
            || asset.lanes != apex::automation::AutomationLaneStore::getInstance().getChangeGeneration())
            return false;
        // A second freeze or export republishes even an unchanged graph.
        // Compare immutable routing data, never live routes or version alone.
        if (asset.graph.get() != &graph)
        {
            const auto& original = *asset.graph;
            if (original.nodes.size() != graph.nodes.size() || original.edges.size() != graph.edges.size()
                || original.processingOrder != graph.processingOrder) return false;
            for (size_t i=0; i<graph.nodes.size(); ++i)
            {
                const auto& a = original.nodes[i];
                const auto& b = graph.nodes[i];
                if (a.id != b.id || a.trackId != b.trackId || a.type != b.type || a.active != b.active)
                    return false;
            }
            for (size_t i=0; i<graph.edges.size(); ++i)
            {
                const auto& a = original.edges[i];
                const auto& b = graph.edges[i];
                if (a.id != b.id || a.sourceNodeId != b.sourceNodeId || a.destNodeId != b.destNodeId ||
                    a.type != b.type || a.active != b.active || a.bypassed != b.bypassed ||
                    a.tapPoint != b.tapPoint || a.destinationPluginId != b.destinationPluginId ||
                    a.destinationBusIndex != b.destinationBusIndex || a.retiring != b.retiring) return false;
                if (a.gain != b.gain)
                    for (const auto& input : asset.inputs)
                        if (input.node == b.destNodeId) return false;
            }
        }
        for (const auto& input : asset.inputs)
        {
            auto* t = tracks_->getTrack(input.track);
            if (!t || t->isArmed() || t->getMonitoringState().getMode() == InputMonitorMode::On
                || t->getInputTrim().getTargetGainDb() != input.trim || t->isAutomationMuted() != input.automationMuted
                || static_cast<int>(t->getRole()) != input.role)
                return false;
            // The target's fader, mute, pan and polarity remain live.
            if (input.track != asset.target &&
                (t->getVolume() != input.volume || t->getPan() != input.pan ||
                 t->isMuted() != input.muted || t->isPolarityInverted() != input.inverted))
                return false;
        }
        if (asset.inputs.size() > 1)
            for (int i=0; i<tracks_->getNumTracks(); ++i)
                if (auto* t = tracks_->getTrack(i); t && t->isSoloed()) return false;
        return true;
    }

    template<class Process>
    void processOrReplay(const TrackID& id, const RoutingSnapshot& graph,
                         const AutomationSnapshot* automation, juce::AudioBuffer<float>& buffer,
                         int count, int64_t position, bool rolling, Process&& process)
    {
        if (!inOfflineVocalRender_ && freezes_.replay(id,
            [&](const TrackFreezeAudio& asset) { return freezeMatches(asset, graph, automation); },
            [&](const TrackFreezeAudio& asset)
            {
                if (asset.through == 0) return asset.copyTo(buffer, position, count, rolling);
                process(TrackFreezeInsertPass{nullptr, &asset, position, rolling});
                return true;
            }))
            return;
        // Regular exports always use all original inserts. Only a dedicated
        // freeze pass may record a cut point inside the rack.
        auto* take = inOfflineVocalRender_ && freezeCapture_ && !freezeCapture_->clipsOnly && id == freezeCapture_->target
                   ? freezeCapture_ : nullptr;
        if (take && !freezeMatches(*take, graph, automation)) take->valid.store(false);
        process(TrackFreezeInsertPass{take && take->through > 0 ? take : nullptr, nullptr, position, rolling});
        if (take && take->through == 0) take->append(buffer, position, count);
    }

    bool                             inOfflineVocalRender_ = false;
    int                              offlineRouteDebugBlocksRemaining_ = 0;

    // ── Transport fade state (audio-thread only) ─────────────────────────
    // Click-free play start / stop / seek. transportFadeGain_ is the master
    // output gate: 0 → silence, 1 → unity. engineWasPlaying_ detects the
    // play→stop edge so we can render one final fade-out block from
    // engineStopFadePosition_ (the engine's continuation point).
    float          transportFadeGain_       = 1.0f;
    bool           engineWasPlaying_        = false;
    SamplePosition engineStopFadePosition_  = 0;
    // C9: exact per-sample fade curve applied this block (unity capacity
    // worstCaseBlock); lets the click/metronome join the same fade.
    std::vector<float> transportFadeRamp_;
    bool           transportFadeRampActive_ = false;

    // Scratch buffer for renderClipSegment output before gain/fade mix
    std::vector<float> scratchBuf_;

    // Per-block pitch ramp buffer — preallocated in prepare(), reused every block.
    // Filled by PitchSmootherCore::getNextSemitones() for every sample in the block.
    // Eliminates the old "get one sample, discard the rest" zipper pattern.
    std::vector<float> pitchRamp_;

    // Per-block Resample-mode read-rate trajectory — pow(2, st/12) * scale for
    // every sample of the block, computed once per block and reused by all
    // channels. Consumed by the inline Resample path so pitch automation is
    // applied per sample instead of once per block.
    std::vector<double> resampleRateRamp_;

    // Per-block clip gain ramp buffer — prevents zipper when clip gain automation
    // or the gain slider changes. Filled once per clip before the per-sample loop.
    std::vector<float> clipGainRamp_;
   #if APEX_DSP_OPTIMIZED
    std::unordered_map<ClipID, std::optional<float>, JuceStringHash> lastClipGain_;
   #else
    std::unordered_map<ClipID, float, JuceStringHash> lastClipGain_;
   #endif

    // Per-block Tape Stop trajectory, evaluated from the immutable clip
    // automation snapshot.  It is prepared at the device boundary so the
    // clip render path never allocates for automation or curve evaluation.
    std::vector<float> tapeStopRamp_;

    // Independent pitch cores — one per clip (preserves grain state per clip)
    std::unordered_map<ClipID, std::unique_ptr<ArrangementEditor::ClipIndependentPitchCore>, JuceStringHash> clipPitchCoreMap_;
    std::unordered_map<ClipID, std::unique_ptr<ArrangementEditor::PitchSmootherCore>, JuceStringHash> clipPitchSmootherMap_;

    struct ClipPanRampState
    {
        float smoothedPan = 0.0f;
        bool initialised = false;
    };
    std::unordered_map<ClipID, ClipPanRampState, JuceStringHash> clipPanRampMap_;
    std::vector<float> clipPanLeftRamp_;
    std::vector<float> clipPanRightRamp_;

    // Per-track volume/pan smoother — eliminates zipper from block-rate gain
    std::unordered_map<TrackID, std::unique_ptr<VolumeRampCore>, JuceStringHash> trackVolumeRampMap_;
    std::unordered_map<TrackID, std::unique_ptr<MuteFadeCore>, JuceStringHash> muteFadeMap_;
    std::unordered_map<ClipID, std::unique_ptr<APEX::TapeStop::ProcessorCore>, JuceStringHash> clipTapeStopProcessorMap_;
    // Stable parameter IDs are built on the control thread during prewarm so
    // the clip render path does not construct a juce::String per callback.
    std::unordered_map<ClipID, juce::String, JuceStringHash> clipTapeStopParameterIdMap_;

    struct ClipTapeStopState
    {
        SamplePosition lastSampleEnd = 0;
        int64_t regionStart = 0;
        int64_t regionEnd = 0;
        int direction = (int) APEX::TapeStop::TransitionDirection::Ending;
        bool active = false;
    };
    std::unordered_map<ClipID, ClipTapeStopState, JuceStringHash> clipTapeStopStateMap_;

    // Persistent fractional source position for the inline Resample path.
    // A block-constant read rate re-anchored from engineClipOffset jumps the
    // source position by (engineClipOffset + count) * deltaRate whenever the
    // pitch changes between blocks — audible zipper/glitch under pitch
    // automation or knob drags. Accumulating the per-sample rate keeps the
    // source position continuous. The state is only reused while the clip's
    // engine offset advances contiguously; seeks/loops re-anchor.
    struct ResampleReadState
    {
        double delta = 0.0;                    // source samples consumed since source start
        SamplePosition nextEngineOffset = -1;  // expected engineClipOffset for continuity
        bool valid = false;
    };
    std::unordered_map<ClipID, ResampleReadState, JuceStringHash> resampleReadStateMap_;

    juce::AudioBuffer<float> pitchInputBuffer_;
    juce::AudioBuffer<float> pitchOutputBuffer_;
    juce::AudioBuffer<float> clipRegionPluginBuffer_;

    uint64_t lastRoutingSnapshotVersion_ = 0;

    // Engine-owned gain ramp state for every live routing edge, keyed by RouteID.
    // The audio thread reads EdgeSnapshot.gain as target and drives these ramps —
    // no RoutingConnection* access on the audio thread.
    std::unordered_map<RouteID, ConnectionGainRampCore, JuceStringHash> connectionGainRamps_;

    // Pre-FX tap: snapshot of the track buffer captured BEFORE the plugin chain runs
    juce::AudioBuffer<float> preFxBuffer_;

    // PDC delay lines for sidechain edges:
    //   key   = destNodeId
    //   value = circular delay buffer [2 ch x maxDelaySamples]
    // Each sidechain destination may need compensation when its source track
    // has lookahead plugins that introduce latency.
    std::unordered_map<juce::String, SoundEngine::ApexPdcDelayLineCore, JuceStringHash> pdcLines_;
    MasterPdcCore masterPdc_;
    std::atomic<bool> masterPdcDirty_ { true };
#if defined(APEX_ENABLE_EXPERIMENTAL_GRAPH_PDC_PREFLIGHT) && APEX_ENABLE_EXPERIMENTAL_GRAPH_PDC_PREFLIGHT
    DAW::PdcResearch::ProgrammeRoutePdcSnapshotHandoffResearchCore graphPdcPreflight_;
    std::atomic<std::uint64_t> graphPdcMatchedBlocks_{0};
    std::atomic<std::uint64_t> graphPdcRejectedBlocks_{0};
    std::atomic<std::uint64_t> graphPdcRenderedBlocks_{0};
    std::atomic<std::uint64_t> graphPdcMonitoringFallbackBlocks_{0};
    std::atomic<std::uint64_t> graphPdcLegacyResyncs_{0};
    // Enabled only in the feature-branch production CANDIDATE binary.
    // The release build on main remains untouched until all CI, transition
    // and physical-monitoring gates pass. Record-armed tracks still fall
    // back to the existing low-latency monitoring authority each block.
#if defined(APEX_PDC_V2_PRODUCTION_CANDIDATE) && APEX_PDC_V2_PRODUCTION_CANDIDATE
    std::atomic<bool> graphPdcRenderEnabled_{true};
#else
    std::atomic<bool> graphPdcRenderEnabled_{false};
#endif
    void* graphPdcTrackInputContext_=nullptr;
    GraphPdcTrackInputForTests graphPdcTrackInputForTests_=nullptr;
    void* graphPdcInsertContext_=nullptr;
    GraphPdcInsertForTests graphPdcInsertForTests_=nullptr;
    std::atomic<std::uint64_t> graphPdcLatencyRevision_{0};
    std::atomic<std::uint64_t> graphPdcPreparedLatencyRevision_{0};
    // V2 edges stop advancing whenever monitoring requires legacy PDC.
    // The RT callback marks a new epoch. Only a freshly prepared control
    // generation may re-enable V2 after that monitoring gap.
    std::atomic<std::uint64_t> graphPdcTimelineEpoch_{0};
    std::atomic<std::uint64_t> graphPdcPreparedTimelineEpoch_{0};
    bool graphPdcLegacyHistoryInvalidationPending_=false; // audio thread only
    // Audio-thread only, valid only during ScopedResetResearchGraphPdc.
    DAW::PdcResearch::ProgrammeRoutePdcSnapshotHandoffResearchCore::PreparedGeneration* graphPdcActiveRt_=nullptr;
#endif

    // Published per-track plugin-chain latency map (message thread publishes,
    // audio thread acquires). Read via getChainLatenciesRT() only.
    std::shared_ptr<const ChainLatencyMap> chainLatencies_;
    // Single control writer per publication. Odd means publication in flight.
    // Monotonic counters also detect re-publication of the same shared_ptr.
    std::atomic<uint64_t> playlistChainPublication_{0}, playlistLatencyPublication_{0};
    struct PlaylistGraphPin
    {
        std::shared_ptr<const RoutingSnapshot> graph;
        std::shared_ptr<const PluginChainSnapshotMap> chains;
        std::shared_ptr<const ChainLatencyMap> latencies;
    };
    const PlaylistGraphPin* playlistGraphPin_=nullptr; // QA audio thread only
    PlaylistGraphProfileForTests* playlistGraphProfileForTests_=nullptr;
    PlaylistNativeShadowCounters* playlistNativeShadow_=nullptr;
    bool playlistResetReuseForTests_=false;

    // C6: monitoring-PDC mode (default Bypass per product decision) and the
    // Reduced-mode compensation cap, computed in prepare().
    std::atomic<int> monitoringPdcMode_ { (int) DAW::LiveMonitoringBypassCore::Mode::Bypass };
    int monitoringPdcReducedCap_ = 1024;
    // Pre-allocated scratch buffers for PDC sidechain reads — avoids
    // heap allocation inside the audio callback (Bug 46).
    std::vector<float> pdcScratchL_;
    std::vector<float> pdcScratchR_;
    std::vector<float> masterPdcScratchL_;
    std::vector<float> masterPdcScratchR_;

    /** Returns (creating if necessary) the per-clip ClipIndependentPitchCore. */
    ArrangementEditor::ClipIndependentPitchCore& getOrCreateClipPitchCore(const ClipID& id)
    {
        auto it = clipPitchCoreMap_.find(id);
        if (it == clipPitchCoreMap_.end())
        {
            auto core = std::make_unique<ArrangementEditor::ClipIndependentPitchCore>();
            core->prepare(sampleRate_, blockSize_, 2);
            it = clipPitchCoreMap_.emplace(id, std::move(core)).first;
        }
        return *it->second;
    }

    /** Returns (creating if necessary) the per-clip pitch smoother used by the connected audio path. */
    ArrangementEditor::PitchSmootherCore& getOrCreateClipPitchSmoother(const ClipID& id)
    {
        auto it = clipPitchSmootherMap_.find(id);
        if (it == clipPitchSmootherMap_.end())
        {
            auto smoother = std::make_unique<ArrangementEditor::PitchSmootherCore>();
            smoother->prepare(sampleRate_, 0.050);
            it = clipPitchSmootherMap_.emplace(id, std::move(smoother)).first;
        }
        return *it->second;
    }

    /** Returns (creating if necessary) the per-clip TimePitchDSPCore. */
    ArrangementEditor::TimePitchDSPCore& getOrCreateClipDSP(const ClipID& id)
    {
        auto it = clipDspMap_.find(id);
        if (it == clipDspMap_.end())
        {
            auto core = std::make_unique<ArrangementEditor::TimePitchDSPCore>();
            core->prepare(sampleRate_, blockSize_);
            it = clipDspMap_.emplace(id, std::move(core)).first;
        }
        return *it->second;
    }

public:
    /** C10: pre-create the heavy per-clip DSP cores (pitch smoother,
     *  independent pitch core, time-pitch DSP) on the MESSAGE THREAD from
     *  clip lifecycle hooks (create / recreate / project load), so the
     *  audio thread never allocates FFT-heavy DSP on first realtime
     *  playback. Small ramp/fade cores stay lazy by design (bounded
     *  one-node allocations, approved in the audit). No-ops when the
     *  device is not started; prepare() re-prepares every core on device
     *  start (Bug 17 fix path), so early-created cores are recalibrated. */
    void prewarmClipDSP(const ClipID& clipId)
    {
        jassert(juce::MessageManager::existsAndIsCurrentThread());
        if (sampleRate_ <= 0.0 || blockSize_ <= 0)
            return;
        (void) getOrCreateClipPitchSmoother(clipId);
        (void) getOrCreateClipPitchCore(clipId);
        (void) getOrCreateClipDSP(clipId);
        (void) getOrCreateClipTapeStopProcessor(clipId);
        clipTapeStopParameterIdMap_.try_emplace(
            clipId, AutomationLaneCore::makeClipTapeStopParameterId(clipId));
        clipTapeStopStateMap_.try_emplace(clipId);
        resampleReadStateMap_.try_emplace(clipId);
        clipRenderHistory_.try_emplace(clipId);
    }

private:
    // Apply the native PPQ-volume envelope before the DSP gain ramp, not by
    // waiting for the 60 Hz MixerStrip parameter listener. Reuses the atomic
    // track->ParameterID cache (rebuilt on project load) and immutable RT
    // snapshots. Must never call a key-registry String/locking API here.
    float resolveNativeFaderGainRT (const Track& track, float legacyGain) const noexcept
    {
        auto* range = FaderRangeCore::getGlobalInstance();
        if (range == nullptr)
            return legacyGain;

        auto& system = apex::automation::AutomationSystem::getInstance();
        auto& clock = system.getClock();
        return apex::automation::getNativeTrackVolumeGainRT(
            track.getNativeVolumeAutomationIDRT(), legacyGain,
            clock.captureInputPPQ(), clock.isTransportRollingRT(),
            track.isAutomationMuted(), system.getRegistry(), system.getLaneStore(),
            system.getModeState(), *range);
    }

    // PPQ pan is evaluated in DSP even with the mixer panel closed and during
    // offline bounces. The ParameterID is cached on Track and rebound on load.
    float resolveNativePanRT (const Track& track, float legacyPan) const noexcept
    {
        auto& system = apex::automation::AutomationSystem::getInstance();
        auto& clock = system.getClock();
        return apex::automation::getNativeTrackPanRT(
            track.getNativePanAutomationIDRT(), legacyPan,
            clock.captureInputPPQ(), clock.isTransportRollingRT(),
            track.isAutomationMuted(), system.getRegistry(), system.getLaneStore(),
            system.getModeState());
    }

    // Resolve a stepped PPQ mute in DSP, including every ancestor FolderBus.
    // The message thread precomputes the ancestor chain in the immutable
    // FolderBusSnapshot: no folder traversal, String key or mutex on RT.
    bool resolveNativeMutedRT (const Track& track,
                               const FolderBusSnapshot* fbSnap) const noexcept
    {
        auto& system = apex::automation::AutomationSystem::getInstance();
        auto& clock = system.getClock();
        const double ppq = clock.captureInputPPQ();
        const bool rolling = clock.isTransportRollingRT();
        const auto readMute = [&] (apex::automation::ParameterID id,
                                  bool manual, bool automationMuted) noexcept
        {
            return apex::automation::getNativeTrackMuteRT(
                id, manual, ppq, rolling, automationMuted,
                system.getRegistry(), system.getLaneStore(), system.getModeState());
        };

        if (readMute(track.getNativeMuteAutomationIDRT(),
                     track.isMuted(), track.isAutomationMuted()))
            return true;

        if (fbSnap != nullptr)
        {
            auto path = fbSnap->muteAncestorChains.find(track.getID());
            if (path != fbSnap->muteAncestorChains.end())
                for (const auto& ancestor : path->second)
                    if (readMute(ancestor.parameterID, ancestor.manualMuted,
                                 ancestor.automationMuted))
                        return true;
        }
        return false;
    }

    VolumeRampCore& getOrCreateVolumeRamp(const TrackID& trackId)
    {
        auto it = trackVolumeRampMap_.find(trackId);
        if (it != trackVolumeRampMap_.end())
            return *it->second;

        auto core = std::make_unique<VolumeRampCore>();
        core->prepare(sampleRate_, juce::jmax(8192, blockSize_));
        auto* corePtr = core.get();
        trackVolumeRampMap_[trackId] = std::move(core);
        return *corePtr;
    }

    MuteFadeCore& getOrCreateMuteFade(const TrackID& trackId)
    {
        auto it = muteFadeMap_.find(trackId);
        if (it != muteFadeMap_.end())
            return *it->second;

        auto core = std::make_unique<MuteFadeCore>();
        core->prepare(sampleRate_, blockSize_);
        auto* corePtr = core.get();
        muteFadeMap_[trackId] = std::move(core);
        return *corePtr;
    }

    APEX::TapeStop::ProcessorCore& getOrCreateClipTapeStopProcessor(const ClipID& clipId)
    {
        auto it = clipTapeStopProcessorMap_.find(clipId);
        if (it != clipTapeStopProcessorMap_.end())
            return *it->second;

        auto core = std::make_unique<APEX::TapeStop::ProcessorCore>();
        core->prepare(sampleRate_, blockSize_, 2);
        auto* corePtr = core.get();
        clipTapeStopProcessorMap_[clipId] = std::move(core);
        return *corePtr;
    }

    void resetClipTapeStopState(const ClipID& clipId)
    {
        auto processorIt = clipTapeStopProcessorMap_.find(clipId);
        if (processorIt != clipTapeStopProcessorMap_.end() && processorIt->second)
            processorIt->second->reset();

        auto stateIt = clipTapeStopStateMap_.find(clipId);
        if (stateIt != clipTapeStopStateMap_.end())
            stateIt->second = {};
    }

    static APEX::TapeStop::TransitionDirection inferClipTapeStopDirection(
        const AutomationSnapshot::LaneSnapshot& lane,
        int64_t clipStart,
        int64_t clipEnd) noexcept
    {
        const float firstValue = juce::jlimit(0.0f, 1.0f, lane.points.front().value);
        const float lastValue = juce::jlimit(0.0f, 1.0f, lane.points.back().value);

        // The existing Tape Stop parameter is stopped amount: 0 = normal,
        // 1 = stopped.  A rising lane therefore brakes into an ending;
        // a falling lane starts stopped and ramps into normal playback.
        if (firstValue > lastValue + 0.0001f)
            return APEX::TapeStop::TransitionDirection::Beginning;
        if (lastValue > firstValue + 0.0001f)
            return APEX::TapeStop::TransitionDirection::Ending;

        // Degenerate/held automation is still deterministic: placement at a
        // clip boundary chooses the state-machine entry direction.
        if (lane.points.front().timeSamples <= clipStart)
            return APEX::TapeStop::TransitionDirection::Beginning;
        if (lane.points.back().timeSamples >= clipEnd)
            return APEX::TapeStop::TransitionDirection::Ending;
        return APEX::TapeStop::TransitionDirection::Ending;
    }

    void applyClipTapeStop(Clip* clip,
                           SamplePosition playPos,
                           int numSamples,
                           const AutomationSnapshot* automationSnapshot,
                           juce::AudioBuffer<float>& isolatedBuffer)
    {
        auto* audioClip = dynamic_cast<AudioClip*>(clip);
        if (audioClip == nullptr)
            return;

        std::shared_ptr<const AutomationSnapshot> ownedSnapshot;
        if (automationSnapshot == nullptr && automationManager_ != nullptr)
        {
            ownedSnapshot = automationManager_->getSnapshotPublisher().get();
            automationSnapshot = ownedSnapshot.get();
        }

        // No lane can be active in an empty snapshot. Reset exactly as on
        // a failed lookup, before repeating the source range calculation.
        if (!hasRenderLanes(automationSnapshot))
        {
            resetClipTapeStopState(audioClip->getID());
            return;
        }

        const auto clipStart = audioClip->getStartPosition();
        const auto clipLength = audioClip->getProcessedTimelineLength();
        const auto readPlan = SoundEngine::ApexSourceReadContractCore::makeReadPlan(
            playPos, numSamples, clipStart, clipLength);

        if (!readPlan.intersects || readPlan.count <= 0)
        {
            resetClipTapeStopState(audioClip->getID());
            return;
        }

        // RT path: findLaneRT performs a bounded immutable scan and never
        // lazily builds the UI snapshot's hash index.
        const auto parameterIdIt = clipTapeStopParameterIdMap_.find(audioClip->getID());
        if (parameterIdIt == clipTapeStopParameterIdMap_.end())
            return;

        const auto* lane = automationSnapshot->findLaneRT(
            audioClip->getTrackID(), parameterIdIt->second);

        // Backward compatibility: projects saved before the clip-local tape
        // stop lane existed carry a TRACK-level "track.tape_stop" lane. If the
        // clip lane is absent, fall back to the legacy lane — the region logic
        // below already clamps it to this clip's range, so old projects keep
        // working with no data migration at all.
        if (lane == nullptr || !lane->enabled || lane->points.size() < 2)
        {
            if (auto* legacyLane = automationSnapshot->findLaneRT(
                    audioClip->getTrackID(), AutomationLaneCore::trackTapeStopParameterId))
            {
                if (legacyLane->enabled && legacyLane->points.size() >= 2)
                    lane = legacyLane;
            }
        }

        if (lane == nullptr || !lane->enabled || lane->points.size() < 2)
        {
            resetClipTapeStopState(audioClip->getID());
            return;
        }

        auto processorIt = clipTapeStopProcessorMap_.find(audioClip->getID());
        auto stateIt = clipTapeStopStateMap_.find(audioClip->getID());
        if (processorIt == clipTapeStopProcessorMap_.end()
            || processorIt->second == nullptr
            || stateIt == clipTapeStopStateMap_.end())
        {
            // A missing prewarmed core is a safe silent/no-op failure.  Never
            // allocate a Tape Stop processor from the realtime render path.
            return;
        }

        const int64_t clipEnd = clipStart + clipLength;
        const int64_t regionStart = lane->points.front().timeSamples;
        const int64_t regionEnd = lane->points.back().timeSamples;
        if (regionEnd <= regionStart)
        {
            resetClipTapeStopState(audioClip->getID());
            return;
        }

        // The lane point interval is the actual Tape Stop duration.  Clip
        // boundaries clamp only the usable portion; the clip's stored length
        // is never rewritten.
        const int64_t usableStart = juce::jmax<int64_t>(clipStart, regionStart);
        const int64_t usableEnd = juce::jmin<int64_t>(clipEnd, regionEnd);
        const int64_t renderStart = (int64_t) playPos + readPlan.bufferStart;
        const int64_t renderEnd = renderStart + readPlan.count;
        const int64_t activeStart = juce::jmax<int64_t>(renderStart, usableStart);
        const int64_t activeEnd = juce::jmin<int64_t>(renderEnd, usableEnd);
        if (activeEnd <= activeStart)
        {
            // Past the end of the region: the tape stop effect is over and the
            // clip resumes normal playback for the remainder of the clip.
            resetClipTapeStopState(audioClip->getID());
            return;
        }

        const auto direction = inferClipTapeStopDirection(*lane, clipStart, clipEnd);
        const int directionInt = (int) direction;
        auto& state = stateIt->second;
        const bool continuous = state.active
            && state.regionStart == regionStart
            && state.regionEnd == regionEnd
            && state.direction == directionInt
            && state.lastSampleEnd == activeStart;

        const int activeOffset = (int) (activeStart - renderStart);
        const int activeCount = (int) (activeEnd - activeStart);
        if (activeOffset < 0 || activeCount <= 0
            || activeOffset + activeCount > readPlan.count
            || activeCount > (int) tapeStopRamp_.size())
        {
            resetClipTapeStopState(audioClip->getID());
            return;
        }

        if (! continuous)
        {
            const float initialValue = lane->getValueAtSample(activeStart, 0.0f);
            processorIt->second->beginTransition(direction, initialValue);
        }

        for (int i = 0; i < activeCount; ++i)
            tapeStopRamp_[(size_t) i] = lane->getValueAtSample(activeStart + i, 0.0f);

        const int channels = isolatedBuffer.getNumChannels();
        if (channels < 1 || isolatedBuffer.getNumSamples() < readPlan.bufferStart + readPlan.count)
            return;

        auto& processor = *processorIt->second;
        auto* left = isolatedBuffer.getWritePointer(0, readPlan.bufferStart + activeOffset);
        auto* right = isolatedBuffer.getWritePointer(
            juce::jmin(1, channels - 1), readPlan.bufferStart + activeOffset);
        processor.processWithValues(left, right, activeCount, 0.0f, tapeStopRamp_.data());

        state.regionStart = regionStart;
        state.regionEnd = regionEnd;
        state.direction = directionInt;
        state.lastSampleEnd = activeEnd;
        state.active = activeEnd < usableEnd;
        if (! state.active)
        {
            // The curve ended: drop the tape-stop read head so the clip
            // resumes normal playback (no effect) for the rest of the clip.
            processor.reset();
        }
    }

    static bool isAutomationRegionActive(const AutomationSnapshot::LaneSnapshot& lane,
                                         int64_t samplePosition) noexcept
    {
        return lane.enabled
            && lane.points.size() >= 2
            && samplePosition >= lane.points.front().timeSamples
            && samplePosition <= lane.points.back().timeSamples;
    }

    // In the Android live path, bypass empty snapshots before constructing
    // any per-clip IDs. Keep desktop lookups unchanged.
    static bool hasRenderLanes(const AutomationSnapshot* snapshot) noexcept
    {
       #if JUCE_ANDROID
        return snapshot != nullptr && !snapshot->lanes.empty();
       #else
        return snapshot != nullptr;
       #endif
    }

    static const AutomationSnapshot::LaneSnapshot* renderLane(
        const AutomationSnapshot* snapshot, const TrackID& trackId, const juce::String& paramId)
    {
       #if JUCE_ANDROID
        return snapshot->findLaneRT(trackId, paramId);
       #else
        return snapshot->findLane(trackId, paramId);
       #endif
    }

    static float getPitchValueInsideDrawnRegion(const AutomationSnapshot::LaneSnapshot& lane,
                                                int64_t samplePosition,
                                                float naturalPitch) noexcept
    {
        if (!isAutomationRegionActive(lane, samplePosition))
            return naturalPitch;

        return juce::jlimit(-36.0f, 36.0f, lane.getValueAtSample(samplePosition, naturalPitch));
    }

    static float getStretchValueInsideDrawnRegion(const AutomationSnapshot::LaneSnapshot& lane,
                                                  int64_t samplePosition,
                                                  float naturalStretch) noexcept
    {
        if (!isAutomationRegionActive(lane, samplePosition))
            return naturalStretch;

        return juce::jmax(0.01f, lane.getValueAtSample(samplePosition, naturalStretch));
    }

    static float getClipGainValueInsideDrawnRegion(const AutomationSnapshot::LaneSnapshot& lane,
                                                   int64_t samplePosition,
                                                   float naturalGain) noexcept
    {
        if (!isAutomationRegionActive(lane, samplePosition))
            return naturalGain;

        return juce::jlimit(0.0f, 4.0f, lane.getValueAtSample(samplePosition, naturalGain));
    }

    static float getClipPanValueInsideDrawnRegion(const AutomationSnapshot::LaneSnapshot& lane,
                                                  int64_t samplePosition,
                                                  float naturalPan) noexcept
    {
        if (!isAutomationRegionActive(lane, samplePosition))
            return naturalPan;

        return juce::jlimit(-1.0f, 1.0f, lane.getValueAtSample(samplePosition, naturalPan));
    }

    static int getClipFadeLengthInsideDrawnRegion(const AutomationSnapshot::LaneSnapshot& lane,
                                                  int64_t samplePosition,
                                                  int naturalFadeLength,
                                                  int clipTimelineLength) noexcept
    {
        if (!isAutomationRegionActive(lane, samplePosition))
            return naturalFadeLength;

        const float value = lane.getValueAtSample(samplePosition, (float) naturalFadeLength);
        return juce::jlimit(0, juce::jmax(0, clipTimelineLength), (int) std::lround(value));
    }

    void prepareTrackInputProcessors(double sampleRate, int blockSize) noexcept
    {
        if (tracks_ == nullptr)
            return;

        for (int i = 0; i < tracks_->getNumTracks(); ++i)
            if (auto* track = tracks_->getTrack(i))
                TrackInputProcessorCore::prepareTrack(*track, sampleRate, blockSize);

        if (auto* master = tracks_->getMasterTrack())
            TrackInputProcessorCore::prepareTrack(*master, sampleRate, blockSize);
    }

    const float* getConnectionGainRamp(const RouteID& edgeId, float targetGain, int numSamples)
    {
        auto it = connectionGainRamps_.find(edgeId);
        if (it == connectionGainRamps_.end())
        {
            // Only a route created after device preparation can arrive here.
            it = connectionGainRamps_.try_emplace(edgeId).first;
            it->second.prepare(sampleRate_, juce::jmax(blockSize_, 8192), blockSize_);
            it->second.reset(targetGain);
        }
        return it->second.generate(targetGain, numSamples);
    }

    juce::AudioBuffer<float>* findNodeBuffer(const juce::String& nodeId) noexcept
    {
        return routingBuffers_.findNodeBuffer(nodeId);
    }

    /** Per-clip audio resolution validated by AudioFileManager's change
     *  generation. Steady-state blocks do one map find + one atomic load —
     *  no ReadWriteLock (previously taken twice per clip per block).
     *  Re-resolution happens only on the first block after a cache mutation
     *  (load, normalize, share, unload, clear). The cache publisher retains
     *  replaced wrappers before removing their live-map ownership; the
     *  engine can drop its old reference without a bounded retire ring. */
    const ClipAudioCacheRef& resolveClipAudio(const ClipID& clipId)
    {
        auto& ref = clipAudioCacheMap_[clipId];   // map reserved in prepare(); first-use node insert only
        const std::uint64_t gen = audioFiles_ != nullptr ? audioFiles_->getChangeGeneration() : 0;
        if (ref.generation != gen)
        {
            ref.handle     = audioFiles_ != nullptr ? audioFiles_->getCachedAudioSnapshot(clipId) : nullptr;
            ref.buffer     = ref.handle ? &ref.handle->getBufferRef() : nullptr;
            ref.sourceRate = ref.handle ? ref.handle->sampleRate : 44100.0;
            ref.generation = gen;
        }
        return ref;
    }

    juce::AudioBuffer<float>* findSidechainBuffer(const juce::String& nodeId) noexcept
    {
        return routingBuffers_.findSidechainBuffer(nodeId);
    }

    bool isOfflineRoutingSnapshotSafe(const RoutingSnapshot* snap) const noexcept
    {
        if (snap == nullptr || snap->processingOrder.empty() || snap->nodes.empty())
            return false;

        for (const auto& nodeId : snap->processingOrder)
        {
            if (nodeId.isEmpty())
                continue;

            bool foundNode = false;
            for (const auto& node : snap->nodes)
            {
                if (node.id == nodeId)
                {
                    foundNode = true;
                    break;
                }
            }

            if (!foundNode)
                return false;
        }

        return true;
    }

    void syncNodeBuffers(const RoutingSnapshot& snapshot, int numSamples)
    {
        if (!routing_) return;

        routingBuffers_.syncFromSnapshot(snapshot, numSamples);
        SoundEngine::reserveRoutingMapAtLeast(pdcLines_, snapshot.edges.size() + 4);

        auto latencies = playlistGraphPin_ ? playlistGraphPin_->latencies : getChainLatenciesRT();
        rebuildPdcLines(snapshot, latencies.get(), numSamples);
    }

    // Only called from prepare(), whose caller owns the drained device/project
    // callback gate. Transport stop alone does not authorize erasing nodes.
    // Keep current clip IDs (including muted/inactive playlists) and reclaim
    // engine-owned resources of deleted clips on the control thread. The
    // AudioFileManager, undo snapshots and external readers retain their own
    // shared owners; never unload their data here.
    void pruneRetiredClipResourcesAfterDrain()
    {
        if (!clips_) return;
        const juce::ScopedLock lock(clips_->getLock());
        std::unordered_set<ClipID, JuceStringHash> live;
        live.reserve(static_cast<size_t>(clips_->getAllClips().size()));
        for (auto* clip : clips_->getAllClips())
            if (clip != nullptr) live.insert(clip->getID());
        const auto prune = [&live](auto& map)
        {
            for (auto it=map.begin(); it!=map.end();)
                if (live.find(it->first)==live.end()) it=map.erase(it);
                else ++it;
        };
        prune(clipRenderHistory_);
        prune(resampleReadStateMap_);
        prune(clipDspMap_);
        prune(clipPitchCoreMap_);
        prune(clipPitchSmootherMap_);
        prune(clipTapeStopProcessorMap_);
        prune(clipTapeStopParameterIdMap_);
        prune(clipTapeStopStateMap_);
        prune(clipPanRampMap_);
        prune(lastClipGain_);
        prune(clipAudioCacheMap_);
    }

    void resetClipTimePitch(ArrangementEditor::TimePitchDSPCore& dsp)
    {
        auto* profile=playlistGraphProfileForTests_;
        if(profile)++profile->timePitchResetRequests;
        if(!playlistResetReuseForTests_)
        {
            dsp.reset();
            return;
        }
        if(!dsp.resetIfRequiredForTests() && profile)
            ++profile->timePitchResetsSkipped;
    }

    void resetAllClipDSPState([[maybe_unused]] bool reuseCleanPitchResets = false)
    {
       #if JUCE_ANDROID
        for (auto& edge : clipEdges_) edge.valid = false;
        if (readAhead_) readAhead_->invalidate();
        if (clipWorker_) clipWorker_->clips.invalidate();
       #endif
        // Only the heavy, already-reset cores are eligible. All timeline,
        // smoother, automation, cursor and read-ahead resets still run.
        for (auto& [id, dsp] : clipDspMap_)
            if (dsp)
            {
               #if JUCE_ANDROID && APEX_DSP_OPTIMIZED
                if (reuseCleanPitchResets)
                    dsp->resetIfRequired();
                else
               #endif
                    resetClipTimePitch(*dsp);
            }

        for (auto& [id, core] : clipPitchCoreMap_)
            if (core)
            {
                auto* profile=playlistGraphProfileForTests_;
                const auto tick=profile?juce::Time::getHighResolutionTicks():0;
               #if JUCE_ANDROID && APEX_DSP_OPTIMIZED
                if (reuseCleanPitchResets)
                    core->resetIfRequired();
                else
               #endif
                    core->reset();
                if(profile)
                {
                    ++profile->independentResets;
                    profile->independentResetTicks+=juce::Time::getHighResolutionTicks()-tick;
                }
            }

        // C8: reset pitch smoothers to each clip's CURRENT pitch target
        // (AudioClip::getPitch is an audio-thread-safe atomic read), not
        // 0 st — pitched clips no longer swoop from zero semitones after
        // play/seek/loop-wrap. The clip list needs the clip lock; if the
        // message thread holds it this block, keep the legacy 0 st reset.
        bool pitchSmoothersReset = false;
        if (clips_ != nullptr)
        {
            juce::ScopedTryLock clipTryLock(clips_->getLock());
            if (clipTryLock.isLocked())
            {
                pitchSmoothersReset = true;
                for (auto& [id, smoother] : clipPitchSmootherMap_)
                {
                    if (!smoother) continue;
                    float targetSemitones = 0.0f;
                    if (auto* clip = clips_->getClip(id))
                        if (auto* ac = dynamic_cast<AudioClip*>(clip))
                            targetSemitones = ac->getPitch();
                    smoother->reset(targetSemitones);
                }
            }
        }
        if (!pitchSmoothersReset)
        {
            for (auto& [id, smoother] : clipPitchSmootherMap_)
                if (smoother)
                    smoother->reset(0.0f);
        }

        // ZIPPER FIX (Bug: transport-start snap):
        // Do NOT reset clipPanRampMap_, trackVolumeRampMap_, muteFadeMap_ or
        // any gain smoother here. Resetting them snapped smoothedValue to the
        // target instantly, so the first block after play/stop/seek jumped the
        // gain with zero ramp — audible zipper/click on every transport change.
        // Gain smoothers are continuous-state objects: they must carry their
        // smoothed value ACROSS transport discontinuities and glide to the new
        // target, exactly like REAPER/Cubase fader engines do. Only clip DSP
        // (pitch/stretch/tape) state is positional and needs a reset.

        for (auto& [id, core] : clipTapeStopProcessorMap_)
            if (core)
                core->reset();

        for (auto& [id, state] : clipTapeStopStateMap_)
            state = {};

        for (auto& entry : clipRenderHistory_)
            entry.second = {};
        // A transport discontinuity invalidates the resample cursor, not its
        // storage. Preserve prewarmed nodes across seeks/loop wraps; the
        // next render re-anchors from engineClipOffset because valid=false.
        // releaseResources() still destroys the device-lifetime map.
        for (auto& entry : resampleReadStateMap_)
            entry.second = {};
    }

    // Call once before graph dispatch for each contiguous live segment.
    // The existing callback still calls this once for the whole block.
    // Reuse one tempo/position read so automation and hosted plugins agree.
    PluginTransportSnapshot publishLiveSegmentTimeline(SamplePosition position,bool rolling)
    {
        const auto snapshot=buildPluginTransportSnapshot(position,rolling);
        const double ppqPerSample=snapshot.sampleRate>0.0
            ? (snapshot.bpm/60.0)/snapshot.sampleRate:0.0;
        apex::automation::AutomationSystem::getInstance().onAudioBlockStart(
            snapshot.ppqPosition,ppqPerSample,snapshot.isPlaying);
        if(pluginPlayheadInfo_!=nullptr)
            pluginPlayheadInfo_->updateSnapshot(snapshot);
        return snapshot;
    }

    PluginTransportSnapshot buildPluginTransportSnapshot(SamplePosition position, bool isPlaying) const
    {
        jassert(sampleRate_ > 0.0 && "buildPluginTransportSnapshot called before prepareToPlay");
        if (sampleRate_ <= 0.0)
        {
            PluginTransportSnapshot safe;
            safe.sampleRate    = 0.0;
            safe.timeInSeconds = 0.0;
            safe.ppqPosition   = 0.0;
            safe.isPlaying     = false;
            return safe;
        }

        PluginTransportSnapshot snap;
        snap.sampleRate    = sampleRate_;
        snap.timeInSamples = (int64_t)position;
        snap.timeInSeconds = (double)position / snap.sampleRate;

        if (transport_ != nullptr)
        {
            snap.bpm = juce::jlimit(20.0, 999.0, transport_->getTempo());
            snap.isPlaying = isPlaying;
            snap.isRecording = transport_->isRecording();
            snap.isLooping = transport_->isLooping();

            auto [loopStart, loopEnd] = transport_->getLoopRange();
            snap.loopStartSamples = (int64_t)loopStart;
            snap.loopEndSamples = (int64_t)loopEnd;
        }

        snap.ppqPosition = (snap.timeInSeconds / 60.0) * snap.bpm;
        snap.ppqLastBarStart = std::floor(snap.ppqPosition / (double)juce::jmax(1, snap.timeSigNumerator))
            * (double)juce::jmax(1, snap.timeSigNumerator);

        return snap;
    }

    float computeFadeGain(int posInClip, int clipLength,
                          int fadeInLen, int fadeOutLen,
                          int fadeInCurve = 0, int fadeOutCurve = 0) const noexcept
    {
        return SoundEngine::ApexClipGainFadeCore::fade(posInClip, clipLength, fadeInLen, fadeOutLen,
                                                      fadeInCurve, fadeOutCurve);
    }

    std::pair<const float*, const float*> generateClipPanGainRamps(const ClipID& clipId, float targetPan, int numSamples, bool bakedStereo)
    {
        // Buffers are pre-allocated to worstCaseBlock in prepare(). Never resize in audio callback.
        jassert((int)clipPanLeftRamp_.size() >= numSamples);

        // Use find + emplace instead of operator[] to avoid implicit insertion + heap allocation.
        auto it = clipPanRampMap_.find(clipId);
        if (it == clipPanRampMap_.end())
        {
            auto [ins, _] = clipPanRampMap_.emplace(clipId, ClipPanRampState{});
            it = ins;
        }
        auto& state = it->second;
        targetPan = juce::jlimit(-1.0f, 1.0f, targetPan);

        if (!state.initialised)
        {
            state.smoothedPan = targetPan;
            state.initialised = true;
        }

       #if JUCE_ANDROID
        if (state.smoothedPan == targetPan)
        {
            float left, right;
            SoundEngine::ApexClipGainFadeCore::panGains(targetPan, bakedStereo, left, right);
            std::fill_n(clipPanLeftRamp_.data(), numSamples, left);
            std::fill_n(clipPanRightRamp_.data(), numSamples, right);
            return {clipPanLeftRamp_.data(), clipPanRightRamp_.data()};
        }
       #endif
        const double tau = 0.005;
        const float coeff = (float)(1.0 - std::exp(-1.0 / juce::jmax(1.0, sampleRate_ * tau)));
        for (int s = 0; s < numSamples; ++s)
        {
            state.smoothedPan += (targetPan - state.smoothedPan) * coeff;
            SoundEngine::ApexClipGainFadeCore::panGains(state.smoothedPan, bakedStereo,
                clipPanLeftRamp_[(size_t)s], clipPanRightRamp_[(size_t)s]);
        }

        return { clipPanLeftRamp_.data(), clipPanRightRamp_.data() };
    }

    /** (Re)build PER-EDGE sidechain PDC delay lines from the ADOPTED routing snapshot
     *  and the published chain-latency map — never from the live RoutingGraph
     *  or the pluginChains_ map. Called from prepare() (message thread) and
     *  from syncNodeBuffers() on graph-change blocks (audio thread); race-free
     *  in both contexts. Delay lines are updated in place: a line's buffer is
     *  only reallocated when a larger capacity is required, so existing
     *  history is preserved (no mass clear = no click storm on change).
     *  Capacity uses the engine worst-case block so a small block at
     *  creation time can never under-size a line for later larger blocks
     *  (previously a latent out-of-bounds read via negative ring offset). */
    void rebuildPdcLines(const RoutingSnapshot& snapshot,
                         const ChainLatencyMap* latencies,
                         int numSamples)
    {
        const int safeBlock = juce::jmax(juce::jmax(blockSize_, 8192), numSamples);

        auto latencyOfNode = [&](const juce::String& nodeId) noexcept -> int
        {
            if (latencies == nullptr)
                return 0;
            const auto it = snapshot.nodeIndexById.find(nodeId);
            if (it == snapshot.nodeIndexById.end() || it->second >= snapshot.nodes.size())
                return 0;
            const auto latIt = latencies->find(snapshot.nodes[it->second].trackId);
            return latIt != latencies->end() ? juce::jmax(0, latIt->second) : 0;
        };

        for (const auto& edge : snapshot.edges)
        {
            if (edge.type != ConnectionType::Sidechain)
                continue;

            const int delay = SoundEngine::ApexPluginPdcContractCore::computeSidechainDelaySamples(
                latencyOfNode(edge.sourceNodeId), latencyOfNode(edge.destNodeId));

            auto lineIt = pdcLines_.find(edge.id);
            if (lineIt == pdcLines_.end())
                lineIt = pdcLines_.emplace(edge.id, SoundEngine::ApexPdcDelayLineCore{}).first;
            auto& line = lineIt->second;
            const int capacity = SoundEngine::ApexPluginPdcContractCore::computeDelayLineCapacity(delay, safeBlock);
            if (line.getCapacity() < capacity)
                line.prepare(capacity);
            line.setCrossfadeSamples((int) (0.005 * sampleRate_));   // C7: crossfaded delay changes
            line.setDelaySamples(delay);
        }
    }

    void logExportRouteIfNeeded(bool shouldLog, const RoutingSnapshot::EdgeSnapshot& edge) const
    {
#if APEX_AUDIO_DEBUG_LOGS
        if (! shouldLog)
            return;

        juce::Logger::writeToLog("[EXPORT ROUTE] src=" + edge.sourceNodeId
            + " dst=" + edge.destNodeId
            + " type=" + juce::String((int) edge.type)
            + " gain=" + juce::String(edge.gain)
            + " active=" + juce::String(edge.active ? 1 : 0)
            + " bypassed=" + juce::String(edge.bypassed ? 1 : 0));
#else
        (void) shouldLog;
        (void) edge;
#endif
    }

    bool isStemProgrammeEdgeAllowed(const RoutingSnapshot::EdgeSnapshot& edge) const noexcept
    {
        return offlineStemRenderMask_ == nullptr
            || offlineStemRenderMask_->programmeEdges.count(edge.id) > 0;
    }

    bool isStemSidechainEdgeAllowed(const RoutingSnapshot::EdgeSnapshot& edge) const noexcept
    {
        return offlineStemRenderMask_ == nullptr
            || offlineStemRenderMask_->sidechainEdges.count(edge.id) > 0;
    }

    bool shouldMonitorLiveInputForTrack(const Track& track) const noexcept
    {
        if (liveInputBuffer_ == nullptr || liveInputNumSamples_ <= 0 || transport_ == nullptr)
            return false;

        switch (track.getMonitoringState().getMode())
        {
            case InputMonitorMode::Off:
                return false;
            case InputMonitorMode::On:
                return true;
            case InputMonitorMode::Auto:
                return track.isArmed() && (!transport_->isPlaying() || transport_->isRecording());
        }

        return false;
    }

    bool hasLiveInputWindow(int count) const noexcept
    {
        return liveInputBuffer_!=nullptr && count>0 &&
            liveInputNumSamples_==count && liveInputOffset_>=0 &&
            liveInputOffset_<=liveInputBuffer_->getNumSamples() &&
            count<=liveInputBuffer_->getNumSamples()-liveInputOffset_;
    }

    bool usesLiveInputOnlyForTrimMeter(const Track& track, int numSamples) const noexcept
    {
        if (!track.isArmed() || !hasLiveInputWindow(numSamples)
            || transport_ == nullptr
            || shouldMonitorLiveInputForTrack(track))
            return false;

        // An armed track with monitoring disabled does not receive hardware
        // input in trackBuffer_. LiveInputMonitorEngine meters that input on a
        // scratch copy instead, so avoid overwriting its VU with the unrelated
        // playback buffer later in this callback.
        return RecordingInputValidityCore::isRouteAvailable(
            track.getInputFirstChannel(), track.isInputMono(), liveInputValidChannels_);
    }

    bool addLiveInputToTrackBuffer(Track& track, int numSamples) noexcept
    {
        // Per-slice monitor tracing hashes the track ID and updates several
        // atomics. The recording diagnostics use separate, always-on counters.
       #if APEX_AUDIO_DEBUG_LOGS || (!JUCE_ANDROID && !JUCE_WINDOWS)
        constexpr bool collectMonitorStats = true;
       #else
        constexpr bool collectMonitorStats = false;
       #endif
        const bool monitorTargetOn = shouldMonitorLiveInputForTrack(track);
        // Use find + emplace instead of operator[] to avoid implicit insertion.
        auto it = liveInputMonitorGainByTrack_.find(track.getID());
        if (it == liveInputMonitorGainByTrack_.end())
        {
            auto [ins, _] = liveInputMonitorGainByTrack_.emplace(track.getID(), 0.0f);
            it = ins;
        }
        float& smoothedGain = it->second;
        const float targetGain = monitorTargetOn ? 1.0f : 0.0f;

        if (monitorTargetOn && collectMonitorStats)
        {
            diagMonitorBlocks_.fetch_add(1, std::memory_order_relaxed);
            diagLastMonitorSmoothedGain_.store(smoothedGain, std::memory_order_relaxed);
            diagLastMonitorTrackHash_.store((int64_t) track.getID().hashCode64(), std::memory_order_relaxed);
        }

        const bool haveValidLiveInput = hasLiveInputWindow(numSamples)
            && RecordingInputValidityCore::isRouteAvailable(
                track.getInputFirstChannel(), track.isInputMono(), liveInputValidChannels_)
            && numSamples > 0;

        if (!haveValidLiveInput)
        {
            if (monitorTargetOn && collectMonitorStats)
            {
                if (liveInputBuffer_ == nullptr || liveInputValidChannels_ <= 0 || numSamples <= 0)
                    diagMonitorZeroInputRejects_.fetch_add(1, std::memory_order_relaxed);
                else if (!hasLiveInputWindow(numSamples))
                    diagMonitorShortRejects_.fetch_add(1, std::memory_order_relaxed);
            }
            smoothedGain = targetGain;
            return false;
        }

        // Per-track input selection is valid only when every required channel
        // is present in this callback, never merely allocated in the buffer.
        const int wantFirst = track.getInputFirstChannel();
        const bool mono     = track.isInputMono();
        const int srcL = wantFirst;
        const int srcR = mono ? wantFirst : wantFirst + 1;
        const float* inL = liveInputBuffer_->getReadPointer(srcL,liveInputOffset_);
        const float* inR = liveInputBuffer_->getReadPointer(srcR,liveInputOffset_);

        auto& tb = activeTrackBuffer();
        auto* dstL = tb.getWritePointer(0);
        auto* dstR = tb.getWritePointer(juce::jmin(1, tb.getNumChannels() - 1));

        if (std::abs(targetGain - 1.0f) < liveInputMonitorEpsilon_
            && std::abs(smoothedGain - 1.0f) < liveInputMonitorEpsilon_)
        {
            juce::FloatVectorOperations::add(dstL, inL, numSamples);
            juce::FloatVectorOperations::add(dstR, inR, numSamples);
            smoothedGain = 1.0f;
            if (monitorTargetOn && collectMonitorStats)
            {
                diagMonitorMixedBlocks_.fetch_add(1, std::memory_order_relaxed);
                diagLastMonitorSmoothedGain_.store(smoothedGain, std::memory_order_relaxed);
            }
            return true;
        }

        if (targetGain == 0.0f && smoothedGain < liveInputMonitorEpsilon_)
        {
            smoothedGain = 0.0f;
            return false;
        }

        for (int s = 0; s < numSamples; ++s)
        {
            smoothedGain += (targetGain - smoothedGain) * liveInputMonitorSmoothingCoeff_;
            const float g = smoothedGain;
            dstL[s] += inL[s] * g;
            dstR[s] += inR[s] * g;
        }

        if (targetGain == 0.0f && smoothedGain < liveInputMonitorEpsilon_)
            smoothedGain = 0.0f;

        if (monitorTargetOn && collectMonitorStats)
        {
            diagMonitorMixedBlocks_.fetch_add(1, std::memory_order_relaxed);
            diagLastMonitorSmoothedGain_.store(smoothedGain, std::memory_order_relaxed);
        }

        return monitorTargetOn;
    }

    void emitMonitorJumpDiagIfNeeded(const Track& track,
                                     bool liveInputWasAdded,
                                     int numSamples) noexcept
    {
        auto& tb = activeTrackBuffer();
        if (!liveInputWasAdded || numSamples <= 0 || tb.getNumChannels() <= 0)
            return;

        auto& state = monitorJumpDiagByTrack_[track.getID()];
        const float* in = tb.getReadPointer(0);
        const float curFirst = in[0];
        const float curLast = in[numSamples - 1];
        const float prevLastForLog = state.prevLast;

        double avgAbsSample = 0.0;
        for (int s = 0; s < numSamples; ++s)
            avgAbsSample += std::abs(in[s]);
        avgAbsSample /= (double) numSamples;

        float jump = 0.0f;
        if (state.hasPrevLast)
        {
            jump = std::abs(curFirst - state.prevLast);
            state.maxJumpThisSec = juce::jmax(state.maxJumpThisSec, jump);
            state.jumpSumThisSec += jump;
            ++state.blocksThisSec;
        }

        state.prevLast = curLast;
        state.hasPrevLast = true;

        const double nowMs = juce::Time::getMillisecondCounterHiRes();
        if (state.lastLogMs <= 0.0)
        {
            state.lastLogMs = nowMs;
            return;
        }

        if (nowMs - state.lastLogMs < 1000.0)
            return;

        const double avgJumpThisSec = state.blocksThisSec > 0
            ? (state.jumpSumThisSec / (double) state.blocksThisSec)
            : 0.0;

        juce::Logger::writeToLog("[APEX-DIAG-MONJUMP] trk=" + track.getID()
            + " prevLast=" + juce::String(prevLastForLog, 6)
            + " curFirst=" + juce::String(curFirst, 6)
            + " jump=" + juce::String(jump, 6)
            + " maxJumpThisSec=" + juce::String(state.maxJumpThisSec, 6)
            + " avgJumpThisSec=" + juce::String(avgJumpThisSec, 6)
            + " avgAbsSample=" + juce::String(avgAbsSample, 6));

        state.maxJumpThisSec = 0.0f;
        state.jumpSumThisSec = 0.0;
        state.blocksThisSec = 0;
        state.lastLogMs = nowMs;
    }

    void emitMonitorFxDiagIfNeeded(const Track& track,
                                   bool liveInputWasAdded,
                                   PluginChainCore* chain) noexcept
    {
        if (!liveInputWasAdded || chain == nullptr)
            return;

        const double nowMs = juce::Time::getMillisecondCounterHiRes();
        if (nowMs - diagLastMonitorFxLogMs_ < 1000.0)
            return;

        diagLastMonitorFxLogMs_ = nowMs;
        const auto snapshot = chain->getAndResetDiagSnapshot();
        const int fxPrepared = snapshot.totalPrepareCalls + snapshot.totalResetCalls
            - diagLastMonitorFxPrepareResetTotal_;
        diagLastMonitorFxPrepareResetTotal_ = snapshot.totalPrepareCalls + snapshot.totalResetCalls;

        juce::String msg = juce::String("[APEX-DIAG-MONFX] trk=") + track.getID()
            + " monAdded=" + juce::String(liveInputWasAdded ? 1 : 0)
            + " fxBlocks=" + juce::String(snapshot.processedBlocks)
            + " fxPrepared=" + juce::String(fxPrepared)
            + " inSamples=" + juce::String(snapshot.firstPluginSamples)
            + " bypass=" + juce::String(snapshot.firstPluginBypassed ? 1 : 0);

        if (snapshot.firstPluginName.isNotEmpty())
        {
            msg += " plugin=\"";
            msg += snapshot.firstPluginName;
            msg += "\"";
        }

        juce::Logger::writeToLog(msg);
    }

#if defined(APEX_ENABLE_EXPERIMENTAL_GRAPH_PDC_PREFLIGHT) && APEX_ENABLE_EXPERIMENTAL_GRAPH_PDC_PREFLIGHT
    // Test-only actual signal path. Caller must have adopted the matching
    // snapshot and retained one RCU Reader through the ENTIRE graph callback.
    // The two preallocated scratch channels are reused edge-by-edge, so one
    // path cannot accidentally overwrite a destination or another send.
    // A successful dispatch REPLACES legacy MasterPdcCore for this edge;
    // never stack both delays (otherwise dry routes are compensated twice).
    bool applyExperimentalProgrammeEdgePdc(
        const RoutingSnapshot::EdgeSnapshot& edge,const RoutingSnapshot* snap,
        const float*& srcL,const float*& srcR,int samples) noexcept
    {
        if(!graphPdcActiveRt_ || !snap || samples<=0 ||
           snap->edges.empty() ||
           (int)masterPdcScratchL_.size()<samples ||
           (int)masterPdcScratchR_.size()<samples)
            return false;
        const auto* ptr=&edge;
        if(ptr<snap->edges.data() ||
           ptr>=snap->edges.data()+snap->edges.size())
            return false;
        const auto index=static_cast<std::size_t>(ptr-snap->edges.data());
        std::memcpy(masterPdcScratchL_.data(),srcL,sizeof(float)*(size_t)samples);
        std::memcpy(masterPdcScratchR_.data(),srcR,sizeof(float)*(size_t)samples);
        float* channels[]={masterPdcScratchL_.data(),masterPdcScratchR_.data()};
        if(!graphPdcActiveRt_->dispatch.processEdge(
               snap->version,index,channels,2,samples))
            return false;
        srcL=channels[0];srcR=channels[1];
        return true;
    }
#endif
    // ── Snapshot-based routing processing (audio thread — zero locks) ────
    void processWithSnapshot(const RoutingSnapshot* snap,
                             const juce::AudioSourceChannelInfo& output,
                             int numSamples, bool isPlaying,
                             SamplePosition position, bool anySolo,
                             const FolderBusSnapshot* fbSnap,
                             const AutomationSnapshot* automationSnap)
    {
        // Evaluate each Solo source once per block; membership is immutable.
        auto& soloSystem = apex::automation::AutomationSystem::getInstance();
        auto& soloClock = soloSystem.getClock();
        const auto soloState = apex::automation::evaluateNativeSoloBlockRT(
            fbSnap, soloClock.captureInputPPQ(), soloClock.isTransportRollingRT(),
            soloSystem.getRegistry(), soloSystem.getLaneStore(), soloSystem.getModeState());
        // Flat routing has no folder membership: resolve native PPQ Solo once.
        const bool effectiveAnySolo = fbSnap == nullptr && offlineStemRenderMask_ == nullptr
            ? apex::automation::hasNativeFlatSoloRT(
                tracks_->getNumTracks(),
                [this] (int i) -> apex::automation::NativeFlatSoloSource
                {
                    const auto* t = tracks_->getTrack(i);
                    return t != nullptr
                        ? apex::automation::NativeFlatSoloSource {
                            t->getNativeSoloAutomationIDRT(),
                            t->isSoloed(), t->isAutomationMuted() }
                        : apex::automation::NativeFlatSoloSource {};
                }, soloState.ppq, soloState.rolling,
                soloSystem.getRegistry(), soloSystem.getLaneStore(), soloSystem.getModeState())
            : anySolo;

        // Refresh the per-block plugin-chain view from the published
        // snapshot (C3) — one atomic load per block, then lock-free finds.
        pluginChainsBlockSnap_ = playlistGraphPin_ ? playlistGraphPin_->chains : getPluginChainsSnapshotRT();
#if defined(APEX_ENABLE_EXPERIMENTAL_GRAPH_PDC_PREFLIGHT) && APEX_ENABLE_EXPERIMENTAL_GRAPH_PDC_PREFLIGHT
        // The Reader outlives ALL routed edge processing in this callback.
        // Its destructor only decreases an atomic counter (RCU retirement is
        // exclusively performed by the control thread).
        auto stagedGraphReader=graphPdcPreflight_.readRealtime();
        // If an oversized callback exceeds prepared edge scratch, fall
        // back for the WHOLE routing block. A late edge-level failure
        // could otherwise mix delayed direct paths with undelayed sends.
        const bool scratchReady=numSamples>0 &&
            static_cast<std::size_t>(numSamples)<=masterPdcScratchL_.size() &&
            static_cast<std::size_t>(numSamples)<=masterPdcScratchR_.size();
        const bool matches=scratchReady && stagedGraphReader &&
            stagedGraphReader->sampleRate==sampleRate_ &&
            stagedGraphReader->dispatch.channels()==2 &&
            DAW::PdcResearch::ProgrammeRoutePdcSnapshotHandoffResearchCore::
                sameProgrammeRoutingRealtime(*snap,stagedGraphReader->graph) &&
            stagedGraphReader->dispatch.coversAllActiveProgrammeEdges(*snap) &&
            graphPdcPreparedLatencyRevision_.load(std::memory_order_acquire)==
                graphPdcLatencyRevision_.load(std::memory_order_acquire) &&
            graphPdcPreparedTimelineEpoch_.load(std::memory_order_acquire)==
                graphPdcTimelineEpoch_.load(std::memory_order_acquire);
        if(matches)
            graphPdcMatchedBlocks_.fetch_add(1,std::memory_order_relaxed);
        else
            graphPdcRejectedBlocks_.fetch_add(1,std::memory_order_relaxed);
        bool routeRenderAllowed=matches &&
            graphPdcRenderEnabled_.load(std::memory_order_acquire);
        // C6 monitoring gate: armed and explicitly monitored tracks force the existing
        // per-track monitored master-PDC path for the WHOLE graph block.
        // Never mix two different programme compensation authorities.
        if(routeRenderAllowed && tracks_!=nullptr)
            for(const auto& meta:snap->nodes)
                if(meta.type==RoutingNodeType::Track && meta.active)
                    if(auto* source=tracks_->getTrack(meta.trackId))
                        if(source->isArmed() || shouldMonitorLiveInputForTrack(*source)) {
                            routeRenderAllowed=false;
                            graphPdcMonitoringFallbackBlocks_.fetch_add(
                                1,std::memory_order_relaxed);
                            break;
                        }
        if(routeRenderAllowed)
        {
            graphPdcRenderedBlocks_.fetch_add(1,std::memory_order_relaxed);
            // Legacy MasterPdcCore did not advance its delay histories while
            // V2 owned routing. Force a fresh legacy resync on EVERY return
            // from V2 (including a second record-arm toggle with unchanged
            // graph/version/latency); otherwise the frozen legacy bank could
            // replay samples from an earlier monitoring timeline.
            masterPdcDirty_.store(true,std::memory_order_relaxed);
            graphPdcLegacyHistoryInvalidationPending_=true;
        }
        else if(graphPdcLegacyHistoryInvalidationPending_)
        {
            // sync() preserves old raw delay bytes. Invalidate their
            // freshness without clearing buffers or allocating on the RT
            // callback. A subsequent legacy push will prime fresh samples.
            masterPdc_.invalidateStreamingHistoryForTimelineSwitch();
            graphPdcLegacyHistoryInvalidationPending_=false;
            masterPdcDirty_.store(true,std::memory_order_relaxed);
            // V2 histories are now dormant: reject their reuse until the
            // control plane publishes an entirely fresh bank for this epoch.
            graphPdcTimelineEpoch_.fetch_add(1,std::memory_order_acq_rel);
        }
        graphPdcActiveRt_=routeRenderAllowed?stagedGraphReader.get():nullptr;
        struct ScopedResetResearchGraphPdc final {
            AudioEngine* engine;
            ~ScopedResetResearchGraphPdc() {engine->graphPdcActiveRt_=nullptr;}
        } resetGraphPdcOnExit{this};
#endif

        // The adopted immutable snapshot is the only synchronization authority.
        // Reading live graphVersion here created a torn old-snapshot/new-version
        // race that could leave buffers/PDC prepared for the wrong generation.
        if (snap->version != lastRoutingSnapshotVersion_)
        {
            syncNodeBuffers(*snap, numSamples);
            lastRoutingSnapshotVersion_ = snap->version;
            masterPdcDirty_.store(true, std::memory_order_relaxed);
        }

        // Only ONE routing-PDC authority is allowed to prepare delays in
        // each callback. While the control-prepared V2 graph is rendering,
        // do not rebuild unused legacy delay rings on the audio thread.
        // Keep masterPdcDirty_ set: the first fallback block (record-arm,
        // routing mismatch, sample-rate change) then synchronizes the
        // legacy MasterPdcCore BEFORE processing any audible route.
#if defined(APEX_ENABLE_EXPERIMENTAL_GRAPH_PDC_PREFLIGHT) && APEX_ENABLE_EXPERIMENTAL_GRAPH_PDC_PREFLIGHT
        if (graphPdcActiveRt_ == nullptr)
#endif
        if (masterPdcDirty_.exchange(false, std::memory_order_acquire))
        {
            // PDC recompute consumes ONLY published state: the adopted routing
            // snapshot plus the atomically published chain-latency map. The
            // audio thread never iterates the live RoutingGraph or the
            // pluginChains_ map here (previously a data race), and
            // MasterPdcCore::sync updates delay lines in place (no mass
            // free/clear of delay history).
            auto latencies = playlistGraphPin_ ? playlistGraphPin_->latencies : getChainLatenciesRT();
            masterPdc_.syncRealtime(*snap, latencies.get(), numSamples);
#if defined(APEX_ENABLE_EXPERIMENTAL_GRAPH_PDC_PREFLIGHT) && APEX_ENABLE_EXPERIMENTAL_GRAPH_PDC_PREFLIGHT
            graphPdcLegacyResyncs_.fetch_add(1,std::memory_order_relaxed);
#endif
        }

        // Ensure per-node buffers are cleared by the routing buffer nucleus.
        routingBuffers_.clearSnapshotAudio(*snap, numSamples);

        // Process nodes in dependency order — independent track nodes
        // run in parallel across worker threads (REAPER Anticipative FX).
        const bool logRoutesThisBlock = offlineRouteDebugBlocksRemaining_ > 0;
        if (logRoutesThisBlock)
            --offlineRouteDebugBlocksRemaining_;

        // Sequential processing — parallel dispatch disabled for now
        // (parallel tracks race on shared node buffers).
        for (size_t slot = 0; slot < snap->processingOrder.size(); ++slot)
        {
            const auto& nodeId = snap->processingOrder[slot];
            const auto* nodeMeta = snap->processingNodeAt(slot);
            if (!nodeMeta || !nodeMeta->active) continue;

            switch (nodeMeta->type)
            {
                case RoutingNodeType::Track:
                    processTrackNode(nodeMeta, snap, numSamples, isPlaying, position, effectiveAnySolo, fbSnap, automationSnap, logRoutesThisBlock, soloState);
                    break;
                case RoutingNodeType::Bus:
                case RoutingNodeType::FolderBus:
                    processBusNode(nodeMeta, snap, numSamples, isPlaying, position, effectiveAnySolo, fbSnap, automationSnap, logRoutesThisBlock, soloState);
                    break;
                case RoutingNodeType::Master:
                    processMasterNode(nodeId, numSamples, output);
                    break;
                case RoutingNodeType::Hardware:
                    break;
            }
        }
    }

    // ── Legacy entry kept for non-snapshot code paths (internal only) ──────
    void processWithRouting(const juce::AudioSourceChannelInfo& output,
                            int numSamples, bool isPlaying,
                            SamplePosition position, bool anySolo,
                            const FolderBusSnapshot* fbSnap)
    {
        auto snap = routing_->getSnapshotPublisher().get();
        if (snap)
            processWithSnapshot(snap.get(), output, numSamples, isPlaying, position, anySolo, fbSnap, nullptr);
    }

    /** Process a Track node: render clips, apply plugins/vol/pan, route to outputs.
     *  Uses the internal trackBuffer_. For parallel processing (Anticipative FX),
     *  call processTrackNodeExt() with an external buffer. */
    void processTrackNode(const RoutingSnapshot::NodeSnapshot* nodeMeta,
                          const RoutingSnapshot* snap,
                          int numSamples,
                          bool isPlaying, SamplePosition position, bool anySolo,
                          const FolderBusSnapshot* fbSnap,
                          const AutomationSnapshot* automationSnap,
                          bool logRoutesThisBlock,
                           const apex::automation::NativeSoloBlockState& soloState)
    {
       #if JUCE_ANDROID
        // This entry is sequential. The parallel entry supplies its own scratch.
        auto& localPreFx = preFxBuffer_;
       #else
        thread_local juce::AudioBuffer<float> localPreFx;
       #endif
        processTrackNodeExt(nodeMeta, snap, numSamples, isPlaying, position,
                            anySolo, fbSnap, automationSnap, logRoutesThisBlock,
                            trackBuffer_, localPreFx, soloState);
    }

    /** Thread-local track buffer redirect for parallel processing.
     *  Each worker thread has its own instance — zero contention. */
    static juce::AudioBuffer<float>*& getThreadLocalTrackBuf() noexcept
    {
        static thread_local juce::AudioBuffer<float>* tlBuf = nullptr;
        return tlBuf;
    }

    /** Redirect trackBuffer_ to an external buffer for the current thread.
     *  Set to nullptr (default) to use the internal trackBuffer_. */
    void setParallelTrackBuffer(juce::AudioBuffer<float>* buf) noexcept
    {
        getThreadLocalTrackBuf() = buf;
    }

    /** Returns the active track buffer for the current thread. */
    juce::AudioBuffer<float>& activeTrackBuffer() noexcept
    {
        auto* tlBuf = getThreadLocalTrackBuf();
        return tlBuf ? *tlBuf : trackBuffer_;
    }

    /** External-buffer version of processTrackNode — used by ParallelTrackEngine
     *  so each worker thread writes to its own buffer (zero contention). */
    void processTrackNodeExt(const RoutingSnapshot::NodeSnapshot* nodeMeta,
                             const RoutingSnapshot* snap,
                             int numSamples,
                             bool isPlaying, SamplePosition position, bool anySolo,
                             const FolderBusSnapshot* fbSnap,
                             const AutomationSnapshot* automationSnap,
                             bool logRoutesThisBlock,
                             juce::AudioBuffer<float>& trackBuf,
                             juce::AudioBuffer<float>& preFxBuf,
                              const apex::automation::NativeSoloBlockState& soloState)
    {
        const auto& trackKey = nodeMeta->trackId;
        auto* track = tracks_->getTrack(trackKey);
        if (!track) return;

        const auto localBuffers = routingBuffers_.findBufferPair(nodeMeta->id);
        auto* nodeBufPtr = localBuffers.audio;
        if (nodeBufPtr == nullptr) return;

#if JUCE_ANDROID
        if (!inOfflineVocalRender_ && !offlineStemRenderMask_ && numSamples > 0 && numSamples <= trackBuf.getNumSamples())
            trackBuf.clear(0, numSamples);
        else
#endif
            trackBuf.clear();
        // An unprocessed audio track has no insert CPU to save. Instead,
        // replay its rendered clips here and leave routing, monitor, meters,
        // trim, polarity and fader in the original live signal path.
        const bool cachedClips = !inOfflineVocalRender_ && freezes_.replay(trackKey,
            [&](const TrackFreezeAudio& asset) { return freezeMatches(asset, *snap, automationSnap); },
            [&](const TrackFreezeAudio& asset) { return asset.copyTo(trackBuf, position, numSamples, isPlaying); },
            true);
#if defined(APEX_ENABLE_EXPERIMENTAL_GRAPH_PDC_PREFLIGHT) && APEX_ENABLE_EXPERIMENTAL_GRAPH_PDC_PREFLIGHT
        // Synthetic source follows the same plugin/fader/send route as clips.
        if(!cachedClips && graphPdcTrackInputForTests_!=nullptr)
            graphPdcTrackInputForTests_(graphPdcTrackInputContext_,
                                        trackKey,trackBuf,numSamples);
#endif
        bool liveInputWasAdded = false;
        bool playlistLegacyComplete=cachedClips;
       #if JUCE_ANDROID
        const bool plainPlayback = isPlaying && !inOfflineVocalRender_ && !offlineStemRenderMask_
            && &trackBuf == &trackBuffer_ && track->getRole() == TrackRole::Audio
            && !track->isArmed() && !shouldMonitorLiveInputForTrack(*track);
       #else
        constexpr bool plainPlayback = false;
       #endif
        if (!cachedClips && clips_ && isPlaying)
        {
            juce::ScopedTryLock cl(clips_->getLock());
            if (cl.isLocked())
            {
                playlistLegacyComplete=true;
               #if JUCE_ANDROID
                // Same order as getClipsOnTrack. Avoid copying a ref-counted
                // track ID per candidate and growing an array in the callback.
                for (auto* clip : clips_->getAllClips())
                {
                    if (!clip->belongsToTrack(trackKey)) continue;
               #else
                // thread_local: parallel track processing must not share one
                // scratch array across worker threads (data race → corrupted
                // clip lists → dropouts/crackles).
                static thread_local juce::Array<Clip*> clipsOnTrackScratch;
                clips_->getClipsOnTrack(trackKey, clipsOnTrackScratch);
                for (auto* clip : clipsOnTrackScratch)
                {
               #endif
                    if (clip->isMuted() || !clip->isPlaylistAudible()) continue;
                    {
                        auto* profile=playlistGraphProfileForTests_;
                        const auto start=profile ? juce::Time::getHighResolutionTicks() : 0;
                        renderClip(clip, position, numSamples, automationSnap, plainPlayback);
                        if(profile)
                        {
                            ++profile->clipRenders;
                            profile->clipTicks+=juce::Time::getHighResolutionTicks()-start;
                        }
                    }
                }
            }
            else
            {
                if (freezeCapture_ && freezeCapture_->dependsOn(trackKey)) freezeCapture_->valid.store(false);
                DBG("[AudioEngine] Skipped clip render for track " + trackKey
                    + ": clip manager locked by message thread");
            }
        }

        if (inOfflineVocalRender_ && freezeCapture_ && freezeCapture_->clipsOnly && freezeCapture_->target == trackKey)
        {
            if (!freezeMatches(*freezeCapture_, *snap, automationSnap)) freezeCapture_->valid.store(false);
            freezeCapture_->append(trackBuf, position, numSamples);
        }

        // Audit only the sequential live path, before live input, track
        // plug-ins, routing and faders. Never replace or write the audible buffer.
        if(playlistCallbackAudit_ && &trackBuf==&trackBuffer_ && isPlaying)
            playlistCallbackAudit_->compare(trackKey,position,numSamples,
                                             trackBuf,playlistLegacyComplete);

       #if JUCE_ANDROID
        // Isolated clip plane only. The sequential graph owns these slots.
       #if APEX_DSP_OPTIMIZED
        // A failed clip-list try-lock drops this track's whole block during
        // playback too. Only declick a confirmed miss and its first recovery.
        if (plainPlayback && clips_ && transport_)
       #else
        if (plainPlayback && clips_ && transport_ && transport_->isRecording())
       #endif
        {
            const auto ni = snap->nodeIndexById.find(nodeMeta->id);
            if (ni != snap->nodeIndexById.end())
            {
                const auto slot = static_cast<std::size_t>(ni->second);
                if (slot < clipEdges_.size()
                    && clipEdges_[slot].process(trackBuf, numSamples, playlistLegacyComplete,
                                                snap->version, processCounter_, position))
                    clipRecoveries_.fetch_add(1, std::memory_order_relaxed);
            }
        }
       #endif
        liveInputWasAdded = addLiveInputToTrackBuffer(*track, numSamples);
#if defined(APEX_ENABLE_EXPERIMENTAL_GRAPH_PDC_PREFLIGHT) && APEX_ENABLE_EXPERIMENTAL_GRAPH_PDC_PREFLIGHT
        // Local clips/live input exist BEFORE incoming routed tracks are
        // summed. Delay ONLY this local source branch when its destination
        // already receives a slower upstream programme path.
        if(graphPdcActiveRt_!=nullptr)
        {
            const auto ni=snap->nodeIndexById.find(nodeMeta->id);
            if(ni!=snap->nodeIndexById.end())
                (void)graphPdcActiveRt_->dispatch.processLocalInput(
                    snap->version,ni->second,trackBuf.getArrayOfWritePointers(),
                    2,numSamples);
        }
#endif

        {
            auto& incomingBuf = *nodeBufPtr;
            auto* srcL = incomingBuf.getReadPointer(0);
            auto* srcR = incomingBuf.getReadPointer(juce::jmin(1, incomingBuf.getNumChannels() - 1));
            auto* dstL = trackBuf.getWritePointer(0);
            auto* dstR = trackBuf.getWritePointer(juce::jmin(1, trackBuf.getNumChannels() - 1));
            SoundEngine::ApexMixFanoutCore::addStereo(srcL, srcR, dstL, dstR, numSamples);
        }

        {
            auto* tbL = trackBuf.getWritePointer(0);
            auto* tbR = trackBuf.getWritePointer(juce::jmin(1, trackBuf.getNumChannels() - 1));
            const bool publishTrackInputMeter = !usesLiveInputOnlyForTrimMeter(*track, numSamples);
            TrackInputProcessorCore::processTrack(*track, tbL, tbR, numSamples,
                                                  publishTrackInputMeter);
            if (!inOfflineVocalRender_ && !offlineStemRenderMask_)
                track->trackLens().publishInputs(tbL, tbR, numSamples, float(numSamples / sampleRate_),
                                                 localBuffers.sidechain);
        }

        // Capture pre-FX snapshot before the plugin chain runs (for PreFX tap)
        // Android's sequential path reuses the preallocated engine scratch.
        // Parallel processing supplies a separate buffer per worker.
       #if JUCE_ANDROID
        // The immutable outgoing span below is also used by the send pass.
        // Only a PreFX sidechain consumes these copies, independent of
        // callback length. Leave offline and stem exports unchanged.
        const auto outgoing = snap->outgoingEdges(nodeMeta->id);
        bool needsPreFx = inOfflineVocalRender_ || offlineStemRenderMask_;
        if (!needsPreFx)
            for (const auto& edge : outgoing)
                if (edge.type == ConnectionType::Sidechain && edge.tapPoint == TapPoint::PreFX
                    && edge.active && !edge.bypassed && edge.sourceNodeId == nodeMeta->id)
                {
                    needsPreFx = true;
                    break;
                }
        if (needsPreFx)
       #endif
        {
            if (preFxBuf.getNumSamples() < numSamples || preFxBuf.getNumChannels() < 2)
                preFxBuf.setSize(2, juce::jmax(numSamples, blockSize_), false, false, true);
            for (int ch = 0; ch < 2; ++ch)
                preFxBuf.copyFrom(ch, 0, trackBuf, ch, 0, numSamples);
        }

        // MIDI playback
        juce::MidiBuffer trackMidi;
        if (midiPlayback_ && (track->getRole() == TrackRole::MIDI || track->getRole() == TrackRole::Instrument))
        {
            PianoRollPlaybackCore::TransportInfo ti;
            ti.isPlaying          = isPlaying;
            ti.timelinePosSamples = (juce::int64) position;
            ti.numSamples         = numSamples;
            midiPlayback_->processBlock(trackKey, ti, trackMidi);
        }
        if (midiInput_ && (track->getRole() == TrackRole::MIDI || track->getRole() == TrackRole::Instrument))
            midiInput_->processBlock(trackKey, trackMidi, numSamples);
        if (virtualKeyboard_ && track->getRole() == TrackRole::MIDI)
            virtualKeyboard_->processBlock(trackKey, trackMidi, numSamples);

        // PatternClip MIDI playback — Step Sequencer patterns placed in arrangement
        if (stepSequencerModel_ && clips_ && isPlaying
            && (track->getRole() == TrackRole::MIDI || track->getRole() == TrackRole::Instrument))
        {
            const double tempo = transport_ ? transport_->getTempo() : 120.0;
            if (tempo > 0.0)
            {
                juce::ScopedTryLock cl(clips_->getLock());
                if (cl.isLocked())
                {
                    static thread_local juce::Array<Clip*> patternClipScratch;
                    clips_->getClipsOnTrack(trackKey, patternClipScratch);
                    for (auto* clip : patternClipScratch)
                    {
                        if (clip->isMuted() || !clip->isPlaylistAudible()) continue;
                        if (clip->getType() != ClipType::Pattern) continue;

                        auto* patternClip = static_cast<DAW::PatternClip*>(clip);

                        // Find the pattern in the StepSequencerModel
                        const auto& snap = stepSequencerModel_->getSnapshotRT();
                        if (!snap) continue;

                        // For now, use the first matching pattern (single-pattern mode)
                        // In multi-pattern mode, we'd match patternClip->getPatternId()
                        // against snap->patternId.
                        // The pattern snapshot is used directly by processBlock.
                        const auto clipStart = clip->getStartPosition();
                        const auto clipLen   = clip->getLength();
                        if (clipLen <= 0) continue;

                        // Compute offset within the pattern for the current play position
                        const auto relativePos = position - clipStart;
                        if (relativePos < 0 || relativePos >= clipLen) continue;

                        // Apply instance transpose. The immutable snapshot is only
                        // deep-copied when a transpose is actually set — the common
                        // case (transpose == 0) processes the published snapshot
                        // directly with zero allocation on the audio thread.
                        const int instanceTranspose = (int) patternClip->getTranspose();

                        juce::MidiBuffer patternMidi;
                        if (instanceTranspose == 0)
                        {
                            stepSequencerPlayback_.processBlock(
                                patternMidi, numSamples, (int64_t) position, tempo, *snap);
                        }
                        else
                        {
                            DAW::StepSequencerModel::Snapshot overriddenSnap = *snap;
                            for (auto& ls : overriddenSnap.lanes)
                                ls.midiNote = juce::jlimit(0, 127, ls.midiNote + instanceTranspose);

                            stepSequencerPlayback_.processBlock(
                                patternMidi, numSamples, (int64_t) position, tempo, overriddenSnap);
                        }

                        // Apply instance gain by scaling velocities
                        const float instGain = patternClip->getGain();
                        if (instGain < 0.999f || instGain > 1.001f)
                        {
                            for (const auto metadata : patternMidi)
                            {
                                auto msg = metadata.getMessage();
                                if (msg.isNoteOn() && msg.getVelocity() > 0)
                                {
                                    const uint8_t newVel = (uint8_t) juce::jlimit(
                                        0, 127, (int)(msg.getVelocity() * instGain));
                                    patternMidi.addEvent(
                                        juce::MidiMessage::noteOn(
                                            msg.getChannel(), msg.getNoteNumber(), newVel),
                                        metadata.samplePosition);
                                }
                            }
                        }

                        // Merge into track MIDI
                        trackMidi.addEvents(patternMidi, 0, numSamples, 0);
                    }
                }
            }
        }

        // Plugin chain — check for sidechain input using snapshot edges (no RoutingGraph access)
        if (pluginChainsBlockSnap_)
        {
            auto it = pluginChainsBlockSnap_->find(trackKey);
            if (it != pluginChainsBlockSnap_->end() && it->second)
            {
                auto& chain = *it->second;
                const bool hasMidiInput = (track->getRole() == TrackRole::MIDI || track->getRole() == TrackRole::Instrument) && !trackMidi.isEmpty();
                bool hasSidechainInput = false;
                for (const auto& e : snap->incomingSidechainEdges(nodeMeta->id))
                {
                    if (e.destNodeId == nodeMeta->id
                        && e.type == ConnectionType::Sidechain
                        && e.active && !e.bypassed
                        && isStemSidechainEdgeAllowed(e))
                    { hasSidechainInput = true; break; }
                }

#if APEX_AUDIO_DEBUG_LOGS
                emitMonitorJumpDiagIfNeeded(*track, liveInputWasAdded, numSamples);
#endif

                const bool canReplayVoice = isPlaying && !inOfflineVocalRender_ &&
                    track->getRole()==TrackRole::Audio && !track->isArmed() &&
                    !liveInputWasAdded && !shouldMonitorLiveInputForTrack(*track) &&
                    !hasSidechainInput && playlistLegacyComplete;
                std::uint64_t loopFrames=0;
                if(canReplayVoice && transport_ && transport_->isLooping()){
                    const auto range=transport_->getLoopRange();
                    if(range.second>range.first && position>=range.first && position<range.second)
                        loopFrames=std::uint64_t(range.second)-std::uint64_t(range.first);
                }
                const apex::VocalPlaybackScope voiceScope(canReplayVoice ? std::int64_t(position) : -1,loopFrames);
                auto* sc = hasSidechainInput ? localBuffers.sidechain : nullptr;
                processOrReplay(trackKey, *snap, automationSnap, trackBuf, numSamples, position, isPlaying, [&](TrackFreezeInsertPass pass)
                {
                    chain.processBlockWithAutomation(
                        trackBuf,
                        hasMidiInput ? &trackMidi : nullptr,
                        hasMidiInput ? nullptr : sc,
                        trackKey, automationSnap, (int64_t)position,
                        sampleRate_, transport_ ? transport_->getTempo() : 120.0,
                        numSamples, pass);
                });

#if APEX_AUDIO_DEBUG_LOGS
                emitMonitorFxDiagIfNeeded(*track, liveInputWasAdded, &chain);
#endif
            }
        }

        // Ø runs after hosted inserts and before both send taps and fader.
        track->applyPolarityTo(trackBuf, numSamples);

#if defined(APEX_ENABLE_EXPERIMENTAL_GRAPH_PDC_PREFLIGHT) && APEX_ENABLE_EXPERIMENTAL_GRAPH_PDC_PREFLIGHT
        if(graphPdcInsertForTests_!=nullptr)
            graphPdcInsertForTests_(graphPdcInsertContext_,trackKey,
                                    trackBuf,numSamples);
#endif
        // Volume and pan
        auto& volumeRamp = getOrCreateVolumeRamp(trackKey);
        float trackVolume = track->getVolume();
        float trackPan = track->getPan();
        if (hasRenderLanes(automationSnap))
        {
            if (auto* lane = renderLane(automationSnap, trackKey, AutomationLaneCore::trackVolumeParameterId))
                if (lane->enabled)
                    trackVolume = lane->getValueAtSample((int64_t)position, trackVolume);

            if (auto* lane = renderLane(automationSnap, trackKey, AutomationLaneCore::trackPanParameterId))
                if (lane->enabled)
                    trackPan = lane->getValueAtSample((int64_t)position, trackPan);
        }

        // APEX native Write/Touch/Latch/Trim lanes live in PPQ and are
        // evaluated at block rate; they take precedence over the legacy
        // sample-domain lane when present. No UI dispatch required.
        trackVolume = resolveNativeFaderGainRT(*track, trackVolume);
        trackPan = resolveNativePanRT(*track, trackPan);
        volumeRamp.setTargetVolume(trackVolume);
        volumeRamp.setTargetPan(trackPan);

#if APEX_AUDIO_DEBUG_LOGS
        {
            static int buzzRampBlocks = 0;
            if (buzzRampBlocks < 20)
            {
                ++buzzRampBlocks;
                juce::Logger::writeToLog(
                    juce::String("[BUZZ-HB-PERBLOCK] track=") + trackKey
                    + " block=" + juce::String(buzzRampBlocks)
                    + " targetVol=" + juce::String(trackVolume, 6)
                    + " targetPan=" + juce::String(trackPan, 6)
                    + " currentLeftGain=" + juce::String(volumeRamp.getCurrentLeftGain(), 6)
                    + " currentRightGain=" + juce::String(volumeRamp.getCurrentRightGain(), 6));
            }
        }
#endif

        // The mixer and TrackLens share the actual post-FX, post-fader
        // block. Pre-fader sends must see the original signal first.
        auto* tbL = trackBuf.getWritePointer(0);
        auto* tbR = trackBuf.getWritePointer(juce::jmin(1, trackBuf.getNumChannels() - 1));
        if (!inOfflineVocalRender_ && !offlineStemRenderMask_)
            track->publishFxOutput(tbL, tbR, numSamples, float(numSamples / sampleRate_));

        // Mute/solo
        bool audible;
        if (fbSnap)
        {
            bool effMuted = resolveNativeMutedRT(*track, fbSnap);
            audible = !effMuted;
            if (offlineStemRenderMask_ == nullptr)
            {
                auto& soloSys = apex::automation::AutomationSystem::getInstance();
                audible = audible && apex::automation::isNativeSoloAudibleRT(
                    trackKey, fbSnap, soloState,
                    soloSys.getRegistry(), soloSys.getLaneStore(), soloSys.getModeState());
            }
        }
        else
        {
            audible = !resolveNativeMutedRT(*track, nullptr);
            // Solo may narrow audibility but must NEVER unmute a muted track.
            if (offlineStemRenderMask_ == nullptr && anySolo)
            {
                auto& soloSys = apex::automation::AutomationSystem::getInstance();
                audible = audible && apex::automation::isNativeFlatSoloAudibleRT(
                    { track->getNativeSoloAutomationIDRT(),
                      track->isSoloed(), track->isAutomationMuted() },
                    anySolo, soloState.ppq, soloState.rolling,
                    soloSys.getRegistry(), soloSys.getLaneStore(),
                    soloSys.getModeState());
            }
        }

        auto& muteFade = getOrCreateMuteFade(trackKey);
        const float* muteRamp = muteFade.generate(!audible, numSamples);
        if (!audible && muteFade.isFullyMuted())
        {
            volumeRamp.applyToStereoBuffer(tbL, tbR, numSamples);
            publishStripOutput(*track, trackBuf, numSamples, {}, nullptr, true);
            return;
        }

       #if ! JUCE_ANDROID
        const auto outgoing = snap->outgoingEdges(nodeMeta->id);
       #endif
        // ── Pre-fader sends (indexed snapshot edges) ───────────────────────
        for (const auto& edge : outgoing)
        {
            if (edge.sourceNodeId != nodeMeta->id) continue;
            logExportRouteIfNeeded(logRoutesThisBlock, edge);
            if (!edge.active || edge.bypassed) continue;
            if (edge.type != ConnectionType::PreSend) continue;
            if (!isStemProgrammeEdgeAllowed(edge)) continue;

            auto* destBufPtr = routingBuffers_.findDestinationBuffers(edge).audio;
            if (destBufPtr == nullptr) continue;

            const float* sendGain = getConnectionGainRamp(edge.id, edge.gain, numSamples);
            auto& destBuf = *destBufPtr;
            const float* srcL = trackBuf.getReadPointer(0);
            const float* srcR = trackBuf.getReadPointer(juce::jmin(1, trackBuf.getNumChannels() - 1));
#if defined(APEX_ENABLE_EXPERIMENTAL_GRAPH_PDC_PREFLIGHT) && APEX_ENABLE_EXPERIMENTAL_GRAPH_PDC_PREFLIGHT
            (void)applyExperimentalProgrammeEdgePdc(edge,snap,srcL,srcR,numSamples);
#endif
            auto* dstL = destBuf.getWritePointer(0);
            auto* dstR = destBuf.getWritePointer(juce::jmin(1, destBuf.getNumChannels() - 1));
            SoundEngine::ApexMixFanoutCore::addStereoWithGainAndMute(srcL, srcR, sendGain, muteRamp, dstL, dstR, numSamples);
        }

        // ── Apply gain to trackBuffer for post-fader routing ─────────────
        const auto postFaderPeaks = volumeRamp.applyAndMeasure(tbL, tbR, numSamples);
       #if APEX_DSP_OPTIMIZED
        if (!muteFade.isUnityBlock(numSamples))
       #endif
            SoundEngine::ApexMixFanoutCore::applyStereoMuteRamp(tbL, tbR, muteRamp, numSamples);
        publishStripOutput(*track, trackBuf, numSamples, postFaderPeaks, muteRamp);

        // Record mode taps the already-processed channel output. This is a
        // read-only copy point: no second plugin pass and no audible summing.
        if (postFaderRecordCaptureEnabled_ && liveInputWasAdded && track->isArmed()
            && postFaderRecordTap_ != nullptr)
            postFaderRecordTap_(postFaderRecordContext_, trackKey, trackBuf,
                                numSamples, true);

        // ── Route to outputs (Direct + Post-fader sends) ────────────────
        for (const auto& edge : outgoing)
        {
            if (edge.sourceNodeId != nodeMeta->id) continue;
            logExportRouteIfNeeded(logRoutesThisBlock, edge);
            if (!edge.active || edge.bypassed) continue;
            // PreSend was already mixed once before the fader. Never
            // duplicate it in the post-fader fanout.
            if (edge.type == ConnectionType::PreSend
                || edge.type == ConnectionType::Sidechain)
                continue;
            if (!isStemProgrammeEdgeAllowed(edge)) continue;

            auto* destBufPtr = routingBuffers_.findDestinationBuffers(edge).audio;
            if (destBufPtr == nullptr) continue;

            const float* routeGain = getConnectionGainRamp(edge.id, edge.gain, numSamples);
            auto& destBuf = *destBufPtr;
            const float* routeSrcL = tbL;
            const float* routeSrcR = tbR;
#if defined(APEX_ENABLE_EXPERIMENTAL_GRAPH_PDC_PREFLIGHT) && APEX_ENABLE_EXPERIMENTAL_GRAPH_PDC_PREFLIGHT
            const bool researchCompensated=
                applyExperimentalProgrammeEdgePdc(edge,snap,routeSrcL,routeSrcR,numSamples);
#else
            const bool researchCompensated=false;
#endif
            if (edge.destNodeId == "master" && !researchCompensated)
            {
                if ((int)masterPdcScratchL_.size() < numSamples ||
                    (int)masterPdcScratchR_.size() < numSamples)
                {
                    // Never replay stale delay history after an oversized block.
                    masterPdc_.invalidateStreamingHistoryForTimelineSwitch();
                }
               #if JUCE_ANDROID
                // processEdge is a no-op for a zero-delay programme edge.
                // Live overrides still need its ring history and crossfades.
                else if (liveInputWasAdded || masterPdc_.getEdgeDelay(edge.id) > 0)
               #else
                else
               #endif
                {
                    std::memcpy(masterPdcScratchL_.data(), tbL, sizeof(float) * (size_t)numSamples);
                    std::memcpy(masterPdcScratchR_.data(), tbR, sizeof(float) * (size_t)numSamples);

                    // C6: monitoring-PDC mode for all live-monitored
                    // tracks — Bypass skips compensation (performer latency),
                    // Reduced caps it, Full keeps previous behaviour.
                    int pdcDelayOverride = -1;
                    if (liveInputWasAdded)
                    {
                        using MonMode = DAW::LiveMonitoringBypassCore::Mode;
                        const auto monMode = (MonMode) monitoringPdcMode_.load(std::memory_order_acquire);
                        if (monMode == MonMode::Bypass)
                            pdcDelayOverride = 0;
                        else if (monMode == MonMode::Reduced)
                            pdcDelayOverride = juce::jmin(masterPdc_.getEdgeDelay(edge.id), monitoringPdcReducedCap_);
                    }

                    masterPdc_.processEdge(edge.id, masterPdcScratchL_.data(), masterPdcScratchR_.data(), numSamples, pdcDelayOverride);
                    routeSrcL = masterPdcScratchL_.data();
                    routeSrcR = masterPdcScratchR_.data();
                }
            }
            auto* dstL = destBuf.getWritePointer(0);
            auto* dstR = destBuf.getWritePointer(juce::jmin(1, destBuf.getNumChannels() - 1));
            SoundEngine::ApexMixFanoutCore::addStereoWithGain(routeSrcL, routeSrcR, routeGain, dstL, dstR, numSamples);
        }

        // ── Sidechain sends ──────────────────────────────────────────────
        for (const auto& edge : outgoing)
        {
            if (edge.sourceNodeId != nodeMeta->id) continue;
            logExportRouteIfNeeded(logRoutesThisBlock, edge);
            if (!edge.active || edge.bypassed) continue;
            if (edge.type != ConnectionType::Sidechain) continue;
            if (!isStemSidechainEdgeAllowed(edge)) continue;

            auto* scBufPtr = routingBuffers_.findDestinationBuffers(edge).sidechain;
            if (scBufPtr == nullptr) continue;

            const float* scGain = getConnectionGainRamp(edge.id, edge.gain, numSamples);
            auto& scBuf = *scBufPtr;
            auto* scL   = scBuf.getWritePointer(0);
            auto* scR   = scBuf.getWritePointer(juce::jmin(1, scBuf.getNumChannels() - 1));

            const float* tapL = nullptr;
            const float* tapR = nullptr;
            if (edge.tapPoint == TapPoint::PostMixer)
            {
                tapL = tbL;
                tapR = tbR;
            }
            else if (edge.tapPoint == TapPoint::PreFX)
            {
                tapL = preFxBuf.getReadPointer(0);
                tapR = preFxBuf.getReadPointer(juce::jmin(1, preFxBuf.getNumChannels() - 1));
            }
            else // PostFX
            {
                tapL = trackBuf.getReadPointer(0);
                tapR = trackBuf.getReadPointer(juce::jmin(1, trackBuf.getNumChannels() - 1));
            }

            auto pdcIt = pdcLines_.find(edge.id);
            if (pdcIt != pdcLines_.end() && pdcIt->second.getDelaySamples() > 0)
            {
                auto& line = pdcIt->second;
                line.push(tapL, tapR, numSamples);
                jassert((int)pdcScratchL_.size() >= numSamples);
                jassert((int)pdcScratchR_.size() >= numSamples);
                line.read(pdcScratchL_.data(), pdcScratchR_.data(), numSamples);
                SoundEngine::ApexMixFanoutCore::addStereoWithGain(pdcScratchL_.data(), pdcScratchR_.data(), scGain, scL, scR, numSamples);
            }
            else
            {
                SoundEngine::ApexMixFanoutCore::addStereoWithGain(tapL, tapR, scGain, scL, scR, numSamples);
            }
        }
    }

    /** Process a Bus node: incoming signals already summed, apply bus FX/fader, route out. */
    void processBusNode(const RoutingSnapshot::NodeSnapshot* nodeMeta,
                        const RoutingSnapshot* snap,
                        int numSamples, bool isPlaying, SamplePosition position, bool anySolo,
                        const FolderBusSnapshot* fbSnap,
                        const AutomationSnapshot* automationSnap,
                        bool logRoutesThisBlock,
                         const apex::automation::NativeSoloBlockState& soloState)
    {
        const auto localBuffers = routingBuffers_.findBufferPair(nodeMeta->id);
        auto* nodeBufPtr = localBuffers.audio;
        if (nodeBufPtr == nullptr) return;
        auto& nodeBuf = *nodeBufPtr;

        // Look up associated track for bus controls (volume, mute, solo-safe, plugins)
        Track* busTrack = nullptr;
        if (nodeMeta->trackId.isNotEmpty())
            busTrack = tracks_->getTrack(nodeMeta->trackId);

        // Bus input trim + per-bus input meter — mirrors the Track-node tap in
        // processTrackNodeExt (TrackInputProcessorCore::processTrack). Trim is
        // applied pre-FX and the InputMeterCore is fed post-trim/pre-FX, so the
        // trim panel on a folder bus behaves exactly like on a regular track.
        // RT-safe: no allocation, no locks (same cores already run per Track node).
        if (busTrack != nullptr)
        {
            auto* btL = nodeBuf.getWritePointer(0);
            auto* btR = nodeBuf.getWritePointer(juce::jmin(1, nodeBuf.getNumChannels() - 1));
            TrackInputProcessorCore::processTrack(*busTrack, btL, btR, numSamples);
            if (!inOfflineVocalRender_ && !offlineStemRenderMask_)
                busTrack->trackLens().publishInputs(btL, btR, numSamples, float(numSamples / sampleRate_),
                                                    localBuffers.sidechain);
        }

        // Bus plugin chain — apply automation smoothing before processing
        if (busTrack)
        {
            // Buses without inserts may not have an entry in the immutable
            // chain map. Keep their summed audio eligible for whole freeze.
            PluginChainCore* chain = nullptr;
            if (pluginChainsBlockSnap_)
                if (auto it = pluginChainsBlockSnap_->find(busTrack->getID()); it != pluginChainsBlockSnap_->end())
                    chain = it->second.get();
            processOrReplay(nodeMeta->trackId, *snap, automationSnap, nodeBuf, numSamples, position, isPlaying, [&](TrackFreezeInsertPass pass)
            {
                if (!chain) return;
                // Same sidechain contract as the track path: an active
                // sidechain edge into this node must feed the chain's
                // auxiliary bus instead of a plain processBlock. Bus
                // destinations (e.g. a bus compressor ducked by a vocal bus)
                // previously fell through to processBlock and never saw the
                // sidechain signal.
                bool hasSidechainInput = false;
                for (const auto& e : snap->incomingSidechainEdges(nodeMeta->id))
                {
                    if (e.destNodeId == nodeMeta->id
                        && e.type == ConnectionType::Sidechain
                        && e.active && !e.bypassed
                        && isStemSidechainEdgeAllowed(e))
                    { hasSidechainInput = true; break; }
                }

                auto* sc = hasSidechainInput ? localBuffers.sidechain : nullptr;
                chain->processBlockWithAutomation(
                    nodeBuf, nullptr, sc, busTrack->getID(), automationSnap,
                    (int64_t)position, sampleRate_,
                    transport_ ? transport_->getTempo() : 120.0, numSamples, pass);
            });
        }

#if defined(APEX_ENABLE_EXPERIMENTAL_GRAPH_PDC_PREFLIGHT) && APEX_ENABLE_EXPERIMENTAL_GRAPH_PDC_PREFLIGHT
        if(graphPdcInsertForTests_!=nullptr)
            graphPdcInsertForTests_(graphPdcInsertContext_,nodeMeta->trackId,
                                    nodeBuf,numSamples);
#endif
        // Independent bus Ø polarity, applied after bus insert processing.
        if (busTrack != nullptr)
            busTrack->applyPolarityTo(nodeBuf, numSamples);

        if (busTrack && !inOfflineVocalRender_ && !offlineStemRenderMask_)
            busTrack->publishFxOutput(nodeBuf.getReadPointer(0),
                nodeBuf.getReadPointer(juce::jmin(1, nodeBuf.getNumChannels() - 1)),
                numSamples, float(numSamples / sampleRate_));

        // Bus mute — snapshot-aware
        float busGain = busTrack ? busTrack->getVolume() : 1.0f;
        if (busTrack && hasRenderLanes(automationSnap))
            if (auto* lane = renderLane(automationSnap, busTrack->getID(), AutomationLaneCore::trackVolumeParameterId))
                if (lane->enabled)
                    busGain = lane->getValueAtSample((int64_t)position, busGain);

        if (busTrack != nullptr)
            busGain = resolveNativeFaderGainRT(*busTrack, busGain);

        bool busMuted = busTrack != nullptr
            && resolveNativeMutedRT(*busTrack, fbSnap);
        if (busTrack != nullptr && fbSnap != nullptr && offlineStemRenderMask_ == nullptr)
        {
            auto& soloSys = apex::automation::AutomationSystem::getInstance();
            busMuted = busMuted || !apex::automation::isNativeSoloAudibleRT(
                busTrack->getID(), fbSnap, soloState,
                soloSys.getRegistry(), soloSys.getLaneStore(), soloSys.getModeState());
        }

        MuteFadeCore* busMuteFade = nullptr;
        const float* busMuteRamp = nullptr;
        if (busTrack)
        {
            busMuteFade = &getOrCreateMuteFade(busTrack->getID());
            busMuteRamp = busMuteFade->generate(busMuted, numSamples);
        }

        if (busMuted && busMuteFade != nullptr && busMuteFade->isFullyMuted())
        {
            publishStripOutput(*busTrack, nodeBuf, numSamples, {}, nullptr, true);
            return;
        }

        // Apply bus gain and mute fade
        auto* bufL = nodeBuf.getWritePointer(0);
        auto* bufR = nodeBuf.getWritePointer(juce::jmin(1, nodeBuf.getNumChannels() - 1));
        if (busTrack)
        {
            auto& busRamp = getOrCreateVolumeRamp(busTrack->getID());
            busRamp.setTargetVolume(busGain);
            busRamp.setTargetPan(resolveNativePanRT(*busTrack, busTrack->getPan()));
            const auto peaks = busRamp.applyAndMeasure(bufL, bufR, numSamples);
            if (busMuteRamp != nullptr
               #if APEX_DSP_OPTIMIZED
                && !busMuteFade->isUnityBlock(numSamples)
               #endif
                )
                SoundEngine::ApexMixFanoutCore::applyStereoMuteRamp(bufL, bufR, busMuteRamp, numSamples);
            publishStripOutput(*busTrack, nodeBuf, numSamples, peaks, busMuteRamp);
        }

        const auto outgoing = snap->outgoingEdges(nodeMeta->id);
        // Route bus output to connected destinations (typically master)
        for (const auto& edge : outgoing)
        {
            if (edge.sourceNodeId != nodeMeta->id) continue;
            logExportRouteIfNeeded(logRoutesThisBlock, edge);
            if (!edge.active || edge.bypassed) continue;
            if (edge.type == ConnectionType::Sidechain) continue;
            if (!isStemProgrammeEdgeAllowed(edge)) continue;

            auto* destBufPtr = routingBuffers_.findDestinationBuffers(edge).audio;
            if (destBufPtr == nullptr) continue;

            const float* routeGain = getConnectionGainRamp(edge.id, edge.gain, numSamples);
            auto& destBuf = *destBufPtr;
            const float* routeSrcL = bufL;
            const float* routeSrcR = bufR;
#if defined(APEX_ENABLE_EXPERIMENTAL_GRAPH_PDC_PREFLIGHT) && APEX_ENABLE_EXPERIMENTAL_GRAPH_PDC_PREFLIGHT
            const bool researchCompensated=
                applyExperimentalProgrammeEdgePdc(edge,snap,routeSrcL,routeSrcR,numSamples);
#else
            const bool researchCompensated=false;
#endif
            if (edge.destNodeId == "master" && !researchCompensated &&
                (int)masterPdcScratchL_.size() >= numSamples &&
                (int)masterPdcScratchR_.size() >= numSamples)
            {
               #if APEX_DSP_OPTIMIZED
                // Bus routes never override monitoring delay. At zero delay
                // processEdge returns before touching the ring or scratch.
                if (masterPdc_.getEdgeDelay(edge.id) > 0)
               #endif
                {
                    std::memcpy(masterPdcScratchL_.data(), bufL, sizeof(float) * (size_t)numSamples);
                    std::memcpy(masterPdcScratchR_.data(), bufR, sizeof(float) * (size_t)numSamples);
                    masterPdc_.processEdge(edge.id, masterPdcScratchL_.data(), masterPdcScratchR_.data(), numSamples);
                    routeSrcL = masterPdcScratchL_.data();
                    routeSrcR = masterPdcScratchR_.data();
                }
            }
            else if(edge.destNodeId == "master" && !researchCompensated)
            {
                // An unexpected oversized callback cannot allocate on RT.
                // Pass the original audio (no compensation this block) and
                // invalidate dormant legacy taps so no stale delay samples
                // replay when a normal-sized callback resumes.
                masterPdc_.invalidateStreamingHistoryForTimelineSwitch();
            }
            auto* dstL = destBuf.getWritePointer(0);
            auto* dstR = destBuf.getWritePointer(juce::jmin(1, destBuf.getNumChannels() - 1));
            SoundEngine::ApexMixFanoutCore::addStereoWithGain(routeSrcL, routeSrcR, routeGain, dstL, dstR, numSamples);
        }

        // ── Sidechain sends ──────────────────────────────────────────────
        // Bus nodes can be sidechain SOURCES (e.g. a "Vocal Bus" ducking the
        // compressor on a reverb track). The track-node path fills the
        // destination's sidechain buffer; without the same block here, a
        // sidechain sourced from a BUS stayed SILENT — the destination
        // received an active route and an enabled auxiliary bus, yet its
        // detector saw only silence: the "EXT does not recognise the
        // sidechain" defect for bus sources. Tap point: a bus node has no
        // separate pre-FX capture in this path, so the post-fader bus signal
        // (bufL/bufR) feeds every tap point — the detector still receives the
        // bus's programme material.
        for (const auto& edge : outgoing)
        {
            if (edge.sourceNodeId != nodeMeta->id) continue;
            logExportRouteIfNeeded(logRoutesThisBlock, edge);
            if (!edge.active || edge.bypassed) continue;
            if (edge.type != ConnectionType::Sidechain) continue;
            if (!isStemSidechainEdgeAllowed(edge)) continue;

            auto* scBufPtr = routingBuffers_.findDestinationBuffers(edge).sidechain;
            if (scBufPtr == nullptr) continue;

            const float* scGain = getConnectionGainRamp(edge.id, edge.gain, numSamples);
            auto& scBuf = *scBufPtr;
            auto* scL   = scBuf.getWritePointer(0);
            auto* scR   = scBuf.getWritePointer(juce::jmin(1, scBuf.getNumChannels() - 1));

            auto pdcIt = pdcLines_.find(edge.id);
            if (pdcIt != pdcLines_.end() && pdcIt->second.getDelaySamples() > 0)
            {
                auto& line = pdcIt->second;
                line.push(bufL, bufR, numSamples);
                jassert((int)pdcScratchL_.size() >= numSamples);
                jassert((int)pdcScratchR_.size() >= numSamples);
                line.read(pdcScratchL_.data(), pdcScratchR_.data(), numSamples);
                SoundEngine::ApexMixFanoutCore::addStereoWithGain(pdcScratchL_.data(), pdcScratchR_.data(), scGain, scL, scR, numSamples);
            }
            else
            {
                SoundEngine::ApexMixFanoutCore::addStereoWithGain(bufL, bufR, scGain, scL, scR, numSamples);
            }
        }
    }

    /** Process the Master node: copy summed mix to hardware output.
     *  All master processing (inserts → FX chain → fader → meter → render)
     *  is handled by MasterBusEngine in ApplicationCore::getNextAudioBlock(). */
    void processMasterNode(const juce::String& nodeId, int numSamples,
                           const juce::AudioSourceChannelInfo& output)
    {
        auto* masterBufPtr = findNodeBuffer(nodeId);
        if (masterBufPtr == nullptr) return;
        auto& masterBuf = *masterBufPtr;
        masterWasProcessed_ = true;

        const int safeSamples = juce::jmin(numSamples, masterBuf.getNumSamples());
        const int outChannels = output.buffer->getNumChannels();
        if (outChannels < 1) return;

        // Copy raw summed mix to hardware output — no plugin chain, no fader.
        // MasterBusEngine applies master inserts, FX chain, gain, mute,
        // metering, and render tap on this buffer next.
        auto* outL = output.buffer->getWritePointer(0, output.startSample);
        auto* outR = output.buffer->getWritePointer(
            juce::jmin(1, outChannels - 1), output.startSample);
        auto* srcL = masterBuf.getReadPointer(0);
        auto* srcR = masterBuf.getReadPointer(juce::jmin(1, masterBuf.getNumChannels() - 1));

        SoundEngine::ApexMixFanoutCore::copyStereo(srcL, srcR, outL, outR, safeSamples);

        SoundEngine::ApexMixFanoutCore::clearStereo(outL + safeSamples, outR + safeSamples, numSamples - safeSamples);
    }

    // ── Flat fallback (no routing graph) ─────────────────────────────────
    void processFlat(const juce::AudioSourceChannelInfo& output,
                     int numSamples, bool isPlaying,
                     SamplePosition position, bool anySolo)
    {
        for (int i = 0; i < tracks_->getNumTracks(); ++i)
        {
            auto* track = tracks_->getTrack(i);
            if (!track) continue;

            bool audible = !resolveNativeMutedRT(*track, nullptr);
            if (anySolo) audible = audible && track->isSoloed();

#if JUCE_ANDROID
            if (!inOfflineVocalRender_ && !offlineStemRenderMask_ && numSamples > 0 && numSamples <= trackBuffer_.getNumSamples())
                trackBuffer_.clear(0, numSamples);
            else
#endif
                trackBuffer_.clear();

            if (clips_)
            {
                juce::ScopedTryLock cl(clips_->getLock());
                if (cl.isLocked())
                {
                    static thread_local juce::Array<Clip*> clipsOnTrackScratch;
                    clips_->getClipsOnTrack(track->getID(), clipsOnTrackScratch);
                    for (auto* clip : clipsOnTrackScratch)
                    {
                        if (clip->isMuted() || !clip->isPlaylistAudible()) continue;
                        if (isPlaying) renderClip(clip, position, numSamples);
                    }
                }
            }

            if (!inOfflineVocalRender_ && !offlineStemRenderMask_)
                track->trackLens().publishInputs(trackBuffer_.getReadPointer(0),
                    trackBuffer_.getReadPointer(1), numSamples, float(numSamples / sampleRate_));
            if (auto chainsSnap = getPluginChainsSnapshotRT())
            {
                auto it = chainsSnap->find(track->getID());
                if (it != chainsSnap->end() && it->second)
                    it->second->processBlock(trackBuffer_, numSamples);
            }

            if (!inOfflineVocalRender_ && !offlineStemRenderMask_)
                track->publishFxOutput(trackBuffer_.getReadPointer(0), trackBuffer_.getReadPointer(1),
                                       numSamples, float(numSamples / sampleRate_));
            // Preserve the same Ø contract in graph-free fallback processing.
            track->applyPolarityTo(trackBuffer_, numSamples);

            auto& volumeRamp = getOrCreateVolumeRamp(track->getID());
            volumeRamp.setTargetVolume(resolveNativeFaderGainRT(*track, track->getVolume()));
            volumeRamp.setTargetPan(resolveNativePanRT(*track, track->getPan()));
            const auto peak = volumeRamp.applyAndMeasure(trackBuffer_.getWritePointer(0),
                                                         trackBuffer_.getWritePointer(1), numSamples);
            auto& muteFade = getOrCreateMuteFade(track->getID());
            const float* muteRamp = muteFade.generate(!audible, numSamples);
            if (!audible && muteFade.isFullyMuted())
            {
                publishStripOutput(*track, trackBuffer_, numSamples, {}, nullptr, true);
                continue;
            }

            if (audible || !muteFade.isFullyMuted())
            {
                auto* outL = output.buffer->getWritePointer(0, output.startSample);
                auto* outR = output.buffer->getWritePointer(
                    juce::jmin(1, output.buffer->getNumChannels() - 1), output.startSample);
                auto* srcL = trackBuffer_.getReadPointer(0);
                auto* srcR = trackBuffer_.getReadPointer(juce::jmin(1, trackBuffer_.getNumChannels() - 1));
                for (int s = 0; s < numSamples; ++s)
                {
                    outL[s] += srcL[s] * muteRamp[s];
                    outR[s] += srcR[s] * muteRamp[s];
                }
                // The fallback sums the ramp directly into the destination.
                // Reuse its scratch after summation only when a fade is moving.
                if (numSamples > 0 && (muteRamp[0] != 1.f || muteRamp[numSamples-1] != 1.f))
                    SoundEngine::ApexMixFanoutCore::applyStereoMuteRamp(
                        trackBuffer_.getWritePointer(0), trackBuffer_.getWritePointer(1), muteRamp, numSamples);
                publishStripOutput(*track, trackBuffer_, numSamples, peak, muteRamp);
            }
        }

        // Master processing (inserts → FX chain → fader → meter → render)
        // is handled by MasterBusEngine in ApplicationCore::getNextAudioBlock().
        // No duplicate master processing here.
    }

    /** Render a single clip into an isolated scratch buffer, then mix the
     *  completed clip into the active track buffer.  Clip-local processing
     *  must never see samples already contributed by another clip. */
    void renderClip(Clip* clip, SamplePosition playPos, int numSamples,
                    const AutomationSnapshot* automationSnapshot = nullptr,
                    bool plainPlayback = false)
    {
        if (clip == nullptr || numSamples <= 0)
            return;

        const auto clipContext = clipRenderCore_.makeContext(playPos, numSamples, transport_ != nullptr && transport_->isPlaying(), false);
        if (!clipRenderCore_.validateContext(clipContext))
            return;

        auto& trackBuffer = activeTrackBuffer();
        // This buffer is allocated during prepare() and is reused for one
        // clip at a time.  A failed capacity check is a safe silent failure;
        // resizing here would violate the realtime contract.
        jassert(clipRegionPluginBuffer_.getNumChannels() >= 2
                && clipRegionPluginBuffer_.getNumSamples() >= numSamples);
        if (clipRegionPluginBuffer_.getNumChannels() < 2
            || clipRegionPluginBuffer_.getNumSamples() < numSamples)
            return;

       #if APEX_DSP_OPTIMIZED
        // Skip composing empty regions only for ordinary playback. A region
        // insert may still emit a tail, and track FX always run downstream.
        if (plainPlayback)
        {
            if (auto* ac = dynamic_cast<AudioClip*>(clip))
            {
                const auto plan = SoundEngine::ApexSourceReadContractCore::makeReadPlan(
                    playPos, numSamples, ac->getStartPosition(), ac->getProcessedTimelineLength());
                if (!plan.intersects)
                {
                    const auto id = ac->getID();
                    if (clipRegionPlugins_ == nullptr || !clipRegionPlugins_->hasPluginsForClip(id))
                    {
                        resetClipTapeStopState(id);
                        return;
                    }
                }
            }
        }
       #endif

        clipRegionPluginBuffer_.clear(0, numSamples);
        auto* previousTarget = currentClipRenderTarget_;
        currentClipRenderTarget_ = &clipRegionPluginBuffer_;
        renderClipInternal(clip, playPos, numSamples, automationSnapshot, plainPlayback);
        currentClipRenderTarget_ = previousTarget;

        // Clip-region plugins own the isolated signal.  Tape Stop is applied
        // after that plugin chain, still before the signal is mixed into the
        // track, so neither another clip nor the dry source can be affected.
        if (clipRegionPlugins_ != nullptr && clipRegionPlugins_->hasPluginsForClip(clip->getID()))
            clipRegionPlugins_->processClipBlock(clip->getID(), clipRegionPluginBuffer_, numSamples);

        applyClipTapeStop(clip, playPos, numSamples, automationSnapshot,
                          clipRegionPluginBuffer_);

        const auto crossfadeState = [&]() noexcept
        {
            if (auto* audioClip = dynamic_cast<AudioClip*>(clip))
                return audioClip->getAutoCrossfadeState();
            return SoundEngine::ClipCrossfadeState{};
        }();

        if (!crossfadeState.hasAnyRange())
        {
            // Preserve the existing zero-overhead path when this clip has no
            // prepared overlap relationship.
            for (int ch = 0; ch < trackBuffer.getNumChannels(); ++ch)
                trackBuffer.addFrom(ch, 0, clipRegionPluginBuffer_,
                                    juce::jmin(ch, clipRegionPluginBuffer_.getNumChannels() - 1),
                                    0, numSamples);
        }
        else
        {
            // Crossfade only the already-isolated, fully processed clip.  The
            // relationship gain is applied once at final clip composition;
            // ordinary clip fades, clip gain, pan, region plugins, and Tape
            // Stop remain upstream and therefore are not double-applied.
            for (int s = 0; s < numSamples; ++s)
            {
                const float crossfadeGain = SoundEngine::ApexClipCrossfadeCore::gainAt(
                    (SamplePosition)(playPos + s), crossfadeState);
                for (int ch = 0; ch < trackBuffer.getNumChannels(); ++ch)
                {
                    const int sourceChannel = juce::jmin(ch, clipRegionPluginBuffer_.getNumChannels() - 1);
                    trackBuffer.addSample(ch, s,
                                          clipRegionPluginBuffer_.getSample(sourceChannel, s)
                                          * crossfadeGain);
                }
            }
        }
    }

    juce::AudioBuffer<float>* currentClipRenderTarget_ = nullptr;

    juce::AudioBuffer<float>& getClipRenderTarget() noexcept
    {
        return currentClipRenderTarget_ != nullptr ? *currentClipRenderTarget_ : activeTrackBuffer();
    }

    void renderClipInternal(Clip* clip, SamplePosition playPos, int numSamples,
                            [[maybe_unused]] const AutomationSnapshot* automationSnapshot,
                            [[maybe_unused]] bool plainPlayback)
    {
        juce::ScopedNoDenormals noDenormals;
        jassert(numSamples <= (int) scratchBuf_.size() || scratchBuf_.empty());
        if (numSamples > (int) scratchBuf_.size() && !scratchBuf_.empty())
            numSamples = (int) scratchBuf_.size();

        auto clipStart = clip->getStartPosition();
        auto clipTimelineLength = clip->getLength();
        if (auto* ac = dynamic_cast<AudioClip*>(clip))
            clipTimelineLength = ac->getProcessedTimelineLength();

        const auto sourceReadPlan = SoundEngine::ApexSourceReadContractCore::makeReadPlan(playPos, numSamples, clipStart, clipTimelineLength);
        if (!sourceReadPlan.intersects) return;

        const int bufferStart = sourceReadPlan.bufferStart;
        const int count = sourceReadPlan.count;
        const SamplePosition engineClipOffset = sourceReadPlan.engineClipOffset;

        if (audioFiles_)
        {
            // Generation-validated resolution — no ReadWriteLock acquisition
            // per clip per block (previously 2x per clip per block).
            const auto& clipAudio = resolveClipAudio(clip->getID());
            const juce::AudioBuffer<float>* srcBuf = clipAudio.buffer;
            const auto tuned = vocalTuneIntegration_ != nullptr
                ? vocalTuneIntegration_->readTunedAudio(clip->getID())
                : apex::vocaltune::ApexTuneIntegrationCore::TunedAudioRead{};
            const auto& tunedAudio = tuned.audio;
            const bool useTunedAudio = tuned.valid();
            const float* tunedSrc = useTunedAudio ? tunedAudio->data() : nullptr;

            // Edits without a committed render are pending. A dry fallback
            // would play the original voice while the user expects the tune.
            if (freezeCapture_ && !useTunedAudio &&
                (tuned.renderRequired || !srcBuf || srcBuf->getNumSamples() <= 0)
                && freezeCapture_->dependsOn(clip->getTrackID())) freezeCapture_->valid.store(false);
            if (tuned.renderRequired && !useTunedAudio) return;

            if (useTunedAudio || (srcBuf != nullptr && srcBuf->getNumSamples() > 0))
            {
                int srcTotal = useTunedAudio ? (int)tunedAudio->size() : srcBuf->getNumSamples();
                int srcChans = useTunedAudio ? 1 : srcBuf->getNumChannels();
                double srcRate = useTunedAudio ? tuned.sampleRate : clipAudio.sourceRate;

                auto& renderHistory = clipRenderHistory_[clip->getID()];
                const bool tunedStateChanged = !renderHistory.sourceValid
                    || renderHistory.tuned != useTunedAudio;
                const bool srcRateChanged = !renderHistory.sourceValid
                    || std::abs(renderHistory.sourceRate - srcRate) > 0.001;
                if (tunedStateChanged || srcRateChanged)
                {
                    FORENSIC_LOG("[VOCAL TUNE SOURCE] clipId=" << clip->getID()
                        << " source=" << (useTunedAudio ? "tuned" : "dry")
                        << " sampleRate=" << juce::String(srcRate, 2)
                        << " samples=" << juce::String(srcTotal));
                    renderHistory.tuned = useTunedAudio;
                    renderHistory.sourceRate = srcRate;
                    renderHistory.sourceValid = true;
                }

                double srcPerEngineSample = srcRate / sampleRate_;
                float clipGain      = 1.0f;
                float clipPan       = 0.0f;
                float clipPitch     = 0.0f;    // semitones (legacy)
                float clipStretch   = 1.0f;
                float fineTuneCents = 0.0f;
                bool clipReversed   = false;
                int   tpMode        = DAW::TimePitchModeIds::DefaultUserMode;
                int fadeInLength    = 0;
                int fadeOutLength   = 0;
                int fadeInCurve     = 0;
                int fadeOutCurve    = 0;
                AudioClip* ac = dynamic_cast<AudioClip*>(clip);
                if (ac)
                {
                    clipGain      = ac->getGain();
                    clipPan       = ac->getClipPan();
                    clipPitch     = ac->getPitch();
                    clipStretch   = juce::jmax(0.01f, ac->getTimeStretch());
                    fineTuneCents = ac->getFineTuneCents();
                    clipReversed  = ac->isReversed();
                    tpMode        = ac->getTimePitchMode();
                    fadeInLength  = (int) ac->getFadeInLength();
                    fadeOutLength = (int) ac->getFadeOutLength();
                    fadeInCurve   = ac->getFadeInCurve();
                    fadeOutCurve  = ac->getFadeOutCurve();
                    if (automationManager_ != nullptr)
                    {
                       #if JUCE_ANDROID
                        const auto ownedClipSnapshot = automationSnapshot == nullptr
                            ? automationManager_->getSnapshotPublisher().get()
                            : std::shared_ptr<const AutomationSnapshot>{};
                        const auto* automationSnap = automationSnapshot != nullptr
                            ? automationSnapshot : ownedClipSnapshot.get();
                       #else
                        const auto ownedClipSnapshot = automationManager_->getSnapshotPublisher().get();
                        const auto* automationSnap = ownedClipSnapshot.get();
                       #endif
                        if (hasRenderLanes(automationSnap))
                        {
                            const auto blockSamplePos = (int64_t)(playPos + bufferStart);
                            if (auto* lane = renderLane(automationSnap, ac->getTrackID(), AutomationLaneCore::makeClipGainParameterId(ac->getID())))
                                if (lane->enabled)
                                    clipGain = getClipGainValueInsideDrawnRegion(*lane, blockSamplePos, clipGain);
                            if (auto* lane = renderLane(automationSnap, ac->getTrackID(), AutomationLaneCore::makeClipPanParameterId(ac->getID())))
                                if (lane->enabled)
                                    clipPan = getClipPanValueInsideDrawnRegion(*lane, blockSamplePos, clipPan);
                            if (auto* lane = renderLane(automationSnap, ac->getTrackID(), AutomationLaneCore::makeClipFadeInParameterId(ac->getID())))
                                if (lane->enabled)
                                    fadeInLength = getClipFadeLengthInsideDrawnRegion(*lane, blockSamplePos, fadeInLength, (int) clipTimelineLength);
                            if (auto* lane = renderLane(automationSnap, ac->getTrackID(), AutomationLaneCore::makeClipFadeOutParameterId(ac->getID())))
                                if (lane->enabled)
                                    fadeOutLength = getClipFadeLengthInsideDrawnRegion(*lane, blockSamplePos, fadeOutLength, (int) clipTimelineLength);
                            // A clip pitch/stretch lane OWNS its parameter: the
                            // curve applies between its first and last dot and
                            // the clip is unaffected outside them (identity
                            // fallback, not the clip's static value). This is
                            // what makes "the effect runs dot to dot" true.
                            if (auto* lane = renderLane(automationSnap, ac->getTrackID(), AutomationLaneCore::makeClipPitchParameterId(ac->getID())))
                                if (lane->enabled)
                                    clipPitch = getPitchValueInsideDrawnRegion(*lane, blockSamplePos, 0.0f);
                            if (auto* lane = renderLane(automationSnap, ac->getTrackID(), AutomationLaneCore::makeClipStretchParameterId(ac->getID())))
                                if (lane->enabled)
                                    clipStretch = getStretchValueInsideDrawnRegion(*lane, blockSamplePos, 1.0f);
                        }
                    }
                    // ═══════════════════════════════════════════════════════════════
                    // FORENSIC AUDIT — Mode Value Trap
                    // ═══════════════════════════════════════════════════════════════
                    static int auditLogCounter = 0;
                    if (++auditLogCounter % 50 == 0)
                    {
                        DBG("[FORENSIC AUDIT renderClip] clipId=" << ac->getID());
                        DBG("  modeRaw=" << tpMode);
                        DBG("  pitchSemi=" << clipPitch);
                        DBG("  fineTune=" << fineTuneCents);
                        DBG("  stretch=" << clipStretch);
                        DBG("  gain=" << clipGain);
                    }
                }

                // ═══════════════════════════════════════════════════════════════
                // TEMPO-RELATIVE PLAYBACK: DISABLED
                // ═══════════════════════════════════════════════════════════════
                // This feature was automatically applying a tempo multiplier
                // (referenceBpm / currentBpm = 120 / currentBpm) to ALL audio
                // clips during rendering.  This caused two severe bugs:
                //
                // 1) BPM/Import bug: user changes project BPM to match an
                //    imported beat → every audio clip (including the new beat)
                //    gets time-stretched and pitch-shifted because the multiplier
                //    is ≠ 1.0.
                //
                // 2) Recording bug: vocals monitored clean during recording but
                //    played back with time/pitch shift because recorded clips
                //    go through the same render pipeline.
                //
                // The project BPM should define the musical grid (MIDI, metronome)
                // and NOT automatically stretch audio clips.  In professional DAWs,
                // tempo-follow is an opt-in per-clip feature.
                //
                //   const double currentBpm = getCurrentTempo();
                //   const double referenceBpm = 120.0;
                //   if (currentBpm > 0.0)
                //   {
                //       const double tempoMultiplier = referenceBpm / currentBpm;
                //       clipStretch = juce::jmax(0.01f, (float)(clipStretch * tempoMultiplier));
                //   }

                const auto sourceBoundsPlan = SoundEngine::ApexSourceReadContractCore::makeSourceBounds(
                    (int64_t)clip->getSourceOffset(),
                    ac ? ac->getSourceStartSample() : (int64_t)clip->getSourceOffset(),
                    ac ? ac->getSourceEndSample() : 0,
                    (int64_t)srcTotal);
                if (!sourceBoundsPlan.valid)
                    return;
                const auto sourceStartBound = sourceBoundsPlan.sourceStartBound;
                const auto sourceEndBound = sourceBoundsPlan.sourceEndBound;

                auto& clipPitchSmoother = getOrCreateClipPitchSmoother(clip->getID());
                // Set the target once per block (atomic read from AudioClip — no raw pitch_ race).
                const float pitchBlockTarget = clipPitch + fineTuneCents / 100.0f;
                clipPitchSmoother.setPitchTargetSemitones(pitchBlockTarget);

               #if JUCE_ANDROID
                // Only an already-established, stationary identity read may
                // run ahead. No stateful effect is rendered speculatively.
                // A new clip/ramp/transform always goes through the normal
                // dispatch. Source generation and effective automation are
                // checked again even when this slice falls inside a window.
               #if APEX_DSP_OPTIMIZED
                const bool publishedVocal = tuned.hasRenderedSource;
               #else
                constexpr bool publishedVocal = false;
               #endif
                if (plainPlayback && readAhead_
                    && SoundEngine::PlaybackReadAhead::acceptsBlock(numSamples)
                    && ac && srcChans > 0
                    && (publishedVocal || (!tuned.hasRenderedSource && !useTunedAudio && srcBuf))
                    && renderHistory.pathValid && renderHistory.path == kIdentityDirectRenderPath
                    && tpMode != TimePitchModeIds::Resample && !clipReversed
                    && clipPitch == 0.0f && fineTuneCents == 0.0f && clipStretch == 1.0f
                    && clipPitchSmoother.getCurrentSemitones() == 0.0f
                    && !ac->getPreserveFormants() && ac->getFormantSemitones() == 0.0f
                    && sourceEndBound <= srcTotal)
                {
                    const auto g = lastClipGain_.find(clip->getID());
                    const auto p = clipPanRampMap_.find(clip->getID());
                    if (g != lastClipGain_.end() && g->second == clipGain
                        && p != clipPanRampMap_.end() && p->second.initialised
                        && p->second.smoothedPan == clipPan)
                    {
                        const SoundEngine::PlaybackReadAhead::Source src {
                            clipAudio.generation, useTunedAudio ? tunedSrc : srcBuf->getReadPointer(0),
                            useTunedAudio ? tunedSrc : srcBuf->getReadPointer(srcChans > 1 ? 1 : 0),
                            sourceStartBound, sourceEndBound, clipTimelineLength, srcPerEngineSample,
                            clipGain, clipPan, fadeInLength, fadeOutLength, fadeInCurve, fadeOutCurve,
                            ac->hasBakedStereoMix()
                        };
                        auto& out = getClipRenderTarget();
                        if (out.getNumChannels() == 2)
                        {
                            auto* left = out.getWritePointer(0, bufferStart);
                            auto* right = out.getWritePointer(1, bufferStart);
                            if (!publishedVocal && !useTunedAudio && clipWorker_
                                && (src.ratio != 1.0 || engineClipOffset < src.fadeIn
                                    || engineClipOffset + count > src.length - src.fadeOut)
                                && graphics::isLite() && transport_ && !transport_->isRecording()
                                && clipWorker_->clips.read(renderHistory.anticipated, processCounter_,
                                    src, clipAudio.handle, engineClipOffset, count, left, right))
                                return;
                            if (publishedVocal
                                ? SoundEngine::PlaybackReadAhead::readDirect(src, engineClipOffset, count, left, right)
                                : readAhead_->read(renderHistory.playback, processCounter_, src,
                                                   engineClipOffset, count, left, right))
                                return;
                        }
                    }
                }
               #endif

                // Fill per-sample ramp — consume ALL smoothed values for this block.
                // Previously only one sample was consumed and the rest discarded,
                // causing the smoother to lag by (count-1) samples every block and
                // producing stepped pitch jumps (zipper noise) under UI drag.
                // Buffer is pre-allocated to worstCaseBlock*2 in prepare(). Never resize in audio callback.
                jassert((int)pitchRamp_.size() >= count);
                for (int s = 0; s < count; ++s)
                    pitchRamp_[s] = clipPitchSmoother.getNextSemitones();

                // smoothedClipPitch: last value of the ramp = settled value for this block.
                // ClipIndependentPitchCore has its own per-sample internal smoother that
                // chases this value, providing additional sub-block interpolation.
                const float smoothedClipPitch = pitchRamp_[count - 1];

                DBG("[PITCH AUDIO TARGET] target=" << pitchBlockTarget
                    << " firstRamp=" << pitchRamp_[0]
                    << " lastRamp=" << smoothedClipPitch);
                // Log to ForensicAuditWindow when target changes meaningfully
                {
                    static float lastForensicPitchTarget = -9999.f;
                    if (std::fabs(pitchBlockTarget - lastForensicPitchTarget) > 0.005f)
                    {
                        FORENSIC_LOG("[FORENSIC TRAP setPitch] target=" << juce::String(pitchBlockTarget, 3)
                            << " smoothed=" << juce::String(smoothedClipPitch, 3)
                            << " clipId=" << clip->getID());
                        lastForensicPitchTarget = pitchBlockTarget;
                    }
                }

                // ── Pitch / time dispatch ───────────────────────────────
                //
                // Mode 0 (Resample): pitch and time coupled — inline resample.
                //   Fast path, tape/DJ behavior, backward compatible.
                //
                // Mode 1-6: delegate to TimePitchDSPCore::renderClipSegment().
                //   AudioEngine does NOT implement stretch math here.
                //   All algorithm details live in the DSP nuclei.
                //   Each clip maintains its own TimePitchDSPCore instance
                //   (accessed via per-clip DSP map, or fallback inline for Mode 0).

                const double totalSt    = (double)smoothedClipPitch;
                const double pitchRatio = std::pow(2.0, totalSt / 12.0);

                DBG("[AUDIO RENDER] clip=" << clip->getID()
                    << " mode=" << tpMode
                    << " pitch=" << clipPitch
                    << " fineTune=" << fineTuneCents
                    << " stretch=" << clipStretch << "x");
                DBG("[AUDIO PATH DETECTION] pitchActive=" << (pitchActive ? "true" : "false")
                    << " stretchActive=" << (stretchActive ? "true" : "false")
                    << " independentPitchMode=" << (independentPitchMode ? "true" : "false"));

                const bool bakedStereo = ac != nullptr && ac->hasBakedStereoMix();
                const bool vocalOnset = tuned.hasRenderedSource || (ac != nullptr && ac->hasPrintedVocalTune());
                const auto clipPanGains = generateClipPanGainRamps(clip->getID(), clipPan, count, bakedStereo);

                // Per-sample clip gain ramp — prevents zipper noise when clip
                // gain automation or the gain slider changes between blocks.
                // Always fills the ramp (constant fill when steady, smooth
                // transition when changing).
                {
                    // Use find + emplace instead of operator[] to avoid implicit insertion.
                    auto gainIt = lastClipGain_.find(clip->getID());
                    if (gainIt == lastClipGain_.end())
                    {
                        auto [ins, _] = lastClipGain_.emplace(clip->getID(), SoundEngine::ApexClipGainFadeCore::initialGain(clipGain, bakedStereo, vocalOnset));
                        gainIt = ins;
                    }
                   #if APEX_DSP_OPTIMIZED
                    if (!gainIt->second.has_value())
                        gainIt->second = SoundEngine::ApexClipGainFadeCore::initialGain(
                            clipGain, bakedStereo, vocalOnset);
                    float& lastGain = *gainIt->second;
                   #else
                    float& lastGain = gainIt->second;
                   #endif
                    const float gainTarget = clipGain;
                    // Buffer is pre-allocated to worstCaseBlock in prepare(). Never resize in audio callback.
                    jassert((int)clipGainRamp_.size() >= count);
                    SoundEngine::ApexClipGainFadeCore::gainRamp(lastGain, gainTarget, sampleRate_,
                        clipGainRamp_.data(), count);
                }

                // ═══════════════════════════════════════════════════════════════════
                // BUZZ DIAGNOSTIC — Hypothesis A: pitch/resample engagement
                // ═══════════════════════════════════════════════════════════════════
#if APEX_AUDIO_DEBUG_LOGS
                {
                    static bool buzzOneShotLogged = false;
                    if (!buzzOneShotLogged)
                    {
                        buzzOneShotLogged = true;
                        const double totalSt = (double)clipPitch + (double)fineTuneCents / 100.0;
                        const double pitchRatio = std::pow(2.0, totalSt / 12.0);
                        const double readRate = pitchRatio / (double)clipStretch * srcPerEngineSample;
                        juce::Logger::writeToLog(
                            juce::String("[BUZZ-HA-ONESHOT] clip=") + clip->getID()
                            + " tpMode=" + juce::String(tpMode)
                            + " defaultUserMode=" + juce::String(DAW::TimePitchModeIds::DefaultUserMode)
                            + " pitchSt=" + juce::String(clipPitch, 4)
                            + " fineTune=" + juce::String(fineTuneCents, 2)
                            + " stretch=" + juce::String(clipStretch, 6)
                            + " srcRate=" + juce::String(srcRate, 1)
                            + " engineSr=" + juce::String(sampleRate_, 1)
                            + " srcPerEngine=" + juce::String(srcPerEngineSample, 6)
                            + " pitchRatio=" + juce::String(pitchRatio, 6)
                            + " readRate=" + juce::String(readRate, 6));
                    }
                }
#endif

                if (tpMode == DAW::TimePitchModeIds::Resample)
                {
                    // ═══════════════════════════════════════════════════════════════════
                    // FORENSIC AUDIT — Resample/Tape Path Counter
                    // ═══════════════════════════════════════════════════════════════════
                    ++PitchAuditCore::resampleTapeHits;

                    // ── MODE 0: Resample (inline, fastest path) ────────────
                    // pitch and duration change together (tape/vinyl/DJ)
                    // srcPerEngineSample decouples source sample rate from engine
                    // sample rate (e.g. 44100 Hz file in 48000 Hz project).
                    //
                    // The read rate is consumed PER SAMPLE from the block's pitch
                    // ramp and the source position is accumulated across blocks.
                    // The previous block-constant rate re-anchored the position
                    // from engineClipOffset every block, so any pitch change
                    // between blocks jumped the source position by
                    // (engineClipOffset + count) * deltaRate — audible zipper /
                    // glitch under pitch automation and knob drags.
                    const double rateScale = srcPerEngineSample / juce::jmax(0.01, (double) clipStretch);

                    jassert((int) resampleRateRamp_.size() >= count);
                    for (int s = 0; s < count; ++s)
                        resampleRateRamp_[(size_t) s] = std::pow(2.0, (double) pitchRamp_[(size_t) s] / 12.0) * rateScale;

                    auto& readState = resampleReadStateMap_[clip->getID()];
                    const bool readContinuous = readState.valid
                        && readState.nextEngineOffset == engineClipOffset;
                    if (! readContinuous)
                        readState.delta = (double) engineClipOffset * resampleRateRamp_[0];

                    const double blockStartDelta = readState.delta;

#if APEX_AUDIO_DEBUG_LOGS
                    {
                        static int buzzResampleBlocks = 0;
                        if (buzzResampleBlocks < 20)
                        {
                            ++buzzResampleBlocks;
                            juce::Logger::writeToLog(
                                juce::String("[BUZZ-HA-PERBLOCK-RESAMPLE] clip=") + clip->getID()
                                + " block=" + juce::String(buzzResampleBlocks)
                                + " rate0=" + juce::String(resampleRateRamp_[0], 6)
                                + " rateEnd=" + juce::String(resampleRateRamp_[(size_t) juce::jmax(0, count - 1)], 6)
                                + " continuous=" + juce::String(readContinuous ? 1 : 0)
                                + " stretch=" + juce::String(clipStretch, 6)
                                + " srcPerEngine=" + juce::String(srcPerEngineSample, 6)
                                + " engineClipOffset=" + juce::String((int64_t)engineClipOffset));
                        }
                    }
#endif

                    const int renderChannels = getClipRenderTarget().getNumChannels();

                    for (int ch = 0; ch < renderChannels; ++ch)
                    {
                        auto* dst = getClipRenderTarget().getWritePointer(ch, bufferStart);
                        int   sch = juce::jmin(ch, srcChans - 1);
                        auto* src = useTunedAudio ? tunedSrc : srcBuf->getReadPointer(sch);

                        double sourceDelta = blockStartDelta;
                        for (int s = 0; s < count; ++s)
                        {
                            const double srcPos = clipReversed
                                ? (double)(sourceEndBound - 1) - sourceDelta
                                : (double)sourceStartBound + sourceDelta;
                            const int i1 = (int)std::floor(srcPos);
                            if (i1 >= sourceStartBound && i1 < sourceEndBound)
                            {
                                const float frac = (float)(srcPos - i1);

                                // Bug 26 fix: cubic Hermite — linear interpolation aliases
                                // at pitch ratios > ~1.5x, producing imaging hiss.
                                // Bug 47 fix: clamp cubic neighbors against clip bounds, not
                                // just srcTotal.  Reading samples before sourceStartBound on a
                                // sliced/offset clip returns pre-clip audio or heap garbage.
                                const auto safe = [src, sourceStartBound, sourceEndBound](int idx) noexcept -> float
                                {
                                    return (idx >= (int)sourceStartBound && idx < (int)sourceEndBound) ? src[idx] : 0.f;
                                };
                                const float y0 = safe(i1 - 1);
                                const float y1 = safe(i1);
                                const float y2 = safe(i1 + 1);
                                const float y3 = safe(i1 + 2);
                                const float c0 = y1;
                                const float c1 = 0.5f * (y2 - y0);
                                const float c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
                                const float c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
                                float panGain = 1.0f;
                                if (renderChannels > 1)
                                    panGain = ch == 0 ? clipPanGains.first[s] : clipPanGains.second[s];
                                const float sample = (((c3 * frac + c2) * frac + c1) * frac + c0) * clipGainRamp_[(size_t)s] * panGain;

                                const int   posInClip = (int)(engineClipOffset + s);
                                const float fadeGain  = computeFadeGain(posInClip, (int)clipTimelineLength,
                                                                         fadeInLength, fadeOutLength,
                                                                         fadeInCurve, fadeOutCurve);
                                dst[s] += sample * fadeGain;
                            }

                            sourceDelta += resampleRateRamp_[(size_t) s];
                        }
                    }

                    // Persist the accumulated source position once per block (not
                    // per channel) so the next block continues exactly where this
                    // one stopped while the engine offset advances contiguously.
                    for (int s = 0; s < count; ++s)
                        readState.delta += resampleRateRamp_[(size_t) s];
                    readState.nextEngineOffset = engineClipOffset + count;
                    readState.valid = true;

                }
                else
                {
                    // ══════════════════════════════════════════════════════════════
                    // ── MODE 1-6: INDEPENDENT PITCH/TIME PROCESSING ───────────────
                    // ══════════════════════════════════════════════════════════════
                    //
                    // CRITICAL FIX: Detect if we need independent pitch shift.
                    // Independent pitch means:
                    //   - Pitch changes perceived frequency
                    //   - Clip duration stays EXACTLY the same
                    //   - Timeline length unchanged
                    //   - Output samples = Input samples ALWAYS
                    //
                    // This is different from Resample mode where:
                    //   readRate = pitchRatio / stretchRatio
                    //   causes duration change.
                    //
                    // ══════════════════════════════════════════════════════════════

                    // ══════════════════════════════════════════════════════════════
                    // DETECTION: Which audio path should we use?
                    // ══════════════════════════════════════════════════════════════

                    const auto renderPathPlan = SoundEngine::ApexClipRenderPathDecisionCore::makeDecision(
                        clipPitch,
                        smoothedClipPitch,
                        fineTuneCents,
                        clipStretch,
                        tpMode,
                        TimePitchModeIds::PitchOnly,
                        TimePitchModeIds::Vocal,
                        TimePitchModeIds::Stretch,
                        clipReversed);
                    const bool pitchActive = renderPathPlan.pitchActive;
                    const bool stretchActive = renderPathPlan.stretchActive;
                    const bool independentPitchMode = renderPathPlan.independentPitchMode;
                    const bool independentStretchMode = renderPathPlan.independentStretchMode;

                    // ══════════════════════════════════════════════════════════════
                    // ROUTER — Gate on which knob is active, NOT on mode alone.
                    // Precedence (order matters):
                    //   StretchThenPitch: both active in independent mode.
                    //     Step 1: stretch via DSP core (pitch=0) → pitchInputBuffer_.
                    //     Step 2: independent pitch core on that buffer (N→N samples).
                    //     The pitch core's input-N → output-N contract makes this safe.
                    //   StretchOnly: only stretch active (any mode) → DSP core, falls
                    //     through to the existing dspCore block below with stretchOnlyPathHits.
                    //   PitchOnly: only pitch active in independent mode → independentPitchCore_.
                    //   Normal: everything else → DSP core with full state.
                    // Vocal/PitchOnly mode controls WHICH pitch algorithm; it does NOT
                    // override stretch-only audio onto the pitch path.
                    // ══════════════════════════════════════════════════════════════
                    using RenderPath = SoundEngine::ApexClipRenderPath;
                    const auto renderPath = renderPathPlan.renderPath;

                    // FORENSIC_LOG every 100 blocks so the window stays readable
                    static int routerForensicCounter = 0;
                    if (++routerForensicCounter % 100 == 0)
                    {
                        FORENSIC_LOG("[ROUTER] path=" << (int)renderPath
                            << " pitchActive=" << (int)pitchActive
                            << " stretchActive=" << (int)stretchActive
                            << " mode=" << tpMode);
                    }
                    DBG("[ROUTER] path=" << (int)renderPath
                        << " pitchActive=" << (int)pitchActive
                        << " stretchActive=" << (int)stretchActive
                        << " mode=" << tpMode);

                    // useIndependentPitchPath: true for PitchOnly, StretchOnly, and StretchThenPitch.
                    // SignalSmith handles both pitch and stretch in the independent core.
                    const bool useIndependentPitchPath = renderPathPlan.useIndependentPitchPath;

                    DBG("[PitchRoute] " << (useIndependentPitchPath
                        ? "independent path ACTIVE - legacy path BYPASSED"
                        : "legacy path ACTIVE"));

                    static int renderLogCounter = 0;
                    if (++renderLogCounter % 50 == 0) // log every 50 blocks
                    {
                        DBG("[AUDIO PATH DETECTION] mode=" << tpMode
                            << " pitch=" << clipPitch << "st"
                            << " fineTune=" << fineTuneCents << "ct"
                            << " stretch=" << clipStretch << "x");
                        DBG("[AUDIO PATH DETECTION] pitchActive=" << (pitchActive ? "true" : "false")
                            << " stretchActive=" << (stretchActive ? "true" : "false")
                            << " independentPitchMode=" << (independentPitchMode ? "true" : "false"));
                        DBG("[AUDIO PATH DECISION] useIndependentPitchPath=" << (useIndependentPitchPath ? "true" : "false"));
                        if (useIndependentPitchPath)
                            DBG("[AUDIO PATH] -> INDEPENDENT PITCH CORE (duration preserved)");
                        else
                            DBG("[AUDIO PATH] -> TimePitchDSPCore fallback (may couple pitch/time)");
                    }

                    if (useIndependentPitchPath)
                    {
                        // ═══════════════════════════════════════════════════════════════
                        // FORENSIC AUDIT — Independent Pitch Path Counter
                        // ═══════════════════════════════════════════════════════════════
                        ++PitchAuditCore::independentPitchPathHits;
                        // StretchOnly and StretchThenPitch count stretch activity, but both now run through SignalSmith.
                        if (renderPath == RenderPath::StretchThenPitch || renderPath == RenderPath::StretchOnly)
                            ++PitchAuditCore::stretchOnlyPathHits;

                        // ══════════════════════════════════════════════════════════════
                        // ✅ INDEPENDENT PITCH PATH — HARD DISCONNECTED FROM STRETCH
                        // ══════════════════════════════════════════════════════════════
                        //
                        // ABSOLUTE RULES:
                        //   - NO readRate formula
                        //   - NO pitchRatio / stretchRatio coupling
                        //   - NO TimePitchDSPCore
                        //   - NO PhaseVocoderStretchCore
                        //   - Output samples = Input samples ALWAYS
                        //   - Clip duration NEVER changes
                        //   - Timeline length unchanged
                        //
                        // If both pitch AND stretch are active:
                        //   → First apply stretch (changes duration)
                        //   → Then apply pitch (preserves duration)
                        //   → Serial processing, no coupling formula
                        //
                        // PROOF: count variable never changes from input to output.
                        // ══════════════════════════════════════════════════════════════

                        const int maxChans = juce::jmin(srcChans, pitchInputBuffer_.getNumChannels());

                        // ──────────────────────────────────────────────────────────────
                        // CASE: Pitch and/or stretch active via SignalSmith
                        // Read source with stretch awareness and process in one pass.
                        // ──────────────────────────────────────────────────────────────

                        if (pitchActive)
                            DBG("[INDEPENDENT PITCH] Pitch active: raw=" << clipPitch << "st smoothed=" << smoothedClipPitch << "st");
                        if (stretchActive)
                            DBG("[INDEPENDENT PITCH] Stretch active: " << clipStretch << "x via SignalSmith");

                        // Step 1: Read source into pitch input buffer, with stretch awareness.
                        auto& pitchCore = getOrCreateClipPitchCore(clip->getID());
                        const int startupPreRollSamples = pitchCore.requiredStartupPreRollSamples(clipStretch);
                        SoundEngine::PitchTimeInputPlan inputPlan;
                        auto* activeProfile=playlistGraphProfileForTests_;
                        const auto readStart=activeProfile?juce::Time::getHighResolutionTicks():0;
                        {
                            // Defensive: clear the full count region BEFORE reading so
                            // any samples not written by the loop below are zero, not stale.
                            pitchInputBuffer_.clear(0, count);

#if APEX_AUDIO_DEBUG_LOGS
                            // One-shot diagnostic log per unique clip (debug only)
                            {
                                static juce::StringArray loggedClipIds;
                                static juce::CriticalSection logLock;
                                juce::ScopedLock lk(logLock);
                                if (!loggedClipIds.contains(clip->getID()))
                                {
                                    loggedClipIds.add(clip->getID());
                                    FORENSIC_LOG("[CLIP RENDER FIRST PASS]"
                                        << " id=" << clip->getID()
                                        << " sourceStartBound=" << (int64_t)sourceStartBound
                                        << " sourceEndBound=" << (int64_t)sourceEndBound
                                        << " srcTotal=" << srcTotal
                                        << " mode=" << tpMode);
                                }
                            }


                            // One-shot diagnostic log per unique clip (debug only)
                            {
                                static juce::StringArray loggedClipIds;
                                static juce::CriticalSection logLock;
                                juce::ScopedLock lk(logLock);
                                if (!loggedClipIds.contains(clip->getID()))
                                {
                                    loggedClipIds.add(clip->getID());
                                    FORENSIC_LOG("[CLIP RENDER FIRST PASS]"
                                        << " id=" << clip->getID()
                                        << " sourceOffset=" << (int64_t)clip->getSourceOffset()
                                        << " sourceStartBound=" << (int64_t)sourceStartBound
                                        << " sourceEndBound=" << (int64_t)sourceEndBound
                                        << " srcTotal=" << srcTotal
                                        << " mode=" << tpMode);
                                }
                            }
#endif

                            inputPlan = SoundEngine::ApexPitchTimeInputPlanCore::makeInputPlan(
                                count,
                                engineClipOffset,
                                clipStretch,
                                pitchInputBuffer_.getNumSamples(),
                                pitchCore.activeInputLeadSamples(),
                                startupPreRollSamples);
                            const int safeInputSamples = inputPlan.safeInputSamples;

                            for (int ch = 0; ch < maxChans; ++ch)
                            {
                                const auto* src = useTunedAudio ? tunedSrc : srcBuf->getReadPointer(juce::jmin(ch, srcChans - 1));
                                auto* dst = pitchInputBuffer_.getWritePointer(ch);
                                const auto sourcePositionPlan = SoundEngine::ApexPitchTimeInputPlanCore::makeSourcePositionPlan(
                                    clipReversed,
                                    sourceStartBound,
                                    sourceEndBound,
                                    inputPlan.inputClipOffset);
                                const double srcPosBase = sourcePositionPlan.srcPosBase;
                                const double srcStep = sourcePositionPlan.srcStep;
                                const auto safe = [src, sourceStartBound, sourceEndBound](int idx) noexcept -> float
                                {
                                    return (idx >= (int)sourceStartBound && idx < (int)sourceEndBound) ? src[idx] : 0.f;
                                };

                                for (int s = 0; s < safeInputSamples; ++s)
                                {
                                    const double srcPos = srcPosBase + (double)s * srcStep;
                                    const int i1 = (int)std::floor(srcPos);
                                    const float frac = (float)(srcPos - i1);
                                    const float y0 = safe(i1 - 1);
                                    const float y1 = safe(i1);
                                    const float y2 = safe(i1 + 1);
                                    const float y3 = safe(i1 + 2);
                                    const float c0 = y1;
                                    const float c1 = 0.5f * (y2 - y0);
                                    const float c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
                                    const float c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
                                    dst[s] = ((c3 * frac + c2) * frac + c1) * frac + c0;
                                }
                            }
                        }

                        if(activeProfile)
                            activeProfile->inputReadTicks+=juce::Time::getHighResolutionTicks()-readStart;

                        if (pitchActive)
                            DBG("[INDEPENDENT PITCH] Read complete: " << count << " samples in pitch input buffer");

                        // ──────────────────────────────────────────────────────────────
                        // Step 2: Independent pitch shift (PRESERVES sample count)
                        // ──────────────────────────────────────────────────────────────

                        if (pitchActive || stretchActive)
                        {
                            DBG("[INDEPENDENT PITCH] Calling ClipIndependentPitchCore.processBlock()");
                            DBG("[INDEPENDENT PITCH]   Output samples: " << count);
                            DBG("[INDEPENDENT PITCH]   Expected output: " << count << " samples (SAME)");

                            const float* inPtrs[2] = {
                                pitchInputBuffer_.getReadPointer(0),
                                pitchInputBuffer_.getReadPointer(juce::jmin(1, maxChans - 1))
                            };
                            // Clear output buffer before every pitch-shift call.
                            // Without this, channels not written (maxChans < numChannels)
                            // and the tail of the buffer retain stale samples from the
                            // previous block, which mix into the output as static noise.
                            pitchOutputBuffer_.clear(0, count);
                            float* outPtrs[2] = {
                                pitchOutputBuffer_.getWritePointer(0),
                                pitchOutputBuffer_.getWritePointer(juce::jmin(1, pitchOutputBuffer_.getNumChannels() - 1))
                            };

                            ArrangementEditor::ClipPitchProcessParams pitchParams;
                            pitchParams.pitchSemitones = pitchActive ? smoothedClipPitch : 0.0;
                            pitchParams.fineTuneCents = pitchActive ? 0.0 : 0.0f;
                            pitchParams.formantSemitones = ac ? ac->getFormantSemitones() : 0.0;
                            pitchParams.preserveFormants = ac ? ac->getPreserveFormants() : false;
                            pitchParams.sampleRate = (int) sampleRate_;
                            pitchParams.channels = maxChans;
                            // Bug 40 fix: forward the per-sample pitch ramp so
                            // ClipIndependentPitchCore updates its target each sample.
                            pitchParams.pitchRampData   = pitchActive ? pitchRamp_.data() : nullptr;
                            pitchParams.pitchRampLength = pitchActive ? count : 0;
                            pitchParams.stretchRatio = (double)clipStretch;
                            pitchParams.startupPreRollSamples = inputPlan.startupPreRollSamples;
                            if (pitchActive)
                                DBG("[PITCH CORE RAMP] first=" << pitchRamp_[0]
                                    << " last=" << smoothedClipPitch);
#if APEX_AUDIO_DEBUG_LOGS
                            {
                                static int buzzIndepBlocks = 0;
                                if (buzzIndepBlocks < 20)
                                {
                                    ++buzzIndepBlocks;
                                    juce::Logger::writeToLog(
                                        juce::String("[BUZZ-HA-PERBLOCK-INDEP] clip=") + clip->getID()
                                        + " block=" + juce::String(buzzIndepBlocks)
                                        + " pitchSemitones=" + juce::String(pitchParams.pitchSemitones, 4)
                                        + " stretchRatio=" + juce::String(pitchParams.stretchRatio, 6)
                                        + " sampleRate=" + juce::String(pitchParams.sampleRate)
                                        + " pitchRampLen=" + juce::String(pitchParams.pitchRampLength)
                                        + " rampFirst=" + (pitchParams.pitchRampData ? juce::String(pitchParams.pitchRampData[0], 6) : juce::String("null"))
                                        + " rampLast=" + (pitchParams.pitchRampData && pitchParams.pitchRampLength > 0 ? juce::String(pitchParams.pitchRampData[pitchParams.pitchRampLength - 1], 6) : juce::String("null"))
                                        + " count=" + juce::String(count));
                                }
                            }
#endif
                            const auto pitchStart=activeProfile?juce::Time::getHighResolutionTicks():0;
                            auto* renderCore=&pitchCore;
                            bool usedCachedPCM=false;
                            auto* atomicGroup=activeProfile?activeProfile->atomicGroup:nullptr;
                            int shadowSlot=-1;
                            auto* preparedTicket=activeProfile
                                ? (activeProfile->preparedPool?activeProfile->preparedPool->find(clip)
                                    :activeProfile->preparedDispatch):nullptr;
                            if(preparedTicket)
                            {
                                auto& ticket=*preparedTicket;
                                if(ticket.target==clip&&ticket.position==playPos&&audioFiles_&&transport_)
                                {
                                    const auto revision=audioFiles_->getChangeGeneration();
                                    const auto epoch=transport_->playlistTransportEpoch();
                                    if(atomicGroup&&atomicGroup->requested&&activeProfile->preparedPool)
                                    {
                                        const auto k=static_cast<std::size_t>(&ticket-activeProfile->preparedPool->tickets.data());
                                        if(atomicGroup->seen[k])atomicGroup->invalid=true;
                                        else
                                        {
                                            atomicGroup->seen[k]=true;
                                            if(ticket.armed&&count>0&&count<=512&&
                                               ticket.matches(inPtrs,maxChans,count,inputPlan.safeInputSamples,pitchParams,revision,epoch))
                                            {
                                                atomicGroup->original[k]=&pitchCore;
                                                if(atomicGroup->useCachedBoundary)
                                                {
                                                    if(ticket.matchesCachedInput(inPtrs,inputPlan.safeInputSamples))
                                                    {
                                                        ++atomicGroup->cachedChecks;
                                                        shadowSlot=static_cast<int>(k);
                                                    }
                                                    else atomicGroup->invalid=true;
                                                }
                                                else if(!ticket.cacheBoundary)
                                                {
                                                    auto q=pitchParams;q.startupPreRollSamples=0;q.startupSeekProfileForTests=nullptr;
                                                    const float* advanced[]{inPtrs[0]+ticket.preRoll,inPtrs[1]+ticket.preRoll};
                                                    float* shadow[]{atomicGroup->left.data(),atomicGroup->right.data()};
                                                    ticket.standby->processBlock(advanced,shadow,2,count,q);
                                                    ++atomicGroup->shadowRenders;shadowSlot=static_cast<int>(k);
                                                }
                                                else atomicGroup->invalid=true;
                                            }
                                            else atomicGroup->invalid=true;
                                        }
                                    }
                                    else if(ticket.captureRequested)
                                        ticket.capture(inPtrs,maxChans,count,inputPlan.safeInputSamples,pitchParams,revision,epoch);
                                    else if(ticket.armed&&ticket.cacheBoundary&&activeProfile->directCachedPCM)
                                    {
                                        // Per-clip, not a group transaction. The fixture owns
                                        // immutable completed payloads and has drained the worker.
                                        ticket.armed=false;
                                        auto it=clipPitchCoreMap_.find(clip->getID());
                                        if(it!=clipPitchCoreMap_.end()&&it->second.get()==&pitchCore
                                            &&count>0&&count<=512
                                            &&ticket.matches(inPtrs,maxChans,count,inputPlan.safeInputSamples,pitchParams,revision,epoch)
                                            &&ticket.matchesCachedInput(inPtrs,inputPlan.safeInputSamples)
                                            &&ticket.hasIntactCachedPCM())
                                        {
                                            std::copy_n(ticket.cachedLeft.data(),count,outPtrs[0]);
                                            std::copy_n(ticket.cachedRight.data(),count,outPtrs[1]);
                                            it->second.swap(ticket.standby);
                                            renderCore=it->second.get();
                                            ticket.cachedReady=false;
                                            pitchParams.startupPreRollSamples=0;
                                            usedCachedPCM=true;
                                            ++ticket.hits;++activeProfile->directCachedHits;
                                        }
                                        else
                                        {
                                            // A rejected completed payload cannot be replayed.
                                            // The owner must prepare a new generation before arming.
                                            ticket.cachedReady=false;
                                            ++ticket.rejected;++activeProfile->directCachedRejects;
                                        }
                                    }
                                    else if(ticket.armed&&!ticket.cacheBoundary)
                                    {
                                        ticket.armed=false;
                                        auto it=clipPitchCoreMap_.find(clip->getID());
                                        if(it!=clipPitchCoreMap_.end()&&it->second.get()==&pitchCore
                                           &&ticket.matches(inPtrs,maxChans,count,inputPlan.safeInputSamples,pitchParams,revision,epoch))
                                        {
                                            // Swap ownership without destruction. Old core remains in
                                            // the fixture and the new core handles subsequent blocks.
                                            it->second.swap(ticket.standby);
                                            renderCore=it->second.get();
                                            inPtrs[0]+=ticket.preRoll;inPtrs[1]+=ticket.preRoll;
                                            pitchParams.startupPreRollSamples=0;
                                            ++ticket.hits;
                                        }
                                        else ++ticket.rejected;
                                    }
                                }
                            }
                            if(!usedCachedPCM)
                            {
                                if(auto* shadow=playlistNativeShadow_)
                                    shadow->record(pitchParams.startupPreRollSamples);
                                if(activeProfile && activeProfile->optimizeNativeRenderForTests)
                                {
                                    // Never pass a callback-owned profiling pointer into a
                                    // captured worker ticket. Admission/capture is finished.
                                    pitchParams.reuseConstantPitchFactorForTests=true;
                                    pitchParams.reuseRepeatedRampFactorForTests=true;
                                    pitchParams.directBuffersForTests=true;
                                    pitchParams.directBufferProfileForTests=&activeProfile->nativeBufferProfile;
                                }
                                renderCore->processBlock(inPtrs, outPtrs, maxChans, count, pitchParams);
                            }
                            if(shadowSlot>=0)
                            {
                                const auto k=static_cast<std::size_t>(shadowSlot);
                                const auto& candidate=*preparedTicket->standby;
                                bool equal=candidate.activeInputLeadSamples()==pitchCore.activeInputLeadSamples()
                                    &&candidate.latencySamples()==pitchCore.latencySamples()
                                    &&candidate.getCurrentPitchFactor()==pitchCore.getCurrentPitchFactor();
                                const auto& expectedL=atomicGroup->useCachedBoundary?preparedTicket->cachedLeft:atomicGroup->left;
                                const auto& expectedR=atomicGroup->useCachedBoundary?preparedTicket->cachedRight:atomicGroup->right;
                                for(int j=0;j<count&&equal;++j)
                                    equal=std::isfinite(outPtrs[0][j])&&std::isfinite(outPtrs[1][j])
                                        &&expectedL[static_cast<std::size_t>(j)]==outPtrs[0][j]
                                        &&expectedR[static_cast<std::size_t>(j)]==outPtrs[1][j];
                                atomicGroup->matched[k]=equal;
                                if(equal)++atomicGroup->validated;else atomicGroup->invalid=true;
                            }
                            if(activeProfile)
                            {
                                const auto elapsed=juce::Time::getHighResolutionTicks()-pitchStart;
                                ++activeProfile->independentCalls;
                                if(activeProfile->nativeDiscovery)
                                    activeProfile->nativeDiscovery->record(clip,pitchParams.startupPreRollSamples,count);
                                activeProfile->independentTicks+=elapsed;
                                activeProfile->independentMaxTicks=std::max(activeProfile->independentMaxTicks,static_cast<decltype(activeProfile->independentMaxTicks)>(elapsed));
                                if(pitchParams.startupPreRollSamples>0)
                                {
                                    ++activeProfile->startupCalls;
                                    activeProfile->startupSamples+=pitchParams.startupPreRollSamples;
                                    activeProfile->startupTicks+=elapsed;
                                }
                            }

                            DBG("[INDEPENDENT PITCH] OK PROOF: processBlock received " << count
                                << " samples in, produced " << count << " samples out.");
                            DBG("[INDEPENDENT PITCH] OK Duration is UNCHANGED.");
                            DBG("[INDEPENDENT PITCH] OK NO coupling with stretch.");
                        }
                        else
                        {
                            // Identity: pitch = 0, just copy input to output
                            DBG("[INDEPENDENT PITCH] Identity path: pitch = 0, copying " << count << " samples");
                            for (int ch = 0; ch < maxChans; ++ch)
                            {
                                const float* in = pitchInputBuffer_.getReadPointer(ch);
                                float* out = pitchOutputBuffer_.getWritePointer(juce::jmin(ch, pitchOutputBuffer_.getNumChannels() - 1));
                                std::memcpy(out, in, sizeof(float) * (size_t)count);
                            }
                        }

                        // ──────────────────────────────────────────────────────────────
                        // Step 3: Apply gain/fades and mix to track buffer
                        // PROOF: Still mixing exactly count samples
                        // ──────────────────────────────────────────────────────────────

                        DBG("[PitchRoute] output write count = 1");
                        DBG("[INDEPENDENT PITCH] Mixing " << count << " samples to track buffer");

                        const int renderChannels = getClipRenderTarget().getNumChannels();
                        for (int ch = 0; ch < renderChannels; ++ch)
                        {
                            auto* trackDst = getClipRenderTarget().getWritePointer(ch, bufferStart);
                            const auto outputChannelPlan = SoundEngine::ApexClipOutputMixPlanCore::makeChannelPlan(ch, maxChans);
                            const auto* pitchSrc = pitchOutputBuffer_.getReadPointer(outputChannelPlan.sourceChannel);

                            for (int s = 0; s < count; ++s)
                            {
                                const float panGain = SoundEngine::ApexClipOutputMixPlanCore::getPanGainForChannel(
                                    ch,
                                    renderChannels,
                                    clipPanGains.first[s],
                                    clipPanGains.second[s]);
                                float sample = pitchSrc[s] * clipGainRamp_[(size_t)s] * panGain;
                                int   posInClip = (int) (engineClipOffset + s);
                                float fadeGain = computeFadeGain(posInClip, (int) clipTimelineLength,
                                                                 fadeInLength, fadeOutLength,
                                                                 fadeInCurve, fadeOutCurve);
                                trackDst[s] += sample * fadeGain;
                            }
                        }

                        DBG("[INDEPENDENT PITCH] OK COMPLETE");
                        DBG("[INDEPENDENT PITCH] Input:  " << count << " samples");
                        DBG("[INDEPENDENT PITCH] Output: " << count << " samples");
                        DBG("[INDEPENDENT PITCH] Pitch: raw=" << clipPitch << "st smoothed=" << smoothedClipPitch << "st");
                        DBG("[INDEPENDENT PITCH] Stretch: " << clipStretch << "x (IGNORED in this mode)");
                        DBG("[INDEPENDENT PITCH] Duration: UNCHANGED");
                        DBG("[INDEPENDENT PITCH] Timeline length: UNCHANGED");
                        DBG("[INDEPENDENT PITCH] OK PROOF: Pitch is HARD DISCONNECTED from time stretch");
                        DBG("[INDEPENDENT PITCH] OK PROOF: NO TimePitchDSPCore used");
                        DBG("[INDEPENDENT PITCH] OK PROOF: NO PhaseVocoderStretchCore used");
                        DBG("[INDEPENDENT PITCH] OK PROOF: NO readRate formula used");
                        DBG("[INDEPENDENT PITCH] ===============================================");

                        // EXPLICIT RETURN: Bypass the old TimePitchDSPCore fallback path entirely
                        // Record which render path used the dspCore this block so the Normal
                        // fallback can detect a STP→Normal transition and reset accordingly.
                        renderHistory.setPath((int)renderPath);
                        return;
                    }

                    // ═══════════════════════════════════════════════════════════════
                    // FORENSIC AUDIT — DSP Core Path Counter
                    // StretchOnly falls here (pitch≈0, dspCore handles duration change).
                    // Normal falls here for all other non-independent-mode cases.
                    // ═══════════════════════════════════════════════════════════════
                    if (renderPath == RenderPath::StretchOnly)
                        ++PitchAuditCore::stretchOnlyPathHits;
                    else
                        ++PitchAuditCore::normalPathHits;

                    // ──────────────────────────────────────────────────────────────
                    // Fallback to existing TimePitchDSPCore for modes that need
                    // time-stretch or combined processing
                    // ──────────────────────────────────────────────────────────────

                    // Each clip needs its own DSP core instance for continuity.
                    // We use a per-clip map keyed by ClipID.
                    // If not found, a new one is created (first time per clip).
                    auto& dspCore = getOrCreateClipDSP(clip->getID());

                    const bool renderedLastBlock = renderHistory.cursorValid
                        && renderHistory.block + 1 == processCounter_;
                    const bool continuousOffset = renderHistory.cursorValid
                        && renderHistory.endOffset == engineClipOffset;
                    const bool sameMode = renderHistory.cursorValid && renderHistory.mode == tpMode;
                    // Preserve the prior path compatibility rule (Bug 15).
                    const bool samePath = !renderHistory.pathValid
                        || (renderHistory.path != (int)RenderPath::StretchThenPitch
                            && renderHistory.path != kIdentityDirectRenderPath);
                    const auto continuityPlan = SoundEngine::ApexFallbackTimePitchContractCore::makeContinuityPlan(
                        renderedLastBlock,
                        continuousOffset,
                        sameMode,
                        samePath);

                    if (!sameMode)
                    {
                        DBG("[TimePitch] Clip " << clip->getID()
                            << " mode=" << tpMode
                            << " pitch=" << clipPitch
                            << " stretch=" << clipStretch);
                    }

                    if (continuityPlan.shouldReset)
                    {
                       #if JUCE_ANDROID
                        // The identity sentinel intentionally breaks the DSP
                        // cursor. Consecutive direct reads haven't touched the
                        // six time/pitch processors, so reuse their clean reset.
                        if (!inOfflineVocalRender_ && !offlineStemRenderMask_
                           #if APEX_DSP_OPTIMIZED
                            // A first identity read can follow a clean transport
                            // reset. The DSP itself checks for intervening edits.
                            && ((plainPlayback && !renderHistory.pathValid && transport_ && !transport_->isRecording())
                                || (renderHistory.pathValid && renderHistory.path == kIdentityDirectRenderPath))
                           #else
                            && renderHistory.pathValid && renderHistory.path == kIdentityDirectRenderPath
                           #endif
                            && SoundEngine::ApexFallbackTimePitchContractCore::isIdentityModernMode(
                                clipPitch, fineTuneCents, clipStretch,
                                ac ? ac->getFormantSemitones() : 0.0,
                                ac ? ac->getPreserveFormants() : false))
                            dspCore.resetIfRequired();
                        else
                       #endif
                            resetClipTimePitch(dspCore);
                    }

                    // Publish state if changed
                    if (ac)
                    {
                        // Bug 1 fix (setState side): StretchOnly must never
                        // publish a non-zero pitch into TimePitchDSPCore.
                        // If we do, ClipPitchRenderPathCore's internal smoother
                        // stays non-zero, isPitchTransitionActive() returns true,
                        // and renderClipSegment routes through the second pitch
                        // pipeline even though req.state.pitchSemitones was zeroed.
                        const auto contractPlan = SoundEngine::ApexFallbackTimePitchContractCore::makeContractPlan(
                            renderPath == RenderPath::StretchOnly,
                            smoothedClipPitch,
                            clipStretch,
                            tpMode);
                        // Bug 37 fix (setState side): clear voiceTransform when pitch is
                        // zeroed so TimePitchDSPCore::setState never marks the state as
                        // pitch-active due to a stale voiceTransform, avoiding an
                        // isPitchTransitionActive() false-positive on the next block.
                        const auto tpState = SoundEngine::ApexFallbackTimePitchStateCore::makeState(
                            contractPlan,
                            renderPath == RenderPath::StretchOnly,
                            ac->getPreserveFormants(),
                            ac->getFormantSemitones());
                        dspCore.setState(tpState);
                    }

                    const bool isIdentityModernMode = SoundEngine::ApexFallbackTimePitchContractCore::isIdentityModernMode(
                        clipPitch,
                        fineTuneCents,
                        clipStretch,
                        ac ? ac->getFormantSemitones() : 0.0,
                        ac ? ac->getPreserveFormants() : false);

                    const int renderChannels = getClipRenderTarget().getNumChannels();
                    for (int ch = 0; ch < renderChannels; ++ch)
                    {
                        auto* dst = getClipRenderTarget().getWritePointer(ch, bufferStart);
                        int   sch = SoundEngine::ApexFallbackTimePitchContractCore::makeSourceChannel(ch, srcChans);

                        if (isIdentityModernMode)
                        {
                            auto* src = useTunedAudio ? tunedSrc : srcBuf->getReadPointer(sch);
                            for (int s = 0; s < count; ++s)
                            {
                                const auto readPlan = SoundEngine::ApexIdentityFallbackReadPlanCore::makeReadPlan(
                                    engineClipOffset,
                                    s,
                                    srcPerEngineSample,
                                    clipReversed,
                                    sourceStartBound,
                                    sourceEndBound,
                                    srcTotal);
                                if (!readPlan.valid)
                                    continue;

                                const float panGain = SoundEngine::ApexClipOutputMixPlanCore::getPanGainForChannel(
                                    ch,
                                    renderChannels,
                                    clipPanGains.first[s],
                                    clipPanGains.second[s]);
                                float fadeGain = computeFadeGain(readPlan.posInClip, (int) clipTimelineLength,
                                                                 fadeInLength, fadeOutLength,
                                                                 fadeInCurve, fadeOutCurve);
                                dst[s] += SoundEngine::ApexClipGainFadeCore::mixIdentitySample(
                                    src[(int) readPlan.sourceIndex], clipGainRamp_[(size_t)s], panGain, fadeGain);
                            }

                            // This direct-read path advances no DSP cursor. Mark prior continuity
                            // state invalid without erasing map nodes from the realtime thread.
                            renderHistory.setPath(kIdentityDirectRenderPath);
                            continue;
                        }

                        ArrangementEditor::TimePitchRenderRequest req = SoundEngine::ApexFallbackTimePitchRequestCore::makeRequest(
                            useTunedAudio ? tunedSrc : srcBuf->getReadPointer(sch),
                            srcTotal,
                            sourceStartBound,
                            sourceEndBound,
                            scratchBuf_.data(),
                            count,
                            ch,
                            sampleRate_,
                            SoundEngine::ApexFallbackTimePitchContractCore::makeCallerTag(
                                renderPath == RenderPath::StretchOnly,
                                renderPath == RenderPath::Normal,
                                pitchActive,
                                stretchActive));
                        if (ac)
                        {
                            // BUG 1 FIX: StretchOnly and Normal (non-pitch) paths must
                            // NEVER carry a non-zero pitchSemitones into
                            // TimePitchDSPCore::renderClipSegment().
                            //
                            // If pitchSemitones != 0, the dispatcher enters
                            // ClipPitchRenderPathCore which runs a second, completely
                            // separate WSOLA+tape pitch pipeline. That doubles the
                            // pitch processing and produces static / flanging / double-
                            // voice artifacts.
                            //
                            // StretchOnly: pitch should be 0 by definition (only stretch is active).
                            // Normal: pitch is 0 or the mode does not use IndependentPitchCore,
                            //   so TimePitchDSPCore must also NOT apply pitch independently.
                            // In both cases, force pitch to 0 so renderClipSegment takes the
                            // identity / stretch-only code path and never enters
                            // ClipPitchRenderPathCore.
                            const auto contractPlan = SoundEngine::ApexFallbackTimePitchContractCore::makeContractPlan(
                                renderPath == RenderPath::StretchOnly,
                                smoothedClipPitch,
                                clipStretch,
                                tpMode);
                            SoundEngine::ApexFallbackTimePitchRequestCore::applyStateContract(
                                req,
                                contractPlan,
                                ac->getPreserveFormants(),
                                ac->getFormantSemitones());
                        }

                        auto* activeProfile=playlistGraphProfileForTests_;
                        const auto fallbackStart=activeProfile?juce::Time::getHighResolutionTicks():0;
                        dspCore.renderClipSegment(req);
                        if(activeProfile)
                        {
                            const auto elapsed=juce::Time::getHighResolutionTicks()-fallbackStart;
                            ++activeProfile->fallbackCalls;
                            activeProfile->fallbackTicks+=elapsed;
                            activeProfile->fallbackMaxTicks=std::max(activeProfile->fallbackMaxTicks,static_cast<decltype(activeProfile->fallbackMaxTicks)>(elapsed));
                        }

                        // Apply clip gain + fades to scratch, then mix to dst
                        for (int s = 0; s < count; ++s)
                        {
                            const float panGain = SoundEngine::ApexClipOutputMixPlanCore::getPanGainForChannel(
                                ch,
                                renderChannels,
                                clipPanGains.first[s],
                                clipPanGains.second[s]);
                            const auto scratchMixPlan = SoundEngine::ApexFallbackScratchMixPlanCore::makeSamplePlan(
                                scratchBuf_[s],
                                clipGainRamp_[(size_t)s],
                                panGain,
                                engineClipOffset,
                                s);
                            float fadeGain  = computeFadeGain(scratchMixPlan.posInClip, (int)clipTimelineLength,
                                                              fadeInLength, fadeOutLength,
                                                              fadeInCurve, fadeOutCurve);
                            dst[s] += scratchMixPlan.preFadeSample * fadeGain;
                        }

                        const auto renderStatePlan = SoundEngine::ApexClipRenderStateBookkeepingCore::makeCompletedRenderPlan(
                            engineClipOffset,
                            count,
                            processCounter_,
                            tpMode,
                            (int)renderPath);
                        renderHistory.endOffset = renderStatePlan.endOffset;
                        renderHistory.block = renderStatePlan.processBlock;
                        renderHistory.mode = renderStatePlan.mode;
                        renderHistory.cursorValid = true;
                        renderHistory.setPath(renderStatePlan.path);
                    }
                }
                return;
            }
        }

        // Fallback: generate a subtle test tone for clips without audio files
        float freq = 220.f + (float)(clip->getName().hashCode() % 440);
        auto& renderTarget = getClipRenderTarget();
        for (int ch = 0; ch < renderTarget.getNumChannels(); ++ch)
        {
            auto* dst = renderTarget.getWritePointer(ch, bufferStart);
            int fadeInLength = 0;
            int fadeOutLength = 0;
            int fadeInCurve = 0;
            int fadeOutCurve = 0;
            if (auto* ac = dynamic_cast<AudioClip*>(clip))
            {
                fadeInLength = (int) ac->getFadeInLength();
                fadeOutLength = (int) ac->getFadeOutLength();
                fadeInCurve = ac->getFadeInCurve();
                fadeOutCurve = ac->getFadeOutCurve();
            }
            for (int s = 0; s < count; ++s)
            {
                double t = (double)(engineClipOffset + s) / sampleRate_;
                float sample = 0.15f * std::sin(2.0 * juce::MathConstants<double>::pi * freq * t);
                int posInClip = (int)(engineClipOffset + s);
                float fadeGain = 1.0f;

                if (fadeInLength > 0 && posInClip < fadeInLength)
                    fadeGain *= applyClipFadeCurve((float) posInClip / (float) juce::jmax(1, fadeInLength), fadeInCurve);

                const int fadeOutStart = juce::jmax(0, (int) clipTimelineLength - fadeOutLength);
                if (fadeOutLength > 0 && posInClip >= fadeOutStart)
                {
                    const float x = (float) (posInClip - fadeOutStart) / (float) juce::jmax(1, fadeOutLength);
                    fadeGain *= applyClipFadeCurve(juce::jlimit(0.0f, 1.0f, 1.0f - x), fadeOutCurve);
                }

                sample *= fadeGain;
                dst[s] += sample;
            }
        }
    }
};

} // namespace DAW

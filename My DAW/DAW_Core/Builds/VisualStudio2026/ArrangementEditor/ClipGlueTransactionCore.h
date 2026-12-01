#pragma once
#include "ClipGlueOfflineCore.h"
#include "../../../Source/ClipCore/Clip.h"
#include "../../../Source/PluginHostCore/ClipRegionPluginCore.h"
#include "../../../Source/VocalTuneCore/ApexTuneIntegrationCore.h"
#include <set>
#include <functional>

namespace ArrangementEditor::GlueRender
{
    // Message-thread transaction for a verified, already-rendered file.
    // Caller must certify that clip-owned automation, plugins, tuning, playlist
    // state and crossfades are either absent or separately preserved, and must
    // stop transport before publishing. This class does not render those.
    class ClipGlueTransaction
    {
    public:
        struct Original
        {
            DAW::ClipID id;
            juce::ValueTree state;
            DAW::AudioFileManager::CachedAudioHandle audio;
            // Optional edit-only payload. Glue itself still rejects Clip FX.
            std::shared_ptr<const DAW::ClipRegionPluginCore::ClipStateSnapshot> fx;
            juce::ValueTree automation;
            std::shared_ptr<const apex::vocaltune::ApexTuneIntegrationCore::EditSnapshot> tuning;
        };

        // The current static renderer consumes dry cached PCM only. An edit
        // snapshot with attachments must never reach that renderer or the
        // destructive replacement transaction, even through a new caller.
        static bool supportsDryConsolidation(const Original& original)
        {
            return !original.tuning
                && (!original.fx || original.fx->empty())
                && (!original.automation.isValid() || original.automation.getNumChildren() == 0);
        }

        // A committed, current full-source render is required. Bypassed,
        // stale, active or unsupported source transforms remain fail-closed.
        static bool supportsTunedConsolidation(const Original& original)
        {
            if (!original.tuning || !original.audio
                || (original.fx && !original.fx->empty())
                || original.automation.getNumChildren() != 0) return false;
            const auto& t = *original.tuning;
            DAW::AudioClip clip(original.id, "Glue source");
            clip.restoreState(original.state);
            return t.state.analyzed && !t.state.bypassed && t.render.valid()
                && t.cachedRenderVersion == t.state.renderVersion
                && t.state.sourceFile == clip.getSourceFile()
                && t.render.sampleRate == original.audio->sampleRate
                && t.render.audio->size() == static_cast<std::size_t>(original.audio->getBufferRef().getNumSamples())
                && !clip.hasBakedStereoMix() && !clip.isPeakNormalizeActive();
        }

        static std::vector<Original> capture(DAW::ClipManager& clips,
            DAW::AudioFileManager& files, const std::vector<DAW::ClipID>& ids)
        {
            std::vector<Original> result;
            std::set<DAW::ClipID> seen;
            for (const auto& id : ids)
            {
                auto* clip = dynamic_cast<DAW::AudioClip*>(clips.getClip(id));
                auto audio = files.getCachedAudioSnapshot(id);
                if (!clip || !audio || !seen.insert(id).second)
                    return {};
                result.push_back({id, clip->getState().createCopy(), std::move(audio)});
            }
            return result;
        }

        ClipGlueTransaction(DAW::ClipManager& clips, DAW::AudioFileManager& files,
            std::vector<Original> originals, const StagedAudio& staged,
            DAW::AudioFileManager::PreparedAudio prepared,
            apex::vocaltune::ApexTuneIntegrationCore* tuning = nullptr,
            std::function<bool(const DAW::ClipID&)> noExternalEffects = {})
            : clips_(clips), files_(files), originals_(std::move(originals)),
              prepared_(std::move(prepared)), file_(staged.file),
              mergedId_(juce::Uuid().toString()), tuning_(tuning), noExternalEffects_(std::move(noExternalEffects))
        {
            if (!staged.success || !staged.plan.valid() || originals_.size() < 2
                || staged.plan.slices.size() != originals_.size()
                || !prepared_.result.success || !prepared_.decodedSource
                || prepared_.result.numSamples != staged.plan.length
                || !file_.existsAsFile())
                return;
            for (const auto& original : originals_)
                if (!supportsDryConsolidation(original)
                    && (!tuning_ || !supportsTunedConsolidation(original))) return;
            const auto& buffer = prepared_.decodedSource->getBufferRef();
            if (buffer.getNumSamples() != staged.plan.length
                || buffer.getNumChannels() < 1 || buffer.getNumChannels() > 2
                || prepared_.result.sampleRate != prepared_.decodedSource->sampleRate)
                return;

            // Reconstruct metadata from the earliest captured clip, not the
            // order in which the user highlighted the regions.
            const auto first = staged.plan.slices.front().input;
            if (first >= originals_.size()) return;
            DAW::AudioClip original(originals_[first].id, "Original");
            original.restoreState(originals_[first].state);
            std::set<std::size_t> indices;
            for (const auto& s : staged.plan.slices)
            {
                if (s.input >= originals_.size() || !indices.insert(s.input).second)
                    return;
                DAW::AudioClip old(originals_[s.input].id, "Original");
                old.restoreState(originals_[s.input].state);
                if (old.getTrackID() != original.getTrackID()
                    || old.getPlaylistId() != original.getPlaylistId()
                    || old.getStartPosition() < staged.plan.start
                    || old.getStartPosition() - staged.plan.start != s.offset
                    || old.getProcessedTimelineLength() != s.length)
                    return;
            }
            DAW::AudioClip merged(mergedId_, original.getName() + " (Glue)");
            merged.setSourceFile(file_);
            merged.setTrackID(original.getTrackID());
            merged.setPlaylistId(original.getPlaylistId());
            merged.setColor(original.getColor());
            merged.setStartPosition(staged.plan.start);
            merged.setLength(staged.plan.length);
            merged.setSourceOffset(0);
            merged.setSourceStartSample(0);
            merged.setSourceEndSample(staged.plan.length);
            merged.setGain(1.0f);
            merged.setClipPan(0.0f);
            merged.setBakedStereoMix(true);
            merged.setTimeStretch(1.0f);
            merged.setPitchTargetSemitones(0.0f);
            merged.setFadeInLength(0);
            merged.setFadeOutLength(0);
            merged.setMuted(false);
            merged.setSelected(true);
            mergedState_ = merged.getState().createCopy();
        }

        const DAW::ClipID& mergedId() const noexcept { return mergedId_; }
        bool isApplied() const noexcept { return applied_; }
        bool ready() const { return mergedState_.isValid(); }

        // Initial apply and redo share the same stable destination ID.
        bool apply()
        {
            if (applied_ || !ready() || !file_.existsAsFile()
                || !vacant(mergedId_)) return false;
            if (!spanIsClear()) return false;
            for (const auto& o : originals_)
            {
                auto* clip = clips_.getClip(o.id);
                auto audio = files_.getCachedAudioSnapshot(o.id);
                if (!clip || !audio || !o.audio
                    || &audio->getBufferRef() != &o.audio->getBufferRef()
                    || audio->sampleRate != o.audio->sampleRate
                    || !sameEditState(clip->getState(), o.state)
                    || !matchesTuning(o)
                    || (noExternalEffects_ && !noExternalEffects_(o.id)))
                    return false;
            }

            // Publish verified PCM before clipAdded notifies the UI/engine.
            // A replacement must never appear as a source-less visual clip.
            if (!files_.publishPreparedForClip(mergedId_, prepared_).success)
                return false;
            publishedAudio_ = files_.getCachedAudioSnapshot(mergedId_);
            if (!publishedAudio_ || publishedAudio_->getBufferRef().getNumSamples()
                    != prepared_.result.numSamples)
            {
                files_.unloadClip(mergedId_);
                return false;
            }
            auto* merged = clips_.recreateClipFromStateWithId(mergedState_, mergedId_);
            if (!merged)
            {
                files_.unloadClip(mergedId_);
                return false;
            }
            merged->notifyStateRestored();

            std::vector<const Original*> removed;
            for (const auto& o : originals_)
            {
                if (!remove(o.id))
                {
                    for (auto* old : removed) restore(*old);
                    remove(mergedId_);
                    return false;
                }
                removed.push_back(&o);
            }
            // Verify the actual engine transaction, not just listener return
            // values. No original may remain under the merged region.
            bool replaced = clips_.getClip(mergedId_) != nullptr
                && files_.getCachedAudioSnapshot(mergedId_) != nullptr;
            for (const auto& o : originals_)
                replaced = replaced && !clips_.getClip(o.id) && !files_.getCachedAudioSnapshot(o.id);
            if (!replaced)
            {
                remove(mergedId_);
                for (const auto* old : removed)
                    if (!clips_.getClip(old->id)) restore(*old);
                return false;
            }
            applied_ = true;
            return true;
        }

        bool undo()
        {
            const auto mergedAudio = files_.getCachedAudioSnapshot(mergedId_);
            if (!applied_ || !clips_.getClip(mergedId_)
                || !mergedAudio || !publishedAudio_
                || &mergedAudio->getBufferRef() != &publishedAudio_->getBufferRef()
                || mergedAudio->sampleRate != publishedAudio_->sampleRate
                || !sameEditState(clips_.getClip(mergedId_)->getState(), mergedState_)
                || (tuning_ && tuning_->hasEditingState(mergedId_))
                || (noExternalEffects_ && !noExternalEffects_(mergedId_))) return false;
            for (const auto& o : originals_)
                if (!vacant(o.id) || !restoreSpanIsClear(o)) return false;

            std::vector<const Original*> restored;
            for (const auto& o : originals_)
            {
                if (!restore(o))
                {
                    for (auto* old : restored) remove(old->id);
                    return false;
                }
                restored.push_back(&o);
            }
            if (!remove(mergedId_))
            {
                for (auto* old : restored) remove(old->id);
                return false;
            }
            applied_ = false;
            return true;
        }

    private:
        static bool sameEditState(juce::ValueTree current, const juce::ValueTree& original)
        {
            auto expected = original.createCopy();
            current = current.createCopy();
            // Selection is UI focus, not an audio edit. Undo/redo should
            // remain valid after clicking a different clip.
            // Clip.cpp owns its serialization identifiers privately.
            const juce::Identifier selected("selected");
            current.removeProperty(selected, nullptr);
            expected.removeProperty(selected, nullptr);
            return current.isEquivalentTo(expected);
        }

        bool vacant(const DAW::ClipID& id) const
        {
            return !clips_.getClip(id) && !files_.getCachedAudioSnapshot(id)
                && (!tuning_ || !tuning_->hasEditingState(id))
                && (!noExternalEffects_ || noExternalEffects_(id));
        }

        bool spanIsClear() const
        {
            DAW::AudioClip merged(mergedId_, "Glue span");
            merged.restoreState(mergedState_);
            const auto start = merged.getStartPosition();
            const auto end = start + merged.getLength();
            for (auto* other : clips_.getAllClips())
            {
                if (!other || other->getTrackID() != merged.getTrackID()
                    || other->getPlaylistId() != merged.getPlaylistId()) continue;
                bool selected = false;
                for (const auto& o : originals_) if (o.id == other->getID()) { selected = true; break; }
                if (selected) continue;
                auto length = other->getLength();
                if (auto* ac = dynamic_cast<DAW::AudioClip*>(other)) length = ac->getProcessedTimelineLength();
                const auto position = other->getStartPosition();
                if (position < 0 || length <= 0 || position > std::numeric_limits<std::int64_t>::max() - length
                    || (position < end && position + length > start)) return false;
            }
            return true;
        }

        // Undo is just as destructive as apply: never restore into material
        // introduced after Glue, even while this playlist is not audible.
        bool restoreSpanIsClear(const Original& original) const
        {
            DAW::AudioClip shape(original.id,"Glue undo span");
            shape.restoreState(original.state);
            const auto start=shape.getStartPosition();
            const auto length=shape.getProcessedTimelineLength();
            if (start<0 || length<=0 || start>std::numeric_limits<int64_t>::max()-length)
                return false;
            for(auto* other:clips_.getClipsOnTrack(shape.getTrackID()))
            {
                if(!other || other->getID()==mergedId_ || other->getPlaylistId()!=shape.getPlaylistId())
                    continue;
                const auto* audio=dynamic_cast<const DAW::AudioClip*>(other);
                const auto first=other->getStartPosition();
                const auto span=audio?audio->getProcessedTimelineLength():other->getLength();
                if(first<0 || span<=0 || first>std::numeric_limits<int64_t>::max()-span
                    || (first<start+length && first+span>start)) return false;
            }
            return true;
        }

        bool matchesTuning(const Original& original) const
        {
            if (original.tuning)
                return tuning_ && tuning_->matchesEditSnapshot(original.id, *original.tuning);
            return !tuning_ || !tuning_->hasEditingState(original.id);
        }

        bool remove(const DAW::ClipID& id)
        {
            if (!clips_.deleteClip(id)) return false;
            if (files_.getCachedAudioSnapshot(id)) files_.unloadClip(id);
            if (tuning_) tuning_->onClipDeleted(id);
            return true;
        }

        bool restore(const Original& o)
        {
            auto* clip = clips_.recreateClipFromStateWithId(o.state, o.id);
            if (!clip) return false;
            files_.shareSnapshotForClip(o.audio, o.id);
            const auto restored=files_.getCachedAudioSnapshot(o.id);
            if (!restored || !o.audio || &restored->getBufferRef()!=&o.audio->getBufferRef()
                || restored->sampleRate!=o.audio->sampleRate)
            {
                remove(o.id);
                return false;
            }
            if (o.tuning && (!tuning_ || !tuning_->restoreEditSnapshot(o.id, *o.tuning)))
            {
                remove(o.id);
                return false;
            }
            clip->notifyStateRestored();
            return true;
        }

        DAW::ClipManager& clips_;
        DAW::AudioFileManager& files_;
        std::vector<Original> originals_;
        DAW::AudioFileManager::PreparedAudio prepared_;
        DAW::AudioFileManager::CachedAudioHandle publishedAudio_;
        juce::File file_;
        DAW::ClipID mergedId_;
        juce::ValueTree mergedState_;
        apex::vocaltune::ApexTuneIntegrationCore* tuning_ = nullptr;
        std::function<bool(const DAW::ClipID&)> noExternalEffects_;
        bool applied_ = false;
    };
}

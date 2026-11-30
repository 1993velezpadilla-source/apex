#pragma once
#include "ClipGlueOfflineCore.h"
#include "../../../Source/ClipCore/Clip.h"
#include "../../../Source/PluginHostCore/ClipRegionPluginCore.h"
#include "../../../Source/VocalTuneCore/ApexTuneIntegrationCore.h"
#include <set>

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
            DAW::AudioFileManager::PreparedAudio prepared)
            : clips_(clips), files_(files), originals_(std::move(originals)),
              prepared_(std::move(prepared)), file_(staged.file),
              mergedId_(juce::Uuid().toString())
        {
            if (!staged.success || !staged.plan.valid() || originals_.size() < 2
                || staged.plan.slices.size() != originals_.size()
                || !prepared_.result.success || !prepared_.decodedSource
                || prepared_.result.numSamples != staged.plan.length
                || !file_.existsAsFile())
                return;
            for (const auto& original : originals_)
                if (!supportsDryConsolidation(original)) return;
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
                || clips_.getClip(mergedId_)) return false;
            for (const auto& o : originals_)
            {
                auto* clip = clips_.getClip(o.id);
                auto audio = files_.getCachedAudioSnapshot(o.id);
                if (!clip || !audio || !o.audio
                    || &audio->getBufferRef() != &o.audio->getBufferRef()
                    || audio->sampleRate != o.audio->sampleRate
                    || !sameEditState(clip->getState(), o.state))
                    return false;
            }

            // Publish the replacement before removing anything. All calls
            // execute on the message thread with playback stopped.
            auto* merged = clips_.recreateClipFromStateWithId(mergedState_, mergedId_);
            if (!merged) return false;
            if (!files_.publishPreparedForClip(mergedId_, prepared_).success)
            {
                remove(mergedId_);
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
            applied_ = true;
            return true;
        }

        bool undo()
        {
            if (!applied_ || !clips_.getClip(mergedId_)) return false;
            for (const auto& o : originals_)
                if (clips_.getClip(o.id)) return false;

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

        bool remove(const DAW::ClipID& id)
        {
            if (!clips_.deleteClip(id)) return false;
            if (files_.getCachedAudioSnapshot(id)) files_.unloadClip(id);
            return true;
        }

        bool restore(const Original& o)
        {
            auto* clip = clips_.recreateClipFromStateWithId(o.state, o.id);
            if (!clip) return false;
            files_.shareSnapshotForClip(o.audio, o.id);
            clip->notifyStateRestored();
            return true;
        }

        DAW::ClipManager& clips_;
        DAW::AudioFileManager& files_;
        std::vector<Original> originals_;
        DAW::AudioFileManager::PreparedAudio prepared_;
        juce::File file_;
        DAW::ClipID mergedId_;
        juce::ValueTree mergedState_;
        bool applied_ = false;
    };
}

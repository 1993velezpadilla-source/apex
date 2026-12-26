#pragma once
#include <JuceHeader.h>
#include <vector>
#include <set>
#include "Command.h"
#include "../ClipCore/Clip.h"
#include "../AudioEngineCore/AudioFileManager.h"
#include "../TrackCore/TrackPlaylistCompCore.h"

namespace DAW {

/**
 * RecordAudioTakeCommand — undoable recorded audio take(s).
 *
 * Pushed AFTER RecordingClipFinalizerCore has already created the clips
 * (alreadyApplied semantics: the first execute() is a no-op).
 *
 * Undo removes the take clips from the timeline but NEVER deletes the
 * recorded WAV from disk — the same non-destructive model as Pro Tools /
 * Logic / Live. Redo recreates the clips from their captured state and
 * reloads the audio (fast path: AudioFileManager caches decoded sources).
 *
 * Stable ClipIDs survive Undo/Redo; every member is checked before replay.
 */
class RecordAudioTakeCommand : public Command
{
public:
	struct Take
	{
		juce::ValueTree state;      // full AudioClip state (post-recording)
		juce::File      sourceFile; // recorded WAV on disk
		ClipID          currentId;  // stable recorded clip identity
	};

    struct PlaylistChange
    {
        TrackID trackId;
        juce::ValueTree before, after;
    };

    RecordAudioTakeCommand(ClipManager& clips, AudioFileManager* audioFiles,
                           std::vector<Take> takes,
                           TrackManager* tracks = nullptr,
                           std::vector<PlaylistChange> playlistChanges = {})
        : clips_(clips), audioFiles_(audioFiles), takes_(std::move(takes)),
          tracks_(tracks), playlistChanges_(std::move(playlistChanges)) {}

	juce::String getDescription() const override
	{
		return takes_.size() > 1 ? "Record Audio Takes" : "Record Audio Take";
	}
	juce::String getCategory() const override { return "Record"; }

    void execute() override { (void)tryExecute(); }
    void undo() override { (void)tryUndo(); }

    bool tryExecute() override
    {
        if (!hasExecuted_) { hasExecuted_=true; applied_=true; return true; }
        if(applied_ || !preflightPlaylists(false)) return false;
        std::set<ClipID> unique;
        std::vector<AudioFileManager::PreparedAudio> prepared;
        prepared.reserve(takes_.size());
        for(const auto& t:takes_)
        {
            if(t.currentId.isEmpty() || !unique.insert(t.currentId).second
                || clips_.getClip(t.currentId) || !t.state.isValid()
                || (tracks_ && !tracks_->getTrack(t.state.getProperty("trackID").toString())))
                return false;
            if(audioFiles_)
            {
                if(!t.sourceFile.existsAsFile() || audioFiles_->hasAudio(t.currentId)) return false;
                auto audio=audioFiles_->prepareAudioFile(t.sourceFile,true); // Restore waveform as on first load.
                const auto end=(juce::int64)t.state.getProperty("sourceEndSample",juce::int64(0));
                if(!audio.result.success || audio.result.numSamples<end) return false;
                prepared.push_back(std::move(audio));
            }
        }
        restorePlaylists(true);
        std::vector<ClipID> created;
        for(size_t i=0;i<takes_.size();++i)
        {
            const auto& t=takes_[i];
            auto* clip=clips_.recreateClipFromStateWithId(t.state,t.currentId);
            if(clip) created.push_back(t.currentId);
            if(!clip || (audioFiles_ && !audioFiles_->publishPreparedForClip(t.currentId,prepared[i]).success))
            {
                for(const auto& id:created)
                {
                    clips_.deleteClip(id);
                    if(audioFiles_) audioFiles_->unloadClip(id);
                }
                restorePlaylists(false);
                publishVisibility();
                return false;
            }
            if(tracks_)
                if(auto* track=tracks_->getTrack(clip->getTrackID()))
                    clip->setPlaylistAudible(clip->getPlaylistId()==track->getPlaybackPlaylistId());
            clip->notifyStateRestored();
        }
        applied_=true;
        publishVisibility();
        return true;
    }

    bool tryUndo() override
    {
        if(!applied_ || !preflightPlaylists(true)) return false;
        std::set<ClipID> unique;
        // Reject missing or conflicting members before deleting anything.
        for(const auto& t:takes_)
        {
            auto* clip=dynamic_cast<AudioClip*>(clips_.getClip(t.currentId));
            if(!clip || !unique.insert(t.currentId).second
                || clip->getTrackID()!=t.state.getProperty("trackID").toString()
                || clip->getSourceFile()!=t.sourceFile
                || clip->getPlaylistId()!=t.state.getProperty("playlistId","main").toString())
                return false;
        }
        for(const auto& t:takes_)
        {
            clips_.deleteClip(t.currentId);
            if(audioFiles_) audioFiles_->unloadClip(t.currentId);
        }
        restorePlaylists(false);
        applied_=false;
        publishVisibility();
        return true;
    }

private:
    bool preflightPlaylists(bool applied) const
    {
        if(!tracks_) return playlistChanges_.empty();
        for(const auto& change:playlistChanges_)
        {
            const auto* track=tracks_->getTrack(change.trackId);
            if(!track || !track->getPlaylistState().isEquivalentTo(
                applied?change.after:change.before)) return false;
        }
        return true;
    }

    void restorePlaylists(bool redo)
    {
        if(tracks_ == nullptr) return;
        for(const auto& change:playlistChanges_)
            if(auto* track=tracks_->getTrack(change.trackId))
                track->restorePlaylistState(redo?change.after:change.before);
    }

    void publishVisibility()
    {
        if (tracks_ != nullptr)
            TrackPlaylistCompCore::publishPlaybackVisibility(*tracks_, clips_);
    }

    ClipManager& clips_;
    AudioFileManager* audioFiles_;
    std::vector<Take> takes_;
    TrackManager* tracks_ = nullptr;
    std::vector<PlaylistChange> playlistChanges_;
    bool hasExecuted_ = false;
    bool applied_ = false;
};

/**
 * RecordMidiTakeCommand — undoable recorded MIDI take(s).
 *
 * Two shapes, matching how major DAWs treat MIDI record passes:
 *  - isNewClip: the take created a fresh clip → undo deletes it,
 *    redo recreates it from the captured post-state.
 *  - !isNewClip: the take recorded INTO an existing clip → undo/redo swap
 *    the clip's full state (piano-roll notes, length, tempo context).
 */
class RecordMidiTakeCommand : public Command
{
public:
	struct Take
	{
		bool            isNewClip = false;
		juce::ValueTree preState;   // existing-clip takes only
		juce::ValueTree postState;  // full state after recording
		ClipID          currentId;  // live clip id — updated across redo cycles
	};

	RecordMidiTakeCommand(ClipManager& clips, std::vector<Take> takes)
		: clips_(clips), takes_(std::move(takes)) {}

	juce::String getDescription() const override { return "Record MIDI Take"; }
	juce::String getCategory() const override { return "Record"; }

	void execute() override
	{
		if (!hasExecuted_) { hasExecuted_ = true; return; }

		for (auto& t : takes_)
		{
			if (t.isNewClip)
			{
				if (auto* clip = clips_.recreateClipFromState(t.postState))
					t.currentId = clip->getID();
			}
			else if (auto* clip = clips_.getClip(t.currentId))
			{
				clip->restoreState(t.postState);
				clip->notifyStateRestored();
			}
		}
	}

	void undo() override
	{
		for (auto& t : takes_)
		{
			if (t.isNewClip)
			{
				clips_.deleteClip(t.currentId);
			}
			else if (auto* clip = clips_.getClip(t.currentId))
			{
				clip->restoreState(t.preState);
				clip->notifyStateRestored();
			}
		}
	}

private:
	ClipManager&      clips_;
	std::vector<Take> takes_;
	bool              hasExecuted_ = false;
};

} // namespace DAW

#pragma once
#include <JuceHeader.h>
#include <cmath>
#include <limits>
#include "../UtilityCore/Types.h"
#include "../ClipCore/Clip.h"
#include "../ClipCore/ClipColourDefaults.h"
#include "../TrackCore/Track.h"
#include "../AudioEngineCore/AudioFileManager.h"

namespace DAW {

/** Converts a completed recording WAV into an AudioClip on the timeline. */
class RecordingClipFinalizerCore
{
public:
    struct FinalizeRequest
    {
        TrackID           trackId;
        SamplePosition    startPosition  = 0;
        int               samplesWritten = 0;
        double            sampleRate     = 44100.0;
        // Optional pass window into a full loop-recording WAV.
        bool              sourceWindowEnabled = false;
        juce::int64       sourceStartSample = 0;
        juce::int64       sourceEndSample = 0;
        juce::String      playlistId;
        ClipID            shareExistingAudioClipId;
        bool              autoLoopPlaylists = false;
        // Frozen at recording start so changing the menu cannot alter a take
        // while disk flush/finalization is in progress.
        bool              autoTakePlaylists = false;
        SamplePosition    loopStart = 0, loopEnd = 0;
        juce::File        outputFile;
        ClipManager*      clipManager    = nullptr;
        TrackManager*     trackManager   = nullptr;
        AudioFileManager* audioFiles     = nullptr;
    };

    // Call only after the writer has stopped and finalized the WAV header.
    // The disk is authoritative, including zero or stale callback counters.
    static int verifiedFrameCount(const juce::File& file, double expectedRate)
    {
        juce::WavAudioFormat format;
        auto stream=file.createInputStream();
        if(!stream) return 0;
        auto reader=std::unique_ptr<juce::AudioFormatReader>(
            format.createReaderFor(stream.release(),true));
        if(!reader || reader->lengthInSamples<=0
            || reader->lengthInSamples>std::numeric_limits<int>::max()
            || !std::isfinite(expectedRate) || expectedRate<=0
            || std::abs(reader->sampleRate-expectedRate)>0.01) return 0;
        return (int)reader->lengthInSamples;
    }

    static AudioClip* finalize(const FinalizeRequest& req)
    {
        logAlways("[APEX-DIAG-CRASH] finalize ENTER track=" + req.trackId
            + " samplesWritten=" + juce::String(req.samplesWritten)
            + " sampleRate=" + juce::String(req.sampleRate)
            + " fileExists=" + juce::String(req.outputFile.existsAsFile() ? 1 : 0));

        if (req.clipManager == nullptr) return nullptr;
        if (req.audioFiles == nullptr) return nullptr;

        const auto frames=verifiedFrameCount(req.outputFile,req.sampleRate);
        if(frames<=0)
        {
            logAlways("[REC] Invalid or empty WAV; preserving file: "+req.outputFile.getFullPathName());
            return nullptr;
        }
        if(req.trackManager && !req.trackManager->getTrack(req.trackId))
        {
            logAlways("[REC] Track no longer exists; preserving WAV: "+req.outputFile.getFullPathName());
            return nullptr;
        }
        const auto sourceBegin=req.sourceWindowEnabled ? req.sourceStartSample : juce::int64(0);
        const auto sourceEnd=req.sourceWindowEnabled ? req.sourceEndSample : juce::int64(frames);
        if(sourceBegin<0 || sourceEnd<=sourceBegin || sourceEnd>frames
            || (req.sourceWindowEnabled && sourceEnd-sourceBegin!=req.samplesWritten))
        {
            logAlways("[REC] Invalid recording source window; preserving WAV: "+req.outputFile.getFullPathName());
            return nullptr;
        }
        const auto clipLen=(SamplePosition)(sourceEnd-sourceBegin);

        juce::ValueTree state("AudioClip");
        state.setProperty("name", req.outputFile.getFileNameWithoutExtension(), nullptr);
        state.setProperty("type", (int) ClipType::Audio, nullptr);
        state.setProperty("trackID", req.trackId, nullptr);
        // Recording always writes to the displayed Main playlist; earlier
        // takes remain in their lanes and in the persisted ClipManager.
        if (req.playlistId.isNotEmpty())
            state.setProperty("playlistId", req.playlistId, nullptr);
        else if (req.trackManager != nullptr)
            if (auto* track = req.trackManager->getTrack(req.trackId))
                state.setProperty("playlistId", track->getMainPlaylistId(), nullptr);
        state.setProperty("startPosition", (juce::int64) req.startPosition, nullptr);
        state.setProperty("length", (juce::int64) clipLen, nullptr);
        state.setProperty("sourceOffset", sourceBegin, nullptr);
        state.setProperty("sourceStartSample", sourceBegin, nullptr);
        state.setProperty("sourceEndSample", sourceEnd, nullptr);
        state.setProperty("sourceFile", req.outputFile.getFullPathName(), nullptr);
        state.setProperty("gain", 1.0f, nullptr);

        SamplePosition fadeLen =
            (SamplePosition) std::lround(juce::jmax(1.0, req.sampleRate) * 0.005);
        fadeLen = juce::jmin(fadeLen, clipLen / 2);
        fadeLen = juce::jmax((SamplePosition) 1, fadeLen);

        logAlways("[APEX-DIAG-CRASH] finalize sizes clipLen=" + juce::String((juce::int64) clipLen)
            + " fadeLen=" + juce::String((juce::int64) fadeLen));

        state.setProperty("fadeInLength",  (juce::int64) fadeLen, nullptr);
        state.setProperty("fadeOutLength", (juce::int64) fadeLen, nullptr);
        state.setProperty("fadeInCurve",   3, nullptr);
        state.setProperty("fadeOutCurve",  3, nullptr);

        // VIOLET GALAXY VOID default: recorded clips must carry the centralized
        // default colour. restoreState() falls back to grey when "color" is
        // absent, so write the default explicitly here (single source of truth
        // lives in ClipColourDefaults).
        state.setProperty("color", ClipColourDefaults::defaultAudioClipColour().toString(), nullptr);

        auto* clip = dynamic_cast<AudioClip*>(req.clipManager->recreateClipFromState(state));
        if (clip == nullptr) return nullptr;

        // During an audition, the currently SOLOED alternate (not Main) is
        // the only playlist that may play. A freshly finalized recording
        // must never leak into the graph because Clip::restoreState defaults
        // its presentation gate to true for legacy project compatibility.
        if (req.trackManager != nullptr)
            if (auto* track = req.trackManager->getTrack(req.trackId))
                clip->setPlaylistAudible(clip->getPlaylistId() == track->getPlaybackPlaylistId());

        logAlways("[APEX-DIAG-CRASH] finalize pre-loadForClip clipId=" + clip->getID()
            + " file=" + req.outputFile.getFullPathName());
        if (req.shareExistingAudioClipId.isNotEmpty()
            && req.audioFiles->hasAudio(req.shareExistingAudioClipId))
            req.audioFiles->shareForClip(req.shareExistingAudioClipId, clip->getID());
        else
            req.audioFiles->loadForClip(clip->getID(), req.outputFile);

        if(!req.audioFiles->hasAudio(clip->getID()))
        {
            const auto failedId=clip->getID();
            req.audioFiles->unloadClip(failedId);
            req.clipManager->deleteClip(failedId);
            logAlways("[REC] Decode failed; preserving WAV: "+req.outputFile.getFullPathName());
            return nullptr;
        }
        logAlways("[APEX-DIAG-CRASH] finalize RETURN clipId=" + clip->getID());

        return clip;
    }

private:
    static void logAlways(const juce::String& message)
    {
        juce::Logger::writeToLog(message);
    }
};

} // namespace DAW

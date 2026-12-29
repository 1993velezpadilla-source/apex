#pragma once
#include "../AudioEngineCore/TrackFreezeEdits.h"
#include <JuceHeader.h>
#include "../UtilityCore/Types.h"
#include "../UICore/ForensicAuditWindow.h"
#include "../StepSequencerCore/StepSequencerTypes.h"
#include "../SoundEngineCore/ApexClipCrossfadeCore.h"
#include "../SoundEngineCore/ApexClipGainFadeCore.h"
#include <atomic>
#include <cmath>
#include <cstring>
#include <functional>
#include "../../Builds/VisualStudio2026/ArrangementEditor/TimePitchQualityCore.h"

namespace DAW {

namespace PitchWriteAudit
{
    inline std::atomic<bool> playbackActive { false };
    inline thread_local const char* currentSource = "Unknown";

    struct ScopedSource
    {
        explicit ScopedSource(const char* source) noexcept
            : previous(currentSource)
        {
            currentSource = source;
        }

        ~ScopedSource() noexcept
        {
            currentSource = previous;
        }

    private:
        const char* previous;
    };
}

namespace TimePitchModeIds
{
    static constexpr int Resample        = 0;
    static constexpr int Stretch         = 1;
    static constexpr int PitchOnly       = 2;
    static constexpr int Vocal           = 3;
    static constexpr int Percussion      = 4;
    static constexpr int Texture         = 5;
    static constexpr int OfflineHQ       = 6;
    static constexpr int MaxMode         = OfflineHQ;
    // Default to PitchOnly (2): the clip-properties pitch/fine-tune controls
    // must shift pitch without changing duration. Resample (0) couples pitch
    // and time (tape/DJ varispeed) and is selected explicitly by the tape
    // presets. PitchOnly with pitch=0 is identity, so imported/recorded clips
    // are not automatically time-stretched (the original reason Resample was
    // chosen as the default).
    static constexpr int DefaultUserMode = PitchOnly;
}

// Clip types
enum class ClipType
{
    Audio,
    MIDI,
    Automation,
    Pattern
};

// Forward declaration
class MidiClip;
class PatternClip;

// Base clip class - pure data model
class Clip
{
public:
    Clip(const ClipID& id, const juce::String& name, ClipType type);
    virtual ~Clip();
    
    // Identity
    ClipID getID() const { return id_; }
    juce::String getName() const { return name_; }
    void setName(const juce::String& newName);
    
    ClipType getType() const { return type_; }
    
    // Position (in samples)
    SamplePosition getStartPosition() const { return startPosition_; }
    void setStartPosition(SamplePosition pos);
    
    SamplePosition getLength() const { return length_; }
    void setLength(SamplePosition len);
    
    SamplePosition getEndPosition() const { return startPosition_ + length_; }
    
    // Track association
    TrackID getTrackID() const { return trackID_; }
    bool belongsToTrack(const TrackID& track) const noexcept { return trackID_ == track; }
    void setTrackID(const TrackID& id);
    
    // Visual properties
    juce::Colour getColor() const { return color_; }
    void setColor(const juce::Colour& newColor);
    
    bool isSelected() const { return selected_; }
    void setSelected(bool shouldBeSelected);
    
    bool isMuted() const { return muted_; }
    void setMuted(bool shouldBeMuted);
    
    // Offset within source file (for audio clips)
    SamplePosition getSourceOffset() const { return sourceOffset_; }
    void setSourceOffset(SamplePosition offset);
    
    // Playlist assignment survives sessions. RT only reads the atomic visibility
    // flag, never a mutable String or a project-structure lock.
    juce::String getPlaylistId() const { return playlistId_; }
    void setPlaylistId(const juce::String& id)
    {
        playlistId_ = id.isEmpty() ? juce::String("main") : id;
        notifyPropertyChanged();
    }
    bool isPlaylistAudible() const noexcept
    {
        return playlistAudible_.load(std::memory_order_acquire);
    }
    void setPlaylistAudible(bool visible) noexcept
    {
        if (playlistAudible_.exchange(visible, std::memory_order_acq_rel) != visible)
            TrackFreezeEdits::touch(trackID_);
    }

    // Serialization
    virtual juce::ValueTree getState() const;
    virtual void restoreState(const juce::ValueTree& state);

    /** Fire clipPropertyChanged after an external restoreState() so UI
     *  mirrors (timeline, mixer, editors) refresh. Used by undo/redo. */
    void notifyStateRestored() { notifyPropertyChanged(); }

    // Listener interface
    class Listener
    {
    public:
        virtual ~Listener() = default;
        virtual void clipPropertyChanged(Clip* clip) {}
    };
    
    void addListener(Listener* listener);
    void removeListener(Listener* listener);
    
protected:
    void notifyPropertyChanged();
    
private:
    ClipID id_;
    juce::String name_;
    ClipType type_;
    SamplePosition startPosition_{0};
    SamplePosition length_{44100}; // Inert pre-construction placeholder (1 s @44.1k, legacy).
                                   // Real creation paths set an explicit rate-derived length;
                                   // MIDI clips default to 8 s at the engine rate.
    TrackID trackID_;
    juce::Colour color_;
    bool selected_{false};
    bool muted_{false};
    juce::String playlistId_ { "main" };
    std::atomic<bool> playlistAudible_ { true };
    SamplePosition sourceOffset_{0};
    
    juce::ListenerList<Listener> listeners_;
    
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(Clip)
};

// Audio clip - references audio file
class AudioClip : public Clip
{
public:
    AudioClip(const ClipID& id, const juce::String& name);
    ~AudioClip() override;
    
    // Audio file
    juce::File getSourceFile() const { return sourceFile_; }
    void setSourceFile(const juce::File& file, bool printedVocalTune = false);
    // A printed take keeps the live tuner's unity onset, including after a split.
    // This is independent of baked stereo pan or user-authored clip fades.
    bool hasPrintedVocalTune() const noexcept { return printedVocalTune_.load(std::memory_order_relaxed); }

    // Peak Normalize is an audio-cache transform, so its desired state and
    // exact source range must live on the clip model and survive project reload.
    bool isPeakNormalizeActive() const noexcept { return peakNormalizeActive_; }
    SamplePosition getPeakNormalizeStartSample() const noexcept { return peakNormalizeStartSample_; }
    SamplePosition getPeakNormalizeEndSample() const noexcept { return peakNormalizeEndSample_; }
    float getPeakNormalizeTargetDb() const noexcept { return peakNormalizeTargetDb_; }
    void setPeakNormalizeState(bool active,
                               SamplePosition startSample = 0,
                               SamplePosition endSample = 0,
                               float targetDb = 0.0f);

    // Gain
    // Consolidated stereo already contains the source clip gain and pan.
    // Persist this playback contract through split, duplication and reload.
    bool hasBakedStereoMix() const noexcept { return bakedStereoMix_.load(std::memory_order_relaxed); }
    void setBakedStereoMix(bool baked) noexcept
    {
        bakedStereoMix_.store(baked, std::memory_order_relaxed);
        notifyPropertyChanged();
    }

    float getGain() const { return gain_; }
    void setGain(float newGain);

    float getClipPan() const { return clipPan_.load(std::memory_order_relaxed); }
    void  setClipPan(float newPan)
    {
        clipPan_.store(juce::jlimit(-1.0f, 1.0f, newPan), std::memory_order_relaxed);
        notifyPropertyChanged();
    }

    bool isReversed() const noexcept { return reversed_; }
    void setReversed(bool shouldBeReversed)
    {
        if (reversed_ == shouldBeReversed)
            return;
        reversed_ = shouldBeReversed;
        notifyPropertyChanged();
    }

    // Pitch shift in semitones (-36..+36 UI)
    //
    // Threading contract:
    //   UI thread  → setPitchTargetFromUI() ONLY. No notify, no DSP reset.
    //   Audio thread → getPitch() reads atomic. Safe at any time.
    //   Serialization → getState()/restoreState() use pitch_ staging field.

    // Audio-thread-safe read of the current pitch target.
    float getPitch() const noexcept
    {
        return pitchTargetSemitones_.load(std::memory_order_relaxed);
    }

    // Alias kept for call-site compatibility. Writes atomic only — no notify.
    float getPitchTargetSemitones() const noexcept
    {
        return pitchTargetSemitones_.load(std::memory_order_relaxed);
    }

    // UI thread: write pitch target. Thread-safe. No notifyPropertyChanged.
    // No DSP reset. Audio thread picks up the new target on next renderClip().
    void setPitchTargetFromUI(float semitones) noexcept
    {
        const float clamped = juce::jlimit(-36.f, 36.f, semitones);
        if (pitchTargetSemitones_.exchange(clamped, std::memory_order_relaxed) != clamped)
            TrackFreezeEdits::touch(getTrackID());
        DBG("[PITCH UI TARGET] " << clamped);
    }

    // Legacy name kept so existing call sites compile without changes.
    // Redirects to setPitchTargetFromUI — does NOT call notifyPropertyChanged.
    void setPitchTargetSemitones(float semitones) noexcept
    {
        setPitchTargetFromUI(semitones);
    }

    // Must only be called from the audio engine, never from the message thread.
    // Writes the atomic target; PitchSmootherCore in AudioEngine will smooth
    // toward it on the next renderClip() call.
    void applyPitchOnAudioThread_DoNotCallFromUI(float semitones) noexcept
    {
        jassert(!juce::MessageManager::existsAndIsCurrentThread());
        const float clamped = juce::jlimit(-36.f, 36.f, semitones);
        pitchTargetSemitones_.store(clamped, std::memory_order_relaxed);
        DBG("[PITCH AUDIO TARGET (direct)] " << clamped);
    }

    // Time stretch ratio (0.1..4.0, 1.0 = original speed)
    float getTimeStretch() const { return timeStretch_.load(std::memory_order_relaxed); }
    void  setTimeStretch(float ratio)
    {
        // Stack backtrace removed — getStackBacktrace() is a blocking OS symbol
        // resolution call (SymGetLineFromAddr64 on Windows). Calling it on every
        // knob drag event blocked the message thread long enough to starve the
        // audio callback, causing dropouts and xruns during UI interaction.
        FORENSIC_LOG("[FORENSIC TRAP setTimeStretch] value=" << juce::String(ratio));
        const auto clamped = juce::jlimit(0.1f, 4.f, ratio);
        if (std::abs(timeStretch_.load(std::memory_order_relaxed) - clamped) <= 0.0001f)
            return;

        timeStretch_.store(clamped, std::memory_order_relaxed);
        notifyPropertyChanged();
    }

    // Fine tune in cents (-100..+100).  100 cents = 1 semitone.
    float getFineTuneCents() const { return fineTuneCents_.load(std::memory_order_relaxed); }
    float getClipFineTune() const { return getFineTuneCents(); }
    void  setFineTuneCents(float cents)
    {
        const auto clamped = juce::jlimit(-100.f, 100.f, cents);
        if (std::abs(fineTuneCents_.load(std::memory_order_relaxed) - clamped) <= 0.0001f)
            return;

        fineTuneCents_.store(clamped, std::memory_order_relaxed);
        notifyPropertyChanged();
    }
    void setClipFineTune(float cents) { setFineTuneCents(cents); }

    // Formant shift in semitones (-12..+12).  0 = no shift.
    float getFormantSemitones() const { return formantSemitones_.load(std::memory_order_relaxed); }
    void  setFormantSemitones(float st)
    {
        formantSemitones_.store(juce::jlimit(-12.f, 12.f, st), std::memory_order_relaxed);
        notifyPropertyChanged();
    }

    // Whether to preserve vocal formants when pitch-shifting.
    bool getPreserveFormants() const { return preserveFormants_.load(std::memory_order_relaxed); }
    void setPreserveFormants(bool v) { preserveFormants_.store(v, std::memory_order_relaxed); notifyPropertyChanged(); }

    // Pitch/time mode.
    // 0=Resample 1=Stretch 2=PitchOnly 3=Vocal 4=Percussion 5=Texture 6=OfflineHQ
    int  getTimePitchMode() const { return timePitchMode_.load(std::memory_order_relaxed); }
    void setTimePitchMode(int mode)
    {
        // Stack backtrace removed — same reason as setTimeStretch above.
        FORENSIC_LOG("[FORENSIC TRAP setTimePitchMode] value=" << juce::String(mode));
        const auto clamped = juce::jlimit(TimePitchModeIds::Resample, TimePitchModeIds::MaxMode, mode);
        if (timePitchMode_.load(std::memory_order_relaxed) == clamped)
            return;

        timePitchMode_.store(clamped, std::memory_order_relaxed);
        notifyPropertyChanged();
    }

    bool getTransientLock() const noexcept { return transientLock_.load(std::memory_order_relaxed); }
    void setTransientLock(bool enabled) { transientLock_.store(enabled, std::memory_order_relaxed); notifyPropertyChanged(); }

    int getTimePitchQuality() const noexcept { return timePitchQuality_.load(std::memory_order_relaxed); }
    void setTimePitchQuality(int quality)
    {
        timePitchQuality_.store(juce::jlimit(0, 4, quality), std::memory_order_relaxed);
        notifyPropertyChanged();
    }

    SamplePosition getProcessedTimelineLength() const
    {
        // Pitch NEVER affects timeline length. Stretch is the only modifier.
        // Removing pitch from this formula was the fix for clip visually
        // stretching/shrinking when the pitch knob moved.
        const auto baseLen        = juce::jmax((SamplePosition) 1, getLength());
        const double stretchRatio = juce::jmax(0.01, (double) timeStretch_.load(std::memory_order_relaxed));

        return (SamplePosition) juce::jmax<int64_t>(1,
            (int64_t) std::llround((double) baseLen * stretchRatio));
    }

    bool isDurationPreservingPitchMode() const noexcept
    {
        const int mode = timePitchMode_.load(std::memory_order_relaxed);
        return mode == TimePitchModeIds::PitchOnly
            || mode == TimePitchModeIds::Vocal
            || mode == TimePitchModeIds::OfflineHQ;
    }

    // Source sample bounds (in source-file samples).
    // Used by renderClip() for slip/split correctness.
    int64_t getSourceStartSample() const  { return sourceStartSample_; }
    void    setSourceStartSample(int64_t s)
    {
        // Stack backtrace removed — getStackBacktrace() is a blocking OS symbol
        // resolution call (Bug 52). Calling it here blocked the message thread
        // on every clip split and slip operation.
        DBG("[FORENSIC TRAP setSourceStartSample] value=" << s);
        sourceStartSample_ = juce::jmax((int64_t)0, s);
    }
    int64_t getSourceEndSample() const    { return sourceEndSample_; }
    void    setSourceEndSample(int64_t s)
    {
        // Stack backtrace removed — same reason as setSourceStartSample (Bug 52).
        DBG("[FORENSIC TRAP setSourceEndSample] value=" << s);
        sourceEndSample_ = s;
    }

    // Fade in/out lengths (in samples)
    SamplePosition getFadeInLength() const { return fadeInLength_; }
    void setFadeInLength(SamplePosition length);

    SamplePosition getFadeOutLength() const { return fadeOutLength_; }
    void setFadeOutLength(SamplePosition length);

    /** Prepared, derived crossfade relationship.  These ranges are not
        persisted manual fades: the arrangement control plane recomputes them
        from current same-track clip geometry and publishes them here for both
        realtime playback and offline rendering. */
    void setAutoCrossfadeRanges(const SoundEngine::ClipCrossfadeState& state) noexcept;
    SoundEngine::ClipCrossfadeState getAutoCrossfadeState() const noexcept;

    int getFadeInCurve() const noexcept { return fadeInCurve_.load(std::memory_order_relaxed); }
    int getFadeOutCurve() const noexcept { return fadeOutCurve_.load(std::memory_order_relaxed); }
    void setFadeInCurve(int curve)
    {
        fadeInCurve_.store(SoundEngine::ApexClipGainFadeCore::validatedShape(curve), std::memory_order_relaxed);
        notifyPropertyChanged();
    }
    void setFadeOutCurve(int curve)
    {
        fadeOutCurve_.store(SoundEngine::ApexClipGainFadeCore::validatedShape(curve), std::memory_order_relaxed);
        notifyPropertyChanged();
    }

    // Serialization
    juce::ValueTree getState() const override;
    void restoreState(const juce::ValueTree& state) override;

private:
    juce::File sourceFile_;
    std::atomic<bool> printedVocalTune_{false};
    // Persist the desired cache transform separately from the source audio.
    // start/end are source-file samples; end==0 means legacy/unspecified range.
    bool peakNormalizeActive_{false};
    SamplePosition peakNormalizeStartSample_{0};
    SamplePosition peakNormalizeEndSample_{0};
    float peakNormalizeTargetDb_{0.0f};
    std::atomic<bool> bakedStereoMix_{false};
    float gain_{1.0f};
    std::atomic<float> clipPan_{0.0f};
    bool reversed_{false};
    // pitchTargetSemitones_ is the single authoritative pitch value.
    // Written atomically by UI thread; read atomically by audio thread.
    // pitch_ is kept only for getState()/restoreState() staging.
    std::atomic<float> pitchTargetSemitones_ { 0.0f };
    std::atomic<float> timeStretch_{1.0f};
    std::atomic<float> fineTuneCents_{0.0f};
    std::atomic<float> formantSemitones_{0.0f};
    std::atomic<bool>  preserveFormants_{false};
    std::atomic<int>   timePitchMode_{TimePitchModeIds::DefaultUserMode};
    std::atomic<bool>  transientLock_{false};
    std::atomic<int>   timePitchQuality_{(int)ArrangementEditor::TimePitchQuality::Balanced};
    int64_t sourceStartSample_{0};
    int64_t sourceEndSample_{0};
    SamplePosition fadeInLength_{0};
    SamplePosition fadeOutLength_{0};
    std::atomic<int> fadeInCurve_{0};
    std::atomic<int> fadeOutCurve_{0};
    std::atomic<SamplePosition> autoCrossfadeInStart_{0};
    std::atomic<SamplePosition> autoCrossfadeInEnd_{0};
    std::atomic<SamplePosition> autoCrossfadeOutStart_{0};
    std::atomic<SamplePosition> autoCrossfadeOutEnd_{0};
    std::atomic<uint64_t> autoCrossfadeStateVersion_{0};
};

// Clip manager
class ClipManager
{
public:
    ClipManager();
    ~ClipManager();
    
    // Clip creation
    AudioClip* createAudioClip(const juce::String& name, const juce::File& audioFile);
    // sampleRate: active engine/device rate. The 44100 default is a
    // legacy/fallback for paths that genuinely do not know the rate.
    MidiClip* createMIDIClip(const juce::String& name, double sampleRate = 44100.0);
    PatternClip* createPatternClip(const juce::String& name, StablePatternId patternId);
    Clip* recreateClipFromState(const juce::ValueTree& state);

    /** Recreate a clip using a caller-owned stable identity.  This is used by
     * transactional edits whose Redo must publish the same persisted child
     * identity, rather than allocating a fresh transient ID on every replay.
     * Returns nullptr when requestedId is already live. */
    Clip* recreateClipFromStateWithId(const juce::ValueTree& state,
                                      const ClipID& requestedId);

    /** C10: fired on the message thread after an audio clip is created or
     *  recreated (import, project load, undo/redo). Installed by
     *  ApplicationCore to pre-create heavy per-clip DSP cores off-thread. */
    std::function<void(const ClipID&)> onAudioClipReady;

    // Create a generic placeholder clip placed on a track (used by the UI)
    Clip* createEmptyClip(const TrackID& trackId,
                          const juce::String& name,
                          SamplePosition startPos,
                          SamplePosition length);

    // Duplicate an existing clip (copy placed immediately after the original)
    Clip* duplicateClip(const ClipID& originalId);
    
    // Clip deletion
    bool deleteClip(const ClipID& id);
    void deleteAllClips();
    
    // Clip access
    Clip* getClip(const ClipID& id) const;
    const juce::OwnedArray<Clip>& getAllClips() const { return clips_; }
    
    // Get clips on a specific track
    // Overload returning by value (legacy, allocates).
    juce::Array<Clip*> getClipsOnTrack(const TrackID& trackID) const;
    // Overload filling a pre-allocated array (no heap allocation on audio thread).
    void getClipsOnTrack(const TrackID& trackID, juce::Array<Clip*>& result) const;
    
    // Serialization
    juce::ValueTree getState() const;
    void restoreState(const juce::ValueTree& state);
    bool isRestoringState() const noexcept { return restoringState_; }
    
    // Listener interface
    class Listener
    {
    public:
        virtual ~Listener() = default;
        virtual void clipAdded(Clip* clip) {}
        virtual void clipRemoved(const ClipID& clipID) {}
        virtual void clipsRestored() {}
    };
    
    void addListener(Listener* listener);
    void removeListener(Listener* listener);

    std::function<void(const ClipID&)> onClipRemoved;
    
   /** Returns the lock that guards clips_.
    *  Audio thread: ScopedTryLock around getClipsOnTrack() + renderClip() loop.
    *  Message thread: ScopedLock in every create / delete mutation. */
   juce::CriticalSection& getLock() const { return clipLock_; }

private:
    ClipID generateUniqueClipIDUnlocked() const;

    juce::OwnedArray<Clip> clips_;
    juce::ListenerList<Listener> listeners_;
    bool restoringState_ = false;
   mutable juce::CriticalSection clipLock_;
    
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(ClipManager)
};

} // namespace DAW

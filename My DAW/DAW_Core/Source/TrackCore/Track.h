#pragma once
#include <JuceHeader.h>
#include <optional>
#include "../Automation/AutomationTypes.h"
#include "../UtilityCore/Types.h"
#include "TrackPolarityCore.h"
#include "../MeteringCore/MixerPeakCore.h"
#include "../MeteringCore/TrackPeakMeterStateCore.h"
#include "../InputMonitorCore/TrackMonitoringStateModel.h"
#include "../InputMonitorCore/InputFxChain.h"
#include "../InputMonitorCore/InputTrimCore.h"
#include "../InputMonitorCore/InputMeterCore.h"
#include "../RecordingCore/LiveRecordWaveformCore.h"
#include <atomic>
#include <cmath>
#if JUCE_ANDROID
 #include "../../../../Android/Source/ApexOboePlayback.h"
#endif

namespace DAW {

// Universal track role — any track can change behavior
enum class TrackRole
{
    Audio,
    Aux,
    Bus,
    FolderBus,
    MIDI,
    Instrument,
    Utility,
    Print
};

/** Signal point written by an armed track when recording. */
enum class TrackRecordMode : int
{
    Dry = 0,
    PostFader = 1
};

// Track model - pure data, no UI
class Track
{
public:
    Track(const TrackID& id, const juce::String& name);
    virtual ~Track();
    
    // Pro-Tools-style persistent playlist versions on ONE audio track/FX chain.
    struct Playlist { juce::String id, name; };
    const std::vector<Playlist>& getPlaylists() const noexcept { return playlists_; }
    // Control-thread revision of completed visibility publications. This
    // is runtime-only and deliberately not restored by playlist Undo/Redo.
    // Read only on the same control thread; not a realtime eligibility gate.
    uint64_t playlistVisibilityRevision() const noexcept { return playlistVisibilityRevision_; }
    void notePlaylistVisibilityPublished() noexcept { ++playlistVisibilityRevision_; }

    // Playlist-only snapshots: record Undo/Redo must never replace inserts,
    // routing, faders, native automation, or track identity.
    juce::ValueTree getPlaylistState() const;
    void restorePlaylistState(const juce::ValueTree& state, bool notify = true);
    const juce::String& getMainPlaylistId() const noexcept { return mainPlaylistId_; }
    const juce::String& getTargetPlaylistId() const noexcept { return targetPlaylistId_; }
    const juce::String& getAuditionPlaylistId() const noexcept { return auditionPlaylistId_; }
    juce::String getPlaybackPlaylistId() const
    {
        return auditionPlaylistId_.isNotEmpty() ? auditionPlaylistId_ : mainPlaylistId_;
    }
    juce::String createPlaylist()
    {
        const auto id = juce::Uuid().toString();
        playlists_.push_back({ id, getName() + "." + juce::String((int)playlists_.size()).paddedLeft('0', 2) });
        mainPlaylistId_ = targetPlaylistId_ = id;
        auditionPlaylistId_.clear();
        notifyPropertyChanged();
        return id;
    }
    bool showPlaylistAsMain(const juce::String& id)
    {
        for (const auto& p : playlists_)
            if (p.id == id)
            {
                mainPlaylistId_ = id;
                auditionPlaylistId_.clear();
                notifyPropertyChanged();
                return true;
            }
        return false;
    }
    bool setTargetPlaylist(const juce::String& id)
    {
        for (const auto& p : playlists_)
            if (p.id == id)
            {
                targetPlaylistId_ = id;
                notifyPropertyChanged();
                return true;
            }
        return false;
    }
    bool soloPlaylistLane(const juce::String& id)
    {
        if (id.isEmpty()) { auditionPlaylistId_.clear(); notifyPropertyChanged(); return true; }
        for (const auto& p : playlists_)
            if (p.id == id)
            {
                auditionPlaylistId_ = auditionPlaylistId_ == id ? juce::String() : id;
                notifyPropertyChanged();
                return true;
            }
        return false;
    }
    bool renamePlaylist(const juce::String& id, const juce::String& name)
    {
        if (name.trim().isEmpty()) return false;
        for (auto& p : playlists_)
            if (p.id == id) { p.name = name.trim(); notifyPropertyChanged(); return true; }
        return false;
    }

    // Identity
    TrackID getID() const { return id_; }
    bool hasID(const TrackID& id) const noexcept { return id_ == id; }
    juce::String getName() const { return name_; }
    void setName(const juce::String& newName);
    
    // State
    bool isMuted() const { return muted_.load(std::memory_order_relaxed); }
    bool manualMute() const noexcept { return manualMute_.load(std::memory_order_relaxed); }
    void applyMutePlayback(bool value);
    void setMuted(bool shouldBeMuted);
    
    bool isSoloed() const { return soloed_.load(std::memory_order_relaxed); }
    bool manualSolo() const noexcept { return manualSolo_.load(std::memory_order_relaxed); }
    void applySoloPlayback(bool value);
    void setSoloed(bool shouldBeSoloed);

    // Ø polarity invert is independent of native parameter automation.
    bool isPolarityInverted() const noexcept { return polarityInverted_.load(std::memory_order_relaxed); }
    void setPolarityInverted(bool inverted);
    // Called solely on the audio thread; transitions remain per-track.
    void applyPolarityTo(juce::AudioBuffer<float>& audio, int samples) noexcept
    {
        TrackPolarityCore::applyWithTransition(audio, samples,
            isPolarityInverted(), polarityTransition_);
    }
    
    bool isArmed() const { return armed_.load(std::memory_order_relaxed); }
    void setArmed(bool shouldBeArmed);

    TrackRecordMode getRecordMode() const noexcept
    {
        return static_cast<TrackRecordMode>(recordMode_.load(std::memory_order_relaxed));
    }
    void setRecordMode(TrackRecordMode mode)
    {
        const auto safeMode = mode == TrackRecordMode::PostFader
            ? TrackRecordMode::PostFader : TrackRecordMode::Dry;
        if (getRecordMode() == safeMode)
            return;
        recordMode_.store((int) safeMode, std::memory_order_relaxed);
        notifyPropertyChanged();
    }

    bool isMonitoring() const { return monitoringState_.isMonitoring(); }
    void setMonitoring(bool shouldBeMonitoring);
    
    // Level
    float getVolume() const { return volume_.load(std::memory_order_relaxed); }
    // Stable, project-scoped APEX native automation key for the audio callback.
    // Updated on the message thread after any key-registry project restore.
    // The audio thread must NEVER construct Strings or acquire a registry lock.
    apex::automation::ParameterID getNativeVolumeAutomationIDRT() const noexcept
    {
        return nativeVolumeAutomationID_.load(std::memory_order_acquire);
    }
    void bindNativeVolumeAutomationID (apex::automation::ParameterID id) noexcept
    {
        nativeVolumeAutomationID_.store(id, std::memory_order_release);
    }
    // Stable PPQ native-pan automation identity for direct audio-thread reads.
    // Rebound after key-registry restore, without String work in processBlock.
    apex::automation::ParameterID getNativePanAutomationIDRT() const noexcept
    {
        return nativePanAutomationID_.load(std::memory_order_acquire);
    }
    void bindNativePanAutomationID (apex::automation::ParameterID id) noexcept
    {
        nativePanAutomationID_.store(id, std::memory_order_release);
    }
    apex::automation::ParameterID getNativeMuteAutomationIDRT() const noexcept
    {
        return nativeMuteAutomationID_.load(std::memory_order_acquire);
    }
    void bindNativeMuteAutomationID (apex::automation::ParameterID id) noexcept
    {
        nativeMuteAutomationID_.store(id, std::memory_order_release);
    }
    apex::automation::ParameterID getNativeSoloAutomationIDRT() const noexcept
    {
        return nativeSoloAutomationID_.load(std::memory_order_acquire);
    }
    void bindNativeSoloAutomationID (apex::automation::ParameterID id) noexcept
    {
        nativeSoloAutomationID_.store(id, std::memory_order_release);
    }
    void setVolume(float newVolume);
    
    float getPan() const { return pan_.load(std::memory_order_relaxed); }
    void setPan(float newPan); // -1.0 (left) to +1.0 (right)

    bool isAutomationVisible() const { return automationVisible_.load(std::memory_order_relaxed); }
    void setAutomationVisible(bool visible) { automationVisible_.store(visible, std::memory_order_relaxed); notifyPropertyChanged(); }
    bool isAutomationMuted() const { return automationMuted_.load(std::memory_order_relaxed); }
    void setAutomationMuted(bool muted) { automationMuted_.store(muted, std::memory_order_relaxed); notifyPropertyChanged(); }
    // Session-only editor preference, never consumed by playback or saved as automation.
    bool isAutomationBrushEnabled() const noexcept { return automationBrushEnabled_; }
    void setAutomationBrushEnabled(bool enabled) noexcept { automationBrushEnabled_ = enabled; }
    bool isAutomationSnapToGrid() const { return automationSnapToGrid_.load(std::memory_order_relaxed); }
    void setAutomationSnapToGrid(bool snap) { automationSnapToGrid_.store(snap, std::memory_order_relaxed); notifyPropertyChanged(); }
    juce::String getActiveAutomationParameterId() const { return activeAutomationParameterId_; }
    void setActiveAutomationParameterId(const juce::String& parameterId);
    juce::StringArray getAutomationParameterOrder() const { return automationParameterOrder_; }
    void setAutomationParameterOrder(const juce::StringArray& order);
    
    // Color
    juce::Colour getColor() const { return color_; }
    void setColor(const juce::Colour& newColor);

    TrackPeakMeterStateCore& trackLens() noexcept { return trackLens_; }

    // Peak level metering (written by audio thread, read by UI — atomic)
    float getPeakLevel() const
    {
        return juce::jmax(getPeakLevelLeft(), getPeakLevelRight());
    }
    float getPeakLevelLeft() const  { return peakLevelLeft_.load(std::memory_order_relaxed); }
    float getPeakLevelRight() const { return peakLevelRight_.load(std::memory_order_relaxed); }
    // A dedicated pre-fader FX OUT tap. Only the strip selected in the FX
    // panel needs an additional scan. The UI renews demand and the audio
    // thread lets it expire even if a window is destroyed without notification.
    float readFxOutputDb() noexcept
    {
        const auto now = juce::Time::getMillisecondCounterHiRes();
        float l, r, seconds;
        const bool fresh = fxOutput_.consume(l, r, seconds);
        if (fxReading_.missedFrames(now)) fxReading_ = {};
        else fxReading_.advance(now, fresh, l, r, seconds);
        fxFramesWanted_.store(24000, std::memory_order_relaxed);
        return fxReading_.db();
    }
    void publishFxOutput(const float* left, const float* right, int samples, float seconds) noexcept
    {
        if (samples <= 0 || fxFramesWanted_.load(std::memory_order_relaxed) <= 0) return;
        fxFramesWanted_.fetch_sub(samples, std::memory_order_relaxed);
        const auto peak = [samples](const float* data)
        {
            const auto range = juce::FloatVectorOperations::findMinAndMax(data, samples);
            return std::max(std::abs(range.getStart()), std::abs(range.getEnd()));
        };
        fxOutput_.push(peak(left), peak(right), seconds);
    }

    float getPendingPeakLevel() const noexcept
    {
        return std::max(mixerPeaks_.maximum(), previewPeaks_.maximum());
    }
    bool hasPendingPeakLevel() const noexcept { return getPendingPeakLevel() > 0.0f; }
    bool consumePeakLevels(float& left, float& right, float& blockSeconds,
                           float* outputOnly = nullptr) noexcept
    {
        const bool fresh = mixerPeaks_.consume(left, right, blockSeconds);
        if (outputOnly) *outputOnly = std::max(left, right);
        // Preserve the armed, monitor-off mic preview in its LED ladder.
        // That signal never enters the channel or its numeric output level.
        if (previewPeaks_.maximum() > 0.f)
        {
            float inL, inR, duration;
            if (previewPeaks_.consume(inL, inR, duration))
            {
                left = std::max(left, inL);
                right = std::max(right, inR);
                if (!fresh) blockSeconds = duration;
                return true;
            }
        }
        return fresh;
    }
    void consumePeakLevels(float& left, float& right) noexcept
    {
        float ignored = 0.f;
        consumePeakLevels(left, right, ignored);
    }
    void  setPeakLevel(float v)
    {
        setPeakLevels(v, v);
    }
    void setPeakLevels(float left, float right, float blockSeconds = 0.f) noexcept
    {
        const float safeLeft = MixerPeakWindow::safe(left);
        const float safeRight = MixerPeakWindow::safe(right);
        peakLevelLeft_.store(safeLeft, std::memory_order_relaxed);
        peakLevelRight_.store(safeRight, std::memory_order_relaxed);
        mixerPeaks_.push(safeLeft, safeRight, blockSeconds);
        latchMixerPeak(safeLeft, safeRight);
    }

    // The monitor-off input is independent of the audible output.
    void publishMixerPeaks(float left, float right, float blockSeconds = 0.f) noexcept
    {
        previewPeaks_.push(left, right, blockSeconds);
        latchMixerPeak(left, right);
    }

    void latchMixerPeak(float left, float right) noexcept
    {
        const float over = juce::jmax(MixerPeakWindow::safe(left), MixerPeakWindow::safe(right));
        if (std::isfinite(over) && over > 1.0f)
        {
            const float overDb = 20.0f * std::log10(over);
            float previous = clipOverDb_.load(std::memory_order_relaxed);
            while (overDb > previous
                   && !clipOverDb_.compare_exchange_weak(previous, overDb,
                                                         std::memory_order_relaxed)) {}
        }
    }

    bool isClipLatched() const noexcept
    {
        return clipOverDb_.load(std::memory_order_relaxed) > 0.0f;
    }
    float getClipOverDb() const noexcept
    {
        return clipOverDb_.load(std::memory_order_relaxed);
    }
    void clearClipPeak() noexcept
    {
        clipOverDb_.store(0.0f, std::memory_order_relaxed);
    }

    /** Set the pre-fader input trim and notify project listeners for save/undo. */
    void setInputTrimDb(float db)
    {
        if (!std::isfinite(db)) db = 0.0f;
        db = juce::jlimit(-120.0f, 24.0f, db);
        if (std::abs(inputTrim_.getTargetGainDb() - db) < 0.0001f)
            return;
        inputTrim_.setTargetGainDb(db);
        notifyPropertyChanged();
    }

    void setTrimVuReferenceDb(float db)
    {
        const auto previous = inputMeter_.getVuReferenceDb();
        inputMeter_.setVuReferenceDb(db);
        if (previous != inputMeter_.getVuReferenceDb()) notifyPropertyChanged();
    }

    void setTrimVuChannelMode(VuChannelMode mode)
    {
        const auto previous = inputMeter_.getVuChannelMode();
        inputMeter_.setVuChannelMode(mode);
        if (previous != inputMeter_.getVuChannelMode()) notifyPropertyChanged();
    }

    // Role
    TrackRole getRole() const { return (TrackRole) role_.load(std::memory_order_relaxed); }
    void setRole(TrackRole r) { role_.store((int) r, std::memory_order_relaxed); notifyPropertyChanged(); }

    // Optional semantic role assigned by the Quick Workflow catalog.  This is
    // deliberately separate from the generic TrackRole enum and from the
    // display name: stable catalog IDs are the only authority for Quick Track
    // grouping and routing.
    juce::String getQuickRoleId() const { return quickRoleId_; }
    void setQuickRoleId(const juce::String& roleId)
    {
        if (quickRoleId_ == roleId)
            return;
        quickRoleId_ = roleId;
        notifyPropertyChanged();
    }

    // Master bus flag — set by TrackManager::createMasterTrack()
    bool isMaster() const  { return isMaster_; }
    void setMaster(bool m) { isMaster_ = m; }

    // Parent/child hierarchy (for folder buses)
    TrackID getParentTrackID() const { return parentTrackID_; }
    void setParentTrackID(const TrackID& id) { parentTrackID_ = id; notifyPropertyChanged(); }

    // Ordering
    int getIndex() const { return index_; }
    void setIndex(int newIndex);

    // Plugin chain (optional — set by ApplicationCore after Track creation)
    void setPluginChain(class PluginChainCore* chain) { pluginChain_ = chain; }
    class PluginChainCore* getPluginChain() const { return pluginChain_; }

    TrackMonitoringStateModel& getMonitoringState() noexcept { return monitoringState_; }
    const TrackMonitoringStateModel& getMonitoringState() const noexcept { return monitoringState_; }
    InputFxChain& getInputFxChain() noexcept { return inputFxChain_; }
    InputTrimCore& getInputTrim() noexcept { return inputTrim_; }
    InputMeterCore& getInputMeter() noexcept { return inputMeter_; }
    LiveRecordWaveformCore& getLiveRecordWaveform() noexcept { return liveRecordWaveform_; }

    // Per-track hardware input source (pro-DAW input routing).
    // firstChannel = 0-based hardware input channel; mono = record/monitor a
    // single channel instead of the [first, first+1] stereo pair.
    int  getInputFirstChannel() const noexcept { return inputFirstChannel_.load(std::memory_order_relaxed); }
    bool isInputMono() const noexcept          { return inputMono_.load(std::memory_order_relaxed); }
    void setInputSource(int firstChannel, bool mono)
    {
        inputFirstChannel_.store(juce::jmax(0, firstChannel), std::memory_order_relaxed);
        inputMono_.store(mono, std::memory_order_relaxed);
        notifyPropertyChanged();
    }

    // Serialization
    virtual juce::ValueTree getState() const;
    virtual void restoreState(const juce::ValueTree& state);
    
    // Listener interface
    class Listener
    {
    public:
        virtual ~Listener() = default;
        virtual void trackPropertyChanged(Track* track) {}
    };
    
    void addListener(Listener* listener);
    void removeListener(Listener* listener);

protected:
    void notifyPropertyChanged();
    
private:
    std::vector<Playlist> playlists_ { { "main", "Main" } };
    juce::String mainPlaylistId_ { "main" };
    juce::String targetPlaylistId_ { "main" };
    juce::String auditionPlaylistId_;
    uint64_t playlistVisibilityRevision_=0;
    TrackID id_;
    juce::String name_;
    std::atomic<bool> manualMute_{false};
    std::atomic<bool> muted_{false};
    std::atomic<bool> manualSolo_{false};
    std::atomic<bool> soloed_{false};
    std::atomic<bool> polarityInverted_{false};
    TrackPolarityCore::TransitionState polarityTransition_;
    std::atomic<bool> armed_{false};
    std::atomic<int> recordMode_ { (int) TrackRecordMode::Dry };
    std::atomic<float> volume_{1.0f}; // 0.0 to ~+6 dB
    std::atomic<apex::automation::ParameterID> nativeVolumeAutomationID_ { apex::automation::kInvalidParameterID };
    std::atomic<apex::automation::ParameterID> nativePanAutomationID_ { apex::automation::kInvalidParameterID };
    std::atomic<apex::automation::ParameterID> nativeMuteAutomationID_ { apex::automation::kInvalidParameterID };
    std::atomic<apex::automation::ParameterID> nativeSoloAutomationID_ { apex::automation::kInvalidParameterID };
    std::atomic<float> pan_{0.0f};    // -1.0 to 1.0
    std::atomic<bool> automationVisible_{false};
    std::atomic<bool> automationMuted_{false};
    bool automationBrushEnabled_ = false;
    std::atomic<bool> automationSnapToGrid_{true};
    juce::String activeAutomationParameterId_ { "track.volume" };
    juce::StringArray automationParameterOrder_;
    juce::Colour color_;
    std::atomic<int> role_ { (int) TrackRole::Audio };
    juce::String quickRoleId_;
    TrackID parentTrackID_;  // empty = top-level
    int index_{0};
    bool isMaster_ = false;
    std::atomic<float> peakLevelLeft_{0.f};
    std::atomic<float> peakLevelRight_{0.f};
    MixerPeakWindow mixerPeaks_, previewPeaks_, fxOutput_;
    MixerPeakReadout fxReading_; // message thread only
    std::atomic<int> fxFramesWanted_ { 0 };
    std::atomic<float> clipOverDb_{0.f};
    class PluginChainCore* pluginChain_ = nullptr; // Non-owning pointer — owned by ApplicationCore
   #if JUCE_ANDROID
    friend class TrackManager;
    apex_oboe::LiveTracks::Membership liveMembership_;
   #endif
    TrackMonitoringStateModel monitoringState_;
    InputFxChain              inputFxChain_;
    InputTrimCore             inputTrim_;
    InputMeterCore            inputMeter_;
    LiveRecordWaveformCore    liveRecordWaveform_;
    std::atomic<int>          inputFirstChannel_{0};
    std::atomic<bool>         inputMono_{false};

    juce::ListenerList<Listener> listeners_;
    
    TrackPeakMeterStateCore trackLens_;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(Track)
};

// Track manager - owns all tracks
class TrackManager
{
public:
    TrackManager();
    ~TrackManager();
    
    // Track creation/deletion
    Track* createTrack(const juce::String& name, std::optional<juce::Colour> colour = {});
    Track* createMidiTrack(const juce::String& name);
    Track* recreateTrackFromState(const juce::ValueTree& state);
    bool deleteTrack(const TrackID& id);
    std::vector<TrackID> deleteTracks(const std::vector<TrackID>& ids);
    void deleteAllTracks();

    /** True when the caller is applying one logical message-thread topology
     * mutation. Listeners still receive per-track lifecycle notifications, but
     * dirty/autosave owners can coalesce them into the enclosing transaction. */
    void beginTopologyMutation() noexcept { ++topologyMutationDepth_; }
    void endTopologyMutation() noexcept
    {
        if (topologyMutationDepth_ > 0)
            --topologyMutationDepth_;
    }
    bool isTopologyMutationActive() const noexcept { return topologyMutationDepth_ > 0; }

    bool canDeleteTrack(const TrackID& id) const;

    /** C11: optional policy gate consulted before any track deletion.
     *  Return false to refuse (e.g. while the track is actively recording).
     *  Installed by ApplicationCore; message thread only. */
    std::function<bool(const TrackID&)> trackDeletionGate;
    
    // Track access
    Track* getTrack(const TrackID& id) const;
    Track* getTrack(int index) const;
    int getNumTracks() const { return tracks_.size(); }
   #if JUCE_ANDROID
    bool hasLiveTracksRT() const noexcept { return liveTracks_.any(); }
   #endif
    
    const juce::OwnedArray<Track>& getAllTracks() const { return tracks_; }
    
    // Track ordering
    void moveTrack(const TrackID& id, int newIndex);
    /** Reorder the whole track list to match the given ID order (atomic).
     *  Every current track ID must appear exactly once; otherwise the call is
     *  ignored. Fires a single trackOrderChanged notification. Used by the
     *  multi-track reorder so a whole selection moves as one block while
     *  routing IDs stay stable. */
    void applyTrackOrder(const std::vector<TrackID>& orderedIds);
    int  getTrackIndex(const TrackID& id) const;
    /** Fire trackOrderChanged on all listeners without moving any track.
     *  Use this to force a UI rebuild after topology-only changes (e.g. folder
     *  adoption where no physical reorder was required). */
    void notifyOrderChanged();
    bool isRestoringState() const noexcept { return restoringState_; }

    // Master track — the final mix bus, always exists, never in the regular tracks_ list
    Track*  createMasterTrack();
    Track*  getMasterTrack() const { return masterTrack_.get(); }
    bool    hasMasterTrack()  const { return masterTrack_ != nullptr; }

    // Serialization
    juce::ValueTree getState() const;
    void restoreState(const juce::ValueTree& state);
    
    // Listener interface
    class Listener
    {
    public:
        virtual ~Listener() = default;
        virtual void trackAdded(Track* track) {}
        virtual void trackRemoved(const TrackID& trackID) {}
        virtual void trackOrderChanged() {}
    };
    
    void addListener(Listener* listener);
    void removeListener(Listener* listener);
    
private:
    juce::Colour nextTrackColour() const;
    void appendTrack(Track* track);
   #if JUCE_ANDROID
    apex_oboe::LiveTracks liveTracks_; // Outlives every owned track.
   #endif
    juce::OwnedArray<Track> tracks_;
    std::unique_ptr<Track>  masterTrack_;
    juce::ListenerList<Listener> listeners_;
    bool restoringState_ = false;
    int topologyMutationDepth_ = 0;
    
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(TrackManager)
};

} // namespace DAW

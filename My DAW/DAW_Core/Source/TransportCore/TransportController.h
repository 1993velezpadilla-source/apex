#pragma once
#include <JuceHeader.h>
#include "../UtilityCore/Types.h"
#include "../StateCore/ApplicationState.h"

namespace DAW {

// Transport controller - handles play/stop/record logic
// Separated from UI and audio engine
class TransportController
{
public:
    TransportController(ApplicationState& appState);
    ~TransportController();
    
    // Transport control
    void play();
    void stop();
    void returnToZero();
    void pause();
    void togglePlayPause();
    void record();
    void recordWithoutSafetyCheck();
    void stopRecording();
    void toggleRecord();
    
    // Loop control
    void setLooping(bool shouldLoop);
    bool isLooping() const;
    void setLoopRange(SamplePosition start, SamplePosition end);
    std::pair<SamplePosition, SamplePosition> getLoopRange() const;

    // Return to last position control
    void setReturnToLastPosition(bool enabled);
    bool shouldReturnToLastPosition() const;
    
    // Tempo control
    void setTempo(double bpm);
    double getTempo() const;
    
    // Position control
    void setPosition(SamplePosition samples);
    void seekFromEditor(SamplePosition samples)
    {
        userCursorPosition_ = playStartPosition_ = samples;
        setPosition(samples);
    }
    // Absolute audio-thread command (e.g. a hosted plugin's explicit seek).
    void setPositionFromAudioThread(SamplePosition samples) noexcept;

    // An in-flight render owns only the cursor it actually read. A ruler
    // tap or Return to Zero can replace it at any point before publication.
    // Guard repeated seeks to the same frame with the command epoch, then
    // use a single CAS to close the check/store race. Never retry over a
    // newer target. Ordinary playback does not create a command epoch.
    bool tryAdvancePlayback(SamplePosition renderedFrom, SamplePosition next,
                            uint32_t commandEpoch) noexcept
    {
        static_assert(std::atomic<SamplePosition>::is_always_lock_free);
        return playlistTransportEpoch() == commandEpoch
            && currentPosition_.compare_exchange_strong(renderedFrom, next,
                                                        std::memory_order_relaxed);
    }
    void setPositionBarBeat(BarBeatPosition barBeat);
    SamplePosition getPosition() const;
    // Explicit transport commands only; ordinary audio-thread position
    // advances must not invalidate a contiguous playlist handover.
    uint32_t playlistTransportEpoch() const noexcept
    { return playlistTransportEpoch_.load(std::memory_order_acquire); }
    BarBeatPosition getPositionBarBeat() const;
    
    // Time conversion
    SamplePosition barBeatToSamples(BarBeatPosition barBeat, double sampleRate) const;
    BarBeatPosition samplesToBarBeat(SamplePosition samples, double sampleRate) const;
    
    // State queries
    bool isPlaying() const;
    bool isRecording() const;
    bool isPaused() const;
    
    // Listeners for transport state changes
    class Listener
    {
    public:
        virtual ~Listener() = default;
        virtual void transportStateChanged() {}
        virtual void tempoChanged(double newTempo) {}
        virtual void positionChanged(SamplePosition newPosition) {}
        virtual void loopRangeChanged(SamplePosition start, SamplePosition end) {}
    };
    
    void addListener(Listener* listener);
    void removeListener(Listener* listener);

    // ── RT-safe state application (audio thread — atomic stores only) ──────
    // These methods perform ONLY atomic state changes. They do NOT:
    //   - acquire locks
    //   - allocate heap memory
    //   - call Logger
    //   - notify listeners
    //   - trigger UI updates
    //   - touch ApplicationState Value objects
    // Safe to call from flushPendingTransportControlRequests() on the audio thread.
    void applyPlayRT(SamplePosition startPos) noexcept;
    void applyPauseRT() noexcept;
    void applyRecordRT(SamplePosition startPos) noexcept;
    void applyStopRecordingRT() noexcept;
    
private:
    ApplicationState& state_;
    juce::ListenerList<Listener> listeners_;
    std::atomic<SamplePosition> currentPosition_{0};
    static_assert(std::atomic<uint32_t>::is_always_lock_free);
    std::atomic<uint32_t> playlistTransportEpoch_{0};
    std::atomic<bool> isPlayingAtomic_{false};
    std::atomic<bool> isRecordingAtomic_{false};
    std::atomic<bool> isPausedAtomic_{false};
    std::atomic<bool> isLoopingAtomic_{false};
    std::atomic<double> tempoAtomic_{120.0};
    SamplePosition playStartPosition_{0};
    SamplePosition userCursorPosition_{0};  // last position explicitly set by the user via timeline click

    std::atomic<SamplePosition> loopStart_{0};
    std::atomic<SamplePosition> loopEnd_{0};
    bool safetyCheckEnabled_ { true };
    bool returnToLastPosition_{false};
    
    void notifyTransportStateChanged();
    void notifyTempoChanged();
    void notifyPositionChanged();
    void notifyLoopRangeChanged();
    
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(TransportController)
};

} // namespace DAW

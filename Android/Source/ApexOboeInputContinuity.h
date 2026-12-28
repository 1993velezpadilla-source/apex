#pragma once
#include <algorithm>
#include <atomic>
#include <numeric>

namespace apex_oboe {
// All buffers follow the endpoint cadence. Keep microphone probing and
// clock correction scoped to the same live requests as before.
constexpr bool liveCaptureBlock(int frames) noexcept
{
    return frames > 0 && frames <= 256;
}
// Auto 32 and 64 share the same duplex policy, independent of the
// endpoint name or connector. Accept 16 for legacy callers only.
constexpr bool autoLiveBlock(int frames) noexcept
{
    return frames == 32 || frames == 64 || frames == 16;
}
constexpr int defaultLiveBlock = 128;

// User preferences only. Never round hardware bursts, queue grants or PCM.
inline constexpr int processingSizes[] = { 32, 64, 128, 256, 512, 1024, 2048 };

constexpr int processingPreference(int saved) noexcept
{
    if (saved <= 0)
        return defaultLiveBlock;
    // Migrate legacy sizes to the nearest choice. Prefer more headroom on ties.
    int previous = processingSizes[0];
    for (const int size : processingSizes)
    {
        if (saved < (previous + size) / 2)
            return previous;
        previous = size;
    }
    return previous;
}

// A standard mixer delivering >= 512 frames already owns the whole burst.
// Reduce repeated graph traversals *within* that burst. This never requests
// another input read or changes the stream queue. Decide once after open,
// before JUCE prepares any client. An explicit 128 must stay 128.
constexpr int initialProcessingLimit(int preference, int rate, int burst, int ramMiB,
                                     bool standardAAudio) noexcept
{
    if (preference == 0 && standardAAudio && ramMiB > 0 && ramMiB <= 4096
        && rate >= 8000 && rate <= 192000 && burst >= 512 && burst <= rate / 40)
        return 256;
    return processingPreference(preference);
}

// Keep the negotiated 256-frame live limit and microphone policy. Only a
// prepared, consenting client can process two slices from the SAME delivery.
// Re-check the endpoint on route changes. An explicit size ends auto mode.
struct StandardMixer
{
    bool automatic = false;

    constexpr int group(int block, int rate, int burst) const noexcept
    {
        return automatic && block == 256 && rate >= 8000 && rate <= 192000
            && burst >= 512 && burst <= rate / 40 ? 512 : block;
    }
};

enum class CaptureResult { failed, standard, lowLatency };

// Only called at the initial open. The caller closes each rejected candidate
// before trying another, with the same device ID, rate, preset and format.
template<class Open>
int openCapture(int requested, bool autoMic, Open open)
{
    const auto initial = open(requested);
    if (!autoMic || requested != 2 || initial == CaptureResult::lowLatency)
        return requested;
    const auto mono = open(1);
    if (mono == CaptureResult::lowLatency ||
        (initial == CaptureResult::failed && mono != CaptureResult::failed))
        return 1;
    // Keep stereo if neither path is fast. Failure propagates to JUCE's
    // existing format retry via the final stream's openedOk().
    if (initial != CaptureResult::failed)
        open(requested);
    return requested;
}

// The output callback already contains the audio for this entire delivery.
// Auto groups only those frames, never waits for another delivery. Level is
// monotone until the stream is restarted so that it cannot oscillate during REC.
// Transport/record remain uninterrupted, no change to HW or capture timebase.
class LiveLoadGuard
{
public:
    int observe(int request, int rate, int frames, bool late, int inErrors, int outErrors,
                int micFrames, int burst, unsigned poll) noexcept
    {
        if (!autoLiveBlock(request)) return request;
        // A new stream starts at the requested size, even before its
        // first valid poll. Never step down in the middle of a take.
        level_ = std::max(request, level_);
        if (rate < 8000 || rate > 192000 || frames <= 0 || frames > 8192)
            return level_;
        if (level_ == 96) return level_;
        const bool fresh = (poll & 1u) == 0 && poll != lastPoll_;
        if (fresh) lastPoll_ = poll;
        // One timer per native delivery, irrespective of the DSP split.
        // Four on-time deliveries cancel one late timer so scattered misses
        // across 100 ms don't accumulate. Three/six consecutive misses trip it.
        // Settle the timer after a change, but never mask new device faults.
        constexpr int lateWeight = 4;
        if (settle_ > 0)
            settle_ -= frames;
        else
            pressure_ = late ? pressure_ + lateWeight : std::max(0, pressure_ - 1);
        bool escalate = pressure_ >= (level_ == 16 ? 3 : 6) * lateWeight;
        if (fresh)
        {
            const int in = delta(inErrors, lastIn_), out = delta(outErrors, lastOut_);
            lastIn_ = inErrors; lastOut_ = outErrors;
            // Measure the actual mic queue, including the app reserve. Allow
            // normal arrival phase differences and a single transient reading.
            const int base = std::clamp(burst, 1, rate / 50);
            const int high = std::max(rate / 70, base * 6);
            const bool rising = micFrames >= high && previousMic_ >= 0
                             && micFrames - previousMic_ >= base;
            const bool persistent = micFrames >= high && previousMic_ >= high;
            // A saturated device can report a flat queue for the rest of
            // the take. Two fresh polls above both 25 ms and eight bursts
            // count even if XRuns are unsupported and growth has stopped.
            const int excess = std::max(rate / 40, base * 8);
            const bool backedUp = micFrames >= excess && previousMic_ >= excess;
            previousMic_ = micFrames;
            const int errors = std::max(in, out);
            if (level_ == 16)
                escalate |= errors >= 2 || (errors && recentFault_ > 0) ||
                            (rising && errors) || persistent;
            else
            {
                const int threshold = request == 16 ? 2 : 1;
                escalate |= errors >= 2 * threshold || (errors >= threshold && recentFault_ > 0) || backedUp ||
                            (persistent && rising && (errors || wasRising_));
            }
            // Two successive burst-sized rises warn of a growing monitor
            // delay even if the driver has no XRuns counter.
            wasRising_ = rising;
            // Polling is every 250 ms. In 32 and 64 modes cover spaced
            // output glitches (~46 in 98 s), but never promote on one XRun.
            if (errors) recentFault_ = request == 16 ? 4 : 10;
            else if (recentFault_ > 0) --recentFault_;
        }
        if (escalate)
        {
            level_ = level_ == 16 ? 32 : 96;
            settle_ = rate / 20;
            pressure_ = recentFault_ = 0;
        }
        return level_;
    }
private:
    static int delta(int now, int before) noexcept
    {
        return before >= 0 && now > before ? now - before : 0;
    }
    int level_ = 16, settle_ = 0, pressure_ = 0, recentFault_ = 0;
    int lastIn_ = -1, lastOut_ = -1, previousMic_ = -1;
    bool wasRising_ = false;
    unsigned lastPoll_ = 0;
};

// Recover stalled microphone clocks only with a whole, explicitly idle
// native delivery. The engine has already consumed the current delivery.
// No discarded sample is fed to the writer, and the reserve is refreshed
// with a contiguous prefix before the next delivery. Ordinary clock drift continues to use MicSlew.
class IdleMicRecovery
{
public:
    int request(bool idle, bool enabled, int frames, int rate, int burst,
                int capacity, int hardware, int xruns, unsigned poll) noexcept
    {
        if (!idle || !enabled || frames < 1 || rate < 8000 || rate > 192000 ||
            burst < 1 || std::max(frames, burst) > rate / 80 || capacity <= 0)
        {
            pending_ = high_ = idleFrames_ = 0;
            if (!idle || !enabled) spent_ = 0;
            if (!(poll & 1u)) { lastPoll_ = poll; lastErrors_ = xruns; }
            return 0;
        }
        idleFrames_ = std::min(rate, idleFrames_ + frames);
        if (poll & 1u) return 0;
        const int group = std::max(burst, frames);
        if (poll != lastPoll_)
        {
            const bool contiguous = lastPoll_ && poll - lastPoll_ == 2u;
            lastPoll_ = poll;
            const bool fault = lastErrors_ >= 0 && xruns > lastErrors_;
            lastErrors_ = xruns;
            pending_ = 0;
            // An over-capacity frame distance is not a count of readable
            // frames. Only consider it with new capture errors and cap the
            // pull by actual storage. Never act on an old or isolated spike.
            if (!contiguous) high_ = 0;
            // A broken frame counter must not keep muting the idle monitor.
            // Re-arm only after a healthy reading or a new idle interval.
            if (hardware >= 0 && hardware <= group * 4) spent_ = 0;
            if (hardware < std::max(rate / 40, group * 8) ||
                (hardware > capacity && !fault))
                high_ = 0;
            else
                high_ = std::min(2, high_ + 1);
            if (high_ == 2 && idleFrames_ >= rate / 4)
            {
                // Leave producer headroom even if polling overlapped a
                // regular pull. Limit the lifetime and size of each ticket.
                pending_ = std::max(0, std::min({hardware - group * 3,
                                                 capacity - group * 3, rate / 16, rate / 4 - spent_}));
                ticket_ = rate / 16;
            }
        }
        if (ticket_ <= 0) pending_ = 0;
        if (pending_ == 0) return 0;
        ticket_ -= frames;
        const int count = std::min({pending_, group * 4, 1024});
        pending_ -= count;
        spent_ += count;
        return count;
    }

    void completed(int wanted, int read, int framesToSeam) noexcept
    {
        if (read != wanted) pending_ = high_ = 0;
        // Cover the seam when it actually reaches the monitor behind
        // the retained reserve. Only the hardware monitor mix is ramped.
        if (read > 0) through_ = std::max(0, framesToSeam) + 1;
    }

    void smoothMonitor(float* const* out, int channels, int n, int rate, bool idle) noexcept
    {
        if (!through_ && gain_ == 1.0f) return;
        if (!idle) through_ = 0;
        const float rise = 1.0f / float(std::max(1, rate / 1000));
        const float fall = std::max(rise, 1.0f / float(std::max(1, through_ - 1)));
        for (int i=0; i<n; ++i)
        {
            if (through_ > 0)
            {
                gain_ = std::max(0.0f, gain_ - fall);
                --through_;
            }
            else
                gain_ = std::min(1.0f, gain_ + rise);
            for (int ch=0; ch<channels; ++ch)
                out[ch][i] *= gain_;
        }
    }
private:
    unsigned lastPoll_ = 0;
    int lastErrors_ = -1, high_ = 0, pending_ = 0, idleFrames_ = 0, ticket_ = 0;
    int through_ = 0, spent_ = 0;
    float gain_ = 1.0f;
};

// Accumulate evidence across the entire 250 ms telemetry interval. A
// single mixed delivery invalidates it, even if playback resumes before
// the next poll. A poll with no callbacks cannot approve a queue change.
class PlaybackInterval
{
public:
    void reset() noexcept { evidence_.store(0, std::memory_order_relaxed); }
    void observe(bool plain) noexcept
    {
        evidence_.fetch_or(plain ? 1u : 2u, std::memory_order_relaxed);
    }
    bool consume() noexcept { return evidence_.exchange(0, std::memory_order_relaxed) == 1u; }
private:
    static_assert(std::atomic<unsigned>::is_always_lock_free);
    std::atomic<unsigned> evidence_{0};
};

// Observe output failures only on the telemetry thread. Normally require
// a pair of underruns after warm-up. During confirmed Auto playback on
// the standard mixer, allow one bounded retry on the first new fault.
class OutputGuard
{
public:
    // AAudio can grant a normal mixer track instead of the requested fast
    // path. In that case a single notification period leaves no scheduling
    // slack. Only adjust the output queue, never the DSP quantum or the mic.
    // Room for the existing bounded xrun retry, not a larger initial queue.
    // Never constrain a high-performance path or reduce a larger request.
    static constexpr int recoveryCapacity(int rate, int block, int ramMiB, bool fastPath) noexcept
    {
        if (fastPath || ramMiB <= 0 || ramMiB > 4096 || rate < 8000 || rate > 192000 || block <= 0)
            return 0;
        const int limit = rate * 60 / 1000;
        return block < limit ? limit : 0;
    }

    static int standardTarget(int current, int burst, int capacity, int rate,
                              bool automaticPlaybackOnly = false) noexcept
    {
        if (rate < 8000 || rate > 192000 || burst <= 0 || burst > rate / 40 ||
            current <= 0 || capacity <= current || capacity < burst)
            return 0;
        // Output-only automatic Lite can use the reserved period BEFORE an
        // underrun. Never apply this margin to an open microphone or live edit.
        const int target = automaticPlaybackOnly
            ? std::min({3 * burst, capacity, 60 * rate / 1000})
            : std::min(2 * burst, capacity);
        return current < target ? target : 0;
    }

    void playbackEvidence(bool fullDelivery) noexcept { plainPlayback_ = fullDelivery; }
    int observe(int xruns, int current, int burst, int capacity, int rate,
                int liveBlock = 0, bool standard = false) noexcept
    {
        const bool plain = plainPlayback_;
        plainPlayback_ = false;
        const bool eligible = standard && liveBlock == 256 && plain;
        if (!eligible || xruns < 0) haveBaseline_ = false;
        if (attempted_ || xruns < 0) return 0;
        // Confirm a new fault within the same automatic playback interval.
        // A previous session or recording cannot trigger this early retry.
        const bool entering = eligible && !haveBaseline_;
        const bool earlyRecovery = eligible && haveBaseline_ && xruns > last_;
        haveBaseline_ = eligible;
        if (entering || (!earlyRecovery && (warmup_ > 0 || xruns < last_)))
        {
            if (warmup_ > 0) --warmup_;
            last_ = xruns;
            window_ = 0;
            return 0;
        }
        const int delta = xruns - last_;
        last_ = xruns;
        if (delta == 0)
        {
            if (window_ > 0) --window_;
            return 0;
        }
        if (delta == 1 && !window_ && !earlyRecovery) { window_ = 8; return 0; }
        window_ = 0;
        if (standard)
        {
            // One bounded retry after real output faults. Some normal
            // mixers grant a fractional last period, e.g. 2116 / 960.
            if (rate < 8000 || rate > 192000 || burst <= 0 || burst > rate / 40 ||
                current <= 0 || current >= 3 * burst || capacity < burst)
                return 0;
            const int target = std::min({capacity, current + burst, 3 * burst, 60 * rate / 1000});
            if (target <= current) return 0;
            attempted_ = true;
            return target;
        }
        if (rate < 8000 || rate > 192000 || burst <= 0 || burst > 3LL * rate / 1000)
            return 0;
        // In Auto modes allow a third period after repeated, measured
        // output underruns. The driver may reject it. Never shrink or re-open.
        const bool step = autoLiveBlock(liveBlock) && current == 2 * burst
                       && current + burst <= 9LL * rate / 1000;
        if ((!step && current != burst) || capacity < current + burst) return 0;
        attempted_ = true;
        return current + burst;
    }
private:
    bool plainPlayback_ = false;
    bool haveBaseline_ = false;
    int warmup_ = 5, last_ = 0, window_ = 0;
    bool attempted_ = false;
};

// Input starts before output. Trim a possible backlog once, before the
// very first delivered sample. Account for grouped output callbacks.
// Never drop frames to chase the queue during monitoring or recording.
class StartupInput
{
public:
    void reset() noexcept { pending_ = true; }
    void delivered(int frames) noexcept { if (frames > 0) pending_ = false; }
    template<class Stream, class Sample>
    void prime(Stream& stream, Sample* scratch, int capacity, int frames, int outputBurst,
               int captureClock = 0, int clientRate = 0) noexcept
    {
        if (!pending_) return;
        const auto available = stream.getAvailableFrames();
        const int burst = stream.getFramesPerBurst();
        if (!available || burst <= 0 || capacity <= 0 || frames <= 0 || scratch == nullptr)
            return;
        const int queued = available.value();
        if (queued <= 0) return;
        pending_ = false;
        if (queued <= frames) return;
        // With equal endpoint bursts, fixed callbacks can consume up to
        // frames + burst - gcd(frames,burst) before the next input burst.
        // Retain a quarter of that common unit for phase jitter. Unknown
        // or mismatched endpoint cadence keeps the original full margin.
        const int common = outputBurst == burst ? std::gcd(frames, burst) : 0;
        // The optional resampling stream converts the available frame count
        // but passes through the underlying burst. Do not take a GCD between
        // different clocks. Reserve one input period in client units, rounded up.
        const bool converted = captureClock > 0 && clientRate > 0 && captureClock != clientRate;
        const auto margin = converted
            ? (1LL * burst * clientRate + captureClock - 1) / captureClock
            : burst - common + (common + 3) / 4;
        if (queued - frames <= margin) return;
        const int excess = std::min(capacity, queued - frames - static_cast<int>(margin));
        (void) stream.read(scratch, excess, 0);
    }
private:
    bool pending_ = true;
};

// Bounded transition at valid/missing boundaries only. No heap, no delay on
// contiguous valid audio, and no replay of stale buffers. State persists across
// arbitrary callback boundaries, including repeated completely empty reads.
class InputContinuity
{
public:
    explicit InputContinuity(int transitionFrames = 24) noexcept
        : span_(std::max(1, transitionFrames)) {}
    void reset() noexcept
    {
        remaining_ = 0;
        last_ = anchor_ = 0.0f;
        valid_ = false;
    }
    void process(float* data, int frames, int received) noexcept
    {
        if (data == nullptr || frames <= 0) return;
        received = std::clamp(received, 0, frames);
        segment(data, received, true);
        segment(data + received, frames - received, false);
    }
private:
    void segment(float* p, int count, bool valid) noexcept
    {
        if (count <= 0) return;
        if (valid != valid_)
        {
            valid_ = valid;
            anchor_ = last_;
            remaining_ = span_;
        }
        int i = 0;
        while (i < count && remaining_ > 0)
        {
            // Zero slope at both boundaries. A one-frame hole at 48 kHz
            // now attenuates a steady input by ~0.5% instead of ~4.2%.
            const float x = static_cast<float>(span_ - remaining_ + 1) / static_cast<float>(span_);
            const float t = x * x * (3.0f - 2.0f * x);
            const float target = valid ? p[i] : 0.0f;
            p[i] = anchor_ * (1.0f - t) + target * t;
            --remaining_;
            ++i;
        }
        if (!valid)
            std::fill(p + i, p + count, 0.0f);
        last_ = p[count - 1];
    }
    int span_, remaining_ = 0;
    float last_ = 0.0f, anchor_ = 0.0f;
    bool valid_ = false;
};

// The input and USB sink may advance at different rates. Poll on the existing
// timing worker only. An isolated delay, first burst or unknown measurement
// cannot arm the correction. Values are client frames, not queue capacities.
class MicBacklog
{
public:
    int observe(int queued, int burst, int callback, int capacity, int rate,
                int shortReads, bool enabled) noexcept
    {
        const bool interrupted = lastShorts_ != shortReads;
        lastShorts_ = shortReads;
        const int observed = std::max(burst, callback);
        const int group = std::max(observed, group_);
        group_ = observed;
        if (!enabled || rate < 8000 || rate > 192000 || burst <= 0 || callback <= 0 ||
            group > rate / 80 || capacity <= 0 || queued < 0 || queued > capacity ||
            shortReads < 0 || interrupted)
        {
            high_ = 0;
            active_ = false;
            return 0;
        }
        if (queued <= group * 2)
            active_ = false;
        if (queued >= group * 3)
        {
            if (++high_ >= 4) { active_ = true; high_ = 4; }
        }
        else high_ = 0;
        if (!active_) return 0;
        // One additional frame spread across 1024..4096 output samples.
        if (queued >= group * 6) return 1024;
        if (queued >= group * 4) return 1536;
        return queued >= group * 3 ? 2048 : 4096;
    }
private:
    int lastShorts_ = -1, group_ = 0, high_ = 0;
    bool active_ = false;
};

// Capability checks only. Android product names, connector types and route
// IDs must not determine whether a valid input is allowed to use the FIFO.
inline bool canTrackDuplex(int block, int channels, bool inputAAudio, bool outputAAudio,
                           int inputBurst, int outputBurst, int inputCapacity) noexcept
{
    return liveCaptureBlock(block) && channels >= 1 && channels <= 2 &&
           inputAAudio && outputAAudio && inputBurst > 0 && outputBurst > 0 &&
           inputCapacity >= inputBurst;
}

// Mono/stereo duplex capture. Prime once when opening
// the stream, then keep a bounded prefix of actual captured audio. An early
// output callback can consume that prefix without a wait or a silence splice.
// The recorder sees the same time series as monitoring, upstream of FX.
class CaptureReserve
{
public:
    static constexpr int limit = 384;
    static constexpr int maxRead = 8192;

    static int targetFor(int block, int rate, int burst, bool duplex) noexcept
    {
        if (!duplex || !autoLiveBlock(block) || rate < 8000 || rate > 192000 ||
            burst <= 0 || burst > rate / 160 || burst > limit) return 0;
        // Cover at least one whole short period, including 192/240/256-frame
        // endpoints, while bounding the added application delay to 6.25 ms.
        return std::min({limit, std::max(burst, rate / 200), burst * 2});
    }

    static int outputTarget(int block, int current, int burst, int capacity, int rate) noexcept
    {
        if (!autoLiveBlock(block) || rate < 8000 || rate > 192000 ||
            burst <= 0 || burst > 6LL * rate / 1000 || current <= 0 ||
            current > 2 * burst || capacity < 2 * burst) return 0;
        // Independent of input presence, layout and capture reserve. Do not
        // shrink a larger driver grant or resize a non-live stream.
        if (3 * burst <= capacity && 3 * burst <= rate / 128) return 3 * burst;
        return current < 2 * burst ? 2 * burst : 0;
    }

    // On a converted input, one 96-frame native burst can yield only
    // 88 or 89 client frames. Keep one extra period upstream after priming
    // so that steady pulls need not exhaust the converter on every read.
    // Only for 44.1 kHz low-latency streams with a deep input FIFO.
    static int sourceMargin(int target, int burst, int capacity, int rate, int clock) noexcept
    {
        if (rate != 44100 || (clock > 0 && clock != 48000) ||
            burst <= 0 || burst > rate / 400 || target != 2 * burst ||
            capacity < 6 * burst || target + burst > limit) return 0;
        return burst;
    }

    void reset(int target, int margin = 0) noexcept
    {
        target_ = std::clamp(target, 0, limit);
        prefill_ = target_ > 0 ? target_ + std::clamp(margin, 0, limit - target_) : 0;
        ready_ = target_ == 0;
        held_ = lowFrames_ = period_ = phase_ = stretched_ = 0;
        rescued_ = false;
    }
    int held() const noexcept { return held_; }
    bool ready() const noexcept { return ready_; }
    int stretched() const noexcept { return stretched_; }
    bool rescued() const noexcept { return rescued_; }
    int target() const noexcept { return target_; }

    // Called only AFTER a completely idle delivery and a nonempty
    // catch-up read. Replace the old prefix atomically on its sole owner
    // thread. Even immediate REC gets one contiguous microphone timeline.
    int replaceIdlePrefix(float* const* planes, int received, int slewHeld) noexcept
    {
        if (!ready_ || !target_ || received <= 0 || received > maxRead ||
            channels_ < 1 || channels_ > 2 || !planes) return 0;
        const int old = held_ + std::clamp(slewHeld, 0, 2);
        held_ = std::min({old, received, target_});
        for (int ch = 0; ch < channels_; ++ch)
        {
            const int first = received - held_;
            std::copy_n(planes[ch] + first, held_, saved_[ch]);
            history_[ch][0] = planes[ch][std::max(0, first - 2)];
            history_[ch][1] = planes[ch][std::max(0, first - 1)];
        }
        lowFrames_ = period_ = phase_ = 0;
        return old + received - held_;
    }

    int request(int frames, int storage, int channels, bool autoSync) noexcept
    {
        rescued_ = false;
        frames_ = frames;
        channels_ = channels;
        if (frames <= 0) return wanted_ = 0;
        if (frames > maxRead || storage < frames || channels < 1 || channels > 2)
            reset(0);
        if (!target_) return wanted_ = frames;

        // A slower microphone will eventually drain any fixed reserve. Only
        // replenish after a sustained low-water interval. Finish one active
        // fractional transition before returning to the exact-rate path.
        const bool low = ready_ && autoSync && held_ < target_ * 2 / 3;
        lowFrames_ = low ? std::min(2048, lowFrames_ + frames) : 0;
        if (period_ == 0 && lowFrames_ >= 1024)
            period_ = held_ < target_ / 3 ? 1024 : 2048;
        const int extra = period_ && phase_ + frames >= period_ ? 1 : 0;
        // Asking for more than the room in a single pull is safe: priming
        // can span several callbacks. Once ready, never re-prime during REC.
        const int fill = ready_ ? target_ : prefill_;
        return wanted_ = std::clamp(frames + fill - held_ - extra, 0, std::min(storage, maxRead));
    }

    int process(float* const* planes, int received) noexcept
    {
        received = std::clamp(received, 0, wanted_);
        if (frames_ <= 0 || !target_) return received;
        const int total = held_ + received;
        if (!ready_ && total < frames_ + prefill_)
        {
            for (int ch=0; ch<channels_; ++ch)
                std::copy_n(planes[ch], received, saved_[ch] + held_);
            held_ = total;
            return 0;
        }
        const bool hadAudio = ready_;
        ready_ = true;
        const bool wraps = period_ && phase_ + frames_ >= period_
                                   && total >= frames_ - 1 && total > 0;
        const int count = std::min(frames_, total + int(wraps));
        const int used = count - int(wraps);
        const int left = total - used;
        const int steps = period_ ? std::min(count, period_ - phase_) : 0;
        for (int ch=0; ch<channels_; ++ch)
        {
            auto* dst = planes[ch];
            std::copy_n(saved_[ch], held_, scratch_ + 2);
            std::copy_n(dst, received, scratch_ + 2 + held_);
            float* x = scratch_ + 2;
            x[-2]=history_[ch][0];
            x[-1]=history_[ch][1];
            // Delay the read position by one frame over a long ramp. Both
            // channels use the same phase, with no changes to sample count.
            for (int i=0; i<steps; ++i)
            {
                const float t = 1.f - float(phase_ + i + 1) / float(period_);
                if (t == 0.f) { dst[i] = x[i-1]; continue; }
                const float a=x[i-2], b=x[i-1], c=x[i], d=x[std::min(i+1,total-1)];
                dst[i] = b + t * ((c-b) + (t-1.f) *
                    (0.5f*(a-2.f*b+c) + (t+1.f)*((d-a)+3.f*(b-c))/6.f));
            }
            if (count > steps)
                std::copy_n(x + steps - int(wraps), count-steps, dst + steps);
            history_[ch][0] = x[used-2];
            history_[ch][1] = x[used-1];
            std::copy_n(x + used, left, saved_[ch]);
        }
        held_ = left;
        rescued_ = hadAudio && received < std::min(wanted_, frames_ - int(wraps)) && count == frames_;
        if (wraps) ++stretched_;
        phase_ += steps;
        if (wraps || count < frames_) period_ = phase_ = 0;
        return count;
    }

private:
    int target_=0, prefill_=0, held_=0, frames_=0, channels_=0, wanted_=0;
    int lowFrames_=0, period_=0, phase_=0, stretched_=0;
    bool ready_=true, rescued_=false;
    float history_[2][2] {};
    float saved_[2][maxRead + limit], scratch_[maxRead + limit + 2];
};

// Single producer, private to each Oboe input session. The exact-rate path
// does not copy, delay or interpolate input. Only a sustained, measured
// excess can provide lookahead. Both channels share one phase and read plan.
class MicSlew
{
public:
    void reset() noexcept
    {
        held_ = phase_ = period_ = adjusted_ = holdOff_ = 0;
        previous_[0] = previous_[1] = 0;
    }
    void forgetIdleTail(int rate) noexcept
    {
        // The telemetry worker may still report the old high level.
        // Keep the session's correction counter, forget its fractional read.
        held_ = phase_ = period_ = 0;
        holdOff_ = rate / 4;
    }
    int adjusted() const noexcept { return adjusted_; }
    int held() const noexcept { return held_; }
    int request(int frames, int storage, int channels, int period) noexcept
    {
        frames_ = frames;
        channels_ = channels;
        if (frames <= 0 || frames > 8192 || channels < 1 || channels > 2 || storage < frames)
        {
            held_ = phase_ = period_ = 0;
            return requested_ = frames;
        }
        holdOff_ = std::max(0, holdOff_ - frames);
        if (period_ == 0 && holdOff_ == 0 && period >= 1024 && period <= 4096 &&
            storage >= frames + 2 - held_)
            period_ = period;
        // Remainder from the last interpolation belongs to the next block.
        // On return to neutral it replaces one read, never a recorded frame.
        requested_ = std::max(0, frames + (period_ > 0 ? 2 : 0) - held_);
        return requested_;
    }

    int process(float* const* planes, int received) noexcept
    {
        if (frames_ <= 0) return 0;
        received = std::clamp(received, 0, requested_);
        if (period_ == 0 && held_ == 0) return received;
        const int available = held_ + received;
        const int count = std::min(frames_, available);
        const bool complete = period_ > 0 && available >= frames_ + 2;
        const int steps = complete ? std::min(count, period_ - phase_) : 0;
        const bool wraps = complete && phase_ + steps == period_;
        const int consumed = count + (wraps ? 1 : 0);
        const int remainder = available - consumed;
        for (int ch = 0; ch < channels_; ++ch)
        {
            float* const data = planes[ch];
            std::copy_n(tail_[ch], held_, scratch_);
            std::copy_n(data, received, scratch_ + held_);
            const float scale = complete ? 1.f / static_cast<float>(period_) : 0.f;
            for (int i = 0; i < steps; ++i)
            {
                const float a = i == 0 ? previous_[ch] : scratch_[i - 1];
                const float b = scratch_[i], c = scratch_[i+1], d = scratch_[i+2];
                const float t = static_cast<float>(phase_ + i) * scale;
                // Cubic Lagrange interpolation on [-1, 0, 1, 2].
                data[i] = b + t * ((c - b) + (t - 1.f) *
                    (0.5f * (a - 2.f*b + c) + (t + 1.f) * ((d - a) + 3.f*(b - c)) / 6.f));
            }
            if (!complete && phase_ > 0 && count > 1)
            {
                // A partial read can remove the lookahead without costing
                // any output. Ease the outstanding fraction back to zero.
                const float fraction = static_cast<float>(phase_) / static_cast<float>(period_);
                for (int i = 0; i < count - 1; ++i)
                {
                    const float t = fraction * static_cast<float>(count - 1 - i) / static_cast<float>(count - 1);
                    data[i] = scratch_[i] + t * (scratch_[i+1] - scratch_[i]);
                }
                data[count-1] = scratch_[count-1];
            }
            else
                std::copy_n(scratch_ + steps + (wraps ? 1 : 0), count - steps, data + steps);
            if (consumed > 0) previous_[ch] = scratch_[consumed - 1];
            std::copy_n(scratch_ + consumed, remainder, tail_[ch]);
        }
        held_ = remainder;
        phase_ += steps;
        if (wraps) ++adjusted_;
        if (!complete && period_ != 0) holdOff_ = 96000;
        if (!complete || wraps) phase_ = period_ = 0;
        return count;
    }
private:
    float scratch_[8194], tail_[2][2] {}, previous_[2] {};
    int held_ = 0, phase_ = 0, period_ = 0, adjusted_ = 0, holdOff_ = 0;
    int frames_ = 0, channels_ = 0, requested_ = 0;
};
}

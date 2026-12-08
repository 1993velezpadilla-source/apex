#pragma once
#include <JuceHeader.h>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <limits>

namespace DAW {

// One control writer (begin/cancel/prepare), one audio consumer. The packed
// generation and remaining duration prevent a stale audio step from
// overwriting a newly armed count-in. Configuration is immutable per generation.
class CountInCore
{
public:
    struct Step
    {
        int64_t elapsed = 0;
        int count = 0;
        double samplesPerBeat = 0.0;
        int beatsPerBar = 4;
        bool finished = false;
        uint32_t generation = 0;
    };

    void prepare(double sampleRate) noexcept
    {
        cancel();
        sampleRate_ = std::isfinite(sampleRate) && sampleRate > 0.0 ? sampleRate : 0.0;
    }

    void begin(int bars, double tempoBpm, int beatsPerBar, int beatUnit = 4) noexcept
    {
        const auto generation = nextGeneration();
        // Invalidate old snapshots before replacing their configuration.
        state_.store(pack(generation,0), std::memory_order_release);
        if (bars <= 0 || beatsPerBar <= 0 || beatUnit <= 0 || sampleRate_ <= 0.0 ||
            !std::isfinite(tempoBpm) || tempoBpm <= 0.0) return;

        const double beat = (60.0 / tempoBpm) * sampleRate_ * (4.0 / beatUnit);
        const double duration = beat * beatsPerBar * bars;
        if (!std::isfinite(duration) || beat < 1.0 || duration < 1.0 ||
            duration > std::numeric_limits<uint32_t>::max()) return;
        const auto total = static_cast<uint32_t>(std::llround(duration));
        totalSamples_.store(total, std::memory_order_relaxed);
        samplesPerBeat_.store(beat, std::memory_order_relaxed);
        beatsPerBar_.store(beatsPerBar, std::memory_order_relaxed);
        state_.store(pack(generation,total), std::memory_order_release);
    }

    void cancel() noexcept
    {
        state_.store(pack(nextGeneration(),0), std::memory_order_release);
    }

    Step advance(int numSamples) noexcept
    {
        auto previous = state_.load(std::memory_order_acquire);
        const auto remaining = static_cast<uint32_t>(previous);
        if (remaining == 0 || numSamples <= 0) return {};
        const auto total = totalSamples_.load(std::memory_order_relaxed);
        const auto beat = samplesPerBeat_.load(std::memory_order_relaxed);
        const auto beats = beatsPerBar_.load(std::memory_order_relaxed);
        if (total < remaining || beat < 1.0 || beats <= 0) return {};
        const auto count = static_cast<uint32_t>(std::min<uint64_t>(
            remaining,static_cast<uint64_t>(numSamples)));
        const auto generation = static_cast<uint32_t>(previous >> 32);
        const auto next = pack(generation,remaining-count);
        if (!state_.compare_exchange_strong(previous,next,std::memory_order_acq_rel,
                                            std::memory_order_acquire)) return {};
        return {static_cast<int64_t>(total-remaining),static_cast<int>(count),
                beat,beats,remaining==count,generation};
    }

    bool processBlock(int numSamples) noexcept { return advance(numSamples).finished; }
    bool isActive() const noexcept
    {
        return static_cast<uint32_t>(state_.load(std::memory_order_acquire)) != 0;
    }

    float getProgress() const noexcept
    {
        const auto before = state_.load(std::memory_order_acquire);
        const auto remaining = static_cast<uint32_t>(before);
        if (remaining == 0) return 1.0f;
        const auto total = totalSamples_.load(std::memory_order_relaxed);
        if (before != state_.load(std::memory_order_acquire) || total == 0 ||
            remaining > total) return 0.0f;
        return static_cast<float>(1.0-static_cast<double>(remaining)/total);
    }

    // Round beat positions before testing membership in the half-open slice.
    // Start one beat early so fractional beats rounded up onto a block start
    // are never lost. The count-in starts on its own accented beat zero.
    template <typename Emit>
    static void forEachBeat(const Step& step, Emit emit) noexcept
    {
        if (step.count <= 0 || step.samplesPerBeat < 1.0 || step.beatsPerBar <= 0)
            return;
        auto beat = std::max<int64_t>(0,static_cast<int64_t>(
            std::floor(step.elapsed/step.samplesPerBeat))-1);
        const auto end = step.elapsed+step.count;
        for (;; ++beat)
        {
            const auto position = std::llround(beat*step.samplesPerBeat);
            if (position >= end) break;
            if (position >= step.elapsed)
                emit(static_cast<int>(position-step.elapsed),beat%step.beatsPerBar==0);
        }
    }

private:
    static uint64_t pack(uint32_t generation,uint32_t remaining) noexcept
    {
        return (static_cast<uint64_t>(generation)<<32)|remaining;
    }
    uint32_t nextGeneration() const noexcept
    {
        return static_cast<uint32_t>(state_.load(std::memory_order_relaxed)>>32)+1u;
    }

    double sampleRate_ = 0.0; // control thread, prepare is drained
    std::atomic<uint64_t> state_{0};
    std::atomic<uint32_t> totalSamples_{0};
    std::atomic<double> samplesPerBeat_{0.0};
    std::atomic<int> beatsPerBar_{4};
};

} // namespace DAW

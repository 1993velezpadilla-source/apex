#pragma once
#include "CallbackAuditCore.h"
#include "../AudioEngineCore/AudioStreamingAdaptiveAdmissionCore.h"

namespace apex::streaming {
// Single owner; configure only with producer quiescent. No routing authority.
// Tick units cancel in the admission ratios; no clock conversion required.
class AdaptiveAdmissionTelemetry final {
public:
    using State = AdaptiveAdmission::State;
    void configure(bool physicalDevice, bool cleanEvidence, unsigned buffer,
                   std::uint32_t generation) noexcept {
        policy.configure(physicalDevice, cleanEvidence, buffer);
        expectedBuffer = buffer;
        expectedGeneration = generation;
        seen = false;
        lastSequence = 0;
    }
    State consume(const CallbackAuditRecord& r, bool xrunKnown, bool xrun,
                  bool streamingDeadlineKnown, bool streamingLate) noexcept {
        const bool contiguous = !seen || (lastSequence != UINT64_MAX && r.sequence == lastSequence + 1);
        seen = true;
        lastSequence = r.sequence;
        const bool valid = contiguous && r.streamGeneration == expectedGeneration &&
            r.numSamples > 0 && static_cast<unsigned>(r.numSamples) == expectedBuffer &&
            r.durationTicks >= 0 && r.periodTicks > 0 && xrunKnown && streamingDeadlineKnown;
        // Driver delivery jitter is not a streaming deadline miss.
        return policy.observe({static_cast<std::uint64_t>(r.durationTicks),
            static_cast<std::uint64_t>(r.periodTicks),
            streamingLate || r.deadlineMiss != 0, xrun, valid});
    }
    State current() const noexcept { return policy.current(); }
    static constexpr bool runtimeAuthorized() noexcept { return false; }
private:
    AdaptiveAdmission policy;
    unsigned expectedBuffer = 0;
    std::uint32_t expectedGeneration = 0;
    std::uint64_t lastSequence = 0;
    bool seen = false;
};

// Message-thread-only observer of the existing callback audit SPSC stream.
// RC5.2 has no per-callback driver xrun or streaming deadline evidence.
// Never infer either from delivery jitter or an aggregate device counter.
class AdaptiveAdmissionLiveObserver final {
public:
    using State = AdaptiveAdmission::State;
    void consume(const CallbackAuditRecord& r) noexcept {
        if (!seen || generation != r.streamGeneration) {
            seen = true;
            generation = r.streamGeneration;
            records = 0;
            inlineScoped = inlineEvents = inlineFaults = inlineInvalid = 0;
            // A callback record is not proof of a physical device or clean evidence.
            telemetry.configure(false, false,
                r.numSamples > 0 ? static_cast<unsigned>(r.numSamples) : 0u,
                generation);
        }
        ++records;
        if(r.streamingInlineScope == 1) {
            ++inlineScoped;
            inlineEvents += r.streamingInlineEvents;
            inlineFaults += r.streamingInlineFaultEvents;
        } else if(r.streamingInlineScope != 0) ++inlineInvalid;
        // Positive inline faults are diagnostic; absent faults are not
        // evidence of worker coverage or a clean device callback.
        telemetry.consume(r, false, false, false, false);
    }
    std::uint64_t observedRecords() const noexcept { return records; }
    std::uint64_t inlineScopedRecords() const noexcept { return inlineScoped; }
    std::uint64_t inlineObservedEvents() const noexcept { return inlineEvents; }
    std::uint64_t inlineFaultEvents() const noexcept { return inlineFaults; }
    std::uint64_t inlineInvalidRecords() const noexcept { return inlineInvalid; }
    std::uint32_t observedGeneration() const noexcept { return generation; }
    State current() const noexcept { return telemetry.current(); }
    static constexpr bool runtimeAuthorized() noexcept { return false; }
private:
    AdaptiveAdmissionTelemetry telemetry;
    std::uint64_t records = 0;
    std::uint64_t inlineScoped = 0, inlineEvents = 0, inlineFaults = 0;
    std::uint64_t inlineInvalid = 0;
    std::uint32_t generation = 0;
    bool seen = false;
};

// Off-thread interval evidence only. Neither source is callback-correlated;
// even a clean interval cannot authorize adaptive admission.
class NativeAdmissionIntervalEvidence final {
public:
    using U = std::uint64_t;
    enum class Status { unknown, unchanged, increased };
    using Counters = std::array<U, 8>;
    struct Result {
        Status driver = Status::unknown, streaming = Status::unknown;
        U driverDelta = 0;
        bool callbackEvidenceKnown = false;
    };
    Result sample(std::uint32_t generation, int xruns, const Counters& faults) noexcept {
        Result result;
        if (seen && generation == previousGeneration) {
            if (xruns >= 0 && previousXRuns >= 0 && xruns >= previousXRuns) {
                result.driverDelta = static_cast<U>(xruns) - static_cast<U>(previousXRuns);
                result.driver = result.driverDelta ? Status::increased : Status::unchanged;
            }
            bool monotonic = true, changed = false;
            for (std::size_t i=0; i<faults.size(); ++i) {
                monotonic = monotonic && faults[i] >= previousFaults[i];
                changed = changed || faults[i] > previousFaults[i];
            }
            if (monotonic) result.streaming = changed ? Status::increased : Status::unchanged;
        }
        seen = true;
        previousGeneration = generation;
        previousXRuns = xruns;
        previousFaults = faults;
        return result;
    }
    static constexpr const char* label(Status status) noexcept {
        switch (status) {
            case Status::unchanged: return "unchanged";
            case Status::increased: return "increased";
            default: return "unknown";
        }
    }
private:
    bool seen = false;
    std::uint32_t previousGeneration = 0;
    int previousXRuns = -1;
    Counters previousFaults{};
};
}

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
}

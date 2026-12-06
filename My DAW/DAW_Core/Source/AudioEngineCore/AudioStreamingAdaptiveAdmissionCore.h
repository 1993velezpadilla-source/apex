#pragma once
#include <cstdint>
namespace apex::streaming {
class AdaptiveAdmission final {
public:
    enum class State { blocked, observing, candidate, cooldown };
    struct Observation {
        std::uint64_t elapsedNs, budgetNs;
        bool late, underrun, valid;
    };
    void configure(bool physicalDevice, bool evidenceClean, unsigned buffer) noexcept {
        eligible = physicalDevice && evidenceClean && buffer >= 64;
        state = eligible ? State::observing : State::blocked;
        good = 0; remaining = 0;
    }
    State observe(Observation o) noexcept {
        if (!eligible) return State::blocked;
        if (!o.valid || !o.budgetNs || o.late || o.underrun ||
            o.elapsedNs >= o.budgetNs - o.budgetNs / 4) {
            good = 0; remaining = 4096;
            return state = State::cooldown;
        }
        if (state == State::cooldown) {
            if (remaining && --remaining == 0) state = State::observing;
            return state;
        }
        if (o.elapsedNs > o.budgetNs / 2) {
            good = 0;
            return state = State::observing;
        }
        if (good < 8192) ++good;
        if (good == 8192) state = State::candidate;
        return state;
    }
    State current() const noexcept { return state; }
    // Shadow policy only: no audio routing or runtime authorization.
    static constexpr bool runtimeAuthorized() noexcept { return false; }
private:
    bool eligible = false;
    State state = State::blocked;
    unsigned good = 0, remaining = 0;
};
}

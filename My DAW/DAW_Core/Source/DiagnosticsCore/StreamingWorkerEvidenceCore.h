#pragma once
#include "../AudioEngineCore/AudioStreamingLiveTelemetryCore.h"
#include <limits>

namespace apex::streaming {
// Research reducer. Workers return immutable value results through their
// existing completion mechanism; this class neither waits nor dispatches.
// Sole callback owner merges only results whose completion is established.
class StreamingWorkerEvidenceCore final {
public:
    using U=std::uint64_t;
    using Summary=DAW::AudioStreamingLiveTelemetryCore::CallbackSummary;
    struct Key { std::uint32_t generation=0; U sequence=0; };
    struct Result { Key key{}; unsigned worker=0; Summary summary{}; };
    void begin(Key key,U expectedMask) noexcept {
        key_=key; expected_=expectedMask; received_=0; sum_={}; invalid_=false;
    }
    bool merge(const Result& r) noexcept {
        if(r.key.generation!=key_.generation || r.key.sequence!=key_.sequence ||
           r.worker>=64 || r.summary.faultEvents>r.summary.events ||
           r.summary.selectedEvents>r.summary.events) { invalid_=true; return false; }
        const U bit=U{1}<<r.worker;
        if(!(expected_&bit) || (received_&bit) ||
           !fits(sum_.events,r.summary.events) ||
           !fits(sum_.faultEvents,r.summary.faultEvents) ||
           !fits(sum_.selectedEvents,r.summary.selectedEvents)) {
            invalid_=true; return false;
        }
        received_|=bit;
        sum_.events+=r.summary.events;
        sum_.faultEvents+=r.summary.faultEvents;
        sum_.selectedEvents+=r.summary.selectedEvents;
        return true;
    }
    bool complete() const noexcept {return !invalid_ && expected_!=0 && received_==expected_;}
    Summary summary() const noexcept {return sum_;}
    static constexpr bool runtimeAuthorized() noexcept {return false;}
private:
    static bool fits(U a,U b) noexcept {return b<=std::numeric_limits<U>::max()-a;}
    Key key_{};
    U expected_=0,received_=0;
    Summary sum_{};
    bool invalid_=false;
};
}

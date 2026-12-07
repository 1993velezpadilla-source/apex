#pragma once
#include <cstdint>

namespace DAW {
// Experimental, single-owner adaptive breaker. All timing inputs are
// measured by caller before publication. No waiting, allocation or locks.
// A fallback cannot recover a deadline that has already elapsed.
class AudioStreamingRuntimeProtectionCore final
{
public:
    using U=std::uint64_t;
    enum class Decision {allow,hardBudget,rollingBudget,recovery,invalidClock,latched};
    static constexpr unsigned window=8, strikeLimit=3;
    void armQuiescent() noexcept {history_=0;latched_=false;}
    void disarmQuiescent() noexcept {history_=0;latched_=true;}
    bool latched()const noexcept{return latched_;}
    Decision observe(U elapsed,U budget,bool recovered) noexcept
    {
        if(latched_)return Decision::latched;
        if(!budget)return trip(Decision::invalidClock);
        if(recovered)return trip(Decision::recovery);
        if(elapsed>budget/2)return trip(Decision::hardBudget);
        history_=static_cast<std::uint8_t>((unsigned(history_)<<1)|(elapsed>budget/4?1u:0u));
        unsigned strikes=0;
        for(unsigned i=0;i<window;++i)strikes+=(history_>>i)&1u;
        if(strikes>=strikeLimit)return trip(Decision::rollingBudget);
        return Decision::allow;
    }
private:
    Decision trip(Decision d)noexcept{latched_=true;return d;}
    std::uint8_t history_=0;
    bool latched_=true;
};
}

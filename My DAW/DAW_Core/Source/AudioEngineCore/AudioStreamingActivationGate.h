#pragma once
#include "AudioStreamingAdmissionCore.h"

namespace DAW {
// Research gate, not an audio publisher. All operations on one render/control
// owner, arm only when quiescent. Evidence must be supplied by a trusted,
// qualified harness for this exact immutable source/session/graph/config.
// No allocation, IO, locks or ownership changes in selectBlock.
class AudioStreamingActivationGate final
{
public:
    using U=std::uint64_t;
    static constexpr U minShadowFrames=81920,minCallbacks=320;
    struct Identity
    {
        U sourceRevision=0,session=0,graphRevision=0;
        unsigned rate=0,buffer=0,streams=0;
        constexpr bool valid() const noexcept
        {
            return sourceRevision&&session&&graphRevision&&(rate==44100||rate==48000)&&
                (buffer==32||buffer==64||buffer==128||buffer==256)&&
                streams&&streams<=AudioStreamingAdmissionCore::maxStreams;
        }
        constexpr bool same(const Identity& b)const noexcept
        {
            return sourceRevision==b.sourceRevision&&session==b.session&&graphRevision==b.graphRevision&&
                rate==b.rate&&buffer==b.buffer&&streams==b.streams;
        }
        constexpr U budgetNs()const noexcept{return rate?U(buffer)*1000000000ull/rate:0;}
    };
    struct Conditions
    {
        Identity identity{};
        bool explicitlyEnabled=false,platformQualified=false;
        bool immutableWav=false,identityPath=false,needsWholeBuffer=true;
        bool sourceRateMatches=false,exclusivePoolReady=false,workerReady=false;
        bool seekPrimed=false,residentFallbackReady=false;
    };
    struct Evidence
    {
        Identity identity{};
        U shadowObserved=0,shadowMatched=0,shadowMismatch=0;
        U shadowMissing=0,shadowFailed=0,shadowPadded=0;
        U callbacks=0,missing=0,failed=0,wrong=0,overruns=0,lateCompletions=0;
        U p99RenderNs=0,maxRenderNs=0;
        bool lifecycleCertified=false,diskCertified=false,performanceCertified=false;
    };
    enum class Route {resident,stream,unavailable};
    enum class Reason {disabled,configuration,compatibility,resources,evidence,quality,armed,runtimeFault};
    struct Decision {Route route=Route::resident;Reason reason=Reason::disabled;};
    struct Block
    {
        Identity identity{};
        bool residentBlockReady=false,streamBlockComplete=false;
        bool streamEligible=false,workerHealthy=false;
        unsigned frames=0,missing=0,failed=0,padded=0;
        bool deadlineExceeded=false;
    };
    static constexpr Decision evaluate(const Conditions& c,const Evidence& e) noexcept
    {
        const auto fallback=c.residentFallbackReady?Route::resident:Route::unavailable;
        if(!c.explicitlyEnabled)return {fallback,Reason::disabled};
        if(!c.identity.valid()||!c.platformQualified)return {fallback,Reason::configuration};
        if(!c.immutableWav||!c.identityPath||c.needsWholeBuffer||!c.sourceRateMatches)
            return {fallback,Reason::compatibility};
        if(!c.exclusivePoolReady||!c.workerReady||!c.seekPrimed||!c.residentFallbackReady)
            return {fallback,Reason::resources};
        if(!e.identity.same(c.identity)||!e.lifecycleCertified||!e.diskCertified||
            !e.performanceCertified||e.callbacks<minCallbacks||
            e.shadowObserved<minShadowFrames)
            return {fallback,Reason::evidence};
        const auto budget=c.identity.budgetNs();
        if(e.shadowObserved!=e.shadowMatched||e.shadowMismatch||e.shadowMissing||
            e.shadowFailed||e.shadowPadded||e.missing||e.failed||e.wrong||e.overruns||
            e.lateCompletions||!e.p99RenderNs||e.p99RenderNs>e.maxRenderNs||
            e.p99RenderNs>budget/4||e.maxRenderNs>budget/2)
            return {fallback,Reason::quality};
        return {Route::stream,Reason::armed};
    }
    Decision armQuiescent(const Conditions& c,const Evidence& e) noexcept
    {
        const auto d=evaluate(c,e);
        active_=d.route==Route::stream;identity_=active_?c.identity:Identity{};
        reason_=d.reason;return d;
    }
    void disarmQuiescent() noexcept
    {active_=false;identity_={};reason_=Reason::disabled;}
    // Caller renders into scratch first and selects exactly one complete
    // block before publication. A fault latches fallback until explicit rearm.
    // This does NOT recover a deadline already missed or implement a crossfade.
    Decision selectBlock(const Block& b) noexcept
    {
        if(active_&&(!identity_.same(b.identity)||!b.residentBlockReady||
            !b.streamBlockComplete||!b.streamEligible||!b.workerHealthy||
            !b.frames||b.frames>identity_.buffer||b.missing||b.failed||b.padded||
            b.deadlineExceeded))
        {active_=false;reason_=Reason::runtimeFault;}
        if(active_)return {Route::stream,Reason::armed};
        return {b.residentBlockReady?Route::resident:Route::unavailable,reason_};
    }
    bool active()const noexcept{return active_;}
private:
    Identity identity_{};
    bool active_=false;
    Reason reason_=Reason::disabled;
};
}

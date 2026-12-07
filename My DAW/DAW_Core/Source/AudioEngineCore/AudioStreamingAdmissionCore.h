#pragma once
#include "AudioStreamingPrefetchCore.h"
#include <cstdint>
#include <limits>

namespace DAW {
// Offline/control-thread planning only. No allocation, loading, publication,
// reservation or production activation. Caller serializes actual reservations
// and accounts for existing allocations (including shared source ownership).
struct AudioStreamingAdmissionCore final
{
    using Bytes=std::uint64_t;
    static constexpr Bytes MiB=1024ull*1024;
    static constexpr Bytes streamPcmBytes=
        (AudioStreamingCacheCore::slotCount*AudioStreamingCacheCore::maxFrames+
         AudioStreamingPrefetchCore::pageCount*AudioStreamingPrefetchCore::pageFrames+
         AudioStreamingCacheCore::maxFrames+
         AudioStreamingPrefetchCore::maxCallback)*2ull*sizeof(float);
    static constexpr unsigned maxStreams=8;
    enum class Choice {invalid, resident, streamCandidate, defer};
    enum class Reason {invalidMetadata, arithmeticOverflow, legacyRequired, smallSource,
                       streamingPreferred, residentFallback, insufficientBudget};
    struct Input
    {
        std::int64_t frames=0;
        unsigned channels=0;
        bool immutableWav=false;
        bool nativeIdentityPath=false;
        bool needsWholeBuffer=true; // normalize/stretch/reverse/etc; fail closed
        bool researchEnabled=false;
    };
    struct Budget
    {
        Bytes limit=0,used=0,headroom=0;
        unsigned streams=0;
        Bytes preferStreamingAbove=16*MiB;
    };
    struct Decision
    {
        Choice choice=Choice::invalid;
        Reason reason=Reason::invalidMetadata;
        Bytes residentBytes=0,streamBytes=streamPcmBytes,remaining=0;
    };
    static constexpr Decision decide(Input in,Budget b)noexcept
    {
        Decision d;
        if(in.frames<=0||in.channels==0||in.channels>64||b.streams>maxStreams)return d;
        const Bytes stride=Bytes(in.channels)*sizeof(float);
        if(Bytes(in.frames)>std::numeric_limits<Bytes>::max()/stride)
        {d.reason=Reason::arithmeticOverflow;return d;}
        d.residentBytes=Bytes(in.frames)*stride;
        d.remaining=b.used<=b.limit&&b.headroom<=b.limit-b.used
            ?b.limit-b.used-b.headroom:0;
        const bool residentFits=in.frames<=std::numeric_limits<int>::max()&&
            d.residentBytes<=d.remaining;
        const bool eligible=in.researchEnabled&&in.immutableWav&&in.nativeIdentityPath&&
            !in.needsWholeBuffer&&in.channels<=2;
        const bool streamFits=eligible&&b.streams<maxStreams&&
            streamPcmBytes<=d.remaining;
        if(residentFits&&(!eligible||d.residentBytes<=b.preferStreamingAbove||
                         d.residentBytes<=streamPcmBytes))
        {d.choice=Choice::resident;d.reason=eligible?Reason::smallSource:Reason::legacyRequired;}
        else if(streamFits)
        {d.choice=Choice::streamCandidate;d.reason=Reason::streamingPreferred;}
        else if(residentFits)
        {d.choice=Choice::resident;d.reason=Reason::residentFallback;}
        else
        {d.choice=Choice::defer;d.reason=Reason::insufficientBudget;}
        return d;
    }
};
}

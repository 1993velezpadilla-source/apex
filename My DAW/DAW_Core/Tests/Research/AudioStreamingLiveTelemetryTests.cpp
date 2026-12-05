#include "../../Source/AudioEngineCore/AudioStreamingLiveTelemetryCore.h"
#include <cstdio>
#include <cstdlib>
#include <thread>
#include <vector>
using T=DAW::AudioStreamingLiveTelemetryCore;
using O=T::Outcome;
void check(bool b){if(!b){std::fputs("STREAM_LIVE failure\n",stderr);std::abort();}}
int main()
{
    T t;
    constexpr unsigned writers=8,events=80000;
    std::atomic<unsigned> finished{0};
    std::vector<std::thread> workers;
    for(unsigned w=0;w<writers;++w)
        workers.emplace_back([&]{
            for(unsigned i=0;i<events;++i)
            {
                T::Event e;
                e.outcome=static_cast<O>(i%T::outcomes);
                e.frames=256;e.ticks=10;
                if(e.outcome==O::unavailable){e.missing=13;e.failed=7;e.padded=3;e.recoveryChunks=2;}
                if(e.outcome==O::mismatch)e.integrityFault=true;
                t.add(e);
            }
            finished.fetch_add(1,std::memory_order_release);
        });
    std::uint64_t snapshots=0;
    T::Snapshot previous{};
    do
    {
        const auto s=t.snapshot();
        for(std::size_t i=0;i<T::outcomes;++i)check(s.calls[i]>=previous.calls[i]);
        check(s.selectedFrames>=previous.selectedFrames&&s.totalTicks>=previous.totalTicks);
        check(s.missing>=previous.missing&&s.failed>=previous.failed&&s.padded>=previous.padded);
        check(s.recoveryChunks>=previous.recoveryChunks&&s.integrityFaults>=previous.integrityFaults);
        previous=s;++snapshots;
    }while(finished.load(std::memory_order_acquire)<writers);
    for(auto& w:workers)w.join();
    const auto s=t.snapshot();
    constexpr auto perOutcome=std::uint64_t(writers)*events/T::outcomes;
    for(auto n:s.calls)check(n==perOutcome);
    check(s.selectedFrames==perOutcome*256);
    check(s.missing==perOutcome*13&&s.failed==perOutcome*7&&s.padded==perOutcome*3);
    check(s.recoveryChunks==perOutcome*2&&s.integrityFaults==perOutcome);
    check(s.totalTicks==std::uint64_t(writers)*events*10);
    T::Event invalid;invalid.outcome=O::count;t.add(invalid);
    check(t.snapshot().calls==s.calls);
    std::printf("STREAM_LIVE events=%u writers=%u snapshots=%llu selected=%llu failures=0\n",
        writers*events,writers,(unsigned long long)snapshots,(unsigned long long)s.selectedFrames);
}

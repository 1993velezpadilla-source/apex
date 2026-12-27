// Portable Android Live Tune probe. Build with C++17 and assertions enabled.
#ifdef NDEBUG
#error This probe requires assertions
#endif
#ifndef JUCE_ANDROID
#define JUCE_ANDROID 1
#endif
#define APEX_VOCAL_REST_TEST 1
#include "../../Research/LiveTuneV3/Prototype/VocalPlaybackCache.h"
#include <cassert>
#include <cstdio>

using namespace apex::v3;

static void check(int rate,int block,int onset) {
    auto cache=VocalPlaybackCache::create(4096);
    auto ref=std::make_unique<VocalCorrectionPrototype>();
    auto live=std::make_unique<VocalCorrectionPrototype>();
    assert(cache);
    for(auto* engine:{ref.get(),live.get()})
        assert(engine->prepare(rate,TransportProfile::Live750us,AcquisitionProfile::ExperimentalRecent10ms));
    std::array<float,256> input{},expected{};
    const int phrase=rate/10;
    const int resume=onset+phrase+16384;
    unsigned restsAtRelease=0;
    for(int callback=0;callback<resume+phrase;callback+=block) {
        for(int start=0;start<block;start+=256) {
            const int n=std::min(256,block-start);
            const int at=callback+start;
            for(int i=0;i<n;++i) {
                const int t=at+i;
                input[i]=(t>=onset && t<onset+phrase)||t>=resume
                    ?float(.4*std::sin(1036.*t/rate)) : 0.f;
                if(t==onset)input[i]=1e-13f;
                if(t==onset+phrase)input[i]=-0.f;
            }
            const unsigned prior=cache->rests;
            ref->process(input.data(),expected.data(),n);
            cache->render(*live,input.data(),n,at,true,true);
            assert(!std::memcmp(input.data(),expected.data(),n*sizeof(float)));
            assert(VocalPlaybackCache::sameState(*ref,*live));
            if(at+n<=onset)assert(cache->rests==prior+1);
            if(at<=onset && at+n>onset)assert(cache->rests==prior);
            if(at<=onset+phrase && at+n>onset+phrase)restsAtRelease=cache->rests;
            if(at>=resume)assert(cache->rests>restsAtRelease);
        }
    }
}

int main() {
    unsigned cases=0;
    for(int sr:{8000,44100,48000,96000})
        for(int n:{16,240,256,257,265,287,512,960,2048})
            for(int onset:{17,int(std::ceil(sr*.04))-1,8191,8192,9001}) {
                check(sr,n,onset);
                ++cases;
            }
    std::printf("Live Tune Android: %u exact startup, tail, and resumed voice cases passed.\n",cases);
}

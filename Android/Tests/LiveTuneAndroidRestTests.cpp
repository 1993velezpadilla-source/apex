// Portable Android Live Tune probe. Build with C++17 and assertions enabled.
#ifdef NDEBUG
#error This probe requires assertions
#endif
#ifndef JUCE_ANDROID
#define JUCE_ANDROID 1
#endif
#ifndef APEX_LITE
#define APEX_LITE 1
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

#if APEX_LITE
static void wholeBlocks(int sr, int prepared) {
    auto cache=VocalPlaybackCache::create(4096,prepared);
    auto ref=std::make_unique<VocalCorrectionPrototype>();
    auto live=std::make_unique<VocalCorrectionPrototype>();
    assert(cache);
    auto reset=[&]{
        cache->interrupt();
        for(auto* engine:{ref.get(),live.get()})
            assert(engine->prepare(sr,TransportProfile::Live750us,AcquisitionProfile::ExperimentalRecent10ms));
    };
    reset();
    int skipped=0;
    std::array<float,2048> input{},expected{};
    for(int block=0;block<440;++block){
        const int n=std::array<int,12>{1,16,31,64,96,128,240,256,264,512,960,2048}[block%12];
        if(block==201)reset();
        if(block%100==0){
            Controls c;
            c.retuneMs=400.;
            c.vocalRange=static_cast<VocalRange>((block/100)%4);
            assert(ref->setControls(c)&&live->setControls(c));
        }
        const bool voice=block%100>=40 && block%100<55;
        for(int i=0;i<n;++i)input[i]=voice?float(.4*std::sin(.03*i)):0.f;
        if(block%100==20)input[n-1]=-0.f;
        if(block%100==30)input[n-1]=1.e-13f;
        const bool timeline=block%5!=0;
        const auto pos=(block%120)*256;
        const bool keep=timeline && cache->repeating(pos,n,48000);
        ref->process(input.data(),expected.data(),n);
        if(cache->trySilentBlock(*live,input.data(),n,timeline)){
            assert(!voice && block%100!=20 && block%100!=30);
            ++skipped;
        }else for(int i=0;i<n;i+=256){
            const int len=std::min(n-i,256);
            if(timeline)cache->render(*live,input.data()+i,len,pos+i,keep,true);
            else cache->renderWithoutReplay(*live,input.data()+i,len);
        }
        assert(!std::memcmp(expected.data(),input.data(),sizeof(float)*n));
        assert(VocalPlaybackCache::sameState(*ref,*live));
    }
    assert(skipped>0);
}
#endif

int main() {
#if APEX_LITE
    const auto bytes=[](int block){return VocalPlaybackCache::create(4096,block)->allocatedBytes();};
    assert(bytes(256)==bytes(2048) && bytes(256)<bytes(128) && bytes(128)<bytes(64));
    assert(bytes(64)<bytes(32) && bytes(32)==bytes(16));
    std::printf("Lite replay bytes for 16/64/128/256 frames: %zu %zu %zu %zu\n",
                bytes(16),bytes(64),bytes(128),bytes(256));
    for(int sr:{8000,44100,48000,96000})
        for(int prepared:{16,64,128,240,256,512,960,2048})wholeBlocks(sr,prepared);
#endif
    unsigned cases=0;
    for(int sr:{8000,44100,48000,96000})
        for(int n:{16,240,256,257,265,287,512,960,2048})
            for(int onset:{17,int(std::ceil(sr*.04))-1,8191,8192,9001}) {
                check(sr,n,onset);
                ++cases;
            }
    std::printf("Live Tune Android: %u exact startup, tail, and resumed voice cases passed.\n",cases);
}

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
    ref->useReferenceForTests();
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
// Check the exact write cursor and all retained samples independently of
// the engine. The same helper is used by both active and bypassed inserts.
static void historyWrap(){
    std::array<float,8192> source{},actual{},reference{};
    for(int i=0;i<int(source.size());++i){
        source[i]=float(i-2000)*.0001f;
        if(i%97==0)source[i]=-0.f;
        if(i%171==0)source[i]=std::numeric_limits<float>::infinity();
        if(i%251==0)source[i]=std::numeric_limits<float>::quiet_NaN();
    }
    for(int size:{320,1764,1920,3840,8192}){
        int write=size-1,expected=write;
        actual.fill(0.f);
        reference.fill(0.f);
        for(int n:{0,1,7,255,256,257,513,8192}){
            for(int k=0;k<n;++k){
                reference[expected]=std::isfinite(source[k])?source[k]:0.f;
                expected=(expected+1)%size;
            }
            detail::writeVoiceHistory(actual.data(),size,write,source.data(),n);
            assert(write==expected);
            assert(!std::memcmp(actual.data(),reference.data(),sizeof(actual)));
        }
    }
}

// The 40 ms detector still sees older pitched samples after release.
// Only a full positive-zero recent window may skip the detector. Compare
// output and the retained controller/shifter state through reacquisition.
static void recentSilence(){
    auto controller=std::make_unique<CorrectionController>();
    auto ref=std::make_unique<VocalCorrectionPrototype>();
    auto lite=std::make_unique<VocalCorrectionPrototype>();
    ref->useReferenceForTests();
    std::array<float,4096> input{},expected{},actual{};
    std::array<double,4096> ratios{};
    for(int sr:{8000,8001,11025,16000,44100,48000,88200,96000}){
        const int recent=int(std::round(sr*.012));
        constexpr auto profile=AcquisitionProfile::ExperimentalRecent10ms;
        for(int test=0;test<5;++test){
            assert(controller->prepare(sr,profile));
            const int window=controller->analysisWindow(),hop=controller->analysisHop();
            assert(window<=int(input.size()) && recent>hop);
            for(auto* e:{ref.get(),lite.get()})
                assert(e->prepare(sr,TransportProfile::Live750us,profile));
            const auto run=[&](int n,bool skip){
                const auto before=controller->skippedRecentAnalyses;
                controller->process(input.data(),ratios.data(),n);
                assert(controller->skippedRecentAnalyses==before+unsigned(skip));
                ref->process(input.data(),expected.data(),n);
                lite->process(input.data(),actual.data(),n);
                assert(!std::memcmp(actual.data(),expected.data(),n*sizeof(float)));
                assert(VocalPlaybackCache::sameState(*ref,*lite));
            };
            for(int i=0;i<window;++i)input[i]=float(.4*std::sin(1382.3*i/sr));
            run(window,false);
            input.fill(0.f);
            // Align the oldest sample in the 12 ms suffix with the first
            // of two hops. A signed zero or tiny value at either edge
            // must still use the normal detector path.
            if(test==1)input[2*hop-recent]=-0.f;
            if(test==2)input[2*hop-recent]=1.e-13f;
            run(hop,false);
            input.fill(0.f);
            if(test==3)input[hop-1]=-0.f;
            if(test==4)input[hop-1]=1.e-13f;
            run(hop,test==0);
            input.fill(0.f);
            run(hop,test<3);
            run(hop,true);
            for(int i=0;i<window;++i)input[i]=float(.3*std::sin(1741.8*i/sr));
            for(int i=0;i<6;++i)run(hop,false);
        }
    }
    assert(!controller->prepare(7999,AcquisitionProfile::ExperimentalRecent10ms));
    assert(!controller->prepare(96001,AcquisitionProfile::ExperimentalRecent10ms));
    assert(controller->prepare(48000,AcquisitionProfile::ExperimentalRaw10ms));
    input.fill(0.f);
    const auto before=controller->skippedRecentAnalyses;
    controller->process(input.data(),ratios.data(),controller->analysisWindow());
    assert(controller->skippedRecentAnalyses==before);
    std::puts("Live Tune Lite: exact recent silence, boundary and resumed voice cases passed.");
}

// Compare the optimized analysis to the original all-lag schedule,
// including transform-size transitions and both sides of voiced cutoffs.
static void comparePeaks(){
    auto ref=std::make_unique<PitchDetector>();
    auto lite=std::make_unique<PitchDetector>();
    ref->forceReference=true;
    assert(!ref->liteSchedule() && lite->liteSchedule());
    std::array<float,8192> frame{};
    unsigned seed=11;
    for(int sr:{44100,48000,88200,96000}){
        for(int n:{int(.04*sr),4096,4097,8192}){
            for(auto limits:{rangeLimits(VocalRange::Full),rangeLimits(VocalRange::Soprano)}){
                for(double hz:{limits.low,133.1,247.7,limits.high}){
                    for(double noise:{0.,.12,.24,1.}){
                        for(int i=0;i<n;++i){
                            seed=seed*1664525u+1013904223u;
                            const double phi=6.283185307179586*hz*i/sr;
                            frame[i]=float(.19+.3*std::sin(phi)+.06*std::sin(3*phi)
                                           +noise*(double(seed)/4294967296.-.5));
                        }
                        for(double floor:{.5,.7,.8,.9,1.}){
                            const auto run=[&](PitchDetector& d){
                                return d.analyze(frame.data(),n,sr,limits.low,limits.high,
                                                 false,.004,true,floor);
                            };
                            const auto a=run(*ref),b=run(*lite);
                            assert(a.voiced==b.voiced && a.hz==b.hz && a.confidence==b.confidence);
                        }
                    }
                }
            }
        }
    }
}

// All sixteen inserts reach the analysis hop in the same host callback.
// Alternate pitched material, consonants and long tails, with different
// controls, in-place audio, bypass history and irregular callback sizes.
static void stackedVoices(){
    constexpr int tracks=16,rate=48000;
    auto ref=std::make_unique<VocalCorrectionPrototype[]>(tracks);
    auto live=std::make_unique<VocalCorrectionPrototype[]>(tracks);
    for(int k=0;k<tracks;++k){
        ref[k].useReferenceForTests();
        for(auto* e:{&ref[k],&live[k]}){
            assert(e->prepare(rate,TransportProfile::Live750us,AcquisitionProfile::ExperimentalRecent10ms));
            assert(e->nominalDelaySamples()==36);
        }
    }
    std::array<float,1024> input{},expected{};
    constexpr int sizes[]={1,16,47,64,127,128,192,240,256,317,480,512,1024};
    unsigned seed=1067;
    int mostVoiced=0;
    for(int block=0,pos=0;pos<rate*2;++block){
        const int n=sizes[block%13];
        int voiced=0;
        for(int k=0;k<tracks;++k){
            if(block%67==0){
                Controls c;
                c.vocalRange=static_cast<VocalRange>((k+block/67)%4);
                c.tracking=(k%3)*50.;
                c.retuneMs=std::array<double,4>{0.,20.,110.,400.}[k%4];
                // Wide intervals exercise both directions of live splicing.
                if(k>=12){
                    c.mask=1;
                    c.root=unsigned((k+5*(block/67))%12);
                    c.humanize=.75;
                    c.flexTune=.25;
                }
                assert(ref[k].setControls(c) && live[k].setControls(c));
            }
            for(int i=0;i<n;++i){
                seed=seed*1664525u+1013904223u;
                const int at=pos+i,part=(at/12000)%4;
                const double phi=(114.1+18*k)*6.283185307179586*at/rate;
                input[i]=part==2?float(.15*(double(seed)/4294967296.-.5)):
                         part==3?0.f:float(.2*std::sin(phi)+.08*std::sin(2*phi));
            }
            if(block%61==8)input[n/2]=std::numeric_limits<float>::infinity();
            if(block%89==30){
                for(auto* e:{&ref[k],&live[k]})e->ingestBypassed(input.data(),n);
            }else{
                ref[k].process(input.data(),expected.data(),n);
                live[k].process(input.data(),input.data(),n);
                assert(!std::memcmp(input.data(),expected.data(),n*sizeof(float)));
            }
            assert(VocalPlaybackCache::sameState(ref[k],live[k]));
            if(live[k].detectedHz()>0.)++voiced;
        }
        mostVoiced=std::max(mostVoiced,voiced);
        pos+=n;
    }
    assert(mostVoiced==tracks);
}
static void wholeBlocks(int sr, int prepared) {
    auto cache=VocalPlaybackCache::create(4096,prepared);
    auto ref=std::make_unique<VocalCorrectionPrototype>();
    auto live=std::make_unique<VocalCorrectionPrototype>();
    ref->useReferenceForTests();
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
    historyWrap();
    recentSilence();
    comparePeaks();
    stackedVoices();
    std::puts("Live Tune Lite: exact detector peaks and 16 concurrent voices passed.");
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

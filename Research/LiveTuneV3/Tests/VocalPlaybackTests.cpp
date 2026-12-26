#define APEX_VOCAL_REST_TEST 1
#include "../Prototype/VocalPlaybackCache.h"
#include "../../../My DAW/DAW_Core/Source/PluginHostCore/VocalPlaybackScope.h"
#include <cassert>
#include <cstdio>
#include <vector>
using namespace apex::v3;
static int memoryMiB=0;
static_assert(VocalPlaybackCache::replayFrames(0)==327680);
static_assert(VocalPlaybackCache::replayFrames(-1)==327680);
static_assert(VocalPlaybackCache::replayFrames(4097)==327680);
static_assert(VocalPlaybackCache::replayFrames(4096)==147456);
static_assert(VocalPlaybackCache::replayFrames(4000)==147456);
static_assert(VocalPlaybackCache::replayFrames(2048)==147456);
static void test(int rate,int count){
    auto cache=VocalPlaybackCache::create(memoryMiB);
    assert(cache);
    auto live=std::make_unique<VocalCorrectionPrototype>();
    auto ref=std::make_unique<VocalCorrectionPrototype>();
    // The 16-frame index holds 4608 slices. Keep the hit-rate check
    // within that window and cover eviction in the mixed-size test.
    const int frames=std::min(rate*2,count==16?65536:110000);
    std::vector<float> voice(frames);
    for(int i=0;i<frames;++i)
        voice[i]=float(.7*std::sin(.027*i+.3*std::sin(i*.00087))+.08*std::cos(.052*i));
    std::array<float,256> a{},b{};
    for(int repeat=0;repeat<6;++repeat){
        for(auto* e:{ref.get(),live.get()}){
            assert(e->prepare(rate,TransportProfile::Live750us,AcquisitionProfile::ExperimentalRecent10ms));
            assert(e->setControls({}));
        }
        cache->interrupt();
        const auto prior=cache->reusedBlocks();
        for(int offset=0;offset+count<=frames;offset+=count){
            std::copy_n(voice.data()+offset,count,a.data());
            if(repeat==2 && offset/count==frames/(count*2))a[count-1]*=-.71f;
            if(repeat==3 && offset>frames/2){
                Controls c;c.tracking=23;c.flexTune=.3;c.retuneMs=6;c.humanize=.2;c.root=7;c.mask=0x5ad;
                assert(live->setControls(c)&&ref->setControls(c));
            }
            if(repeat==4 && offset>frames/3 && offset<frames/2){
                cache->interrupt();live->ingestBypassed(a.data(),count);ref->ingestBypassed(a.data(),count);
                continue;
            }
            ref->process(a.data(),b.data(),count);
            cache->render(*live,a.data(),count,repeat==5?-1:offset,true,count==16);
            assert(std::memcmp(a.data(),b.data(),count*sizeof(float))==0);
            assert(live->targetNote()==ref->targetNote()&&live->detectedHz()==ref->detectedHz());
        }
        if(repeat==0||repeat==5)assert(cache->reusedBlocks()==prior);
        if(repeat==1)assert(cache->reusedBlocks()-prior>unsigned(frames/count)*.80);
    }
}
static void continuous(int loop){
    auto cache=VocalPlaybackCache::create(memoryMiB);
    auto ref=std::make_unique<VocalCorrectionPrototype>();
    auto live=std::make_unique<VocalCorrectionPrototype>();
    for(auto* e:{ref.get(),live.get()})
        assert(e->prepare(48000,TransportProfile::Live750us,AcquisitionProfile::ExperimentalRecent10ms));
    std::array<float,128> input{},out{};
    // Exercise unaligned wraps, a tail longer than the retained history,
    // very low nonzero samples, changes during a rest and several ring laps.
    for(int pass=0;pass<10;++pass){
        for(int pos=0;pos<loop;pos+=128){
            const int n=std::min(128,loop-pos);
            if(pass==6&&pos==128*440){
                Controls c;c.retuneMs=380;c.humanize=.8;c.tracking=22;
                assert(ref->setControls(c)&&live->setControls(c));
            }
            for(int i=0;i<n;++i){
                input[i]=pos>18000&&pos<63000?0.f:float(.43*std::sin(.027*(pos+i)));
                if(pass==4 && pos+i==51000)input[i]=1.e-13f;
            }
            ref->process(input.data(),out.data(),n);
            cache->render(*live,input.data(),n,pos,cache->repeating(pos,n,pass<3?0:loop));
            assert(std::memcmp(input.data(),out.data(),n*sizeof(float))==0);
            assert(ref->detectedHz()==live->detectedHz() && ref->targetNote()==live->targetNote());
        }
    }
}
static void adaptive(int sr){
    auto cache=VocalPlaybackCache::create(memoryMiB);
    auto ref=std::make_unique<VocalCorrectionPrototype>();
    auto live=std::make_unique<VocalCorrectionPrototype>();
    assert(cache);
    for(auto* e:{ref.get(),live.get()})
        assert(e->prepare(sr,TransportProfile::Live750us,AcquisitionProfile::ExperimentalRecent10ms));
    std::array<float,96> input{},out{};
    constexpr int length=150057;
    for(int pass=0;pass<5;++pass){
        for(int pos=0;pos<length;){
            const int block=pos<100000?16:pos<110000?32:pos<130000?96:16;
            const int n=std::min(block,length-pos);
            for(int i=0;i<n;++i){
                const int t=pos+i;
                input[i]=(t>=27000 && t<47009)||(t>=80000 && t<135057)
                    ?0.f:float(.4*std::sin(.03*t));
                if(pass==2 && t==44000)input[i]=1.e-13f;
            }
            ref->process(input.data(),out.data(),n);
            cache->render(*live,input.data(),n,pos,pass!=0,true);
            assert(std::memcmp(input.data(),out.data(),n*sizeof(float))==0);
            assert(ref->detectedHz()==live->detectedHz() && ref->targetNote()==live->targetNote());
            pos+=n;
        }
    }
}
static void stoppedTrack(int rate,int block){
    auto cache=VocalPlaybackCache::create(memoryMiB);
    auto ref=std::make_unique<VocalCorrectionPrototype>();
    auto live=std::make_unique<VocalCorrectionPrototype>();
    assert(cache);
    std::array<float,256> input{},out{};
    const auto reset=[&]{
        cache->interrupt();
        for(auto* e:{ref.get(),live.get()})
            assert(e->prepare(rate,TransportProfile::Live750us,AcquisitionProfile::ExperimentalRecent10ms));
    };
    reset();
    // A loop must not leak into stopped processing. As in the processor,
    // large callbacks are split into chunks of at most 256 samples.
    assert(cache->repeating(50000,block,rate));
    for(int stage=0;stage<10;++stage){
        const unsigned prior=cache->rests;
        if(stage==7)reset();
        Controls c;c.retuneMs=390;c.humanize=.6;c.tracking=30;
        if(stage>=4)c.vocalRange=VocalRange::AltoTenor;
        assert(ref->setControls(c)&&live->setControls(c));
        const bool voice=stage==1||stage==3||stage==5||stage==8||stage==9;
        for(int pos=0;pos<24576;pos+=block){
            for(int off=0;off<block;off+=256){
                const int n=std::min(256,block-off);
                for(int i=0;i<n;++i){
                    const int t=pos+off+i;
                    input[i]=voice?float(.23*std::cos(.035*t)):0.f;
                    if(stage==2 && t==12001)input[i]=1.e-13f;
                }
                if(stage==5){
                    cache->interrupt();
                    ref->ingestBypassed(input.data(),n);
                    live->ingestBypassed(input.data(),n);
                }else{
                    ref->process(input.data(),out.data(),n);
                    if(stage==9)cache->render(*live,input.data(),n,pos+off,false,true);
                    else cache->renderWithoutReplay(*live,input.data(),n);
                    assert(!std::memcmp(input.data(),out.data(),sizeof(float)*n));
                }
            }
            if(pos==0||pos%4096==0)assert(VocalPlaybackCache::sameState(*ref,*live));
        }
        assert(VocalPlaybackCache::sameState(*ref,*live));
        assert(cache->reusedBlocks()==0);
        if(stage==0)assert(!cache->repeating(0,block,0));
        if(voice)assert(cache->rests==prior);
        else assert(cache->rests>prior);
    }
}
static void rehearsalWindow(){
    auto c=VocalPlaybackCache::create(memoryMiB);
    assert(c);
    for(int i=0;i<12000;i+=128)assert(!c->repeating(i,128,0));
    assert(c->repeating(0,128,0));
    assert(c->repeating(128,128,0));
    assert(!c->repeating(20000,128,0));
    assert(c->repeating(20128,128,96000));
    assert(!c->repeating(20256,128,500000));
    c->interrupt();
    assert(!c->repeating(0,128,0));
    assert(!c->repeating(600000,128,0));
    assert(!c->repeating(0,128,0));
    assert(!c->repeating(-1,128,96000));
    {apex::VocalPlaybackScope scope(10,44);assert(apex::VocalPlaybackScope::loopFrames==44);}
    assert(apex::VocalPlaybackScope::loopFrames==0);
}
static void checkProfile(){
    rehearsalWindow();
    continuous(96000);continuous(95573);
    continuous(170011); // fallback on the 4 GiB profile, replay on desktop
    {apex::VocalPlaybackScope outer(401);{apex::VocalPlaybackScope inner(-1);assert(apex::VocalPlaybackScope::position==-1);}
     assert(apex::VocalPlaybackScope::position==401);}
    assert(apex::VocalPlaybackScope::position==-1);
    for(int sr:{44100,48000,96000}){
        adaptive(sr);
        for(int n:{16,32,64,96,128,192,256,512,1024,2048})stoppedTrack(sr,n);
        for(int n:{16,32,64,96,128,192,256})test(sr,n);
    }
    std::puts("Rest: 30 rate/block combinations, voice onset, tails, bypass, reset and resumed playback identical.");
    std::printf("Replay: 21 rate/block combinations, adaptive 16/32/96, changes, bypass and fallback identical. %zu bytes per cache\n",sizeof(VocalPlaybackCache)+2*sizeof(float)*VocalPlaybackCache::replayFrames(memoryMiB));
}
int main(){
    for(int ram:{0,4096}){
        memoryMiB=ram;
        checkProfile();
        std::array<std::unique_ptr<VocalPlaybackCache>,32> simultaneous;
        for(auto& p:simultaneous){
            p=VocalPlaybackCache::create(ram);
            assert(p && p->repeating(0,128,170011)==(ram==0));
        }
        assert(!VocalPlaybackCache::create(ram));
        simultaneous[0].reset();
        assert(VocalPlaybackCache::create(ram));
    }
}

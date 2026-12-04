#include "../../Source/AudioEngineCore/AudioStreamingPrefetchCore.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <thread>
#include <vector>

using P=DAW::AudioStreamingPrefetchCore;
using Pos=P::Position;
using Clock=std::chrono::steady_clock;
using U=std::uint64_t;
void check(bool ok){if(!ok){std::fputs("STREAM_PLAYBACK invariant failure\n",stderr);std::abort();}}
float sample(Pos p,int ch)noexcept{return float((U(p)%251+U(ch)*31)%251+1)/256.f;}
void run(int count,unsigned delayUs)
{
    auto p=std::make_unique<P>();
    constexpr int blocks=512;
    std::atomic<bool> stop{false},hold{false},held{false};
    std::atomic<unsigned> serviced{0};
    std::thread worker([&]{
        while(!stop.load(std::memory_order_acquire)){
            if(hold.load(std::memory_order_acquire)){
                held.store(true,std::memory_order_release);
                while(hold.load(std::memory_order_acquire)&&!stop.load(std::memory_order_acquire))
                    std::this_thread::sleep_for(std::chrono::microseconds(50));
                held.store(false,std::memory_order_release);continue;
            }
            if(p->cache().serviceOne([&](const P::Cache::Key& k,float* l,float* r){
                if(delayUs)std::this_thread::sleep_for(std::chrono::microseconds(delayUs));
                for(int i=0;i<k.count;++i){l[i]=sample(k.start+i,0);r[i]=sample(k.start+i,1);}
                return k.count;
            }))serviced.fetch_add(1,std::memory_order_release);
            else std::this_thread::sleep_for(std::chrono::microseconds(50));
        }
    });
    const auto waitUntil=[&](auto pred){
        const auto limit=Clock::now()+std::chrono::seconds(5);
        while(!pred()){check(Clock::now()<limit);std::this_thread::sleep_for(std::chrono::microseconds(50));}
    };
    Pos pos=0;check(p->prefetch(pos));waitUntil([&]{return serviced.load(std::memory_order_acquire)>=4;});
    check(p->prefetch(pos));
    std::array<float,256> l{},r{};
    std::array<double,blocks> timing{};
    U pcm=0,miss=0,hit=0,forcedMiss=0,steadyMiss=0;
    unsigned over=0,missCallbacks=0;
    const double budget=double(count)*1e6/44100.;
    const auto period=std::chrono::nanoseconds(U(count)*1000000000ull/44100);
    auto next=Clock::now();
    for(int b=0;b<blocks;++b){
        if(b==128){
            hold.store(true,std::memory_order_release);
            waitUntil([&]{return held.load(std::memory_order_acquire);});
            pos=Pos(1000)*P::pageFrames+17; // discontinuity, no new worker service
        }
        if(b==136){
            hold.store(false,std::memory_order_release);
            waitUntil([&]{return !held.load(std::memory_order_acquire);});
            next=Clock::now();
        }
        if(b==384)pos=Pos(2000)*P::pageFrames+P::pageFrames-13;
        l.fill(9.f);r.fill(9.f);
        const auto t0=Clock::now();
        const auto result=p->render(pos,count,l.data(),r.data(),256);
        const double elapsed=std::chrono::duration<double,std::micro>(Clock::now()-t0).count();
        timing[b]=elapsed;over+=elapsed>budget;
        check(result.valid&&result.failed==0&&result.padded==0);
        int observedMiss=0;
        for(int i=0;i<count;++i){
            const bool zero=l[i]==0.f&&r[i]==0.f;
            if(zero)++observedMiss;
            else check(l[i]==sample(pos+i,0)&&r[i]==sample(pos+i,1));
            pcm+=2;
        }
        check(observedMiss==result.missing);
        if(b>=128&&b<136){check(observedMiss==count);forcedMiss+=observedMiss;}
        if(b<128)steadyMiss+=observedMiss;
        miss+=observedMiss;hit+=count-observedMiss;missCallbacks+=observedMiss>0;
        if(count<256)check(l[count]==9.f&&r[count]==9.f);
        pos+=count;next+=period;std::this_thread::sleep_until(next);
    }
    stop.store(true,std::memory_order_release);hold.store(false,std::memory_order_release);worker.join();
    check(hit+miss==U(blocks)*count);check(pcm==U(blocks)*count*2);
    check(forcedMiss==U(8)*count);
    std::sort(timing.begin(),timing.end());
    std::printf("STREAM_PLAYBACK frames=%d delay_us=%u callbacks=%d pcm=%llu hit=%llu missing=%llu forced_missing=%llu startup_steady_missing=%llu miss_callbacks=%u serviced=%u p99_us=%.3f max_us=%.3f over=%u failures=0\n",
       count,delayUs,blocks,(unsigned long long)pcm,(unsigned long long)hit,(unsigned long long)miss,(unsigned long long)forcedMiss,(unsigned long long)steadyMiss,missCallbacks,serviced.load(),timing[506],timing.back(),over);
}
int main(){for(int n:{32,64,128,256})for(unsigned delay:{0u,1000u,10000u})run(n,delay);}

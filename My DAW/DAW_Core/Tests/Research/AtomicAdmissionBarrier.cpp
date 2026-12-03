// Offline QA only. One protector and one reservation owner. A reservation
// linearizes at CAS, not at worker start; pre-close work may finish afterward.
#include "PersistentFanoutPool.h"
#include <cstdio>
#include <cmath>
namespace {
class Barrier {
    static_assert(std::atomic<unsigned>::is_always_lock_free,"lock-free state required");
    static constexpr unsigned closed=1,busy=2;
    std::atomic<unsigned> state_{0};
public:
    bool reserve() noexcept {unsigned expected=0;return state_.compare_exchange_strong(expected,busy,std::memory_order_acq_rel,std::memory_order_acquire);}
    bool protect() noexcept {return (state_.fetch_or(closed,std::memory_order_acq_rel)&busy)!=0;}
    void reopen() noexcept {state_.fetch_and(~closed,std::memory_order_release);}
    void release() noexcept {state_.fetch_and(~busy,std::memory_order_release);}
    unsigned state() const noexcept {return state_.load(std::memory_order_acquire);}
};
std::uint64_t checks=0,failures=0;
void check(bool ok) noexcept {++checks;if(!ok)++failures;}
void sequential(){Barrier b;check(b.reserve());check(!b.reserve());check(b.protect());check(b.state()==3);check(!b.reserve());b.reopen();check(b.state()==2);check(!b.reserve());check(b.protect());b.release();check(b.state()==1);check(!b.reserve());b.reopen();check(b.state()==0);check(b.reserve());b.release();check(b.state()==0);}
void race(){
    constexpr unsigned rounds=16384;
    Barrier b;std::atomic<unsigned> start{0},attempted{0},finish{0},released{0};
    bool accepted=false;unsigned before=0,after=0,concurrent=0;
    // Phase handshakes are QA only; no waiting in the Barrier itself.
    std::thread coordinator([&]{for(unsigned r=1;r<=rounds;++r){
        while(start.load(std::memory_order_acquire)!=r)std::this_thread::yield();
        accepted=b.reserve();attempted.store(r,std::memory_order_release);
        while(finish.load(std::memory_order_acquire)!=r)std::this_thread::yield();
        if(accepted)b.release();
        released.store(r,std::memory_order_release);
    }});
    for(unsigned r=1;r<=rounds;++r){
        const unsigned mode=r%3;bool occupied=false;
        if(mode==0){occupied=b.protect();start.store(r,std::memory_order_release);++before;}
        else {start.store(r,std::memory_order_release);if(mode==1){while(attempted.load(std::memory_order_acquire)!=r)std::this_thread::yield();++after;}else ++concurrent;occupied=b.protect();}
        while(attempted.load(std::memory_order_acquire)!=r)std::this_thread::yield();
        check(accepted==occupied);check(b.state()==(occupied?3u:1u));check(!b.reserve());
        if(mode==0)check(!accepted);
        if(mode==1)check(accepted);
        finish.store(r,std::memory_order_release);
        while(released.load(std::memory_order_acquire)!=r)std::this_thread::yield();
        check(b.state()==1);check(!b.reserve());b.reopen();check(b.state()==0);
    }
    coordinator.join();std::printf("race rounds=%u close_first=%u reserve_first=%u concurrent=%u\n",rounds,before,after,concurrent);
}
constexpr unsigned frames=64,destinations=16,sources=8,blocks=1024;
using PCM=std::array<float,frames>;
struct Stereo{PCM l{},r{};};
struct Context{std::array<Stereo,sources> src{};std::array<PCM,sources> gain{};std::array<Stereo,destinations> out{};};
void render(Context& c,unsigned lane) noexcept {
    for(unsigned d=lane;d<destinations;d+=4){auto& o=c.out[d];o={};for(unsigned s=0;s<sources;++s)if((s+d)%3!=0)
        DAW::SoundEngine::ApexMixFanoutCore::addStereoWithGain(c.src[s].l.data(),c.src[s].r.data(),c.gain[s].data(),o.l.data(),o.r.data(),frames);}
}
void dsp(){
    Barrier b;Context actual{},oracle{};DAW::Research::PersistentFanoutPool pool;
    const auto job=+[](void* ptr,unsigned lane)noexcept{render(*static_cast<Context*>(ptr),lane);};
    unsigned admitted=0,fallback=0,retained=0;std::uint64_t pcm=0;
    for(unsigned n=0;n<blocks;++n){
        for(unsigned s=0;s<sources;++s)for(unsigned i=0;i<frames;++i){actual.src[s].l[i]=float(int((n+s*7+i*3)%251)-125)/128.f;actual.src[s].r[i]=float(int((n*3+s+i*11)%239)-119)/128.f;actual.gain[s][i]=float(int((n+s+i)%33)-16)/16.f;}
        oracle.src=actual.src;oracle.gain=actual.gain;for(unsigned l=0;l<4;++l)render(oracle,l);
        const bool protectedBlock=n%4==0;if(protectedBlock)check(!b.protect());
        if(b.reserve()){
            ++admitted;std::uint64_t ticket=0;
            if(!pool.submit(job,&actual,ticket))throw std::runtime_error("unexpected busy pool");
            if(n%4==1){check(b.protect());check(!b.reserve());++retained;}
            if(!pool.wait(ticket,std::chrono::seconds(5)))throw std::runtime_error("worker timeout");
            b.release();check(b.state()==(n%4==1?1u:0u));
        }else{++fallback;check(protectedBlock);for(unsigned l=0;l<4;++l)render(actual,l);}
        for(unsigned d=0;d<destinations;++d)for(unsigned i=0;i<frames;++i){const auto& a=actual.out[d];const auto& o=oracle.out[d];check(std::isfinite(a.l[i])&&std::memcmp(&a.l[i],&o.l[i],sizeof(float))==0);check(std::isfinite(a.r[i])&&std::memcmp(&a.r[i],&o.r[i],sizeof(float))==0);pcm+=2;}
        b.reopen();check(b.state()==0);
    }
    check(admitted==768&&fallback==256&&retained==256);std::printf("dsp blocks=%u admitted=%u fallback=%u retained=%u pcm=%llu\n",blocks,admitted,fallback,retained,(unsigned long long)pcm);
}
}
int main(){try{sequential();race();dsp();std::printf("APEX_ATOMIC_BARRIER checks=%llu failures=%llu\n",(unsigned long long)checks,(unsigned long long)failures);return failures?1:0;}catch(const std::exception& e){std::fprintf(stderr,"FAIL %s\n",e.what());return 2;}}

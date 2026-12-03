#pragma once
// Offline QA pool. Single control owner; mutex/CV waits are NOT callback-safe.
#include "../../Source/SoundEngineCore/ApexMixFanoutCore.h"
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <limits>
#include <mutex>
#include <stdexcept>
#include <thread>
namespace DAW::Research {
class PersistentFanoutPool final {
public:
    static constexpr unsigned lanes=4;
    using Job=void(*)(void*,unsigned) noexcept;
    PersistentFanoutPool(){try{for(unsigned i=0;i<lanes;++i)threads_[i]=std::thread([this,i]{worker(i);});}catch(...){close();throw;}}
    ~PersistentFanoutPool(){close();}
    PersistentFanoutPool(const PersistentFanoutPool&)=delete;
    bool submit(Job job,void* context,std::uint64_t& ticket){
        std::lock_guard<std::mutex> lock(mutex_);
        if(stopping_||remaining_||!job||!context||generation_==std::numeric_limits<std::uint64_t>::max())return false;
        job_=job;context_=context;remaining_=lanes;ticket=++generation_;cv_.notify_all();return true;
    }
    bool wait(std::uint64_t ticket,std::chrono::milliseconds timeout){
        std::unique_lock<std::mutex> lock(mutex_);
        if(ticket==0||ticket!=generation_)return false;
        return cv_.wait_for(lock,timeout,[&]{return remaining_==0;});
    }
    // Owner must retain job context until completion or destruction. Close drains.
    void close(){
        {std::lock_guard<std::mutex> lock(mutex_);stopping_=true;cv_.notify_all();}
        for(auto& t:threads_)if(t.joinable())t.join();
    }
private:
    void worker(unsigned lane){
        std::uint64_t seen=0;
        std::unique_lock<std::mutex> lock(mutex_);
        for(;;){
            cv_.wait(lock,[&]{return stopping_||generation_!=seen;});
            if(generation_==seen&&stopping_)return;
            seen=generation_;auto fn=job_;auto* context=context_;
            lock.unlock();fn(context,lane);lock.lock();
            if(--remaining_==0)cv_.notify_all();
        }
    }
    std::mutex mutex_;std::condition_variable cv_;std::array<std::thread,lanes> threads_{};
    Job job_=nullptr;void* context_=nullptr;std::uint64_t generation_=0;unsigned remaining_=0;bool stopping_=false;
};
struct PersistentFanoutStats {std::uint64_t checks=0,batches=0,pcm=0,busy=0,timeouts=0,stale=0,workerCalls=0;};
inline PersistentFanoutStats runPersistentFanoutPool(){
    using Mix=SoundEngine::ApexMixFanoutCore;
    static constexpr unsigned frames=64,destinations=16,sources=32,batches=1024;
    using PCM=std::array<float,frames>;
    struct Stereo {PCM l{},r{};};
    struct Context {
        std::array<Stereo,sources> src{};std::array<PCM,sources> gain{};
        std::array<Stereo,destinations> output{};std::array<unsigned,4> calls{};
        std::atomic<bool> hold{false};
    } c;
    const auto render=[](Context& x,unsigned lane) noexcept {
        for(unsigned d=lane;d<destinations;d+=4){auto& out=x.output[d];out={};
            for(unsigned s=0;s<sources;++s)if((s+d)%3!=0)
                Mix::addStereoWithGain(x.src[s].l.data(),x.src[s].r.data(),x.gain[s].data(),out.l.data(),out.r.data(),frames);
        }
    };
    const auto job=+[](void* ptr,unsigned lane) noexcept {
        auto& x=*static_cast<Context*>(ptr);
        while(x.hold.load(std::memory_order_acquire))std::this_thread::yield();
        for(unsigned d=lane;d<destinations;d+=4){auto& out=x.output[d];out={};
            for(unsigned s=0;s<sources;++s)if((s+d)%3!=0)
                Mix::addStereoWithGain(x.src[s].l.data(),x.src[s].r.data(),x.gain[s].data(),out.l.data(),out.r.data(),frames);
        }
        ++x.calls[lane];
    };
    // On exceptions the gate must release BEFORE the pool drains.
    PersistentFanoutPool pool;
    struct ReleaseGate {Context& c;~ReleaseGate(){c.hold.store(false,std::memory_order_release);}} release{c};
    Context oracle;PersistentFanoutStats stats;
    const auto check=[&](bool ok){++stats.checks;if(!ok)throw std::runtime_error("persistent fanout check failed");};
    std::uint64_t ticket=0,prior=0;
    for(unsigned b=0;b<batches;++b){
        for(unsigned s=0;s<sources;++s)for(unsigned i=0;i<frames;++i){
            c.src[s].l[i]=float(int((b+s*7+i*3)%251)-125)/128.f;
            c.src[s].r[i]=float(int((b*3+s+i*11)%239)-119)/128.f;
            c.gain[s][i]=float(int((b+s+i)%33)-16)/16.f;
        }
        oracle.src=c.src;oracle.gain=c.gain;
        for(unsigned l=0;l<4;++l)render(oracle,l);
        const bool stalled=b%32==0;c.hold.store(stalled,std::memory_order_release);
        check(pool.submit(job,&c,ticket));check(ticket==prior+1);
        if(prior){check(!pool.wait(prior,std::chrono::milliseconds(0)));++stats.stale;}
        if(stalled){std::uint64_t unused=0;check(!pool.submit(job,&c,unused));check(unused==0);++stats.busy;
            check(!pool.wait(ticket,std::chrono::milliseconds(0)));++stats.timeouts;c.hold.store(false,std::memory_order_release);}
        check(pool.wait(ticket,std::chrono::seconds(5)));++stats.batches;prior=ticket;
        for(unsigned d=0;d<destinations;++d)for(unsigned i=0;i<frames;++i){
            check(std::memcmp(&c.output[d].l[i],&oracle.output[d].l[i],sizeof(float))==0);
            check(std::memcmp(&c.output[d].r[i],&oracle.output[d].r[i],sizeof(float))==0);stats.pcm+=2;
        }
        for(auto n:c.calls)check(n==b+1);
    }
    pool.close();pool.close();check(!pool.submit(job,&c,ticket));
    for(auto n:c.calls)stats.workerCalls+=n;
    // Verify shutdown drains accepted work even without an explicit wait.
    {PersistentFanoutPool drain;std::uint64_t t=0;check(drain.submit(job,&c,t));}
    for(auto n:c.calls)check(n==batches+1);
    return stats;
}
} // namespace DAW::Research

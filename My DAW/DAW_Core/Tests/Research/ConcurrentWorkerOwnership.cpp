// Standalone C++17 research test. One control producer/consumer per slot.
// No production AudioEngine changes; no audible fallback or deadline guarantee.
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <stdexcept>
#include <thread>

namespace {
constexpr unsigned lanes=4, samples=128; // 64 stereo frames
using PCM=std::array<float,samples>;
struct Key { std::uint64_t graph,epoch,block; };
bool same(Key a,Key b) noexcept {return a.graph==b.graph&&a.epoch==b.epoch&&a.block==b.block;}
float value(Key k,unsigned lane,unsigned i) noexcept {
    return float((k.graph%127)*128+(k.epoch%31)*4+(k.block%17)+lane+i)/32768.f;
}
enum State:unsigned {freeSlot,queued,running,ready};
enum class Take {unavailable,stale,current};
struct alignas(64) Slot {
    static_assert(std::atomic<unsigned>::is_always_lock_free,"Requires lock-free state");
    std::atomic<unsigned> state{freeSlot};
    std::atomic<bool> gate{false},stop{false}; // test harness only
    Key key{};
    PCM pcm{};
    std::thread thread;
    Slot()=default;
    Slot(const Slot&)=delete;
    ~Slot(){stop.store(true,std::memory_order_release);gate.store(false,std::memory_order_release);if(thread.joinable())thread.join();}
    void start(unsigned lane) {
        thread=std::thread([this,lane]{
            while(!stop.load(std::memory_order_acquire)) {
                if(state.load(std::memory_order_acquire)!=queued){std::this_thread::yield();continue;}
                state.store(running,std::memory_order_release);
                while(gate.load(std::memory_order_acquire)&&!stop.load(std::memory_order_acquire)) std::this_thread::yield();
                for(unsigned i=0;i<samples;++i)pcm[i]=value(key,lane,i);
                state.store(ready,std::memory_order_release);
            }
        });
    }
    bool submit(Key k) noexcept {
        if(state.load(std::memory_order_acquire)!=freeSlot)return false;
        key=k; state.store(queued,std::memory_order_release);return true;
    }
    Take take(Key expected,PCM& dst) noexcept {
        if(state.load(std::memory_order_acquire)!=ready)return Take::unavailable;
        const bool match=same(key,expected);
        if(match)dst=pcm;
        state.store(freeSlot,std::memory_order_release);
        return match?Take::current:Take::stale;
    }
};
std::uint64_t checks=0;
void check(bool v){++checks;if(!v)throw std::runtime_error("assertion failed");}
template<class Predicate> void waitFor(Predicate pred){
    const auto end=std::chrono::steady_clock::now()+std::chrono::seconds(5);
    while(!pred()){if(std::chrono::steady_clock::now()>end)throw std::runtime_error("QA timeout");std::this_thread::yield();}
}
}
int main(){try{
    std::array<Slot,lanes> slots;
    for(unsigned l=0;l<lanes;++l)slots[l].start(l);
    PCM sentinel{};sentinel.fill(-9.f);
    unsigned stale=0,busy=0,unavailable=0;
    std::uint64_t compared=0;
    for(unsigned b=0;b<4096;++b){
        Key current{b/32+2,b/32+2,b};
        if(b%32==0){
            // Hold old work across a graph and transport generation change.
            const unsigned l=(b/32)%lanes;auto& s=slots[l];
            s.gate.store(true,std::memory_order_release);
            Key old{current.graph-1,current.epoch-1,current.block};
            check(s.submit(old));
            waitFor([&]{return s.state.load(std::memory_order_acquire)==running;});
            PCM dst=sentinel;
            for(unsigned attempt=0;attempt<32;++attempt){
                check(!s.submit(current));++busy;
                check(s.take(current,dst)==Take::unavailable);++unavailable;
                check(dst==sentinel);
            }
            s.gate.store(false,std::memory_order_release);
            waitFor([&]{return s.state.load(std::memory_order_acquire)==ready;});
            check(s.take(current,dst)==Take::stale);++stale;check(dst==sentinel);
        }
        for(auto& s:slots)check(s.submit(current));
        std::array<PCM,lanes> result{};
        // Harness waits outside the nonblocking admission operations.
        for(unsigned j=0;j<lanes;++j){
            const unsigned l=(j+b)%lanes;auto& s=slots[l];
            waitFor([&]{return s.state.load(std::memory_order_acquire)==ready;});
            check(!s.submit(current));++busy;
            check(s.take(current,result[l])==Take::current);
            for(unsigned i=0;i<samples;++i){check(result[l][i]==value(current,l,i));++compared;}
            PCM dst=sentinel;check(s.take(current,dst)==Take::unavailable);++unavailable;check(dst==sentinel);
        }
        // Only the control owner reduces private buffers, in fixed lane order.
        for(unsigned i=0;i<samples;++i){float mix=0,oracle=0;
            for(unsigned l=0;l<lanes;++l){mix+=result[l][i];oracle+=value(current,l,i);}
            check(mix==oracle);++compared;
        }
    }
    std::printf("APEX_WORKER_OWNERSHIP checks=%llu blocks=4096 workers=4 pcm_compared=%llu stale=%u busy=%u unavailable=%u failures=0\n",
        static_cast<unsigned long long>(checks),static_cast<unsigned long long>(compared),stale,busy,unavailable);
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"FAIL: %s\n",e.what());return 1;}}

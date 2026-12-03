// Offline QA only: single control owner, one bounded in-flight batch.
// Worker polling is experimental; no device callback integration.
#include "../../Source/SoundEngineCore/ApexMixFanoutCore.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <thread>
#include <vector>
namespace {
constexpr unsigned lanes=4, sources=8, destinations=16, frames=64;
using PCM=std::array<float,frames>;
struct Stereo {PCM l{},r{};};
struct Input {std::array<Stereo,sources> src{};std::array<PCM,sources> gain{};};
using Output=std::array<Stereo,destinations>;
struct Key {std::uint64_t graph,epoch,block;};
bool same(Key a,Key b) noexcept {return a.graph==b.graph&&a.epoch==b.epoch&&a.block==b.block;}
void render(const Input& in,Output& out,unsigned lane) noexcept {
    using Mix=DAW::SoundEngine::ApexMixFanoutCore;
    for(unsigned d=lane;d<destinations;d+=lanes){out[d]={};
        for(unsigned s=0;s<sources;++s)if((s+d)%3!=0)
            Mix::addStereoWithGain(in.src[s].l.data(),in.src[s].r.data(),in.gain[s].data(),out[d].l.data(),out[d].r.data(),frames);
    }
}
enum class Take {unavailable,stale,current};
class Pool {
    static_assert(std::atomic<unsigned>::is_always_lock_free,"lock-free generation required");
    static_assert(std::atomic<bool>::is_always_lock_free,"lock-free flags required");
    struct alignas(64) Completion {std::atomic<unsigned> generation{0};};
    std::array<Completion,lanes> done_{};
    std::atomic<unsigned> published_{0};
    std::atomic<bool> stop_{false},hold_{false};
    std::array<std::thread,lanes> threads_{};
    Input input_{};Output output_{};Key key_{};
    unsigned generation_=0;bool busy_=false; // control owner only
    void worker(unsigned lane) noexcept {
        unsigned seen=0;
        for(;;){const auto g=published_.load(std::memory_order_acquire);
            if(g==seen){if(stop_.load(std::memory_order_acquire))return;std::this_thread::yield();continue;}
            while(hold_.load(std::memory_order_acquire)&&!stop_.load(std::memory_order_acquire))std::this_thread::yield();
            render(input_,output_,lane);seen=g;done_[lane].generation.store(g,std::memory_order_release);
        }
    }
    void close() noexcept {stop_.store(true,std::memory_order_release);hold_.store(false,std::memory_order_release);for(auto& t:threads_)if(t.joinable())t.join();}
public:
    Pool(){try{for(unsigned l=0;l<lanes;++l)threads_[l]=std::thread([this,l]{worker(l);});}catch(...){close();throw;}}
    ~Pool(){close();}
    Pool(const Pool&)=delete;
    // Owner-only test stall; not part of the callback contract.
    void hold(bool value) noexcept {hold_.store(value,std::memory_order_release);}
    bool submit(Key k,const Input& in) noexcept {
        if(busy_||generation_==std::numeric_limits<unsigned>::max())return false;
        input_=in;key_=k;busy_=true;published_.store(++generation_,std::memory_order_release);return true;
    }
    Take collect(Key expected,Output& out) noexcept {
        if(!busy_)return Take::unavailable;
        for(auto& d:done_)if(d.generation.load(std::memory_order_acquire)!=generation_)return Take::unavailable;
        const bool match=same(key_,expected);if(match)out=output_;
        busy_=false;return match?Take::current:Take::stale;
    }
};
using Clock=std::chrono::steady_clock;
struct Timing {std::vector<double> values;void record(Clock::time_point start){values.push_back(std::chrono::duration<double,std::micro>(Clock::now()-start).count());}
    void print(const char* name){std::sort(values.begin(),values.end());const auto n=values.size();std::printf("%s n=%zu p50_us=%.3f p99_us=%.3f max_us=%.3f\n",name,n,values[(n-1)/2],values[(99*n+99)/100-1],values.back());}};
std::uint64_t checks=0;
void check(bool ok){++checks;if(!ok)throw std::runtime_error("check failed");}
}
int main(){try{
    Pool pool;Input in{};Output actual{},oracle{},sentinel{};
    for(auto& v:sentinel){v.l.fill(-9.f);v.r.fill(11.f);}
    Timing submit,ready,busy,missing;for(auto* t:{&submit,&ready,&busy,&missing})t->values.reserve(2048);
    unsigned stale=0,stalls=0;std::uint64_t compared=0;
    for(unsigned b=0;b<1024;++b){
        for(unsigned s=0;s<sources;++s)for(unsigned i=0;i<frames;++i){in.src[s].l[i]=float(int((b+s*7+i*3)%251)-125)/128.f;in.src[s].r[i]=float(int((b*3+s+i*11)%239)-119)/128.f;in.gain[s][i]=float(int((b+s+i)%33)-16)/16.f;}
        for(unsigned l=0;l<lanes;++l)render(in,oracle,l);
        Key k{1+b/32,1+b/32,b};const bool stall=b%32==0;pool.hold(stall);actual=sentinel;
        auto t=Clock::now();const bool accepted=pool.submit(k,in);submit.record(t);check(accepted);
        if(stall){++stalls;t=Clock::now();const bool rejected=!pool.submit(k,in);busy.record(t);check(rejected);
            t=Clock::now();const auto got=pool.collect(k,actual);missing.record(t);check(got==Take::unavailable);check(std::memcmp(actual.data(),sentinel.data(),sizeof(Output))==0);pool.hold(false);}
        Key expected=k;const bool old=b%32==1;if(old)++expected.epoch;
        const auto deadline=Clock::now()+std::chrono::seconds(5);Take got;
        // Only the offline harness waits/polls. collect() never waits.
        do{t=Clock::now();got=pool.collect(expected,actual);if(got!=Take::unavailable){ready.record(t);break;}if(Clock::now()>deadline)throw std::runtime_error("timeout");std::this_thread::yield();}while(true);
        if(old){++stale;check(got==Take::stale);check(std::memcmp(actual.data(),sentinel.data(),sizeof(Output))==0);}
        else{check(got==Take::current);for(unsigned d=0;d<destinations;++d)for(unsigned i=0;i<frames;++i){check(std::isfinite(actual[d].l[i])&&std::memcmp(&actual[d].l[i],&oracle[d].l[i],sizeof(float))==0);check(std::isfinite(actual[d].r[i])&&std::memcmp(&actual[d].r[i],&oracle[d].r[i],sizeof(float))==0);compared+=2;}}
        check(pool.collect(expected,actual)==Take::unavailable);
    }
    std::printf("APEX_NONBLOCKING checks=%llu batches=1024 stale=%u stalls=%u pcm=%llu failures=0\n",(unsigned long long)checks,stale,stalls,(unsigned long long)compared);
    submit.print("submit");ready.print("collect_completed");busy.print("reject_busy");missing.print("collect_pending");return 0;
}catch(const std::exception& e){std::fprintf(stderr,"FAIL: %s\n",e.what());return 1;}}

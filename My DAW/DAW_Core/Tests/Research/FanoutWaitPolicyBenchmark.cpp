// Offline diagnostic; never call waits or joins from a device callback.
#include "../../Source/SoundEngineCore/ApexMixFanoutCore.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <stdexcept>
#include <thread>
namespace {
constexpr unsigned lanes=4,sources=8,destinations=16,frames=64,blocks=256;
using Clock=std::chrono::steady_clock;
using PCM=std::array<float,frames>;
struct Stereo {PCM l{},r{};};
struct Input {std::array<Stereo,sources> src{};std::array<PCM,sources> gain{};};
using Output=std::array<Stereo,destinations>;
enum class Policy {yield,sleep,hybrid};
const char* name(Policy p){return p==Policy::yield?"yield":p==Policy::sleep?"sleep20":"hybrid8";}
void render(const Input& in,Output& out,unsigned lane) noexcept {
    for(unsigned d=lane;d<destinations;d+=lanes){out[d]={};
        for(unsigned s=0;s<sources;++s)if((s+d)%3!=0)
            DAW::SoundEngine::ApexMixFanoutCore::addStereoWithGain(in.src[s].l.data(),in.src[s].r.data(),in.gain[s].data(),out[d].l.data(),out[d].r.data(),frames);}
}
class Pool {
    static_assert(std::atomic<unsigned>::is_always_lock_free,"lock-free required");
    static_assert(std::atomic<bool>::is_always_lock_free,"lock-free required");
    struct alignas(64) Done {std::atomic<unsigned> value{0};};
    std::array<Done,lanes> done_{};
    std::atomic<unsigned> published_{0};std::atomic<bool> stop_{false};
    std::array<std::thread,lanes> threads_{};
    Input in_{};Output out_{};unsigned generation_=0;bool busy_=false;
    const Policy policy_;
    void worker(unsigned lane) noexcept {
        unsigned seen=0,spins=0;
        for(;;){const auto g=published_.load(std::memory_order_acquire);
            if(g==seen){if(stop_.load(std::memory_order_acquire))return;
                if(policy_==Policy::yield||(policy_==Policy::hybrid&&spins<8)){if(spins<8)++spins;std::this_thread::yield();}
                else std::this_thread::sleep_for(std::chrono::microseconds(20));
                continue;}
            spins=0;render(in_,out_,lane);seen=g;done_[lane].value.store(g,std::memory_order_release);
        }
    }
    void close() noexcept {stop_.store(true,std::memory_order_release);for(auto& t:threads_)if(t.joinable())t.join();}
public:
    explicit Pool(Policy p):policy_(p){try{for(unsigned l=0;l<lanes;++l)threads_[l]=std::thread([this,l]{worker(l);});}catch(...){close();throw;}}
    ~Pool(){close();}
    Pool(const Pool&)=delete;
    bool submit(const Input& in) noexcept {if(busy_)return false;in_=in;busy_=true;published_.store(++generation_,std::memory_order_release);return true;}
    bool collect(Output& out) noexcept {if(!busy_)return false;for(auto& d:done_)if(d.value.load(std::memory_order_acquire)!=generation_)return false;out=out_;busy_=false;return true;}
};
struct CpuWindow {
    Clock::time_point wall=Clock::now();std::clock_t cpu=std::clock();
    double percent()const {const auto end=std::clock();if(cpu==std::clock_t(-1)||end==std::clock_t(-1))throw std::runtime_error("CPU clock unavailable");return 100.0*double(end-cpu)/CLOCKS_PER_SEC/std::chrono::duration<double>(Clock::now()-wall).count();}
};
void check(bool b){if(!b)throw std::runtime_error("QA check failed");}
void run(Policy p,unsigned rep){
    Pool pool(p);std::this_thread::sleep_for(std::chrono::milliseconds(30));
    CpuWindow idle;std::this_thread::sleep_for(std::chrono::milliseconds(150));const auto idleCpu=idle.percent();
    Input in{};Output actual{},oracle{};std::array<double,blocks> times{};
    constexpr double budget=frames*1e6/44100.;
    const auto period=std::chrono::nanoseconds(1451247);
    unsigned late=0,releaseLate=0;std::uint64_t compared=0;
    CpuWindow active;const auto origin=Clock::now();
    for(unsigned b=0;b<blocks;++b){
        for(unsigned s=0;s<sources;++s)for(unsigned i=0;i<frames;++i){in.src[s].l[i]=float(int((b+s*7+i*3)%251)-125)/128.f;in.src[s].r[i]=float(int((b*3+s+i*11)%239)-119)/128.f;in.gain[s][i]=float(int((b+s+i)%33)-16)/16.f;}
        for(unsigned l=0;l<lanes;++l)render(in,oracle,l);
        const auto target=origin+period*b;std::this_thread::sleep_until(target);
        const auto start=Clock::now();check(pool.submit(in));
        const auto timeout=start+std::chrono::seconds(5);
        while(!pool.collect(actual)){if(Clock::now()>timeout)throw std::runtime_error("QA timeout");std::this_thread::yield();}
        const auto end=Clock::now();const auto us=std::chrono::duration<double,std::micro>(end-start).count();times[b]=us;
        if(us>budget)++late;
        if(end>target+period)++releaseLate;
        for(unsigned d=0;d<destinations;++d)for(unsigned i=0;i<frames;++i){check(std::isfinite(actual[d].l[i])&&std::memcmp(&actual[d].l[i],&oracle[d].l[i],sizeof(float))==0);check(std::isfinite(actual[d].r[i])&&std::memcmp(&actual[d].r[i],&oracle[d].r[i],sizeof(float))==0);compared+=2;}
    }
    const auto activeCpu=active.percent();std::sort(times.begin(),times.end());
    std::printf("policy=%s rep=%u blocks=%u pcm=%llu idle_cpu_pct=%.3f active_cpu_pct=%.3f p50_us=%.3f p99_us=%.3f max_us=%.3f batch_overruns=%u schedule_overruns=%u failures=0\n",name(p),rep,blocks,(unsigned long long)compared,idleCpu,activeCpu,(times[127]+times[128])*0.5,times[253],times.back(),late,releaseLate);
}
}
int main(){try{for(unsigned r=0;r<2;++r){if(r==0){run(Policy::yield,r);run(Policy::sleep,r);run(Policy::hybrid,r);}else{run(Policy::hybrid,r);run(Policy::sleep,r);run(Policy::yield,r);}}return 0;}catch(const std::exception& e){std::fprintf(stderr,"FAIL: %s\n",e.what());return 1;}}

// Linux POSIX semaphore wake diagnostic. sem_post is an OS operation, not a certified RT callback primitive.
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
#include <semaphore.h>
#include <cerrno>
#include <exception>
namespace {
constexpr unsigned lanes=4,sources=8,destinations=16,frames=64,blocks=256;
using Clock=std::chrono::steady_clock;
using PCM=std::array<float,frames>;
struct Stereo {PCM l{},r{};};
struct Input {std::array<Stereo,sources> src{};std::array<PCM,sources> gain{};};
using Output=std::array<Stereo,destinations>;
enum class Policy {sleep,event};
const char* name(Policy p){return p==Policy::sleep?"sleep20":"event";}
void render(const Input& in,Output& out,unsigned lane,unsigned width) noexcept {
    for(unsigned d=lane;d<destinations;d+=width){out[d]={};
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
    const Policy policy_; const unsigned width_;
    std::array<sem_t,lanes> wake_{};unsigned initialized_=0;
    void signal(unsigned lane) noexcept {if(sem_post(&wake_[lane])!=0)std::terminate();}
    void worker(unsigned lane) noexcept {
        unsigned seen=0;
        for(;;){
            if(policy_==Policy::event){int rc;do{rc=sem_wait(&wake_[lane]);}while(rc!=0&&errno==EINTR);if(rc!=0)std::terminate();}
            const auto g=published_.load(std::memory_order_acquire);
            if(g==seen){if(stop_.load(std::memory_order_acquire))return;
                if(policy_==Policy::sleep)std::this_thread::sleep_for(std::chrono::microseconds(20));
                continue;}
            render(in_,out_,lane,width_);seen=g;done_[lane].value.store(g,std::memory_order_release);
        }
    }
    void close() noexcept {
        stop_.store(true,std::memory_order_release);
        for(unsigned l=0;l<initialized_;++l)signal(l);
        for(auto& t:threads_)if(t.joinable())t.join();
        for(unsigned l=0;l<initialized_;++l)sem_destroy(&wake_[l]);
        initialized_=0;
    }
public:
    Pool(Policy p,unsigned width):policy_(p),width_(width){
        if(width_==0||width_>lanes)throw std::runtime_error("invalid width");
        try{if(policy_==Policy::event)for(unsigned l=0;l<width_;++l){if(sem_init(&wake_[l],0,0)!=0)throw std::runtime_error("sem_init failed");++initialized_;}
            for(unsigned l=0;l<width_;++l)threads_[l]=std::thread([this,l]{worker(l);});}catch(...){close();throw;}
    }
    ~Pool(){close();}
    Pool(const Pool&)=delete;
    bool submit(const Input& in) noexcept {if(busy_)return false;in_=in;busy_=true;published_.store(++generation_,std::memory_order_release);if(policy_==Policy::event)for(unsigned l=0;l<width_;++l)signal(l);return true;}
    bool collect(Output& out) noexcept {if(!busy_)return false;for(unsigned l=0;l<width_;++l)if(done_[l].value.load(std::memory_order_acquire)!=generation_)return false;out=out_;busy_=false;return true;}

};
struct CpuWindow {
    Clock::time_point wall=Clock::now();std::clock_t cpu=std::clock();
    double percent()const {const auto end=std::clock();if(cpu==std::clock_t(-1)||end==std::clock_t(-1))throw std::runtime_error("CPU clock unavailable");return 100.0*double(end-cpu)/CLOCKS_PER_SEC/std::chrono::duration<double>(Clock::now()-wall).count();}
};
void check(bool b){if(!b)throw std::runtime_error("QA check failed");}
void run(Policy p,unsigned width,unsigned rep){
    Pool pool(p,width);std::this_thread::sleep_for(std::chrono::milliseconds(30));
    CpuWindow idle;std::this_thread::sleep_for(std::chrono::milliseconds(150));const auto idleCpu=idle.percent();
    Input in{};Output actual{},oracle{};std::array<double,blocks> times{},submitTimes{};
    constexpr double budget=frames*1e6/44100.;
    const auto period=std::chrono::nanoseconds(1451247);
    unsigned late=0,releaseLate=0;std::uint64_t compared=0;
    CpuWindow active;const auto origin=Clock::now();
    for(unsigned b=0;b<blocks;++b){
        for(unsigned s=0;s<sources;++s)for(unsigned i=0;i<frames;++i){in.src[s].l[i]=float(int((b+s*7+i*3)%251)-125)/128.f;in.src[s].r[i]=float(int((b*3+s+i*11)%239)-119)/128.f;in.gain[s][i]=float(int((b+s+i)%33)-16)/16.f;}
        for(unsigned l=0;l<lanes;++l)render(in,oracle,l,lanes);
        const auto target=origin+period*b;std::this_thread::sleep_until(target);
        const auto start=Clock::now();check(pool.submit(in));
        submitTimes[b]=std::chrono::duration<double,std::micro>(Clock::now()-start).count();
        const auto timeout=start+std::chrono::seconds(5);
        while(!pool.collect(actual)){if(Clock::now()>timeout)throw std::runtime_error("QA timeout");std::this_thread::yield();}
        const auto end=Clock::now();const auto us=std::chrono::duration<double,std::micro>(end-start).count();times[b]=us;
        if(us>budget)++late;
        if(end>target+period)++releaseLate;
        for(unsigned d=0;d<destinations;++d)for(unsigned i=0;i<frames;++i){check(std::isfinite(actual[d].l[i])&&std::memcmp(&actual[d].l[i],&oracle[d].l[i],sizeof(float))==0);check(std::isfinite(actual[d].r[i])&&std::memcmp(&actual[d].r[i],&oracle[d].r[i],sizeof(float))==0);compared+=2;}
    }
    const auto activeCpu=active.percent();std::sort(times.begin(),times.end());std::sort(submitTimes.begin(),submitTimes.end());
    std::printf("policy=%s workers=%u rep=%u blocks=%u pcm=%llu idle_cpu_pct=%.3f active_cpu_pct=%.3f p50_us=%.3f p99_us=%.3f max_us=%.3f submit_p99_us=%.3f batch_overruns=%u schedule_overruns=%u failures=0\n",name(p),width,rep,blocks,(unsigned long long)compared,idleCpu,activeCpu,(times[127]+times[128])*0.5,times[253],times.back(),submitTimes[253],late,releaseLate);
}
}
int main(){try{for(unsigned r=0;r<2;++r){if(r==0){run(Policy::sleep,4,r);run(Policy::event,4,r);run(Policy::sleep,2,r);run(Policy::event,2,r);}else{run(Policy::event,2,r);run(Policy::sleep,2,r);run(Policy::event,4,r);run(Policy::sleep,4,r);}}return 0;}catch(const std::exception& e){std::fprintf(stderr,"FAIL: %s\n",e.what());return 1;}}

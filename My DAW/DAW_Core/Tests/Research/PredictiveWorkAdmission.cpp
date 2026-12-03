// QA only: deadline-aware admission, immutable synthetic future inputs.
// The simulated audio owner reads an SPSC result bank or renders stateless fallback.
#include "PersistentFanoutPool.h"
#include <algorithm>
#include <cstdio>
#include <cmath>
#include <ctime>
#include <vector>
namespace {
constexpr unsigned frames=64, sources=8, destinations=16, blocks=512, capacity=8;
using Clock=std::chrono::steady_clock;
using PCM=std::array<float,frames>;
struct Stereo{PCM l{},r{};};
struct Input{std::array<Stereo,sources> src{};std::array<PCM,sources> gain{};};
using Output=std::array<Stereo,destinations>;
struct Key{unsigned sequence,graph,epoch;};
Key key(unsigned b) noexcept{return {b,1+b/128,1+b/64};}
struct Result{Key k{};Output out{};};
void render(const Input& in,Output& out,unsigned lane) noexcept {
    for(unsigned d=lane;d<destinations;d+=4){out[d]={};
        for(unsigned s=0;s<sources;++s)if((s+d)%3!=0)
            DAW::SoundEngine::ApexMixFanoutCore::addStereoWithGain(in.src[s].l.data(),in.src[s].r.data(),in.gain[s].data(),out[d].l.data(),out[d].r.data(),frames);}
}
void serial(const Input& in,Output& out) noexcept{for(unsigned l=0;l<4;++l)render(in,out,l);}
class Bank {
    static_assert(std::atomic<unsigned>::is_always_lock_free,"lock-free indexes required");
    std::array<Result,capacity> data_{};
    alignas(64) std::atomic<unsigned> write_{0};
    alignas(64) std::atomic<unsigned> read_{0};
public:
    // One producer, one consumer; no reset or reuse until consumed.
    bool push(const Result& r) noexcept{const auto w=write_.load(std::memory_order_relaxed);if(w-read_.load(std::memory_order_acquire)==capacity)return false;data_[w%capacity]=r;write_.store(w+1,std::memory_order_release);return true;}
    unsigned count()const noexcept{return write_.load(std::memory_order_acquire)-read_.load(std::memory_order_acquire);} // consumer only
    bool take(Key want,Output& out,unsigned& dropped) noexcept{
        const auto limit=write_.load(std::memory_order_acquire);auto r=read_.load(std::memory_order_relaxed);
        for(unsigned scan=0;scan<capacity&&r!=limit;++scan){const auto& v=data_[r%capacity];
            if(v.k.sequence>want.sequence)return false;
            const bool valid=v.k.sequence==want.sequence&&v.k.graph==want.graph&&v.k.epoch==want.epoch;
            if(valid)out=v.out;else ++dropped;
            read_.store(++r,std::memory_order_release);if(valid)return true;
        }return false;
    }
};
void check(bool b){if(!b)throw std::runtime_error("QA check failed");}
void bankTest(){Bank b;Result v{};Output out{};unsigned drop=0;v.k=key(4);v.out[0].l[0]=42.f;check(b.push(v));check(!b.take(key(3),out,drop)&&drop==0&&b.count()==1);check(b.take(key(4),out,drop)&&out[0].l[0]==42.f);for(unsigned i=0;i<capacity;++i){v.k=key(10+i);check(b.push(v));}check(!b.push(v));check(!b.take(key(18),out,drop)&&drop==capacity&&b.count()==0);v.k=key(19);++v.k.epoch;check(b.push(v));check(!b.take(key(19),out,drop)&&drop==capacity+1);}
bool protectedBlock(unsigned b) noexcept{return b%128>=96&&b%128<112;}
// Earliest sequence first; conservative decaying peak estimate, not WCET.
constexpr auto period=std::chrono::nanoseconds(1451247);
constexpr auto guard=std::chrono::nanoseconds(435375);
bool admit(std::int64_t slack,std::int64_t estimate) noexcept {
    return estimate>0&&slack>=guard.count()&&estimate<=slack-guard.count();
}
void admissionTest(){check(!admit(-1,100));check(!admit(guard.count()-1,1));check(!admit(guard.count()+99,100));check(admit(guard.count()+100,100));check(!admit(guard.count()+100,0));}
void run(bool predictive,unsigned rep){
    std::vector<Input> inputs(blocks);for(unsigned b=0;b<blocks;++b)for(unsigned s=0;s<sources;++s)for(unsigned i=0;i<frames;++i){auto& in=inputs[b];in.src[s].l[i]=float(int((b+s*7+i*3)%251)-125)/128.f;in.src[s].r[i]=float(int((b*3+s+i*11)%239)-119)/128.f;in.gain[s][i]=float(int((b+s+i)%33)-16)/16.f;}
    Bank bank;std::atomic<bool> stop{false},failed{false};
    std::atomic<unsigned> cursor{0}; // next unconsumed sequence
    constexpr unsigned horizon=8;
    unsigned computed=0,skippedLate=0,skippedProtected=0,discarded=0,rejectedCost=0;
    std::int64_t estimate=100000,peakEstimate=estimate;
    struct Context{const Input* in=nullptr;Output out{};};Context c;
    DAW::Research::PersistentFanoutPool pool;
    const auto job=+[](void* ptr,unsigned lane)noexcept{auto& x=*static_cast<Context*>(ptr);render(*x.in,x.out,lane);};
    const auto origin=Clock::now()+std::chrono::milliseconds(15);const auto cpu=std::clock();
    std::thread coordinator([&]{try{for(unsigned b=0;b<blocks&&!stop.load(std::memory_order_acquire);++b){
        // Skip work that can no longer serve the consumer. A horizon reduction
        // cannot revoke already admitted work; in-flight work remains owned.
        for(;;){if(stop.load(std::memory_order_acquire))return;
            const auto next=cursor.load(std::memory_order_acquire);
            if(b<next||b-next<horizon)break;
            std::this_thread::sleep_for(std::chrono::microseconds(50));}
        if(b<cursor.load(std::memory_order_acquire)){++skippedLate;continue;}
        if(protectedBlock(b)){++skippedProtected;continue;}
        if(b%64==8)continue; // known missing result
        if(b%128==30)std::this_thread::sleep_for(std::chrono::milliseconds(20)); // forced producer delay
        if(b<cursor.load(std::memory_order_acquire)){++skippedLate;continue;}
        const auto startWork=Clock::now();
        const auto slack=std::chrono::duration_cast<std::chrono::nanoseconds>(origin+period*b-startWork).count();
        if(predictive&&!admit(slack,estimate)){++rejectedCost;continue;}
        c.in=&inputs[b];std::uint64_t ticket=0;
        if(!pool.submit(job,&c,ticket)||!pool.wait(ticket,std::chrono::seconds(5)))throw std::runtime_error("worker failure");
        ++computed;
        const auto cost=std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now()-startWork).count();
        // Decay peak by 1/8 per admitted batch; floor at 100 us.
        estimate=std::max<std::int64_t>(100000,std::max<std::int64_t>(cost,estimate-estimate/8));
        peakEstimate=std::max(peakEstimate,estimate);
        if(b<cursor.load(std::memory_order_acquire)){++discarded;continue;}
        Result r{key(b),c.out};if(b%64==9)++r.k.epoch; // wrong generation
        while(!bank.push(r)){if(stop.load(std::memory_order_acquire))return;if(b<cursor.load(std::memory_order_acquire)){++discarded;break;}std::this_thread::sleep_for(std::chrono::microseconds(50));}
    }}catch(...){failed.store(true,std::memory_order_release);}});
    struct Join{std::atomic<bool>& stop;std::thread& t;~Join(){stop.store(true,std::memory_order_release);if(t.joinable())t.join();}} join{stop,coordinator};
    std::array<double,blocks> times{};Output actual{},oracle{};unsigned hits=0,misses=0,dropped=0,late=0,scheduleLate=0,protectedCount=0;std::uint64_t compared=0;
    for(unsigned b=0;b<blocks;++b){const auto target=origin+period*b;std::this_thread::sleep_until(target);
        const auto start=Clock::now();const bool hit=bank.take(key(b),actual,dropped);if(!hit)serial(inputs[b],actual);const auto end=Clock::now();
        times[b]=std::chrono::duration<double,std::micro>(end-start).count();if(end-start>period)++late;if(end>target+period)++scheduleLate;
        if(hit)++hits;else ++misses; if(b%64==8||b%64==9||protectedBlock(b))check(!hit);
        if(protectedBlock(b))++protectedCount;
        cursor.store(b+1,std::memory_order_release);
        serial(inputs[b],oracle);for(unsigned d=0;d<destinations;++d)for(unsigned i=0;i<frames;++i){check(std::isfinite(actual[d].l[i])&&std::memcmp(&actual[d].l[i],&oracle[d].l[i],sizeof(float))==0);check(std::isfinite(actual[d].r[i])&&std::memcmp(&actual[d].r[i],&oracle[d].r[i],sizeof(float))==0);compared+=2;}
    }
    const auto elapsed=std::chrono::duration<double>(Clock::now()-(origin-std::chrono::milliseconds(15))).count();const auto cpuPct=100.*double(std::clock()-cpu)/CLOCKS_PER_SEC/elapsed;
    stop.store(true,std::memory_order_release);coordinator.join();
    check(!failed.load(std::memory_order_acquire));check(hits+misses==blocks&&misses>=80);check(computed>=hits&&computed<=blocks-protectedCount);std::sort(times.begin(),times.end());
    std::printf("policy=%s rep=%u blocks=%u hits=%u fallback=%u dropped=%u computed=%u skipped_late=%u skipped_protected=%u discarded=%u protected=%u rejected_cost=%u peak_estimate_us=%.3f pcm=%llu cpu_pct=%.3f p50_us=%.3f p99_us=%.3f max_us=%.3f body_overruns=%u schedule_overruns=%u failures=0\n",predictive?"predictive":"fixed8",rep,blocks,hits,misses,dropped,computed,skippedLate,skippedProtected,discarded,protectedCount,rejectedCost,double(peakEstimate)/1000.,(unsigned long long)compared,cpuPct,(times[255]+times[256])*.5,times[506],times.back(),late,scheduleLate);
}
}
int main(){try{bankTest();admissionTest();run(false,0);run(true,0);run(true,1);run(false,1);return 0;}catch(const std::exception& e){std::fprintf(stderr,"FAIL %s\n",e.what());return 1;}}

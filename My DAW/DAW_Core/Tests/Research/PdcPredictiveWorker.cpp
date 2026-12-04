// Offline research only: one in-flight private candidate, no callback waits.
#include <array>
#include <atomic>
#include <chrono>
#include <thread>
#include <cstring>
#include <limits>
#include <stdexcept>
#include "../../Source/SoundEngineCore/ApexPdcDelayLineCore.h"
#include <cmath>
#include <cstdio>
#include <memory>
#include <cstdlib>
#include <new>
#include <algorithm>
#include <ctime>
namespace {
std::atomic<bool> measuring{false};
std::atomic<std::uint64_t> allocations{0}, frees{0};
}
#if defined(_MSC_VER)
#define APEX_NOINLINE __declspec(noinline)
#else
#define APEX_NOINLINE __attribute__((noinline))
#endif
APEX_NOINLINE void* operator new(std::size_t n){if(measuring.load(std::memory_order_relaxed))allocations.fetch_add(1,std::memory_order_relaxed);if(auto* p=std::malloc(n?n:1))return p;throw std::bad_alloc();}
void* operator new[](std::size_t n){return ::operator new(n);}
APEX_NOINLINE void operator delete(void* p) noexcept{if(p&&measuring.load(std::memory_order_relaxed))frees.fetch_add(1,std::memory_order_relaxed);std::free(p);}
void operator delete[](void* p) noexcept{::operator delete(p);}
void operator delete(void* p,std::size_t) noexcept{::operator delete(p);}
void operator delete[](void* p,std::size_t) noexcept{::operator delete(p);}
namespace {
using U=std::uint64_t;
using Line=DAW::SoundEngine::ApexPdcDelayLineCore;
constexpr unsigned routes=16,frames=256,capacity=2048,blocks=256;
using PCM=std::array<float,frames>;
struct Stereo {PCM l{},r{};};
using Output=std::array<Stereo,routes>;
struct Input {Output pcm{};std::array<int,routes> delay{};unsigned count=0;};
struct Key {U graph,epoch,block;};
bool same(Key a,Key b)noexcept{return a.graph==b.graph&&a.epoch==b.epoch&&a.block==b.block;}
struct History {std::array<Line,routes> line;};
std::unique_ptr<History> fresh(){auto h=std::make_unique<History>();for(auto& l:h->line){l.prepare(capacity);l.setCrossfadeSamples(221);}return h;}
void render(History& h,const Input& in,Output& out,unsigned lane)noexcept{for(unsigned r=lane;r<routes;r+=4){auto& l=h.line[r];l.push(in.pcm[r].l.data(),in.pcm[r].r.data(),int(in.count));l.read(out[r].l.data(),out[r].r.data(),int(in.count),in.delay[r]);}}
void serial(History& h,const Input& in,Output& out)noexcept{for(unsigned l=0;l<4;++l)render(h,in,out,l);}
void prepare(Input& in,unsigned b,unsigned count){in.count=count;for(unsigned r=0;r<routes;++r){in.delay[r]=int((r*73+(b/8)*131)%1026);for(unsigned f=0;f<in.count;++f){in.pcm[r].l[f]=float(int((b*7+r*13+f*3)%251)-125)/128.f;in.pcm[r].r[f]=float(int((b*3+r*17+f*11)%239)-119)/128.f;}}}
bool copy(History& dst,const History& src)noexcept{for(unsigned r=0;r<routes;++r)if(dst.line[r].getCapacity()!=src.line[r].getCapacity()||dst.line[r].getCapacity()<=0)return false;for(unsigned r=0;r<routes;++r)if(!dst.line[r].copyPreparedHistoryFrom(src.line[r]))return false;return true;}
void reset(History& h){for(auto& l:h.line)if(!l.resetPreparedHistory())throw std::runtime_error("unprepared history");}
struct Candidate {std::unique_ptr<History> history=fresh();Input input{};Output output{};Key key{};U revision=0;bool drained=false,spent=true,synchronized=true;};
class Bank {
    std::unique_ptr<History> h_=fresh();U revision_=0;
public:
    U revision()const noexcept{return revision_;}
    bool stage(Candidate& c,Key k,const Input& in)const noexcept {if(!c.spent||!c.synchronized)return false;c.synchronized=false;c.input=in;c.key=k;c.revision=revision_;c.drained=false;c.spent=false;return true;}
    void reset(){if(revision_==std::numeric_limits<U>::max())throw std::overflow_error("revision exhausted");::reset(*h_);++revision_;}
    void fallback(const Input& in,Output& out){if(revision_==std::numeric_limits<U>::max())throw std::overflow_error("revision exhausted");serial(*h_,in,out);++revision_;}
    bool commit(Candidate& c,Key current,Output& out)noexcept {
        if(c.spent||!c.drained||!c.history)return false;
        c.spent=true;
        if(!same(c.key,current)||c.revision!=revision_||revision_==std::numeric_limits<U>::max())return false;
        for(const auto& r:c.output)for(unsigned f=0;f<c.input.count;++f)if(!std::isfinite(r.l[f])||!std::isfinite(r.r[f]))return false;
        // No allocation or destructor in this ownership swap. Retired history
        // stays in candidate until its owner reclaims it outside audio.
        h_.swap(c.history);out=c.output;++revision_;return true;
    }
    bool repair(Candidate& c,unsigned start,unsigned count,bool full)const noexcept {
        if(!c.spent||!c.drained||c.synchronized)return false;
        if(full){if(!copy(*c.history,*h_))return false;}
        else for(unsigned r=0;r<routes;++r)if(!c.history->line[r].copyPreparedHistoryRegionFrom(h_->line[r],int(start),int(count)))return false;
        c.synchronized=true;return true;
    }
    bool copyForProbe(History& dst)const noexcept{return copy(dst,*h_);}
};
U checks=0,pcm=0,probe=0;
void check(bool ok){++checks;if(!ok)throw std::runtime_error("transactional PDC QA failed");}
void compare(const Output& a,const Output& b,unsigned count,U& counter){for(unsigned r=0;r<routes;++r)for(unsigned f=0;f<count;++f){check(std::isfinite(a[r].l[f])&&std::memcmp(&a[r].l[f],&b[r].l[f],sizeof(float))==0);check(std::isfinite(a[r].r[f])&&std::memcmp(&a[r].r[f],&b[r].r[f],sizeof(float))==0);counter+=2;}}

// One owner. Workers only touch their lane in the candidate; the owner may
// reclaim it only after acquiring all four completion publications.
// The prediction is an optional scheduling hint, never permission to render.
// Expiration is bounded even if the owner never clears the hint.
using NanoClock=std::chrono::steady_clock;
U ns(NanoClock::time_point t)noexcept{
    return U(std::chrono::duration_cast<std::chrono::nanoseconds>(t.time_since_epoch()).count());
}
bool hotWindow(U now,U predicted,unsigned leadUs)noexcept{
    if(!predicted||!leadUs)return false;
    return now<=predicted ? predicted-now<=U(leadUs)*1000u : now-predicted<=100000u;
}
class PollPool {
    static_assert(std::atomic<U>::is_always_lock_free,"64-bit atomic required");
    static_assert(std::atomic<bool>::is_always_lock_free,"bool atomic required");
    Candidate& c_;
    const unsigned sleepUs_,leadUs_;
    alignas(64) std::atomic<U> predicted_{0};
    using Stamp=std::chrono::steady_clock::time_point;
    std::array<Stamp,4> started_{},finished_{};
    alignas(64) std::atomic<U> published_{0};
    struct alignas(64) Completion { std::atomic<U> ticket{0}; };
    std::array<Completion,4> done_{};
    std::atomic<bool> stop_{false},hold_{false};
    std::array<std::thread,4> workers_{};
    U issued_=0;
    void worker(unsigned lane) noexcept {
        U seen=0;
        unsigned idle=0;
        for(;;){
            const bool stop=stop_.load(std::memory_order_acquire);
            const U next=published_.load(std::memory_order_acquire);
            if(next==seen){
                if(stop)return;
                const U hint=leadUs_?predicted_.load(std::memory_order_acquire):0;
                const U now=hint?ns(NanoClock::now()):0;
                if(hotWindow(now,hint,leadUs_)){
                    std::this_thread::yield();
                }else if(sleepUs_&&idle>=8){
                    U delay=U(sleepUs_)*1000u;
                    if(hint>now&&hint-now>U(leadUs_)*1000u)
                        delay=std::min(delay,hint-now-U(leadUs_)*1000u);
                    std::this_thread::sleep_for(std::chrono::nanoseconds(delay));
                }else {if(idle<8)++idle;std::this_thread::yield();}
                continue;
            }
            idle=0;
            while(hold_.load(std::memory_order_acquire)){
                if(sleepUs_)std::this_thread::sleep_for(std::chrono::microseconds(sleepUs_));
                else std::this_thread::yield();
            }
            started_[lane]=std::chrono::steady_clock::now();
            render(*c_.history,c_.input,c_.output,lane);
            finished_[lane]=std::chrono::steady_clock::now();
            seen=next;
            done_[lane].ticket.store(seen,std::memory_order_release);
        }
    }
public:
    explicit PollPool(Candidate& c,unsigned sleepUs,unsigned leadUs):c_(c),sleepUs_(sleepUs),leadUs_(leadUs){
        try{for(unsigned i=0;i<4;++i)workers_[i]=std::thread([this,i]{worker(i);});}
        catch(...){close();throw;}
    }
    PollPool(const PollPool&)=delete;
    ~PollPool(){close();}
    void predict(U t)noexcept{predicted_.store(t,std::memory_order_release);}
    void gate(bool v)noexcept{hold_.store(v,std::memory_order_release);}
    bool ready(U ticket)const noexcept {
        if(!ticket||ticket!=issued_)return false;
        for(const auto& d:done_)if(d.ticket.load(std::memory_order_acquire)!=ticket)return false;
        return true;
    }
    bool submit(U& ticket)noexcept {
        if(stop_.load(std::memory_order_relaxed)||issued_==std::numeric_limits<U>::max()
           ||(issued_&&!ready(issued_)))return false;
        ticket=++issued_;published_.store(ticket,std::memory_order_release);return true;
    }
    // Owner only, after acquiring all completion tickets, before next submit.
    bool stamps(U ticket,Stamp& lastStart,Stamp& lastFinish)const noexcept{
        if(!ready(ticket))return false;
        lastStart=*std::max_element(started_.begin(),started_.end());
        lastFinish=*std::max_element(finished_.begin(),finished_.end());
        return true;
    }
    void close()noexcept{
        gate(false);stop_.store(true,std::memory_order_release);
        for(auto& t:workers_)if(t.joinable())t.join();
    }
};
using Clock=std::chrono::steady_clock;
// Harness only. NEVER called in callback().
void drainOffline(PollPool& pool,U ticket){
    const auto limit=Clock::now()+std::chrono::seconds(5);
    while(!pool.ready(ticket)){
        if(Clock::now()>limit)throw std::runtime_error("offline drain timeout");
        std::this_thread::yield();
    }
}


constexpr unsigned samples=128;
struct Distribution {
    std::array<double,samples> values{};
    void report(const char* label){
        std::sort(values.begin(),values.end());
        std::printf(" %s_p50_us=%.3f %s_p99_us=%.3f %s_max_us=%.3f",label,(values[63]+values[64])/2,
            label,values[(99*samples+99)/100-1],label,values.back());
    }
};
double us(Clock::duration x){return std::chrono::duration<double,std::micro>(x).count();}
void boundaryTest(){
    const U p=1000000;
    check(!hotWindow(p,0,100));check(!hotWindow(p,p,0));
    check(!hotWindow(p-100001,p,100));check(hotWindow(p-100000,p,100));
    check(hotWindow(p,p,100));check(hotWindow(p+100000,p,100));check(!hotWindow(p+100001,p,100));
    check(hotWindow(p-200000,p,200));check(!hotWindow(p-200001,p,200));
    check(!hotWindow(std::numeric_limits<U>::max(),p,200));
}
void run(unsigned count,unsigned sleepUs,unsigned leadUs,unsigned pass){
    boundaryTest();
    Candidate c;PollPool pool(c,sleepUs,leadUs);auto oracle=fresh();
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    Distribution wake,finish,observed;
    unsigned over=0,omitted=0,expired=0,cancelled=0,hotAtDispatch=0;
    const double budget=count*1000000.0/44100.0;
    const auto period=std::chrono::nanoseconds(U(count)*1000000000u/44100u);
    const auto begin=Clock::now();const auto cpu=std::clock();
    measuring.store(true,std::memory_order_release);
    for(unsigned b=0;b<samples;++b){
        prepare(c.input,b,count);
        const auto target=Clock::now()+period;
        const unsigned mode=b%16;
        // Same owner schedule across policies. Hint is a time only, not PCM.
        if(mode==0){pool.predict(0);++omitted;}
        else if(mode==1){pool.predict(ns(target-std::chrono::microseconds(200)));++expired;}
        else {
            pool.predict(ns(target));
            if(mode==2){pool.predict(0);++cancelled;}
        }
        const U hint=mode==0||mode==2?0:ns(mode==1?target-std::chrono::microseconds(200):target);
        // Inject early/late arrivals without changing the predicted target.
        const int jitter=(mode>=3&&mode<=6)?-80:(mode>=7&&mode<=10)?80:0;
        std::this_thread::sleep_until(target+std::chrono::microseconds(jitter));
        U ticket=0;const auto t=Clock::now();
        hotAtDispatch+=hotWindow(ns(t),hint,leadUs);
        check(pool.submit(ticket));pool.predict(0);
        drainOffline(pool,ticket);
        const auto end=Clock::now();
        Clock::time_point lastStart,lastFinish;
        check(pool.stamps(ticket,lastStart,lastFinish));
        check(t<=lastStart&&lastStart<=lastFinish&&lastFinish<=end);
        wake.values[b]=us(lastStart-t);finish.values[b]=us(lastFinish-t);
        observed.values[b]=us(end-t);over+=observed.values[b]>budget;
        Output expected{};serial(*oracle,c.input,expected);compare(c.output,expected,count,pcm);
    }
    measuring.store(false,std::memory_order_release);
    const double wall=us(Clock::now()-begin);
    const double cpuUs=double(std::clock()-cpu)*1000000.0/CLOCKS_PER_SEC;
    check(omitted==8&&expired==8&&cancelled==8);
    check(hotAtDispatch<=samples-omitted-expired-cancelled);
    if(!leadUs)check(hotAtDispatch==0);
    check(allocations.load()==0&&frees.load()==0);
    check(pcm==U(samples)*routes*2*count);
    std::printf("PDC_PREDICT frames=%u sleep_us=%u lead_us=%u pass=%u samples=%u wall_us=%.3f cpu_us=%.3f cpu_pct=%.3f hot=%u omitted=%u expired=%u cancelled=%u",
        count,sleepUs,leadUs,pass,samples,wall,cpuUs,100*cpuUs/wall,hotAtDispatch,omitted,expired,cancelled);
    wake.report("last_start");finish.report("last_finish");observed.report("observed");
    std::printf(" over=%u checks=%llu pcm=%llu allocations=%llu frees=%llu failures=0\n",
        over,(unsigned long long)checks,(unsigned long long)pcm,
        (unsigned long long)allocations.load(),(unsigned long long)frees.load());
    checks=pcm=probe=0;
}
}
int main(int argc,char** argv){
    try{
        if(argc>2)return 2;
        const unsigned selected=argc==2?unsigned(std::strtoul(argv[1],nullptr,10)):0;
        if(argc==2&&selected!=32&&selected!=64&&selected!=128&&selected!=256)return 2;
        struct Policy {unsigned sleep,lead;};
        constexpr std::array<Policy,4> settings{{{0,0},{50,0},{50,100},{50,200}}};
        for(unsigned n:{32u,64u,128u,256u})if(!selected||selected==n){
            for(auto x:settings)run(n,x.sleep,x.lead,0);
            for(auto i=settings.rbegin();i!=settings.rend();++i)run(n,i->sleep,i->lead,1);
        }
        return 0;
    }catch(const std::exception& e){measuring.store(false);std::fprintf(stderr,"FAIL %s\n",e.what());return 1;}
}

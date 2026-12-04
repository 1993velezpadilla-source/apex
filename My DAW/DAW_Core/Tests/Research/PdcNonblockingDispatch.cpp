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
class PollPool {
    static_assert(std::atomic<U>::is_always_lock_free,"64-bit atomic required");
    static_assert(std::atomic<bool>::is_always_lock_free,"bool atomic required");
    Candidate& c_;
    alignas(64) std::atomic<U> published_{0};
    struct alignas(64) Completion { std::atomic<U> ticket{0}; };
    std::array<Completion,4> done_{};
    std::atomic<bool> stop_{false},hold_{false};
    std::array<std::thread,4> workers_{};
    U issued_=0;
    void worker(unsigned lane) noexcept {
        U seen=0;
        for(;;){
            const bool stop=stop_.load(std::memory_order_acquire);
            const U next=published_.load(std::memory_order_acquire);
            if(next==seen){if(stop)return;std::this_thread::yield();continue;}
            while(hold_.load(std::memory_order_acquire))std::this_thread::yield();
            render(*c_.history,c_.input,c_.output,lane);
            seen=next;
            done_[lane].ticket.store(seen,std::memory_order_release);
        }
    }
public:
    explicit PollPool(Candidate& c):c_(c){
        try{for(unsigned i=0;i<4;++i)workers_[i]=std::thread([this,i]{worker(i);});}
        catch(...){close();throw;}
    }
    PollPool(const PollPool&)=delete;
    ~PollPool(){close();}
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
struct Stats {unsigned accepted=0,fallback=0,busy=0,stale=0,repairs=0,reset=0,submitted=0,live=0,liveAccepted=0;};
struct Pilot {
    Bank bank;
    Candidate c;
    PollPool pool{c};
    U ticket=0;
    unsigned pos=0;
    Stats stats{};
    // Only called by the control/audio owner. No worker reads the bank.
    void reclaim(Key key,Output& scratch){
        if(!ticket||!pool.ready(ticket))return;
        c.drained=true;
        check(!bank.commit(c,key,scratch)); // old block/revision: never publish
        check(c.spent);
        check(bank.repair(c,0,0,true));
        ticket=0;++stats.stale;++stats.repairs;
    }
    void resetHistory(){
        bank.reset();pos=0;++stats.reset;
        if(!ticket){
            c.synchronized=false;c.drained=true;
            check(bank.repair(c,0,0,true));++stats.repairs;
        }
    }
    void submit(Key key,const Input& in){
        check(!ticket);
        check(bank.stage(c,key,in));
        check(pool.submit(ticket));++stats.submitted;
    }
    // Finite polling: each readiness check visits at most four atomics.
    // No mutex, CV, sleep, join or spin loop on this simulated callback path.
    void callback(Key key,const Input& in,Output& out,bool preSubmitted,bool allowSubmit){
        if(!preSubmitted){
            reclaim(key,out);
            if(!ticket&&allowSubmit)submit(key,in);
        }
        bool ok=false;
        if(ticket&&same(c.key,key)&&pool.ready(ticket)){
            c.drained=true;
            ok=bank.commit(c,key,out);
            if(ok){
                ++stats.accepted;
                check(bank.repair(c,pos,in.count,false));
                ticket=0;++stats.repairs;
            }else{
                check(c.spent); // discard drained invalid result
                bank.fallback(in,out);++stats.fallback;
                check(bank.repair(c,0,0,true));
                ticket=0;++stats.repairs;
                pos=(pos+in.count)%capacity;return;
            }
        }
        if(!ok){
            if(ticket&&!same(c.key,key))++stats.busy;
            bank.fallback(in,out);++stats.fallback;
        }
        pos=(pos+in.count)%capacity;
    }
};
void run(unsigned count){
    Pilot p;auto oracle=fresh();auto h=fresh();auto o=fresh();
    Key key{1,1,0};std::array<double,blocks> liveTimes{};unsigned liveN=0,over=0;
    const double budget=count*1000000.0/44100.0;
    measuring.store(true,std::memory_order_release);
    for(unsigned b=0;b<blocks;++b){
        key.block=b;Input in{};prepare(in,b,count);Output actual{},expected{};
        const unsigned phase=b%8;
        if(phase==2&&((b/8)%2)==0){
            ++key.graph;++key.epoch;p.resetHistory();reset(*oracle);
        }
        if(phase==0){
            // Positive control: a correctly completed candidate can commit.
            // Preparation and drain deliberately outside the callback timer.
            p.reclaim(key,actual);check(!p.ticket);
            p.submit(key,in);drainOffline(p.pool,p.ticket);
        }
        if(phase==1)p.pool.gate(true); // hold across three callback invocations
        if(phase==4){check(p.ticket!=0);drainOffline(p.pool,p.ticket);}
        const auto before=p.bank.revision();
        const auto t0=Clock::now();
        p.callback(key,in,actual,phase==0,phase!=2&&phase!=3);
        const double us=std::chrono::duration<double,std::micro>(Clock::now()-t0).count();
        check(p.bank.revision()==before+1);
        if(phase==0)check(!p.ticket);
        if(phase>=1&&phase<=3)check(p.ticket!=0);
        if(phase==3)p.pool.gate(false);
        if(phase>=4){
            ++p.stats.live;liveTimes[liveN++]=us;over+=us>budget;
            if(!p.ticket)++p.stats.liveAccepted;
            else drainOffline(p.pool,p.ticket); // harness, not callback
        }
        serial(*oracle,in,expected);compare(actual,expected,count,pcm);
        check(p.bank.copyForProbe(*h));check(copy(*o,*oracle));
        Input next{};prepare(next,b+1,count);Output a{},z{};
        serial(*h,next,a);serial(*o,next,z);compare(a,z,count,probe);
    }
    ++key.block;Output scratch{};p.reclaim(key,scratch);
    measuring.store(false,std::memory_order_release);
    check(!p.ticket);check(p.stats.accepted+p.stats.fallback==blocks);
    check(p.stats.accepted>=blocks/8&&p.stats.fallback>=3*blocks/8);
    check(p.stats.busy==2*blocks/8&&p.stats.reset==blocks/16);
    check(p.stats.stale>=blocks/8&&p.stats.live==blocks/2);
    check(p.stats.accepted==blocks/8+p.stats.liveAccepted);
    check(allocations.load()==0&&frees.load()==0);
    check(pcm==U(blocks)*routes*2*count&&probe==pcm);
    std::sort(liveTimes.begin(),liveTimes.begin()+liveN);
    std::printf("PDC_NONBLOCK frames=%u blocks=%u checks=%llu pcm=%llu probe=%llu accepted=%u fallback=%u busy=%u stale=%u reset=%u submitted=%u repairs=%u live=%u live_accepted=%u live_p99_us=%.3f live_max_us=%.3f live_over=%u allocations=%llu frees=%llu failures=0\n",
      count,blocks,(unsigned long long)checks,(unsigned long long)pcm,(unsigned long long)probe,
      p.stats.accepted,p.stats.fallback,p.stats.busy,p.stats.stale,p.stats.reset,p.stats.submitted,p.stats.repairs,p.stats.live,p.stats.liveAccepted,
      liveTimes[(99*liveN+99)/100-1],liveTimes[liveN-1],over,(unsigned long long)allocations.load(),(unsigned long long)frees.load());
    checks=pcm=probe=0;
}
}
int main(int argc,char** argv){
    try{
        if(argc>2)return 2;
        const unsigned selected=argc==2?unsigned(std::strtoul(argv[1],nullptr,10)):0;
        if(argc==2&&selected!=32&&selected!=64&&selected!=128&&selected!=256)return 2;
        for(unsigned n:{32u,64u,128u,256u})if(!selected||selected==n)run(n);
        return 0;
    }catch(const std::exception& e){measuring.store(false);std::fprintf(stderr,"FAIL %s\n",e.what());return 1;}
}

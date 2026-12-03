// Offline QA: incremental repair of two private, preallocated PDC histories.
// Worker waits and full JUCE allocator behavior are NOT real-time certified.
#include "PersistentFanoutPool.h"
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
void run(unsigned count,bool incremental,unsigned pass){Bank bank;auto oracle=fresh();auto h=fresh();auto o=fresh();Candidate a,c;Line small,empty;small.prepare(32);Line other;other.prepare(64);small.setDelaySamples(7);check(!small.copyPreparedHistoryFrom(other));check(small.getDelaySamples()==7&&small.getCapacity()==32);check(!empty.copyPreparedHistoryFrom(empty));check(!empty.resetPreparedHistory());check(small.copyPreparedHistoryFrom(small));
    DAW::Research::PersistentFanoutPool pool;Key key{1,1,0};using Clock=std::chrono::steady_clock;std::array<double,blocks> total{},repair{};unsigned totalOver=0,repairOver=0;unsigned accepted=0,fallbacks=0,conflicts=0,invalid=0,early=0,resets=0,replays=0,position=0,wraps=0;U copied=0;
    // Positive control: ordinary new/delete must be observed (volatile escape).
    measuring.store(true);void* volatile test=::operator new(37);::operator delete(test);measuring.store(false);check(allocations.load()==1&&frees.load()==1);allocations.store(0);frees.store(0);
    measuring.store(true,std::memory_order_release);
    const auto wallStart=Clock::now();const auto cpuStart=std::clock();
    const double budget=count*1000000.0/44100.0;
    for(unsigned b=0;b<blocks;++b){key.block=b;Input in{};prepare(in,b,count);auto wrong=in;wrong.pcm[0].l[0]+=0.125f;wrong.delay[0]=(wrong.delay[0]+137)%1026;const unsigned mode=(b/16)%8;
        const auto begin=Clock::now();
        check(bank.stage(a,key,mode==1||mode==2||mode==3||mode==5||mode==6?wrong:in));check(bank.stage(c,key,in));check(!bank.stage(a,key,in));Output actual{},expected{};const auto rev=bank.revision();
        check(!bank.commit(a,key,actual));check(!bank.commit(c,key,actual));early+=2;check(bank.revision()==rev);
        struct Pair{Candidate* a;Candidate* c;};Pair pair{&a,&c};const auto job=+[](void* p,unsigned lane)noexcept{auto& q=*static_cast<Pair*>(p);render(*q.a->history,q.a->input,q.a->output,lane);render(*q.c->history,q.c->input,q.c->output,lane);};
        std::uint64_t ticket=0;
        try{check(pool.submit(job,&pair,ticket));check(pool.wait(ticket,std::chrono::seconds(5)));}
        catch(...){pool.close();throw;} // drain before pair and candidate lifetimes end
        a.drained=c.drained=true;
        bool ok=false;
        if(mode==1){++key.epoch;check(!bank.commit(a,key,actual));++invalid;}
        else if(mode==2){a.output[0].l[0]=std::numeric_limits<float>::quiet_NaN();check(!bank.commit(a,key,actual));++invalid;}
        else if(mode==3||mode==6){bank.reset();++resets;++key.graph;++key.epoch;check(!bank.commit(a,key,actual));++invalid;}
        else if(mode==5){check(bank.commit(c,key,actual));++accepted;ok=true;check(!bank.commit(a,key,actual));++conflicts;}
        else{check(bank.commit(a,key,actual));++accepted;ok=true;check(!bank.commit(c,key,actual));++conflicts;}
        if(mode==2){check(bank.revision()==rev);check(bank.commit(c,key,actual));++accepted;ok=true;}
        if(!ok){check(!bank.commit(c,key,actual));++invalid;bank.fallback(in,actual);++fallbacks;}
        check(!bank.commit(a,key,actual));check(!bank.commit(c,key,actual));replays+=2;
        check(bank.revision()==rev+1+unsigned(mode==3||mode==6));
        const bool full=mode==3||mode==6;
        check(!bank.stage(a,key,in));check(!bank.stage(c,key,in));
        const auto rb=Clock::now();
        check(bank.repair(a,position,in.count,full||!incremental));check(bank.repair(c,position,in.count,full||!incremental));
        const auto re=Clock::now();
        repair[b]=std::chrono::duration<double,std::micro>(re-rb).count();
        total[b]=std::chrono::duration<double,std::micro>(re-begin).count();
        totalOver+=total[b]>budget;repairOver+=repair[b]>budget;
        check(!bank.repair(a,position,in.count,full));
        copied+=U(2)*routes*2*sizeof(float)*((full||!incremental)?capacity:in.count);
        if(full){position=0;reset(*oracle);}
        if(position+in.count>capacity)++wraps;
        position=(position+in.count)%capacity;
        serial(*oracle,in,expected);compare(actual,expected,in.count,pcm);
        // Probe a private copy with a future block and changed taps. Committed
        // history must match serial oracle, not merely the current output.
        check(bank.copyForProbe(*h));check(copy(*o,*oracle));Input next{};prepare(next,b+1,count);Output p{},q{};serial(*h,next,p);serial(*o,next,q);compare(p,q,next.count,probe);
    }
    measuring.store(false,std::memory_order_release);check(allocations.load()==0&&frees.load()==0);
    check(accepted==160&&fallbacks==96&&conflicts==128&&invalid==224&&early==512&&resets==64&&replays==512);
    const auto wall=std::chrono::duration<double>(Clock::now()-wallStart).count();const double cpuSeconds=double(std::clock()-cpuStart)/CLOCKS_PER_SEC;const double cpu=100.0*cpuSeconds/wall;
    std::sort(total.begin(),total.end());std::sort(repair.begin(),repair.end());
    check(pcm==U(blocks)*routes*2*count&&probe==pcm);
    std::printf("PDC_PERF policy=%s frames=%u pass=%u blocks=%u pcm=%llu probe=%llu checks=%llu bytes=%llu cpu_pct=%.3f cpu_us_block=%.3f repair_p50=%.3f repair_p99=%.3f repair_max=%.3f total_p50=%.3f total_p99=%.3f total_max=%.3f total_over=%u repair_over=%u allocations=%llu frees=%llu failures=0\n",incremental?"incremental":"full",count,pass,blocks,(unsigned long long)pcm,(unsigned long long)probe,(unsigned long long)checks,(unsigned long long)copied,cpu,cpuSeconds*1000000.0/blocks,(repair[127]+repair[128])/2,repair[253],repair.back(),(total[127]+total[128])/2,total[253],total.back(),totalOver,repairOver,(unsigned long long)allocations.load(),(unsigned long long)frees.load());
    checks=pcm=probe=0;
}
}
int main(int argc,char** argv){try{if(argc>2)return 2;const unsigned selected=argc==2?unsigned(std::strtoul(argv[1],nullptr,10)):0;if(argc==2&&selected!=32&&selected!=64&&selected!=128&&selected!=256)return 2;for(unsigned n: {32u,64u,128u,256u}){if(selected&&selected!=n)continue;run(n,false,0);run(n,true,0);run(n,true,1);run(n,false,1);}return 0;}catch(const std::exception& e){std::fprintf(stderr,"FAIL %s\n",e.what());return 1;}}

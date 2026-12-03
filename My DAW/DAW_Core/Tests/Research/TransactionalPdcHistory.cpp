// Offline QA: private PDC history copies; one owner publishes or serially falls back.
// Copying, allocation, destruction and worker waits are NOT real-time certified.
#include "PersistentFanoutPool.h"
#include "../../Source/SoundEngineCore/ApexPdcDelayLineCore.h"
#include <cmath>
#include <cstdio>
#include <memory>
namespace {
using U=std::uint64_t;
using Line=DAW::SoundEngine::ApexPdcDelayLineCore;
constexpr unsigned routes=16,frames=256,capacity=2048,blocks=512;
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
void prepare(Input& in,unsigned b){in.count=32u<<(b%4);for(unsigned r=0;r<routes;++r){in.delay[r]=int((r*73+(b/8)*131)%1026);for(unsigned f=0;f<in.count;++f){in.pcm[r].l[f]=float(int((b*7+r*13+f*3)%251)-125)/128.f;in.pcm[r].r[f]=float(int((b*3+r*17+f*11)%239)-119)/128.f;}}}
struct Candidate {std::unique_ptr<History> history;Input input{};Output output{};Key key{};U revision=0;bool drained=false,spent=false;};
class Bank {
    std::unique_ptr<History> h_=fresh();U revision_=0;
public:
    U revision()const noexcept{return revision_;}
    Candidate stage(Key k,const Input& in)const {Candidate c;c.history=std::make_unique<History>(*h_);c.input=in;c.key=k;c.revision=revision_;return c;}
    void reset(){if(revision_==std::numeric_limits<U>::max())throw std::overflow_error("revision exhausted");auto next=fresh();h_.swap(next);++revision_;}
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
    History copyForProbe()const{return *h_;}
};
U checks=0,pcm=0,probe=0;
void check(bool ok){++checks;if(!ok)throw std::runtime_error("transactional PDC QA failed");}
void compare(const Output& a,const Output& b,unsigned count,U& counter){for(unsigned r=0;r<routes;++r)for(unsigned f=0;f<count;++f){check(std::isfinite(a[r].l[f])&&std::memcmp(&a[r].l[f],&b[r].l[f],sizeof(float))==0);check(std::isfinite(a[r].r[f])&&std::memcmp(&a[r].r[f],&b[r].r[f],sizeof(float))==0);counter+=2;}}
void run(){Bank bank;auto oracle=fresh();DAW::Research::PersistentFanoutPool pool;Key key{1,1,0};unsigned accepted=0,fallbacks=0,conflicts=0,invalid=0,early=0,resets=0,replays=0;
    for(unsigned b=0;b<blocks;++b){key.block=b;Input in{};prepare(in,b);auto wrong=in;wrong.pcm[0].l[0]+=0.125f;wrong.delay[0]=(wrong.delay[0]+137)%1026;const unsigned mode=b%8;
        auto a=bank.stage(key,mode==1||mode==2||mode==3||mode==5||mode==6?wrong:in);auto c=bank.stage(key,in);Output actual{},expected{};const auto rev=bank.revision();
        check(!bank.commit(a,key,actual));check(!bank.commit(c,key,actual));early+=2;check(bank.revision()==rev);
        struct Pair{Candidate* a;Candidate* c;};Pair pair{&a,&c};const auto job=+[](void* p,unsigned lane)noexcept{auto& q=*static_cast<Pair*>(p);render(*q.a->history,q.a->input,q.a->output,lane);render(*q.c->history,q.c->input,q.c->output,lane);};
        std::uint64_t ticket=0;
        try{check(pool.submit(job,&pair,ticket));check(pool.wait(ticket,std::chrono::seconds(5)));}
        catch(...){pool.close();throw;} // drain before pair and candidate lifetimes end
        a.drained=c.drained=true;
        bool ok=false;
        if(mode==1){++key.epoch;check(!bank.commit(a,key,actual));++invalid;}
        else if(mode==2){a.output[0].l[0]=std::numeric_limits<float>::quiet_NaN();check(!bank.commit(a,key,actual));++invalid;}
        else if(mode==3||mode==6){bank.reset();oracle=fresh();++resets;++key.graph;++key.epoch;check(!bank.commit(a,key,actual));++invalid;}
        else if(mode==5){check(bank.commit(c,key,actual));++accepted;ok=true;check(!bank.commit(a,key,actual));++conflicts;}
        else{check(bank.commit(a,key,actual));++accepted;ok=true;check(!bank.commit(c,key,actual));++conflicts;}
        if(mode==2){check(bank.revision()==rev);check(bank.commit(c,key,actual));++accepted;ok=true;}
        if(!ok){check(!bank.commit(c,key,actual));++invalid;bank.fallback(in,actual);++fallbacks;}
        check(!bank.commit(a,key,actual));check(!bank.commit(c,key,actual));replays+=2;
        check(bank.revision()==rev+1+unsigned(mode==3||mode==6));serial(*oracle,in,expected);compare(actual,expected,in.count,pcm);
        // Probe a private copy with a future block and changed taps. Committed
        // history must match serial oracle, not merely the current output.
        auto h=bank.copyForProbe();auto o=*oracle;Input next{};prepare(next,b+1);Output p{},q{};serial(h,next,p);serial(o,next,q);compare(p,q,next.count,probe);
    }
    check(accepted==320&&fallbacks==192&&conflicts==256&&invalid==448&&early==1024&&resets==128&&replays==1024);
    std::printf("APEX_TRANSACTIONAL_PDC blocks=%u accepted=%u fallback=%u conflicts=%u invalid=%u early=%u resets=%u replay=%u pcm=%llu probe=%llu checks=%llu failures=0\n",blocks,accepted,fallbacks,conflicts,invalid,early,resets,replays,(unsigned long long)pcm,(unsigned long long)probe,(unsigned long long)checks);
}
}
int main(){try{run();return 0;}catch(const std::exception& e){std::fprintf(stderr,"FAIL %s\n",e.what());return 1;}}

// Standalone QA. One reservation owner, one protector. No production authority.
#include "PersistentFanoutPool.h"
#include <cstdio>
#include <cmath>
namespace {
using U=std::uint64_t;
struct Key {unsigned graph,epoch;};
struct Ticket {Key key{};unsigned id=0;};
enum class Finish {retry,wrong,stale,accepted};
class Barrier {
    static_assert(std::atomic<U>::is_always_lock_free,"64-bit lock-free atomic required");
    static constexpr U closed=1ull<<31, mask=closed-1;
    static U packed(Key k) noexcept{return (U(k.graph)<<48)|(U(k.epoch)<<32);}
    static bool valid(Key k) noexcept{return k.graph>0&&k.graph<=65535&&k.epoch>0&&k.epoch<=65535;}
    static bool sameKey(U s,Key k) noexcept{return valid(k)&&(s>>32)==(packed(k)>>32);}
    std::atomic<U> state_{packed({1,1})};
    unsigned last_=0; // sole reservation owner; never wrap or reuse tickets
public:
    bool reserve(Key k,Ticket& out) noexcept {
        if(!valid(k)||last_==mask)return false;
        U expected=packed(k);const unsigned id=last_+1;
        if(!state_.compare_exchange_strong(expected,expected|id,std::memory_order_acq_rel,std::memory_order_acquire))return false;
        last_=id;out={k,id};return true;
    }
    // Update both generation fields and close admission in one atomic operation.
    // False means no change; a control owner may retry a collision outside audio.
    bool advance(Key k,bool& retained) noexcept {
        U old=state_.load(std::memory_order_acquire);
        if(!valid(k)||k.graph<(old>>48)||k.epoch<((old>>32)&65535)||sameKey(old,k))return false;
        if(!state_.compare_exchange_strong(old,packed(k)|closed|(old&mask),std::memory_order_acq_rel,std::memory_order_acquire))return false;
        retained=(old&mask)!=0;return true;
    }
    bool reopen(Key k) noexcept {
        U old=state_.load(std::memory_order_acquire);
        return sameKey(old,k)&&state_.compare_exchange_strong(old,old&~closed,std::memory_order_acq_rel,std::memory_order_acquire);
    }
    // Call only after worker ownership ends. Validity is linearized here, not
    // an authorization to write PCM later against a changed audio graph.
    Finish finish(Ticket t) noexcept {
        U old=state_.load(std::memory_order_acquire);
        if(!t.id||(old&mask)!=t.id)return Finish::wrong;
        const bool current=sameKey(old,t.key)&&!(old&closed);
        if(!state_.compare_exchange_strong(old,old&~mask,std::memory_order_acq_rel,std::memory_order_acquire))return Finish::retry;
        return current?Finish::accepted:Finish::stale;
    }
};
U checks=0,failures=0;
void check(bool ok) noexcept{++checks;if(!ok)++failures;}
Finish retire(Barrier& b,Ticket t){for(;;){const auto f=b.finish(t);if(f!=Finish::retry)return f;std::this_thread::yield();}}
void sequential(){Barrier b;Ticket old{},fresh{},unused{};bool retained=false;
    check(!b.reserve({0,1},unused));check(!b.reserve({1,2},unused));check(b.reserve({1,1},old));
    check(b.advance({1,2},retained)&&retained);check(!b.reopen({1,1}));check(!b.reserve({1,2},unused));
    check(b.reopen({1,2}));check(!b.reserve({1,2},unused));check(retire(b,old)==Finish::stale);
    check(b.reserve({1,2},fresh));check(retire(b,old)==Finish::wrong);check(!b.reserve({1,2},unused));check(retire(b,fresh)==Finish::accepted);
    check(!b.advance({1,1},retained));check(!b.advance({65536,2},retained));check(!b.advance({1,2},retained));
    check(b.advance({65535,65535},retained)&&!retained);check(b.reopen({65535,65535}));check(!b.advance({1,1},retained));
}
void race(){constexpr unsigned rounds=8192;Barrier b;std::atomic<unsigned> start{0},done{0};Ticket ticket{};Finish result=Finish::wrong;
    std::thread worker([&]{for(unsigned n=1;n<=rounds;++n){while(start.load(std::memory_order_acquire)!=n)std::this_thread::yield();result=retire(b,ticket);done.store(n,std::memory_order_release);}});
    unsigned accepted=0,stale=0;
    for(unsigned n=1;n<=rounds;++n){Key k{1+(n-1)/64,n},next{1+n/64,n+1};check(b.reserve(k,ticket));bool retained=false;
        if(n%3==0){while(!b.advance(next,retained))std::this_thread::yield();start.store(n,std::memory_order_release);}
        else {start.store(n,std::memory_order_release);if(n%3==1)while(done.load(std::memory_order_acquire)!=n)std::this_thread::yield();while(!b.advance(next,retained))std::this_thread::yield();}
        while(done.load(std::memory_order_acquire)!=n)std::this_thread::yield();
        check(result==(retained?Finish::stale:Finish::accepted));if(result==Finish::accepted)++accepted;else if(result==Finish::stale)++stale;
        if(n%3==0)check(retained);
        if(n%3==1)check(!retained);
        Ticket fresh{};check(!b.reserve(next,fresh));check(b.reopen(next));check(b.reserve(next,fresh));check(retire(b,ticket)==Finish::wrong);check(retire(b,fresh)==Finish::accepted);
    }worker.join();check(accepted+stale==rounds);std::printf("race rounds=%u accepted=%u stale=%u\n",rounds,accepted,stale);
}
constexpr unsigned frames=64,destinations=16,sources=8,blocks=1024;
using PCM=std::array<float,frames>;
struct Stereo{PCM l{},r{};};
struct Context{std::array<Stereo,sources> src{};std::array<PCM,sources> gain{};std::array<Stereo,destinations> out{};};
void render(Context& c,unsigned lane) noexcept {for(unsigned d=lane;d<destinations;d+=4){auto& o=c.out[d];o={};for(unsigned s=0;s<sources;++s)if((s+d)%3!=0)DAW::SoundEngine::ApexMixFanoutCore::addStereoWithGain(c.src[s].l.data(),c.src[s].r.data(),c.gain[s].data(),o.l.data(),o.r.data(),frames);}}
void dsp(){Barrier b;Context actual{},oracle{};DAW::Research::PersistentFanoutPool pool;const auto job=+[](void* p,unsigned l)noexcept{render(*static_cast<Context*>(p),l);};Key key{1,1};unsigned accepted=0,stale=0;U pcm=0;
    for(unsigned n=0;n<blocks;++n){for(unsigned s=0;s<sources;++s)for(unsigned i=0;i<frames;++i){actual.src[s].l[i]=float(int((n+s*7+i*3)%251)-125)/128.f;actual.src[s].r[i]=float(int((n*3+s+i*11)%239)-119)/128.f;actual.gain[s][i]=float(int((n+s+i)%33)-16)/16.f;}
        Ticket t{};if(!b.reserve(key,t))throw std::runtime_error("reserve failed");U id=0;if(!pool.submit(job,&actual,id))throw std::runtime_error("submit failed");const bool invalid=n%4==0;bool retained=false;
        if(invalid){++key.epoch;if(n%64==0)++key.graph;check(b.advance(key,retained)&&retained);check(b.reopen(key));Ticket denied{};check(!b.reserve(key,denied));}
        if(!pool.wait(id,std::chrono::seconds(5)))throw std::runtime_error("worker timeout");
        const auto f=retire(b,t);
        if(invalid){check(f==Finish::stale);++stale;actual.src[0].l[0]+=0.125f;for(unsigned l=0;l<4;++l)render(actual,l);}else{check(f==Finish::accepted);++accepted;}
        oracle.src=actual.src;oracle.gain=actual.gain;for(unsigned l=0;l<4;++l)render(oracle,l);
        for(unsigned d=0;d<destinations;++d)for(unsigned i=0;i<frames;++i){const auto& a=actual.out[d];const auto& o=oracle.out[d];check(std::isfinite(a.l[i])&&std::memcmp(&a.l[i],&o.l[i],sizeof(float))==0);check(std::isfinite(a.r[i])&&std::memcmp(&a.r[i],&o.r[i],sizeof(float))==0);pcm+=2;}
    }check(accepted==768&&stale==256);std::printf("dsp blocks=%u accepted=%u stale_fallback=%u pcm=%llu\n",blocks,accepted,stale,(unsigned long long)pcm);
}
}
int main(){try{sequential();race();dsp();std::printf("APEX_GENERATION_BARRIER checks=%llu failures=%llu\n",(unsigned long long)checks,(unsigned long long)failures);return failures?1:0;}catch(const std::exception& e){std::fprintf(stderr,"FAIL %s\n",e.what());return 2;}}

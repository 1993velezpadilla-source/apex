// Standalone QA: immutable synthetic inputs, bounded queues, audio-owned keys.
#include "PersistentFanoutPool.h"
#include <cstdio>
#include <cmath>
namespace {
using U=std::uint64_t;
constexpr unsigned cap=8,frames=64,sources=8,dests=16,rounds=128,span=32;
struct Key{U sequence,graph,epoch;};
bool same(Key a,Key b)noexcept{return a.sequence==b.sequence&&a.graph==b.graph&&a.epoch==b.epoch;}
using PCM=std::array<float,frames>;
struct Stereo{PCM l{},r{};};
using Output=std::array<Stereo,dests>;
struct Context{std::array<Stereo,sources> src{};std::array<PCM,sources> gain{};Output out{};};
struct Result{Key key{};Output out{};};
void prepare(Key k,Context& c) noexcept{for(unsigned s=0;s<sources;++s)for(unsigned i=0;i<frames;++i){c.src[s].l[i]=float(int((k.sequence+k.graph*7+k.epoch*5+s*7+i*3)%251)-125)/128.f;c.src[s].r[i]=float(int((k.sequence*3+k.epoch*11+s+i*11)%239)-119)/128.f;c.gain[s][i]=float(int((k.sequence+k.graph+s+i)%33)-16)/16.f;}}
void render(Context& c,unsigned lane) noexcept{for(unsigned d=lane;d<dests;d+=4){auto& o=c.out[d];o={};for(unsigned s=0;s<sources;++s)if((s+d)%3!=0)DAW::SoundEngine::ApexMixFanoutCore::addStereoWithGain(c.src[s].l.data(),c.src[s].r.data(),c.gain[s].data(),o.l.data(),o.r.data(),frames);}}
// Fixed SPSC ownership. Unsigned modular counters; producer never overwrites unread slot.
template<class T> class Ring{
    static_assert(std::atomic<unsigned>::is_always_lock_free,"lock-free indexes required");
    std::array<T,cap> slots_{};alignas(64) std::atomic<unsigned> w_{0};alignas(64) std::atomic<unsigned> r_{0};
public:
    bool push(const T& value) noexcept{const auto w=w_.load(std::memory_order_relaxed);if(w-r_.load(std::memory_order_acquire)==cap)return false;slots_[w%cap]=value;w_.store(w+1,std::memory_order_release);return true;}
    const T* peek()const noexcept{const auto r=r_.load(std::memory_order_relaxed);return r==w_.load(std::memory_order_acquire)?nullptr:&slots_[r%cap];}
    void pop() noexcept{r_.store(r_.load(std::memory_order_relaxed)+1,std::memory_order_release);}
    unsigned available()const noexcept{return w_.load(std::memory_order_acquire)-r_.load(std::memory_order_acquire);} // consumer only
};
struct Stats{U checks=0,pcm=0,hits=0,fallback=0,stale=0,late=0,full=0,protectedBlocks=0;};
void check(Stats& s,bool ok){++s.checks;if(!ok)throw std::runtime_error("QA check failed");}
// Consumer owns current key for the entire simulated block; never keeps a borrowed slot.
bool take(Ring<Result>& q,Key wanted,Output& out,Stats& s) noexcept{
    for(unsigned n=0;n<cap;++n){const auto* p=q.peek();if(!p||p->key.sequence>wanted.sequence)return false;
        const bool hit=same(p->key,wanted);if(hit)out=p->out;else if(p->key.sequence==wanted.sequence)++s.stale;else ++s.late;
        q.pop();if(hit)return true;
    }return false;
}
void run(){
    Ring<Key> tasks;Ring<Result> results;Stats s;std::atomic<bool> stop{false},paused{true},ack{false},failed{false};
    std::atomic<U> computed{0},blocked{0};Context workerContext{};DAW::Research::PersistentFanoutPool pool;
    const auto job=+[](void* p,unsigned lane)noexcept{render(*static_cast<Context*>(p),lane);};
    std::thread coordinator([&]{try{while(!stop.load(std::memory_order_acquire)){
        if(paused.load(std::memory_order_acquire)){ack.store(true,std::memory_order_release);while(paused.load(std::memory_order_acquire)&&!stop.load(std::memory_order_acquire))std::this_thread::yield();ack.store(false,std::memory_order_release);continue;}
        const auto* p=tasks.peek();if(!p){std::this_thread::yield();continue;}const auto k=*p;tasks.pop();prepare(k,workerContext);U ticket=0;
        if(!pool.submit(job,&workerContext,ticket)||!pool.wait(ticket,std::chrono::seconds(5)))throw std::runtime_error("pool failure");
        Result r{k,workerContext.out};computed.fetch_add(1,std::memory_order_relaxed);
        if(!results.push(r)){blocked.fetch_add(1,std::memory_order_release);while(!results.push(r)){if(stop.load(std::memory_order_acquire))return;std::this_thread::yield();}}
    }}catch(...){failed.store(true,std::memory_order_release);}});
    struct Join{std::atomic<bool>& stop;std::thread& t;~Join(){stop.store(true,std::memory_order_release);if(t.joinable())t.join();}} join{stop,coordinator};
    auto await=[&](auto pred){const auto limit=std::chrono::steady_clock::now()+std::chrono::seconds(5);while(!pred()){if(failed.load(std::memory_order_acquire)||std::chrono::steady_clock::now()>limit)throw std::runtime_error("QA timeout");std::this_thread::yield();}};
    Context fallback{},oracle{};Output actual{};
    auto consume=[&](Key k,bool requireHit,bool protect){const bool hit=take(results,k,actual,s);if(requireHit)check(s,hit);if(protect){check(s,!hit);++s.protectedBlocks;}if(hit)++s.hits;else{++s.fallback;prepare(k,fallback);for(unsigned l=0;l<4;++l)render(fallback,l);actual=fallback.out;}prepare(k,oracle);for(unsigned l=0;l<4;++l)render(oracle,l);for(unsigned d=0;d<dests;++d)for(unsigned i=0;i<frames;++i){check(s,std::isfinite(actual[d].l[i])&&std::memcmp(&actual[d].l[i],&oracle.out[d].l[i],sizeof(float))==0);check(s,std::isfinite(actual[d].r[i])&&std::memcmp(&actual[d].r[i],&oracle.out[d].r[i],sizeof(float))==0);s.pcm+=2;}};
    U admitted=0;
    for(unsigned r=0;r<rounds;++r){const U base=U(r)*span,graph=70000+r,epoch=90000+2*r;
        await([&]{return ack.load(std::memory_order_acquire);});
        for(unsigned i=0;i<cap;++i){check(s,tasks.push({base+i,graph,epoch}));++admitted;}
        check(s,!tasks.push({base+cap,graph,epoch}));++s.full;
        paused.store(false,std::memory_order_release);await([&]{return !ack.load(std::memory_order_acquire);});await([&]{return results.available()==cap;});
        const auto previousBlocked=blocked.load(std::memory_order_acquire);
        // Seek: queued first eight results are obsolete; next eight use the new key.
        for(unsigned i=8;i<16;++i){check(s,tasks.push({base+i,graph,epoch+1}));++admitted;}
        await([&]{return blocked.load(std::memory_order_acquire)>previousBlocked;});
        for(unsigned i=0;i<8;++i)consume({base+i,graph,epoch+1},false,false);
        await([&]{return results.available()==cap;});
        for(unsigned i=8;i<16;++i)consume({base+i,graph,epoch+1},true,false);
        // Explicit live-protection interval: no task admitted for these four blocks.
        for(unsigned i=16;i<20;++i)consume({base+i,graph,epoch+1},false,true);
        // Burst of twelve requests, nonblocking producer; drop saturated submissions.
        for(unsigned i=20;i<span;++i){if(tasks.push({base+i,graph,epoch+1}))++admitted;else ++s.full;consume({base+i,graph,epoch+1},false,false);}
        // Drain only in offline harness before next cycle. No slot reset or counter reuse.
        await([&]{while(results.peek()){++s.late;results.pop();}return computed.load(std::memory_order_acquire)==admitted;});
        // computed increments before publication, so pause acknowledgement also fences final push.
        paused.store(true,std::memory_order_release);await([&]{while(results.peek()){++s.late;results.pop();}return ack.load(std::memory_order_acquire);});
        while(results.peek()){++s.late;results.pop();}
    }
    stop.store(true,std::memory_order_release);coordinator.join();check(s,!failed.load(std::memory_order_acquire));check(s,s.hits+s.fallback==rounds*span);check(s,s.stale==rounds*8&&s.hits>=rounds*8&&s.protectedBlocks==rounds*4);check(s,computed.load()==admitted);check(s,blocked.load()>=rounds);check(s,s.hits+s.stale+s.late==admitted);
    std::printf("APEX_SCHEDULER_STRESS rounds=%u blocks=%u admitted=%llu computed=%llu hits=%llu fallback=%llu stale=%llu late=%llu queue_full=%llu result_backpressure=%llu protected=%llu pcm=%llu checks=%llu failures=0\n",rounds,rounds*span,(unsigned long long)admitted,(unsigned long long)computed.load(),(unsigned long long)s.hits,(unsigned long long)s.fallback,(unsigned long long)s.stale,(unsigned long long)s.late,(unsigned long long)s.full,(unsigned long long)blocked.load(),(unsigned long long)s.protectedBlocks,(unsigned long long)s.pcm,(unsigned long long)s.checks);
}
}
int main(){try{run();return 0;}catch(const std::exception& e){std::fprintf(stderr,"FAIL %s\n",e.what());return 1;}}

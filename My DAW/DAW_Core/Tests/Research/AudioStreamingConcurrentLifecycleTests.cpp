#include "../../Source/AudioEngineCore/AudioStreamingPooledSession.h"
#include "../../Source/AudioEngineCore/AudioStreamingSchedulerCore.h"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <thread>

using S=DAW::AudioStreamingPooledSession;
using M=S::Manager;
using P=S::Controller;
using C=P::Cache;
using Scheduler=DAW::AudioStreamingSchedulerCore;
using Clock=std::chrono::steady_clock;
constexpr unsigned streams=8,rounds=16,blocks=256;
constexpr auto bytes=M::Admission::streamPcmBytes;
std::uint64_t checks=0;
void check(bool ok){++checks;if(!ok){std::fprintf(stderr,"LIFECYCLE failure at %llu\n",(unsigned long long)checks);std::abort();}}
float sample(unsigned source,unsigned generation,std::int64_t pos,int channel)
{
    return float((pos%4093)*2+channel+source*8192+generation*65536)/1048576.f;
}
struct Result
{
    std::uint64_t pcm=0,blocks=0,seeks=0,missing=0,errors=0;
};
int main()
{
    M pool(streams*bytes+4096,4096);
    const M::Input input{48000*120,2,true,true,false,true};
    std::uint64_t pcm=0,rendered=0,seeks=0,services=0,missing=0;
    for(unsigned round=0;round<rounds;++round)
    {
        std::array<std::unique_ptr<S>,streams> sessions;
        for(unsigned i=0;i<streams;++i)
        {
            sessions[i]=S::create(pool,i+1,input);
            check(bool(sessions[i]));
            check(sessions[i]->decodeLeft()[0]==0.f);
        }
        check(pool.stats().bytes==streams*bytes&&pool.stats().active==streams);
        check(!S::create(pool,1,input)&&!S::create(pool,100,input));
        std::array<Result,streams> results{};
        std::array<std::thread,streams> owners;
        std::array<std::uint64_t,streams> workerServices{};
        std::atomic<bool> start{false},stop{false};
        std::atomic<unsigned> ready{0};
        std::thread worker([&]
        {
            Scheduler scheduler;
            while(!start.load(std::memory_order_acquire))std::this_thread::yield();
            while(!stop.load(std::memory_order_acquire))
            {
                const auto serviced=scheduler.step(streams,[&](unsigned i)
                {
                    return sessions[i]->controller().cache().serviceOne([&](C::Key k,float* l,float* r)
                    {
                        auto* dl=sessions[i]->decodeLeft();
                        auto* dr=sessions[i]->decodeRight();
                        for(int j=0;j<k.count;++j)
                        {
                            dl[j]=sample(i,round,k.start+j,0);
                            dr[j]=sample(i,round,k.start+j,1);
                        }
                        std::copy_n(dl,k.count,l);std::copy_n(dr,k.count,r);
                        ++workerServices[i];
                        return k.count;
                    });
                });
                if(!serviced.serviced)std::this_thread::sleep_for(std::chrono::microseconds(serviced.idleUs));
            }
        });
        for(unsigned i=0;i<streams;++i)
            owners[i]=std::thread([&,i]
            {
                auto& session=*sessions[i];
                auto& p=session.controller();
                auto& out=results[i];
                std::mt19937_64 rng(145900u+round*streams+i);
                std::int64_t pos=0;
                ready.fetch_add(1,std::memory_order_release);
                while(!start.load(std::memory_order_acquire))std::this_thread::yield();
                for(unsigned block=0;block<blocks;++block)
                {
                    const int n=int(rng()%P::maxCallback)+1;
                    if(block%8==0)
                    {
                        pos=std::int64_t(rng()%2000000);
                        if(!p.prepareSeek(pos)){++out.errors;break;}
                        ++out.seeks;
                        // Invalidate an outstanding epoch while the worker may
                        // still be decoding it. Never free its storage early.
                        if(block%32==0)
                        {
                            pos=std::int64_t(rng()%2000000);
                            if(!p.prepareSeek(pos)){++out.errors;break;}
                            ++out.seeks;
                        }
                    }
                    const auto deadline=Clock::now()+std::chrono::seconds(5);
                    // Explicit non-audible readiness handshake, not RT wait.
                    while(!p.seekReady(pos,n))
                    {
                        if(Clock::now()>deadline){++out.errors;return;}
                        std::this_thread::sleep_for(std::chrono::microseconds(25));
                    }
                    auto* l=session.outputLeft();auto* r=session.outputRight();
                    const auto v=p.render(pos,n,l,r,P::maxCallback);
                    out.missing+=v.missing;
                    if(!v.valid||v.missing||v.failed||v.padded){++out.errors;return;}
                    for(int j=0;j<n;++j)
                    {
                        if(l[j]!=sample(i,round,pos+j,0)||r[j]!=sample(i,round,pos+j,1))
                        {++out.errors;return;}
                        out.pcm+=2;
                    }
                    ++out.blocks;pos+=n;
                }
            });
        while(ready.load(std::memory_order_acquire)!=streams)std::this_thread::yield();
        start.store(true,std::memory_order_release);
        // The control owner may inspect/reclaim idle entries, but must never
        // inspect active PCM, release active leases, or mutate controllers.
        for(unsigned i=0;i<32;++i)
        {
            pool.collectIdle();
            check(pool.stats().active==streams&&pool.stats().bytes==streams*bytes);
            std::this_thread::yield();
        }
        for(auto& t:owners)t.join();
        stop.store(true,std::memory_order_release);
        worker.join();
        for(unsigned i=0;i<streams;++i)
        {
            check(results[i].errors==0&&results[i].blocks==blocks&&results[i].missing==0);
            check(results[i].seeks==blocks/8+blocks/32);
            check(workerServices[i]>0);
            pcm+=results[i].pcm;rendered+=results[i].blocks;seeks+=results[i].seeks;
            services+=workerServices[i];missing+=results[i].missing;
        }
        // Recycle only after both producer and consumer have joined.
        for(auto& s:sessions)s.reset();
        check(pool.stats().idle==streams&&pool.stats().active==0);
        if(round%2==1){pool.collectIdle();check(pool.stats().bytes==0&&pool.stats().streams==0);}
    }
    check(rendered==std::uint64_t(streams)*rounds*blocks);
    check(pool.stats().bytes==0&&missing==0);
    std::printf("STREAM_LIFECYCLE rounds=%u sessions=%u blocks=%llu seeks=%llu pcm=%llu services=%llu missing=%llu checks=%llu failures=0\n",
        rounds,rounds*streams,(unsigned long long)rendered,(unsigned long long)seeks,
        (unsigned long long)pcm,(unsigned long long)services,(unsigned long long)missing,(unsigned long long)checks);
}

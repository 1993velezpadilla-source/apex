#include "../../Source/AudioEngineCore/AudioStreamingWindowedHermiteCore.h"
#include "../../Source/AudioEngineCore/AudioStreamingSchedulerCore.h"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <thread>
using H=DAW::AudioStreamingWindowedHermiteCore;
using W=H::Source;
using S=W::Session;
using M=S::Manager;
using P=S::Controller;
using Clock=std::chrono::steady_clock;
constexpr unsigned streams=8,rounds=4,blocks=4096;
constexpr std::int64_t length=48000ll*60*60;
constexpr auto bytes=M::Admission::streamPcmBytes;
std::uint64_t checks=0;
unsigned contextRound=0,contextBlock=0,contextSource=0;
void verify(bool ok,const char* expr,int line)
{
    ++checks;
    if(!ok)
    {
        std::fprintf(stderr,"ENDURANCE failure at %llu line=%d round=%u block=%u source=%u expression=%s\n",
            (unsigned long long)checks,line,contextRound,contextBlock,contextSource,expr);
        std::abort();
    }
}
#define check(expr) verify((expr),#expr,__LINE__)
float sample(std::int64_t p,unsigned source,unsigned generation,int ch)
{
    return float((p*7+ch*31+source*19+generation*37)%4093-2046)/4096.f;
}
struct Owner
{
    std::unique_ptr<S> session;
    std::unique_ptr<W> source;
    H hermite;
    std::array<double,256> rate{};
    std::array<float,256> l{},r{};
    double delta=0;
    bool reverse=false;
};
int main()
{
    M pool(streams*bytes,0,0);
    std::uint64_t pcm=0,rendered=0,seeks=0,unavailable=0,services=0,readyRetries=0;
    for(unsigned round=0;round<rounds;++round)
    {
        contextRound=round;contextBlock=0;
        std::array<Owner,streams> owners;
        for(unsigned i=0;i<streams;++i)
        {
            auto& o=owners[i];
            o.session=S::create(pool,i+1,{length,2,true,true,false,true});
            check(bool(o.session));
            o.source=std::make_unique<W>(*o.session,length);
            o.rate.fill(1.0);
            o.delta=double(i*65536);
            o.l.fill(123.f);o.r.fill(-123.f);
            const auto cold=o.hermite.render(*o.source,length,0,length,false,o.delta,
                o.rate.data(),256,o.l.data(),o.r.data(),256);
            check(cold.status==H::Status::unavailable&&cold.nextDelta==o.delta);
            for(int j=0;j<256;++j)check(o.l[j]==123.f&&o.r[j]==-123.f);
            ++unavailable;
        }
        check(pool.stats().bytes==streams*bytes&&pool.stats().active==streams);
        std::atomic<bool> stop{false};
        std::array<std::uint64_t,streams> served{};
        std::thread worker([&]{
            DAW::AudioStreamingSchedulerCore scheduler;
            while(!stop.load(std::memory_order_acquire))
            {
                const auto result=scheduler.step(streams,[&](unsigned i)
                {
                    return owners[i].session->controller().cache().serviceOne(
                        [&](P::Cache::Key k,float* l,float* r)
                        {
                            const int n=int(std::max<std::int64_t>(0,std::min<std::int64_t>(k.count,length-k.start)));
                            for(int j=0;j<n;++j)
                            {
                                l[j]=sample(k.start+j,i,round,0);
                                r[j]=sample(k.start+j,i,round,1);
                            }
                            ++served[i];return n;
                        });
                });
                if(!result.serviced)std::this_thread::sleep_for(std::chrono::microseconds(result.idleUs));
            }
        });
        std::mt19937_64 rng(14520+round);
        for(unsigned block=0;block<blocks;++block)
        {
            contextBlock=block;
            const int n=32<<(block%4);
            std::array<H::Plan,streams> plans;
            for(unsigned i=0;i<streams;++i)
            {
                contextSource=i;
                auto& o=owners[i];
                if(block%64==0)
                {
                    o.delta=double(rng()%std::uint64_t(length-1000000))+0.25;
                    o.reverse=((block/64+i+round)%2)!=0;
                    ++seeks;
                }
                for(int j=0;j<n;++j)o.rate[j]=double(4+rng()%29)/8.0;
                plans[i]=H::plan(length,0,length,o.reverse,o.delta,o.rate.data(),n);
                check(plans[i].valid);
                if(block%64==0)check(H::prepare(*o.source,plans[i]));
            }
            // Explicit non-audible readiness handshake; never inside render.
            const auto deadline=Clock::now()+std::chrono::seconds(5);
            for(;;)
            {
                bool all=true;
                for(unsigned i=0;i<streams;++i)all=H::ready(*owners[i].source,plans[i])&&all;
                if(all)break;
                ++readyRetries;check(Clock::now()<deadline);
                std::this_thread::sleep_for(std::chrono::microseconds(25));
            }
            for(unsigned i=0;i<streams;++i)
            {
                contextSource=i;
                auto& o=owners[i];
                const auto d=o.hermite.render(*o.source,length,0,length,o.reverse,o.delta,
                    o.rate.data(),n,o.l.data(),o.r.data(),256);
                check(d.status==H::Status::complete);
                for(int j=0;j<n;++j)
                {
                    const double p=o.reverse?double(length-1)-o.delta:o.delta;
                    const auto center=std::int64_t(std::floor(p));
                    const float frac=float(p-center);
                    for(int ch=0;ch<2;++ch)
                    {
                        const auto safe=[&](std::int64_t k){return k>=0&&k<length?sample(k,i,round,ch):0.f;};
                        const float y0=safe(center-1),y1=safe(center),y2=safe(center+1),y3=safe(center+2);
                        const float c0=y1,c1=.5f*(y2-y0);
                        const float c2=y0-2.5f*y1+2.f*y2-.5f*y3;
                        const float c3=.5f*(y3-y0)+1.5f*(y1-y2);
                        const float expected=((c3*frac+c2)*frac+c1)*frac+c0;
                        const float actual=ch?o.r[j]:o.l[j];
                        check(std::memcmp(&expected,&actual,sizeof(float))==0);++pcm;
                    }
                    o.delta+=o.rate[j];
                }
                check(d.nextDelta==o.delta);++rendered;
            }
            if(block%64==0)
            {
                pool.collectIdle();
                check(pool.stats().bytes==streams*bytes&&pool.stats().active==streams&&pool.stats().idle==0);
            }
        }
        stop.store(true,std::memory_order_release);worker.join();
        for(unsigned i=0;i<streams;++i)
        {
            check(served[i]>0);services+=served[i];
            owners[i].source.reset();owners[i].session.reset();
        }
        check(pool.stats().idle==streams&&pool.stats().active==0);
        // Alternate reuse and reclamation; never free active worker storage.
        if(round%2==1){pool.collectIdle();check(pool.stats().bytes==0);}
    }
    check(rendered==std::uint64_t(rounds)*blocks*streams);
    check(pcm==std::uint64_t(rounds)*(blocks/4)*(32+64+128+256)*streams*2);
    check(unavailable==rounds*streams&&pool.stats().bytes==0);
    std::printf("STREAM_ENDURANCE rounds=%u blocks=%llu pcm=%llu seeks=%llu cold=%llu services=%llu retries=%llu checks=%llu failures=0\n",
        rounds,(unsigned long long)rendered,(unsigned long long)pcm,(unsigned long long)seeks,
        (unsigned long long)unavailable,(unsigned long long)services,(unsigned long long)readyRetries,
        (unsigned long long)checks);
}

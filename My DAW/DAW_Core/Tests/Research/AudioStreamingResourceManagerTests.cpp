#include "../../Source/AudioEngineCore/AudioStreamingResourceManager.h"
#include <cstdio>
#include <cstdlib>
#include <random>
#include <type_traits>
using M=DAW::AudioStreamingResourceManager;
using A=M::Admission;
using C=M::Choice;
using B=M::Bytes;
std::uint64_t checks=0;
void check(bool ok){++checks;if(!ok){std::fprintf(stderr,"RESOURCE failure check=%llu\n",(unsigned long long)checks);std::abort();}}
int main()
{
    static_assert(!std::is_copy_constructible<M::Lease>::value);
    static_assert(std::is_nothrow_move_constructible<M::Lease>::value);
    const A::Input small{128,2,true,true,false,true};
    const A::Input large{48000*60,2,true,true,false,true};
    constexpr B stream=A::streamPcmBytes, tiny=128*2*sizeof(float);
    {
        M pool(8*stream+tiny+64,64);
        auto a=pool.acquire(1,large);
        check(a&&a.choice()==C::streamCandidate&&a.bytes()==stream);
        check(a.data()[0]==0.f&&a.data()[stream/sizeof(float)-1]==0.f);
        a.data()[0]=42.f;
        auto b=pool.acquire(1,large);
        check(b&&b.data()==a.data()&&b.data()[0]==42.f);
        check(pool.stats().bytes==stream&&pool.stats().active==1);
        auto mismatch=large;mismatch.frames++;
        check(!pool.acquire(1,mismatch));
        auto disabled=large;disabled.researchEnabled=false;
        check(!pool.acquire(1,disabled));
        a.reset();pool.collectIdle();
        check(b.data()[0]==42.f&&pool.stats().active==1);
        b.reset();check(pool.stats().idle==1&&pool.stats().bytes==stream);
        auto reused=pool.acquire(1,large);
        check(reused&&reused.data()[0]==42.f);
        reused.reset();pool.collectIdle();
        check(pool.stats().bytes==0&&pool.stats().streams==0);
        std::array<M::Lease,8> live;
        for(unsigned i=0;i<8;++i){live[i]=pool.acquire(100+i,large);check(bool(live[i]));}
        check(pool.stats().streams==8&&pool.stats().bytes==8*stream);
        check(!pool.acquire(200,large));
        auto resident=pool.acquire(201,small);
        check(resident&&resident.choice()==C::resident&&resident.bytes()==tiny);
        check(!pool.acquire(202,small));
        live[0].reset();
        auto replacement=pool.acquire(200,large);
        check(replacement&&pool.stats().streams==8);
        for(unsigned i=1;i<8;++i)check(live[i].data()!=nullptr);
        resident.reset();
        replacement.reset();
        for(auto& l:live)l.reset();
        pool.collectIdle();
        check(pool.stats().bytes==0&&pool.stats().streams==0&&pool.stats().active==0);
    }
    {
        M pool(tiny+10,10);
        auto a=pool.acquire(1,small);
        check(a&&pool.stats().bytes==tiny);
        check(!pool.acquire(2,small));
        a.reset();
        auto b=pool.acquire(2,small);
        check(b&&pool.stats().bytes==tiny&&pool.stats().idle==0);
        check(!pool.acquire(0,small));
        auto invalid=small;invalid.frames=0;
        check(!pool.acquire(3,invalid));
        auto moved=std::move(b);
        check(moved&&!b&&pool.stats().active==1);
        moved.reset();pool.collectIdle();check(pool.stats().bytes==0);
    }
    {
        M pool(64*tiny+1);
        std::array<M::Lease,M::capacity> all;
        for(std::size_t i=0;i<all.size();++i){all[i]=pool.acquire(i+1,small);check(bool(all[i]));}
        check(!pool.acquire(100,small));
        all[0].reset();check(bool(pool.acquire(100,small)));
        check(pool.stats().bytes==64*tiny);
    }
    {
        M::Lease survivor;
        {
            M pool(tiny);
            survivor=pool.acquire(1,small);
            check(bool(survivor));survivor.data()[0]=17.f;
        }
        check(survivor.data()[0]==17.f);
        survivor.reset();
        check(!survivor&&survivor.data()==nullptr);
    }
    constexpr unsigned trials=20000;
    std::mt19937_64 rng(1457);
    {
        constexpr B limit=8*stream+16*tiny+4096,headroom=4096;
        M pool(limit,headroom);
        std::array<M::Lease,32> leases;
        std::array<unsigned,32> keys{};
        for(unsigned t=0;t<trials;++t)
        {
            const unsigned slot=unsigned(rng()%leases.size());
            leases[slot].reset();keys[slot]=0;
            pool.collectIdle();
            if(rng()%4!=0)
            {
                const unsigned key=unsigned(rng()%32)+1;
                const bool streaming=key<=16;
                const auto before=pool.stats();
                float* shared=nullptr;
                for(std::size_t j=0;j<leases.size();++j)
                    if(keys[j]==key)shared=leases[j].data();
                const bool expected=shared||
                    (before.bytes+(streaming?stream:tiny)<=limit-headroom&&
                     (!streaming||before.streams<8));
                auto l=pool.acquire(key,streaming?large:small);
                check(bool(l)==expected);
                if(l)
                {
                    check(l.bytes()==(streaming?stream:tiny));
                    check(l.choice()==(streaming?C::streamCandidate:C::resident));
                    if(shared)check(l.data()==shared);
                    else check(l.data()[0]==0.f);
                    l.data()[0]=float(key);
                    leases[slot]=std::move(l);keys[slot]=key;
                }
            }
            std::array<bool,33> seen{};
            B bytes=0;unsigned active=0,streams=0;
            for(std::size_t j=0;j<leases.size();++j)if(keys[j])
            {
                check(bool(leases[j])&&leases[j].data()[0]==float(keys[j]));
                if(!seen[keys[j]])
                {
                    seen[keys[j]]=true;++active;
                    if(keys[j]<=16){++streams;bytes+=stream;}else bytes+=tiny;
                }
            }
            const auto stats=pool.stats();
            check(stats.bytes==bytes&&stats.active==active&&stats.streams==streams&&stats.idle==0);
            check(stats.bytes<=limit-headroom&&stats.streams<=8);
        }
        for(auto& l:leases)l.reset();
        pool.collectIdle();check(pool.stats().bytes==0&&pool.stats().streams==0);
    }
    std::printf("STREAM_RESOURCE trials=%u checks=%llu failures=0\n",trials,(unsigned long long)checks);
}

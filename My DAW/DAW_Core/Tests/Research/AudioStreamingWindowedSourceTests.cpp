#include "../../Source/AudioEngineCore/AudioStreamingWindowedSourceCore.h"
#include <cstdio>
#include <cstdlib>
#include <random>
using W=DAW::AudioStreamingWindowedSourceCore;
using S=W::Session;
using M=S::Manager;
using P=S::Controller;
using R=W::Route;
constexpr std::int64_t length=4800000;
constexpr auto residentBytes=std::uint64_t(length)*2*sizeof(float);
constexpr auto streamBytes=M::Admission::streamPcmBytes;
std::uint64_t checks=0,pcm=0;
void check(bool ok){++checks;if(!ok){std::fprintf(stderr,"EVICTION failure at %llu\n",(unsigned long long)checks);std::abort();}}
float sample(std::int64_t pos,int ch){return float((pos*7+ch*31)%251-125)/256.f;}
int main()
{
    M pool(residentBytes+streamBytes+4096,4096,0);
    auto resident=pool.acquire(1,{length,2,true,true,false,false});
    check(bool(resident)&&resident.choice()==M::Choice::resident);
    for(std::int64_t i=0;i<length;++i)
    {
        resident.data()[i]=sample(i,0);
        resident.data()[length+i]=sample(i,1);
    }
    auto session=S::create(pool,2,{length,2,true,true,false,true});
    check(bool(session)&&pool.stats().bytes==residentBytes+streamBytes);
    W source(*session,length);
    constexpr std::int64_t backup=500003;
    check(source.stageRecoveryQuiescent(backup,256,resident.data()+backup,resident.data()+length+backup));
    auto& cache=session->controller().cache();
    auto decode=[](P::Cache::Key k,float* l,float* r)
    {
        const int n=int(std::max<std::int64_t>(0,std::min<std::int64_t>(k.count,length-k.start)));
        for(int i=0;i<n;++i){l[i]=sample(k.start+i,0);r[i]=sample(k.start+i,1);}
        return n;
    };
    auto prime=[&](std::int64_t pos,int n)
    {
        check(source.prepareSeek(pos));
        for(int i=0;i<16;++i)
        {
            while(cache.serviceOne(decode)){}
            if(source.ready(pos,n))return;
        }
        check(false);
    };
    std::array<float,256> l{},r{};
    auto verify=[&](std::int64_t start,int n)
    {
        for(int i=0;i<n;++i)
        {check(l[i]==sample(start+i,0));check(r[i]==sample(start+i,1));pcm+=2;}
    };
    prime(0,256);
    check(source.read(0,256,l.data(),r.data(),256).route==R::stream);
    for(int i=0;i<256;++i)
        check(l[i]==resident.data()[i]&&r[i]==resident.data()[length+i]);
    resident.reset();pool.collectIdle();
    check(pool.stats().bytes==streamBytes&&pool.stats().active==1&&pool.stats().idle==0);
    // No reference allocation remains. A cold missing block can only recover
    // the exact saved range. No replay of old audio at unrelated positions.
    check(source.read(backup+3,64,l.data(),r.data(),256).route==R::recovery);
    verify(backup+3,64);
    l.fill(123.f);r.fill(-123.f);
    check(source.read(800003,256,l.data(),r.data(),256).route==R::unavailable);
    for(int i=0;i<256;++i)check(l[i]==123.f&&r[i]==-123.f);
    prime(800003,256);
    check(source.read(800003,256,l.data(),r.data(),256).route==R::stream);verify(800003,256);
    std::mt19937_64 rng(14516);
    constexpr unsigned trials=4096;
    for(unsigned i=0;i<trials;++i)
    {
        const int n=int(rng()%256)+1;
        const auto pos=std::int64_t(rng()%std::uint64_t(length-n+1));
        prime(pos,n);
        check(source.read(pos,n,l.data(),r.data(),256).route==R::stream);
        verify(pos,n);
    }
    prime(length-17,17);
    check(source.read(length-17,17,l.data(),r.data(),256).route==R::stream);verify(length-17,17);
    l.fill(123.f);r.fill(-123.f);
    check(source.read(length-17,18,l.data(),r.data(),256).route==R::invalid);
    check(source.read(-1,1,l.data(),r.data(),256).route==R::invalid);
    check(source.read(0,257,l.data(),r.data(),256).route==R::invalid);
    for(int i=0;i<256;++i)check(l[i]==123.f&&r[i]==-123.f);
    // Evict cached pages with a disjoint region and then inject a complete
    // corrupt decode for the independently staged recovery window.
    prime(backup+40*P::pageFrames,256); // same direct-map slot, distinct page
    check(source.prepareSeek(backup));
    for(int i=0;i<16;++i)
    {
        while(cache.serviceOne([](P::Cache::Key k,float* a,float* b)
        {std::fill_n(a,k.count,0.f);std::fill_n(b,k.count,0.f);return k.count;})){}
        if(source.ready(backup,256))break;
    }
    check(source.ready(backup,256));
    const auto fault=source.read(backup,256,l.data(),r.data(),256);
    check(fault.route==R::recovery&&fault.integrityFault&&source.integrityFault());
    verify(backup,256);
    source.clearRecoveryQuiescent();
    check(!source.prepareSeek(0)&&!source.ready(0,64));
    l.fill(123.f);r.fill(-123.f);
    check(source.read(backup,256,l.data(),r.data(),256).route==R::unavailable);
    for(int i=0;i<256;++i)check(l[i]==123.f&&r[i]==-123.f);
    check(pool.stats().bytes==streamBytes);
    // source outlives session only at scope exit; no further source access.
    std::printf("STREAM_EVICTION trials=%u pcm=%llu resident_released=%llu retained_pcm=%llu checks=%llu failures=0\n",
        trials,(unsigned long long)pcm,(unsigned long long)residentBytes,
        (unsigned long long)(streamBytes+W::recoveryPcmBytes),(unsigned long long)checks);
}

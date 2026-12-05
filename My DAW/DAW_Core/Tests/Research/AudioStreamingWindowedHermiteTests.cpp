#include "../../Source/AudioEngineCore/AudioStreamingWindowedHermiteCore.h"
#include <cstdio>
#include <cstdlib>
#include <random>
using H=DAW::AudioStreamingWindowedHermiteCore;
using W=H::Source;
using S=W::Session;
using M=S::Manager;
using P=S::Controller;
constexpr int length=1048576+37;
std::uint64_t checks=0,pcm=0,forward=0,reverse=0;
void check(bool ok){++checks;if(!ok){std::fprintf(stderr,"HERMITE failure at %llu\n",(unsigned long long)checks);std::abort();}}
float sample(std::int64_t pos,int ch){return float((pos*7+ch*31)%251-125)/256.f;}
int main()
{
    M pool(M::Admission::streamPcmBytes,0,0);
    auto session=S::create(pool,1,{length,2,true,true,false,true});
    check(bool(session));
    W source(*session,length);
    H hermite;
    auto& cache=session->controller().cache();
    auto decoder=[](P::Cache::Key k,float* l,float* r)
    {
        const int n=int(std::max<std::int64_t>(0,std::min<std::int64_t>(k.count,length-k.start)));
        for(int i=0;i<n;++i){l[i]=sample(k.start+i,0);r[i]=sample(k.start+i,1);}
        return n;
    };
    std::array<double,H::maxFrames> rates{};
    std::array<float,H::maxFrames> l{},r{};
    auto prime=[&](const H::Plan& plan)
    {
        check(H::prepare(source,plan));
        for(int i=0;i<32;++i)
        {
            while(cache.serviceOne(decoder)){}
            if(H::ready(source,plan))return;
        }
        check(false);
    };
    auto run=[&](int begin,int end,bool reversed,double delta,int frames)
    {
        auto plan=H::plan(length,begin,end,reversed,delta,rates.data(),frames);
        check(plan.valid&&plan.count>0&&plan.count<=H::maxWindow);
        prime(plan);
        const auto result=hermite.render(source,length,begin,end,reversed,delta,rates.data(),frames,
            l.data(),r.data(),H::maxFrames);
        check(result.status==H::Status::complete);
        for(int s=0;s<frames;++s)
        {
            const double pos=reversed?double(end-1)-delta:double(begin)+delta;
            const int i1=int(std::floor(pos));
            const float frac=float(pos-i1);
            for(int ch=0;ch<2;++ch)
            {
                const auto safe=[&](int idx){return idx>=begin&&idx<end?sample(idx,ch):0.f;};
                const float y0=safe(i1-1),y1=safe(i1),y2=safe(i1+1),y3=safe(i1+2);
                const float c0=y1,c1=0.5f*(y2-y0);
                const float c2=y0-2.5f*y1+2.0f*y2-0.5f*y3;
                const float c3=0.5f*(y3-y0)+1.5f*(y1-y2);
                const float expected=((c3*frac+c2)*frac+c1)*frac+c0;
                const float actual=ch?r[s]:l[s];
                check(std::memcmp(&actual,&expected,sizeof(float))==0);++pcm;
            }
            delta+=rates[s];
        }
        check(result.nextDelta==delta);
        if(reversed)++reverse;else ++forward;
    };
    rates.fill(1.0);
    // Cold block: no partial publication and no transport advancement.
    l.fill(123.f);r.fill(-123.f);
    const auto cold=hermite.render(source,length,0,length,false,4095.25,rates.data(),256,l.data(),r.data(),256);
    check(cold.status==H::Status::unavailable&&cold.nextDelta==4095.25);
    for(int i=0;i<256;++i)check(l[i]==123.f&&r[i]==-123.f);
    run(0,length,false,4095.25,256);
    run(4095,4096,false,0.0,1);run(4095,4096,true,0.0,1);
    run(0,length,false,length-1.0,1);run(0,length,true,0.0,1);
    run(12,4097,false,0.25,256);run(12,4097,true,0.25,256);
    rates.fill(4.0);
    run(0,length,false,4093.75,256);run(0,length,true,4093.75,256);
    // Legacy forward prefetch can leave requests for the direct-map slot
    // of a subsequently required reverse/boundary page. Exact-window
    // readiness must settle those requests and freeze the complete range.
    for(int i=0;i<64;++i)
    {
        const int boundary=(10+i)*P::pageFrames;
        check(session->controller().prepareSeek(boundary));
        while(cache.serviceOne(decoder)){}
        rates.fill(2.0);
        const double delta=boundary-300.25;
        const auto p=H::plan(length,0,length,false,delta,rates.data(),256);
        check(p.valid&&p.start<boundary&&p.start+p.count>boundary);
        for(int retry=0;retry<32&&!H::ready(source,p);++retry)
            while(cache.serviceOne(decoder)){}
        check(H::ready(source,p));
        const auto d=hermite.render(source,length,0,length,false,delta,rates.data(),256,l.data(),r.data(),256);
        check(d.status==H::Status::complete&&d.missing==0&&d.failed==0&&d.padded==0);
        // Retest through the existing independent sample oracle.
        run(0,length,false,delta,256);
    }
    std::mt19937_64 rng(14518);
    constexpr unsigned trials=8192;
    for(unsigned t=0;t<trials;++t)
    {
        const int begin=int(rng()%std::uint64_t(length-4096));
        const int end=begin+2048+int(rng()%2048);
        const int frames=1+int(rng()%256);
        const bool reversed=(t&1)!=0;
        const double delta=double(rng()%512)+double(rng()%16)/16.;
        for(int i=0;i<frames;++i)rates[i]=double(1+rng()%64)/16.;
        run(begin,end,reversed,delta,frames);
    }
    rates.fill(1.0);
    // Fresh cache: service only the first page. The first raw chunk
    // is complete, but a later chunk crosses into the absent page.
    {
        M otherPool(M::Admission::streamPcmBytes,0,0);
        auto other=S::create(otherPool,1,{length,2,true,true,false,true});
        check(bool(other));W partial(*other,length);
        rates.fill(2.0);
        const double delta=4096-300.0;
        const auto p=H::plan(length,0,length,false,delta,rates.data(),256);
        check(p.valid&&p.count>256);
        check(H::prepare(partial,p));
        check(other->controller().cache().serviceOne(decoder));
        check(partial.readyRange(p.start,256));
        check(!H::ready(partial,p));
        l.fill(123.f);r.fill(-123.f);
        const auto d=hermite.render(partial,length,0,length,false,delta,rates.data(),256,l.data(),r.data(),256);
        check(d.status==H::Status::unavailable&&d.nextDelta==delta);
        for(int i=0;i<256;++i)check(l[i]==123.f&&r[i]==-123.f);
    }
    rates.fill(1.0);
    // Invalid inputs are rejected without touching output.
    l.fill(123.f);r.fill(-123.f);
    auto invalid=[&](double delta,int frames)
    {
        const auto d=hermite.render(source,length,0,length,false,delta,rates.data(),frames,l.data(),r.data(),256);
        check(d.status==H::Status::invalid);
        for(int i=0;i<256;++i)check(l[i]==123.f&&r[i]==-123.f);
    };
    invalid(-1.0,1);invalid(double(length),1);invalid(0,257);
    rates[0]=std::numeric_limits<double>::infinity();invalid(0,1);
    rates[0]=4.01;invalid(0,1);
    rates[0]=0;invalid(0,1);
    check(pool.stats().bytes==M::Admission::streamPcmBytes);
    std::printf("STREAM_HERMITE trials=%u pcm=%llu forward=%llu reverse=%llu scratch_pcm=%llu checks=%llu failures=0\n",
        trials,(unsigned long long)pcm,(unsigned long long)forward,(unsigned long long)reverse,
        (unsigned long long)H::scratchPcmBytes,(unsigned long long)checks);
}

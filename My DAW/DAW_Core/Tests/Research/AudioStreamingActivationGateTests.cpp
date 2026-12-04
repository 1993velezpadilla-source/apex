#include "../../Source/AudioEngineCore/AudioStreamingActivationGate.h"
#include <cstdio>
#include <cstdlib>
#include <random>
using G=DAW::AudioStreamingActivationGate;
using R=G::Route;
using Why=G::Reason;
using U=G::U;
std::uint64_t checks=0;
void check(bool ok){++checks;if(!ok){std::fprintf(stderr,"ACTIVATION failure at %llu\n",(unsigned long long)checks);std::abort();}}
G::Conditions good(unsigned rate=48000,unsigned buffer=64,unsigned streams=8)
{
    G::Conditions c;
    c.identity={1,2,3,rate,buffer,streams};
    c.explicitlyEnabled=c.platformQualified=c.immutableWav=c.identityPath=
        c.sourceRateMatches=c.exclusivePoolReady=c.workerReady=c.seekPrimed=
        c.residentFallbackReady=true;
    c.needsWholeBuffer=false;
    return c;
}
G::Evidence evidence(const G::Conditions& c)
{
    G::Evidence e;
    e.identity=c.identity;
    e.shadowObserved=e.shadowMatched=G::minShadowFrames;
    e.callbacks=G::minCallbacks;
    e.p99RenderNs=c.identity.budgetNs()/4;
    e.maxRenderNs=c.identity.budgetNs()/2;
    e.lifecycleCertified=e.diskCertified=e.performanceCertified=true;
    return e;
}
G::Block block(const G::Conditions& c)
{
    G::Block b;b.identity=c.identity;
    b.residentBlockReady=b.streamBlockComplete=b.streamEligible=b.workerHealthy=true;
    b.frames=c.identity.buffer;return b;
}
int main()
{
    G gate;
    auto c=good();auto e=evidence(c);auto b=block(c);
    check(!gate.active()&&gate.selectBlock(b).route==R::resident);
    check(G::evaluate({},{}).route==R::unavailable);
    check(gate.armQuiescent(c,e).route==R::stream&&gate.active());
    check(gate.selectBlock(b).route==R::stream);
    gate.disarmQuiescent();check(!gate.active()&&gate.selectBlock(b).route==R::resident);
    constexpr unsigned admissionFaults=36,runtimeFaults=15;
    for(unsigned rate:{44100u,48000u})for(unsigned buffer:{32u,64u,128u,256u})
        for(unsigned streams=1;streams<=8;++streams)
        {
            c=good(rate,buffer,streams);e=evidence(c);b=block(c);
            check(G::evaluate(c,e).route==R::stream);
            for(unsigned fault=0;fault<admissionFaults;++fault)
            {
                auto x=c;auto y=e;
                switch(fault)
                {
                case 0:x.explicitlyEnabled=false;break;
                case 1:x.platformQualified=false;break;
                case 2:x.identity.sourceRevision=0;break;
                case 3:x.identity.session=0;break;
                case 4:x.identity.graphRevision=0;break;
                case 5:x.identity.rate=96000;break;
                case 6:x.identity.buffer=512;break;
                case 7:x.identity.streams=9;break;
                case 8:x.immutableWav=false;break;
                case 9:x.identityPath=false;break;
                case 10:x.needsWholeBuffer=true;break;
                case 11:x.sourceRateMatches=false;break;
                case 12:x.exclusivePoolReady=false;break;
                case 13:x.workerReady=false;break;
                case 14:x.seekPrimed=false;break;
                case 15:x.residentFallbackReady=false;break;
                case 16:++y.identity.sourceRevision;break;
                case 17:++y.identity.session;break;
                case 18:++y.identity.graphRevision;break;
                case 19:y.identity.rate=96000;break;
                case 20:++y.identity.buffer;break;
                case 21:++y.identity.streams;break;
                case 22:y.lifecycleCertified=false;break;
                case 23:y.diskCertified=false;break;
                case 24:y.performanceCertified=false;break;
                case 25:--y.callbacks;break;
                case 26:--y.shadowObserved;--y.shadowMatched;break;
                case 27:--y.shadowMatched;break;
                case 28:++y.shadowMismatch;break;
                case 29:++y.shadowMissing;break;
                case 30:++y.shadowFailed;break;
                case 31:++y.shadowPadded;break;
                case 32:++y.p99RenderNs;break;
                case 33:++y.maxRenderNs;break;
                case 34:y.p99RenderNs=0;break;
                case 35:y.maxRenderNs=y.p99RenderNs-1;break;
                }
                check(gate.armQuiescent(x,y).route==
                    (x.residentFallbackReady?R::resident:R::unavailable));
                check(!gate.active()&&gate.selectBlock(b).route==R::resident);
            }
            for(unsigned fault=0;fault<runtimeFaults;++fault)
            {
                check(gate.armQuiescent(c,e).route==R::stream);
                auto x=b;
                switch(fault)
                {
                case 0:++x.identity.sourceRevision;break;
                case 1:++x.identity.session;break;
                case 2:++x.identity.graphRevision;break;
                case 3:++x.identity.rate;break;
                case 4:++x.identity.buffer;break;
                case 5:++x.identity.streams;break;
                case 6:x.residentBlockReady=false;break;
                case 7:x.streamBlockComplete=false;break;
                case 8:x.streamEligible=false;break;
                case 9:x.workerHealthy=false;break;
                case 10:x.frames=0;break;
                case 11:x.frames=buffer+1;break;
                case 12:x.missing=1;break;
                case 13:x.failed=1;break;
                case 14:x.padded=1;break;
                }
                const auto decision=gate.selectBlock(x);
                check(decision.route==(x.residentBlockReady?R::resident:R::unavailable));
                check(decision.reason==Why::runtimeFault&&!gate.active());
                check(gate.selectBlock(b).route==R::resident);
            }
            check(gate.armQuiescent(c,e).route==R::stream);
            auto x=b;x.deadlineExceeded=true;
            check(gate.selectBlock(x).route==R::resident&&!gate.active());
        }
    std::mt19937_64 rng(14512);
    constexpr unsigned trials=1000000;
    U accepted=0,rejected=0;
    for(unsigned i=0;i<trials;++i)
    {
        c=good((rng()&1)?44100:48000,32u<<(rng()%4),unsigned(rng()%8)+1);
        e=evidence(c);
        const auto mask=rng()%256;
        if(mask&1)e.missing=1;
        if(mask&2)e.failed=1;
        if(mask&4)e.wrong=1;
        if(mask&8)e.overruns=1;
        if(mask&16)e.lateCompletions=1;
        if(mask&32)e.shadowMatched=std::numeric_limits<U>::max();
        if(mask&64)c.residentFallbackReady=false;
        if(mask&128)e.maxRenderNs=std::numeric_limits<U>::max();
        const auto d=gate.armQuiescent(c,e);
        const auto expected=mask==0?R::stream:c.residentFallbackReady?R::resident:R::unavailable;
        check(d.route==expected);
        check(gate.active()==(mask==0));
        if(mask==0)++accepted;else ++rejected;
        auto x=block(c);x.residentBlockReady=c.residentFallbackReady;
        check(gate.selectBlock(x).route==expected);
        if(mask==0)
        {
            x.missing=1;check(gate.selectBlock(x).route==R::resident);
            x.missing=0;check(gate.selectBlock(x).route==R::resident);
        }
    }
    check(accepted+rejected==trials&&accepted>0);
    std::printf("STREAM_ACTIVATION trials=%u accepted=%llu rejected=%llu checks=%llu failures=0\n",trials,(unsigned long long)accepted,(unsigned long long)rejected,(unsigned long long)checks);
}

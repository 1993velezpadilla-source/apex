#include "../../Source/AudioEngineCore/AudioStreamingAdmissionCore.h"
#include <cstdio>
#include <cstdlib>
#include <random>

using A=DAW::AudioStreamingAdmissionCore;
using C=A::Choice;
using B=A::Bytes;
std::uint64_t checks=0;
void check(bool ok){++checks;if(!ok){std::fprintf(stderr,"ADMISSION failure check=%llu\n",(unsigned long long)checks);std::abort();}}
int main()
{
    constexpr B m=A::MiB;
    A::Input in{48000,2,true,true,false,true};
    A::Budget b{256*m,0,32*m,0,16*m};
    check(A::streamPcmBytes==788480);
    check(A::decide(in,b).choice==C::resident);
    in.frames=48000*60;
    check(A::decide(in,b).choice==C::streamCandidate);
    in.needsWholeBuffer=true;check(A::decide(in,b).choice==C::resident);
    in.needsWholeBuffer=false;in.researchEnabled=false;
    check(A::decide(in,b).choice==C::resident);
    in.researchEnabled=true;b.streams=8;
    check(A::decide(in,b).choice==C::resident);
    b.limit=32*m;b.headroom=32*m;check(A::decide(in,b).choice==C::defer);
    b.streams=0;b.headroom=0;b.limit=A::streamPcmBytes;
    check(A::decide(in,b).choice==C::streamCandidate);
    --b.limit;check(A::decide(in,b).choice==C::defer);
    in.frames=std::numeric_limits<std::int64_t>::max();in.channels=64;
    check(A::decide(in,b).reason==A::Reason::arithmeticOverflow);
    in.frames=std::int64_t(1)<<33;in.channels=2;b.limit=256*m;
    check(A::decide(in,b).choice==C::streamCandidate);
    in.immutableWav=false;check(A::decide(in,b).choice==C::defer);
    in.frames=0;check(A::decide(in,b).choice==C::invalid);
    in.frames=1;in.channels=0;check(A::decide(in,b).choice==C::invalid);
    in.channels=2;b.streams=9;check(A::decide(in,b).choice==C::invalid);

    std::mt19937_64 rng(1456);
    std::uint64_t resident=0,stream=0,defer=0,invalid=0;
    constexpr unsigned trials=1000000;
    for(unsigned i=0;i<trials;++i)
    {
        A::Input x;
        x.frames=(i%13==0)?std::numeric_limits<std::int64_t>::max():
            std::int64_t(rng()%100000000)-1;
        x.channels=unsigned(rng()%5);
        x.immutableWav=(rng()%4)!=0;x.nativeIdentityPath=(rng()%4)!=0;
        x.needsWholeBuffer=(rng()%4)==0;x.researchEnabled=(rng()%4)!=0;
        A::Budget y{rng()%(512*m),rng()%(256*m),rng()%(64*m),
                    unsigned(rng()%10),rng()%(32*m)};
        if(i%17==0)y.used=std::numeric_limits<B>::max();
        if(i%19==0)y.headroom=std::numeric_limits<B>::max();
        const auto d=A::decide(x,y);
        const bool metadata=x.frames>0&&x.channels>0&&x.channels<=64&&y.streams<=8;
        const bool overflow=metadata&&B(x.frames)>std::numeric_limits<B>::max()/(4ull*x.channels);
        if(!metadata||overflow){check(d.choice==C::invalid);++invalid;continue;}
        const auto bytes=B(x.frames)*4*x.channels;
        const auto remaining=y.used>y.limit?0:y.headroom>y.limit-y.used?0:y.limit-y.used-y.headroom;
        const bool full=bytes<=remaining&&x.frames<=std::numeric_limits<int>::max();
        const bool eligible=x.researchEnabled&&x.immutableWav&&x.nativeIdentityPath&&!x.needsWholeBuffer&&x.channels<=2;
        const bool bounded=eligible&&y.streams<8&&remaining>=A::streamPcmBytes;
        check(d.residentBytes==bytes&&d.remaining==remaining&&d.streamBytes==A::streamPcmBytes);
        if(d.choice==C::resident){++resident;check(full);}
        else if(d.choice==C::streamCandidate){++stream;check(bounded);}
        else if(d.choice==C::defer){++defer;check(!full&&!bounded);}
        else check(false);
        if(full&&(!eligible||bytes<=y.preferStreamingAbove||bytes<=A::streamPcmBytes))check(d.choice==C::resident);
        else if(bounded)check(d.choice==C::streamCandidate);
        else if(full)check(d.choice==C::resident);
        else check(d.choice==C::defer);
    }
    check(resident+stream+defer+invalid==trials);
    std::printf("STREAM_ADMISSION trials=%u resident=%llu stream=%llu defer=%llu invalid=%llu checks=%llu failures=0\n",
      trials,(unsigned long long)resident,(unsigned long long)stream,(unsigned long long)defer,
      (unsigned long long)invalid,(unsigned long long)checks);
}

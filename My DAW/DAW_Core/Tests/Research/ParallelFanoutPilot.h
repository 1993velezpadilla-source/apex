#pragma once
// QA only. Each destination has one exclusive writer; per-destination
// accumulation order is identical to the serial fanout. No graph/DSP state
// mutation, callback synchronization, PDC, or production dispatch.
#include "../../Source/SoundEngineCore/ApexMixFanoutCore.h"
#include <array>
#include <vector>
#include <thread>
#include <cstdint>
#include <cstring>
#include <cmath>
#include <stdexcept>
namespace DAW::Research {
struct FanoutPilotStats {
    std::uint64_t cells=0,blocks=0,routeCalls=0,pcm=0,guards=0,failures=0;
};
inline FanoutPilotStats runParallelFanoutPilot()
{
    using Mix=SoundEngine::ApexMixFanoutCore;
    constexpr int destinations=16, workers=4, blocks=128;
    struct Edge {int source,dest,kind;};
    struct Source {std::vector<float> l,r,gain,mute;};
    struct Stereo {std::vector<float> l,r;};
    struct Join {
        std::array<std::thread,workers> threads;
        ~Join(){for(auto& t:threads)if(t.joinable())t.join();}
    };
    FanoutPilotStats stats;
    for(int tracks:{8,32})for(int frames:{64,256})
    {
        const auto stride=static_cast<std::size_t>(frames+2);
        const auto length=blocks*stride;
        std::vector<Source> src(static_cast<std::size_t>(tracks));
        std::vector<Edge> edges;
        std::array<std::vector<std::size_t>,destinations> incoming;
        const auto add=[&](int s,int d,int k){
            incoming[static_cast<std::size_t>(d)].push_back(edges.size());
            edges.push_back({s,d,k});
        };
        for(int s=0;s<tracks;++s)
        {
            auto& v=src[static_cast<std::size_t>(s)];
            v.l.resize(length);v.r.resize(length);v.gain.resize(length);v.mute.resize(length);
            for(int b=0;b<blocks;++b)for(int i=0;i<frames;++i)
            {
                const auto n=static_cast<std::size_t>(b)*stride+1+static_cast<std::size_t>(i);
                // Nonuniform stereo and ramp values; intentionally include
                // cancellation, zeros and negative gain.
                v.l[n]=float((s*31+b*17+i*13)%251-125)/127.f;
                v.r[n]=float((s*19+b*7+i*23)%239-119)/121.f;
                v.gain[n]=float((s*3+b+i)%33-16)/17.f;
                v.mute[n]=float((s+b+i)%17)/16.f;
            }
            add(s,0,0);add(s,1+s%7,2);
            add(s,8+s%8,1);add(s,8+(s+1)%8,2);
            // Multiple edges from one source to the same destination.
            add(s,0,1);
        }
        std::array<Stereo,destinations> serial,parallel;
        constexpr float leftGuard=-123.25f,rightGuard=456.5f;
        for(int d=0;d<destinations;++d)
        {
            auto& v=serial[static_cast<std::size_t>(d)];
            v.l.assign(length,leftGuard);v.r.assign(length,rightGuard);
            for(int b=0;b<blocks;++b)for(int i=0;i<frames;++i)
            {
                const auto n=static_cast<std::size_t>(b)*stride+1+static_cast<std::size_t>(i);
                v.l[n]=float((b+d+i)%13-6)/32.f;
                v.r[n]=float((b+d+i)%11-5)/64.f;
            }
            parallel[static_cast<std::size_t>(d)]=v;
        }
        const auto apply=[&](const Edge& e,int b,Stereo& out) noexcept {
            const auto n=static_cast<std::size_t>(b)*stride+1;
            const auto& v=src[static_cast<std::size_t>(e.source)];
            auto* l=out.l.data()+n;auto* r=out.r.data()+n;
            if(e.kind==0)Mix::addStereo(v.l.data()+n,v.r.data()+n,l,r,frames);
            else if(e.kind==1)Mix::addStereoWithGain(v.l.data()+n,v.r.data()+n,v.gain.data()+n,l,r,frames);
            else Mix::addStereoWithGainAndMute(v.l.data()+n,v.r.data()+n,v.gain.data()+n,v.mute.data()+n,l,r,frames);
        };
        for(int b=0;b<blocks;++b)for(const auto& e:edges)
            apply(e,b,serial[static_cast<std::size_t>(e.dest)]);
        {
            Join join;
            for(int w=0;w<workers;++w)join.threads[static_cast<std::size_t>(w)]=std::thread([&,w]{
                for(int b=0;b<blocks;++b)for(int d=w;d<destinations;d+=workers)
                    for(const auto i:incoming[static_cast<std::size_t>(d)])
                        apply(edges[i],b,parallel[static_cast<std::size_t>(d)]);
            });
        } // join before any comparison
        for(int d=0;d<destinations;++d)
        {
            const auto& a=serial[static_cast<std::size_t>(d)];
            const auto& b=parallel[static_cast<std::size_t>(d)];
            for(int block=0;block<blocks;++block)
            {
                const auto n=static_cast<std::size_t>(block)*stride;
                for(int i=1;i<=frames;++i)for(int ch=0;ch<2;++ch)
                {
                    const auto& x=(ch==0?a.l:a.r)[n+static_cast<std::size_t>(i)];
                    const auto& y=(ch==0?b.l:b.r)[n+static_cast<std::size_t>(i)];
                    ++stats.pcm;
                    if(!std::isfinite(x)||!std::isfinite(y)||std::memcmp(&x,&y,sizeof(float))!=0)++stats.failures;
                }
                for(const auto offset:{n,n+stride-1})for(int ch=0;ch<2;++ch)
                {
                    const float expected=ch==0?leftGuard:rightGuard;
                    ++stats.guards;
                    if((ch==0?a.l:a.r)[offset]!=expected||(ch==0?b.l:b.r)[offset]!=expected)++stats.failures;
                }
            }
        }
        ++stats.cells;stats.blocks+=blocks;
        stats.routeCalls+=2*static_cast<std::uint64_t>(blocks)*edges.size();
    }
    return stats;
}
} // namespace DAW::Research

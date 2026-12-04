#include "../../Source/AudioEngineCore/AudioStreamingSchedulerCore.h"
#include <array>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstdint>
using S=DAW::AudioStreamingSchedulerCore;
std::uint64_t checks=0,services=0;
void check(bool ok){++checks;if(!ok){std::fprintf(stderr,"SCHEDULER failure check=%llu\n",(unsigned long long)checks);std::abort();}}
int main()
{
    unsigned worstGap=0,worstProbes=0;
    for(unsigned count=1;count<=S::maxSources;++count)
    {
        S scheduler;
        std::array<unsigned,8> last{},served{};
        for(unsigned step=1;step<=8192;++step)
        {
            const auto r=scheduler.step(count,[](unsigned){return true;},0);
            check(r.serviced&&r.source<count&&r.idleUs==0&&r.probes==1);
            const auto gap=step-last[r.source];
            if(last[r.source])worstGap=std::max(worstGap,gap);
            check(gap<=2*count);
            last[r.source]=step;++served[r.source];++services;
        }
        for(unsigned k=0;k<count;++k)check(served[k]>=8192/(2*count)-1);
        for(unsigned step=0;step<4096;++step)
        {
            const unsigned available=(step*7+3)%count;
            auto r=scheduler.step(count,[&](unsigned k){return k==available;},(available+1)%count);
            check(r.serviced&&r.source==available&&r.idleUs==0);
            check(r.probes<=count+1);
            worstProbes=std::max(worstProbes,r.probes);++services;
        }
        for(unsigned repeat=0;repeat<256;++repeat)
        {
            for(unsigned i=0;i<12;++i)
            {
                const auto r=scheduler.step(count,[](unsigned){return false;});
                check(!r.serviced&&r.source==S::maxSources&&r.probes==count);
                check(r.idleUs==(25u<<std::min(i,4u)));
            }
            const auto r=scheduler.step(count,[](unsigned){return true;});
            check(r.serviced&&r.idleUs==0);++services;
        }
    }
    S s;
    for(unsigned count:{0u,9u,100u})
    {
        auto r=s.step(count,[](unsigned){std::abort();return false;});
        check(!r.serviced&&r.probes==0&&r.idleUs==400);
    }
    check(services==100352);
    std::printf("STREAM_SCHEDULER sources=8 services=%llu checks=%llu max_fair_gap=%u max_probes=%u failures=0\n",
        (unsigned long long)services,(unsigned long long)checks,worstGap,worstProbes);
}

#pragma once
#include <cstdint>

namespace DAW {
// Worker-owned scheduler. A service operation may block in its decoder;
// scheduling bounds are in completed service opportunities, not wall time.
// Urgent index is an optional worker-owned hint, never a shared raw callback
// variable. At most one priority service between round-robin services.
class AudioStreamingSchedulerCore final
{
public:
    static constexpr unsigned maxSources=8;
    static constexpr unsigned maxIdleUs=400;
    struct Result {bool serviced=false;unsigned source=maxSources;unsigned idleUs=0;unsigned probes=0;};

    template<class Service>
    Result step(unsigned sources,Service&& service,unsigned urgent=maxSources)
    {
        if(sources==0||sources>maxSources)return {false,maxSources,maxIdleUs,0};
        cursor_%=sources;
        unsigned probes=0;
        if(!boosted_&&urgent<sources)
        {
            ++probes;
            if(service(urgent))
            {
                boosted_=true;idle_=0;
                return {true,urgent,0,probes};
            }
        }
        for(unsigned i=0;i<sources;++i)
        {
            const auto index=(cursor_+i)%sources;
            ++probes;
            if(service(index))
            {
                cursor_=(index+1)%sources;
                boosted_=false;idle_=0;
                return {true,index,0,probes};
            }
        }
        // Reset after an empty fair scan, so a newly arrived urgent request
        // can be serviced immediately on the next worker iteration.
        boosted_=false;
        if(idle_<5)++idle_;
        return {false,maxSources,25u<<(idle_-1),probes};
    }

private:
    unsigned cursor_=0,idle_=0;
    bool boosted_=false;
};
}

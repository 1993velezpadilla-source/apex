#pragma once
#include "ClipPreparedScheduleProof.h"

namespace ArrangementEditor {

// Worker-side shadow planning only: counts proposed reservations, never
// allocates or reserves real DSP resources, never publishes audio state.
template<unsigned Capacity=64,unsigned Classes=8>
class ClipPreparedShadowAdmissionProof {
public:
    struct Report {
        unsigned admitted=0,expired=0,insufficient=0,deferred=0,resourceBlocked=0;
        std::uint64_t estimatedWork=0;
    };
    using Schedule=ClipPreparedScheduleProof<Capacity,Classes>;
    static Report inspect(Schedule& local, const ClipPreparedCostProof<Classes>& costs,
                          std::uint64_t now,std::uint64_t reserve,std::uint64_t budget,
                          unsigned freeSlots) noexcept {
        Report report;
        ClipPreparedScheduleJob job;
        for(unsigned attempt=0;attempt<Capacity;++attempt) {
            if(!local.size())break;
            if(report.admitted>=freeSlots){report.resourceBlocked=local.size();break;}
            const auto result=local.select(now,reserve,budget,costs,job);
            if(result==Schedule::Select::Empty)break;
            if(result==Schedule::Select::Deferred){report.deferred=local.size();break;}
            if(result==Schedule::Select::Expired){++report.expired;continue;}
            if(result==Schedule::Select::InsufficientSlack){++report.insufficient;continue;}
            // select() has established that cost fits both slack and budget.
            const auto cost=job.work.estimatedCost;
            ++report.admitted;report.estimatedWork+=cost;
            now+=cost;budget-=cost;
        }
        return report;
    }
};

} // namespace ArrangementEditor

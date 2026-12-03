#pragma once
#include "ClipPreparedWorkerProof.h"
#include <array>
#include <cstdint>
#include <algorithm>

namespace ArrangementEditor {

// QA-only, worker-owned scheduler. All times share one monotonic clock.
// Requests identify immutable snapshots; no ownership of graph or source.
struct ClipPreparedScheduleJob {
    ClipPreparedWorkRequest work{};
    unsigned track=0, costClass=0;
};

template<unsigned Classes=8>
class ClipPreparedCostProof {
    static_assert(Classes>0,"At least one cost class");
    std::array<std::uint64_t,Classes> estimates_{};
public:
    explicit ClipPreparedCostProof(std::uint64_t initial) noexcept {
        estimates_.fill(initial?initial:1);
    }
    std::uint64_t estimate(unsigned c) const noexcept {
        return c<Classes?estimates_[c]:0;
    }
    // Immediate increase, gradual decay. Integer math avoids overflow.
    // This is a heuristic, never a guaranteed worst-case bound.
    bool observe(unsigned c,std::uint64_t elapsed) noexcept {
        if(c>=Classes||elapsed==0)return false;
        auto& e=estimates_[c];
        if(elapsed>=e)e=elapsed;
        else e-=(e-elapsed)/8;
        return true;
    }
};

template<unsigned Capacity=64,unsigned Classes=8>
class ClipPreparedScheduleProof {
    static_assert(Capacity>0,"At least one job");
    static_assert(Classes>0,"At least one cost class");
    std::array<ClipPreparedScheduleJob,Capacity> jobs_{};
    unsigned size_=0;
public:
    enum class Submit { Inserted, Replaced, Stale, Full, Invalid };
    enum class Select { Ready, Empty, Deferred, Expired, InsufficientSlack };
    unsigned size() const noexcept {return size_;}
    // One outstanding request per track. Newer generation replaces old;
    // equal generation is not sufficient evidence of newer parameters.
    Submit submit(const ClipPreparedScheduleJob& job) noexcept {
        if(job.costClass>=Classes||job.work.slot>=2||job.work.estimatedCost==0)
            return Submit::Invalid;
        for(unsigned i=0;i<size_;++i)
            if(jobs_[i].track==job.track) {
                if(job.work.key.generation<=jobs_[i].work.key.generation)
                    return Submit::Stale;
                jobs_[i]=job;return Submit::Replaced;
            }
        if(size_==Capacity)return Submit::Full;
        jobs_[size_++]=job;return Submit::Inserted;
    }
    // Earliest deadline first, then lower track id for deterministic ties.
    // A deferred job remains queued; expired/infeasible jobs are removed.
    // Budget is the remaining worker allowance for this scheduling window.
    Select select(std::uint64_t now,std::uint64_t reserve,std::uint64_t budget,
                  const ClipPreparedCostProof<Classes>& costs,
                  ClipPreparedScheduleJob& out) noexcept {
        if(!size_)return Select::Empty;
        unsigned best=0;
        for(unsigned i=1;i<size_;++i)
            if(jobs_[i].work.deadline<jobs_[best].work.deadline||
               (jobs_[i].work.deadline==jobs_[best].work.deadline&&jobs_[i].track<jobs_[best].track))
                best=i;
        out=jobs_[best];
        auto& request=out.work;
        request.estimatedCost=std::max(request.estimatedCost,costs.estimate(out.costClass));
        Select result=Select::Ready;
        if(now>=request.deadline)result=Select::Expired;
        else {
            const auto slack=request.deadline-now;
            if(reserve>slack||request.estimatedCost>slack-reserve)
                result=Select::InsufficientSlack;
            else if(request.estimatedCost>budget)return Select::Deferred;
        }
        jobs_[best]=jobs_[--size_];
        return result;
    }
};

} // namespace ArrangementEditor

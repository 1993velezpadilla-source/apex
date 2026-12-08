#pragma once
#include <algorithm>
#include <cstdint>
#include <limits>

namespace DAW::SoundEngine
{
// Preflight only: no graph processing, buffer allocation or transport writes.
// All segments must fit the caller's work budget before dispatch starts.
// Loop end is exclusive. A cursor beyond the end is normalized before
// rendering; a cursor before the loop start can play up to the first end.
class PlaylistLoopSegmentPlan final
{
public:
    enum class Status { Invalid, Ready, BudgetExceeded };
    struct Segment { int64_t position=0; int offset=0,count=0; bool discontinuity=false; };
    static PlaylistLoopSegmentPlan make(int64_t position,int count,
        bool looping,int64_t start,int64_t end,int budget) noexcept
    {
        PlaylistLoopSegmentPlan plan;
        if(position<0 || count<=0 || budget<=0 ||
           (looping && (start<0 || end<=start)))return plan;
        plan.looping_=looping;
        plan.start_=start;plan.end_=end;
        plan.position_=position;plan.remaining_=count;
        int64_t segments=1;
        if(looping)
        {
            const auto length=end-start;
            if(position>=end)
            {
                plan.position_=start+(position-end)%length;
                plan.discontinuity_=true;
            }
            const auto first=end-plan.position_;
            if(count>first)
            {
                const auto rest=static_cast<int64_t>(count)-first;
                segments+=1+(rest-1)/length;
            }
            plan.nextPosition_=count<first?plan.position_+count:
                start+(static_cast<int64_t>(count)-first)%length;
        }
        else
        {
            if(position>std::numeric_limits<int64_t>::max()-count)return plan;
            plan.nextPosition_=position+count;
        }
        plan.segments_=static_cast<int>(segments);
        plan.status_=segments>budget?Status::BudgetExceeded:Status::Ready;
        return plan;
    }
    Status status() const noexcept{return status_;}
    int segmentCount() const noexcept{return segments_;}
    int64_t nextPosition() const noexcept{return nextPosition_;}
    bool next(Segment& out) noexcept
    {
        if(status_!=Status::Ready || remaining_<=0)return false;
        const int n=looping_?static_cast<int>(
            std::min<int64_t>(remaining_,end_-position_)):remaining_;
        out={position_,offset_,n,discontinuity_};
        position_+=n;offset_+=n;remaining_-=n;
        discontinuity_=looping_ && position_==end_;
        if(discontinuity_)position_=start_;
        return true;
    }
private:
    Status status_=Status::Invalid;
    bool looping_=false,discontinuity_=false;
    int64_t position_=0,start_=0,end_=0,nextPosition_=0;
    int remaining_=0,offset_=0,segments_=0;
};
}

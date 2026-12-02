#pragma once
#include "PlaylistSnapshotExchange.h"
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace DAW::SoundEngine
{
// Constant-sum handover: identical signals stay identical, unlike an
// equal-power fade which boosts correlated copies. First/last samples
// are exactly the old/new generation; arbitrary block partitions agree.
struct PlaylistTransitionCurve final
{
    static int framesForRate(double rate) noexcept
    {
        if(!std::isfinite(rate) || rate<=0.0)return 0;
        return static_cast<int>(std::llround(std::clamp(rate*0.005,2.0,4096.0)));
    }
    static float weight(int offset,int frames) noexcept
    {
        if(frames<=1 || offset>=frames-1)return 1.f;
        if(offset<=0)return 0.f;
        const float x=static_cast<float>(offset)/static_cast<float>(frames-1);
        return x*x*(3.f-2.f*x);
    }
    static float mix(float from,float to,float w) noexcept
    {
        if(w<=0.f || from==to)return from;
        if(w>=1.f)return to;
        return (1.f-w)*from+w*to;
    }
};

// Coordinator only; readers/workers must finish each returned block before
// the next beginBlock or reset. One active and one outgoing lease, both
// pinned until the following block boundary. New publications coalesce
// while a handover is active. No allocation or deletion in beginBlock.
template<class Snapshot,std::size_t SlotCount=3>
class PlaylistTransitionReader final
{
public:
    using Exchange=PlaylistSnapshotExchange<Snapshot,SlotCount>;
    struct Block
    {
        const Snapshot* from=nullptr;
        const Snapshot* to=nullptr;
        int offset=0,frames=0,count=0;
        bool transitioning()const noexcept{return from && to && offset<frames;}
        float weightAt(int i)const noexcept
        {
            if(!transitioning() || i<0 || i>=count)return 1.f;
            // Avoid integer overflow on unexpectedly large callback blocks.
            if(i>=frames-offset)return 1.f;
            return PlaylistTransitionCurve::weight(offset+i,frames);
        }
    };
    Block beginBlock(Exchange& exchange,int count,int transitionFrames) noexcept
    {
        if(count<=0 || transitionFrames<2 || transitionFrames>4096)return {};
        if(owner_!=&exchange){reset();owner_=&exchange;}
        if(outgoing_ && offset_>=frames_)outgoing_.reset();
        if(!outgoing_)
        {
            auto next=exchange.tryAcquire();
            if(next && next.get()!=active_.get())
            {
                if(active_)
                {
                    outgoing_=std::move(active_);
                    offset_=0;frames_=transitionFrames;
                }
                active_=std::move(next);
            }
        }
        if(!active_)return {};
        Block block{outgoing_.get(),active_.get(),offset_,frames_,count};
        if(outgoing_)offset_+=std::min(count,frames_-offset_);
        return block;
    }
    void reset() noexcept
    {
        outgoing_.reset();active_.reset();owner_=nullptr;offset_=frames_=0;
    }
private:
    Exchange* owner_=nullptr;
    typename Exchange::Lease active_,outgoing_;
    int offset_=0,frames_=0;
};
}

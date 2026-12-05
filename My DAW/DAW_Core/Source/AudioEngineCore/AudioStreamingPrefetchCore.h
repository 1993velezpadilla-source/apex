#pragma once
#include "AudioStreamingCacheCore.h"

namespace DAW {
// Single audio owner. Worker independently services cache(). No I/O,
// allocation, mutex or waiting in prefetch/render/seek. Use a fresh
// controller for each immutable source; join worker before destroying it.
class AudioStreamingPrefetchCore final
{
public:
    static constexpr int pageFrames=4096, pageCount=4, maxCallback=256;
    using Cache=AudioStreamingCacheCore;
    using Ticket=Cache::Ticket;
    using Position=std::int64_t;
    struct RenderResult {bool valid=false;int missing=0,failed=0,padded=0;};
    static constexpr std::size_t pagePcmFloats=pageCount*pageFrames*2u;
    static constexpr std::size_t pcmFloats=Cache::pcmFloats+pagePcmFloats;
    AudioStreamingPrefetchCore():owned_(new float[pagePcmFloats]{})
    {bindPages(owned_.get());}
    AudioStreamingPrefetchCore(float* pcm,std::size_t count)
        :cache_(checked(pcm,count),Cache::pcmFloats)
    {bindPages(pcm+Cache::pcmFloats);}
    Cache& cache() noexcept{return cache_;}

    // Old in-flight tickets remain owned until the worker finishes them.
    // Never wrap epoch: fail closed at the theoretical exhaustion boundary.
    bool seek() noexcept
    {
        if(epoch_==std::numeric_limits<std::uint64_t>::max()){exhausted_=true;return false;}
        ++epoch_;expected_=-1;
        // Resident PCM belongs to the immutable source, not the transport
        // epoch. Keep successful pages; failed pages must be retried.
        for(auto& p:pages_)
            if(p.epoch!=0&&!p.failed)p.epoch=epoch_;
            else p.epoch=0;
        return true;
    }
    bool prefetch(Position position) noexcept
    {
        if(exhausted_||position<0||position==maxPosition)return false;
        harvest();
        Position start=pageStart(position);
        for(int i=0;i<pageCount;++i)
        {
            const int count=pageLength(start);
            if(count<=0)break;
            if(!resident(start)&&!requested(start))
            {
                if(pendingCount_==pageCount)break;
                const auto ticket=cache_.submit({epoch_,start,count});
                if(!ticket)break;
                pending_[(head_+pendingCount_)%pageCount]={ticket,epoch_,start,count};
                ++pendingCount_;
            }
            if(maxPosition-start<=pageFrames)break;
            start+=pageFrames;
        }
        return true;
    }

    // Explicit cold-seek handshake: call prepareSeek once, poll seekReady
    // outside the audible transport decision, then render the landing block.
    // No waiting here. Not a promise of instant unannounced disk seeks.
    bool prepareSeek(Position position) noexcept
    {
        if(exhausted_||position<0||position==maxPosition)return false;
        return seek()&&prefetch(position);
    }
    bool seekReady(Position start,int count) noexcept
    {
        if(start<0||count<=0||count>maxCallback||maxPosition-start<count)return false;
        if(!prefetch(start))return false;
        const auto* first=resident(pageStart(start));
        const auto* last=resident(pageStart(start+count-1));
        return first&&last&&!first->failed&&!last->failed;
    }

    // Exact-window mode for multi-chunk interpolation. Only request pages
    // belonging to this window; speculative forward lookahead can alias
    // the first required page in the direct-mapped four-page cache.
    // One owner calls requestRange/readyRange then readPrepared chunks
    // without interleaving other controller calls.
    bool requestRange(Position start,int count) noexcept
    {
        if(exhausted_||start<0||count<=0||count>pageFrames||maxPosition-start<count)return false;
        // A ready range must not be invalidated by harvesting older
        // speculative requests between the readiness check and render.
        if(rangeResident(start,count))return true;
        harvest();
        if(rangeResident(start,count))return true;
        const auto last=pageStart(start+count-1);
        for(auto base=pageStart(start);;)
        {
            if(!resident(base)&&!requested(base))
            {
                if(pendingCount_==pageCount)break;
                const auto n=pageLength(base);
                const auto ticket=cache_.submit({epoch_,base,n});
                if(!ticket)break;
                pending_[(head_+pendingCount_)%pageCount]={ticket,epoch_,base,n};
                ++pendingCount_;
            }
            if(base==last)break;
            base+=pageFrames;
        }
        return true;
    }
    bool prepareRange(Position start,int count)noexcept
    {
        if(start<0||count<=0||count>pageFrames||maxPosition-start<count)return false;
        return seek()&&requestRange(start,count);
    }
    bool readyRange(Position start,int count)noexcept
    {
        if(!requestRange(start,count))return false;
        return rangeResident(start,count);
    }
    RenderResult readPrepared(Position start,int count,float* left,float* right,int capacity)noexcept
    {
        if(!left||!right||left==right||start<0||count<=0||count>maxCallback||
            count>capacity||maxPosition-start<count)return {};
        std::fill_n(left,count,0.f);std::fill_n(right,count,0.f);
        // No harvest, seek, or lookahead: required resident pages stay
        // immutable across all chunks of a single Hermite plan.
        return copyResident(start,count,left,right);
    }

    // A discontinuity invalidates old in-flight requests automatically,
    // preserving only verified immutable resident PCM. For an explicit seek
    // whose next position equals expected_, call seek() before priming.
    RenderResult render(Position start,int count,float* left,float* right,int capacity) noexcept
    {
        if(!left||!right||left==right||start<0||count<=0||count>maxCallback||
           count>capacity||maxPosition-start<count)return {};
        std::fill_n(left,count,0.f);std::fill_n(right,count,0.f);
        if(expected_>=0&&expected_!=start)seek();
        if(!prefetch(start))return {true,count,0,0};
        const auto result=copyResident(start,count,left,right);
        expected_=start+count;
        return result;
    }
private:
    bool rangeResident(Position start,int count)const noexcept
    {
        const auto* first=resident(pageStart(start));
        const auto* last=resident(pageStart(start+count-1));
        if(!first||!last||first->failed||last->failed)return false;
        const auto end=start+count;
        return first->decoded>=std::min<Position>(end-first->start,pageFrames)&&
            last->decoded>=end-last->start;
    }
    RenderResult copyResident(Position start,int count,float* left,float* right)const noexcept
    {
        RenderResult result{true,0,0,0};
        int done=0;
        while(done<count)
        {
            const Position pos=start+done,base=pageStart(pos);
            const int offset=int(pos-base);
            const int n=std::min(count-done,pageFrames-offset);
            const auto* page=resident(base);
            if(!page)result.missing+=n;
            else if(page->failed)result.failed+=n;
            else
            {
                const int available=std::max(0,std::min(n,page->decoded-offset));
                std::copy_n(page->left+offset,available,left+done);
                std::copy_n(page->right+offset,available,right+done);
                result.padded+=n-available;
            }
            done+=n;
        }
        return result;
    }
    static constexpr Position maxPosition=std::numeric_limits<Position>::max();
    struct Pending {Ticket ticket=0;std::uint64_t epoch=0;Position start=0;int count=0;};
    struct Page
    {
        std::uint64_t epoch=0;
        Position start=0;
        int decoded=0;
        bool failed=false;
        float* left=nullptr;float* right=nullptr;
    };
    static Position pageStart(Position p)noexcept{return p-p%pageFrames;}
    static int pageLength(Position p)noexcept
    {return int(std::min<Position>(maxPosition-p,pageFrames));}
    static unsigned index(Position start)noexcept
    {return unsigned((start/pageFrames)%pageCount);}
    const Page* resident(Position start)const noexcept
    {
        const auto& p=pages_[index(start)];
        return p.epoch==epoch_&&p.start==start?&p:nullptr;
    }
    bool requested(Position start)const noexcept
    {
        for(unsigned i=0;i<pendingCount_;++i)
        {
            const auto& p=pending_[(head_+i)%pageCount];
            if(p.epoch==epoch_&&p.start==start)return true;
        }
        return false;
    }
    void harvest()noexcept
    {
        for(int i=0;i<pageCount&&pendingCount_;++i)
        {
            const auto p=pending_[head_];
            auto& dest=pages_[index(p.start)];
            const auto result=cache_.consume(p.ticket,epoch_,dest.left,dest.right,pageFrames);
            using S=Cache::Status;
            if(result.status==S::pending||result.status==S::invalid)break;
            if(result.status!=S::stale)
            {
                dest.epoch=p.epoch;dest.start=p.start;
                dest.decoded=result.decodedFrames;dest.failed=result.status==S::failed;
            }
            head_=(head_+1)%pageCount;--pendingCount_;
        }
    }
    static float* checked(float* pcm,std::size_t count)
    {
        if(!pcm||count<pcmFloats)throw std::invalid_argument("stream prefetch PCM");
        return pcm;
    }
    void bindPages(float* pcm) noexcept
    {
        for(std::size_t i=0;i<pageCount;++i)
        {
            pages_[i].left=pcm+i*2u*pageFrames;
            pages_[i].right=pages_[i].left+pageFrames;
        }
    }
    Cache cache_;
    std::unique_ptr<float[]> owned_;
    std::array<Pending,pageCount> pending_{};
    std::array<Page,pageCount> pages_{};
    unsigned head_=0,pendingCount_=0;
    std::uint64_t epoch_=1;
    Position expected_=-1;
    bool exhausted_=false;
};
}

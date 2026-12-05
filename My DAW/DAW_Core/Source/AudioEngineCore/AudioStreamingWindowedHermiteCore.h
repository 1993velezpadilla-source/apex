#pragma once
#include "AudioStreamingWindowedSourceCore.h"
#include <cmath>

namespace DAW {
// Single render owner; no allocation, disk access or waiting.
// Mirrors native forward/reverse cubic Hermite arithmetic and clip bounds.
// Research only: supports finite positive read-rate ramps up to 4x and
// legacy int32 source indices. The caller retains transport state and applies
// gain/pan/fades only after successful all-or-nothing source publication.
class AudioStreamingWindowedHermiteCore final
{
public:
    using Source=AudioStreamingWindowedSourceCore;
    using Position=Source::Position;
    static constexpr int maxFrames=Source::maxFrames;
    static constexpr int maxWindow=maxFrames*4+3;
    static constexpr std::size_t scratchPcmBytes=2u*maxWindow*sizeof(float);
    enum class Status {invalid,unavailable,complete};
    struct Result {Status status=Status::invalid;double nextDelta=0;int recoveryChunks=0;int missing=0,failed=0,padded=0;};
    struct Plan
    {
        bool valid=false;
        Position start=0;
        int count=0,frames=0;
        double nextDelta=0;
        std::array<Position,maxFrames> centers{};
        std::array<float,maxFrames> fractions{};
    };
    static Plan plan(Position sourceLength,Position begin,Position end,
                     bool reversed,double delta,const double* rates,int frames) noexcept
    {
        Plan p;
        if(!rates||frames<=0||frames>maxFrames||begin<0||end<=begin||
            end>sourceLength||end>std::numeric_limits<int>::max()||
            !std::isfinite(delta)||delta<0.0)return p;
        Position first=end,last=begin-1;
        for(int s=0;s<frames;++s)
        {
            if(!std::isfinite(rates[s])||rates[s]<=0.0||rates[s]>4.0)return {};
            const double pos=reversed?double(end-1)-delta:double(begin)+delta;
            if(!std::isfinite(pos)||pos<double(begin)||pos>=double(end))return {};
            const Position i=static_cast<Position>(std::floor(pos));
            p.centers[s]=i;p.fractions[s]=float(pos-double(i));
            first=std::min(first,std::max(begin,i-1));
            last=std::max(last,std::min(end-1,i+2));
            delta+=rates[s];
        }
        if(!std::isfinite(delta)||last<first||last-first+1>maxWindow)return {};
        p.valid=true;p.start=first;p.count=int(last-first+1);
        p.frames=frames;p.nextDelta=delta;
        return p;
    }
    // Readiness belongs to the owner; do not wait or prime in audible render.
    static bool prepare(Source& source,const Plan& p)noexcept
    {return p.valid&&source.prepareRange(p.start,p.count);}
    static bool ready(Source& source,const Plan& p)noexcept
    {
        if(!p.valid||p.count<=0||p.count>maxWindow)return false;
        return source.readyRange(p.start,p.count);
    }
    Result render(Source& source,Position sourceLength,Position begin,Position end,
                  bool reversed,double delta,const double* rates,int frames,
                  float* l,float* r,int capacity)noexcept
    {
        const auto p=plan(sourceLength,begin,end,reversed,delta,rates,frames);
        if(!p.valid||!l||!r||l==r||capacity<frames)return {Status::invalid,delta,0};
        // Harvest once, then freeze the resident page view across all chunks.
        (void)source.requestRange(p.start,p.count);
        int recovery=0,missing=0,failed=0,padded=0;
        for(int i=0;i<p.count;i+=maxFrames)
        {
            const int n=std::min(maxFrames,p.count-i);
            const auto d=source.read(p.start+i,n,windowL_.data()+i,windowR_.data()+i,n,true);
            missing+=d.missing;failed+=d.failed;padded+=d.padded;
            if((d.route!=Source::Route::stream&&d.route!=Source::Route::recovery)||d.frames!=n)
                return {Status::unavailable,delta,recovery,missing,failed,padded};
            recovery+=d.route==Source::Route::recovery;
        }
        // All raw samples acquired before publishing any output.
        for(int ch=0;ch<2;++ch)
        {
            const auto& window=ch?windowR_:windowL_;
            auto* out=ch?r:l;
            const auto safe=[&](Position i)noexcept
            {return i>=begin&&i<end?window[std::size_t(i-p.start)]:0.f;};
            for(int s=0;s<frames;++s)
            {
                const auto i=p.centers[s];const float frac=p.fractions[s];
                const float y0=safe(i-1),y1=safe(i),y2=safe(i+1),y3=safe(i+2);
                const float c0=y1;
                const float c1=0.5f*(y2-y0);
                const float c2=y0-2.5f*y1+2.0f*y2-0.5f*y3;
                const float c3=0.5f*(y3-y0)+1.5f*(y1-y2);
                out[s]=((c3*frac+c2)*frac+c1)*frac+c0;
            }
        }
        return {Status::complete,p.nextDelta,recovery,missing,failed,padded};
    }
private:
    std::array<float,maxWindow> windowL_{},windowR_{};
};
}

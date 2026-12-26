#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace ArrangementEditor::AutomationPanel
{
    constexpr int header = 42, ruler = 32, grip = 16;
    constexpr float ghostOpacity(bool selected) { return selected ? .25f : .08f; }

    struct Frame
    {
        int x = 0, y = 0, width = 0, height = 0;
    };

    // Coordinates relative to the safe editing area, independent of song scroll.
    inline Frame fit(Frame request, int width, int height, int count, bool full, bool mini)
    {
        width = std::max(1,width);
        height = std::max(1,height);
        if (request.width <= 0)
        {
            request.width = std::min(width,1160);
            request.height = header+ruler+grip+std::clamp(count,2,4)*108;
            request.height = std::min(request.height, std::max(210,height*3/4));
            request.x = (width-request.width)/2;
            request.y = height-request.height;
        }
        if (full) request = {0,0,width,height};
        request.width = std::clamp(request.width,std::min(336,width),width);
        request.height = mini ? std::min(height,header)
                              : std::clamp(request.height,std::min(176,height),height);
        request.x = std::clamp(request.x,0,width-request.width);
        request.y = std::clamp(request.y,0,height-request.height);
        return request;
    }

    // The renderer width already includes stretch. Trim in source samples
    // first and reverse inside that interval. No gain, fades or DSP applied.
    struct Window
    {
        double first = 0, end = 0;
        bool reversed = false;
        bool operator==(const Window& w) const
        { return first==w.first && end==w.end && reversed==w.reversed; }
    };
    inline Window sourceWindow(double offsetSeconds, double lengthSeconds, double rate,
                               int64_t trimStart, int64_t trimEnd, double total,
                               double samplesPerPeak, int count, bool reverse)
    {
        if (!(samplesPerPeak>0 && rate>0 && count>0 && total>0 && lengthSeconds>0)
            || !std::isfinite(offsetSeconds*rate) || !std::isfinite(lengthSeconds*rate)
            || !std::isfinite(samplesPerPeak) || !std::isfinite(total)) return {};
        auto first=std::max({0.,offsetSeconds*rate,double(trimStart)});
        auto end=trimEnd>0 ? std::min(total,double(trimEnd)) : total;
        const auto used=std::min(end-first,lengthSeconds*rate);
        if (used<=0.) return {};
        if (reverse) first=end-used;
        else end=first+used;
        return {std::min(double(count),first/samplesPerPeak),
                std::min(double(count),end/samplesPerPeak),reverse};
    }

    template<class Column>
    void project(Window w, const float* lows, const float* highs, int count,
                 int clipX, int clipWidth, int viewWidth, Column column)
    {
        if (!(w.end>w.first && w.first>=0 && w.end<=count) || clipWidth<1 || viewWidth<1) return;
        const auto step=(w.end-w.first)/clipWidth;
        const auto right=std::min<int64_t>(viewWidth,int64_t(clipX)+clipWidth);
        for (int x=std::max(0,clipX); x<right; ++x)
        {
            const int p=w.reversed ? clipWidth-1-(x-clipX) : x-clipX;
            const int start=std::min(count-1,int(w.first+p*step));
            const int stop=std::min(count,std::max(start+1,int(std::ceil(w.first+(p+1.)*step))));
            float low=0,high=0;
            for (int i=start;i<stop;++i)
            {
                low=std::min(low,lows[i]);
                high=std::max(high,highs[i]);
            }
            column(x,std::max(-1.f,low),std::min(1.f,high));
        }
    }
}

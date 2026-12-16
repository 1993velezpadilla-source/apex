#pragma once
#include <cmath>
#include <algorithm>

namespace DAW
{
// JUCE-free, deterministic hit test used by mouse, touch, stylus and tests.
// Wedges start at 12 o'clock and proceed clockwise.
struct ApexRadialGeometry
{
    // Wall-clock animation, independent of missed frames or timer jitter.
    static constexpr double easeOut(double t) noexcept
    {
        t = t<0.0 ? 0.0 : t>1.0 ? 1.0 : t;
        const double remaining=1.0-t;
        return 1.0-remaining*remaining*remaining;
    }
    static constexpr double opacityAt(double start,double end,double progress) noexcept
    {
        return start+(end-start)*easeOut(progress);
    }
    static constexpr int pageCount(int actions,int pageSize=7) noexcept
    {
        return actions<=0 || pageSize<=0 ? 1 : 1+(actions-1)/pageSize;
    }
    // Paginated menus keep their directions on the last page, even if
    // only one action remains. Slot seven is reserved for More.
    static constexpr int slotCount(int actions,int pageSize=7) noexcept
    {
        return actions>pageSize ? pageSize+1 : actions>0 ? actions : 1;
    }
    static constexpr int actionAtSlot(int slot,int actions,int page,int pageSize=7) noexcept
    {
        if (slot<0 || actions<=0 || page<0 || pageSize<=0
            || page>=pageCount(actions,pageSize) || slot>=slotCount(actions,pageSize)) return -1;
        if (slot==pageSize) return page+1<pageCount(actions,pageSize) ? -2 : -1;
        const int index=page*pageSize+slot;
        return index<actions ? index : -1;
    }
    // Visible seams and the gap between centre and wedges are neutral.
    // Do not execute a command from an ambiguous border pixel.
    static int safeSectorAt(double x,double y,double cx,double cy,
                            double inner,double outer,int sectors) noexcept
    {
        const int index=sectorAt(x,y,cx,cy,inner+2.0,outer,sectors);
        if (index<0 || sectors==1) return index;
        constexpr double pi=3.1415926535897932384626433832795;
        double angle=std::atan2(y-cy,x-cx)+pi/2.0;
        if (angle<0.0) angle+=2.0*pi;
        const double step=2.0*pi/sectors;
        const double within=angle-index*step;
        return within<0.012 || within>step-0.012 ? -1 : index;
    }
    static int sectorAt(double x, double y, double cx, double cy,
                        double innerRadius, double outerRadius, int sectors) noexcept
    {
        if (sectors <= 0 || innerRadius < 0 || outerRadius <= innerRadius)
            return -1;
        const double dx = x - cx, dy = y - cy;
        const double dist2 = dx * dx + dy * dy;
        if (dist2 < innerRadius * innerRadius || dist2 > outerRadius * outerRadius)
            return -1;
        constexpr double pi = 3.1415926535897932384626433832795;
        double angle = std::atan2(dy, dx) + pi / 2.0;
        while (angle < 0.0) angle += 2.0 * pi;
        while (angle >= 2.0 * pi) angle -= 2.0 * pi;
        const int result = static_cast<int>(angle * sectors / (2.0 * pi));
        return result < sectors ? result : sectors - 1;
    }
    struct LabelBox { int x, y, width, height; };

    // Largest horizontal text box along the sector bisector. Coordinates
    // are relative to the wheel centre; leave space for the ring and seams.
    static LabelBox labelBox(int slot, int slots, double outer, bool icons) noexcept
    {
        constexpr double pi = 3.14159265358979323846;
        const auto angle = -pi / 2.0 + (slot + 0.5) * 2.0 * pi / slots;
        const auto inner = outer * 0.34;
        const int height = std::clamp(int(outer * 0.22), 12, 30);
        LabelBox best{};
        for (int percent = 62; percent <= 81; percent += 2)
        {
            const auto radius = outer * percent / 100.0;
            const int x = int(std::round(radius * std::cos(angle)));
            const int y = int(std::round(radius * std::sin(angle))) + (icons ? 6 : 0);
            const int top = y - height / 2, bottom = top + height;
            int lo = 0, hi = int(outer * 0.55);
            while (lo < hi)
            {
                const int half = (lo + hi + 1) / 2;
                const int left = x - half, right = x + half;
                auto inside = [&](int px, int py) {
                    return safeSectorAt(px, py, 0, 0, inner + 2, outer - 3, slots) == slot;
                };
                const bool fits = inside(left, top) && inside(left, bottom)
                    && inside(right, top) && inside(right, bottom)
                    && inside(std::clamp(0, left, right), std::clamp(0, top, bottom));
                if (fits) lo = half;
                else hi = half - 1;
            }
            if (lo * 2 > best.width) best = { x - lo, top, lo * 2, height };
        }
        return best;
    }

    static bool isCentre(double x, double y, double cx, double cy,
                         double innerRadius) noexcept
    {
        const double dx = x - cx, dy = y - cy;
        return dx * dx + dy * dy <= innerRadius * innerRadius;
    }
};
// Pointer ownership is independent of painting and menu actions. No
// secondary contact may commit a gesture until all known contacts lift.
struct ApexRadialGesture final
{
    static constexpr int neutral=-1, centre=-2, outside=-3;
    static constexpr int capacity=32;
    int sources[capacity]{};
    int count=0;
    int origin=neutral;
    bool blocked=false, overflow=false;

    constexpr bool active() const noexcept { return count>0 || overflow; }
    constexpr void cancel() noexcept { if(active()) blocked=true; }
    constexpr void begin(int source,int region) noexcept
    {
        for(int i=0;i<count;++i)
            if(sources[i]==source) {blocked=true;return;}
        if(count==capacity) {overflow=true;blocked=true;return;}
        sources[count++]=source;
        if(count==1 && !blocked && !overflow) origin=region;
        else blocked=true;
    }
    constexpr bool owns(int source) const noexcept
    {
        return count==1 && !blocked && !overflow && sources[0]==source;
    }
    constexpr int release(int source,int region) noexcept
    {
        const bool valid=owns(source);
        int i=0;
        for(;i<count;++i) if(sources[i]==source) break;
        if(i==count) {cancel();return neutral;}
        sources[i]=sources[--count];
        int result=neutral;
        if(valid)
        {
            // A deliberate centre press may mark a wedge; dragging a wedge
            // to the centre is cancellation, not a Back/Close command.
            if(origin==centre && (region==centre || region>=0)) result=region;
            else if(origin>=0 && region>=0) result=region;
            else if(origin==outside && region==outside) result=outside;
        }
        if(count==0 && !overflow) {blocked=false;origin=neutral;}
        return result;
    }
};
} // namespace DAW

#pragma once
#include <cmath>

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
    static bool isCentre(double x, double y, double cx, double cy,
                         double innerRadius) noexcept
    {
        const double dx = x - cx, dy = y - cy;
        return dx * dx + dy * dy <= innerRadius * innerRadius;
    }
};
} // namespace DAW

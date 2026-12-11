#pragma once
#include <algorithm>
#include <cmath>

namespace DAW::fxpanel
{
struct Bounds { int x, y, width, height; };

// Reserve the vertical rail even before it appears, so content never gains
// a horizontal scroll range when the scrollbar reduces the visible width.
inline int listWidth(int viewportWidth, int scrollbarWidth)
{
    return std::max(0, viewportWidth - scrollbarWidth);
}

inline int edgeScrollStep(int y, int viewportHeight)
{
    if (viewportHeight <= 0) return 0;
    const int band = std::max(1, std::min(24, viewportHeight / 3));
    if (y < band)
        return -std::clamp((band - y + 2) / 3, 1, 8);
    if (y >= viewportHeight - band)
        return std::clamp((y - (viewportHeight - band) + 3) / 3, 1, 8);
    return 0;
}

inline int insertionIndex(int y, int viewportTop, int scrollY, int count,
                          int rowHeight = 36, int padding = 4)
{
    const int contentY = y - viewportTop + scrollY - padding;
    return std::clamp((contentY + rowHeight / 2) / rowHeight, 0, std::max(0, count));
}

inline int moveDestination(int source, int insertion, int count)
{
    return std::clamp(insertion > source ? insertion - 1 : insertion,
                      0, std::max(0, count - 1));
}

inline Bounds fit(Bounds panel, Bounds area)
{
    panel.width = std::max(0, std::min(panel.width, area.width));
    panel.height = std::max(0, std::min(panel.height, area.height));
    panel.x = std::clamp(panel.x, area.x, area.x + area.width - panel.width);
    panel.y = std::clamp(panel.y, area.y, area.y + area.height - panel.height);
    return panel;
}

enum class Target { Body, Handle, Mix, Bypass, Remove };
enum class Motion { Pending, Scroll, Reorder, Mix };

// A touch swipe commits to scrolling. Reordering requires a deliberate hold
// on the slot-number grip; an ordinary swipe can never turn into reordering.
class TouchGesture
{
public:
    void begin(Target target) { target_ = target; motion_ = Motion::Pending; }
    Motion update(float dx, float dy, int elapsedMs)
    {
        if (motion_ != Motion::Pending)
            return motion_;
        if (dx * dx + dy * dy < 64.0f)
            return motion_;
        if (target_ == Target::Handle && elapsedMs >= 400)
            motion_ = Motion::Reorder;
        else if (target_ == Target::Mix && std::abs(dx) > std::abs(dy))
            motion_ = Motion::Mix;
        else
            motion_ = Motion::Scroll;
        return motion_;
    }
    bool canTap() const { return motion_ == Motion::Pending; }
    Target target() const { return target_; }
private:
    Target target_ = Target::Body;
    Motion motion_ = Motion::Pending;
};
}

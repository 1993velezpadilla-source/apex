#pragma once
#include <algorithm>
#include <cmath>

namespace DAW::fxpanel
{
struct Bounds { int x, y, width, height; };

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

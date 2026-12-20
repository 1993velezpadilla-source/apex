#pragma once
#include <algorithm>
#include <cmath>

namespace DAW
{
// One gesture per control. Distances are logical screen coordinates, so
// scaling a plug-in editor does not multiply the finger's resting jitter.
class TouchParameterMotion
{
public:
    enum class Axis { horizontal, vertical, either };

    void start(float x, float y, Axis axis) noexcept
    {
        startX_ = x;
        startY_ = y;
        axis_ = axis;
        previous_ = 0.f;
        active_ = false;
    }

    bool active() const noexcept { return active_; }

    float move(float x, float y) noexcept
    {
        const float dx = x - startX_;
        const float dy = startY_ - y;
        if (!std::isfinite(dx) || !std::isfinite(dy)) return 0.f;
        if (!active_)
        {
            const auto chosen = axis_ != Axis::either ? axis_
                : (std::abs(dx) > std::abs(dy) ? Axis::horizontal : Axis::vertical);
            const auto along = chosen == Axis::horizontal ? dx : dy;
            if (std::abs(along) <= slop) return 0.f;
            axis_ = chosen;
            previous_ = std::copysign(slop, along);
            active_ = true;
        }
        const float along = axis_ == Axis::horizontal ? dx : dy;
        const float across = axis_ == Axis::horizontal ? dy : dx;
        const float delta = along - previous_;
        previous_ = along;
        // Sliding away from the chosen axis gradually engages fine adjustment.
        // Integrate new motion only. Switching precision never jumps the value.
        const float fine = std::clamp((std::abs(across) - 30.f) / 48.f, 0.f, 1.f);
        return delta * (1.f - .8f * fine);
    }

private:
    static constexpr float slop = 5.f;
    float startX_ = 0, startY_ = 0, previous_ = 0;
    Axis axis_ = Axis::either;
    bool active_ = false;
};
}

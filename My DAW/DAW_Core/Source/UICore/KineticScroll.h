#pragma once
#include <algorithm>
#include <cmath>

namespace DAW
{
// Message-thread, one-axis fling. Feed applied viewport offsets in logical
// pixels and monotonic milliseconds from a single clock. The caller owns
// hit-testing, touch ownership, repaint scheduling and rounding to pixels.
class KineticScroll
{
public:
    void stop() noexcept { *this = {}; }
    bool active() const noexcept { return coasting_; }

    void begin(double offset, double nowMs) noexcept
    {
        stop();
        if (!std::isfinite(offset) || !std::isfinite(nowMs)) return;
        tracking_ = true;
        offset_ = start_ = offset;
        lastMs_ = movedMs_ = nowMs;
    }

    void sample(double offset, double nowMs) noexcept
    {
        if (!tracking_) return;
        if (!std::isfinite(offset) || !std::isfinite(nowMs) || nowMs < lastMs_)
            return stop();

        // Never convert a stalled frame, an old drag or a resume into a fling.
        const double dt = nowMs - lastMs_;
        if (dt > 120.0) return begin(offset, nowMs);
        const double delta = offset - offset_;
        // Lifting a finger often shifts the centroid back by one pixel.
        // Keep the displayed offset, but don't turn a fast flick backwards
        // on that last sample. Multiple reverse steps must still take over.
        if (delta * velocity_ < 0.0)
        {
            reverse_ += std::abs(delta);
            if (reverse_ < 3.0 && nowMs - movedMs_ < 32.0)
            {
                offset_ = offset;
                lastMs_ = nowMs;
                return;
            }
        }
        if (delta != 0.0)
        {
            movedMs_ = nowMs;
            reverse_ = 0.0;
        }
        const double speed = std::clamp(delta / std::max(4.0, dt), -4.0, 4.0);
        // Blend recent samples. On reversal, follow the new direction.
        if (velocity_ * speed < 0.0 || velocity_ == 0.0)
            velocity_ = speed;
        else
            velocity_ += (speed - velocity_) * -std::expm1(-dt / 35.0);
        offset_ = offset;
        lastMs_ = nowMs;
    }

    void release(double nowMs) noexcept
    {
        if (!tracking_) return;
        if (!std::isfinite(nowMs) || nowMs < lastMs_ || nowMs - movedMs_ > 80.0
            || std::abs(offset_ - start_) < 9.0 || std::abs(velocity_) < .10)
            return stop();
        tracking_ = false;
        coasting_ = true;
        lastMs_ = nowMs;
    }

    double advance(double current, double low, double high, double nowMs) noexcept
    {
        if (!coasting_) return current;
        const double dt = nowMs - lastMs_;
        // The host may have navigated or zoomed in the meantime. Yield to
        // it, allowing for rounding when the host stores integer positions.
        if (!std::isfinite(current) || !std::isfinite(dt) || dt < 0.0 || dt > 180.0
            || std::abs(current - offset_) > .501 || !(high > low))
        {
            stop();
            return high >= low ? std::clamp(current, low, high) : current;
        }
        // Exact integral of exponentially decaying speed. Keep subpixels
        // across ticks, including the last partial frame before resting.
        constexpr double decayMs = 240.0, restSpeed = .012;
        const double remaining = decayMs * std::log(std::abs(velocity_) / restSpeed);
        const double fraction = -std::expm1(-std::min(dt, remaining) / decayMs);
        const double next = std::clamp(offset_ + velocity_ * decayMs * fraction, low, high);
        if (dt >= remaining || next <= low || next >= high)
            stop();
        else
        {
            offset_ = next;
            velocity_ *= 1.0 - fraction;
            lastMs_ = nowMs;
        }
        return next;
    }

private:
    double start_ = 0.0, offset_ = 0.0, velocity_ = 0.0;
    double lastMs_ = 0.0, movedMs_ = 0.0, reverse_ = 0.0;
    bool tracking_ = false, coasting_ = false;
};
}

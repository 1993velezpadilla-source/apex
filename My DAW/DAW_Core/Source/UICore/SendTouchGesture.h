#pragma once

namespace DAW {
// A single owner for mouse, stylus or touch. A knob reserves the drag on
// press, but only vertical intent opens a level/undo gesture. Moving away
// and returning to the origin can never turn a drag back into a tap.
class SendTouchGesture
{
public:
    enum class Release { Ignore, Level, Tap, None };

    bool begin(int finger, int x, int y, bool existingKnob, bool touch = true) noexcept
    {
        if (active())
        {
            cancelled_ = true;
            return false;
        }
        finger_ = finger;
        startX_ = x;
        startY_ = y;
        touch_ = touch;
        level_ = existingKnob;
        threshold_ = touch ? (level_ ? 5 : 7) : 3;
        moved_ = cancelled_ = adjusting_ = false;
        return true;
    }

    bool move(int finger, int x, int y) noexcept
    {
        if (finger != finger_ || !active() || cancelled_) return false;
        markMoved(x, y);
        return true;
    }

    Release release(int finger, int x, int y) noexcept
    {
        if (finger != finger_ || !active()) return Release::Ignore;
        markMoved(x, y);
        finger_ = -1;
        if (level_) return Release::Level;
        return cancelled_ || moved_ ? Release::None : Release::Tap;
    }

    bool mayActivate(Release releaseType, bool platformDrag) const noexcept
    {
        return (releaseType == Release::Level || releaseType == Release::Tap)
            && !moved_ && !cancelled_ && !platformDrag;
    }

    bool active() const noexcept { return finger_ >= 0; }
    bool owns(int finger, bool touch) const noexcept
    {
        return active() && finger_ == finger && touch_ == touch;
    }
    bool level() const noexcept { return level_; }
    bool moved() const noexcept { return moved_; }
    bool cancelled() const noexcept { return cancelled_; }
    bool adjusting() const noexcept { return adjusting_ && !cancelled_; }
    int deltaY(int y) const noexcept { return y - startY_; }

private:
    void markMoved(int x, int y) noexcept
    {
        if (moved_) return;
        const auto dx = double(x) - startX_, dy = double(y) - startY_;
        if (dx * dx + dy * dy < threshold_ * threshold_) return;
        moved_ = true;
        adjusting_ = level_ && dy * dy >= dx * dx;
    }

    int finger_ = -1, startX_ = 0, startY_ = 0, threshold_ = 0;
    bool touch_ = false, level_ = false, moved_ = false, adjusting_ = false, cancelled_ = false;
};
}

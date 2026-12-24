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

// The eye is a fixed-size grab target, independent of the number of
// plug-ins. Use the same inset and travel both ways, including the ends.
struct EyeRail
{
    EyeRail(int viewHeight, int contentHeight) noexcept
        : height(std::max(0, viewHeight)), inset(std::min(height/3, 16)),
          travel(height - inset * 2), limit(std::max(0, contentHeight - height)) {}

    bool scrollable() const noexcept { return limit > 0 && travel > 0; }

    float thumb(int scroll) const noexcept
    {
        if (!scrollable()) return float(height) * 0.5f;
        return float(inset) + float(std::clamp(scroll, 0, limit)) * float(travel) / float(limit);
    }

    int scrollFor(float y) const noexcept
    {
        if (!scrollable()) return 0;
        const auto fraction = std::clamp((y - float(inset)) / float(travel), 0.f, 1.f);
        return int(std::lround(fraction * float(limit)));
    }

    int height, inset, travel, limit;
};

// A single capture for a rack. JUCE may report a pen/mouse and a touch
// with the same source index. A release from another input cannot finish it.
class Contact
{
public:
    bool begin(int source, bool touch) noexcept
    {
        if (active() || source < 0) return false;
        source_ = source;
        touch_ = touch;
        return true;
    }
    bool active() const noexcept { return source_ >= 0; }
    bool owns(int source, bool touch) const noexcept
    {
        return active() && source_ == source && touch_ == touch;
    }
    bool release(int source, bool touch) noexcept
    {
        if (!owns(source, touch)) return false;
        clear();
        return true;
    }
    void clear() noexcept { source_ = -1; }
private:
    int source_ = -1;
    bool touch_ = false;
};

enum class Target { Body, Handle, Mix, Bypass, Menu, None };

// One layout for the painter, mouse and touch. Only the name opens the
// editor. The gap and the curved right edge are deliberately inert.
struct RowLayout
{
    explicit RowLayout(int w) : width(std::max(0,w))
    {
        const int pad = 8;
        const int size = std::clamp((width-72)/3,0,44);
        bypassStart = std::min(width >= 232 ? 28 : 18, width);
        bypassEnd = bypassStart + size;
        menuEnd = std::max(bypassEnd,width-pad);
        menuStart = menuEnd-size;
        mixEnd = menuStart-4;
        // Share the dry/wet hit zone with its readout. Stack the
        // percentage below the knob when there is little room for text.
        mixStart = mixEnd-size-(sideBySide() ? 18 : 0);
    }
    bool sideBySide() const noexcept { return width >= 232; }
    Target hit(int x) const noexcept
    {
        if (x<0 || x>=width) return Target::None;
        if (x<bypassStart) return Target::Handle;
        if (x<bypassEnd) return Target::Bypass;
        if (x<mixStart) return Target::Body;
        if (x<mixEnd) return Target::Mix;
        if (x>=menuStart && x<menuEnd) return Target::Menu;
        return Target::None;
    }
    int width, bypassStart, bypassEnd, mixStart, mixEnd, menuStart, menuEnd;
};
enum class Motion { Pending, Scroll, Reorder, Mix };

inline float wetAfterDrag(float start, float deltaY) noexcept
{
    return std::clamp(start - deltaY / 180.f, 0.f, 1.f);
}

// A touch swipe commits to scrolling. Reordering requires a deliberate hold
// on the slot-number grip; an ordinary swipe can never turn into reordering.
class TouchGesture
{
public:
    void begin(Target target, bool braking = false)
    {
        // A finger catching a moving row may launch a fresh swipe, but
        // the wet dial and the held reorder grip must both stay untouched.
        target_ = braking ? Target::None : target;
        motion_ = Motion::Pending;
    }
    Motion update(float dx, float dy, int elapsedMs)
    {
        if (motion_ != Motion::Pending)
            return motion_;
        // The control under the initial contact owns the whole gesture.
        // A sideways drag across the dial cannot start list inertia or edit wet.
        if (target_ == Target::Mix)
        {
            if (std::abs(dy) >= 5.f && std::abs(dy) >= std::abs(dx))
                motion_ = Motion::Mix;
            return motion_;
        }
        if (dx * dx + dy * dy < 64.0f)
            return motion_;
        if (target_ == Target::Handle && elapsedMs >= 400)
            motion_ = Motion::Reorder;
        else
            motion_ = Motion::Scroll;
        return motion_;
    }
    bool canTap() const { return motion_ == Motion::Pending; }
    bool canTap(Target release, int distance) const noexcept
    {
        return canTap() && target_ != Target::None && release == target_ && distance < 8;
    }
    Target target() const { return target_; }
private:
    Target target_ = Target::Body;
    Motion motion_ = Motion::Pending;
};
}

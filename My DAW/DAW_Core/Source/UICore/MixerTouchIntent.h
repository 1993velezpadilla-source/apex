#pragma once
#include <cmath>
#include <algorithm>

namespace DAW::mobile
{
// One decision per contact, in screen coordinates. A moving/zooming strip
// must not reclassify a swipe as an edit when the finger changes direction.
struct MixerTouchIntent
{
    enum class Mode { pending, scroll, pan, cancelled };
    static constexpr int slop = 7;
    static constexpr int holdMs = 150;
    Mode mode = Mode::pending;
    int origin = 0;

    void cancel() noexcept { mode = Mode::cancelled; }
    void brake() noexcept { mode = Mode::scroll; }

    Mode move(int dx, int dy, int elapsedMs, bool panControl, bool portrait) noexcept
    {
        if (mode != Mode::pending) return mode;
        const double x = std::abs(static_cast<double>(dx)), y = std::abs(static_cast<double>(dy));
        if (x < slop && y < slop) return mode;
        // Across portrait rows, a horizontal drag is unambiguous. In the
        // horizontal strip bank reserve fast horizontal motion for scrolling.
        if (panControl && x >= slop && 2*x >= 3*y && (portrait || elapsedMs >= holdMs))
        {
            origin = dx < 0 ? -slop : slop;
            mode = Mode::pan;
        }
        else mode = Mode::scroll;
        return mode;
    }

    int panDelta(int dx) const noexcept { return mode == Mode::pan ? dx - origin : 0; }
    bool cleanTap(int dx, int dy) const noexcept
    {
        return mode == Mode::pending && dx > -slop && dx < slop && dy > -slop && dy < slop;
    }
};

// Width pinch on a horizontal strip bank. Rebase at the limits so an
// outward overshoot never creates dead travel when the fingers reverse.
struct MixerBankPinch
{
    static constexpr float minimum = 80.f / 96.f;
    static constexpr float maximum = 1.8f;
    float initial = 0.f, base = 1.f;
    bool started = false;

    void begin(float span, float displayed) noexcept
    {
        initial = span;
        base = displayed;
        started = false;
    }

    float move(float span, float displayed) noexcept
    {
        if (!std::isfinite(span) || span < 12.f || initial < 12.f)
        {
            begin(std::isfinite(span) ? span : 0.f, displayed);
            return displayed;
        }
        if (!started && std::abs(span - initial) < 4.f) return displayed;
        started = true;
        const auto raw = base * span / initial;
        const auto next = std::clamp(raw, minimum, maximum);
        if (next != raw)
        {
            initial = span;
            base = next;
        }
        if (std::abs(next - displayed) < .008f && next != minimum && next != maximum) return displayed;
        return next;
    }
};
}

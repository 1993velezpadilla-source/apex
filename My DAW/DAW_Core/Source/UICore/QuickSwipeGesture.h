#pragma once
#include "TouchIntent.h"
#include <cstdint>
#include <limits>

namespace DAW
{
// Only approve an intentional horizontal phrase drawn by the original pointer.
// The global press counter also catches a palm that lands outside the panel
// and lifts before the next drag callback.
class QuickSwipeGesture final
{
public:
    struct Context
    {
        int source, kind, presses;
        uint64_t generation, revision;
    };

    bool active() const noexcept { return intent_.phase != TouchIntent::Phase::idle; }
    void cancel() noexcept { intent_.clear(); }

    void begin(bool enabled, Context context) noexcept
    {
        cancel();
        if (!enabled) return;
        owner_ = context;
        intent_.begin(context.source);
    }

    void drag(Context context, float dx, float dy, bool allowed) noexcept
    {
        if (!allowed || !sameContext(context)) return cancel();
        const auto direction = intent_.direction(context.source, dx, dy);
        if (direction == TouchIntent::Phase::vertical || direction == TouchIntent::Phase::cancelled)
            cancel();
    }

    bool finish(Context context, float dx, float dy, bool allowed, bool confirmedLift) noexcept
    {
        const bool accept = allowed && confirmedLift && sameContext(context)
            && intent_.phase == TouchIntent::Phase::horizontal
            && std::abs(dx) >= 14.f && std::abs(dx) >= 2.f * std::abs(dy);
        cancel(); // consume before dispatching an undoable edit
        return accept;
    }

    // Never automatically replace good target audio with a gap. Multi-clip
    // selections stay highlighted for manual review and arrow promotion.
    static bool covers(int64_t start, int64_t length, int64_t first, int64_t last) noexcept
    {
        return start >= 0 && length > 0 && start <= std::numeric_limits<int64_t>::max() - length
            && start <= first && first < last && last <= start + length;
    }

private:
    bool sameContext(Context c) const noexcept
    {
        return active() && c.source == owner_.source && c.kind == owner_.kind
            && c.presses == owner_.presses && c.generation == owner_.generation
            && c.revision == owner_.revision;
    }

    TouchIntent intent_;
    Context owner_{};
};
}

#pragma once
#include "../UtilityCore/Types.h"
#include <atomic>
#include <array>
#include <cstdint>

namespace DAW {
// Stable, bounded edit stamps. A hash collision can only cause an extra
// thaw. No observers, allocations, or callbacks inside parameter setters.
struct TrackFreezeEdits
{
    static constexpr size_t buckets = 4096;
    static size_t index(const TrackID& id) noexcept
    {
        return static_cast<size_t>(id.hashCode()) & (buckets - 1);
    }
    static void touch(const TrackID& id) noexcept
    {
        if (id.isNotEmpty()) versions[index(id)].fetch_add(1, std::memory_order_release);
    }
    static uint64_t revision(size_t i) noexcept
    {
        return versions[i].load(std::memory_order_acquire);
    }
private:
    inline static std::array<std::atomic<uint64_t>, buckets> versions {};
};
}

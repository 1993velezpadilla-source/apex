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
        if (id.isEmpty()) return;
        const auto i = index(id);
        inputs[i].fetch_add(1, std::memory_order_release);
        versions[i].fetch_add(1, std::memory_order_release);
    }
    // The complete chain depends on every edit. A partial cache only
    // depends on its input, topology, and the slots up to its boundary.
    // Hash collisions conservatively thaw a cache, never mask an edit.
    static void touchInsert(const TrackID& id, int slot) noexcept
    {
        if (slot < 0) { touch(id); return; }
        if (id.isEmpty()) return;
        const auto i = index(id);
        inserts[slotKey(i, static_cast<size_t>(slot))].fetch_add(1, std::memory_order_release);
        versions[i].fetch_add(1, std::memory_order_release);
    }
    // Region effects belong to a ClipID, including before it has any FX.
    // A generation lets unchanged blocks skip every per-clip comparison.
    static void touchClipFx(const ClipID& clip) noexcept
    {
        if (clip.isEmpty()) return;
        clipVersions[index(clip)].fetch_add(1, std::memory_order_release);
        clipGeneration.fetch_add(1, std::memory_order_release);
    }
    static uint64_t clipFxGeneration() noexcept
    {
        return clipGeneration.load(std::memory_order_acquire);
    }
    static uint64_t clipFxRevision(size_t bucket) noexcept
    {
        return clipVersions[bucket].load(std::memory_order_acquire);
    }
    static uint64_t inputRevision(size_t i) noexcept
    {
        return inputs[i].load(std::memory_order_acquire);
    }
    static uint64_t slotRevision(size_t i, size_t slot) noexcept
    {
        return inserts[slotKey(i, slot)].load(std::memory_order_acquire);
    }
    static uint64_t revision(size_t i) noexcept
    {
        return versions[i].load(std::memory_order_acquire);
    }
private:
    static size_t slotKey(size_t bucket, size_t slot) noexcept
    {
        return (bucket * 521u + slot) & (buckets - 1);
    }
    inline static std::array<std::atomic<uint64_t>, buckets> versions {}, inputs {}, inserts {}, clipVersions {};
    inline static std::atomic<uint64_t> clipGeneration { 0 };
};
}

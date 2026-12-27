#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <tuple>

namespace ArrangementEditor
{
    // One entry per visible immutable source snapshot. The column list is in
    // clip-local coordinates, so tint, selection and screen origin stay live.
    // Only the Android message thread reads/writes this cache.
    template <class List>
    class WaveformColumnCache final
    {
    public:
        // At most 1 MiB of cached rectangles and one shared 32 KiB pan
        // scratch list. Tiny damage stripes and larger views render directly.
        static constexpr unsigned capacity = 32;
        static constexpr int maxColumns = 2048;

        struct Key
        {
            std::int64_t start, end;
            double width, scale, firstSample, lastSample;
            float top, bottom, gain;
            std::int64_t length, fadeIn, fadeOut;
            int inCurve, outCurve;
            bool reversed, detail;

            auto geometry() const noexcept
            {
                return std::tie(width, scale, firstSample, lastSample,
                                top, bottom, gain, length, fadeIn, fadeOut,
                                inCurve, outCurve, reversed, detail);
            }
        };

        struct Result
        {
            List* columns = nullptr;
            bool hit = false;
            const List* previous = nullptr;
            std::int64_t previousStart = 0, reuseStart = 0, reuseEnd = 0;
        };

        // On a miss the caller fills the empty list immediately, before
        // submitting any drawing commands. Weak identity avoids retaining a
        // project's audio or accepting a different source at a reused address.
        Result acquire(const std::shared_ptr<const void>& snapshot, const Key& key)
        {
            if (!snapshot || key.start < 0 || key.end <= key.start
                || key.end - key.start < 12 || key.end - key.start > maxColumns)
                return {};

            Result result;
            Entry* slot = nullptr;
            for (auto& entry : entries)
            {
                if (entry.snapshot.owner_before(snapshot) || snapshot.owner_before(entry.snapshot))
                    continue;
                const auto& old = entry.key;
                if (old.geometry() == key.geometry() && !entry.columns.isEmpty())
                {
                    if (old.start == key.start && old.end == key.end)
                        return { &entry.columns, true };

                    // Exact overlap in integer physical columns only. Any change
                    // to source, zoom, scale or envelope forces a fresh pass.
                    const auto first = std::max(old.start, key.start);
                    const auto last = std::min(old.end, key.end);
                    if (last - first >= 12 && entry.columns.getNumRectangles() == old.end - old.start)
                    {
                        scratch.swapWith(entry.columns);
                        result.previous = &scratch;
                        result.previousStart = old.start;
                        result.reuseStart = first;
                        result.reuseEnd = last;
                    }
                }
                slot = &entry;
                break;
            }
            if (slot == nullptr)
            {
                slot = &entries[next];
                next = (next + 1) % capacity;
                slot->snapshot = snapshot;
            }
            slot->key = key;
            slot->columns.clear();
            result.columns = &slot->columns;
            return result;
        }

    private:
        struct Entry
        {
            std::weak_ptr<const void> snapshot;
            Key key{};
            List columns;
        };
        std::array<Entry, capacity> entries{};
        List scratch; // borrowed only until the next message-thread acquire()
        unsigned next = 0;
    };
}

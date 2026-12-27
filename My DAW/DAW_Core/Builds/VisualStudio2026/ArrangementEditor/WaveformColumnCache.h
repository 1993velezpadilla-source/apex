#pragma once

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
        // At most 1 MiB of rectangle payload across the application. Larger
        // views, and tiny damage stripes, use the original renderer unchanged.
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

            auto fields() const noexcept
            {
                return std::tie(start, end, width, scale, firstSample, lastSample,
                                top, bottom, gain, length, fadeIn, fadeOut,
                                inCurve, outCurve, reversed, detail);
            }
        };

        struct Result
        {
            List* columns = nullptr;
            bool hit = false;
        };

        // On a miss the caller fills the empty list immediately, before
        // submitting any drawing commands. Weak identity avoids retaining a
        // project's audio or accepting a different source at a reused address.
        Result acquire(const std::shared_ptr<const void>& snapshot, const Key& key)
        {
            if (!snapshot || key.start < 0 || key.end <= key.start
                || key.end - key.start < 12 || key.end - key.start > maxColumns)
                return {};

            Entry* slot = nullptr;
            for (auto& entry : entries)
            {
                if (entry.snapshot.owner_before(snapshot) || snapshot.owner_before(entry.snapshot))
                    continue;
                if (entry.key.fields() == key.fields() && !entry.columns.isEmpty())
                    return { &entry.columns, true };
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
            return { &slot->columns, false };
        }

    private:
        struct Entry
        {
            std::weak_ptr<const void> snapshot;
            Key key{};
            List columns;
        };
        std::array<Entry, capacity> entries{};
        unsigned next = 0;
    };
}

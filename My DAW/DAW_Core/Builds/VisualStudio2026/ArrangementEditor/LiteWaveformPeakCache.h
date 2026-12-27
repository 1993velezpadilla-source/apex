#pragma once
#include <array>
#include <cstdint>
#include <memory>

namespace ArrangementEditor
{
    // Message thread only. A vertical zoom or gain edit invalidates the
    // final rectangles but not the raw extrema underneath each column.
    // Keep eight visible windows including their leading bridge column.
    struct LiteWaveformPeakCache final
    {
        struct Key
        {
            std::int64_t start, end;
            double columns, firstSample, lastSample, samplesPerColumn;
            bool reversed, detail;

            bool matches(const Key& k) const noexcept
            {
                return start == k.start && end == k.end && columns == k.columns
                    && firstSample == k.firstSample && lastSample == k.lastSample
                    && samplesPerColumn == k.samplesPerColumn
                    && reversed == k.reversed && detail == k.detail;
            }
        };

        struct Peak { float low, high; };
        struct Window { Peak* peaks = nullptr; bool hit = false; };

        // The caller fills a missed window completely, in order, before
        // the next acquisition. Horizontal pan has its own overlap path.
        Window acquire(const std::shared_ptr<const void>& snapshot, const Key& key)
        {
            if (!snapshot || key.start < 0 || key.end <= key.start || key.end - key.start > 2048)
                return {};

            auto* slot = &entries[next];
            for (auto& e : entries)
            {
                if (snapshot.owner_before(e.snapshot) || e.snapshot.owner_before(snapshot))
                    continue;
                if (e.key.matches(key))
                    return { e.peaks.data(), true };
                e.key = key;
                return { e.peaks.data(), false };
            }
            next = (next + 1) % entries.size();
            slot->snapshot = snapshot;
            slot->key = key;
            return { slot->peaks.data(), false };
        }

    private:
        struct Entry
        {
            std::weak_ptr<const void> snapshot;
            Key key{};
            std::array<Peak, 2049> peaks;
        };
        std::array<Entry, 8> entries;
        unsigned next = 0;
    };
}

#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

namespace ArrangementEditor::GlueRender
{
    // Coordinates are absolute project samples, not source-file samples.
    // Input audio must be rendered after clip processing but before track FX.
    struct Region { std::int64_t start = 0, length = 0; int track = 0; bool locked = false; };
    struct Slice { std::size_t input = 0; std::int64_t offset = 0, length = 0; };
    enum class Error { none, tooFew, invalidRange, differentTrack, locked, overlap, tooLong };
    struct Plan
    {
        Error error = Error::tooFew;
        std::int64_t start = 0, length = 0;
        std::vector<Slice> slices;
        bool valid() const noexcept { return error == Error::none; }
    };

    inline Plan makePlan(const std::vector<Region>& regions, std::int64_t maxFrames)
    {
        Plan plan;
        if (regions.size() < 2) return plan;
        const auto reject = [](Error e) { Plan p; p.error = e; return p; };
        std::vector<std::size_t> order;
        order.reserve(regions.size());
        for (std::size_t i = 0; i < regions.size(); ++i)
        {
            const auto& r = regions[i];
            if (r.start < 0 || r.length <= 0 || r.track < 0
                || r.start > std::numeric_limits<std::int64_t>::max() - r.length)
                return reject(Error::invalidRange);
            if (r.track != regions.front().track) return reject(Error::differentTrack);
            if (r.locked) return reject(Error::locked);
            order.push_back(i);
        }
        std::stable_sort(order.begin(), order.end(), [&](auto a, auto b)
        { return regions[a].start < regions[b].start; });
        plan.start = regions[order.front()].start;
        auto end = plan.start;
        for (auto i : order)
        {
            const auto& r = regions[i];
            // Crossfades require the actual engine renderer, not a guessed sum.
            if (r.start < end) return reject(Error::overlap);
            end = r.start + r.length;
            if (maxFrames <= 0 || end - plan.start > maxFrames)
                return reject(Error::tooLong);
            plan.slices.push_back({i, r.start - plan.start, r.length});
        }
        plan.length = end - plan.start;
        plan.error = Error::none;
        return plan;
    }

    // Render a bounded block of one channel. Reader(input index, relative
    // sample, destination, count) returns false on unavailable source audio.
    // The caller must discard the entire output if any block fails.
    template<class Reader>
    bool renderBlock(const Plan& p, std::int64_t offset, float* dst,
                     std::int64_t count, Reader&& read)
    {
        if (!p.valid() || offset < 0 || count < 0 || offset > p.length
            || count > p.length - offset || (count > 0 && !dst))
            return false;
        if (count == 0) return true;
        std::fill_n(dst, count, 0.0f);
        const auto end = offset + count;
        auto it = std::lower_bound(p.slices.begin(), p.slices.end(), offset,
            [](const Slice& s, std::int64_t pos) { return s.offset + s.length <= pos; });
        for (; it != p.slices.end() && it->offset < end; ++it)
        {
            const auto first = std::max(offset, it->offset);
            const auto last = std::min(end, it->offset + it->length);
            if (last > first && !read(it->input, first - it->offset,
                                     dst + (first - offset), last - first))
                return false;
        }
        return true;
    }
}

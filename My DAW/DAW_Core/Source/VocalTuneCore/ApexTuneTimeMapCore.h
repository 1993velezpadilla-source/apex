#pragma once
#include "ApexTuneTypes.h"
#include <algorithm>
#include <limits>
#include <utility>

namespace apex { namespace vocaltune {

// Source sample positions are stable keys, never mutable array indices. Notes,
// analysis and correction curves remain in source coordinates. The map alone
// owns presentation/render timing. Empty maps are the legacy exact identity.
class ApexTuneTimeMapCore
{
public:
    using Anchor = ApexTuneTimeAnchor;
    static bool valid(const std::vector<Anchor>& map, int64_t length) noexcept
    {
        if (length <= 0 || length > std::numeric_limits<int>::max()) return false;
        if (map.empty()) return true;
        if (map.size() < 2 || map.front().sourceSample != 0 || map.front().outputSample != 0
            || map.back().sourceSample != length || map.back().outputSample != length) return false;
        for (size_t i = 1; i < map.size(); ++i)
        {
            const auto& a = map[i-1]; const auto& b = map[i];
            if (b.sourceSample <= a.sourceSample || b.outputSample <= a.outputSample
                || b.sourceSample > length || b.outputSample > length) return false;
            const double ratio = double(b.outputSample-a.outputSample) / double(b.sourceSample-a.sourceSample);
            if (ratio < 0.25 || ratio > 4.0) return false;
        }
        return true;
    }

    static bool identity(const std::vector<Anchor>& map) noexcept
    {
        return std::all_of(map.begin(), map.end(), [](const auto& p) {return p.sourceSample == p.outputSample;});
    }

    // Call with a validated map. Clamp outside the fixed source/output extent.
    static double toOutput(const std::vector<Anchor>& map, double sample) noexcept
    { return evaluate(map, sample, false); }
    static double toSource(const std::vector<Anchor>& map, double sample) noexcept
    { return evaluate(map, sample, true); }

    // Message-thread gesture plan: use the mouse-down snapshot on every drag,
    // move all chosen boundaries by one delta, and constrain adjacent slopes.
    // Shared boundaries have a single key; neighboring notes stay connected.
    static std::vector<Anchor> moveBoundaries(const std::vector<Anchor>& original,
        const std::vector<ApexTuneNote>& notes, int64_t length,
        std::vector<int64_t> chosen, int64_t requestedDelta)
    {
        if (!valid(original, length) || chosen.empty() || requestedDelta == 0) return original;
        std::sort(chosen.begin(), chosen.end());
        chosen.erase(std::unique(chosen.begin(), chosen.end()), chosen.end());
        if (chosen.front() <= 0 || chosen.back() >= length) return original;
        std::vector<int64_t> keys {0, length};
        for (const auto& p : original) keys.push_back(p.sourceSample);
        for (const auto& n : notes)
            if (n.startSample >= 0 && n.endSample > n.startSample && n.endSample <= length)
            { keys.push_back(n.startSample); keys.push_back(n.endSample); }
        keys.insert(keys.end(), chosen.begin(), chosen.end());
        std::sort(keys.begin(), keys.end());
        keys.erase(std::unique(keys.begin(), keys.end()), keys.end());
        std::vector<Anchor> result;
        for (auto key : keys) result.push_back({key, (int64_t)std::llround(toOutput(original, double(key)))});
        // A whole-note move translates its internal anchors too. Such anchors
        // can survive earlier splits/merges or previous timing gestures. Leaving
        // them fixed would silently stretch the inside of the moved syllable.
        std::vector<std::pair<int64_t,int64_t>> spans;
        for (const auto& n : notes)
            if (n.endSample > n.startSample
                && std::binary_search(chosen.begin(), chosen.end(), n.startSample)
                && std::binary_search(chosen.begin(), chosen.end(), n.endSample))
                spans.push_back({n.startSample, n.endSample});
        std::sort(spans.begin(), spans.end());
        std::vector<std::pair<int64_t,int64_t>> runs;
        for (auto span : spans)
            if (!runs.empty() && span.first <= runs.back().second)
                runs.back().second = std::max(runs.back().second, span.second);
            else runs.push_back(span);
        size_t run = 0;
        for (const auto& p : result)
        {
            while (run < runs.size() && p.sourceSample > runs[run].second) ++run;
            if (run < runs.size() && p.sourceSample >= runs[run].first) chosen.push_back(p.sourceSample);
        }
        std::sort(chosen.begin(), chosen.end());
        chosen.erase(std::unique(chosen.begin(), chosen.end()), chosen.end());
        int64_t low = -length, high = length;
        for (size_t i = 1; i < result.size(); ++i)
        {
            const auto& a = result[i-1]; const auto& b = result[i];
            const bool left = std::binary_search(chosen.begin(), chosen.end(), a.sourceSample);
            const bool right = std::binary_search(chosen.begin(), chosen.end(), b.sourceSample);
            if (left == right) continue;
            const int64_t sourceGap = b.sourceSample-a.sourceSample;
            const int64_t minGap = std::max<int64_t>(1, (sourceGap+3)/4);
            const int64_t maxGap = sourceGap > length/4 ? length : sourceGap*4;
            const int64_t gap = b.outputSample-a.outputSample;
            low = std::max(low, right ? minGap-gap : gap-maxGap);
            high = std::min(high, right ? maxGap-gap : gap-minGap);
        }
        if (low > high) return original;
        const auto delta = std::clamp(requestedDelta, low, high);
        if (delta == 0) return original;
        for (auto& p : result)
            if (std::binary_search(chosen.begin(), chosen.end(), p.sourceSample)) p.outputSample += delta;
        return valid(result, length) ? result : original;
    }

private:
    static double evaluate(const std::vector<Anchor>& map, double sample, bool inverse) noexcept
    {
        if (map.empty()) return sample;
        auto x = [inverse](const Anchor& p) { return double(inverse ? p.outputSample : p.sourceSample); };
        auto y = [inverse](const Anchor& p) { return double(inverse ? p.sourceSample : p.outputSample); };
        if (sample <= x(map.front())) return y(map.front());
        if (sample >= x(map.back())) return y(map.back());
        const auto right = std::upper_bound(map.begin(), map.end(), sample,
            [&](double value, const Anchor& p) { return value < x(p); });
        const auto& a = *(right-1); const auto& b = *right;
        return y(a) + (sample-x(a)) * (y(b)-y(a)) / (x(b)-x(a));
    }
};

}} // namespace apex::vocaltune

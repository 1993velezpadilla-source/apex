#pragma once

#include "../Automation/AutomationTypes.h"
#include <algorithm>
#include <cmath>
#include <vector>

namespace DAW
{
// Recorded lanes store absolute beats and normalised values. Convert only
// samples touched by this gesture, never round an entire recording to samples.
struct RecordedAutomationEdit
{
    using Point = apex::automation::Breakpoint;
    using Points = std::vector<Point>;

    static bool same(const Points& a, const Points& b)
    {
        return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(),
            [](const Point& p, const Point& q) {
                return p.timePPQ == q.timePPQ && p.normalizedValue == q.normalizedValue
                    && p.curveType == q.curveType && p.curveTension == q.curveTension
                    && p.arrangerCurve == q.arrangerCurve;
            });
    }

    static float level(float value, bool stepped) noexcept
    {
        return stepped ? (value >= .5f ? 1.f : 0.f) : std::clamp(value, 0.f, 1.f);
    }

    static void move(Points& lane, size_t index, double time, float value, double beatPerSample, bool stepped)
    {
        if (index >= lane.size() || !std::isfinite(time) || !std::isfinite(value)) return;
        // Dense recordings can already have sub-sample intervals. Never
        // push an existing dot merely because it is closer than one sample.
        auto& p = lane[index];
        const double lower = index ? std::min(p.timePPQ, lane[index-1].timePPQ + beatPerSample) : 0.;
        const double upper = index+1 < lane.size()
            ? std::max(p.timePPQ, lane[index+1].timePPQ - beatPerSample) : std::max(p.timePPQ, time);
        p.timePPQ = std::clamp(time, lower, upper);
        p.normalizedValue = level(value, stepped);
    }

    template <class Sample>
    static void paint(Points& lane, const std::vector<Sample>& brush, double beatPerSample, bool stepped)
    {
        if (brush.empty() || !std::isfinite(beatPerSample) || beatPerSample <= 0.) return;
        Points stroke;
        stroke.reserve(brush.size());
        for (const auto& s : brush)
        {
            if (s.timeSamples < 0 || !std::isfinite(s.value)) return;
            stroke.push_back({s.timeSamples * beatPerSample, level(s.value, stepped),
                stepped ? apex::automation::CurveType::Hold : apex::automation::CurveType::Linear});
        }
        std::stable_sort(stroke.begin(), stroke.end());
        const auto first = std::lower_bound(lane.begin(), lane.end(), stroke.front());
        const auto last = std::upper_bound(first, lane.end(), stroke.back());
        // A single vertical edit on an existing grid dot should preserve its shape.
        if (stroke.size() == 1 && first != last)
        {
            first->normalizedValue = stroke.front().normalizedValue;
            return;
        }
        auto pos = lane.erase(first, last);
        lane.insert(pos, stroke.begin(), stroke.end());
    }
};
}

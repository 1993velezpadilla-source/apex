#include "../../Source/AutomationCore/RecordedAutomationEdit.h"
#include "../../Source/AutomationCore/AutomationPencilPath.h"
#include <cassert>
#include <cstdio>
#include <cstdint>

int main()
{
    using Edit = DAW::RecordedAutomationEdit;
    using Type = apex::automation::CurveType;
    struct Sample { int64_t timeSamples; float value; };
    int cases = 0;
    for (const double sampleRate : {44100., 48000., 88200., 96000., 192000.})
    for (const double tempo : {45., 83., 97.5, 120., 128., 160., 208.})
    for (const bool stepped : {false, true})
    {
        const auto unit = tempo / (sampleRate * 60.);
        const Edit::Points original = {{1.25*unit, .08f, Type::Smooth, -.3f, 4},
                                      {100*unit, .2f, Type::Smooth, .2f, 3},
                                      {111*unit, .7f, Type::Linear},
                                      {200.75*unit, .5f, Type::Bezier, .4f}};
        auto lane = original;
        Edit::move(lane, 1, 300*unit, .6f, unit, stepped);
        assert(lane[1].timePPQ < lane[2].timePPQ && lane[1].timePPQ > lane[0].timePPQ);
        assert(lane[1].normalizedValue == (stepped ? 1.f : .6f));
        assert(lane[1].arrangerCurve == 3 && lane[1].curveTension == .2f);
        Edit::move(lane, 1, -300., .1f, unit, stepped);
        assert(lane[1].timePPQ > lane[0].timePPQ);
        lane = original;
        Edit::paint(lane, std::vector<Sample>{{100,.35f}}, unit, stepped);
        assert(lane.size() == 4 && lane[1].arrangerCurve == 3 && lane[1].curveTension == .2f);
        assert(lane[1].normalizedValue == (stepped ? 0.f : .35f));
        Edit::paint(lane, std::vector<Sample>{{150,.45f}, {125,.63f}, {51,.52f}}, unit, stepped);
        assert(lane.size() == 5 && std::is_sorted(lane.begin(), lane.end()));
        assert(Edit::same({lane.front(), lane.back()}, {original.front(), original.back()}));
        assert(lane[1].timePPQ == 51*unit && lane[3].timePPQ == 150*unit);
        assert(lane[2].normalizedValue == (stepped ? 1.f : .63f));
        assert(lane[3].curveType == (stepped ? Type::Hold : Type::Linear));
        // A deliberate hold before dragging in Brush must still replace
        // the painted interval, even with a retrace and snapped duplicates.
        DAW::AutomationPencilPath<Sample, 4096> path;
        path.start(150, 24, {150, .1f}, false, true);
        path.feed(149, 24, 700, {150, .1f});
        path.feed(120, 44, 800, {120, .7f});
        path.feed(60, 54, 850, {60, .6f});
        path.feed(130, 15, 900, {130, .8f});
        path.feed(130, 33, 950, {130, .3f});
        assert(path.isStroke() && path.points().size() == 3);
        lane = original;
        Edit::paint(lane, path.points(), unit, stepped);
        assert(lane.size() == 5 && std::is_sorted(lane.begin(), lane.end()));
        assert(lane[1].timePPQ == 60*unit && lane[2].timePPQ == 130*unit && lane[3].timePPQ == 150*unit);
        assert(lane[2].normalizedValue == (stepped ? 0.f : .3f));
        assert(lane[2].curveType == (stepped ? Type::Hold : Type::Linear));
        assert(Edit::same({lane.front(), lane.back()}, {original.front(), original.back()}));
        // The next ordinary Auto gesture must regain hold-to-position.
        path.start(150, 24, {150, .1f}, false);
        path.feed(120, 44, 800, {120, .7f});
        assert(!path.isStroke() && path.points().size() == 1);
        const auto saved = lane;
        Edit::paint(lane, std::vector<Sample>{{30,.8f}, {60,NAN}}, unit, stepped);
        Edit::move(lane, 2, NAN, .9f, unit, stepped);
        assert(Edit::same(saved, lane));
        lane = {{4.*unit,.1f},{4.1*unit,.2f},{4.2*unit,.3f}};
        Edit::move(lane, 1, 50*unit, .72f, unit, stepped);
        assert(lane[1].timePPQ == 4.1*unit);
        ++cases;
    }
    std::printf("PASS %d recorded automation combinations, absolute beats, reverse strokes, step controls and preserved neighbours.\n", cases);
}

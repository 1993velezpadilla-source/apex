#pragma once

#include <algorithm>
#include <cmath>
#include <map>
#include <vector>

namespace DAW
{
// UI only. Stable IDs survive insertion, reordering and a strip/header rebuild.
// Store a scale relative to the global zoom and snapshot the group on press.
// Every move uses total pointer travel so reversing past a limit never drifts.
template <typename Id>
class TrackSizing
{
public:
    struct Size { int base, minimum, maximum; };

    int pixels(const Id& id, Size size) const
    {
        const auto it = scales.find(id);
        const double factor = it == scales.end() ? 1.0 : it->second;
        return std::clamp((int)std::lround(size.base * factor), size.minimum, size.maximum);
    }

    bool empty() const { return scales.empty(); }
    void clear() { scales.clear(); initial.clear(); }
    // A context action on an unselected track leaves the current group alone.
    template <typename Selection>
    bool reset(const Id& pressed, const Selection& selected)
    {
        initial.clear();
        bool changed = false;
        forTargets(pressed, selected, [&](const Id& id)
        {
            if (scales.erase(id) != 0) changed = true;
        });
        return changed;
    }

    void globalHeightZoom(bool multipleTracksSelected)
    {
        initial.clear();
        if (!multipleTracksSelected) scales.clear();
    }

    template <typename Selection, typename Measure>
    void begin(const Id& pressed, const Selection& selected, Measure measure)
    {
        initial.clear();
        owner = pressed;
        auto add = [&](const Id& id)
        {
            const Size size = measure(id);
            if (size.base > 0)
                initial.emplace(id, Start{size, pixels(id, size)});
        };
        forTargets(pressed, selected, add);
    }

    bool drag(const Id& id, int travel)
    {
        if (owner != id || initial.count(id) == 0) return false;
        bool changed = false;
        for (const auto& entry : initial)
        {
            const auto& key = entry.first;
            const auto& start = entry.second;
            const auto size = start.size;
            const int next = std::clamp(start.pixels + travel, size.minimum, size.maximum);
            if (pixels(key, size) == next) continue;
            if (next == size.base) scales.erase(key);
            else scales[key] = (double)next / size.base;
            changed = true;
        }
        return changed;
    }

private:
    template <typename Selection, typename Visit>
    static void forTargets(const Id& pressed, const Selection& selected, Visit visit)
    {
        if (std::find(selected.begin(), selected.end(), pressed) != selected.end())
            for (const auto& id : selected) visit(id);
        else
            visit(pressed);
    }

    struct Start { Size size; int pixels; };
    Id owner{};
    std::map<Id, Start> initial;
    std::map<Id, double> scales;
};
}

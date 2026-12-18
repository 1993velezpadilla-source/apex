#pragma once
#include <JuceHeader.h>
#include "../UtilityCore/Types.h"
#include "AutomationPointCore.h"

namespace DAW {

struct AutomationTensionHandleCore
{
    TrackID trackId;
    juce::String parameterId;
    int segmentIndex = -1;
    float tension = 0.0f;
    bool selected = false;

    bool isValidFor(const std::vector<AutomationPoint>& points) const noexcept
    {
        return segmentIndex >= 0 && segmentIndex + 1 < (int)points.size();
    }

    static float dragDeltaToTension(float startTension, float dragDeltaY, bool fine) noexcept
    {
        const float divisor = fine ? 600.0f : 180.0f;
        return juce::jlimit(-1.0f, 1.0f, startTension - dragDeltaY / divisor);
    }

    static float effectiveTension(AutomationCurveType curve, float value) noexcept
    {
        // Zero means a shaped factory preset for these three curves.
        if (value != 0.f) return value;
        switch (curve)
        {
            case AutomationCurveType::SingleCurve:  return  0.45f;
            case AutomationCurveType::SingleCurve2: return -0.45f;
            case AutomationCurveType::SingleCurve3: return  0.78f;
            default: return 0.f;
        }
    }

    static bool isPattern(AutomationCurveType curve) noexcept
    {
        return curve == AutomationCurveType::Wave || curve == AutomationCurveType::Pulse
            || curve == AutomationCurveType::Stairs || curve == AutomationCurveType::SmoothStairs;
    }

    // On a monotone envelope, the intersection with the opposite diagonal
    // moves in both axes without changing either breakpoint. No screen-size
    // assumption and no division by a tiny time or level difference.
    static float anchor(AutomationCurveType curve, float tension) noexcept
    {
        if (isPattern(curve)) return 0.5f - 0.24f * tension;
        if (effectiveTension(curve, tension) == 0.f && curve != AutomationCurveType::HalfSine)
            return 0.5f;
        float lo = 0.f, hi = 1.f;
        for (int k = 0; k < 15; ++k)
        {
            const float t = (lo + hi) * 0.5f;
            if (t + AutomationCurveEvalCore::shapePosition(t, curve, tension) < 1.f) lo = t;
            else hi = t;
        }
        return (lo + hi) * 0.5f;
    }

    static juce::Point<float> position(const AutomationPoint& a, juce::Point<float> left,
                                       juce::Point<float> right) noexcept
    {
        const float t = anchor(a.curveToNext, a.tensionToNext);
        const float level = AutomationCurveEvalCore::shapePosition(t, a.curveToNext, a.tensionToNext);
        return { left.x + (right.x - left.x) * t, left.y + (right.y - left.y) * level };
    }

    // Relative to the initial grab, not the centre of the enlarged target.
    // Lock the dominant axis once slop is passed. Horizontal drag changes
    // where the transition happens. Vertical drag follows the screen slope.
    struct Drag
    {
        juce::Point<float> down, span;
        float start = 0.f;
        AutomationCurveType curve = AutomationCurveType::Linear;
        bool active = false, horizontal = false;

        float update(juce::Point<float> pos, bool finger, bool fine) noexcept
        {
            const auto d = pos - down;
            if (!active)
            {
                if (d.getDistanceFromOrigin() < (finger ? 5.f : 2.f)) return start;
                active = true;
                horizontal = std::abs(d.x) > std::abs(d.y);
            }
            const float motion = horizontal ? -d.x : (span.y > 0.f ? d.y : -d.y);
            if (motion == 0.f) return start;
            const float travel = std::abs(horizontal ? span.x : span.y);
            const float from = effectiveTension(curve, start);
            const float scale = fine ? 0.2f : 1.f;
            float value;
            if (isPattern(curve))
                value = from + scale * motion / juce::jmax(90.f, travel * 0.24f);
            else
            {
                // Solve shape(t) = 1-t for the requested position. Keep
                // enough finger travel for nearly vertical or tiny segments.
                const float t = juce::jlimit(0.f, 1.f, anchor(curve, start)
                    - scale * motion / juce::jmax(320.f, travel));
                float lo = -1.f, hi = 1.f;
                for (int i = 0; i < 14; ++i)
                {
                    const float v = (lo + hi) * 0.5f;
                    const float shape = AutomationCurveEvalCore::shapePosition(t, curve,
                        v == 0.f ? 0.0001f : v);
                    if (shape < 1.f - t) lo = v;
                    else hi = v;
                }
                value = (lo + hi) * 0.5f;
            }
            if (std::abs(value) < 0.001f)
                return effectiveTension(curve, 0.f) == 0.f ? 0.f : 0.0001f;
            return std::abs(value) > 0.9999f ? std::copysign(1.f, value) : value;
        }
    };

    static juce::Point<float> getHandlePosition(const AutomationPoint& a, const AutomationPoint& b,
                                                const juce::Rectangle<float>& bounds) noexcept
    {
        const auto y0 = a.value < b.value ? bounds.getBottom() : bounds.getY();
        const auto y1 = a.value <= b.value ? bounds.getY() : bounds.getBottom();
        return position(a, { bounds.getX(), y0 }, { bounds.getRight(), y1 });
    }
};

} // namespace DAW

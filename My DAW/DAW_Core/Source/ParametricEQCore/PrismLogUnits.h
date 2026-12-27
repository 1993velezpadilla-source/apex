#pragma once

namespace APEX::ParametricEQ
{
// One audio-owned entry per logarithmic parameter. The mapping and limits
// are immutable for the lifetime of the hosted parameter. Read its atomic
// value once, then convert that exact value only when it changes.
struct PrismLogUnits
{
    template <typename Parameter>
    float read (const Parameter& parameter) noexcept
    {
        const float current = parameter.getValue();
        if (current != normalised)
        {
            units = parameter.fromNormalised (current);
            normalised = current;
        }
        return units;
    }

    float normalised = -1.0f, units = 0.0f;
};
}

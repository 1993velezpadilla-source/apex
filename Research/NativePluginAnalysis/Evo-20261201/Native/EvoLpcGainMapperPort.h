#pragma once
#include "EvoArithmetic.h"
#include <algorithm>
#include <array>
#include <cstddef>

namespace Apex::EvoResearch {
// Original 0x10031fe0: interpolate averaged gains into the synthesis profile.
// Includes original position preparation 0x10031ef0 / 0x10031fc0.
struct LpcGainMapperPort final {
    static constexpr int maxOrder = 110;
    using Profile = std::array<double, maxOrder>;
    Profile gains{}, positions{}, mapped{};
    int analysisOrder = 2, requestedOrder = 0, cachedOrder = 0;
    bool useCached = false;
    double ratio = 1.0, rateScale = 1.0;
    bool originalSseConversion = true;

    // Originals 0x10031ef0 and 0x10031fc0. Caller validates finite positive
    // factors producing a count >=2, convertible to int before upper clamp.
    // Preserve the original helper's optional binary64 store before truncation.
    void setRatio(double value) noexcept {
        ratio = value;
        useCached = true;
        const Accumulator count = ((static_cast<Accumulator>(analysisOrder - 1) * ratio)
                                   * rateScale) + static_cast<Accumulator>(1.001);
        requestedOrder = std::min(originalSseConversion
            ? static_cast<int>(static_cast<double>(count)) : static_cast<int>(count), maxOrder);
        for (int i = 0; i < requestedOrder; ++i)
            positions[static_cast<std::size_t>(i)] = static_cast<double>(
                (static_cast<Accumulator>(i) / (requestedOrder - 1)) * (analysisOrder - 1));
        positions[static_cast<std::size_t>(requestedOrder - 1)] = analysisOrder - 1;
        useCached = false;
    }
    void setRateScale(double value) noexcept {
        rateScale = value;
        setRatio(ratio);
    }

    // Caller contract: analysisOrder 2..110, requestedOrder 0..110, finite
    // nonnegative positions convertible to int. Original upper-index clamp
    // permits extrapolation; do not clamp the fractional weight to [0,1].
    int update() noexcept {
        if (useCached) return cachedOrder;
        for (int i = 0; i < requestedOrder; ++i) {
            const auto at = static_cast<std::size_t>(i);
            const Accumulator position = positions[at];
            const int index = std::min(static_cast<int>(positions[at]), analysisOrder - 2);
            const Accumulator lowerWeight = (Accumulator{1.0} - position) + index;
            const Accumulator upperWeight = position - index;
            mapped[at] = static_cast<double>(lowerWeight * gains[static_cast<std::size_t>(index)]
                + upperWeight * gains[static_cast<std::size_t>(index + 1)]);
        }
        cachedOrder = requestedOrder;
        return cachedOrder;
    }
};
}

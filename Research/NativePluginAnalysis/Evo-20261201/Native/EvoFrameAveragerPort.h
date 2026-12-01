#pragma once
#include "EvoArithmetic.h"
// Original 0x10035610 with typed, pre-owned storage. Research only.
#include <array>
#include <cstddef>

namespace Apex::EvoResearch {
class FrameAveragerPort final {
public:
    static constexpr int maxFrames = 10, maxDimensions = 111;
    using Frame = std::array<double, maxDimensions>;
    explicit FrameAveragerPort(int frames = maxFrames) noexcept : window(frames) {}
    int window = maxFrames, dimensions = 0, position = 0, filled = 0;
    bool resetRequested = true;
    Frame sum{};
    std::array<Frame, maxFrames> history{};

    // Caller bounds: 1..10 frames, 0..111 dimensions, input distinct from
    // this owner's sum/history. No allocation, lock or lifecycle operation.
    void process(double* input, int count) noexcept {
        if (resetRequested || count != dimensions) {
            position = filled = 0;
            dimensions = count;
            resetRequested = false;
            for (int i = 0; i < count; ++i) sum[static_cast<std::size_t>(i)] = 0.0;
        }
        auto& slot = history[static_cast<std::size_t>(position)];
        if (filled == window)
            for (int i = 0; i < count; ++i) {
                const auto at = static_cast<std::size_t>(i);
                sum[at] = static_cast<double>(static_cast<Accumulator>(sum[at]) - slot[at]);
            }
        for (int i = 0; i < count; ++i) {
            const auto at = static_cast<std::size_t>(i);
            slot[at] = input[i];
            sum[at] = static_cast<double>(static_cast<Accumulator>(sum[at]) + input[i]);
        }
        if (filled < window) ++filled;
        const Accumulator reciprocal = Accumulator{1.0} / filled;
        for (int i = 0; i < count; ++i)
            input[i] = static_cast<double>(static_cast<Accumulator>(sum[static_cast<std::size_t>(i)]) * reciprocal);
        if (++position == window) position = 0;
    }
};
}

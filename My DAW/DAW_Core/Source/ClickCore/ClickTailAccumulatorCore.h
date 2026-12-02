#pragma once
#include <algorithm>
#include <cstddef>
#include <vector>

namespace DAW {

// Chronological mono future-sample accumulator. All allocation is in prepare.
// The caller owns the current stereo block and consumes the future ring once
// per valid block BEFORE scheduling new events relative to its end.
class ClickTailAccumulatorCore
{
public:
    void prepare(int maxTailSamples)
    {
        pending_.assign(static_cast<std::size_t>(std::max(1, maxTailSamples)), 0.f);
        head_ = 0;
        span_ = 0;
    }

    int capacity() const noexcept { return static_cast<int>(pending_.size()); }

    bool add(const float* samples, int count, float gain) noexcept
    {
        if (!samples || count <= 0 || count > capacity()) return false;
        auto at = head_;
        for (int i = 0; i < count; ++i)
        {
            pending_[at] += samples[i] * gain;
            if (++at == pending_.size()) at = 0;
        }
        span_ = std::max(span_, count);
        return true;
    }

    bool consume(float* left, float* right, int count) noexcept
    {
        if (!left || !right || count <= 0 || pending_.empty() || span_ == 0)
            return false;
        const int n = std::min(span_, count);
        for (int i = 0; i < n; ++i)
        {
            const float sample = pending_[head_];
            left[i] += sample;
            right[i] += sample;
            pending_[head_] = 0.f;
            if (++head_ == pending_.size()) head_ = 0;
        }
        span_ -= n;
        // Once empty the absolute ring phase is immaterial; next add starts
        // at the new block boundary, with all slots already zero.
        return true;
    }

private:
    std::vector<float> pending_;
    std::size_t head_ = 0;
    int span_ = 0;
};

} // namespace DAW

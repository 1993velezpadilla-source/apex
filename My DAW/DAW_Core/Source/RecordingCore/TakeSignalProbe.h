#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace DAW {

// One probe per track, owned by the audio callback until recording drains.
// Observe only accepted PCM. A candidate is not proof of an audible defect.
class TakeSignalProbe
{
public:
    enum Path { dry = 1, post = 2 };

    // Padding is already reported separately. Preserve the WAV position but
    // don't infer a source transient from either edge of inserted silence.
    void skip(int frames) noexcept
    {
        if (frames <= 0) return;
        position_ += frames;
        left_.valid = right_.valid = 0;
        sharedHistory_ = true;
    }

    void observe(const float* left, const float* right, int frames, Path path) noexcept
    {
        if (frames <= 0) return;
        if (left == nullptr) { skip(frames); return; }
        paths_ |= path;
        if (right == nullptr) right = left;
        // A mono route gives the writer the same pointer twice. Process
        // one history until a stereo segment actually needs the other.
        const bool share = sharedHistory_ && left == right;
        if (!share && sharedHistory_) right_ = left_;
        sharedHistory_ = share;
        for (int i = 0; i < frames; ++i, ++position_)
        {
            const bool a = left_.push(left[i]);
            const bool b = !share && right_.push(right[i]);
            if (count_ < 0 && (left_.valid == 9 || right_.valid == 9))
                count_ = 0;
            if (!a && !b) continue;
            // Four frames of context are required after the suspected edge.
            const auto onset = position_ - 4;
            if (count_ > 0 && onset - last_ < 32) continue;
            if (count_ == 0) first_ = onset;
            last_ = onset;
            ++count_;
        }
    }

    // Add per-track counts, retain the earliest take-relative frame.
    void mergeInto(std::int64_t& count, std::int64_t& first, int& paths) const noexcept
    {
        paths |= paths_;
        if (count_ < 0) return;
        count = (count < 0 ? 0 : count) + count_;
        if (first_ >= 0 && (first < 0 || first_ < first)) first = first_;
    }

private:
    struct Channel
    {
        float previous = 0, delta[8] {};
        unsigned cursor = 0, valid = 0;
        bool push(float sample) noexcept
        {
            if (!std::isfinite(sample)) { valid = 0; return false; }
            delta[cursor] = sample - previous;
            previous = sample;
            cursor = (cursor + 1u) & 7u;
            if (valid < 9 && ++valid < 9) return false;

            const auto d = [this](unsigned i) { return delta[(cursor + i) & 7u]; };
            const float edge = d(3), jump = std::abs(edge);
            // At least 6% of full scale and six times the strongest nearby
            // slope. Allow a one-sample impulse to return on the next edge.
            if (jump < 0.06f) return false;
            const float next = d(4);
            if (6.f * std::abs(next) >= jump &&
                std::abs(edge + next) > 0.25f * jump) return false;
            const float before = std::max({std::abs(d(0)), std::abs(d(1)), std::abs(d(2))});
            const float after = std::max({std::abs(d(5)), std::abs(d(6)), std::abs(d(7))});
            return jump > 6.f * std::max(before, after);
        }
    };

    Channel left_, right_;
    bool sharedHistory_ = true;
    std::int64_t position_ = 0, count_ = -1, first_ = -1, last_ = -1;
    int paths_ = 0;
};

} // namespace DAW

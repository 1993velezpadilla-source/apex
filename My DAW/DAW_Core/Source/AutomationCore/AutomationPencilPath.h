#pragma once
#include <cmath>
#include <cstdint>
#include <vector>

namespace DAW
{
// The editor owns timing, units and quantisation. This buffer is local to the
// UI thread, so a long stroke doesn't rebuild the playback lane on every move.
template<class Point, std::size_t Limit>
class AutomationPencilPath
{
    static_assert(Limit >= 4);
public:
    void start(float x, float y, Point p, bool oneDot, bool brush = false)
    {
        clear();
        samples_.push_back(p);
        originX_ = x;
        originY_ = y;
        single_ = oneDot;
        brush_ = brush;
        low_ = high_ = p.timeSamples;
    }

    void feed(float x, float y, int milliseconds, Point p)
    {
        if (samples_.empty()) return;
        if (!moved_)
        {
            const float dx = x - originX_, dy = y - originY_;
            if (dx * dx + dy * dy < 6.25f) return;
            moved_ = true;
            // Only Auto turns a hold before the first move into one point.
            single_ = single_ || (!brush_ && milliseconds >= 320);
        }
        if (single_ || samples_.back().timeSamples == p.timeSamples)
        {
            samples_.back() = p;
            return;
        }
        // When the stylus retraces part of a curve, the last pass wins over
        // that entire interval, including older samples between grid points.
        const auto last = samples_.back().timeSamples;
        if ((p.timeSamples < last && last > low_) || (p.timeSamples > last && last < high_))
        {
            auto out = samples_.begin();
            for (const auto& old : samples_)
            {
                const bool crossed = last > p.timeSamples ? (old.timeSamples < last && old.timeSamples >= p.timeSamples)
                                                          : (old.timeSamples > last && old.timeSamples <= p.timeSamples);
                if (!crossed) *out++ = old;
            }
            samples_.erase(out, samples_.end());
        }
        if (p.timeSamples < low_) low_ = p.timeSamples;
        if (p.timeSamples > high_) high_ = p.timeSamples;
        if (samples_.size() == Limit)
        {
            // Keep the first time, last time and room for more motion.
            std::size_t write = 1;
            for (std::size_t i = 2; i + 1 < samples_.size(); i += 2)
                samples_[write++] = samples_[i];
            samples_[write++] = samples_.back();
            samples_.resize(write);
        }
        samples_.push_back(p);
    }
    void clear() { moved_ = single_ = false; samples_.clear(); }
    bool active() const noexcept { return !samples_.empty(); }
    bool isStroke() const noexcept { return moved_ && !single_; }
    bool moved() const noexcept { return moved_; }
    const std::vector<Point>& points() const noexcept { return samples_; }
private:
    std::vector<Point> samples_;
    float originX_ = 0, originY_ = 0;
    std::int64_t low_ = 0, high_ = 0;
    bool single_ = false, moved_ = false, brush_ = false;
};
}

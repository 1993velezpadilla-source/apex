#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include "../SoundEngineCore/ApexClipGainFadeCore.h"

namespace DAW
{
// Project time selects a window in the immutable decoded source. Stretch
// changes the displayed duration once; pitch never changes that duration.
struct PlaylistWaveformGeometryCore final
{
    struct Window { double first=0, last=0; bool valid=false; };
    static Window sourceWindow(double firstFraction, double lastFraction,
        double firstSample, double lastSample, bool reversed) noexcept
    {
        if (!std::isfinite(firstFraction) || !std::isfinite(lastFraction)
            || !std::isfinite(firstSample) || !std::isfinite(lastSample)
            || firstSample<0 || lastSample<=firstSample || lastFraction<=firstFraction)
            return {};
        const double a=std::clamp(firstFraction,0.0,1.0);
        const double b=std::clamp(lastFraction,0.0,1.0);
        if (b<=a) return {};
        const double length=static_cast<double>(lastSample-firstSample);
        return reversed
            ? Window{lastSample-b*length,lastSample-a*length,true}
            : Window{firstSample+a*length,firstSample+b*length,true};
    }
    // Borrow only the PCM pinned by the current immutable snapshot. Never
    // decode, copy samples, or touch unpainted columns. At wide zoom the
    // overview remains cheaper; bound the per-column cost even for long files.
    struct Detail
    {
        const float* const* channels = nullptr;
        int channelCount = 0, first = 0, last = 0; // inclusive sample centres
        explicit operator bool() const noexcept { return channels != nullptr; }

        static Detail borrow(const float* const* data, int count, int frames,
                             double start, double end, double samplesPerPixel,
                             double samplesPerPeak) noexcept
        {
            if (!data || count < 1 || frames < 1 || !(start >= 0 && end > start)
                || start >= frames || !std::isfinite(end) || !(samplesPerPixel > 0)
                || samplesPerPixel > std::clamp(2.0 * samplesPerPeak, 32.0, 512.0))
                return {};
            const auto a = std::clamp(int(std::ceil(start - 0.5)), 0, frames - 1);
            const auto b = std::clamp(int(std::ceil(std::min(end, double(frames)) - 0.5)) - 1, a, frames - 1);
            return {data, count, a, b};
        }

        // Partition by sample centres. Each transient belongs to exactly one
        // column. Keep polarity, including regions entirely above/below zero.
        void read(double start, double end, float& low, float& high) const noexcept
        {
            const auto a = std::clamp(int(std::ceil(start - 0.5)), first, last);
            const auto b = std::clamp(int(std::ceil(end - 0.5)), a, last + 1);
            low = std::numeric_limits<float>::max();
            high = std::numeric_limits<float>::lowest();
            for (int ch = 0; ch < channelCount; ++ch)
            {
                const auto* samples = channels[ch];
                for (int i = a; i < b; ++i)
                {
                    low = std::min(low, samples[i]);
                    high = std::max(high, samples[i]);
                }
                if (end - start < 1.0 || b == a)
                {
                    // Subsample zoom: connect actual neighbours at the pixel
                    // edges, keeping any intervening peak and respecting trims.
                    const auto interpolate = [&](double x)
                    {
                        const auto p = std::clamp(x - 0.5, double(first), double(last));
                        const auto i = int(p);
                        return samples[i] + float(p - i) * (samples[std::min(last, i + 1)] - samples[i]);
                    };
                    const auto l = interpolate(start), r = interpolate(end);
                    low = std::min(low, std::min(l, r));
                    high = std::max(high, std::max(l, r));
                }
            }
            if (!std::isfinite(low) || !std::isfinite(high) || high < low)
                low = high = 0.0f;
        }
    };

    static float fadeGain(double projectOffset, int64_t length,
        int64_t fadeIn, int64_t fadeOut, int inCurve=0, int outCurve=0) noexcept
    {
        if (!std::isfinite(projectOffset) || length<=0) return 0;
        const double t=std::clamp(projectOffset,0.0,static_cast<double>(length));
        double gain=1;
        if (fadeIn>0) gain*=SoundEngine::ApexClipGainFadeCore::curve(
            static_cast<float>(t/static_cast<double>(fadeIn)),inCurve);
        if (fadeOut>0) gain*=SoundEngine::ApexClipGainFadeCore::curve(
            static_cast<float>(1.0-(t-std::max<int64_t>(0,length-fadeOut))/static_cast<double>(fadeOut)),outCurve);
        return static_cast<float>(gain);
    }
};
}

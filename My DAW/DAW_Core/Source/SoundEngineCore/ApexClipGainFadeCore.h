#pragma once
#include <algorithm>
#include <cmath>

namespace DAW::SoundEngine
{
    // Shared by realtime clip playback and offline consolidation. Keep the
    // multiplication order and ramp threshold identical to the engine.
    struct ApexClipGainFadeCore
    {
        // Preserve presets 0..3 and the original quadratic IDs 1000..3000.
        // One unit of bend moves the midpoint by 25% of the lane height.
        // At +/-1.875 the midpoint of a fifth-power ramp is 1/32 or 31/32.
        static constexpr int bendOrigin = 2000;
        static constexpr int bendSteps = 1000;
        static constexpr int maxBendSteps = 1875;
        static constexpr float maxBend = float(maxBendSteps) / bendSteps;
        static constexpr bool isBend(int id) noexcept
        {
            return id >= bendOrigin - maxBendSteps && id <= bendOrigin + maxBendSteps;
        }
        static constexpr int validatedShape(int id) noexcept
        {
            return isBend(id) ? id : std::clamp(id, 0, 3);
        }
        static int fromBend(float bend) noexcept
        {
            if (!std::isfinite(bend)) return 0;
            const int k = int(std::round(std::clamp(bend,-maxBend,maxBend) * bendSteps));
            return k == 0 ? 0 : k == -bendSteps ? 1 : k == bendSteps ? 2 : bendOrigin + k;
        }
        static float bend(int id) noexcept
        {
            if (id == 1) return -1.f;
            if (id == 2) return 1.f;
            return isBend(id) ? (id - bendOrigin) * 0.001f : 0.f;
        }
        static float curve(float x, int shape = 0) noexcept
        {
            x = std::clamp(x, 0.0f, 1.0f);
            if (isBend(shape))
            {
                const int depth = std::abs(shape - bendOrigin);
                if (depth <= bendSteps)
                    return x + bend(shape) * (x * (1.f - x));

                // Extending the quadratic directly would overshoot. Blend
                // monotonic ramps instead, mirroring the upper bend.
                const bool upper = shape > bendOrigin;
                const float t = upper ? 1.f - x : x;
                const float weight = float(depth - bendSteps) / float(maxBendSteps - bendSteps);
                const float gain = (t * t) * ((1.f - weight) + weight * (t * t * t));
                return upper ? 1.f - gain : gain;
            }
            switch (std::clamp(shape, 0, 3))
            {
                case 1: return x * x;
                case 2: return 1.0f - (1.0f - x) * (1.0f - x);
                case 3: return x * x * (3.0f - 2.0f * x);
                default: return x;
            }
        }

        static float fade(int position, int length, int inLength, int outLength,
                          int inCurve = 0, int outCurve = 0) noexcept
        {
            float g = 1.0f;
            if (inLength > 0 && position < inLength)
                g *= curve(float(position) / float(std::max(1, inLength)), inCurve);
            const int outStart = std::max(0, length - outLength);
            if (outLength > 0 && position >= outStart)
            {
                const float x = float(position - outStart) / float(std::max(1, outLength));
                g *= curve(std::clamp(1.0f - x, 0.0f, 1.0f), outCurve);
            }
            return g;
        }

        // Ordinary clips retain equal-power pan. A baked stereo source already
        // contains that pan law, so its new center position must be unity.
        // Subsequent pan edits remain available using a stereo balance law.
        static void panGains(float pan, bool bakedStereo, float& left, float& right) noexcept
        {
            pan = std::clamp(pan, -1.0f, 1.0f);
            if (bakedStereo)
            {
                left = pan > 0.0f ? 1.0f - pan : 1.0f;
                right = pan < 0.0f ? 1.0f + pan : 1.0f;
                return;
            }
            constexpr float pi = 3.14159265358979323846f;
            const float angle = (pan + 1.0f) * 0.25f * pi;
            left = std::cos(angle);
            right = std::sin(angle);
        }

        // Exact same multiplication order for the modern identity realtime
        // path and offline Glue, avoiding a different rounding at the cut.
        static float mixIdentitySample(float sample, float gain, float pan, float fade) noexcept
        {
            return ((sample * gain) * pan) * fade;
        }

        static float initialGain(float target, bool bakedStereo,
                                 bool hasRenderedVocalSource = false) noexcept
        {
            // A tuned source can be split into independent clip IDs. A new
            // ID is not a volume change: ramping from zero would create a
            // gain hole at the cut. Explicit region fades still apply.
            return (bakedStereo || hasRenderedVocalSource) ? target : 0.0f;
        }

        static float smoothingCoefficient(double sampleRate) noexcept
        {
            return float(1.0 - std::exp(-1.0 / std::max(1.0, sampleRate * 0.010)));
        }

        static void gainRamp(float& last, float target, double sampleRate,
                             float* output, int count) noexcept
        {
            if (std::abs(last - target) > 0.0001f)
            {
                const auto coeff = smoothingCoefficient(sampleRate);
                for (int s = 0; s < count; ++s)
                {
                    last += (target - last) * coeff;
                    if (std::abs(last - target) < 0.0001f)
                    {
                        last = target;
                        std::fill(output + s, output + count, target);
                        break;
                    }
                    output[s] = last;
                }
            }
            else
            {
                last = target;
                std::fill(output, output + count, target);
            }
        }
    };
}

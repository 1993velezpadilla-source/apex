#pragma once
#include <algorithm>
#include <cmath>

namespace DAW::SoundEngine
{
    // Shared by realtime clip playback and offline consolidation. Keep the
    // multiplication order and ramp threshold identical to the engine.
    struct ApexClipGainFadeCore
    {
        static float curve(float x, int shape = 0) noexcept
        {
            x = std::clamp(x, 0.0f, 1.0f);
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

        // Exact stable-pan fast path: when the smoother has already reached
        // the target, repeated identical trigonometric calls are unnecessary.
        // Preserve the reference arithmetic on the first sample (including
        // signed zero), and retain the original loop for moving pan.
        static void panRamp(float& smoothed, float target, float coeff,
                            bool bakedStereo, float* left, float* right,
                            int count) noexcept
        {
            if (count <= 0) return;
            if (smoothed == target)
            {
                smoothed += (target - smoothed) * coeff;
                float l, r;
                panGains(smoothed, bakedStereo, l, r);
                std::fill_n(left, count, l);
                std::fill_n(right, count, r);
                return;
            }
            for (int s = 0; s < count; ++s)
            {
                smoothed += (target - smoothed) * coeff;
                panGains(smoothed, bakedStereo, left[s], right[s]);
            }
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

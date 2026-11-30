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

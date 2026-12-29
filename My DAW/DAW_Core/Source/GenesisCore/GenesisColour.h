#pragma once
#include "../UtilityCore/PluginDspPolicy.h"
#include <cmath>

namespace APEX::Genesis {

// A fixed-delay stereo colour path. Filter only the nonlinear residual so that
// the original mix keeps its top octave and zero Amount is exactly transparent.
class Colour
{
    struct Frame
    {
        float l = 0, r = 0;
        Frame operator+ (Frame x) const noexcept { return { l + x.l, r + x.r }; }
        Frame operator- (Frame x) const noexcept { return { l - x.l, r - x.r }; }
        Frame operator* (float x) const noexcept { return { l * x, r * x }; }
    };

    template<int Size>
    struct Delay
    {
        Frame data[Size] {};
        int cursor = 0;
        Frame tick (Frame x) noexcept
        {
            const auto y = data[cursor];
            data[cursor] = x;
            if (++cursor == Size) cursor = 0;
            return y;
        }
    };

    // For length 4N + 1, the even polyphase branch has only one nonzero
    // coefficient (0.5). Store a mirrored ring for the odd, symmetric branch.
    template<int N>
    struct HalfBand
    {
       #if APEX_DSP_OPTIMIZED && (defined(__clang__) || defined(__GNUC__)) && (defined(__aarch64__) || defined(__SSE2__))
        // The return FIR uses the previous transform. Interleave both
        // independent stereo histories in one mirrored ring. Each lane
        // preserves the original tap order.
        using Quad = float __attribute__((vector_size(16)));
        Quad history[4*N] {};
        Frame previous;
        int cursor = 0;
        Delay<N> even;

        template<typename Transform>
        Frame process (Frame x, const float (&coeffs)[N], Transform transform) noexcept
        {
            if (--cursor < 0) cursor = 2*N-1;
            history[cursor] = history[cursor+2*N] = Quad {x.l,x.r,previous.l,previous.r};
            const auto* head = history + cursor;
            Quad sum {};
            for (int k = 0; k < N; ++k)
            {
                const Quad pair = (head[k] + head[2*N-1-k]) * coeffs[k];
                sum = sum + pair;
            }
            const auto first = transform(Frame{head[N][0],head[N][1]});
            previous = transform(Frame{sum[0]*2.0f,sum[1]*2.0f});
            return even.tick(first)*0.5f + Frame{sum[2],sum[3]};
        }
       #else
        struct History
        {
            Frame data[4 * N] {};
            int cursor = 0;
            void push (Frame x) noexcept
            {
                if (--cursor < 0) cursor = 2 * N - 1;
                data[cursor] = data[cursor + 2 * N] = x;
            }
            Frame filter (const float (&coeffs)[N]) const noexcept
            {
                Frame sum {};
                const Frame* head = data + cursor;
                for (int k = 0; k < N; ++k)
                    sum = sum + (head[k] + head[2 * N - 1 - k]) * coeffs[k];
                return sum;
            }
        };
        History up, down;
        Delay<N> even;

        template<typename Transform>
        Frame process (Frame x, const float (&coeffs)[N], Transform transform) noexcept
        {
            up.push(x);
            const auto first = transform(up.data[up.cursor + N]);
            const auto second = transform(up.filter(coeffs) * 2.0f);
            const auto y = even.tick(first) * 0.5f + down.filter(coeffs);
            down.push(second);
            return y;
        }
       #endif
    };

    // Linear-phase minimax half-band prototypes, with odd-tap sums
    // normalised to 0.5. Passband edges in cycles per high-rate sample
    // are 0.222, 0.140 and 0.090 respectively.
    inline static constexpr float fir2[] {
        -1.620987621e-4f, 2.589306348e-4f, -4.564804712e-4f, 7.440325535e-4f,
        -1.146671645e-3f, 1.693499395e-3f, -2.418236106e-3f, 3.360353203e-3f,
        -4.566976780e-3f, 6.096410092e-3f, -8.024218418e-3f, 1.045421670e-2f,
        -1.353888689e-2f, 1.751917798e-2f, -2.280835710e-2f, 3.018807608e-2f,
        -4.134080256e-2f, 6.065976159e-2f, -1.042972058e-1f, 3.177854763e-1f
    };
    inline static constexpr float fir4[] {
        -5.531747588e-4f, 3.346979597e-3f, -1.197641270e-2f,
         3.313820537e-2f, -8.436803469e-2f, 3.104124372e-1f
    };
    inline static constexpr float fir8[] {
        -2.157888241e-3f, 1.588494710e-2f, -6.614523378e-2f, 3.024181749e-1f
    };

    // Round-trip delays at the host rate are 40 + 6 + 2 samples.
    static constexpr int totalDelay = 48;
    struct Path
    {
        HalfBand<20> stage2;
        HalfBand<6> stage4;
        HalfBand<4> stage8;
        Delay<totalDelay> pad1;
        Delay<8> pad2;
        Delay<2> pad4;
        int mode = -1;

        Frame step (Frame input, float drive) noexcept
        {
            const auto residual = [drive] (Frame x) noexcept {
                const float a = x.l * drive, b = x.r * drive;
                return Frame { x.l / std::sqrt(1.0f + a * a) - x.l,
                               x.r / std::sqrt(1.0f + b * b) - x.r };
            };
            if (mode == 0) return pad1.tick(residual(input));
            if (mode == 1) return pad2.tick(stage2.process(input, fir2, residual));
            if (mode == 2)
                return pad4.tick(stage2.process(input, fir2, [&] (Frame x) noexcept {
                    return stage4.process(x, fir4, residual);
                }));
            return stage2.process(input, fir2, [&] (Frame x) noexcept {
                return stage4.process(x, fir4, [&] (Frame y) noexcept {
                    return stage8.process(y, fir8, residual);
                });
            });
        }
    };

    Delay<totalDelay> dry;
    Path paths[2];
    int active = 0, transition = 0;

public:
    static constexpr int latency() noexcept { return totalDelay; }
    void reset() noexcept { *this = Colour {}; }

    // Caller supplies smoothed Amount in [0,2]. Only a mode transition runs
    // two paths. Flush the dormant history before starting a linear fade.
    void process (float& l, float& r, float amount, int oversamplingIndex) noexcept
    {
        const int mode = oversamplingIndex < 0 ? 0 : oversamplingIndex > 3 ? 3 : oversamplingIndex;
        auto& current = paths[active];
        auto& next = paths[1 - active];
        if (current.mode < 0) current.mode = mode;
        constexpr int warmup = 2 * totalDelay + 1;
        constexpr int fade = 480;
        if (transition == 0 && mode != current.mode)
        {
            next.mode = mode;
            transition = warmup + fade;
        }
        const Frame x { l, r };
        const auto direct = dry.tick(x);
        const float drive = 0.55f + 0.55f * amount;
        auto delta = current.step(x, drive);
        if (transition > 0)
        {
            const auto other = next.step(x, drive);
            if (--transition < fade)
                delta = delta + (other - delta) * (1.0f - float(transition) / float(fade));
            if (transition == 0) active = 1 - active;
        }
        const auto y = amount > 0.0f ? direct + delta * (0.2f * amount) : direct;
        l = y.l;
        r = y.r;
    }
};
} // namespace APEX::Genesis

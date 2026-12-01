#pragma once
#include <array>
#include <cmath>
#include <complex>

namespace APEX::ParametricEQ::Experimental
{
// Original elliptic IIR candidate: 14th order, 0.1 dB ripple, 100 dB rejection.
// Analog prototype poles/zeros generated with scipy.signal.ellipap(14, 0.1, 100).
// Not a reference algorithm or a certified production filter.
struct BrickwallSection { double b0, b1, b2, a1, a2; };
using BrickwallCascade = std::array<BrickwallSection, 7>;
inline bool designBrickwall (bool highPass, double sampleRate, double cutoff,
                             BrickwallCascade& out) noexcept
{
    if (! std::isfinite (sampleRate) || ! std::isfinite (cutoff)
        || sampleRate <= 0 || cutoff < 5 || cutoff >= 0.49 * sampleRate)
        return false;
    constexpr std::array<double, 7> re {{ -0.2831481501537056, -0.22530962995614856,
        -0.14969062525098523, -0.08803808066240473, -0.04741421794380773,
        -0.02264335427574338, -0.00664029718947031 }};
    constexpr std::array<double, 7> im {{ 0.18484159643167722, 0.5095477024891554,
        0.7372998101053855, 0.8745072877419163, 0.9498276466055049,
        0.9879191467341536, 1.0036615093258918 }};
    constexpr std::array<double, 7> zi {{ 6.277428317004057, 2.244163923169759,
        1.521196777722066, 1.2622671626310698, 1.1502559285005056,
        1.0996457586234443, 1.0797579028018294 }};
    const double t = std::tan (3.14159265358979323846 * cutoff / sampleRate);
    const double anchor = highPass ? -1.0 : 1.0;
    BrickwallCascade next {};
    for (std::size_t i = 0; i < next.size(); ++i)
    {
        std::complex<double> p { re[i], im[i] }, z { 0.0, zi[i] };
        if (highPass) { p = 1.0 / p; z = 1.0 / z; }
        p = (1.0 + t * p) / (1.0 - t * p);
        z = (1.0 + t * z) / (1.0 - t * z);
        if (! (std::norm (p) < 1.0)) return false;
        const double gain = std::norm (anchor - p) / std::norm (anchor - z);
        if (! std::isfinite (gain)) return false;
        next[i] = { gain, -2.0 * gain * z.real(), gain * std::norm (z),
                    -2.0 * p.real(), std::norm (p) };
    }
    out = next;
    return true;
}
}

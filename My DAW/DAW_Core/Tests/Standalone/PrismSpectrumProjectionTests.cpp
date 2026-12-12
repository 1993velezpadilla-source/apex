#include "../../Source/ParametricEQUI/PrismSpectrumProjection.h"
#include <array>
#include <cstdlib>
#include <iostream>

int main()
{
    APEX::ParametricEQ::PrismSpectrumProjection projection;
    constexpr int bins = 2049;
    std::array<float, bins> power;
    for (int width : {320, 393, 600, 852, 1920})
        for (float rate : {44100.f, 48000.f, 96000.f})
            for (double bandwidth : {1.0 / 36, 1.0 / 18, 1.0 / 9})
            {
                projection.configure (width, rate / 4096, bins, bandwidth);
                power.fill (0.01f);
                for (int i = 0; i < projection.size(); ++i)
                    if (std::abs (projection.db (i, power.data()) + 20) > 0.001f
                        || (i > 0 && projection.x (i) <= projection.x (i - 1)))
                        return EXIT_FAILURE;
                const double limit = std::min (30000.0, rate / 2.0);
                const double end = width * std::log (limit / 20.0) / std::log (1500.0);
                if (std::abs (projection.x (projection.size() - 1) - end) > 0.001)
                    return EXIT_FAILURE;
                power.fill (1.e-12f);
                power[96] = 1;
                float maximum = -140, position = 0;
                for (int i = 0; i < projection.size(); ++i)
                {
                    const float db = projection.db (i, power.data());
                    if (db > maximum) { maximum = db; position = projection.x (i); }
                }
                const double expected = width * std::log (96 * rate / 4096 / 20.0) / std::log (1500.0);
                if (std::abs (position - expected) > width * 0.002 + 3 || maximum < -30)
                    return EXIT_FAILURE;
            }
    std::cout << "Prism spectrum projection passed 45 viewport, rate and smoothing combinations\n";
}

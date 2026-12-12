#pragma once
#include <algorithm>
#include <cmath>
#include <vector>

namespace APEX::ParametricEQ
{
// GUI-thread cache. All display columns and both traces share the same
// Gaussian weights until the frequency axis or smoothing bandwidth changes.
class PrismSpectrumProjection
{
public:
    void configure (int width, float binHz, int bins, double octaves)
    {
        if (width_ == width && binHz_ == binHz && bins_ == bins && octaves_ == octaves)
            return;
        width_ = width;
        binHz_ = binHz;
        bins_ = bins;
        octaves_ = octaves;
        const double highest = std::clamp (double (binHz) * (bins - 1), 20.0, 30000.0);
        const double span = std::log (highest / 20.0);
        const double sigma = octaves * std::log (2.0);
        const int intervals = std::clamp (width / 2, 80, 720);
        columns.clear();
        weights.clear();
        for (int i = 0; i <= intervals; ++i)
        {
            const double u = double (i) / intervals;
            const double centre = 20.0 * std::exp (u * span) / binHz;
            const int first = std::clamp (int (std::floor (centre * std::exp (-2.5 * sigma))), 1, bins - 1);
            const int last = std::clamp (int (std::ceil (centre * std::exp (2.5 * sigma))), first, bins - 1);
            Column c { float (u * span / std::log (1500.0) * width), first, int (weights.size()), last - first + 1 };
            double total = 0;
            for (int bin = first; bin <= last; ++bin)
            {
                const double d = std::log (bin / centre) / sigma;
                const double weight = std::exp (-0.5 * d * d);
                weights.push_back (float (weight));
                total += weight;
            }
            if (total < 1.e-8)
            {
                weights.resize (c.offset);
                c.first = std::clamp (int (std::round (centre)), 1, bins - 1);
                c.count = 1;
                weights.push_back (1.0f);
            }
            else
                for (int j = 0; j < c.count; ++j) weights[c.offset + j] /= float (total);
            columns.push_back (c);
        }
    }

    int size() const noexcept { return int (columns.size()); }
    float x (int i) const noexcept { return columns[i].x; }
    float db (int i, const float* power) const noexcept
    {
        const auto& c = columns[i];
        float sum = 0;
        for (int j = 0; j < c.count; ++j)
            sum += power[c.first + j] * weights[c.offset + j];
        return 10.0f * std::log10 (std::max (1.e-14f, sum));
    }
private:
    struct Column { float x; int first, offset, count; };
    std::vector<Column> columns;
    std::vector<float> weights;
    int width_ = -1, bins_ = 0;
    float binHz_ = 0;
    double octaves_ = 0;
};
}

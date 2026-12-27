#pragma once
#include "../ParametricEQCore/ParametricEQResponseCore.h"

namespace APEX::ParametricEQ
{
// Editor-owned, exact transfer samples. A node drag changes its own filter
// and up to five abscissae shared by every band. Match the sorted grids by
// frequency so a moved shoulder never reuses the previous column's value.
class PrismResponseCache final
{
public:
    static constexpr int maxPoints = 510 + 5 * kMaxBands;
    using Grid = std::array<double, maxPoints>;
    using Bands = std::array<BandSettings, kMaxBands>;

    bool matches (DesignMode mode, double rate) const noexcept
    {
        return mode == mode_ && rate == rate_;
    }

    static bool sameBand (const BandSettings& a, const BandSettings& b) noexcept
    {
        return a.enabled == b.enabled && a.bypassed == b.bypassed
            && a.shape == b.shape && a.placement == b.placement
            && a.frequencyHz == b.frequencyHz && a.gainDb == b.gainDb
            && a.q == b.q && a.slopeDbPerOctave == b.slopeDbPerOctave;
    }

    void update (const Bands& bands, DesignMode mode, double rate,
                 const Grid& hz, int count) noexcept
    {
        count = std::clamp (count, 0, maxPoints);
        const int previous = matches (mode, rate) ? count_ : 0;
        // Build the lookup lazily. Single-band changes and complete
        // preset changes need no column matching or temporary copies.
        std::array<int, maxPoints> reuse;
        bool mapped = false;
        bool sameGrid = false;
        Grid scratch;
        for (int b = 0; b < kMaxBands; ++b)
        {
            const auto& band = bands[b];
            if (! band.enabled || band.bypassed) continue;
            const bool valid = previous > 0 && sameBand (bands_[b], band);
            if (valid && ! mapped)
            {
                sameGrid = previous == count && std::equal (hz.begin(), hz.begin() + count, hz_.begin());
                int old = 0;
                for (int i = 0; ! sameGrid && i < count; ++i)
                {
                    while (old < previous && hz_[old] < hz[i]) ++old;
                    reuse[i] = old < previous && hz_[old] == hz[i] ? old : -1;
                }
                mapped = true;
            }
            if (valid && sameGrid) continue;
            const auto filter = ResponseCore::prepareBandResponse (band, mode, rate);
            auto& values = db_[b];
            auto& output = valid ? scratch : values;
            for (int i = 0; i < count; ++i)
            {
                if (valid && reuse[i] >= 0)
                    output[i] = values[reuse[i]];
                else
                {
                    const double amp = std::abs (filter.response (hz[i], rate));
                    output[i] = 20.0 * std::log10 (std::max (1.e-8, amp));
                }
            }
            if (valid) std::copy_n (scratch.begin(), count, values.begin());
        }
        std::copy_n (hz.begin(), count, hz_.begin());
        count_ = count;
        mode_ = mode;
        rate_ = rate;
        bands_ = bands;
    }

    // Only active rows are queried by the painter.
    double db (int band, int point) const noexcept { return db_[band][point]; }

private:
    std::array<Grid, kMaxBands> db_ {};
    Grid hz_ {};
    Bands bands_ {};
    int count_ = 0;
    double rate_ = 0;
    DesignMode mode_ = DesignMode::Realtime;
};
}

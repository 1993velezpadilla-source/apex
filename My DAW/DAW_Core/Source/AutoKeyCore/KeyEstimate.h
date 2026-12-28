#pragma once
#include <algorithm>
#include <array>
#include <cmath>

namespace APEX::AutoKey {
// Accumulate pitch-class energy from prominent, interpolated spectral peaks.
// Results 0..11 are major, 12..23 minor, -1 means insufficient tonal evidence.
class KeyEstimate {
public:
    void addSpectrum(const float* db, int bins, float binHz, float lowHz = 60.f, float highHz = 2200.f) {
        if (!(binHz > 0) || bins < 3) return;
        const int end = std::min(bins - 1, int(highHz / binHz));
        const int start = std::max(1, int(lowHz / binHz));
        if (start >= end) return;
        const float loudest = *std::max_element(db + start, db + end);
        if (!(loudest > -68)) return;
        std::array<double,12> frame{};
        for (int i = start; i < end; ++i) {
            if (db[i] < loudest - 24 || db[i] <= db[i-1] || db[i] <= db[i+1]) continue;
            const float offset = .5f * (db[i-1] - db[i+1]) / (db[i-1] - 2*db[i] + db[i+1]);
            const double pitch = 69 + 12 * std::log2((i + offset) * binHz / 440.);
            if (!std::isfinite(pitch)) continue;
            const int note = int(std::lround(pitch));
            if (note < 0 || std::abs(pitch - note) > .44) continue;
            frame[size_t(note % 12)] += std::pow(10., (db[i] - loudest) / 20.);
        }
        double total = 0;
        for (double v : frame) total += v;
        if (total <= 0) return;
        for (size_t i = 0; i < 12; ++i) energy[i] += frame[i] / total;
        ++frames;
    }
    int result() const {
        if (frames < 96) return -1;
        const double mean = frames / 12.;
        const auto tones=std::count_if(energy.begin(),energy.end(),[mean](double x){return x>.4*mean;});
        if (tones<3) return -1;
        // A repeating three-note major or minor chord can carry reliable tonal
        // evidence in sparse beats. Other three-note collections remain ambiguous.
        if (tones==3) {
            int triad=-1;
            for (int root=0;root<12;++root) {
                const auto fifth=energy[(root+7)%12];
                const auto minor=energy[(root+3)%12], major=energy[(root+4)%12];
                const auto third=std::max(major,minor);
                if (energy[root]<=.4*mean || fifth<=.4*mean || third<=.4*mean) continue;
                triad=root+(minor>major?12:0);
                // For an isolated, balanced triad the general key profiles can tie
                // with a relative key. Require strong support for all three notes.
                if (energy[root]+third+fifth>.94*frames && std::min({energy[root],third,fifth})>.15*frames)
                    return triad;
            }
            if (triad<0) return -1;
        }
        constexpr double profiles[2][12] = {
            {6.35,2.23,3.48,2.33,4.38,4.09,2.52,5.19,2.39,3.66,2.29,2.88},
            {6.33,2.68,3.52,5.38,2.60,3.53,2.54,4.75,3.98,2.69,3.34,3.17}};
        double best = -2, next = -2;
        int winner = -1;
        for (int mode = 0; mode < 2; ++mode) {
            double average = 0;
            for (double p : profiles[mode]) average += p / 12;
            double yy = 0;
            for (double value : profiles[mode]) {
                const double y = value - average;
                yy += y*y;
            }
            for (int root = 0; root < 12; ++root) {
                double xy = 0, xx = 0;
                for (int i = 0; i < 12; ++i) {
                    const double x = energy[size_t((root+i)%12)] - mean, y = profiles[mode][i] - average;
                    xy += x*y; xx += x*x;
                }
                const double score = xy / std::sqrt(std::max(1.e-12,xx*yy));
                if (score > best) { next = best; best = score; winner = root + 12*mode; }
                else next = std::max(next, score);
            }
        }
        return best > .56 && best-next > .045 ? winner : -1;
    }
    std::array<double,12> energy{};
    int frames = 0;
};
}

#pragma once
#include "../UtilityCore/PluginDspPolicy.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace APEX::AutoKey {
// 10 ms positive energy changes. Only the linear envelope pass touches PCM;
// correlation runs on the analysis worker or editor timer.
class BeatEstimate {
public:
    void push(const float* left, const float* right, int count, double sampleRate) {
        if (!(sampleRate >= 1000)) return;
        const int hop = std::max(1, int(std::lround(sampleRate / 100)));
        binsPerSecond = sampleRate / hop;
        for (int i = 0; i < count; ++i) {
            energy += left[i]*left[i] + right[i]*right[i];
            if (++samples < hop) continue;
            const double level = std::log1p(100 * std::sqrt(energy / (2 * samples)));
            envelope[written % envelope.size()] = std::max(0.0, level - previous);
            ++written;
            previous = level;
            samples = 0;
            energy = 0;
        }
    }
    int bins() const { return written; }
    double result() const {
        const int n = std::min(written, int(envelope.size()));
        if (n < 550) return 0;
        auto raw = [&](int i) { return envelope[(written - n + i) % envelope.size()]; };
        std::array<float,2400> smoothed{};
        for (int i=1;i<n-1;++i) smoothed[i]=raw(i-1)+2*raw(i)+raw(i+1);
        std::array<double, 130> score{};
       #if APEX_DSP_OPTIMIZED
        // Work on four adjacent lags together. Each dot product and
        // sum of squares still accumulates samples in the original order.
        // The reference energy always starts at index zero, so each
        // shorter lag needs just one more term of the same prefix.
        double prefix = 0;
        int covered = 0;
        for (int high = 125; high >= 25; high -= 4) {
            double cross[4]{}, energyX[4]{};
            for (int i = 0; i < n-high; ++i) {
                const double y = smoothed[i];
                for (int k = 0; k < 4; ++k) {
                    const double x = smoothed[i+high-k];
                    cross[k] += x*y; energyX[k] += x*x;
                }
            }
            for (int k = 0; k < 4 && high-k >= 25; ++k) {
                const int lag = high-k;
                while (covered < n-lag) {
                    const double y = smoothed[covered++];
                    prefix += y*y;
                }
                for (int i=n-high; i<n-lag; ++i) {
                    const double x = smoothed[i+lag], y = smoothed[i];
                    cross[k] += x*y; energyX[k] += x*x;
                }
                score[lag] = cross[k] / std::sqrt(std::max(1.e-12, energyX[k]*prefix));
            }
        }
       #else
        for (int lag = 25; lag <= 125; ++lag) {
            double cross = 0, a = 0, b = 0;
            for (int i = lag; i < n; ++i) {
                const double x = smoothed[i], y = smoothed[i-lag];
                cross += x*y; a += x*x; b += y*y;
            }
            score[lag] = cross / std::sqrt(std::max(1.e-12, a*b));
        }
       #endif
        int best = 0; double strength = .16;
        for (int i = 26; i < 125; ++i) {
            if (score[i] <= score[i-1] || score[i] < score[i+1]) continue;
            const double bpm = 60*binsPerSecond/i;
            // A pulse also correlates at twice and three times its period.
            // Prefer its fundamental when peaks have comparable strength.
            const double weighted = score[i] * (1.0 - .05*std::abs(std::log2(bpm/112.0))) - .0006*i;
            if (weighted > strength) { strength = weighted; best = i; }
        }
        if (!best) return 0;
        const double l=score[best-1], c=score[best], r=score[best+1];
        const double offset = .5*(l-r)/(l+r-2*c);
        return std::round(60*binsPerSecond/(best+offset));
    }
private:
    std::array<float, 2400> envelope{};
    int written=0, samples=0;
    double previous=0, energy=0, binsPerSecond=100;
};
}

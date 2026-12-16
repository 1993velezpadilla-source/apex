#pragma once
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
        for (int lag = 25; lag <= 125; ++lag) {
            double cross = 0, a = 0, b = 0;
            for (int i = lag; i < n; ++i) {
                const double x = smoothed[i], y = smoothed[i-lag];
                cross += x*y; a += x*x; b += y*y;
            }
            score[lag] = cross / std::sqrt(std::max(1.e-12, a*b));
        }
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

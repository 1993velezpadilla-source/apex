#include "PitchDetector.h"
#include "FormantEnvelope.h"
#include <chrono>
#include <vector>
// Frozen independent previous autocorrelation implementation, test only.
namespace baseline {
struct PitchEstimate { bool voiced; double hz; double confidence; };
class PitchDetector {
    static constexpr int maxLag = 2048;
    std::array<double, maxLag + 2> corr{};
public:
    // Frame-based normalized autocorrelation. No heap allocation, no host calls.
    // One instance per processing stream; not safe for concurrent calls.
    PitchEstimate analyze(const float* x, int n, double sr, double low = 55, double high = 1000) noexcept {
        constexpr PitchEstimate invalid{false, 0, 0};
        if (!x || n < 32 || n > 8192 || !std::isfinite(sr) || sr < 8000 || sr > 96000 ||
            !std::isfinite(low) || !std::isfinite(high) || low < 40 || high <= low || high > sr / 4) return invalid;
        const int lo = std::max(2, static_cast<int>(std::floor(sr / high)));
        const int hi = static_cast<int>(std::ceil(sr / low));
        if (hi > maxLag || hi <= lo || n < 2 * hi + 2) return invalid;
        const int span = n - hi - 1;
        double sx = 0, xx = 0;
        for (int i = 0; i < n; ++i) {
            if (!std::isfinite(x[i])) return invalid;
            if (i < span) { sx += x[i]; xx += double(x[i]) * x[i]; }
        }
        const double vx = xx - sx * sx / span;
        if (vx <= span * 1e-10) return invalid;
        for (int lag = lo - 1; lag <= hi + 1; ++lag) {
            double sy = 0, yy = 0, xy = 0;
            for (int i = 0; i < span; ++i) {
                const double a = x[i], b = x[i + lag];
                sy += b; yy += b * b; xy += a * b;
            }
            const double vy = yy - sy * sy / span;
            corr[lag] = vy > span * 1e-10 ? std::clamp((xy - sx * sy / span) / std::sqrt(vx * vy), -1.0, 1.0) : 0;
        }
        double best = 0;
        for (int lag = lo; lag <= hi; ++lag)
            if (corr[lag] >= corr[lag - 1] && corr[lag] >= corr[lag + 1]) best = std::max(best, corr[lag]);
        if (best < 0.8) return invalid;
        for (int lag = lo; lag <= hi; ++lag) {
            const double a = corr[lag - 1], b = corr[lag], c = corr[lag + 1];
            if (b < 0.95 * best || b < a || b < c) continue;
            const double d = a - 2 * b + c;
            const double offset = d < -1e-12 ? std::clamp(0.5 * (a - c) / d, -0.5, 0.5) : 0;
            const double hz = sr / (lag + offset);
            if (hz >= low * 0.995 && hz <= high * 1.005) return {true, hz, b};
        }
        return invalid;
    }
};
}


int main(){
    constexpr double pi=3.14159265358979323846;
    unsigned checks=0,failures=0; double worst=0,conf=0;
    auto check=[&](bool ok){++checks;if(!ok)++failures;};
    apex::v3::PitchDetector optimized;baseline::PitchDetector reference;
    using Clock=std::chrono::steady_clock;
    double oldMs=0,newMs=0;
    std::array<float,4096> frame{};
    std::uint32_t rng=1234567;
    for(double sr:{16000.,44100.,48000.,96000.}){
        for(double hz:{55.,73.,110.,187.,220.,437.,659.,999.}){
            for(int shape=0;shape<6;++shape){
                for(unsigned i=0;i<frame.size();++i){
                    double p=2*pi*hz*i/sr;
                    rng=rng*1664525U+1013904223U;
                    const double noise=double(rng)/4294967296.-0.5;
                    double x=0.4*std::sin(p);
                    if(shape==1)x+=0.25*std::sin(2*p);
                    if(shape==2)x+=0.08*noise;
                    if(shape==3)x*=double(i)/frame.size();
                    if(shape==4)x=0.4*noise;
                    if(shape==5)x=0.1+0.0001*x;
                    frame[i]=float(x);
                }
                auto t0=Clock::now();auto a=reference.analyze(frame.data(),int(frame.size()),sr);auto t1=Clock::now();
                auto b=optimized.analyze(frame.data(),int(frame.size()),sr);auto t2=Clock::now();
                oldMs+=std::chrono::duration<double,std::milli>(t1-t0).count();
                newMs+=std::chrono::duration<double,std::milli>(t2-t1).count();
                check(a.voiced==b.voiced);
                if(a.voiced&&b.voiced){
                    const double cents=std::abs(1200*std::log2(a.hz/b.hz));
                    worst=std::max(worst,cents);
                    conf=std::max(conf,std::abs(a.confidence-b.confidence));
                    check(cents<0.01);check(std::abs(a.confidence-b.confidence)<0.00001);
                }
            }
        }
    }
    std::printf("%u checks; %u failures; max detector parity error %.9f cents; max confidence difference %.9g; baseline %.3f ms, optimized %.3f ms, speedup %.3fx\n",checks,failures,worst,conf,oldMs,newMs,oldMs/newMs);
    return failures!=0;
}

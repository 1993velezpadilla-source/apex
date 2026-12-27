#pragma once
// APEX V3 independent experimental frame detector; no vendor implementation.
// Standalone: c++ -std=c++17 -O2 -Wall -Wextra -Werror PitchDetector.cpp -o pitch && ./pitch
#include <array>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <limits>
#if (defined(__GNUC__) || defined(__clang__)) && defined(__aarch64__) && defined(__ARM_NEON)
#include <arm_neon.h>
#elif (defined(__GNUC__) || defined(__clang__)) && defined(__SSE2__)
#include <emmintrin.h>
#endif

namespace apex::v3 {
struct PitchEstimate { bool voiced; double hz; double confidence; };
class PitchDetector {
    static constexpr int maxLag = 2048;
    std::array<double, maxLag + 2> corr{};
    static constexpr int fftCapacity=8192;
    std::array<double,fftCapacity> real{}, imag{};
    // Unit roots depend only on butterfly width. One immutable table for
    // every track and rate, ordered by stage to allow contiguous SIMD loads.
    // No function-local static guard or trigonometry in the processing loop.
    struct Roots {
        std::array<double,fftCapacity> re, im;
        Roots() noexcept {
            for(int half=1;half<fftCapacity;half*=2){
                for(int j=0;j<half;++j){
                    const double angle=-6.2831853071795864769*j/(2*half);
                    re[half+j]=std::cos(angle);
                    im[half+j]=std::sin(angle);
                }
            }
        }
    };
    inline static const Roots roots{};
    int planned=0;
    bool fftEnabled=true;
    static int transformSize(int n) noexcept {
        int size=1;
        // Only lags up to n - span are used. For this prefix window,
        // the last sample in each dot product is still inside the frame.
        while(size<n)size*=2;
        return size;
    }
    // Forward DIF leaves frequencies in bit-reversed order. Inverse DIT
    // consumes that order directly, avoiding two full permutation passes.
    // Width two has a unit twiddle for every pair, in both directions.
    void pairs() noexcept {
        for(int i=0;i<planned;i+=2){
            const double ar=real[i],ai=imag[i],br=real[i+1],bi=imag[i+1];
            real[i]=ar+br;imag[i]=ai+bi;
            real[i+1]=ar-br;imag[i+1]=ai-bi;
        }
    }
    // Fixed pairs of independent butterflies. Each transforms disjoint
    // real and imaginary double lanes, with no casts or alignment assumptions.
    #if (defined(__GNUC__) || defined(__clang__)) && (defined(__SSE2__) || defined(__aarch64__))
    using Batch = double __attribute__((vector_size(16)));
    #else
    using Batch = double;
    #endif
    // Widths are powers of two >= 4. Every half-stage has an even
    // lane count, including the two butterflies at width 4.
    static constexpr int lanes = sizeof(Batch)/sizeof(double);
    static_assert(lanes==1 || lanes==2);
    static Batch load(const double* source) noexcept {
        Batch v;
        std::memcpy(&v,source,sizeof(v));return v;
    }
    static void store(double* dest,Batch value) noexcept {
        std::memcpy(dest,&value,sizeof(value));
    }
    struct ComplexBatch { Batch r,i; };
    ComplexBatch get(int k) const noexcept { return {load(&real[k]),load(&imag[k])}; }
    void put(int k,ComplexBatch z) noexcept {store(&real[k],z.r);store(&imag[k],z.i);}
    template<bool inverseTransform>
    static void butterfly(ComplexBatch& a,ComplexBatch& b,int k) noexcept {
        const Batch ar=a.r,ai=a.i,br=b.r,bi=b.i;
        const Batch wr=load(&roots.re[k]),wi=load(&roots.im[k]);
        if constexpr(inverseTransform){
            const Batch tr=br*wr+bi*wi,ti=bi*wr-br*wi;
            a={ar+tr,ai+ti};b={ar-tr,ai-ti};
        } else {
            const Batch dr=ar-br,di=ai-bi;
            a={ar+br,ai+bi};b={dr*wr-di*wi,dr*wi+di*wr};
        }
    }
    // Two adjacent radix-two stages in a single sweep. The four
    // branches stay in registers between stages, preserving the same
    // twiddles and operation order, including at quarter turns.
    template<bool inverseTransform>
    void twoStages(int width) noexcept {
        const int q=width/4;
        for(int base=0;base<planned;base+=width){
            for(int j=0;j<q;j+=lanes){
                const int k=base+j;
                auto a=get(k),b=get(k+q),c=get(k+2*q),d=get(k+3*q);
                if constexpr(inverseTransform){
                    butterfly<true>(a,b,q+j);
                    butterfly<true>(c,d,q+j);
                    butterfly<true>(a,c,2*q+j);
                    butterfly<true>(b,d,3*q+j);
                } else {
                    butterfly<false>(a,c,2*q+j);
                    butterfly<false>(b,d,3*q+j);
                    butterfly<false>(a,b,q+j);
                    butterfly<false>(c,d,q+j);
                }
                put(k,a);put(k+q,b);put(k+2*q,c);put(k+3*q,d);
            }
        }
    }
    template<bool inverseTransform>
    void stage(int width) noexcept {
        const int half=width/2;
        for(int base=0;base<planned;base+=width){
            for(int j=0;j<half;j+=lanes){
                const int k=base+j;
                auto a=get(k),b=get(k+half);
                butterfly<inverseTransform>(a,b,half+j);
                put(k,a);put(k+half,b);
            }
        }
    }
    void forward() noexcept {
        if(liteSchedule()){
            int width=planned;
            for(;width>=32;width/=4)twoStages<false>(width);
            if(width==16){twoStages<false>(16);stage<false>(4);}
            else twoStages<false>(8);
        } else {
            for(int width=planned;width>=4;width/=2)stage<false>(width);
        }
        pairs();
    }
    void inverse() noexcept {
        const int n=planned;
        pairs();
        if(liteSchedule()){
            twoStages<true>(8);
            int width=32;
            for(;width<n;width*=4)twoStages<true>(width);
            if(width==n)stage<true>(n/2);
        } else {
            for(int width=4;width<n;width*=2)stage<true>(width);
        }
        // The last DIT stage only feeds real[lo-1..hi+1]. analyze()
        // guarantees hi+1 <= frame length/2 <= n/2, including equality.
        const int half=n/2;
        const double edge=real[0]-(real[half]*roots.re[half]+imag[half]*roots.im[half]);
        for(int j=0;j<half;++j){
            const int b=j+half;
            real[j]+=real[b]*roots.re[b]+imag[b]*roots.im[b];
        }
        real[half]=edge;
        // Scaling is deferred to the requested real correlation lags.
    }
    void correlate(const float* x,int n,int span,double mean) noexcept {
        if(planned<n||planned/2>=n)planned=transformSize(n);
        for(int i=0;i<span;++i)real[i]=imag[i]=double(x[i])-mean;
        for(int i=span;i<n;++i)real[i]=double(x[i])-mean;
        std::fill(real.begin()+n,real.begin()+planned,0.);
        std::fill(imag.begin()+span,imag.begin()+planned,0.);
        forward();
        // Recover two real spectra from the packed complex transform.
        // Each conjugate pair is visited once, including DC and Nyquist.
        const auto product=[&](int i,int j) noexcept {
            const double zr=real[i],zi=imag[i],mr=real[j],mi=imag[j];
            const double ar=.5*(zr+mr),ai=.5*(zi-mi);
            const double br=.5*(zi+mi),bi=.5*(mr-zr);
            const double pr=ar*br+ai*bi,pi=ai*br-ar*bi;
            real[i]=pr;imag[i]=pi;
            real[j]=pr;imag[j]=-pi;
        };
        product(0,0);
        product(1,1);
        // For frequency k and -k, only the bits above the least
        // significant set bit differ. In bit-reversed storage, this
        // mirrors indices within each [base, 2*base) power-of-two band.
        for(int base=2;base<planned;base*=2){
            for(int i=base;i<base+base/2;++i)product(i,3*base-1-i);
        }
        inverse();
    }
public:
#if defined(APEX_VOCAL_REST_TEST)
    bool forceReference=false;
#endif
    bool liteSchedule() const noexcept {
#if defined(APEX_LITE) && APEX_LITE
    #if defined(APEX_VOCAL_REST_TEST)
        return !forceReference;
    #else
        return true;
    #endif
#else
        return false;
#endif
    }
    PitchDetector() noexcept = default;
    explicit PitchDetector(bool enableFFT) noexcept : fftEnabled(enableFFT) {}
    // Cache the initial transform size off the audio thread.
    void prepare(int n) noexcept {
        if(n>=32&&n<=8192)planned=transformSize(n);
    }
    // Frame-based normalized autocorrelation. No heap allocation, no host calls.
    // One instance per processing stream; not safe for concurrent calls.
    PitchEstimate analyze(const float* x, int n, double sr, double low = 55, double high = 1000, bool octaveGuard = false, double octaveMargin = .004, bool adaptiveFFT = false, double minPeriodicity = 0.8) noexcept {
        constexpr PitchEstimate invalid{false, 0, 0};
        if (!x || n < 32 || n > 8192 || !std::isfinite(sr) || sr < 8000 || sr > 96000 ||
            !std::isfinite(low) || !std::isfinite(high) || low < 40 || high <= low || high > sr / 4) return invalid;
        const int lo = std::max(2, static_cast<int>(std::floor(sr / high)));
        const int hi = static_cast<int>(std::ceil(sr / low));
        if (hi > maxLag || hi <= lo || n < 2 * hi + 2) return invalid;
        const int span = n - hi - 1;
        // The two initial windows overlap. A non-finite input in either
        // window makes its sum of squares non-finite. Finite float squares
        // and their sums fit in a double. Check the uncovered tail directly.
        const int shift=lo-1;
        double sx=0, xx=0, sy=0, yy=0;
        for (int i=0; i<span; ++i) {
            const double a=x[i], b=x[i+shift];
            sx+=a; xx+=a*a;
            sy+=b; yy+=b*b;
        }
        if (!std::isfinite(xx) || !std::isfinite(yy)) return invalid;
        for (int i=span+shift; i<n; ++i)
            if (!std::isfinite(x[i])) return invalid;
        const double vx = xx - sx * sx / span;
        if (vx <= span * 1e-10) return invalid;
        // High-rate FFT path preserves the reference span and lag grid.
        // Centering avoids loss of precision for DC-offset input.
        // Optional workload-based FFT selection for the fast-clock experiment.
        // Keep the original path for all other profiles.
        const bool largeDirectWork=adaptiveFFT&&sr>=44100&&span*(hi-lo+3)>=350000;
        const bool fast=fftEnabled&&((sr>48000&&n>=3000)||largeDirectWork)&&vx>xx*1e-5;
        const double mean=sx/span;
        if(fast)correlate(x,n,span,mean);
        // Rolling window moments: exact same sample set at each lag.
        // Separate dot accumulators shorten the dependency chain.
        // FFT lengths are powers of two, so the reciprocal is exact.
        const double fftScale=fast?1./planned:0.;
        const auto nextVariance=[&](int lag) noexcept {
            const double vy=yy-sy*sy/span;
            if(lag<hi+1){
                const double outgoing=x[lag],incoming=x[lag+span];
                sy+=incoming-outgoing; yy+=incoming*incoming-outgoing*outgoing;
            }
            return vy;
        };
        int begin=lo-1;
        // A usable peak is at least .95 * minPeriodicity. A conservative
        // .90 lower bound rejects only lags that cannot win or suppress
        // a qualifying neighbour. Retain variance in the spent FFT scratch
        // so parabolic interpolation always uses exact adjacent scores.
        const bool shortlist=liteSchedule() && fast && !octaveGuard && minPeriodicity>=.5 && minPeriodicity<=1.;
        const auto normalized=[&](int lag) noexcept {
            const double vy=imag[lag];
            return vy>span*1e-10?std::clamp(real[lag]*fftScale/std::sqrt(vx*vy),-1.,1.):0.;
        };
        if(shortlist){
            const double threshold=.9*minPeriodicity;
            const double floorSquared=threshold*threshold;
            for(;begin<=hi+1;++begin){
                const double vy=nextVariance(begin);
                imag[begin]=vy;
                const double dot=real[begin]*fftScale;
                corr[begin]=dot>0 && dot*dot>=floorSquared*(vx*vy)?normalized(begin):0.;
            }
        }
       #if (defined(__GNUC__) || defined(__clang__)) && (defined(__SSE2__) || (defined(__aarch64__) && defined(__ARM_NEON)))
        // Advance the rolling sums in their original order. Only the two
        // independent square roots and divisions run side by side. Use a
        // positive placeholder for inactive lanes and zero their results.
        // A final unpaired lag is handled by the scalar path below.
        if(fast){
            for(;begin<=hi;begin+=2){
                const double a=nextVariance(begin);
                const double b=nextVariance(begin+1);
                const bool validA=a>span*1e-10,validB=b>span*1e-10;
                const Batch norm=vx*Batch{validA?a:1.,validB?b:1.};
                const Batch dot=load(&real[begin])*fftScale;
               #if defined(__aarch64__)
                const Batch rho=dot/vsqrtq_f64(norm);
               #else
                const Batch rho=dot/_mm_sqrt_pd(norm);
               #endif
                corr[begin]=validA?std::clamp(double(rho[0]),-1.,1.):0.;
                corr[begin+1]=validB?std::clamp(double(rho[1]),-1.,1.):0.;
            }
        }
       #endif
        for (int lag=begin; lag<=hi+1; ++lag) {
            double centered=0;
            if(fast) centered=real[lag]*fftScale;
            else {
                double xy0=0,xy1=0,xy2=0,xy3=0;
                int i=0;
                for (; i+3<span; i+=4) {
                    xy0+=double(x[i])*x[i+lag];
                    xy1+=double(x[i+1])*x[i+lag+1];
                    xy2+=double(x[i+2])*x[i+lag+2];
                    xy3+=double(x[i+3])*x[i+lag+3];
                }
                for (; i<span; ++i) xy0+=double(x[i])*x[i+lag];
                centered=(xy0+xy1)+(xy2+xy3)-sx*sy/span;
            }
            const double vy=nextVariance(lag);
            corr[lag]=vy>span*1e-10?std::clamp(centered/std::sqrt(vx*vy),-1.0,1.0):0;
        }
        double best = 0;
        for (int lag = lo; lag <= hi; ++lag)
            if (corr[lag] > best && corr[lag] >= corr[lag - 1] && corr[lag] >= corr[lag + 1]) best = corr[lag];
        if (best < minPeriodicity) return invalid;
        for (int lag = lo; lag <= hi; ++lag) {
            double a = corr[lag - 1], b = corr[lag], c = corr[lag + 1];
            if (b < 0.95 * best || b < a || b < c) continue;
            if(shortlist){
                a=normalized(lag-1);
                c=normalized(lag+1);
            }
            const double d = a - 2 * b + c;
            const double offset = d < -1e-12 ? std::clamp(0.5 * (a - c) / d, -0.5, 0.5) : 0;
            const double hz = sr / (lag + offset);
            if (hz >= low * 0.995 && hz <= high * 1.005) {
                // Experimental: prefer a doubled period only when it is a
                // substantially better local correlation peak, not merely
                // because a multiple of a pure tone also correlates well.
                if(octaveGuard){
                    const double doubled=2*(lag+offset);
                    const int from=std::max(lo,int(std::floor(doubled*.98)));
                    const int to=std::min(hi,int(std::ceil(doubled*1.02)));
                    int candidate=-1;
                    double strength=b+octaveMargin;
                    for(int k=from;k<=to;++k){
                        if(corr[k]>=corr[k-1]&&corr[k]>=corr[k+1]&&corr[k]>strength){
                            candidate=k;strength=corr[k];
                        }
                    }
                    if(candidate>=0){
                        const double l=corr[candidate-1],r=corr[candidate+1];
                        const double curvature=l-2*strength+r;
                        const double sub=curvature < -1e-12?std::clamp(.5*(l-r)/curvature,-.5,.5):0.;
                        const double lower=sr/(candidate+sub);
                        if(lower>=low*.995&&lower<=high*1.005&&std::abs((candidate+sub)/doubled-1.)<=.02)
                            return {true,lower,strength};
                    }
                }
                return {true,hz,b};
            }
        }
        return invalid;
    }
};
}


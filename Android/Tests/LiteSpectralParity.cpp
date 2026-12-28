// Standalone C++17 regression probe, compile with -DAPEX_LITE=1 and
// -I"My DAW/DAW_Core/Source". No project files or live audio are used.
#include "RestorationCore/RestorationDsp.h"
#include <cstdio>
#include <cstring>

int main() {
#if defined(APEX_LITE) && APEX_LITE && (defined(__aarch64__) || defined(__SSE2__)) \
    && (defined(__clang__) || (defined(__GNUC__) && __GNUC__ >= 12)) \
    && !defined(SIGNALSMITH_USE_ACCELERATE) && !defined(SIGNALSMITH_USE_IPP) \
    && !defined(SIGNALSMITH_USE_PFFFT) && !defined(SIGNALSMITH_USE_PFFFT_DOUBLE)
    using namespace signalsmith::linear;
    using Kernel = APEX::Restoration::LiteSpectralFFT;
    SimpleRealFFT<float> reference(512);
    SimpleRealFFT<float,Kernel> lite(512);
    float input[512], r[256], i[256], actualR[256], actualI[256], a[512], b[512];
    unsigned seed=7812;
    for(int frame=0;frame<1500;++frame) {
        for(int j=0;j<512;++j) {
            seed=1664525u*seed+1013904223u;
            input[j]=frame==0 ? 0.f : frame==1 ? float(j==47) :
                frame==2 ? (j%2 ? 1.f : -1.f) : (int(seed&65535u)-32222)*1.e-6f;
        }
        reference.fft(input,r,i);
        lite.fft(input,actualR,actualI);
        if(std::memcmp(r,actualR,sizeof r) || std::memcmp(i,actualI,sizeof i)) return 1;
        // Use unequal gains to exercise the independent inverse path.
        for(int k=0;k<256;++k) {
            const float gain=float(k+1)/256.f;
            r[k]*=gain;
            i[k]*=gain;
        }
        reference.ifft(r,i,a);
        lite.ifft(r,i,b);
        if(std::memcmp(a,b,sizeof a)) return 2;
    }
    std::puts("PASS: 1500 forward and inverse 512-point comparisons");
#else
    std::puts("SKIP: this build uses the original FFT");
#endif
}

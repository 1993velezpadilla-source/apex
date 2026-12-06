#pragma once
#include "ParametricEQLinearPhase.h"
#include <vector>

namespace APEX::ParametricEQ
{
// Experimental fixed-delay candidate; control/worker threads only.
// Heap scratch, immutable output, production builder remains default.
// Preserve the existing signed crossfeed approximation, not a new matrix law.
class DenseLinearPhaseKernelBuilder final
{
public:
    void build(const std::array<BandSettings,kMaxBands>& settings, DesignMode mode,
               double sampleRate, LinearPhaseKernels& destination) const
    {
        constexpr int n=262144;
        const double rate=std::isfinite(sampleRate)&&sampleRate>1.0?sampleRate:44100.0;
        using Complex=std::complex<double>;
        std::array<std::vector<Complex>,4> spectra;
        for(auto& s:spectra)s.resize(n);
        for(int k=0;k<=n/2;++k){
            const auto m=ResponseCore::wetTransfer(settings,mode,rate,rate*k/n);
            const std::array<double,4> a{std::abs(m.ll),std::copysign(std::abs(m.lr),m.lr.real()),
                std::copysign(std::abs(m.rl),m.rl.real()),std::abs(m.rr)};
            for(int p=0;p<4;++p){
                spectra[p][k]=a[p];
                if(k>0&&k<n/2)spectra[p][n-k]=a[p];
            }
        }
        std::array<double*,4> taps{destination.ll.data(),destination.lr.data(),destination.rl.data(),destination.rr.data()};
        destination.hasCrossfeed=false;
        for(int p=0;p<4;++p){
            auto& a=spectra[p];
            for(int i=1,j=0;i<n;++i){int bit=n/2;for(;j&bit;bit>>=1)j^=bit;j^=bit;if(i<j)std::swap(a[i],a[j]);}
            for(int len=2;len<=n;len*=2)for(int j=0;j<len/2;++j){
                const auto w=std::polar(1.0,2*kPi*j/len);
                for(int i=j;i<n;i+=len){const auto u=a[i],v=a[i+len/2]*w;a[i]=u+v;a[i+len/2]=u-v;}
            }
            for(int i=0;i<kLinearPhaseKernelLength;++i){
                const int offset=i-kLinearPhaseLatencySamples;
                taps[p][i]=a[(offset+n)%n].real()/n;
                if((p==1||p==2)&&std::abs(taps[p][i])>1e-12)destination.hasCrossfeed=true;
            }
        }
    }
};
}

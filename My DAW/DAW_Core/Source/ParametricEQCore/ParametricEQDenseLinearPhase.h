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
               double sampleRate, LinearPhaseKernels& destination, bool optimized = true, int grid = 262144, bool sharedEvaluation = false, bool neutralFastPath = false) const
    {
        const int n=(grid>=4096 && grid<=262144 && (grid&(grid-1))==0)?grid:262144;
        const double rate=std::isfinite(sampleRate)&&sampleRate>1.0?sampleRate:44100.0;
        if(optimized && neutralFastPath && std::none_of(settings.begin(),settings.end(),[&](const auto& raw){const auto b=sanitise(raw,rate);return b.enabled&&!b.bypassed;})){
            destination.ll.fill(0.);destination.lr.fill(0.);destination.rl.fill(0.);destination.rr.fill(0.);
            destination.ll[kLinearPhaseLatencySamples]=destination.rr[kLinearPhaseLatencySamples]=1.;
            destination.hasCrossfeed=false;
            return;
        }
        using Complex=std::complex<double>;
        std::array<std::vector<Complex>,4> spectra;
        for(auto& s:spectra)s.resize(n);
        struct Prepared {
            CascadeCoefficients lower{},upper{};
            double mix=0;
            ChannelPlacement placement=ChannelPlacement::Stereo;
            bool active=false;
        };
        std::array<Prepared,kMaxBands> prepared{};
        if(optimized) for(int i=0;i<kMaxBands;++i){
            auto b=sanitise(settings[i],rate);auto& p=prepared[i];
            p.active=b.enabled&&!b.bypassed;p.placement=b.placement;
            if(!p.active)continue;
            if(!isCutShape(b.shape))p.lower=FilterDesigner::designBand(b,rate,mode);
            else {
                double order=b.slopeDbPerOctave/6.;
                int lo=std::clamp(int(std::floor(order)),0,kMaxCutOrder),hi=std::min(kMaxCutOrder,lo+1);
                p.mix=hi==lo?0.:std::clamp(order-lo,0.,1.);
                p.lower=FilterDesigner::designButterworthCut(b.shape==FilterShape::LowCut,lo,b.frequencyHz,rate,mode);
                if(p.mix>0)p.upper=FilterDesigner::designButterworthCut(b.shape==FilterShape::LowCut,hi,b.frequencyHz,rate,mode);
            }
        }
        auto cascadeResponse=[](const CascadeCoefficients& c, Complex z1, Complex z2){
            Complex result{c.outputGain,0.};
            for(int i=0;i<c.count;++i){
                const auto& b=c.sections[i];
                const auto numerator=b.b0+b.b1*z1+b.b2*z2;
                const auto denominator=1.+b.a1*z1+b.a2*z2;
                result*=std::abs(denominator)<1e-30?Complex{}:numerator/denominator;
            }
            return result;
        };
        auto transfer=[&](double hz){
            if(!optimized)return ResponseCore::wetTransfer(settings,mode,rate,hz);
            auto m=StereoTransfer::identity();
            const Complex one{1.,0.};
            const auto z1=sharedEvaluation?std::polar(1.,-2.*kPi*std::clamp(hz,0.,rate*.5)/rate):Complex{};
            const auto z2=z1*z1;
            for(int i=kMaxBands-1;i>=0;--i){
                const auto& p=prepared[i];if(!p.active)continue;
                auto h=sharedEvaluation?cascadeResponse(p.lower,z1,z2):p.lower.response(hz,rate);
                if(p.mix>0)h+=p.mix*((sharedEvaluation?cascadeResponse(p.upper,z1,z2):p.upper.response(hz,rate))-h);
                StereoTransfer t;
                switch(p.placement){
                    case ChannelPlacement::Stereo:t={h,0.,0.,h};break;
                    case ChannelPlacement::Left:t={h,0.,0.,one};break;
                    case ChannelPlacement::Right:t={one,0.,0.,h};break;
                    case ChannelPlacement::Mid:t={.5*(h+one),.5*(h-one),.5*(h-one),.5*(h+one)};break;
                    case ChannelPlacement::Side:t={.5*(h+one),.5*(one-h),.5*(one-h),.5*(h+one)};break;
                }
                m=StereoTransfer::composed(t,m);
            }
            return m;
        };
        for(int k=0;k<=n/2;++k){
            const auto m=transfer(rate*k/n);
            const std::array<double,4> a{std::abs(m.ll),std::copysign(std::abs(m.lr),m.lr.real()),
                std::copysign(std::abs(m.rl),m.rl.real()),std::abs(m.rr)};
            for(int p=0;p<4;++p){
                spectra[p][k]=a[p];
                if(k>0&&k<n/2)spectra[p][n-k]=a[p];
            }
        }
        std::array<double*,4> taps{destination.ll.data(),destination.lr.data(),destination.rl.data(),destination.rr.data()};
        bool equalSpectra[4][4]{};
        if(sharedEvaluation)for(int p=0;p<4;++p)for(int q=0;q<p;++q)equalSpectra[p][q]=spectra[p]==spectra[q];
        destination.hasCrossfeed=false;
        for(int p=0;p<4;++p){
            auto& a=spectra[p];
            if(optimized && std::all_of(a.begin(),a.end(),[&](const auto& v){return v==a[0];})){
                std::fill_n(taps[p],kLinearPhaseKernelLength,0.0);
                taps[p][kLinearPhaseLatencySamples]=a[0].real();
                if((p==1||p==2)&&std::abs(a[0].real())>1e-12)destination.hasCrossfeed=true;
                continue;
            }
            if(sharedEvaluation){
                bool duplicate=false;
                for(int q=0;q<p;++q){
                    // Previously transformed arrays cannot be compared here;
                    // symmetry detection is performed on original spectra below.
                    if(equalSpectra[p][q]){std::copy_n(taps[q],kLinearPhaseKernelLength,taps[p]);duplicate=true;break;}
                }
                if(duplicate){if(p==1||p==2)for(int i=0;i<kLinearPhaseKernelLength;++i)if(std::abs(taps[p][i])>1e-12)destination.hasCrossfeed=true;continue;}
            }
            for(int i=1,j=0;i<n;++i){int bit=n/2;for(;j&bit;bit>>=1)j^=bit;j^=bit;if(i<j)std::swap(a[i],a[j]);}
            for(int len=2;len<=n;len*=2){
                std::vector<Complex> twiddles(static_cast<std::size_t>(len/2));
                for(int j=0;j<len/2;++j)
                    twiddles[static_cast<std::size_t>(j)]=std::polar(1.0,2*kPi*j/len);
                for(int i=0;i<n;i+=len)
                    for(int j=0;j<len/2;++j){
                        const auto u=a[i+j],v=a[i+j+len/2]*twiddles[static_cast<std::size_t>(j)];
                        a[i+j]=u+v;a[i+j+len/2]=u-v;
                    }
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

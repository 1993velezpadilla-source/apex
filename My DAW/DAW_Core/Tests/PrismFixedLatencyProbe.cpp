// Offline candidate geometry only. No audio-thread or product changes.
#include "ParametricEQLinearPhase.h"
#include <iostream>
#include <iomanip>
#include <vector>
#include <memory>
#include <limits>
using namespace APEX::ParametricEQ;
using C=std::complex<double>;
constexpr double rate=48000.0;
static double db(double x){return 20*std::log10(std::max(1e-20,x));}
static std::vector<double> candidate(const std::array<BandSettings,kMaxBands>& b,int n, bool hann=true){
    std::vector<C> a(n);
    const int center=n/2-1;
    for(int k=0;k<=n/2;++k){
        a[k]=std::abs(ResponseCore::wetTransfer(b,DesignMode::Realtime,rate,rate*k/n).ll)
            *std::polar(1.0,-2*kPi*k*center/n);
        if(k>0&&k<n/2) a[n-k]=std::conj(a[k]);
    }
    for(int i=1,j=0;i<n;++i){int bit=n/2;for(;j&bit;bit>>=1)j^=bit;j^=bit;if(i<j)std::swap(a[i],a[j]);}
    for(int len=2;len<=n;len*=2){
        for(int j=0;j<len/2;++j){
            C w=std::polar(1.0,2*kPi*j/len);
            for(int i=j;i<n;i+=len){C u=a[i],v=a[i+len/2]*w;a[i]=u+v;a[i+len/2]=u-v;}
        }
    }
    std::vector<double> taps(n-1);
    for(int i=0;i<n-1;++i)taps[i]=a[i].real()/n*(hann ? (.5-.5*std::cos(2*kPi*i/(n-2))) : 1.0);
    return taps;
}
static double response(const double* taps,int len,double f){
    C sum{},step=std::polar(1.0,-2*kPi*f/rate),z=std::polar(1.0,2*kPi*f*(len/2)/rate);
    for(int i=0;i<len;++i){sum+=taps[i]*z;z*=step;}
    return db(std::abs(sum));
}

#include "ParametricEQCompactFIRRenderer.h"
#include <chrono>
static std::unique_ptr<LinearPhaseKernels> buildCandidate(const std::array<BandSettings,kMaxBands>& b){
    auto dense=candidate(b,262144,false);
    auto k=std::make_unique<LinearPhaseKernels>();
    const int start=int(dense.size()/2)-kLinearPhaseLatencySamples;
    for(int i=0;i<kLinearPhaseKernelLength;++i)
        k->ll[i]=k->rr[i]=dense[start+i];
    return k;
}
int main(){
    std::cout<<std::setprecision(10);
    auto builder=std::make_unique<LinearPhaseKernelBuilder>();
    for(int scenario=0;scenario<5;++scenario){
        std::array<BandSettings,kMaxBands> b{};
        const int count=scenario==4?24:1;
        for(int i=0;i<count;++i){
            auto& x=b[i];x.enabled=true;x.shape=FilterShape::Bell;
            x.frequencyHz=scenario==4?100.*std::pow(2.,i/3.):(scenario==0?20.068:scenario==1?40.:scenario==2?80.177:1000.);
            x.q=scenario==4?1.:10.;x.gainDb=i%2?-4.:6.;
        }
        auto old=std::make_unique<LinearPhaseKernels>();
        builder->build(b,DesignMode::Realtime,rate,*old);
        auto fresh=buildCandidate(b);
        double errors[2]{};
        for(int i=0;i<=2048;++i){
            const double hz=5.*std::pow(4800.,i/2048.);
            const double target=db(std::abs(ResponseCore::wetTransfer(b,DesignMode::Realtime,rate,hz).ll));
            errors[0]=std::max(errors[0],std::abs(response(old->ll.data(),kLinearPhaseKernelLength,hz)-target));
            errors[1]=std::max(errors[1],std::abs(response(fresh->ll.data(),kLinearPhaseKernelLength,hz)-target));
        }
        for(int size:{64,128,512}){
            auto a=std::make_unique<CompactFirRenderer<64>>(480);
            auto c=std::make_unique<CompactFirRenderer<64>>(480);
            if(!a->publish(*old,1)||!c->publish(*fresh,1))return 2;
            std::vector<float> l(size),r(size);
            double worst[2]{};
            for(int k=0;k<2;++k){
                auto& renderer=k?*c:*a;
                auto& kernel=k?*fresh:*old;
                for(int pos=0;pos<8192;pos+=size){
                    std::fill(l.begin(),l.end(),0.f);std::fill(r.begin(),r.end(),0.f);
                    if(!pos)l[0]=r[0]=1.f;
                    if(!renderer.process(l.data(),r.data(),size))return 3;
                    for(int i=0;i<size;++i){
                        double expected=pos+i<kLinearPhaseKernelLength?kernel.ll[pos+i]:0.;
                        if(!std::isfinite(l[i])||!std::isfinite(r[i]))return 4;
                        worst[k]=std::max({worst[k],std::abs(l[i]-expected),std::abs(r[i]-expected)});
                    }
                }
                if(worst[k]>2e-6)return 5;
                renderer.reset();
            }
            std::vector<double> med[2];
            std::vector<float> inL(size),inR(size);
            for(int i=0;i<size;++i){inL[i]=float(.03*std::sin(.071*i));inR[i]=float(.03*std::cos(.113*i));}
            for(int trial=0;trial<5;++trial)for(int order=0;order<2;++order){
                int k=(trial+order)%2;auto& renderer=k?*c:*a;
                double total=0;
                for(int block=0;block<4224;++block){
                    std::copy(inL.begin(),inL.end(),l.begin());std::copy(inR.begin(),inR.end(),r.begin());
                    auto t=std::chrono::steady_clock::now();
                    if(!renderer.process(l.data(),r.data(),size))return 6;
                    auto end=std::chrono::steady_clock::now();
                    if(block>=128)total+=std::chrono::duration<double,std::micro>(end-t).count();
                    for(int i=0;i<size;++i)if(!std::isfinite(l[i])||!std::isfinite(r[i]))return 7;
                }
                med[k].push_back(total/4096);
            }
            for(auto& v:med)std::sort(v.begin(),v.end());
            std::cout<<"AUDIT009 scenario="<<scenario<<" bands="<<count<<" buffer="<<size<<" original_error_db="<<errors[0]<<" candidate_error_db="<<errors[1]<<" original_impulse_error="<<worst[0]<<" candidate_impulse_error="<<worst[1]<<" delay="<<kLinearPhaseLatencySamples<<" original_mean_us="<<med[0][2]<<" candidate_mean_us="<<med[1][2]<<'\n';
        }
    }
}

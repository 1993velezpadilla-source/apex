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
static std::vector<double> candidate(const std::array<BandSettings,kMaxBands>& b,int n){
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
    for(int i=0;i<n-1;++i)taps[i]=a[i].real()/n*(.5-.5*std::cos(2*kPi*i/(n-2)));
    return taps;
}
static double response(const double* taps,int len,double f){
    C sum{},step=std::polar(1.0,-2*kPi*f/rate),z=std::polar(1.0,2*kPi*f*(len/2)/rate);
    for(int i=0;i<len;++i){sum+=taps[i]*z;z*=step;}
    return db(std::abs(sum));
}
int main(){
    std::cout<<std::setprecision(10);
    auto builder=std::make_unique<LinearPhaseKernelBuilder>();
    auto baseline=std::make_unique<LinearPhaseKernels>();
    for(double q:{1.,10.})for(double f:{20.,40.,80.,1000.}){
        if(q==1&&f==1000)continue;
        std::array<BandSettings,kMaxBands> b{};
        b[0].enabled=true;b[0].shape=FilterShape::Bell;b[0].frequencyHz=f==20?20.068:f==80?80.177:f;b[0].q=q;b[0].gainDb=6.;
        builder->build(b,DesignMode::Realtime,rate,*baseline);
        int selected=0;
        for(int n:{4096,8192,16384,32768,65536,131072}){
            auto h=candidate(b,n);
            double maxError=0,baselineDelta=0;
            for(int i=0;i<129;++i){
                double hz=f*std::pow(4.,(i-64)/64.);
                double actual=response(h.data(),int(h.size()),hz);
                double ideal=db(std::abs(ResponseCore::wetTransfer(b,DesignMode::Realtime,rate,hz).ll));
                if(!std::isfinite(actual)||!std::isfinite(ideal))return 2;
                maxError=std::max(maxError,std::abs(actual-ideal));
                if(n==4096)baselineDelta=std::max(baselineDelta,std::abs(actual-response(baseline->ll.data(),kLinearPhaseKernelLength,hz)));
            }
            if(n==4096&&baselineDelta>1e-6)return 3;
            if(!selected&&maxError<=.1)selected=n;
            std::cout<<"AUDIT007 f="<<f<<" q="<<q<<" fft="<<n<<" center_db="<<response(h.data(),int(h.size()),f)<<" max_error_db="<<maxError<<" baseline_delta_db="<<baselineDelta<<" candidate_delay="<<n/2-1<<'\n';
        }
        std::cout<<"AUDIT007_SELECTION f="<<f<<" q="<<q<<" fft="<<selected<<" tolerance_db=0.1\n";
    }
}

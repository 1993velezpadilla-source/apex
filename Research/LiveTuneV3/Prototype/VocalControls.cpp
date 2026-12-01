#include "CorrectionController.h"
#include <vector>
int main(){
    using namespace apex::v3;
    unsigned checks=0,failures=0;
    auto check=[&](bool ok){++checks;if(!ok)++failures;};
    for(int i=-1200;i<=1200;++i){
        const double r=i/1200.;
        check(flexibleCorrection(r,0)==r);
        for(double f:{0.25,0.5,0.75,1.}){
            const double out=flexibleCorrection(r,f);
            check(std::abs(out)<=std::abs(r)+1e-12);
            check(out*r>=0);
            check(std::abs(out+flexibleCorrection(-r,f))<1e-12);
            if(std::abs(i)<=25*f)check(out==0);
            if(std::abs(i)>=50*f)check(std::abs(out-r)<1e-12);
        }
    }
    constexpr double pi=3.14159265358979323846;
    double maxBlockDifference=0;
    for(double sr:{44100.,48000.}){
        int n=int(sr*0.35);
        std::vector<float>x(n);
        std::vector<double>ratios(n),fragmented(n),hz(n);
        for(auto range:{VocalRange::Full,VocalRange::BaritoneBass,VocalRange::AltoTenor,VocalRange::Soprano}){
            const auto limits=rangeLimits(range);
            const double freq=range==VocalRange::BaritoneBass?110:range==VocalRange::Soprano?440:220;
            for(double flex:{0.,1.}){
                const double inputHz=freq*std::exp2(20./1200);
                for(int i=0;i<n;++i)x[i]=float(0.5*std::sin(2*pi*inputHz*i/sr));
                Controls c{440,5,0,0,0xfff,flex,range};
                CorrectionController a,b;
                check(a.prepare(sr));check(b.prepare(sr));check(a.setControls(c));check(b.setControls(c));
                a.process(x.data(),ratios.data(),n,hz.data());
                for(int i=0;i<n;){int k=std::min(127,n-i);b.process(x.data()+i,fragmented.data()+i,k);i+=k;}
                for(int i=0;i<n;++i){
                    maxBlockDifference=std::max(maxBlockDifference,std::abs(ratios[i]-fragmented[i]));
                    check(ratios[i]==fragmented[i]);
                    check(std::isfinite(ratios[i]));
                }
                check(hz.back()>=limits.low&&hz.back()<=limits.high);
                const double cents=1200*std::log2(ratios.back());
                check(std::abs(cents-(flex==0?-20.:0.))<1);
                c.flexTune=2;check(!a.setControls(c));
                c.flexTune=0;c.vocalRange=static_cast<VocalRange>(99);check(!a.setControls(c));
            }
        }
    }
    std::printf("%u checks; %u failures; max partition difference %.12g\n",checks,failures,maxBlockDifference);
    return failures!=0;
}

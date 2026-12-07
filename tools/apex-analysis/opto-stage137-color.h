#pragma once
#include <array>
#include <algorithm>
#include <cmath>
namespace apex::research::stage137 {
constexpr double pi=3.14159265358979323846;
using Coeff=std::array<double,6>;
struct Band {
    double b0=0,b2=0,a1=0,a2=0,z1=0,z2=0,ap=0,px=0,py=0;
    void prepare(double fs,double f){
        double w=2*pi*std::min(f,fs*.45)/fs,alpha=std::sin(w)/12.;
        b0=alpha/(1+alpha);b2=-b0;a1=-2*std::cos(w)/(1+alpha);a2=(1-alpha)/(1+alpha);
        double t=std::tan(w*.5);ap=(t-1)/(t+1);
        z1=z2=px=py=0;
    }
    std::array<double,2> process(double x){
        double y=b0*x+z1;z1=-a1*y+z2;z2=b2*x-a2*y;
        double q=ap*y+px-ap*py;px=y;py=q;return {y,q};
    }
};
// Band-limit the nonlinear excitation only; the main audio is untouched.
// Four Butterworth sections; this reduces rather than universally eliminates aliasing.
struct Lowpass {
    double b0=0,b1=0,b2=0,a1=0,a2=0,z1=0,z2=0;
    void prepare(double fs,double cutoff,double q){
        const double w=2*pi*cutoff/fs,c=std::cos(w),alpha=std::sin(w)/(2*q),d=1+alpha;
        b0=(1-c)/(2*d);b1=2*b0;b2=b0;a1=-2*c/d;a2=(1-alpha)/d;
        z1=z2=0;
    }
    double process(double x){
        double y=b0*x+z1;z1=b1*x-a1*y+z2;z2=b2*x-a2*y;return y;
    }
};
struct Residual {
    std::array<Band,3> bands;std::array<Lowpass,4> lp;
    
    double peak=0,release=0;
    void prepare(double fs){
        peak=0;release=std::exp(-1/(.020*fs));
        for(int i=0;i<3;++i)bands[i].prepare(fs,std::array<double,3>{300,3000,15000}[i]);
        for(int i=0;i<4;++i)lp[i].prepare(fs,std::min(6500.,fs*.145),1/(2*std::cos((2*i+1)*pi/16)));
    }
    Coeff process(double x){
        x=std::clamp(x,-1.,1.);
        peak=std::max(std::abs(x),peak*release);
        // Bound the strong-signal cubic excitation relative to the fitted region.
        const double limit=std::min(1.,.26/std::max(peak,1e-15));
        for(auto& filter:lp)x=filter.process(x);
        x*=limit;double cube=x*x*x;Coeff out{};
        for(int i=0;i<3;++i){auto v=bands[i].process(cube);out[i*2]=v[0];out[i*2+1]=v[1];}
        return out;
    }
};

struct FrequencyColor {
    Residual residual;
    void prepare(double fs) { residual.prepare(fs); }
    double process(double alignedDry) {
        constexpr Coeff c{-1.103224741,0.2585981561,0.009182102067,0.03599653629,0.1368526911,0.004488038944};
        auto basis=residual.process(alignedDry);double out=0;
        for(unsigned i=0;i<c.size();++i)out+=c[i]*basis[i];
        return out;
    }
};
}

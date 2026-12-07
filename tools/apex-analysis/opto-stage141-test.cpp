#include "stage139-generated.h"
#include <array>
#include <complex>
#include <iostream>
#include <iomanip>
#include <cstdlib>
using namespace APEX::Compressor;
using C=std::complex<double>;
constexpr double pi=3.14159265358979323846;
int checks=0;
void check(bool v,const char* why){++checks;if(!v){std::cerr<<"FAIL "<<why<<"\n";std::exit(1);}}
double db(double x){return 20*std::log10(std::max(x,1e-15));}
using Spectrum=std::array<C,4>;
struct Result { Spectrum baseline{},even{},odd{},output{};double gr=0,dc=0; };
Result measure(double level,double ce=0,double co=0,int fs=48000,int hz=1000,bool color=true){
    Stage139OptoCandidate core;OptoParameters p;p.peakReduction=0;p.gainDb=14.5;p.colorEnabled=color;
    core.setParameters(p);core.prepare(fs);
    std::array<double,192> delay{};int pos=0,lat=core.latencySamples();
    double peak=0,dc=0;const double release=std::exp(-1/(.020*fs)),alpha=std::exp(-2*pi*5/fs);
    const double A=std::pow(10.,level/20.);Result m;
    for(int i=0;i<4*fs;++i){
        double t=2*pi*hz*i/fs;float x=float(A*std::sin(t)),y=x;core.process(&y,nullptr,1);
        double dry=x;if(lat){dry=delay[pos];delay[pos]=x;pos=(pos+1)%lat;}
        peak=std::max(std::abs(dry),peak*release);
        constexpr double centre=.1778279410038923;
        double width=peak<centre?centre-.132:.24-centre;
        double u=std::clamp(1-std::abs(peak-centre)/width,0.,1.),w=u*u*(3-2*u);
        double z=std::clamp(dry,-.26,.26),e=w*z*z;
        dc+= (1-alpha)*(e-dc);
        double even=e-dc;
        // Remove approximate fundamental from the odd residual using a peak
        // estimate. Exact for a steady sine with constant correct peak.
        double odd=w*z*(z*z-.75*std::min(peak,.26)*std::min(peak,.26));
        double out=y+(color?ce*even+co*odd:0.);
        check(std::isfinite(out),"finite");
        if(!color)check(out==y,"Color-off exact");
        if(i<3*fs)continue;
        m.dc+=out/fs;
        for(int h=1;h<=3;++h){
            C r=std::polar(2./fs,-h*t);
            m.baseline[h]+=double(y)*r;m.even[h]+=even*r;m.odd[h]+=odd*r;m.output[h]+=out*r;
        }
    }
    m.gr=core.getGainReductionDb();return m;
}
double harmonic(const Spectrum& s,int h){return db(std::abs(s[h])/std::abs(s[1]));}
double fit(C original,C basis,double target){
    double a=std::norm(basis),b=2*std::real(original*std::conj(basis)),d=std::norm(original)-target*target;
    check(a>1e-15,"nonzero basis");
    double disc=b*b-4*a*d,c=-b/(2*a);
    if(disc>=0){double p=(-b+std::sqrt(disc))/(2*a),q=(-b-std::sqrt(disc))/(2*a);c=std::abs(p)<std::abs(q)?p:q;}
    check(std::isfinite(c)&&std::abs(c)<10,"bounded coefficient");
    return c;
}
int main(){
    std::cout<<std::setprecision(10);
    const auto m=measure(-15);
    double ce=fit(m.baseline[2],m.even[2],std::abs(m.baseline[1])*std::pow(10.,-49.48/20.));
    double co=fit(m.baseline[3],m.odd[3],std::abs(m.baseline[1])*std::pow(10.,-56.18/20.));
    std::cout<<"COEFF even="<<ce<<" odd="<<co<<"\n";
    for(double lev:{-40.,-30.,-20.,-18.,-17.,-16.,-15.,-14.,-13.,-12.,-9.,-6.}){
        auto x=measure(lev,ce,co);
        double h2=harmonic(x.output,2),h3=harmonic(x.output,3),b2=harmonic(x.baseline,2),b3=harmonic(x.baseline,3);
        double gain=db(std::abs(x.output[1])/std::abs(x.baseline[1]));
        std::cout<<"LEVEL db="<<lev<<" oldH2="<<b2<<" newH2="<<h2<<" oldH3="<<b3<<" newH3="<<h3<<" fundDelta="<<gain<<"\n";
        check(std::abs(gain)<.15,"fundamental bounded");
        if(lev<=-18||lev>=-12){check(std::abs(h2-b2)<.01,"outside H2");check(std::abs(h3-b3)<.01,"outside H3");}
        if(lev==-15){check(std::abs(h2+49.48)<std::abs(b2+49.48),"H2 improves");check(std::abs(h3+56.18)<std::abs(b3+56.18),"H3 improves");}
    }
    for(int fs:{44100,96000})for(int hz:{100,1000,5000}){
        auto x=measure(-15,ce,co,fs,hz);
        double gain=db(std::abs(x.output[1])/std::abs(x.baseline[1]));
        std::cout<<"NEIGHBOR fs="<<fs<<" hz="<<hz<<" h2="<<harmonic(x.output,2)<<" h3="<<harmonic(x.output,3)<<" gainDelta="<<gain<<"\n";
        check(std::abs(gain)<.15,"neighbor fundamental");
    }
    measure(-15,ce,co,48000,1000,false);
    std::cout<<"PASS "<<checks<<" checks; isolated fit only\n";
}

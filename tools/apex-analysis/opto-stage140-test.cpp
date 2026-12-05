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
void check(bool ok,const char* why){++checks;if(!ok){std::cerr<<"FAIL "<<why<<"\n";std::exit(1);}}
double db(double x){return 20*std::log10(std::max(x,1e-15));}
struct Result {std::array<C,4> h{};C even{};double gr=0;};
// Test a bounded, DC-rejected even residual at the unresolved -9 dBFS
// PR0 operating point. The target phase is not available.
Result measure(double level,double coefficient=0,int fs=48000,int hz=1000){
    Stage139OptoCandidate c;OptoParameters p;p.peakReduction=0;p.gainDb=14.5;c.setParameters(p);c.prepare(fs);
    std::array<double,192> delay{};int pos=0,lat=c.latencySamples();
    double env=0,dc=0;const double release=std::exp(-1/(.020*fs)),alpha=std::exp(-2*pi*5/fs);
    Result m;const double A=std::pow(10.,level/20.);
    for(int i=0;i<4*fs;++i){
        double t=2*pi*hz*i/fs;float x=float(A*std::sin(t)),y=x;c.process(&y,nullptr,1);
        double dry=x;if(lat){dry=delay[pos];delay[pos]=x;pos=(pos+1)%lat;}
        env=std::max(std::abs(dry),env*release);
        // Localize residual near -9 dBFS, zero at neighboring -12/-6 anchors.
        constexpr double centre=.3548133892335755;
        double width=env<centre?centre-.265:.475-centre;
        double u=std::clamp(1.-std::abs(env-centre)/width,0.,1.);
        double w=u*u*(3-2*u);
        double z=std::clamp(dry,-.5,.5);double e=w*z*z;
        dc=alpha*dc+(1-alpha)*e;double basis=e-dc;
        double out=y+coefficient*basis;
        check(std::isfinite(out),"finite");
        if(i<3*fs)continue;
        for(int h=1;h<=3;++h)m.h[h]+=out*std::polar(2./fs,-h*t);
        m.even+=basis*std::polar(2./fs,-2*t);
    }
    m.gr=c.getGainReductionDb();return m;
}
double harmonic(const Result& m,int h){return db(std::abs(m.h[h])/std::abs(m.h[1]));}
int main(){
    std::cout<<std::setprecision(10);
    auto base=measure(-9);
    const double target=std::abs(base.h[1])*std::pow(10.,-39.45/20.);
    // Minimize H2 magnitude error over a real coefficient. This does not
    // assert the target complex phase or a physical mechanism.
    double a=std::norm(base.even),b=2*std::real(base.h[2]*std::conj(base.even)),d=std::norm(base.h[2])-target*target;
    check(a>1e-15,"nonzero residual basis");
    double disc=b*b-4*a*d,coeff=-b/(2*a);
    if(disc>=0){double p=(-b+std::sqrt(disc))/(2*a),q=(-b-std::sqrt(disc))/(2*a);coeff=std::abs(p)<std::abs(q)?p:q;}
    check(std::isfinite(coeff)&&std::abs(coeff)<10,"bounded coefficient");
    std::cout<<"FIT_COEFF "<<coeff<<" discriminant="<<disc<<"\n";
    for(double lev:{-30.,-18.,-15.,-12.,-11.,-10.,-9.,-8.,-7.,-6.,-3.}){
        auto old=measure(lev),now=measure(lev,coeff);
        double f=db(std::abs(now.h[1])/std::abs(old.h[1]));
        std::cout<<"LEVEL db="<<lev<<" oldH2="<<harmonic(old,2)<<" newH2="<<harmonic(now,2)<<" oldH3="<<harmonic(old,3)<<" newH3="<<harmonic(now,3)<<" fundamentalDelta="<<f<<"\n";
        check(old.gr==now.gr,"optical exact");
        check(std::abs(f)<.1,"fundamental bounded");
        if(lev<=-12||lev>=-6)check(std::abs(harmonic(old,2)-harmonic(now,2))<.01,"outside window preserved");
        if(lev==-9)check(std::abs(harmonic(now,2)+39.45)<std::abs(harmonic(old,2)+39.45),"H2 improved");
    }
    // Cross-rate engineering probes, not reference fits.
    for(int fs:{44100,96000})for(int hz:{100,1000,5000}){
        auto old=measure(-9,0,fs,hz),now=measure(-9,coeff,fs,hz);
        std::cout<<"NEIGHBOR fs="<<fs<<" hz="<<hz<<" oldH2="<<harmonic(old,2)<<" newH2="<<harmonic(now,2)<<"\n";
        check(std::abs(harmonic(now,3)-harmonic(old,3))<1.,"H3 bounded");
    }
    std::cout<<"PASS "<<checks<<" checks; isolated fit only\n";
}

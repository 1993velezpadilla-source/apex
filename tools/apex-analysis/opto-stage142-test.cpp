#include "stage142-generated.h"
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
double db(double v){return 20*std::log10(std::max(v,1e-15));}
template<class Core> std::array<C,4> tone(double level,double pr=0,int fs=48000,int hz=1000){
    Core c;OptoParameters p;p.peakReduction=pr;p.gainDb=14.5;c.setParameters(p);c.prepare(fs);
    std::array<C,4> h{};double A=std::pow(10.,level/20.);
    for(int i=0;i<4*fs;++i){double t=2*pi*hz*i/fs;float x=float(A*std::sin(t));c.process(&x,nullptr,1);check(std::isfinite(x),"finite tone");if(i>=3*fs)for(int k=1;k<=3;++k)h[k]+=double(x)*std::polar(2./fs,-k*t);}
    return h;
}
double harm(const std::array<C,4>& h,int k){return db(std::abs(h[k])/std::abs(h[1]));}
int main(){
    std::cout<<std::setprecision(10);
    for(double level:{-40.,-30.,-24.,-20.,-18.,-15.,-12.,-9.,-6.,-3.}){
        auto old=tone<Stage139OptoCandidate>(level),now=tone<Stage142OptoCandidate>(level);
        double g=db(std::abs(now[1])/std::abs(old[1])),h2=harm(now,2),h3=harm(now,3);
        std::cout<<"LEVEL db="<<level<<" oldH2="<<harm(old,2)<<" newH2="<<h2<<" oldH3="<<harm(old,3)<<" newH3="<<h3<<" gainDelta="<<g<<"\n";
        check(std::abs(g)<.02,"fundamental");
        if(level==-15){check(std::abs(h2+49.48)<.02,"-15 H2");check(std::abs(h3+56.18)<.02,"-15 H3");}
        else if(level==-9){check(std::abs(h2+39.45)<.02,"-9 H2");check(std::abs(h3-harm(old,3))<.02,"-9 H3 preserved");}
        else for(int k:{2,3})check(std::abs(harm(now,k)-harm(old,k))<.02,"other anchors preserved");
    }
    for(int fs:{44100,48000,96000})for(int mode=0;mode<5;++mode){
        Stage139OptoCandidate a;Stage142OptoCandidate b;OptoParameters p;p.peakReduction=mode==4?25.:0.;p.gainDb=14.5;
        p.colorEnabled=mode!=0;p.mix=mode==1?0.:1.;p.bypass=mode==2;
        a.setParameters(p);b.setParameters(p);a.prepare(fs);b.prepare(fs);
        double maxDiff=0,maxStep=0,prev=0;
        for(int i=0;i<3*fs;++i){
            double t=double(i)/fs;
            if(i==fs){p.gainDb=0.;a.setParameters(p);b.setParameters(p);}
            if(i==2*fs){p.gainDb=14.5;p.peakReduction=25.;a.setParameters(p);b.setParameters(p);}
            double amp=.03+.4*(.5-.5*std::cos(2*pi*t));
            float x=float(amp*(.8*std::sin(2*pi*137*t)+.2*std::sin(2*pi*2117*t))),y=x,r=0,s=0;
            a.process(&x,&r,1);b.process(&y,&s,1);
            check(std::isfinite(y)&&std::isfinite(s),"finite transition");check(a.getGainReductionDb()==b.getGainReductionDb(),"optical exact");check(r==s&&s==0.f,"stereo isolation");
            if(mode!=3)check(x==y,"inactive exact");
            double d=double(y)-x;maxDiff=std::max(maxDiff,std::abs(d));maxStep=std::max(maxStep,std::abs(d-prev));prev=d;
        }
        std::cout<<"STATE fs="<<fs<<" mode="<<mode<<" maxDiff="<<maxDiff<<" maxStep="<<maxStep<<"\n";
        check(maxDiff<.2&&maxStep<.03,"bounded transition");
    }
    std::cout<<"PASS "<<checks<<" checks; combined experimental core only\n";
}

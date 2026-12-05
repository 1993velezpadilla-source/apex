#include "stage143-generated.h"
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
double db(double x){return 20*std::log10(std::max(x,1e-15));}
struct Probe{std::array<C,4> baseline{},old{},now{};};
Probe probe(int fs,int hz,double lev,const std::array<int,4>& bins,bool zero=false){
    Stage139OptoCandidate a;Stage142OptoCandidate b;Stage143OptoCandidate c;
    OptoParameters p;p.peakReduction=0;p.gainDb=14.5;
    a.setParameters(p);b.setParameters(p);c.setParameters(p);a.prepare(fs);b.prepare(fs);c.prepare(fs);
    if(zero){a.setZeroLatencyMode(true);b.setZeroLatencyMode(true);c.setZeroLatencyMode(true);}
    check(a.latencySamples()==c.latencySamples(),"latency preserved");
    Probe m;double A=std::pow(10.,lev/20.);
    for(int i=0;i<3*fs;++i){
        double t=2*pi*i/fs;float x=float(A*std::sin(hz*t)),y=x,z=x;
        a.process(&x,nullptr,1);b.process(&y,nullptr,1);c.process(&z,nullptr,1);
        check(std::isfinite(z),"finite");check(a.getGainReductionDb()==c.getGainReductionDb(),"GR exact");
        if(zero)check(x==z,"zero latency correction inactive");
        if(i<2*fs)continue;
        for(int k=0;k<4;++k){C r=std::polar(2./fs,-bins[k]*t);m.baseline[k]+=double(x)*r;m.old[k]+=double(y)*r;m.now[k]+=double(z)*r;}
    }
    return m;
}
int folded(int f,int fs){int r=f%fs;return std::min(r,fs-r);}
int main(){
    std::cout<<std::setprecision(10);
    for(int fs:{44100,48000,96000})for(double lev:{-15.,-9.}){
        auto m=probe(fs,1000,lev,{1000,2000,3000,4000});
        auto h=[&](int k){return db(std::abs(m.now[k])/std::abs(m.now[0]));};
        std::cout<<"FIT fs="<<fs<<" level="<<lev<<" h2="<<h(1)<<" h3="<<h(2)<<"\n";
        check(std::abs(h(1)-(lev==-15?-49.48:-39.45))<.3,"H2 anchor");
        if(lev==-15)check(std::abs(h(2)+56.18)<.5,"H3 anchor");
    }
    double worstOld=-300,worstNew=-300;int probes=0;
    for(int fs:{44100,48000,96000})for(int hz=8000;hz<fs*.45;hz+=1000)for(double lev:{-15.,-9.}){
        const int f2=folded(2*hz,fs),f3=folded(3*hz,fs);
        bool use2=2*hz>fs/2&&f2!=0&&f2!=hz;
        bool use3=3*hz>fs/2&&f3!=0&&f3!=hz;
        if(!use2&&!use3)continue;
        auto m=probe(fs,hz,lev,{hz,f2,f3,1});
        for(int k:{1,2})if(k==1?use2:use3){
            double denom=std::max(std::abs(m.baseline[0]),1e-15);
            double old=db(std::abs(m.old[k]-m.baseline[k])/denom),now=db(std::abs(m.now[k]-m.baseline[k])/denom);
            worstOld=std::max(worstOld,old);worstNew=std::max(worstNew,now);++probes;
            std::cout<<"ALIAS fs="<<fs<<" hz="<<hz<<" level="<<lev<<" order="<<k+1<<" old="<<old<<" new="<<now<<"\n";
        }
    }
    std::cout<<"ALIAS_SUMMARY probes="<<probes<<" oldWorst="<<worstOld<<" newWorst="<<worstNew<<"\n";
    check(worstNew<-90.,"isolated folded residual threshold");
    probe(48000,1000,-9,{1000,2000,3000,4000},true);
    for(int fs:{44100,48000,96000}){
        Stage139OptoCandidate a;Stage143OptoCandidate b;OptoParameters p;p.peakReduction=0;p.gainDb=14.5;a.setParameters(p);b.setParameters(p);a.prepare(fs);b.prepare(fs);
        double previous=0,maxDiff=0,maxStep=0;
        for(int i=0;i<3*fs;++i){
            double t=double(i)/fs,amp=.03+.4*(.5-.5*std::cos(2*pi*t));
            float x=float(amp*(.6*std::sin(2*pi*137*t)+.25*std::sin(2*pi*2117*t)+.15*std::sin(2*pi*9000*t))),y=x;
            a.process(&x,nullptr,1);b.process(&y,nullptr,1);
            check(a.getGainReductionDb()==b.getGainReductionDb(),"dynamic GR exact");check(std::isfinite(y),"dynamic finite");
            double d=double(y)-x;maxDiff=std::max(maxDiff,std::abs(d));maxStep=std::max(maxStep,std::abs(d-previous));previous=d;
        }
        std::cout<<"DYNAMIC fs="<<fs<<" maxDiff="<<maxDiff<<" maxStep="<<maxStep<<"\n";
        check(maxDiff<.2&&maxStep<.05,"bounded dynamic residual");
    }
    std::cout<<"PASS "<<checks<<" checks; experimental only\n";
}

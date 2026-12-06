#include "stage137-generated.h"
#include <iostream>
#include <iomanip>
#include <vector>
#include <array>
#include <cstdlib>
using namespace APEX::Compressor;
constexpr double pi=3.14159265358979323846;
int checks=0;
void check(bool ok,const char* why){++checks;if(!ok){std::cerr<<"FAIL "<<why<<"\n";std::exit(1);}}
template<class T> double h3(int f){
    T c;OptoParameters p;p.peakReduction=50;p.gainDb=14.5;p.colorEnabled=true;c.setParameters(p);c.prepare(48000);
    double re[4]{},im[4]{};
    for(int i=0;i<192000;++i){
        double t=2*pi*f*i/48000.;float x=float(std::pow(10.,-.6)*std::sin(t));c.process(&x,nullptr,1);
        if(i<144000)continue;
        for(int h:{1,3}){re[h]+=x*std::cos(h*t);im[h]+=x*std::sin(h*t);}
    }
    return 20*std::log10(std::hypot(re[3],im[3])/std::hypot(re[1],im[1]));
}
int main(){
    std::cout<<std::setprecision(10);
    const int freq[]{100,1000,5000};const double target[]{-37.19,-57.21,-67.69};
    for(int i=0;i<3;++i){double measured=h3<Stage137OptoCandidate>(freq[i]);std::cout<<"FIT hz="<<freq[i]<<" h3="<<measured<<"\n";check(std::abs(measured-target[i])<.1,"frozen target");}
    for(int fs:{44100,48000,96000})for(int mode=0;mode<4;++mode){
        ApexOptoLevelerCore a;Stage137OptoCandidate b;OptoParameters p;p.peakReduction=50;p.gainDb=14.5;
        p.colorEnabled=mode!=0;p.mix=mode==1?0.:1.;p.bypass=mode==2;
        a.setParameters(p);b.setParameters(p);a.prepare(fs);b.prepare(fs);
        double maxDiff=0,prev=0,maxStep=0;
        for(int i=0;i<fs*2;++i){
            double t=double(i)/fs;
            if(i==fs/2 || i==fs){
                p.peakReduction=i==fs/2?25.:50.;p.gainDb=i==fs/2?0.:14.5;
                a.setParameters(p);b.setParameters(p);
            }
            float x=float(.17*std::sin(2*pi*113*t)+.02*std::sin(2*pi*1601*t)),y=x,r=0,s=0;
            a.process(&x,&r,1);b.process(&y,&s,1);
            check(std::isfinite(y)&&std::isfinite(s),"finite");
            check(a.getGainReductionDb()==b.getGainReductionDb(),"optical equality");
            check(s==0.f&&r==0.f,"channel isolation");
            if(mode!=3)check(x==y,"disabled dry or bypass exact");
            double d=double(y)-x;maxDiff=std::max(maxDiff,std::abs(d));maxStep=std::max(maxStep,std::abs(d-prev));prev=d;
        }
        std::cout<<"STATE fs="<<fs<<" mode="<<mode<<" maxDiff="<<maxDiff<<" maxStep="<<maxStep<<"\n";
        check(maxStep<.05,"bounded residual step");
    }
    // Same static parameters, different block partition. No parameter updates.
    for(int fs:{44100,48000,96000}){
        Stage137OptoCandidate a,b;OptoParameters p;p.peakReduction=50;p.gainDb=14.5;
        a.setParameters(p);b.setParameters(p);a.prepare(fs);b.prepare(fs);
        std::vector<float>x(16384),y;
        for(unsigned i=0;i<x.size();++i)x[i]=float(.15*std::sin(2*pi*271*i/fs));
        y=x;for(unsigned i=0;i<x.size();++i)a.process(&x[i],nullptr,1);
        for(unsigned i=0;i<y.size();i+=128)b.process(&y[i],nullptr,128);
        for(unsigned i=0;i<x.size();++i)check(x[i]==y[i],"block partition exact");
    }
    std::cout<<"PASS "<<checks<<" checks\n";
}

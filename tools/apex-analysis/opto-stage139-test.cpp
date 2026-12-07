#include "stage139-generated.h"
#include "stage137-generated.h"
#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <vector>
using namespace APEX::Compressor;
constexpr double pi=3.14159265358979323846;
int checks=0;
void check(bool x,const char* why){++checks;if(!x){std::cerr<<"FAIL "<<why<<"\n";std::exit(1);}}
volatile double sink139=0;
template<class T> double bench(int fs,int block,double pr,bool color){
    T c;OptoParameters p;p.peakReduction=pr;p.gainDb=14.5;p.colorEnabled=color;c.setParameters(p);c.prepare(fs);
    std::vector<float> x(block),y(block),a(block),b(block);for(int i=0;i<block;++i){x[i]=float(.13*std::sin(2*pi*173*i/fs)+.03*std::sin(2*pi*3011*i/fs));y[i]=x[i]*.7f;}
    for(int i=0;i<2000;++i){a=x;b=y;c.process(a.data(),b.data(),block);}
    std::vector<double> t;t.reserve(3000);
    for(int i=0;i<3000;++i){a=x;b=y;auto s=std::chrono::steady_clock::now();c.process(a.data(),b.data(),block);auto e=std::chrono::steady_clock::now();t.push_back(std::chrono::duration<double,std::nano>(e-s).count()/block);sink139=sink139+a[0];}
    std::sort(t.begin(),t.end());return t[t.size()/2];
}
int main(int argc,char**){
    std::cout<<std::setprecision(10);
    for(int fs:{44100,48000,96000})for(double pr:{25.,50.})for(bool color:{false,true}){
        Stage137OptoCandidate a;Stage139OptoCandidate b;OptoParameters p;p.peakReduction=pr;p.gainDb=14.5;p.colorEnabled=color;
        a.setParameters(p);b.setParameters(p);a.prepare(fs);b.prepare(fs);
        double max=0;
        for(int i=0;i<fs*2;++i){
            double t=double(i)/fs;float l=float(.18*std::sin(2*pi*113*t)+.04*std::sin(2*pi*1601*t)),r=l*.7f,x=l,y=r;
            a.process(&l,&r,1);b.process(&x,&y,1);
            check(std::isfinite(x)&&std::isfinite(y),"finite static");
            check(a.getGainReductionDb()==b.getGainReductionDb(),"optical exact");
            max=std::max({max,std::abs(double(l)-x),std::abs(double(r)-y)});
        }
        std::cout<<"STATIC fs="<<fs<<" pr="<<pr<<" color="<<color<<" maxDiff="<<max<<"\n";
        check(max<1e-6,"static preservation");
    }
    for(int fs:{44100,48000,96000}){
        Stage137OptoCandidate a;Stage139OptoCandidate b;OptoParameters p;p.peakReduction=25;p.gainDb=14.5;p.colorEnabled=false;
        a.setParameters(p);b.setParameters(p);a.prepare(fs);b.prepare(fs);
        double maxDiff=0,maxStep=0,prev=0,settled=0;
        for(int i=0;i<fs*5;++i){
            if(i==fs){p.colorEnabled=true;p.peakReduction=50;a.setParameters(p);b.setParameters(p);}
            if(i==2*fs){p.colorEnabled=false;a.setParameters(p);b.setParameters(p);}
            if(i==3*fs){p.colorEnabled=true;a.setParameters(p);b.setParameters(p);}
            if(i==4*fs){p.peakReduction=25;a.setParameters(p);b.setParameters(p);}
            double t=double(i)/fs;float x=float(.22*std::sin(2*pi*100*t)+.02*std::sin(2*pi*2000*t)),y=x;
            a.process(&x,nullptr,1);b.process(&y,nullptr,1);
            check(std::isfinite(y),"wake finite");check(a.getGainReductionDb()==b.getGainReductionDb(),"wake GR exact");
            double d=double(y)-x;maxDiff=std::max(maxDiff,std::abs(d));maxStep=std::max(maxStep,std::abs(d-prev));prev=d;
            if(i%fs>fs*3/4)settled=std::max(settled,std::abs(d));
        }
        std::cout<<"WAKE fs="<<fs<<" maxDiff="<<maxDiff<<" maxStep="<<maxStep<<" settled="<<settled<<"\n";
        check(maxDiff<.02&&maxStep<.005&&settled<1e-6,"bounded wake and settled convergence");
    }
    if(argc==1)for(int fs:{48000,96000})for(int block:{64,256})for(double pr:{25.,50.})for(bool color:{false,true}){
        auto old=bench<Stage137OptoCandidate>(fs,block,pr,color),now=bench<Stage139OptoCandidate>(fs,block,pr,color);
        std::cout<<"CPU fs="<<fs<<" block="<<block<<" pr="<<pr<<" color="<<color<<" oldNs="<<old<<" newNs="<<now<<" savingPct="<<100*(1-now/old)<<"\n";
    }
    std::cout<<"PASS "<<checks<<" checks\n";
}

#include "stage137-generated.h"
#include <algorithm>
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
void check(bool ok,const char* what){++checks;if(!ok){std::cerr<<"FAIL "<<what<<"\n";std::exit(1);}}
double db(double x){return 20*std::log10(std::max(x,1e-15));}
struct Result {double h2,h3,gain;};
template<class Core> Result tone(double pr,double lev,bool limit,int hz=1000,int fs=48000){
    Core c;OptoParameters p;p.peakReduction=pr;p.gainDb=14.5;p.limit=limit;c.setParameters(p);c.prepare(fs);
    double re[4]{},im[4]{};double A=std::pow(10.,lev/20.);
    for(int i=0;i<4*fs;++i){double phase=2*pi*hz*i/fs;float x=float(A*std::sin(phase));c.process(&x,nullptr,1);check(std::isfinite(x),"finite");
        if(i>=3*fs)for(int h=1;h<=3;++h){re[h]+=x*std::cos(h*phase);im[h]+=x*std::sin(h*phase);}}
    auto mag=[&](int h){return 2*std::hypot(re[h],im[h])/fs;};
    return {db(mag(2)/mag(1)),db(mag(3)/mag(1)),db(mag(1)/A)};
}
struct Case {double pr,level;bool limit;double h2,h3;};
volatile double sink=0;
template<class Core> std::array<double,2> bench(int fs,int block,double pr,bool color){
    Core c;OptoParameters p;p.peakReduction=pr;p.gainDb=14.5;p.colorEnabled=color;c.setParameters(p);c.prepare(fs);
    std::vector<float> a(block),b(block),l(block),r(block);
    for(int i=0;i<block;++i){a[i]=float(.13*std::sin(2*pi*173*i/fs)+.03*std::sin(2*pi*3011*i/fs));b[i]=a[i]*.7f;}
    for(int i=0;i<200;++i){l=a;r=b;c.process(l.data(),r.data(),block);}
    std::vector<double> times;times.reserve(2000);
    using clock=std::chrono::steady_clock;
    for(int i=0;i<2000;++i){l=a;r=b;auto start=clock::now();c.process(l.data(),r.data(),block);auto stop=clock::now();times.push_back(std::chrono::duration<double,std::nano>(stop-start).count());sink=sink+l[0];}
    std::sort(times.begin(),times.end());return {times[times.size()/2]/block,times[times.size()*99/100]/block};
}
int main(int argc,char**){
    std::cout<<std::setprecision(10);int regressions=0;
    // Held-out for the new frequency residual; some points are inherited
    // calibration anchors for the original core, not independent product tests.
    const Case cases[]={{25,-12,false,-57.27,-39.40},{25,-12,true,-55.93,-39.78},{50,-12,true,-51.23,-56.92},{75,-12,false,-49.78,-55.52},{75,-12,true,-53.63,-56.40},{100,-12,false,-30.04,-43.80},{100,-12,true,-36.66,-49.66},{0,-9,false,-39.45,-21.81}};
    for(auto p:cases){auto a=tone<ApexOptoLevelerCore>(p.pr,p.level,p.limit),b=tone<Stage137OptoCandidate>(p.pr,p.level,p.limit);
        double oldErr=std::max(std::abs(a.h2-p.h2),std::abs(a.h3-p.h3)),newErr=std::max(std::abs(b.h2-p.h2),std::abs(b.h3-p.h3));
        if(newErr>oldErr+.5)++regressions;
        std::cout<<"REFERENCE pr="<<p.pr<<" level="<<p.level<<" limit="<<p.limit<<" targetH2="<<p.h2<<" targetH3="<<p.h3<<" oldH2="<<a.h2<<" newH2="<<b.h2<<" oldH3="<<a.h3<<" newH3="<<b.h3<<" oldMaxError="<<oldErr<<" newMaxError="<<newErr<<"\n";
    }
    // Check folded cubic residual of the combined path at other frequencies.
    // Use PR50 (quiet stage inactive) and coherent tones, and compare against
    // the same core; these are engineering probes, not measured Silver limits.
    double worst=-300;
    for(int fs:{44100,48000})for(int hz:{8000,9000,10000,11000,12000,13000,14000,15000,16000,17000,18000,19000}){
        ApexOptoLevelerCore a;Stage137OptoCandidate b;OptoParameters p;p.peakReduction=50;p.gainDb=14.5;a.setParameters(p);b.setParameters(p);a.prepare(fs);b.prepare(fs);
        int bin=std::abs(3*hz-fs);if(bin==hz||bin==0||bin>=fs/2)continue;
        double rr=0,ri=0,fr=0,fi=0;
        for(int i=0;i<2*fs;++i){double t=2*pi*i/fs;float x=float(.251188643150958*std::sin(hz*t)),y=x;a.process(&x,nullptr,1);b.process(&y,nullptr,1);check(std::isfinite(y),"finite alias");if(i<fs)continue;
            rr+=(double(y)-x)*std::cos(bin*t);ri+=(double(y)-x)*std::sin(bin*t);fr+=x*std::cos(hz*t);fi+=x*std::sin(hz*t);}
        double alias=db(std::hypot(rr,ri)/std::max(std::hypot(fr,fi),1e-15));worst=std::max(worst,alias);std::cout<<"ALIAS fs="<<fs<<" hz="<<hz<<" bin="<<bin<<" dbc="<<alias<<"\n";
    }
    std::cout<<"REFERENCE_REGRESSIONS "<<regressions<<" WORST_ALIAS "<<worst<<"\n";
    if(argc==1)for(int fs:{44100,48000,96000})for(int block:{64,128,256})for(double pr:{25.,50.})for(bool color:{false,true}){
        auto a=bench<ApexOptoLevelerCore>(fs,block,pr,color),b=bench<Stage137OptoCandidate>(fs,block,pr,color);
        std::cout<<"CPU fs="<<fs<<" block="<<block<<" pr="<<pr<<" color="<<color<<" baselineNsFrame="<<a[0]<<" candidateNsFrame="<<b[0]<<" baselineP99NsFrame="<<a[1]<<" candidateP99NsFrame="<<b[1]<<" ratio="<<b[0]/a[0]<<" callbackBudgetPercent="<<b[1]*fs/1e7<<"\n";
    }
    std::cout<<"PASS "<<checks<<" finite checks; reference/alias observations are not admission gates\n";
}

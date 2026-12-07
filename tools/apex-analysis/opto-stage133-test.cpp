#include "stage133-generated.h"
#include <iostream>
#include <iomanip>
#include <cstdlib>
#include <vector>
#include <array>
using namespace APEX::Compressor;
constexpr double pi=3.14159265358979323846;
int checks=0;
void check(bool ok,const char* name){++checks;if(!ok){std::cerr<<"FAIL "<<name<<"\n";std::exit(1);}}
struct Result {double h2,h3,gain,gr,dc;};
template<class Core> Result measure(int fs,double pr,double level,bool color=true){
    Core c;OptoParameters p;p.peakReduction=pr;p.gainDb=14.5;p.colorEnabled=color;c.setParameters(p);c.prepare(fs);
    constexpr int block=128;
    std::array<float,block> audio{};
    const int total=fs*4/block*block;
    double re[4]{},im[4]{},dc=0;int count=0;
    const double a=std::pow(10.,level/20.);
    for(int i=0;i<total;i+=block){
        for(int j=0;j<block;++j)audio[j]=float(a*std::sin(2*pi*1000*(i+j)/fs));
        c.process(audio.data(),nullptr,block);
        for(int j=0;j<block;++j)if(i+j>=total-fs){
            double y=audio[j],t=2*pi*1000*(i+j)/fs;check(std::isfinite(y),"finite tone");
            dc+=y; ++count;
            for(int h=1;h<=3;++h){re[h]+=y*std::cos(h*t);im[h]+=y*std::sin(h*t);}
        }
    }
    auto amp=[&](int h){return 2*std::hypot(re[h],im[h])/count;};
    auto db=[](double x){return 20*std::log10(std::max(x,1e-15));};
    return {db(amp(2)/amp(1)),db(amp(3)/amp(1)),db(amp(1)/a),c.getGainReductionDb(),dc/count};
}
int main(){
    std::cout<<std::setprecision(10);
    for(double level:{-40.,-30.,-24.,-20.,-18.,-12.,-6.})for(double pr:{0.,25.}){
        auto a=measure<ApexOptoLevelerCore>(48000,pr,level),b=measure<Stage133OptoCandidate>(48000,pr,level);
        std::cout<<"CASE pr="<<pr<<" level="<<level<<" baselineH2="<<a.h2<<" baselineH3="<<a.h3<<" candidateH2="<<b.h2<<" candidateH3="<<b.h3<<" baselineGain="<<a.gain<<" candidateGain="<<b.gain<<" dc="<<b.dc<<" gr="<<b.gr<<"\n";
        check(a.gr==b.gr,"optical meter exact");
        if(level<=-18)check(std::abs(a.gain-b.gain)<0.1,"quiet gain");
        if(level>=-12){check(std::abs(a.h2-b.h2)<.01,"strong H2 preserved");check(std::abs(a.h3-b.h3)<.01,"strong H3 preserved");}
        if(pr==0 && level==-30){check(std::abs(b.h2+62.27)<.5,"held-out -30 H2");check(std::abs(b.h3+79.96)<6.12,"held-out -30 H3");}
        if(pr==0 && level==-18){check(std::abs(b.h2+50.87)<.5,"held-out -18 H2");check(std::abs(b.h3+78.01)<3.824,"held-out -18 H3");}
    }
    for(int fs:{44100,48000,96000})for(bool color:{false,true}){
        ApexOptoLevelerCore a;Stage133OptoCandidate b;OptoParameters p;p.peakReduction=25;p.gainDb=14.5;p.colorEnabled=color;
        a.setParameters(p);b.setParameters(p);a.prepare(fs);b.prepare(fs);
        double prev=0,maxDelta=0,maxResidual=0;
        for(int i=0;i<fs*3;++i){
            double t=double(i)/fs,amp=.01+.34*(.5-.5*std::cos(2*pi*t));
            float x=float(amp*std::sin(2*pi*317*t)),y=x;
            a.process(&x,nullptr,1);b.process(&y,nullptr,1);
            check(std::isfinite(y),"transition finite");check(a.getGainReductionDb()==b.getGainReductionDb(),"transition optical exact");
            if(!color)check(x==y,"Color-off PCM bit exact");
            double residual=double(y)-x;maxDelta=std::max(maxDelta,std::abs(residual-prev));maxResidual=std::max(maxResidual,std::abs(residual));prev=residual;
        }
        std::cout<<"TRANSITION fs="<<fs<<" color="<<color<<" maxResidual="<<maxResidual<<" maxResidualStep="<<maxDelta<<"\n";
        check(maxDelta<.05,"bounded candidate residual step");
    }
    std::cout<<"PASS "<<checks<<" checks\n";
}

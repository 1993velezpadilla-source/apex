#include "stage188-generated.h"
#include <array>
#include <complex>
#include <iostream>
#include <iomanip>
#include <cstdlib>
using namespace APEX::Compressor;
constexpr int fs=48000;
constexpr double pi=3.14159265358979323846;
template<class Core>void run(const char* name,int pr,int level,bool limit){
 OptoParameters p;p.peakReduction=pr;p.gainDb=14.5;p.limit=limit;
 Core a;Stage184OptoCandidate ref;a.setParameters(p);ref.setParameters(p);a.prepare(fs);ref.prepare(fs);
 if(a.latencySamples()!=87||a.latencySamples()!=ref.latencySamples())std::exit(1);
 std::array<std::complex<double>,5> h{};
 double amp=std::pow(10.,level/20.);
 for(int i=0;i<4*fs+87;++i){
 float u=i<4*fs?float(amp*std::sin(2*pi*1000*i/fs)):0.f,v=u;
 a.process(&u,nullptr,1);ref.process(&v,nullptr,1);
 if(!std::isfinite(u)||a.getGainReductionDb()!=ref.getGainReductionDb())std::exit(2);
 int n=i-87;
 if(n>=3*fs&&n<4*fs)for(int k=0;k<5;++k)h[k]+=double(u)*std::polar(2./fs,-2*pi*1000*(k+1)*n/fs);
 }
 auto db=[](double x){return 20*std::log10(std::max(x,1e-15));};
 std::cout<<name<<","<<(limit?"Limit":"Compress")<<","<<pr/100.<<","<<level;
 for(int k=0;k<5;++k)std::cout<<","<<db(std::abs(h[k])/(k?std::abs(h[0]):amp));
 std::cout<<","<<std::arg(h[1])<<"\n";
}
int main(){
 std::cout<<std::setprecision(15)<<"variant,mode,pr,level,h1,h2,h3,h4,h5,h2phase\n";
 for(bool limit:{false,true})for(int pr:{0,25})for(int level:{-30,-12,-6,0}){
 run<Stage184OptoCandidate>("baseline",pr,level,limit);
 run<NoPreBias>("no-pre",pr,level,limit);
 run<NoPostBias>("no-post",pr,level,limit);
 run<NoBothBias>("no-both",pr,level,limit);
 }
}

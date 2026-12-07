#include "stage184-generated.h"
#include <complex>
#include <array>
#include <iostream>
#include <iomanip>
#include <cmath>
#include <cstdlib>
using namespace APEX::Compressor;
int main(){
 constexpr int fs=48000;constexpr double pi=3.14159265358979323846;
 std::cout<<std::setprecision(15)<<"kind,mode,pr,level,h1,h2,h3,evenH2,oddH2,evenRms,oddRms\n";
 auto run=[&](const char* kind,bool limit,int pr,int level){
  OptoParameters p;p.peakReduction=pr;p.gainDb=14.5;p.limit=limit;
  Stage184OptoCandidate a,b;a.setParameters(p);b.setParameters(p);a.prepare(fs);b.prepare(fs);
  const int latency=a.latencySamples();
  if(latency!=87||b.latencySamples()!=latency)std::exit(1);
  using C=std::complex<double>;std::array<C,3> h{};C eh{},oh{};double es=0,os=0;
  const double amp=std::pow(10.,level/20.);
  for(int i=0;i<4*fs+latency;++i){
   float u=i<4*fs?float(amp*std::sin(2*pi*1000*i/fs)):0.f,v=-u;
   a.process(&u,nullptr,1);b.process(&v,nullptr,1);
   if(!std::isfinite(u)||!std::isfinite(v)||a.getGainReductionDb()!=b.getGainReductionDb())std::exit(2);
   const int n=i-latency;
   if(n<3*fs||n>=4*fs)continue;
   double e=(double(u)+v)*.5,o=(double(u)-v)*.5;es+=e*e;os+=o*o;
   for(int k=0;k<3;++k)h[k]+=double(u)*std::polar(2./fs,-2*pi*1000*(k+1)*n/fs);
   auto z=std::polar(2./fs,-2*pi*2000*n/fs);eh+=e*z;oh+=o*z;
  }
  auto db=[](double x){return 20*std::log10(std::max(x,1e-15));};
  std::cout<<kind<<","<<(limit?"Limit":"Compress")<<","<<pr/100.<<","<<level<<","<<db(std::abs(h[0])/amp)<<","<<db(std::abs(h[1])/std::abs(h[0]))<<","<<db(std::abs(h[2])/std::abs(h[0]))<<","<<db(std::abs(eh)/std::abs(h[0]))<<","<<db(std::abs(oh)/std::abs(h[0]))<<","<<db(std::sqrt(es/fs))<<","<<db(std::sqrt(os/fs))<<"\n";
 };
 for(int pr:{0,25})for(int level=-60;level<=0;level+=6)run("input-level",false,pr,level);
 for(bool limit:{false,true})for(int pr=0;pr<=100;pr+=10)run("peak-reduction",limit,pr,-12);
}

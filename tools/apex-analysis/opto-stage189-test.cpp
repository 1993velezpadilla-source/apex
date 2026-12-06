#include "stage189-generated.h"
#include "stage184-generated.h"
#include <array>
#include <complex>
#include <iostream>
#include <iomanip>
#include <cmath>
#include <cstdlib>
using namespace APEX::Compressor;
int main(){
 constexpr int fs=48000;
 constexpr double pi=3.14159265358979323846;
 constexpr std::array<int,5> starts{24000,72000,120000,144000,163200};
 std::cout<<std::setprecision(15)<<"pr,level,start,oldH1,oldH2,oldH3,newH1,newH2,newH3\n";
 for(double pr:{0.,25.})for(double level:{-30.,-24.,-18.,-12.,-6.,0.}){
  OptoParameters p;p.peakReduction=pr;p.gainDb=14.5;
  Stage184OptoCandidate a;Stage189OptoCandidate b;
  a.setParameters(p);b.setParameters(p);a.prepare(fs);b.prepare(fs);
  int lat=a.latencySamples();
  if(lat!=b.latencySamples()||lat!=87)return 1;
  using C=std::complex<double>;
  std::array<std::array<C,3>,5> x{},y{};
  const double amp=std::pow(10.,level/20.);
  for(int i=0;i<starts.back()+fs+lat;++i){
   float u=i<starts.back()+fs?float(amp*std::sin(2*pi*1000*i/fs)):0.f,v=u;
   a.process(&u,nullptr,1);b.process(&v,nullptr,1);
   if(!std::isfinite(u)||!std::isfinite(v)||a.getGainReductionDb()!=b.getGainReductionDb())return 2;
   const int n=i-lat;
   for(size_t w=0;w<starts.size();++w)if(n>=starts[w]&&n<starts[w]+fs){
    for(int h=0;h<3;++h){const auto e=std::polar(2./fs,-2*pi*1000*(h+1)*n/fs);x[w][h]+=double(u)*e;y[w][h]+=double(v)*e;}
   }
  }
  auto db=[](double v){return 20*std::log10(std::max(v,1e-15));};
  for(size_t w=0;w<starts.size();++w){
   std::cout<<pr/100<<","<<level<<","<<double(starts[w])/fs;
   for(auto const* z:{&x,&y})for(int h=0;h<3;++h)std::cout<<","<<db(std::abs((*z)[w][h])/(h?std::abs((*z)[w][0]):amp));
   std::cout<<"\n";
  }
 }
}

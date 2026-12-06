#include "opto-stage192-wrapper.h"
#include "opto-stage176-wrapper.h"
#include <array>
#include <complex>
#include <iostream>
#include <iomanip>
#include <cstdlib>
using namespace APEX::Compressor;
template<class Core>std::array<double,3> measure(OptoParameters p,double db){
 constexpr int fs=48000;constexpr double pi=3.14159265358979323846;
 Core c;c.setParameters(p);c.prepare(fs);
 int lat=c.latencySamples();if(lat!=111)std::exit(1);
 double amp=std::pow(10.,db/20.);std::array<std::complex<double>,3> h{};
 for(int i=0;i<4*fs+lat;++i){
 float u=i<4*fs?float(amp*std::sin(2*pi*1000*i/fs)):0.f;c.process(&u,nullptr,1);
 if(!std::isfinite(u))std::exit(2);
 int n=i-lat;if(n>=3*fs&&n<4*fs)for(int k=0;k<3;++k)h[k]+=double(u)*std::polar(2./fs,-2*pi*1000*(k+1)*n/fs);
 }
 std::array<double,3> r{};for(int k=0;k<3;++k)r[k]=20*std::log10(std::max(1e-15,std::abs(h[k])/(k?std::abs(h[0]):amp)));return r;
}
int main(){
 std::cout<<std::setprecision(15)<<"pr,gain,level,oldH1,oldH2,oldH3,newH1,newH2,newH3\n";
 for(double pr:{0.,25.,50.})for(double gain:{14.5,19.,22.})for(double level:{-30.,-12.,-6.,0.}){
 OptoParameters p;p.peakReduction=pr;p.gainDb=gain;
 auto a=measure<apex::research::stage176::Candidate>(p,level),b=measure<apex::research::stage192::Candidate>(p,level);
 std::cout<<pr<<","<<gain<<","<<level;for(auto v:a)std::cout<<","<<v;for(auto v:b)std::cout<<","<<v;std::cout<<"\n";
 }
}

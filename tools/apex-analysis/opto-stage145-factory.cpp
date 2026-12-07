#include "stage143-generated.h"
#include <array>
#include <complex>
#include <iostream>
#include <iomanip>
#include <stdexcept>
using namespace APEX::Compressor;
using C=std::complex<double>;
constexpr double pi=3.14159265358979323846;
template<class T> std::array<double,3> measure(int hz,double level,bool limit,bool dual){
 T c;OptoParameters p;p.peakReduction=25;p.gainDb=14.5;p.limit=limit;c.setParameters(p);c.prepare(48000);
 constexpr int fs=48000;std::array<C,3> bins{};double A=std::pow(10.,level/20.);
 std::array<int,3> freq=dual?std::array<int,3>{1000,100,900}:std::array<int,3>{hz,2*hz,3*hz};
 for(int i=0;i<fs*4;++i){double t=2*pi*i/fs;float x=float(dual?A*.5*(std::sin(1000*t)+std::sin(1100*t)):A*std::sin(hz*t));c.process(&x,nullptr,1);if(!std::isfinite(x))throw std::runtime_error("nonfinite");if(i<3*fs)continue;for(int k=0;k<3;++k)bins[k]+=double(x)*std::polar(2./fs,-freq[k]*t);}
 auto db=[](double x){return 20*std::log10(std::max(x,1e-15));};
 double f=std::abs(bins[0]);return {db(f/(dual?A*.5:A)),db(std::abs(bins[1])/f),db(std::abs(bins[2])/f)};
}
int main(){std::cout<<std::setprecision(9);int n=0;
 for(bool limit:{false,true})for(int hz:{100,1000,5000})for(double level:{-40.,-30.,-24.,-18.,-15.,-12.,-9.,-6.}){
 auto a=measure<ApexOptoLevelerCore>(hz,level,limit,false),b=measure<Stage143OptoCandidate>(hz,level,limit,false);
 std::cout<<"FACTORY mode="<<(limit?"Limit":"Comp")<<" hz="<<hz<<" level="<<level;
 for(int k=0;k<3;++k)std::cout<<" base"<<k<<"="<<a[k]<<" candidate"<<k<<"="<<b[k];
 if(hz==1000&&level==-12){std::array<double,3> ref=limit?std::array<double,3>{13.74,-55.93,-39.78}:std::array<double,3>{13.82,-57.27,-39.40};for(int k=0;k<3;++k)std::cout<<" silver"<<k<<"="<<ref[k]<<" error"<<k<<"="<<b[k]-ref[k];}
 std::cout<<"\n";++n;}
 for(bool limit:{false,true})for(double level:{-30.,-18.,-12.,-6.}){auto a=measure<ApexOptoLevelerCore>(1000,level,limit,true),b=measure<Stage143OptoCandidate>(1000,level,limit,true);std::cout<<"IMD mode="<<(limit?"Limit":"Comp")<<" level="<<level<<" base100="<<a[1]<<" candidate100="<<b[1]<<" base900="<<a[2]<<" candidate900="<<b[2]<<"\n";++n;}
 std::cout<<"PASS "<<n<<" finite factory characterization cases; no new Silver measurements\n";
}

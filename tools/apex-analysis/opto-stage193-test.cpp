#include "opto-stage192-wrapper.h"
#include "opto-stage176-wrapper.h"
#include "stage184-generated.h"
#include <array>
#include <complex>
#include <iostream>
#include <iomanip>
#include <cstdlib>
using namespace APEX::Compressor;
template<class Core>void measure(const char* name,OptoParameters p,double db){
 constexpr int fs=48000;constexpr double pi=3.14159265358979323846;
 Core c;c.setParameters(p);c.prepare(fs);
 int lat=c.latencySamples();if(lat!=87&&lat!=111)std::exit(1);
 double amp=std::pow(10.,db/20.);std::array<std::complex<double>,15> h{};
 for(int i=0;i<4*fs+lat;++i){
 float u=i<4*fs?float(amp*std::sin(2*pi*1000*i/fs)):0.f;c.process(&u,nullptr,1);
 if(!std::isfinite(u))std::exit(2);
 int n=i-lat;if(n>=3*fs&&n<4*fs)for(int k=0;k<15;++k)h[k]+=double(u)*std::polar(2./fs,-2*pi*1000*(k+1)*n/fs);
 }
 auto d=[](double x){return 20*std::log10(std::max(x,1e-15));};
 double thd=0;for(int k=1;k<15;++k)thd+=std::norm(h[k]);
 std::cout<<name<<","<<d(std::abs(h[0])/amp)<<","<<d(std::abs(h[1])/std::abs(h[0]))<<","<<d(std::abs(h[2])/std::abs(h[0]))<<","<<d(std::sqrt(thd)/std::abs(h[0]))<<"\n";
}
int main(int argc,char** argv){
 if(argc!=4)return 1;
 OptoParameters p;p.peakReduction=std::stod(argv[1]);p.gainDb=std::stod(argv[2]);double level=std::stod(argv[3]);
 std::cout<<std::setprecision(15)<<"model,h1,h2,h3,thd15\n";
 measure<Stage157OptoCandidate>("stage157",p,level);
 measure<apex::research::stage176::Candidate>("stage180",p,level);
 measure<Stage189OptoCandidate>("stage189",p,level);
 measure<apex::research::stage192::Candidate>("stage192",p,level);
}

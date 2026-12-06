#include "stage157-generated.h"
#include "stage184-generated.h"
#include <complex>
#include <iostream>
#include <iomanip>
#include <cstdlib>
using namespace APEX::Compressor;
int main(){
 std::cout<<std::setprecision(15)<<"rate,mode,pr,hz,old,new\n";
 for(int fs:{44100,48000,96000})for(bool limit:{false,true})for(double pr:{0.,25.})for(int hz:{20,31,50,80,100,160,250,400,630,800,1000,1250,2000,3150,4000,5000,6300,8000,10000,12500,16000,18000,20000}){
 OptoParameters p;p.peakReduction=pr;p.gainDb=14.5;p.limit=limit;
 Stage157OptoCandidate a;Stage184OptoCandidate b;a.setParameters(p);b.setParameters(p);a.prepare(fs);b.prepare(fs);
 if(a.latencySamples()!=b.latencySamples())return 1;
 std::complex<double> x{},y{};double A=std::pow(10.,-30./20.);
 for(int i=0;i<4*fs;++i){
 double t=2*3.14159265358979323846*hz*i/fs;float u=float(A*std::sin(t)),v=u;
 a.process(&u,nullptr,1);b.process(&v,nullptr,1);
 if(!std::isfinite(v)||a.getGainReductionDb()!=b.getGainReductionDb())return 2;
 if(i>=3*fs){auto e=std::polar(2./fs,-t);x+=double(u)*e;y+=double(v)*e;}
 }
 std::cout<<fs<<","<<(limit?"Limit":"Compress")<<","<<pr/100<<","<<hz<<","<<20*std::log10(std::abs(x)/A)<<","<<20*std::log10(std::abs(y)/A)<<"\n";
 }
}

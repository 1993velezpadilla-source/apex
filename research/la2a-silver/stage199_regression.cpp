#include "../../My DAW/DAW_Core/Source/CompressorCore/ApexOptoLevelerCore.h"
#include <iostream>
#include <vector>
#include <cmath>
#include <iomanip>
int main(){
 constexpr int sr=48000,n=sr*3;
 constexpr double pi=3.14159265358979323846;
 for(int level:{-48,-36,-30,-24,-18,-12,-6,-3})
 for(int hz:{20,30,50,80,100,160,250,400,630,1000,1600,2500,4000,6300,10000,12500,16000,20000}){
 APEX::Compressor::ApexOptoLevelerCore c;
 c.setZeroLatencyMode(true);c.prepare(sr);
 APEX::Compressor::OptoParameters p;p.peakReduction=25;p.gainDb=14.5;c.setParameters(p);
 std::vector<float> l(n),r(n);
 double a=std::pow(10.,level/20.);
 for(int i=0;i<n;i++)l[i]=r[i]=float(a*std::sin(2*pi*hz*i/sr));
 for(int i=0;i<n;i+=512)c.process(l.data()+i,r.data()+i,std::min(512,n-i));
 double re=0,im=0,peak=0;
 for(int i=2*sr;i<n;i++){re+=l[i]*std::cos(2*pi*hz*i/sr);im+=l[i]*std::sin(2*pi*hz*i/sr);peak=std::max(peak,std::abs(double(l[i])));}
 double gain=20*std::log10(2*std::hypot(re,im)/sr/a);
 if(!std::isfinite(gain)||c.latencySamples()!=0)return 1;
 std::cout<<std::setprecision(12)<<level<<","<<hz<<","<<gain<<","<<20*std::log10(peak/a)<<"\n";
 }
}

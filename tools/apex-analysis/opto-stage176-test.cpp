#include "opto-stage176-wrapper.h"
#include <iostream>
#include <vector>
#include <cstdlib>
using apex::research::stage176::Candidate;
using APEX::Compressor::Stage157OptoCandidate;
using APEX::Compressor::OptoParameters;
int main(){unsigned long long checks=0;auto check=[&](bool x){++checks;if(!x)std::exit(1);};
for(double fs:{44100.,48000.,96000.})for(bool zero:{false,true})for(int mode=0;mode<5;++mode){
 OptoParameters p;p.gainDb=mode==0?8:22;p.peakReduction=50;p.colorEnabled=mode!=1;p.bypass=mode==2;p.mix=mode==3?0:1;
 Candidate a,b;Stage157OptoCandidate ref;
 a.prepare(fs);b.prepare(fs);ref.prepare(fs);a.setZeroLatencyMode(zero);b.setZeroLatencyMode(zero);ref.setZeroLatencyMode(zero);a.setParameters(p);b.setParameters(p);ref.setParameters(p);
 check(a.latencySamples()==ref.latencySamples()+(zero?0:24));
 std::vector<float>x(8192),y(8192),z(8192);
 for(size_t i=0;i<x.size();++i){x[i]=static_cast<float>(.8*std::sin(.13*i));}y=x;z=x;
 a.process(x.data(),nullptr,x.size());ref.process(z.data(),nullptr,z.size());
 for(size_t i=0;i<y.size();i+=37)b.process(y.data()+i,nullptr,std::min<size_t>(37,y.size()-i));
 for(size_t i=0;i<x.size();++i){check(std::isfinite(x[i])&&x[i]==y[i]);if(zero||mode!=4)check(x[i]==(zero?z[i]:(i>=24?z[i-24]:0)));}
 check(a.getGainReductionDb()==ref.getGainReductionDb());
 }
 std::cout<<"PASS "<<checks<<" checks\n";}

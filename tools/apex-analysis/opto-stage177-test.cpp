#include "opto-stage176-wrapper.h"
#include <iostream>
#include <vector>
#include <cstdlib>
using apex::research::stage176::Candidate;
using APEX::Compressor::Stage157OptoCandidate;
using APEX::Compressor::OptoParameters;
int main(){
 unsigned long long checks=0;auto check=[&](bool b){++checks;if(!b){std::cerr<<"FAIL "<<checks<<"\n";std::exit(1);}};
 for(double fs:{44100.,48000.,96000.})for(bool zero:{false,true}){
 Candidate a,b;Stage157OptoCandidate ref;a.prepare(fs);b.prepare(fs);ref.prepare(fs);
 a.setZeroLatencyMode(zero);b.setZeroLatencyMode(zero);ref.setZeroLatencyMode(zero);
 constexpr int N=65536,B=4096;std::vector<float> l(N),r(N),u(N),v(N),x(N),y(N);
 for(int i=0;i<N;++i){l[i]=.6f*std::sin(.071*i);r[i]=.4f*std::cos(.093*i);}u=x=l;v=y=r;
 double maxdiff=0;
 for(int i=0;i<N;i+=B){
 OptoParameters p;p.peakReduction=50;p.gainDb=(i/B)%2?22:8;p.colorEnabled=(i/B)%4!=2;p.bypass=(i/B)%5==3;p.mix=(i/B)%6==4?.5:1.;
 a.setParameters(p);b.setParameters(p);ref.setParameters(p);
 a.process(l.data()+i,r.data()+i,B);ref.process(x.data()+i,y.data()+i,B);
 for(int j=i;j<i+B;j+=37)b.process(u.data()+j,v.data()+j,std::min(37,i+B-j));
 check(a.getGainReductionDb()==ref.getGainReductionDb());
 for(int j=i;j<i+B;++j){check(std::isfinite(l[j])&&std::isfinite(r[j]));check(l[j]==u[j]&&r[j]==v[j]);if(zero)check(l[j]==x[j]&&r[j]==y[j]);else if(j>=24)maxdiff=std::max(maxdiff,std::abs(double(l[j])-x[j-24]));}
 }
 std::cout<<"fs="<<fs<<" zero="<<zero<<" max_residual_delta="<<maxdiff<<"\n";
 // Settled disabled paths must converge to delayed reference.
 OptoParameters p;p.gainDb=22;p.bypass=true;a.setParameters(p);ref.setParameters(p);
 std::vector<float> c(32768,.3f),d=c;a.process(c.data(),nullptr,c.size());ref.process(d.data(),nullptr,d.size());
 for(size_t j=16384;j<c.size();++j)check(std::abs(c[j]-d[j-(zero?0:24)])<1e-6);
 }
 std::cout<<"PASS "<<checks<<" checks\n";
}

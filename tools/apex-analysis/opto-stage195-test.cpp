#include "stage194-generated.h"
#include "stage184-generated.h"
#include "stage189-generated.h"
#include <iostream>
#include <vector>
#include <cstdlib>
#include <iomanip>
#include <algorithm>
#include <cmath>
#include <cstdint>
using namespace APEX::Compressor;
int main(){
 unsigned long long checks=0;
 auto check=[&](bool ok,const char* what){++checks;if(!ok){std::cerr<<"FAIL "<<what<<" check "<<checks<<"\n";std::exit(1);}};
 std::cout<<std::setprecision(12);
 for(double fs:{44100.,48000.,96000.})for(bool zero:{false,true}){
  Stage194OptoCandidate a,b;Stage184OptoCandidate ref;
  a.prepare(fs);b.prepare(fs);ref.prepare(fs);
  a.setZeroLatencyMode(zero);b.setZeroLatencyMode(zero);ref.setZeroLatencyMode(zero);
  check(a.latencySamples()==ref.latencySamples()&&a.latencySamples()==b.latencySamples(),"latency");
  constexpr int B=4096,N=B*32;
  std::vector<float> l(N),r(N),u,v,x,y;
  for(int i=0;i<N;++i){
   const double env=(i/B)%4==0?.08:(i/B)%4==1?.5:(i/B)%4==2?.85:.3;
   l[i]=float(env*(.75*std::sin(.071*i)+.25*std::sin(.103*i)));
   r[i]=float(env*.65*std::cos(.093*i));
  }
  u=x=l;v=y=r;double maxDelta=0;
  for(int i=0;i<N;i+=B){
   const int k=i/B;OptoParameters p;
   p.peakReduction=(k%4==0?0:k%4==1?25:k%4==2?40:20);
   p.gainDb=std::array<double,8>{8.,14.5,15.,15.5,16.,19.,22.,14.5}[k%8];
   p.limit=k%2;p.colorEnabled=k%7!=3;p.bypass=k%9==5;p.mix=k%5==4?.5:1.;
   a.setParameters(p);b.setParameters(p);ref.setParameters(p);
   a.process(l.data()+i,r.data()+i,B);ref.process(x.data()+i,y.data()+i,B);
   for(int j=i;j<i+B;j+=37)b.process(u.data()+j,v.data()+j,std::min(37,i+B-j));
   check(a.getGainReductionDb()==ref.getGainReductionDb()&&a.getGainReductionDb()==b.getGainReductionDb(),"GR");
   for(int j=i;j<i+B;++j){
    check(std::isfinite(l[j])&&std::isfinite(r[j]),"finite");
    check(l[j]==u[j]&&r[j]==v[j],"block invariance");
    maxDelta=std::max({maxDelta,std::abs(double(l[j])-x[j]),std::abs(double(r[j])-y[j])});
   }
  }
  OptoParameters p;p.peakReduction=25;p.gainDb=14.5;p.bypass=true;
  a.setParameters(p);ref.setParameters(p);
  const int tail=int(fs*2);std::vector<float> c(tail,.4f),d=c;
  a.process(c.data(),nullptr,tail);ref.process(d.data(),nullptr,tail);
  for(int j=tail/2;j<tail;++j)check(c[j]==d[j]&&c[j]==.4f,"settled bypass");
  // Fresh reset of identical params must be bit-identical to another fresh core.
  p.bypass=false;a.setParameters(p);a.reset();
  Stage194OptoCandidate fresh;fresh.setParameters(p);fresh.prepare(fs);fresh.setZeroLatencyMode(zero);fresh.reset();
  c.assign(tail,0.f);for(int j=0;j<tail;++j)c[j]=float(.5*std::sin(.131*j));d=c;
  a.process(c.data(),nullptr,tail);fresh.process(d.data(),nullptr,tail);
  for(int j=0;j<tail;++j)check(c[j]==d[j],"reset parity");
  // No DC injection after reset under silence.
  a.reset();c.assign(tail,0.f);a.process(c.data(),nullptr,tail);
  for(float z:c)check(z==0.f,"silent reset");
  // Dedicated gain guard transition: maintain a hot tone and fixed PR.
  Stage194OptoCandidate guarded;Stage184OptoCandidate uncorrected;Stage189OptoCandidate dynamic;
  p.peakReduction=25;p.gainDb=14.5;
  guarded.setParameters(p);uncorrected.setParameters(p);dynamic.setParameters(p);
  guarded.prepare(fs);uncorrected.prepare(fs);dynamic.prepare(fs);
  guarded.setZeroLatencyMode(zero);uncorrected.setZeroLatencyMode(zero);dynamic.setZeroLatencyMode(zero);
  double maxStep=0.,previous=0.;int64_t frame=0;
  for(double gain:{14.5,15.,15.5,16.,22.,14.5}){
   p.gainDb=gain;guarded.setParameters(p);uncorrected.setParameters(p);dynamic.setParameters(p);
   const int duration=int(fs*3);
   double settledError=0.;
   for(int n=0;n<duration;++n,++frame){
    float f=float(.5*std::sin(6.283185307179586*1000.*frame/fs)),g=f,h=f;
    guarded.process(&f,nullptr,1);uncorrected.process(&g,nullptr,1);dynamic.process(&h,nullptr,1);
    check(std::isfinite(f)&&std::isfinite(g)&&std::isfinite(h),"guard finite");
    check(guarded.getGainReductionDb()==uncorrected.getGainReductionDb(),"guard GR");
    double delta=double(f)-g;maxStep=std::max(maxStep,std::abs(delta-previous));previous=delta;
    if(n>=duration-int(fs*.25)&&(gain>=16.||gain==14.5)){
      settledError=std::max(settledError,std::abs(double(f)-(gain>=16.?g:h)));
      check(std::abs(double(f)-(gain>=16.?g:h))<2e-6,"guard settled endpoint");
    }
   }
   std::cout<<"guard rate="<<fs<<" zero="<<zero<<" gain="<<gain<<" endpoint_error="<<settledError<<" endpoint_tested="<<(gain>=16.||gain==14.5)<<"\n";
  }
  std::cout<<"guard max_delta_step="<<maxStep<<"\n";
  std::cout<<"rate="<<fs<<" zero="<<zero<<" max_candidate_delta="<<maxDelta<<"\n";
 }
 std::cout<<"PASS "<<checks<<" checks\n";
}

#include "ParametricEQDenseLinearPhase.h"
#include <chrono>
#include <iostream>
#include <iomanip>
#include <memory>
using namespace APEX::ParametricEQ;
int main(){
 std::cout<<std::setprecision(12);
 auto a=std::make_unique<LinearPhaseKernels>(),b=std::make_unique<LinearPhaseKernels>();
 DenseLinearPhaseKernelBuilder builder;
 for(double rate:{44100.,48000.,96000.,192000.})
 for(auto mode:{DesignMode::Realtime,DesignMode::AnalogMatched})
 for(int scenario=0;scenario<7;++scenario){
  std::array<BandSettings,kMaxBands> settings{};
  int count=scenario==0?0:scenario==1?1:scenario==2?6:24;
  for(int i=0;i<count;++i){
   auto& x=settings[i];x.enabled=true;x.frequencyHz=20.*std::pow(2.,i/2.5);x.q=1.+i%10;x.gainDb=i%2?-4.:6.;
   x.shape=scenario==4?static_cast<FilterShape>(i%10):FilterShape::Bell;
   x.placement=scenario>=3?static_cast<ChannelPlacement>(i%5):ChannelPlacement::Stereo;
   x.slopeDbPerOctave=6.+i*3.;
   if(i%11==10 || scenario==5)x.bypassed=true;
   if(scenario==6)x.enabled=false;
  }
  double worst=0;std::array<double,3> old{},fast{};
  for(int trial=0;trial<3;++trial){
   for(int order=0;order<2;++order){
    bool opt=(trial+order)%2!=0;
    auto t=std::chrono::steady_clock::now();
    builder.build(settings,mode,rate,opt?*b:*a,true,262144,true,opt);
    auto ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-t).count();
    (opt?fast:old)[trial]=ms;
   }
   if(a->hasCrossfeed!=b->hasCrossfeed)return 2;
   const double* x[]={a->ll.data(),a->lr.data(),a->rl.data(),a->rr.data()};
   const double* y[]={b->ll.data(),b->lr.data(),b->rl.data(),b->rr.data()};
   for(int p=0;p<4;++p)for(int i=0;i<kLinearPhaseKernelLength;++i){
    if(!std::isfinite(x[p][i])||!std::isfinite(y[p][i]))return 3;
    worst=std::max(worst,std::abs(x[p][i]-y[p][i]));
   }
   if(worst>1e-9)return 4;
  }
  std::sort(old.begin(),old.end());std::sort(fast.begin(),fast.end());
  std::cout<<"AUDIT014 rate="<<rate<<" mode="<<int(mode)<<" scenario="<<scenario<<" bands="<<count<<" max_tap_delta="<<worst<<" reference_ms="<<old[1]<<" optimized_ms="<<fast[1]<<" speedup="<<old[1]/fast[1]<<'\n';
 }
}

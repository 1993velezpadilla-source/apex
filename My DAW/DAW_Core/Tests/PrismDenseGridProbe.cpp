#include "ParametricEQDenseLinearPhase.h"
#include <chrono>
#include <iostream>
#include <iomanip>
#include <memory>
using namespace APEX::ParametricEQ;
using Complex=std::complex<double>;
int main(){
 std::cout<<std::setprecision(12);
 auto ref=std::make_unique<LinearPhaseKernels>(),test=std::make_unique<LinearPhaseKernels>();
 DenseLinearPhaseKernelBuilder builder;
 for(double rate:{44100.,48000.,96000.,192000.})
 for(auto mode:{DesignMode::Realtime,DesignMode::AnalogMatched})
 for(int scenario=0;scenario<7;++scenario){
  std::array<BandSettings,kMaxBands> settings{};
  int count=scenario<4?1:scenario==4?6:24;
  for(int i=0;i<count;++i){
   auto& x=settings[i];x.enabled=true;
   x.frequencyHz=scenario<4?(scenario==0?5.:scenario==1?20.:scenario==2?80.:1000.):20.*std::pow(2.,i/2.5);
   x.q=scenario==0?100.:scenario<4?10.:1.+i%10;
   x.gainDb=i%2?-4.:6.;
   x.shape=scenario==6?static_cast<FilterShape>(i%10):FilterShape::Bell;
   x.placement=scenario>=5?static_cast<ChannelPlacement>(i%5):ChannelPlacement::Stereo;
   x.slopeDbPerOctave=6.+i*3.;
  }
  builder.build(settings,mode,rate,*ref,true,262144);
  const double* a[]={ref->ll.data(),ref->lr.data(),ref->rl.data(),ref->rr.data()};
  int selected=0;
  for(int grid:{4096,8192,16384,32768,65536,131072,262144}){
   std::array<double,3> elapsed{};
   for(auto& ms:elapsed){auto t=std::chrono::steady_clock::now();builder.build(settings,mode,rate,*test,true,grid);ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-t).count();}
   std::sort(elapsed.begin(),elapsed.end());
   const double* b[]={test->ll.data(),test->lr.data(),test->rl.data(),test->rr.data()};
   double maxTap=0,maxTransferBound=0;
   for(int p=0;p<4;++p){
    double sum=0;
    for(int i=0;i<kLinearPhaseKernelLength;++i){
     if(!std::isfinite(a[p][i])||!std::isfinite(b[p][i]))return 2;
     double d=std::abs(a[p][i]-b[p][i]);maxTap=std::max(maxTap,d);sum+=d;
    }
    maxTransferBound=std::max(maxTransferBound,sum);
   }
   bool qualifies=maxTransferBound<=0.0001&&test->hasCrossfeed==ref->hasCrossfeed;
   if(grid==262144&&!qualifies)return 3;
   if(!selected&&qualifies)selected=grid;
   std::cout<<"AUDIT012 rate="<<rate<<" mode="<<int(mode)<<" scenario="<<scenario<<" grid="<<grid<<" max_tap_delta="<<maxTap<<" transfer_abs_bound="<<maxTransferBound<<" build_ms="<<elapsed[1]<<" qualifies="<<qualifies<<'\n';
  }
  std::cout<<"AUDIT012_SELECTION rate="<<rate<<" mode="<<int(mode)<<" scenario="<<scenario<<" grid="<<selected<<'\n';
 }
}

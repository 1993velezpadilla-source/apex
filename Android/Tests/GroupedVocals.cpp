#define APEX_LITE 1
#define JUCE_ANDROID 1
#define APEX_VOCAL_REST_TEST 1
#include "../../Research/LiveTuneV3/Prototype/VocalPlaybackCache.h"
#include <cstdio>
#include <vector>
#include <cstdlib>
using namespace apex::v3;
struct Renderer {
 VocalCorrectionPrototype e;
 std::unique_ptr<VocalPlaybackCache> p;
 Renderer(int sr,int size,bool ref) : p(VocalPlaybackCache::create(3800,size)) {
   e.prepare(sr,TransportProfile::Live750us,AcquisitionProfile::ExperimentalRecent10ms);
   if(ref)e.useReferenceForTests();
 }
 void render(int pos,int n,int group,float* x,Controls c,int loop) {
   for(int i=0;i<n;i+=group){
    const int m=std::min(group,n-i);
    if (!e.setControls(c)) std::abort();
    bool repeat=p->repeating(pos+i,m,loop);
    if(p->trySilentBlock(e,x+i,m,true))continue;
    for(int j=0;j<m;j+=256)
     p->render(e,x+i+j,std::min(256,m-j),pos+i+j,repeat,true);
   }
 }
};
int main(){
 unsigned long samples=0;
 for(int sr:{8000,44100,48000,88200,96000}){
   auto a=std::make_unique<Renderer>(sr,256,true);
   auto b=std::make_unique<Renderer>(sr,512,false);
   std::array<float,2048> x{},y{};
   unsigned seed=10;
   int len=sr*2;
   Controls c{};
   c.retuneMs=396;
   c.humanize=.8;
   c.flexTune=.2;
   for(int cycle=0;cycle<5;++cycle){
     for(int t=0;t<len;){
      seed=1664525*seed+1013904223;
      int n=std::min(std::array<int,12>{513,819,935,945,960,1023,1101,1141,1344,1537,1965,2048}[seed%12],len-t);
      for(int i=0;i<n;i++){
         const int j=t+i;
         double q=j*6.283185307*180.42/sr+1.4*std::sin(j*37./sr);
         x[i]=y[i]=(j>sr*.4&&j<sr*.8)||(j>sr*1.4&&j<sr*1.7)?0.f:float(.33*std::sin(q)+.04*std::cos(3*q));
      }
      if(seed%41==3)c.vocalRange=static_cast<VocalRange>(seed%4);
      a->render(t,n,256,x.data(),c,len);
      b->render(t,n,512,y.data(),c,len);
      if(!VocalPlaybackCache::sameState(a->e,b->e) || std::memcmp(x.data(),y.data(),4*n)) {
        std::printf("mismatch %d %d %d %d\n",sr,cycle,t,n);
        return 1;
      }
      t+=n;samples+=n;
     }
   }
 }
 std::printf("%lu samples exact, 256 reference vs 512 Lite groups with irregular tails and loop resets\n",samples);
}

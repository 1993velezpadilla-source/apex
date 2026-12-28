#include "ParametricEQEngine.h"
#include <cassert>
#include <cstdio>
#include <limits>
using namespace APEX::ParametricEQ;
int main(){
 uint32_t seed=987;
 auto value=[&]()->float{seed=1664525u*seed+1013904223u;return (int(seed>>16)-32768)/32768.f;};
 float a[2048],b[2048],g[2048];float *ch[2]={a,b}, *gains[kMaxBands];
 for(auto &v:gains)v=g;
 for(int rate:{8000,44100,48000,88200,96000,192000,384000}){
  Engine eq;
  eq.prepare(rate,512,2);
  for(int n=0;n<1600;++n){
    const int sizes[]={1,9,13,63,128,191,256,448,512,1024,2048};
    int m=sizes[n%11],count=n%13==0?1:2;
    if(n%113==0)eq.reset();
    if(n%5==0){
      for(int k=0;k<8;++k){
        BandSettings s;
        s.enabled=n%73!=0;s.bypassed=n%101==0;
        s.frequencyHz=50*std::pow(2.0,k)+value()*20;s.q=1.3+value();
        s.gainDb=value()*12;s.slopeDbPerOctave=22.53;
        if(n%4==0){s.placement=(ChannelPlacement)((n/4+k)%5);s.shape=(FilterShape)((n/4+k)%10);}
        assert(eq.setBand(k,s));
      }
    }
    for(int i=0;i<m;++i){a[i]=value();b[i]=value();g[i]=1+.2f*value();}
    if((n%8)==0){a[m/2]=std::numeric_limits<float>::quiet_NaN();b[m/2]=std::numeric_limits<float>::infinity();}
    if(n%17==0){a[m/2]=std::numeric_limits<float>::max();b[m/2]=-a[m/2];}
    eq.processWithDynamicGains(ch,count,m,(n%7)?0u:0x55u,gains);
    for(int c=0;c<count;++c)fwrite(ch[c],sizeof(float),m,stdout);
  }
 }
}

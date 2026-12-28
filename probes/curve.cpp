// Compile twice for the original and Lite implementations. Compare raw floats.
#include "G10CurveEngineCore.h"
#include <cstdio>
#include <ctime>
#include <random>
#include <vector>
#include <cstring>

using namespace APEX::G10;
int main(int argc,char**argv){
 
 FILE* f = argc>1 ? fopen(argv[1],"wb") : nullptr;
 std::mt19937 rng(8861); auto rv=[&](){return float(int32_t(rng()))*0x1p-31f;};
 float noise[2][4096],skip[4096]{};
 for(auto& ch:noise)for(float& u:ch)u=.15f*rv();
 float gain[]={-10.f,2.f,-2.f,0.f,0.f,0.f,4.f,6.f,5.f,9.f};
 float buf[2][4096]; float* ch[]={buf[0],buf[1]};
 constexpr int qs[]={1,2,3,4,13,31,32,43,65,79,125,128,256,447,480,512,960,1024,2048,4096};
 for(int mode=0;mode<(f?6:4);++mode)for(int c:{1,2}){
   double t=0,n=0,m=0;float guard=0;
   for(int rate:{88200,96000,176400,192000,384000,768000}){
      if(!f && rate!=96000)continue;
      G10CurveEngineCore e; e.prepare(rate,4096,c);
      for(int j=0;j<10;++j)e.setBandTargetGainDb(j, gain[j]);
      if(mode==0)e.reset();
      int rounds = f ? 60 : (mode==3 ? 160 : 1320);
      auto start=clock();
      for(int i=0;i<rounds;++i){
        int q= f ? qs[i%20] : 512;
        if(mode==1)e.setBandTargetGainDb(4,rv()*11.f);
        if(mode==2 || mode==4 || mode==5)for(int j=0;j<10;++j)if(mode==2 || rng()%6==0)e.setBandTargetGainDb(j,(rng()%5==0)?0.f:rv()*12.f);
        if(mode==3 && i%20==0){e.prepare(rate,4096,c); for(int j=0;j<10;++j)e.setBandTargetGainDb(j,i%40==0?gain[j]:0.f);}
        if(mode==4 && i%9==0){e.setBypassTarget(rng()%3==0);e.setInputTargetDb(rv()*12);e.setOutputTargetDb(rv()*5);}
        if(mode==5 && i%4==0){e.reset();for(int j=0;j<10;++j)e.setBandTargetGainDb(j,e.getBandSmoothedDb(j));}
        for(int j=0;j<c;++j)memcpy(ch[j], f&&i>200&&i<265 ? skip:noise[j], q*4);
        e.processBlock(ch,c,q);
        for(int j=0;j<c;++j){if(f){for(int u=0;u<q;++u)if(!std::isfinite(ch[j][u]))abort();fwrite(ch[j],4,q,f);}guard+=ch[j][q-1];}
        n+=q*c;m++;
      }t+=1.e6*(clock()-start)/CLOCKS_PER_SEC;
   }
   if(!f)printf("%s %d mode=%d: %.2f us/block %.1f ns/frame %.3e\n",argv[0],c,mode,t/m,t*1000/n,guard);
 }
 if(f)fclose(f);
}

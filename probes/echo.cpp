#include "ApexReverieEngine.h"
#include "ApexBubblegumDelayEngine.h"
#include <array>
#include <cstdio>
#include <ctime>
#include <cstring>
#include <cstdlib>
#include <cmath>
#include <limits>
#include <cstdint>
#ifdef __SSE__
#include <xmmintrin.h>
#endif
static double t(){return clock() * (1.0 / CLOCKS_PER_SEC);}
int main(int argc,char**argv){
#ifdef __SSE__
_mm_setcsr(_mm_getcsr()|0x8040);
#endif
  FILE* f=argc>1?fopen(argv[1],"wb"):nullptr;
  unsigned x=13;
  auto u=[&](){x=1664525*x+1013904223;return (x>>8)*0x1p-24f;};
  for(int mode=0;mode<10;++mode){
    if(!f&& mode==8) continue;
    double seconds=0;
    double sum=0; int total=0;
    for(int rate:{44100,48000,96000}){
     if(!f&&rate!=48000)continue;
     APEX::Reverie::Engine rev;
     APEX::Delay::Engine echo;
     APEX::Reverie::Settings rs;
     APEX::Delay::Settings ds;
     if(mode==1) rs.modulation=0;
     if(mode==4) {ds.modulationDepth=.57f;ds.analog=3;ds.lowpassHz=5200;ds.highpassHz=90;ds.pingPong=true;ds.lofi=true;}
     if(mode==5) {ds.sync=0;ds.timeMs=255.79f;}
     if(mode==6) {ds.sync=1;ds.analog=1;ds.pingPong=true;ds.lowpassHz=6000;}
     if(mode<3){rev.setSettings(rs);rev.prepare(rate);}else {echo.setSettings(ds);echo.prepare(rate);}
     float srcL[1024],srcR[1024], l[1024],r[1024];
     for(int i=0;i<1024;++i){srcL[i]=u()-.5f;srcR[i]=u()-.5f;}
     for(int i=0;i<(f?912:6600);++i){
       int n=f?std::array<int,12>{1,16,32,64,128,192,240,256,480,512,768,1024}[i%12]:256;
       memcpy(l,srcL,n*sizeof(float));memcpy(r,srcR,n*sizeof(float));
       if(f){
          if(i>600&&i<1000){memset(l,0,n*sizeof(float));memset(r,0,n*sizeof(float));}
          if(i%437==0) {if(mode<3)rev.reset();else echo.reset();}
          if(i%111==90){l[0]=std::numeric_limits<float>::infinity();r[0]=std::numeric_limits<float>::quiet_NaN();}
       }
       if(mode==2&&i%3==0){
          rs.mode=i/3%6;rs.era=i/18%3;
          rs.predelayMs=u()*250;rs.decaySeconds=.21f+u()*17.5f;rs.size=u();
          rs.dampingHz=750+u()*16000;rs.lowCutHz=20+u()*1400;rs.highCutHz=1500+u()*17500;
          rs.modulation=u();rs.width=u()*2;rs.mix=u();rs.ducking=u();rs.bypass=u()>.8f;
       }
       if(mode==7&&i%3==0){
          ds.sync=i/3%3;ds.note=i%13;ds.manualBpm=30+u()*260;ds.timeMs=u()*3500;
          ds.feedback=u()*1.8f;ds.mix=u();ds.outputDb=-10+u()*23;
          ds.highpassHz=20+u()*600;ds.lowpassHz=1500+u()*18000;
          ds.modulationDepth=u();ds.modulationHz=.1f+u()*11;
          ds.analog=i%5;ds.lofi=u()>.5f;ds.pingPong=u()>.5f;ds.phaseLeft=u()>.5f;ds.phaseRight=u()>.5f;ds.bypass=u()>.8f;
          echo.setHostTempo(30+u()*270);
       }
       if(mode==8){
         if(i==500||i==599||i==867)echo.reset();
         if(i%90==1)ds.mix=u();
         ds.sync=0;ds.timeMs=5;
       }
       bool stereo=mode!=9&&(!(mode==8&&i%7==3));
       double start=t();
       if(mode<3){rev.setSettings(rs);for(int k=0;k<n;++k)rev.process(l[k],r[k]);}
       else {echo.setSettings(ds);echo.process(l,stereo?r:nullptr,n);}
       seconds+=t()-start;
       sum+=l[n-1]+r[0];total+=n;
       if(f){fwrite(l,4,n,f);fwrite(r,4,n,f);}
     }
    }
    printf("case %d total %d ns/frame %.2f sum %.9f\n",mode,total,seconds*1e9/total,sum);fflush(stdout);
  }
  if(f)fclose(f);
  if(!f){
     for(int i=0;i<2;++i){
       APEX::Delay::Engine e;e.prepare(48000);
       APEX::Reverie::Engine r;r.prepare(48000);
       double now=t();
       for(int j=0;j<2000;++j){if(i)e.reset();else r.reset();}
       printf("reset %d us %.4f\n",i,(t()-now)*500.);
     }
  }
}

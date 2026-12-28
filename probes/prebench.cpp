#include "PreampCore/ApexPreampEngine.h"
#include <cstdio>
#include <ctime>
#include <cmath>
#include <random>
#include <cstring>
int main(int argc,char**argv){
    using namespace APEX::Preamp;
    std::mt19937 rng{5678};
    FILE* fp=argc>1?fopen(argv[1],"wb"):nullptr;
    float sig[2][2048],lr[2][2048];
    for(auto& row:sig)for(auto& v:row)v=float(int32_t(rng()))*1.2e-10f;
    int cases=0;
    for(double rate:{8000.,44100.,48000.,96000.,192000.,384000.})for(int c:{1,2,3,4})for(int m=0;m<4;m++){
        if(!fp&&(rate!=48000||c<2||c>3||m!=0))continue;
        Settings s{};s.input=s.output=-5.364418029785156e-7f;s.tone=-1.341104507446289e-7f;
        if(m==1){s.character=2;s.mix=64;s.tone=3;s.hp=40;s.drive=14;s.phase=true;}
        if(m==2){s.character=0;s.mix=0;s.hp=300;s.drive=24;s.link=false;}
        Engine e;e.prepare(rate,s);
        auto t=clock();int nsum=0;
        for(int i=0;i<(fp?125:3500);i++){
           int n=fp?(int[]){1,2,15,31,32,33,128,193,256,448,512,1024,2048}[i%13]:512;
           nsum+=n;
           memcpy(lr[0],sig[0],n*4);memcpy(lr[1],sig[c==2?0:1],n*4);
           if(m==3&&i%13==0){s.drive=12*(1+std::cos(i));s.input=6*std::sin(i);s.bypass=!s.bypass;s.character=(i/13)%3;s.mix=i%97;}
           if(fp && i==40)e.reset();
           if(fp && i==64)lr[1][0]=.2f;
           if(fp && i==66)lr[0][0]=NAN;
           if(fp && i%17==0)memset(lr,0,sizeof(lr));
           e.setSettings(s);e.process(lr[0], c==1?nullptr:c==4?lr[0]:lr[1],n);
           if(fp){
               for(int j=0;j<(c==2||c==3?2:1);j++)fwrite(lr[j],4,n,fp);
               float peaks[]={e.inputPeak(),e.outputPeak()};fwrite(peaks,4,2,fp);++cases;
           }
        }
        if(!fp)printf("mode %d, ns/sample %.1f peak %.7f\n",c,(clock()-t)*1.e9/CLOCKS_PER_SEC/nsum,e.outputPeak());
    }
    if(fp){printf("tested %d cases\n",cases);fclose(fp);}
}

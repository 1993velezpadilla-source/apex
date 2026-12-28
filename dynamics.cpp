
#include <algorithm>
#include <array>
#include <cmath>
#include <random>
#include <cstring>
#include <cstdio>
#include "G10Core/G10AnalogEngineCore.h"
#define private public
#define Preamp OriginalPreamp
#define Compressor OriginalCompressor
#include "base/ApexPreampEngine.h"
#include "base/ApexOptoLevelerCore.h"
#undef Preamp
#undef Compressor
#include "PreampCore/ApexPreampEngine.h"
#include "CompressorCore/ApexOptoLevelerCore.h"
#undef private
using namespace APEX;
int main(){

  for (double target: {0.52,0.1,0.0,0.9,0.333,0.0625}) {
    OriginalCompressor::ApexOptoLevelerCore a;
    Compressor::ApexOptoLevelerCore b;
    a.prepare(48000); b.prepare(48000);
    float x[64]{},y[64]{};
    a.process(x,nullptr,1); b.process(y,nullptr,1);
    OriginalCompressor::OptoParameters ap;Compressor::OptoParameters bp;
    ap.mix=bp.mix=target;
    a.setParameters(ap);b.setParameters(bp);
    for(int k=0;k<150;++k){
      const int n=k==116?1:64;
      a.process(x,nullptr,n);b.process(y,nullptr,n);
      if(memcmp(&a.currentMix_,&b.currentMix_,8)) {printf("mix diff %g %d %a %a\n",target,k,a.currentMix_,b.currentMix_);return 2;}
    }
  }
  puts("Opto settled exact");
  std::mt19937 rng(836267);
  auto random=[&]{return float(int(rng()))/2147483648.f;};
  double original[4]{},current[4]{};
  unsigned blocks=0,frames=0;
  for(int rate:{8000,11025,44100,48000,88200,96000,176400,192000,384000})for(int processor:{0,1}){
    OriginalCompressor::ApexOptoLevelerCore ref;
    Compressor::ApexOptoLevelerCore op;
    OriginalPreamp::Engine er;
    Preamp::Engine e;
    Preamp::Settings p;OriginalPreamp::Settings pr;
    Compressor::OptoParameters f;OriginalCompressor::OptoParameters fr;
    ref.prepare(rate);op.prepare(rate);er.prepare(rate,pr);e.prepare(rate,p);
    float a[4096]{},b[4096]{};
    for(int k=0;k<800;++k){
      int n=(int[]){1,2,8,17,31,32,33,63,64,65,127,256,448,512,960,2048}[k%16];
      if(k<355 && k%7==0) {
        f.peakReduction=std::abs(random())*100;f.gainDb=std::abs(random())*29;f.mix=k%14==0?std::abs(random()):1;f.emphasis=.5+random();f.limit=random()>.25;f.voicing=rng()%3;f.bypass=random()>.7;f.colorEnabled=random()<.8;f.colorDrive=.25+4*std::abs(random());
        if(k%49==0)f.mix=-0.0;
        p.drive=std::abs(random())*24;p.tone=random()*6;p.input=random()*24;p.phase=(rng()&1);p.character=rng()%3;p.link=rng()&1;p.mix=std::abs(random())*100;p.hp=random()*300;p.output=random()*24;p.bypass=rng()&1;
      }
      if(k%49==1)f.mix=+0.0;
      if(k==355){f={};p={};}
      static_assert(sizeof(f)==sizeof(fr)&&sizeof(p)==sizeof(pr));
      memcpy(&fr,&f,sizeof f);memcpy(&pr,&p,sizeof p);
      op.setParameters(f);ref.setParameters(fr);
      er.setSettings(pr);e.setSettings(p);
      if(k%49==0){op.reset();ref.reset();er.reset();e.reset();}
      if(k%53==0){bool z=rng()&1;op.setZeroLatencyMode(z);ref.setZeroLatencyMode(z);}
      if(k%71==0){int v=rng()%180;op.setDetectorLookaheadSamples(v);ref.setDetectorLookaheadSamples(v);}
      int r=k%11==0?1:k%7==0?0:k%5==0?-1:2048;
      for(int i=0;i<4096;i++){
         a[i]=k%10==0 ? -0.f : k%13==0?0.f: random()*(k%3==0?8.f:k%4==0?.025f:.85f);
         if(k%17==0 && i==n/2)a[i]=NAN;
         if(k%19==0 && i==n/3)a[i]=INFINITY;
         if(i>=2048 && k%2==1)a[i]=a[i-2048];
      }
      memcpy(b,a,sizeof a);
      if(processor==0){
        op.process(a,r==-1?nullptr:a+r,n);ref.process(b,r==-1?nullptr:b+r,n);
        current[0]=op.getGainReductionDb();current[1]=op.getCompressionMemory();
        original[0]=ref.getGainReductionDb();original[1]=ref.getCompressionMemory();
      }else{
        e.process(a,r==-1?nullptr:a+r,n);er.process(b,r==-1?nullptr:b+r,n);
        current[2]=e.inputPeak();current[3]=e.outputPeak();
        original[2]=er.inputPeak();original[3]=er.outputPeak();
      }
      if(memcmp(a,b,sizeof a)||memcmp(original,current,sizeof current)){
        for(int i=0;i<4096;i++)if(memcmp(&a[i],&b[i],4)){printf("at %d actual %.12g old %.12g r=%d n=%d character=%d\n",i,a[i],b[i],r,n,p.character);break;}printf("diff rate %d k %d proc %d\n",rate,k,processor);return 1;
      }
      ++blocks;frames+=n;
    }
  }
  printf("exact stress blocks %u frames %u\n",blocks,frames);
}

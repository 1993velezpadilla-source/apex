#include <JuceHeader.h>
#include "ApexPitchDetectionCore.h"
#include "ApexTuneRenderCore.h"
#include <iostream>
#include <chrono>
#include <cmath>
using namespace apex::vocaltune;
int main(){
 int failures=0;
 for(int sr:{44100,48000}) for(int block:{128,512}) for(int shift:{0,1,-2,7}){
  std::vector<float> x(sr*3);
  for(size_t i=0;i<x.size();++i) x[i]=0.2f*std::sin(2*3.141592653589793*220*i/sr);
  auto start=std::chrono::steady_clock::now();
  auto a=ApexPitchDetectionCore::analyzeOffline(x.data(),(int)x.size(),sr);
  ApexTuneNote n{}; n.startSample=0;n.endSample=x.size();n.detectedMidi=57;n.targetMidi=57+shift;n.voiced=true;n.correctionAmount=1;n.driftAmount=0;n.modulationAmount=0;
  ApexTuneRenderCore::Params p;p.processingBlockSize=block;
  auto y=ApexTuneRenderCore::renderClipMono(x.data(),(int)x.size(),sr,a,{n},{},p);
  double elapsed=std::chrono::duration<double>(std::chrono::steady_clock::now()-start).count();
  bool finite=y.success&&y.audio.size()==x.size();
  for(float v:y.audio) finite=finite&&std::isfinite(v);
  double err=0,peak=0;int count=0;
  if(finite){
   auto out=ApexPitchDetectionCore::analyzeOffline(y.audio.data(),(int)y.audio.size(),sr);
   for(size_t i=out.frames.size()/4;i<out.frames.size()*3/4;++i) if(out.frames[i].voiced){err+=std::abs(1200*std::log2(out.frames[i].f0Hz/(220*std::pow(2.0,shift/12.0))));++count;}
   for(float v:y.audio) peak=std::max(peak,(double)std::abs(v));
  }
  std::cout<<"{\"sr\":"<<sr<<",\"block\":"<<block<<",\"shift\":"<<shift<<",\"finite\":"<<(finite?"true":"false")<<",\"mean_cents\":"<<(count?err/count:-1)<<",\"voiced_frames\":"<<count<<",\"peak\":"<<peak<<",\"seconds\":"<<elapsed<<"}"<<std::endl;
  if(!finite||!count) ++failures;
 }
 return failures?1:0;
}

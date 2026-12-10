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
 // Independent quality diagnostics: neutral null, envelope alignment, resonance proxy.
 for(int sr:{44100,48000}) for(int block:{128,512}){
  const int N=sr*3;
  std::vector<float> x(N);
  double phase=0;
  for(int i=0;i<N;++i){
   double t=double(i)/sr;
   double env=(t>0.3&&t<2.5)?std::pow(std::sin(3.141592653589793*(t-0.3)/2.2),2):0;
   phase+=2*3.141592653589793*110/sr;
   double v=0;
   for(int h=1;h<=30;++h){
    double hz=h*110.0;
    double w=0.15/h+std::exp(-std::pow((hz-770)/160,2))+0.6*std::exp(-std::pow((hz-1540)/230,2));
    v+=w*std::sin(h*phase);
   }
   x[i]=float(0.035*env*v);
  }
  auto a=ApexPitchDetectionCore::analyzeOffline(x.data(),N,sr);
  ApexTuneNote n{};n.startSample=0;n.endSample=N;n.detectedMidi=45;n.targetMidi=45;n.voiced=true;n.correctionAmount=0;n.driftAmount=1;n.modulationAmount=1;
  ApexTuneRenderCore::Params p;p.processingBlockSize=block;
  auto neutral=ApexTuneRenderCore::renderClipMono(x.data(),N,sr,a,{n},{},p);
  n.targetMidi=49;n.correctionAmount=1;n.driftAmount=0;n.modulationAmount=0;
  auto shifted=ApexTuneRenderCore::renderClipMono(x.data(),N,sr,a,{n},{},p);
  if(!neutral.success||!shifted.success||neutral.audio.size()!=x.size()||shifted.audio.size()!=x.size()){++failures;continue;}
  double maxDiff=0,ss=0,xx=0;bool finite=true;
  for(int i=0;i<N;++i){double d=neutral.audio[i]-x[i];maxDiff=std::max(maxDiff,std::abs(d));ss+=d*d;xx+=double(x[i])*x[i];finite=finite&&std::isfinite(neutral.audio[i])&&std::isfinite(shifted.audio[i]);}
  auto centroid=[&](const std::vector<float>& z){double e=0,m=0;for(int i=0;i<N;++i){double q=double(z[i])*z[i];e+=q;m+=q*i;}return e>0?m/e:0.;};
  auto resonance=[&](const std::vector<float>& z,double lo,double hi,double fundamental){
   double weighted=0,total=0;
   for(int h=1;h*fundamental<=hi;++h){double hz=h*fundamental;if(hz<lo)continue;double re=0,im=0;
    for(int i=sr;i<2*sr;++i){double angle=2*3.141592653589793*hz*i/sr;double w=0.5-0.5*std::cos(2*3.141592653589793*(i-sr)/sr);re+=z[i]*w*std::cos(angle);im+=z[i]*w*std::sin(angle);}
    double power=re*re+im*im;weighted+=power*hz;total+=power;
   }return total>0?weighted/total:0.;
  };
  double target=110*std::pow(2.,4./12.);
  std::cout<<"{\"quality\":true,\"sr\":"<<sr<<",\"block\":"<<block<<",\"finite\":"<<(finite?"true":"false")<<",\"neutral_max_diff\":"<<maxDiff<<",\"neutral_relative_rms\":"<<std::sqrt(ss/std::max(xx,1e-30))<<",\"neutral_centroid_offset_ms\":"<<1000*(centroid(neutral.audio)-centroid(x))/sr<<",\"shifted_centroid_offset_ms\":"<<1000*(centroid(shifted.audio)-centroid(x))/sr<<",\"source_resonance1_hz\":"<<resonance(x,450,1100,110)<<",\"shifted_resonance1_hz\":"<<resonance(shifted.audio,450,1100,target)<<",\"source_resonance2_hz\":"<<resonance(x,1150,2100,110)<<",\"shifted_resonance2_hz\":"<<resonance(shifted.audio,1150,2100,target)<<"}"<<std::endl;
  if(!finite)++failures;
 }
 return failures?1:0;
}

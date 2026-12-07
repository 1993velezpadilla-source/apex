#pragma once
#include "stage157-generated.h"
#include "opto-stage175-automation.h"
namespace apex::research::stage176 {
class Candidate {
 APEX::Compressor::Stage157OptoCandidate core;
 stage175::Stereo residual;
 double fs=48000;
 bool zero=false,started=false;
 void prepareResidual() noexcept {auto p=core.getParameters();residual.prepare(fs,p.colorEnabled&&!p.bypass&&p.mix==1.?p.gainDb:0.);}
public:
 void prepare(double rate) noexcept {fs=std::isfinite(rate)&&rate>=8000?rate:48000;core.prepare(fs);reset();}
 void reset() noexcept {core.reset();prepareResidual();started=false;}
 void setParameters(const APEX::Compressor::OptoParameters& p) noexcept {core.setParameters(p);if(!started)prepareResidual();}
 void setZeroLatencyMode(bool enabled) noexcept {if(zero==enabled)return;zero=enabled;core.setZeroLatencyMode(enabled);prepareResidual();started=false;}
 int latencySamples() const noexcept {return core.latencySamples()+(zero?0:24);}
 double getGainReductionDb() const noexcept {return core.getGainReductionDb();}
 void process(float* l,float* r,int n) noexcept {
  if(!l||n<=0)return;
  started=true;core.process(l,r,n);if(zero)return;
  auto p=core.getParameters();bool stereo=r&&r!=l;
  for(int i=0;i<n;++i){double a=l[i],b=stereo?r[i]:a;residual.process(a,b,p.gainDb,p.colorEnabled&&!p.bypass&&p.mix==1.);l[i]=static_cast<float>(a);if(stereo)r[i]=static_cast<float>(b);}
 }
};
}

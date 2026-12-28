#pragma once
#include <algorithm>
#include <cmath>
namespace APEX::Gate {
struct Settings { float threshold=-40, range=80, ratio=10, attack=1, hold=50, release=100, hysteresis=3, hp=20, lp=20000; };
class Engine {
 Settings s; double sr=48000; float env=0,gain=1,low[2]{},high[2]{}; int remaining=0; bool open=false;
 float coeff(float ms) const { return std::exp(-1.0f/(float(sr)*std::max(ms,0.01f)*0.001f)); }
#if defined(APEX_LITE) && APEX_LITE
 // Conservative guard strictly above the opening threshold. Around
 // either decision boundary the original dB computation still runs.
 float openGuard=0,closedGuard=0;
 Settings guard{};
 bool guardValid=false;
 // Audio-thread cache. Hold and threshold automation are independent.
 Settings last{};
 double lastRate=0;
 float attackPole=0,releasePole=0,detectorPole=0,hpPole=0,lpPole=0,rangeGain=0;
 void updatePoles(){
    if(lastRate==sr && last.attack==s.attack && last.release==s.release
       && last.hp==s.hp && last.lp==s.lp && last.range==s.range) return;
    lastRate=sr;
    last=s;
    attackPole=coeff(s.attack);
    releasePole=coeff(s.release);
    detectorPole=coeff(5);
    hpPole=1-std::exp(-6.2831853f*std::clamp(s.hp,1.f,float(sr*.45))/float(sr));
    lpPole=1-std::exp(-6.2831853f*std::clamp(s.lp,1.f,float(sr*.45))/float(sr));
    rangeGain=std::pow(10.f,-s.range*.05f);
 }
#endif
public:
 // Audio-thread observations only; the processor publishes these through atomics.
 float detectorLevel() const noexcept { return env; }
 float appliedGain() const noexcept { return gain; }
 bool isOpen() const noexcept { return open; }
 void setSettings(Settings v){s=v;}
 void prepare(double rate){sr=std::max(1.0,rate);reset();}
 void reset(){env=0;gain=1;remaining=0;open=false;low[0]=low[1]=high[0]=high[1]=0;}
 void process(float* l,float* r,int n){
#if defined(APEX_LITE) && APEX_LITE
 updatePoles();
 const float a=attackPole, rel=releasePole, detector=detectorPole;
 const float h=hpPole, p=lpPole, closedGain=rangeGain;
#else
 const float a=coeff(s.attack), rel=coeff(s.release), detector=coeff(5);
 const float h=1-std::exp(-6.2831853f*std::clamp(s.hp,1.f,float(sr*.45))/float(sr));
 const float p=1-std::exp(-6.2831853f*std::clamp(s.lp,1.f,float(sr*.45))/float(sr));
 const float closedGain=std::pow(10.f,-s.range*.05f);
#endif
 const int hold=int(sr*s.hold*.001);
 // Open gate and fully closed gate are the common plateaus. The variable
 // part of the expander still uses the original dB curve for every sample.
#if defined(APEX_LITE) && APEX_LITE
 if(!guardValid || s.threshold!=guard.threshold || s.range!=guard.range
       || s.ratio!=guard.ratio || s.hysteresis!=guard.hysteresis){
    guard=s;
    openGuard=1.125f*std::pow(10.f,s.threshold*.05f);
    // Below both the hysteresis and full attenuation boundaries the
    // floor dB value makes the same decisions. Preserve the hold timer
    // and gain ramp. Never shortcut near a boundary or below the log floor.
    const float slope=s.ratio-1.0f;
    const float stopDb=slope>0 ? s.threshold-std::max(s.hysteresis,s.range/slope) : -240.0f;
    closedGuard=stopDb>-238.0f ? 0.875f*std::pow(10.f,stopDb*.05f) : 0.0f;
    guardValid=true;
 }
#endif
 for(int i=0;i<n;++i){
#if defined(APEX_LITE) && APEX_LITE
 // A single invalid upstream sample must not poison the key filters.
 if(!std::isfinite(l[i]))l[i]=0.0f;
 if(!std::isfinite(r[i]))r[i]=0.0f;
#endif
 float x[2]={l[i],r[i]}, peak=0;
 for(int c=0;c<2;++c){low[c]+=h*(x[c]-low[c]);high[c]+=p*(x[c]-low[c]-high[c]);peak=std::max(peak,std::abs(high[c]));}
 env=std::max(peak,env*detector);
#if defined(APEX_LITE) && APEX_LITE
 if(env>openGuard){
    open=true;
    remaining=hold;
    const float c=1.f>gain?a:rel;
    gain=1.f+c*(gain-1.f);l[i]*=gain;r[i]*=gain;
    continue;
 }
 const float db=env<closedGuard ? -240.0f : 20*std::log10(std::max(env,1e-12f));
#else
 const float db=20*std::log10(std::max(env,1e-12f));
#endif
 if(db>=s.threshold){open=true;remaining=hold;}
 else if(open && db<s.threshold-s.hysteresis){if(remaining>0)--remaining;else open=false;}
 else if(open)remaining=hold;
 const float reduction=open?0.f:std::clamp((s.threshold-db)*(s.ratio-1),0.f,s.range);
 const float target=reduction==0.f ? 1.f
                  : reduction==s.range ? closedGain : std::pow(10.f,-reduction*.05f);
 const float c=target>gain?a:rel;
 gain=target+c*(gain-target);l[i]*=gain;r[i]*=gain;
 }
 }
};
}

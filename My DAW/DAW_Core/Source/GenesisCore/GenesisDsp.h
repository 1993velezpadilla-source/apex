#pragma once
#include "../UtilityCore/PluginDspPolicy.h"
#include "GenesisLimiter.h"
#include "GenesisColour.h"
#include <array>
#include <algorithm>
#include <cmath>

namespace APEX::Genesis {

// Parameter units are dB except for amount (0..200 %) and quality (0..3).
struct Settings
{
    float input=0, low=0, mid=0, high=0, amount=100, drive=1.5f, output=0;
    int quality=1;
    bool character=true, limiter=true, external=false, bypass=false;
};

class Engine
{
    struct Stereo { float l=0,r=0; };
    struct Ramp
    {
        float value=0,target=0,step=0;
        int left=0;
        void set(float v,int frames)
        {
            if (!frames) { value=target=v; step=0; left=0; }
            else if(v!=target) { target=v; left=frames; step=(target-value)/float(frames); }
        }
        float next()
        {
            if(left>0) { if(!--left) value=target; else value+=step; }
            return value;
        }
    };
    // Two first-order TPT poles form three complementary bands. Apply only
    // the gain deltas: matched, unity controls have no crossover phase shift.
    struct Split
    {
        float zLo=0,zHi=0;
        static float pole(float x,float& z,float k)
        {
            const float v=(x-z)*k;
            const float y=z+v;
            z=y+v;
            return y;
        }
        void tick(float x,float* p,float a,float b)
        {
            const float lo=pole(x,zLo,a), lp=pole(x,zHi,b);
            p[0]=lo; p[1]=lp-lo; p[2]=x-lp;
        }
    };
    struct Dynamics
    {
        float power=0, reduction=0, target=0;
        float detect=0, attack=0, release=0, kneeStart=0, slope=0;
        void setup(float fs,float threshold,float ratio,float rmsMs,float atk,float rel)
        {
            auto rate=[fs](float ms){return -std::expm1(-1000.f/(fs*ms));};
            detect=rate(rmsMs); attack=rate(atk); release=rate(rel);
            kneeStart=threshold-4.f; slope=1.f-1.f/ratio;
            power=target=reduction=0;
        }
        float tick(float x,float y,float amt,bool update)
        {
            power+=detect*(0.5f*(x*x+y*y)-power);
            if(update)
            {
                // 8 dB soft knee. Envelope runs independently of character
                // amount to prevent a cold start on automation.
               #if APEX_DSP_OPTIMIZED
                // All three knees start at or above -30 dB. Below -30.04
                // dB the original target is zero, including the log floor.
                const float over=(power<.00099f && kneeStart>=-30.f) ? 0.f
                    : 10.f*std::log10(1.e-20f+std::max(0.f,power))-kneeStart;
               #else
                const float over=10.f*std::log10(1.e-20f+std::max(0.f,power))-kneeStart;
               #endif
                const float bend=over<=0 ? 0.f : over<8 ? over*over/16.f : over-4.f;
                target=std::min(7.5f,slope*bend);
            }
            reduction+=(target<reduction?release:attack)*(target-reduction);
            return reduction*amt;
        }
    };
    static float gain(float db)
    {
        return std::abs(db)<1.e-5f?1.f:std::exp2(db*0.166096404744f);
    }
    static float safe(float x) { return std::isfinite(x)?std::clamp(x,-128.f,128.f):0.f; }
    float sampleRate=48000, kLo=0,kHi=0, rmsPole=0;
    Ramp input,eq[3],amount,drive,output,limit,mix;
    Split main[2],key[2];
    Dynamics bands[3];
    Colour colour;
    Limiter limiter;
    Settings settings;
    std::array<Stereo,512> dry{};
    int cursor=0, delay=0, step=0, mode=1;
    float inputPower=0,outputPower=0,reductions[3]{};
public:
    void prepare(double sr)
    {
        sampleRate=std::isfinite(sr)?float(std::clamp(sr,32000.,192000.)):48000.f;
        auto coeff=[this](float hz){ const float g=std::tan(3.14159265f*hz/sampleRate); return g/(1+g); };
        kLo=coeff(155.f); kHi=coeff(3900.f);
        rmsPole=-std::expm1(-1.f/(.300f*sampleRate));
        limiter.prepare(sampleRate);
        delay=limiter.latency()+Colour::latency();
        reset();
    }
    void reset()
    {
        dry.fill(Stereo{}); cursor=step=0; inputPower=outputPower=0;
        for(auto& s:main) s={};
        for(auto& s:key) s={};
        for(float& v:reductions) v=0;
        bands[0].setup(sampleRate,-21.5f,1.65f,18.f,24.f,165.f);
        bands[1].setup(sampleRate,-22.f, 1.50f,10.f,13.f,118.f);
        bands[2].setup(sampleRate,-26.f, 1.45f, 5.f, 6.f, 85.f);
        colour.reset(); limiter.reset(); set(settings,true);
    }
    int latency() const { return delay; }
    void set(Settings s,bool immediate=false)
    {
        if(!immediate && s.input==settings.input && s.low==settings.low && s.mid==settings.mid
           && s.high==settings.high && s.amount==settings.amount && s.drive==settings.drive
           && s.output==settings.output && s.quality==settings.quality && s.character==settings.character
           && s.limiter==settings.limiter && s.external==settings.external && s.bypass==settings.bypass)
            return;
        settings=s;
        const int n=immediate?0:int(sampleRate*.012f);
        input.set(gain(s.input),n); eq[0].set(gain(s.low),n);
        eq[1].set(gain(s.mid),n); eq[2].set(gain(s.high),n);
        amount.set(s.character?std::clamp(s.amount*.01f,0.f,2.f):0.f,n);
        drive.set(gain(s.drive),n); output.set(gain(s.output),n);
        limit.set(s.limiter?1.f:0.f,n); mix.set(s.bypass?0.f:1.f,n);
        mode=std::clamp(s.quality,0,3);
    }
    float bandReduction(int i) const { return reductions[i]; }
    float limiterReduction() const { return limiter.reductionDb(); }
    float inputRms() const { return std::sqrt(std::max(inputPower,0.f)); }
    float outputRms() const { return std::sqrt(std::max(outputPower,0.f)); }
    float inputGain() const { return input.value; }
private:
    float lastAmount=-1.f, lastMakeup=1.f;
public:
    void process(float& l,float& r,float scL=0,float scR=0,bool hasKey=false,bool forceDry=false) noexcept
    {
        const float inL=safe(l),inR=safe(r);
        const auto ref=dry[cursor]; dry[cursor]={inL,inR};
        if(++cursor>=delay) cursor=0;
        const float pre=input.next(), amt=amount.next();
        l=inL*pre; r=inR*pre;
        inputPower+=rmsPole*((l*l+r*r)*0.5f-inputPower);
        float a[3],b[3],c[3]{},d[3]{};
        main[0].tick(l,a,kLo,kHi); main[1].tick(r,b,kLo,kHi);
        const bool ext=hasKey && settings.external;
        if(ext) { key[0].tick(safe(scL),c,kLo,kHi); key[1].tick(safe(scR),d,kLo,kHi); }
        else {key[0]={};key[1]={};}
        step=(step+1)&7;
        for(int i=0;i<3;++i)
        {
            const float tone=eq[i].next();
            const float gr=bands[i].tick(ext?c[i]:a[i]*tone,ext?d[i]:b[i]*tone,amt,step==1);
            reductions[i]=gr;
            const float delta=tone*gain(-gr)-1.f;
            l+=a[i]*delta; r+=b[i]*delta;
        }
        // Gentle parallel coloration and makeup. Output trim is before the
        // final limiter so its ceiling stays valid even with positive trim.
        if(amt!=lastAmount) { lastMakeup=gain(1.25f*amt); lastAmount=amt; }
        l*=lastMakeup; r*=lastMakeup;
        colour.process(l,r,amt,mode);
        const float trim=output.next(); l*=trim; r*=trim;
        limiter.process(l,r,drive.next(),limit.next());
        const float wet=mix.next();
        if(forceDry || wet<=0) { l=ref.l; r=ref.r; }
        else if(wet<1) { l=ref.l+wet*(l-ref.l); r=ref.r+wet*(r-ref.r); }
        outputPower+=rmsPole*((l*l+r*r)*0.5f-outputPower);
    }
};

} // namespace APEX::Genesis

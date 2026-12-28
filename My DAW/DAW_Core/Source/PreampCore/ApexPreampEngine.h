#pragma once
#include <JuceHeader.h>
#include "../G10Core/G10AnalogEngineCore.h"
#include <array>
#include <cmath>
#if defined(APEX_LITE) && APEX_LITE
 #include <cstdint>
 #include <cstring>
 #include <type_traits>
#endif

// GCC with FMA can contract the generic ramp differently when this
// specialisation is inlined. Retain the original loop on those builds.
#if defined(APEX_LITE) && APEX_LITE && (defined(__clang__) || (!defined(__FMA__) && !defined(__ARM_FEATURE_FMA)))
 #define APEX_PREAMP_FIXED_WARM 1
#else
 #define APEX_PREAMP_FIXED_WARM 0
#endif

namespace APEX::Preamp {
struct Settings {
    float input=0,drive=6,tone=0,hp=0,output=0,mix=100;
    int character=1;
    bool link=true,phase=false,bypass=false;
};

// Original APEX colour stage. The existing, fixed-size G10 anti-alias filters
// are reused at 4x. Dry colour blend and wet colour share the same resampling
// path, so they never acquire different filter phase. No look-ahead, buffers,
// allocation or coefficient preparation in process(). IIR phase is retained;
// there is no additional integer/block delay to report to the host.
class Engine {
public:
    void prepare(double rate,const Settings& settings) noexcept {
        sampleRate_=juce::jlimit(8000.0,384000.0,rate);
        smoothing_=1-std::exp(-1.0f/(float(sampleRate_)*.02f));
        toneCoefficient_=1-std::exp(-juce::MathConstants<float>::twoPi*1000/float(sampleRate_));
        dcCoefficient_=1-std::exp(-juce::MathConstants<float>::twoPi*2/float(sampleRate_*4));
        bias_=std::tanh(.18f);normalise_=1/(1-bias_*bias_);
        for(auto& channel:channels_){
            channel.up.setCoefficients(float(sampleRate_*.5)*1.0208333f,sampleRate_*4,10);
            channel.down.setCoefficients(float(sampleRate_*.5)*1.0208333f,sampleRate_*4,10);
        }
        targetsValid_=false;setSettings(settings);reset();prepared_=true;
    }
    void setSettings(Settings s) noexcept {
        auto limit=[](float v,float lo,float hi,float fallback){return std::isfinite(v)?juce::jlimit(lo,hi,v):fallback;};
        s.input=limit(s.input,-24,24,0);s.drive=limit(s.drive,0,24,6);
        s.tone=limit(s.tone,-6,6,0);s.hp=limit(s.hp,0,300,0);
        s.output=limit(s.output,-24,12,0);s.mix=limit(s.mix,0,100,100);
        if(targetsValid_ && last_.input==s.input && last_.drive==s.drive && last_.tone==s.tone
           && last_.hp==s.hp && last_.output==s.output && last_.mix==s.mix && last_.character==s.character
           && last_.link==s.link && last_.phase==s.phase && last_.bypass==s.bypass)return;
        last_=s;targetsValid_=true;
        target_={gain(s.input),gain(s.drive),gain(-s.tone*.5f),gain(s.tone*.5f),
            1-std::exp(-juce::MathConstants<float>::twoPi*juce::jmax(10.0f,s.hp)*.64359425f/float(sampleRate_)),
            s.hp>=1?1.0f:0.0f,gain(s.output),s.mix*.01f,
            s.character==1?1.0f:0.0f,s.character==2?1.0f:0.0f,
            s.link?1.0f:0.0f,s.phase?-1.0f:1.0f,s.bypass?1.0f:0.0f};
    }
    void reset() noexcept {
        for(auto& c:channels_){c.up.reset();c.down.reset();c.hp1=c.hp2=c.tone=c.dc=0;}
        current_=target_;inputPeak_=outputPeak_=0;
    }
    void process(float* left,float* right,int samples) noexcept {
        if(!prepared_ || left==nullptr || samples<=0)return;
       #if defined(APEX_LITE) && APEX_LITE
        // Dual mono can share the 4x colour stage only while the full IIR
        // history also agrees. Returning to mono input after stereo is not
        // enough. Keep aliased buffers on the original per-channel path.
        const auto bytes=static_cast<std::size_t>(samples)*sizeof(float);
        const auto l=reinterpret_cast<std::uintptr_t>(left);
        const auto r=reinterpret_cast<std::uintptr_t>(right);
        const bool mirror=right && (l<r?r-l:l-r)>=bytes
            && std::memcmp(&channels_[0],&channels_[1],sizeof(Channel))==0
            && std::memcmp(left,right,bytes)==0;
        float* const duplicate=mirror?right:nullptr;
        if(mirror)right=nullptr;
       #endif
        inputPeak_=outputPeak_=0;
       #if defined(APEX_LITE) && APEX_LITE
        // A one-pole can settle a few ULPs short of target, especially
        // for large gain values. Test the exact next step, including the
        // existing endpoint rule. Never snap a stalled ramp to its target.
        bool smoothing=false;
        for(size_t k=0;k<current_.size();++k){
            if(current_[k]!=target_[k] && advance(current_[k],target_[k])!=current_[k]){
                smoothing=true;
                break;
            }
        }
        // The vocal bus often runs unchanged for the entire song. Each
        // channel is independent until the peak reduction. Respect aliased
        // views and moving controls by retaining their per-sample ordering.
        const bool separate=!right || (l<r?r-l:l-r)>=bytes;
        if(separate && (!smoothing || (APEX_PREAMP_FIXED_WARM && samples>=32))){
            if(smoothing){
                processRamp(left,right,samples);
            }else{
                processSteady(channels_[0],left,samples);
                if(right)processSteady(channels_[1],right,samples);
            }
            if(duplicate){
                std::memcpy(duplicate,left,bytes);
                channels_[1]=channels_[0];
            }
            return;
        }
       #else
        const bool smoothing=current_!=target_;
       #endif
        for(int i=0;i<samples;++i){
            if(smoothing)for(size_t k=0;k<current_.size();++k)
                current_[k]=advance(current_[k],target_[k]);
            const float drive=current_[Drive];
            const float compensation=1+current_[Link]*(1/drive-1);
            for(int ch=0;ch<(right?2:1);++ch){
                float& sample=ch==0?left[i]:right[i];
                const float raw=std::isfinite(sample)?juce::jlimit(-1.0e6f,1.0e6f,sample):0.0f;
                inputPeak_=juce::jmax(inputPeak_,std::abs(raw));
                auto& c=channels_[(size_t)ch];
                const float x=applyTone(c,raw);
                float processed=0;
                for(int sub=0;sub<4;++sub){
                    const float interpolated=c.up.process(sub==0?x:0)*4;
                    const float blend=applyColour(c,interpolated,drive,compensation,current_);
                    processed=c.down.process(blend);
                }
                processed*=current_[Output]*current_[Phase];
                sample=current_[Bypass]==1?raw:processed+(raw-processed)*current_[Bypass];
                outputPeak_=juce::jmax(outputPeak_,std::abs(sample));
            }
        }
       #if defined(APEX_LITE) && APEX_LITE
        if(duplicate){
            std::memcpy(duplicate,left,bytes);
            channels_[1]=channels_[0];
        }
       #endif
    }
    float inputPeak() const noexcept {return inputPeak_;}
    float outputPeak() const noexcept {return outputPeak_;}
    static float transfer(float x,const Settings& s) noexcept {
        const float drive=gain(s.drive),z=x*drive;
        const float b=std::tanh(.18f);
        float y=s.character==1?warm(z,b,1/(1-b*b)):s.character==2?edge(z):z;
        if(s.link)y/=drive;
        return x+(y-x)*s.mix*.01f;
    }
private:
    static float gain(float db) noexcept {return std::pow(10.0f,db*.05f);}
    static float warm(float x,float b,float normalise) noexcept {return (std::tanh(x+.18f)-b)*normalise;}
    static float edge(float x) noexcept {return x>=1.5f?1.0f:x<=-1.5f?-1.0f:x-(4.0f/27)*x*x*x;}
    enum {Input,Drive,Low,High,HpK,HpMix,Output,Mix,Warm,Edge,Link,Phase,Bypass,Count};
    struct Channel {APEX::G10::G10ButterworthAA up,down;float hp1=0,hp2=0,tone=0,dc=0;};
    float advance(float value,float target) const noexcept {
        value+=(target-value)*smoothing_;
        return std::abs(target-value)<1.0e-7f?target:value;
    }
    float applyTone(Channel& c,float raw) const noexcept {
        float x=raw*current_[Input];
        c.hp1+=current_[HpK]*(x-c.hp1);const float high=x-c.hp1;
        c.hp2+=current_[HpK]*(high-c.hp2);
        x+=(high-c.hp2-x)*current_[HpMix];
        c.tone+=toneCoefficient_*(x-c.tone);
        return c.tone*current_[Low]+(x-c.tone)*current_[High];
    }
    float applyColour(Channel& c,float interpolated,float drive,float compensation,
                      const std::array<float,Count>& controls) const noexcept {
        const float z=interpolated*drive;
        float coloured=z;
        if(controls[Warm]>1.0e-7f)coloured+=(warm(z,bias_,normalise_)-z)*controls[Warm];
        if(controls[Edge]>1.0e-7f)coloured+=(edge(z)-z)*controls[Edge];
        const float residual=coloured-z;
        c.dc+=(residual-c.dc)*dcCoefficient_;
        const float wet=(coloured-c.dc)*compensation;
        return interpolated+(wet-interpolated)*controls[Mix];
    }
   #if defined(APEX_LITE) && APEX_LITE
    // Keep the same packed 4x filter path during automation. Advance
    // each control once per base-rate frame, before either channel, and
    // reuse that row for all four colour samples and the final blend.
    void processRamp(float* left,float* right,int n) noexcept {
        constexpr int span=64;
        std::array<float,Count> controls[span];
        float dry[2][span],os[span*4],compensation[span];
        const int channels=right?2:1;
        for(int pos=0;pos<n;){
            const int count=juce::jmin(span,n-pos);
            for(int i=0;i<count;++i){
                for(size_t k=0;k<current_.size();++k)
                    current_[k]=advance(current_[k],target_[k]);
                controls[i]=current_;
                compensation[i]=1+current_[Link]*(1/current_[Drive]-1);
                for(int ch=0;ch<channels;++ch){
                    auto& sample=(ch?right:left)[pos+i];
                    const float raw=std::isfinite(sample)?juce::jlimit(-1.0e6f,1.0e6f,sample):0.0f;
                    inputPeak_=juce::jmax(inputPeak_,std::abs(raw));
                    dry[ch][i]=raw;
                    sample=applyTone(channels_[ch],raw);
                }
            }
            for(int ch=0;ch<channels;++ch){
                auto& c=channels_[ch];
                auto* d=(ch?right:left)+pos;
                c.up.interpolate<4>(d,os,count);
                for(int i=0;i<count;++i){
                    const auto& row=controls[i];
                    for(int sub=0;sub<4;++sub){
                        auto& x=os[4*i+sub];
                        x=applyColour(c,x,row[Drive],compensation[i],row);
                    }
                }
                c.down.decimate<4>(os,d,count);
                for(int i=0;i<count;++i){
                    const auto& row=controls[i];
                    const float processed=d[i]*(row[Output]*row[Phase]);
                    const float raw=dry[ch][i];
                    d[i]=row[Bypass]==1?raw:processed+(raw-processed)*row[Bypass];
                    outputPeak_=juce::jmax(outputPeak_,std::abs(d[i]));
                }
            }
            pos+=count;
        }
    }
    // Same 4x Butterworth stages and final phase as the sample loop.
    // Separate the up and down passes so the five-section IIRs can keep
    // their state in registers. No look-ahead or additional audio latency.
    void processSteady(Channel& c,float* data,int n) noexcept {
        constexpr int span=64;
        float dry[span],os[span*4];
        const float drive=current_[Drive];
        const float compensation=1+current_[Link]*(1/drive-1);
        for(int pos=0;pos<n;){
            const int count=juce::jmin(span,n-pos);
            auto* d=data+pos;
            for(int i=0;i<count;++i){
                const float raw=std::isfinite(d[i])?juce::jlimit(-1.0e6f,1.0e6f,d[i]):0.0f;
                dry[i]=raw;
                inputPeak_=juce::jmax(inputPeak_,std::abs(raw));
                d[i]=applyTone(c,raw);
            }
            c.up.interpolate<4>(d,os,count);
           #if APEX_PREAMP_FIXED_WARM
            // Dispatch the settled character once per span. Preserve the
            // add/subtract blend even for unit weight, including rounding.
            if(current_[Warm]==1.0f && current_[Edge]<=1.0e-7f){
                float saturated[span*4];
                // Keep the original rounded drive product before the bias
                // addition. Evaluate independent tanh calls before the
                // recurrent DC stage, which still visits all 4x samples.
                for(int i=0;i<count*4;++i){
                    const float z=os[i]*drive;
                    saturated[i]=std::tanh(z+.18f);
                }
                for(int i=0;i<count*4;++i){
                    const float z=os[i]*drive;
                    // Round the normalization before subtracting z on FMA targets.
                    const float shaped=(saturated[i]-bias_)*normalise_;
                    const float coloured=z+(shaped-z);
                    const float residual=coloured-z;
                    c.dc+=(residual-c.dc)*dcCoefficient_;
                    const float value=(coloured-c.dc)*compensation;
                    os[i]+=(value-os[i])*current_[Mix];
                }
            }else
           #endif
            for(int i=0;i<count*4;++i){
                os[i]=applyColour(c,os[i],drive,compensation,current_);
            }
            c.down.decimate<4>(os,d,count);
            // Keep colour, DC and both filters current even in bypass.
            if(current_[Bypass]==1.0f){
                std::memcpy(d,dry,static_cast<size_t>(count)*sizeof(float));
                outputPeak_=inputPeak_;
                pos+=count;
                continue;
            }
            for(int i=0;i<count;++i){
                const float processed=d[i]*(current_[Output]*current_[Phase]);
                d[i]=processed+(dry[i]-processed)*current_[Bypass];
                outputPeak_=juce::jmax(outputPeak_,std::abs(d[i]));
            }
            pos+=count;
        }
    }
    // Two filters of five fully initialised seven-float biquads and a
    // section count each, plus four scalars. Do not compare padding.
    static_assert(std::is_trivially_copyable_v<Channel>
        && sizeof(Channel)==2*(APEX::G10::G10ButterworthAA::kMaxSections*7*sizeof(float)+sizeof(int))+4*sizeof(float));
   #endif
    std::array<Channel,2> channels_;
    std::array<float,Count> current_{},target_{};
    Settings last_{};
    bool targetsValid_=false;
    double sampleRate_=48000;
    float smoothing_=0,toneCoefficient_=0,dcCoefficient_=0,bias_=0,normalise_=1,inputPeak_=0,outputPeak_=0;
    bool prepared_=false;
};
} // namespace APEX::Preamp

#undef APEX_PREAMP_FIXED_WARM

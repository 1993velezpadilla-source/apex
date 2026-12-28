#pragma once
#include <cstring>
#include "../ThirdParty/signalsmith-linear/fft.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>
#if defined(APEX_LITE) && APEX_LITE && (defined(__aarch64__) || defined(__SSE2__)) \
    && (defined(__clang__) || (defined(__GNUC__) && __GNUC__ >= 12)) \
    && !defined(SIGNALSMITH_USE_ACCELERATE) && !defined(SIGNALSMITH_USE_IPP) \
    && !defined(SIGNALSMITH_USE_PFFFT) && !defined(SIGNALSMITH_USE_PFFFT_DOUBLE)
 #include "LiteSpectralFFT.h"
 #define APEX_RESTORATION_FIXED_FFT 1
#endif

namespace APEX::Restoration {
enum class Mode { Peak, Noise, Room };

// Rebuild short, flat-topped crests using the slopes on their two intact shoulders.
// Edits land in a lookahead ring before any affected sample leaves the processor.
class PeakRepair {
public:
    void prepare(double rate) {
        delay = std::max(8, int(std::ceil(rate * .004)));
        clean.resize(delay + 5); original.resize(clean.size()); reset();
    }
    void reset() {
        std::fill(clean.begin(),clean.end(),0.f); std::fill(original.begin(),original.end(),0.f);
        position=0; flatLength=0; pending=0;
       #if defined(APEX_LITE) && APEX_LITE
        lastOriginal=0;
       #endif
    }
    int latency() const { return delay; }
    void tick(float x,float& dry,float& wet) {
        if(pending) { repair(x,pending); pending=0; }
       #if defined(APEX_LITE) && APEX_LITE
        // repair() only changes the clean ring, so the last original
        // sample stays valid across edits, wraparound and host blocks.
        const float previous=lastOriginal;
        lastOriginal=x;
       #else
        const float previous=original[back(1)];
       #endif
       #if defined(APEX_LITE) && APEX_LITE
        // The relative test rejects non-flat pairs, including silence.
        // Only the rare remaining candidates need the amplitude gate.
        if(std::abs(x-previous)<.000003f*std::abs(previous) && std::abs(previous)>=.015f)
       #else
        if(std::abs(previous)>=.015f && std::abs(x-previous)<.000003f*std::abs(previous))
       #endif
            flatLength=std::min(flatLength+1,delay);
        else {
            if(flatLength>=2 && flatLength+4<delay) pending=flatLength+1;
            flatLength=0;
        }
        original[position]=clean[position]=x;
        dry=original[back(delay)]; wet=clean[back(delay)];
        if(++position==int(clean.size())) position=0;
    }
private:
    int back(int n) const { const int i=position-n; return i<0?i+int(clean.size()):i; }
    void repair(float after,int count) {
        const float next=original[back(1)];
        const float peak=original[back(2)], sign=std::copysign(1.f,peak);
        const float before=original[back(count+2)];
        const float incoming=(before-original[back(count+3)])*sign;
        const float outgoing=(next-after)*sign;
        if(outgoing<=0 || incoming<=0 || (peak-before)*sign<=0 || (peak-next)*sign<=0) return;
        const float span=float(count+1);
        const float ceiling=std::abs(peak)*2.5f;
        for(int j=1;j<=count;++j) {
            const float u=float(j)/span,v=1-u;
            const float level=(1-u*u*(3-2*u))*before*sign + u*u*(3-2*u)*next*sign
                             + span*u*v*(v*incoming+u*outgoing);
            clean[back(count+2-j)]=sign*std::clamp(level,std::abs(peak),ceiling);
        }
    }
    int delay=0,position=0,flatLength=0,pending=0;
   #if defined(APEX_LITE) && APEX_LITE
    float lastOriginal=0;
   #endif
    std::vector<float> original,clean;
};

// Linked stereo, four-overlap sine-window analysis/synthesis. FFT workspaces
// and rings are allocated during construction, never by the audio callback.
class SpectralRepair {
public:
    static constexpr int size=512,hop=size/4,bins=size/2;
    explicit SpectralRepair(Mode m):mode(m),fft(size) {}
    void prepare(double rate) {
        for(int i=0;i<size;++i) window[i]=std::sin(3.141592653589793*(i+.5)/size);
        tailDecay=std::exp(float(-hop/(rate*.105)));
        learn=1-std::exp(float(-hop/(rate*.12)));
        slowLearn=1-std::exp(float(-hop/(rate*4.0)));
        reset();
    }
    void reset() {
        input={}; overlap={}; noise={}; tail={}; smooth.fill(1);
        pos=0;
    }
    void tick(const float* x,float* dry,float* wet,int channels,float detail) {
        for(int c=0;c<channels;++c) {
            dry[c]=input[c][pos]; wet[c]=overlap[c][pos];
            overlap[c][pos]=0; input[c][pos]=x[c];
        }
        pos=(pos+1)%size;
        if(pos%hop==0) analyze(channels,detail);
    }
   #if defined(APEX_LITE) && APEX_LITE
    // Work on contiguous portions of the rings. Stop before every hop
    // and analyse exactly the same complete history as the sample path.
    template<class Mix>
    void processSteady(float* const* data,int n,int channels,float detail,Mix mix) {
        for(int offset=0;offset<n;) {
            const int count=std::min(n-offset,hop-pos%hop);
            for(int c=0;c<channels;++c) {
                auto* x=data[c]+offset;
                auto* in=input[c].data()+pos;
                auto* out=overlap[c].data()+pos;
                for(int i=0;i<count;++i) {
                    const float dry=in[i],wet=out[i];
                    in[i]=x[i]; out[i]=0;
                    x[i]=mix(dry,wet);
                }
            }
            offset+=count; pos=(pos+count)%size;
            if(pos%hop==0) analyze(channels,detail);
        }
    }
   #endif
private:
    void analyze(int channels,float detail) {
        std::array<float,bins> power{};
       #if defined(APEX_LITE) && APEX_LITE
        // Matching only the latest hop could collapse stereo history.
        // A preceding stereo tail still belongs to its own overlap ring.
        const bool shared = channels==2 && std::memcmp(input[0].data(),input[1].data(),size*sizeof(float))==0;
        const int spectra = shared?1:channels;
        static constexpr std::array<float,size> silence {};
        bool active[2] {};
        for(int c=0;c<spectra;++c) {
            if(std::memcmp(input[c].data(),silence.data(),size*sizeof(float))==0) continue;
            active[c]=true;
            for(int i=0;i<size-pos;++i) time[i]=input[c][pos+i]*window[i];
            for(int i=size-pos;i<size;++i) time[i]=input[c][i-(size-pos)]*window[i];
            auto& real=re[c]; auto& imag=im[c];
            fft.fft(time.data(),real.data(),imag.data());
            const float weight=channels==2?.5f:1.f;
            for(int k=0;k<bins;++k) {
                const float p=(real[k]*real[k]+imag[k]*imag[k])*weight;
                power[k]=shared?p+p:power[k]+p;
            }
        }
       #else
        for(int c=0;c<channels;++c) {
            for(int i=0;i<size;++i) time[i]=input[c][(pos+i)%size]*window[i];
            fft.fft(time.data(),spec[c].data());
            for(int k=0;k<bins;++k) power[k]+=std::norm(spec[c][k])/channels;
        }
       #endif
        // Broadband flatness steers adaptation away from pitched foreground.
        // Room Lift tracks decaying peaks, so only Still Voice needs spectral flatness.
        float speed=0;
       #if defined(APEX_LITE) && APEX_LITE
        // The flatness of an all-zero spectrum is unity. Advance the
        // estimate and gain history as usual, without 254 log calls.
        if(mode==Mode::Noise && !active[0] && !active[1]) speed=learn;
        else if(mode==Mode::Noise && concentrated(power)) speed=slowLearn*.10f;
        else
       #endif
        if(mode==Mode::Noise) {
            double sum=0,logSum=0;
            for(int k=2;k<bins;++k) {sum+=power[k];logSum+=std::log(power[k]+1.e-12f);}
            const float flatness=float(std::exp(logSum/(bins-2))/(sum/(bins-2)+1.e-12));
            speed=flatness>.23f?learn:slowLearn*.10f;
        }
        for(int k=0;k<bins;++k) {
            const float p=power[k];
            float gain=1;
            if(mode==Mode::Noise) {
                if(p<noise[k]) noise[k]+=(p-noise[k])*learn;
                else noise[k]+=(p-noise[k])*speed;
                // Protect isolated harmonics even during a noisy onset.
                const float reference=(k>2 && k+2<bins)?(power[k-2]+power[k+2])*.5f:p;
                const float estimate=std::min(noise[k],reference*(1.4f+detail));
                gain=std::sqrt(std::clamp(1-(1.8f+detail*2)*estimate/(p+1.e-12f),.024f,1.f));
            } else {
                // Estimate late diffuse energy from each band's preceding peak.
                // Sustained bins and fresh onsets pass at unity.
                const float previous=tail[k];
                tail[k]=std::max(p,previous*tailDecay);
                const float ratio=p/(previous+1.e-12f);
                gain=.12f+.88f*std::clamp(ratio/(.36f+.34f*detail),0.f,1.f);
            }
            smooth[k]+=(gain-smooth[k])*(gain>smooth[k]?.73f:.32f);
        }
       #if defined(APEX_LITE) && APEX_LITE
        for(int c=0;c<spectra;++c) {
            if(!active[c]) continue;
            for(int k=0;k<bins;++k) { re[c][k]*=smooth[k]; im[c][k]*=smooth[k]; }
            fft.ifft(re[c].data(),im[c].data(),time.data());
            auto add=[this](std::array<float,size>& dst) {
                for(int i=0;i<size-pos;++i) dst[pos+i]+=time[i]*window[i]*(.5f/size);
                for(int i=size-pos;i<size;++i) dst[i-(size-pos)]+=time[i]*window[i]*(.5f/size);
            };
            add(overlap[c]);
            if(shared) add(overlap[1]);
        }
       #else
        for(int c=0;c<channels;++c) {
            for(int k=0;k<bins;++k) spec[c][k]*=smooth[k];
            fft.ifft(spec[c].data(),time.data());
            for(int i=0;i<size;++i) overlap[c][(pos+i)%size]+=time[i]*window[i]*(.5f/size);
        }
       #endif
    }
   #if defined(APEX_LITE) && APEX_LITE
    static bool concentrated(const std::array<float,bins>& power) {
        // AM-GM on equal halves bounds flatness by 2*sqrt(a*b)/(a+b)
        // for half sums a,b. A 100:1 ratio guarantees at most 0.199,
        // well below the 0.23 decision even with float rounding. Include
        // the analysis floor. Keep the log test for all ambiguous cases.
        constexpr int half=(bins-2)/2;
        static_assert(2*half==bins-2);
        double a=half*1.e-12,b=a;
        for(int k=2;k<2+half;++k) { a+=power[k]; b+=power[k+half]; }
        return std::isfinite(a) && std::isfinite(b)
            && (a>100*b || b>100*a);
    }
   #endif
    Mode mode;
   #if defined(APEX_RESTORATION_FIXED_FFT)
    signalsmith::linear::SimpleRealFFT<float,LiteSpectralFFT> fft;
   #else
    signalsmith::linear::SimpleRealFFT<float> fft;
   #endif
    std::array<std::array<float,size>,2> input{},overlap{};
   #if defined(APEX_LITE) && APEX_LITE
    std::array<std::array<float,bins>,2> re{},im{};
   #else
    std::array<std::array<std::complex<float>,bins>,2> spec{};
   #endif
    std::array<float,size> window{},time{};
    std::array<float,bins> noise{},tail{},smooth{};
    int pos=0;
    float tailDecay=0,learn=0,slowLearn=0;
};
}

#undef APEX_RESTORATION_FIXED_FFT

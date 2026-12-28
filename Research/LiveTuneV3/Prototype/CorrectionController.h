#pragma once
#include "PitchDetector.h"
#include "TonalTarget.h"

namespace apex::v3 {
// Independent experimental control stream, not a pitch shifter.
// Single audio-thread instance; prepare/setControls require external serialization.
// Independent range presets, not recovered Antares frequency boundaries.
enum class VocalRange : unsigned { Full, BaritoneBass, AltoTenor, Soprano };
struct RangeLimits { double low,high; };
inline RangeLimits rangeLimits(VocalRange r) noexcept {
    switch(r){
        case VocalRange::BaritoneBass:return {55,350};
        case VocalRange::AltoTenor:return {80,550};
        case VocalRange::Soprano:return {130,1000};
        default:return {55,1000};
    }
}
// Original smooth dead-zone policy. At Flex=0 the correction is unchanged;
// at Flex=1 deviations <=25 cents remain untouched, with a smooth 25-cent ramp.
// No claim that this matches the unverified commercial FlexTune curve.
inline double flexibleCorrection(double correction,double flex) noexcept {
    const double width=25*flex;
    if(width<=0)return correction;
    const double cents=std::abs(correction)*1200;
    const double t=std::clamp((cents-width)/width,0.,1.);
    return correction*t*t*(3-2*t);
}
struct Controls {
    double a4 = 440, retuneMs = 20, humanize = 0;
    unsigned root = 0;
    std::uint16_t mask = 0xfff;
    double flexTune = 0;
    VocalRange vocalRange = VocalRange::Full;
    double tracking = 50.0;
};
// Research-only acquisition profile; no change to audio transport delay.
enum class AcquisitionProfile { Standard40ms, ExperimentalRangeAware, ExperimentalFilteredRangeAware, ExperimentalOctaveAware, ExperimentalConservativeOctave, ExperimentalStrictVoicing, ExperimentalFiltered40ms, ExperimentalRecentVoicing, ExperimentalRecent10ms, ExperimentalRaw10ms };
#if defined(APEX_LITE) && APEX_LITE
namespace detail {
// Copy in contiguous spans, keeping the same finite-value policy and
// ring position even when a host chunk crosses the end of a history.
inline void writeVoiceHistory(float* ring,int size,int& write,const float* input,int samples) noexcept {
    if(size<=0)return;
    while(samples>0){
        const int count=std::min(samples,size-write);
        for(int i=0;i<count;++i)ring[write+i]=std::isfinite(input[i])?input[i]:0.f;
        write+=count;
        if(write==size)write=0;
        samples-=count;
        input+=count;
    }
}
}
#endif
class CorrectionController {
    friend class VocalPlaybackCache;
    friend class VocalCorrectionPrototype;
    PitchDetector detector;
    std::array<float,4096> ring{}, frame{}, filtered{};
    Controls controls{};
    AcquisitionProfile acquisition=AcquisitionProfile::Standard40ms;
    bool analyzed=false;
    double sr = 0, logRatio = 0, desired = 0, fundamental = 0;
    int length = 0, hop = 0, write = 0, count = 0, since = 0;
    int note = -1, held = 0;
    double coeff = 0;
#if defined(APEX_LITE) && APEX_LITE
    double lastTimeScale = -1;
#endif
    void advanceRatio() noexcept {
        // A compiler can otherwise contract only one of the live and
        // silent loops, changing the smoothing state by one ulp.
#if defined(APEX_LITE) && APEX_LITE && defined(FP_FAST_FMA)
        logRatio=std::fma(coeff,desired-logRatio,logRatio);
#else
        logRatio+=coeff*(desired-logRatio);
#endif
    }
    void updateCoefficient() noexcept {
        // Original prototype policy: increase time constant on sustained notes.
        // A 1 ms minimum is a safety floor, not a latency claim.
        const double sustain = held >= int(sr * 0.12) ? controls.humanize : 0;
        const double tau = std::max(1.0, controls.retuneMs + 120.0 * sustain);
#if defined(APEX_LITE) && APEX_LITE
        const double timeScale = sr * tau;
        if (timeScale == lastTimeScale) return;
        lastTimeScale = timeScale;
        coeff = -std::expm1(-1000.0 / timeScale);
#else
        coeff = -std::expm1(-1000.0 / (sr * tau));
#endif
    }
    bool useRecentVoicing() const noexcept {
        return acquisition==AcquisitionProfile::ExperimentalRecentVoicing||acquisition==AcquisitionProfile::ExperimentalRecent10ms;
    }
    bool fastClock() const noexcept {
        return acquisition==AcquisitionProfile::ExperimentalRecent10ms||acquisition==AcquisitionProfile::ExperimentalRaw10ms;
    }
    int activeWindow() const noexcept {
        if(acquisition==AcquisitionProfile::Standard40ms||acquisition==AcquisitionProfile::ExperimentalFiltered40ms||useRecentVoicing()||fastClock()||sr==0)return length;
        const auto range=rangeLimits(controls.vocalRange);
        return std::min(length,std::max(int(std::ceil(sr*.020)),
                            2*int(std::ceil(sr/range.low))+2));
    }
    // Causal recent-frame support: reject an old pitch estimate when the
    // newest samples no longer carry the same periodicity. Research only.
    bool recentVoicing(int window,double hz) const noexcept {
        if(!std::isfinite(hz)||hz<=0)return false;
        const double lag=sr/hz;
        const int whole=int(std::floor(lag));
        const double frac=lag-whole;
        const int span=std::min(int(std::round(sr*.012)),window-whole-1);
        if(span<16)return false;
        double sx=0,sy=0,xx=0,yy=0,xy=0;
        for(int i=window-span;i<window;++i){
            const double a=frame[i];
            const double b=frame[i-whole]*(1-frac)+frame[i-whole-1]*frac;
            sx+=a;sy+=b;xx+=a*a;yy+=b*b;xy+=a*b;
        }
        const double vx=std::max(0.,xx-sx*sx/span),vy=std::max(0.,yy-sy*sy/span);
        if(vx<span*1e-10||vy<span*1e-10)return false;
        const double balance=std::min(vx,vy)/std::max(vx,vy);
        const double corr=(xy-sx*sy/span)/std::sqrt(vx*vy);
        const double minimumCorrelation = .65 + (50.0 - controls.tracking) * .003;
        return balance >= .08 && corr >= minimumCorrelation;
    }
#if defined(APEX_LITE) && APEX_LITE
    bool silentRecentWindow(int window) const noexcept {
        // recentVoicing() always rejects a zero-variance suffix of this
        // length or shorter. Older voiced samples still need to reach the
        // shifter, so skip only the detector, never the audio or its clock.
        static constexpr std::array<float,1152> silence{}; // 12 ms at 96 kHz
        if(ring[write ? write-1 : length-1]!=0.f)return false;
        const int n=int(std::round(sr*.012));
        if(n<=0 || n>window || n>int(silence.size()))return false;
        const int start=(write+length-n)%length;
        const int first=std::min(n,length-start);
        return std::memcmp(ring.data()+start,silence.data(),first*sizeof(float))==0 &&
               (first==n || std::memcmp(ring.data(),silence.data(),(n-first)*sizeof(float))==0);
    }
#endif
    void analyze(int window) noexcept {
        const int begin=(write+length-window)%length;
        const int first=std::min(window,length-begin);
#if defined(APEX_LITE) && APEX_LITE
        // This profile uses the unfiltered frame. A rejected silent suffix
        // needs no linear copy; the unvoiced state update still runs below.
        const bool skip=detector.liteSchedule() && acquisition==AcquisitionProfile::ExperimentalRecent10ms &&
                        silentRecentWindow(window);
        if(!skip)
#endif
        {
            std::copy_n(ring.data()+begin,first,frame.data());
            std::copy_n(ring.data(),window-first,frame.data()+first);
        }
        const auto range=rangeLimits(controls.vocalRange);
        const float* analysis=frame.data();
        if(acquisition!=AcquisitionProfile::Standard40ms&&acquisition!=AcquisitionProfile::ExperimentalRangeAware&&!useRecentVoicing()&&!fastClock()){
            // Centered, truncated moving average over existing frame only.
            // Suppress broadband noise without filtering the audible signal.
            const int radius=std::max(1,int(std::round(sr*.0002)));
            int left=0,right=std::min(window-1,radius);
            double sum=0;
            for(int j=left;j<=right;++j)sum+=frame[j];
            for(int i=0;i<window;++i){
                const int nextLeft=std::max(0,i-radius),nextRight=std::min(window-1,i+radius);
                while(left<nextLeft)sum-=frame[left++];
                while(right<nextRight)sum+=frame[++right];
                filtered[i]=float(sum/(right-left+1));
            }
            analysis=filtered.data();
        }
        const bool conservative=acquisition==AcquisitionProfile::ExperimentalConservativeOctave||acquisition==AcquisitionProfile::ExperimentalStrictVoicing;
        PitchEstimate p{false,0,0};
#if defined(APEX_LITE) && APEX_LITE
#if defined(APEX_VOCAL_REST_TEST)
        if(skip)++skippedRecentAnalyses;
#endif
        if(!skip)
#endif
            p=detector.analyze(analysis,window,sr,range.low,range.high,acquisition==AcquisitionProfile::ExperimentalOctaveAware||conservative,conservative?.012:.004,fastClock(),
                               .8 + (50.0 - controls.tracking) * .002);
        // Research-only confidence rejection. No change to audible input.
        if(acquisition==AcquisitionProfile::ExperimentalStrictVoicing&&p.confidence<.90)p={false,0,0};
        if(useRecentVoicing()&&p.voiced&&!recentVoicing(window,p.hz))p={false,0,0};
        fundamental=p.voiced?p.hz:0;
        const auto t=p.voiced ? selectTarget(p.hz,controls.a4,controls.root,controls.mask)
                              : Target{false,-1,0,1};
        if (!t.valid) { note=-1; held=0; desired=0; }
        else {
            held = t.midi==note ? std::min(held+hop,int(sr)) : 0;
            note=t.midi;
            desired=flexibleCorrection(std::clamp(std::log2(t.ratio),-1.0,1.0),controls.flexTune);
        }
        updateCoefficient();
    }
public:
#if defined(APEX_LITE) && APEX_LITE && defined(APEX_VOCAL_REST_TEST)
    unsigned skippedRecentAnalyses=0;
#endif
    bool setControls(Controls c) noexcept {
        if(!std::isfinite(c.a4)||c.a4<400||c.a4>480||
           !std::isfinite(c.retuneMs)||c.retuneMs<0||c.retuneMs>400||
           !std::isfinite(c.humanize)||c.humanize<0||c.humanize>1||
           !std::isfinite(c.tracking)||c.tracking<0||c.tracking>100||
           c.root>=12||!(c.mask&0xfff)||!std::isfinite(c.flexTune)||c.flexTune<0||c.flexTune>1||
           static_cast<unsigned>(c.vocalRange)>3) return false;
        if(acquisition!=AcquisitionProfile::Standard40ms&&c.vocalRange!=controls.vocalRange){
            analyzed=false; since=held=0; note=-1; fundamental=desired=0;
        }
        controls=c;
        if(sr>0) updateCoefficient();
        return true;
    }
    bool prepare(double rate,AcquisitionProfile profile=AcquisitionProfile::Standard40ms) noexcept {
        if(!std::isfinite(rate)||rate<8000||rate>96000) return false;
        if(static_cast<unsigned>(profile)>static_cast<unsigned>(AcquisitionProfile::ExperimentalRaw10ms))return false;
        acquisition=profile; analyzed=false; sr=rate;
        length=std::max(int(std::ceil(sr*0.04)),2*int(std::ceil(sr/55))+2);
        hop=std::max(1,int(std::round(sr*(fastClock()?.010:.020))));
        if(sr>48000||fastClock())detector.prepare(length);
        write=count=since=held=0; note=-1; desired=logRatio=fundamental=0;
        ring.fill(0); frame.fill(0);
        updateCoefficient();
        return true;
    }
    // Keep the current input window available for immediate reacquisition.
    void ingestBypassed(const float* input, int samples) noexcept {
#if defined(APEX_LITE) && APEX_LITE
        detail::writeVoiceHistory(ring.data(),length,write,input,samples);
#else
        for (int i = 0; i < samples; ++i) {
            ring[write] = std::isfinite(input[i]) ? input[i] : 0.f;
            if(++write==length)write=0;
        }
#endif
        count = std::min(length, count + samples);
        analyzed = false;
        since = held = 0;
        note = -1;
        desired = logRatio = fundamental = 0;
    }

    // Output is a per-sample frequency ratio, NOT corrected audio.
    void process(const float* input,double* ratio,int n,double* estimatedHz=nullptr) noexcept {
        if(!input||!ratio||n<=0||sr==0) return;
        const int window=activeWindow();
        for(int i=0;i<n;++i) {
            const float x=input[i];
            ring[write]=std::isfinite(x)?x:0.f;
            if(++write==length)write=0;
            if(count<length)++count;
            if(count>=window&&(!analyzed||++since>=hop)){
                analyze(window); analyzed=true; since=0;
            }
            advanceRatio();
#if defined(APEX_LITE) && APEX_LITE
            ratio[i]=logRatio == 0. ? 1. : std::exp2(logRatio);
#else
            ratio[i]=std::exp2(logRatio);
#endif
            if(estimatedHz) estimatedHz[i]=fundamental;
        }
    }
    int targetNote() const noexcept { return note; }
    double detectedHz() const noexcept { return fundamental; }
    int analysisWindow() const noexcept { return activeWindow(); }
    int analysisHop() const noexcept { return hop; }
};
}

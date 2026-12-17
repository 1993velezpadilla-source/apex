#pragma once
#include "CorrectionController.h"

namespace apex::v3 {
// Nominal unity delay selected at prepare. Shifted tap positions vary with pitch.
enum class TransportProfile { Standard25ms, Experimental20ms, Live750us };
// Original experimental pitch-synchronous delay-splice processor.
// Mono, fully wet output, variable effective delay; not production PDC.
// No heap allocations. Caller serializes configuration and audio processing.
// Optional per-sample research observation of the interpolation tap centers.
struct DelayObservation { double primary=0, secondary=0, secondaryWeight=0; };
template<int maxRate>
class PitchShifterAtRate {
    friend class VocalPlaybackCache;
    static constexpr int capacity=8192 * ((maxRate + 95999) / 96000);
    std::array<float,capacity> history{};
    int write=0, nominal=0, fadePos=0, fadeLength=0, filled=0;
    bool localAlignment=true,live=false,returning=false;
    int unvoiced=0;
    double livePhase=0;
    double sr=0, delay=0, other=0, period=0;
    float sample(int back) const noexcept {
        return history[(write+capacity-back)%capacity];
    }
    double read(double d) const noexcept {
        d=std::clamp(d,2.0,double(capacity-3));
        const int k=int(d);
        const double x=d-k;
        const double a=sample(k-1), b=sample(k), c=sample(k+1), e=sample(k+2);
        // Cubic Lagrange interpolation, integer positions are exact.
        return -a*x*(x-1)*(x-2)/6
               +b*(x+1)*(x-1)*(x-2)/2
               -c*(x+1)*x*(x-2)/2
               +e*(x+1)*x*(x-1)/6;
    }
    // Original bounded local waveform alignment at splice start. The
    // detector period remains the search center; no dry mix or extra lookahead.
    double alignedPeriod(double sign) const noexcept {
        constexpr int points=16;
        const double span=period*0.5;
        const double low=period*0.96, high=period*1.04;
        const double first=std::min(delay,delay+sign*high);
        const double last=std::max(delay,delay+sign*high)+span;
        if(first<2 || last+3>=filled || last+3>=capacity)return period;
        std::array<double,points> reference{};
        double energy=0;
        for(int j=0;j<points;++j){
            reference[j]=read(delay+span*j/(points-1));
            energy+=reference[j]*reference[j];
        }
        if(energy<1e-9)return period;
        const auto score=[&](double candidate) noexcept {
            double loss=0, power=0;
            for(int j=0;j<points;++j){
                const double v=read(delay+sign*candidate+span*j/(points-1));
                const double d=v-reference[j];
                loss+=d*d;power+=v*v;
            }
            return loss/(energy+power+1e-12);
        };
        const double baseline=score(period);
        if(baseline<1e-12)return period;
        double best=period, bestScore=baseline;
        for(int k=int(std::ceil(low));k<=int(std::floor(high));++k){
            const double loss=score(k);
            if(loss<bestScore){best=k;bestScore=loss;}
        }
        // Refine a noninteger period locally, without moving a near-exact match.
        if(bestScore>1e-12 && best-1>=low && best+1<=high){
            const double left=score(best-1), right=score(best+1);
            const double curvature=left-2*bestScore+right;
            if(curvature>1e-12){
                const double candidate=best+std::clamp(0.5*(left-right)/curvature,-1.,1.);
                const double loss=score(candidate);
                if(loss<bestScore){best=candidate;bestScore=loss;}
            }
        }
        return bestScore<0.8*baseline?best:period;
    }
public:
    // Research A/B selection, fixed at construction; default remains aligned.
    PitchShifterAtRate() noexcept = default;
    explicit PitchShifterAtRate(bool align) noexcept : localAlignment(align) {}
    bool prepare(double rate,TransportProfile profile=TransportProfile::Standard25ms) noexcept {
        if(!std::isfinite(rate)||rate<8000||rate>maxRate) return false;
        if(profile!=TransportProfile::Standard25ms&&profile!=TransportProfile::Experimental20ms
           &&profile!=TransportProfile::Live750us)return false;
        live=profile==TransportProfile::Live750us;
        sr=rate; nominal=int(std::round(sr*(live?.00075:profile==TransportProfile::Standard25ms?.025:.020)));
        delay=other=nominal; period=sr/220;
        unvoiced=0; returning=false; livePhase=0;
        write=fadePos=fadeLength=filled=0; history.fill(0);
        return true;
    }
    int nominalDelaySamples() const noexcept { return nominal; }
    void ingestBypassed(const float* input, int samples) noexcept {
        for (int i = 0; i < samples; ++i) {
            history[write] = std::isfinite(input[i]) ? input[i] : 0.f;
            write = (write + 1) % capacity;
        }
        filled = std::min(capacity, filled + samples);
        delay = other = nominal;
        unvoiced=0; returning=false; livePhase=0;
        fadePos = fadeLength = 0;
    }

    float processSample(float input,double ratio,double hz,DelayObservation* observation=nullptr) noexcept {
        if(sr==0) return 0;
        history[write]=std::isfinite(input)?input:0;
        filled=std::min(capacity,filled+1);
        // During consonants and rests the live tap settles at an exact
        // integer position. No interpolation or splice can occur in this state.
        if(live && !observation && hz==0. && fadeLength==0 && delay==nominal &&
           unvoiced>=int(sr*.012)){
            unvoiced=std::min(unvoiced+1,int(sr));
            const float out=sample(nominal);
            write=(write+1)%capacity;
            return out;
        }
        if(std::isfinite(hz)&&hz>=55*0.995&&hz<=1000*1.005)
            period=sr/std::clamp(hz,55.0,1000.0);
        const double r=std::isfinite(ratio)?std::clamp(ratio,0.5,2.0):1.0;
        const double drift=1-r;
        // The live tap starts at the nominal delay. When pitching up,
        // splice to a previous cycle before exhausting the causal history.
        // Downshifts may only splice forward once a whole cycle fits.
        const double lower=live?std::max(nominal*.6,4.-drift*period*.5):nominal-period*.5;
        const double upper=live?nominal+period:nominal+period*.5;
        if(live)unvoiced=hz>0?0:std::min(unvoiced+1,int(sr));
        if(live && fadeLength==0 && unvoiced>=int(sr*.012)){
            // Relax to the short tap during unvoiced material. Do not let
            // residual retune smoothing keep the next attack a cycle behind.
            if(delay!=nominal){
                other=nominal;
                returning=true;
                fadeLength=std::max(8,int(std::round(sr*.004)));
                fadePos=0;livePhase=0;
            }
        } else if(fadeLength==0 && ((delay<lower && drift<0)
                                  ||(delay>upper && drift>0))) {
            const double sign=drift<0?1.:-1.;
            other=delay+sign*(localAlignment?alignedPeriod(sign):period);
            fadeLength=std::max(8,int(std::round(period*0.5)));
            fadePos=0;livePhase=0;
        }
        const double step=live&&(returning||unvoiced>=int(sr*.012))?0.:drift;
        if(observation){
            observation->primary=std::clamp(delay,2.0,double(capacity-3));
            observation->secondary=observation->primary;
            observation->secondaryWeight=0;
        }
        double y=read(delay);
        if(fadeLength>0) {
            const double t=live?livePhase:double(fadePos)/double(fadeLength-1);
            // Complementary raised-cosine weights; no undelayed dry path.
            const double w=0.5-0.5*std::cos(3.14159265358979323846*t);
            if(observation){
                observation->secondary=std::clamp(other,2.0,double(capacity-3));
                observation->secondaryWeight=w;
            }
            y+=(read(other)-y)*w;
            if(live){
                // Complete the cosine fade before a moving tap meets the
                // writer, even if the correction reverses during a splice.
                const double room=std::max(1.,std::min(delay,other)-2.);
                const double increment=std::max(1./(fadeLength-1),(1.-t)*(-step)/room);
                livePhase=std::min(1.,t+increment);
            }
            other+=step;
            if(++fadePos==fadeLength || t>=1.){
                delay=other; fadeLength=fadePos=0; returning=false;
            } else delay+=step;
        } else delay+=step;
        delay=std::clamp(delay,2.0,double(capacity-3));
        other=std::clamp(other,2.0,double(capacity-3));
        write=(write+1)%capacity;
        return std::isfinite(y)?float(std::clamp(y,-double(std::numeric_limits<float>::max()),double(std::numeric_limits<float>::max()))):0;
    }
};
using PitchShifter = PitchShifterAtRate<96000>;
class VocalCorrectionPrototype {
    friend class VocalPlaybackCache;
    CorrectionController controller;
    PitchShifter shifter;
    bool ready=false;
public:
    bool prepare(double rate,TransportProfile profile=TransportProfile::Standard25ms,
                 AcquisitionProfile acquisition=AcquisitionProfile::Standard40ms) noexcept {
        ready=controller.prepare(rate,acquisition)&&shifter.prepare(rate,profile);
        return ready;
    }
    bool setControls(Controls c) noexcept { return controller.setControls(c); }
    int nominalDelaySamples() const noexcept { return shifter.nominalDelaySamples(); }
    // Read-only observations, accessed exclusively by the audio producer.
    int targetNote() const noexcept { return controller.targetNote(); }
    double detectedHz() const noexcept { return controller.detectedHz(); }
    void ingestBypassed(const float* input, int samples) noexcept {
        if (!ready || input == nullptr || samples <= 0) return;
        controller.ingestBypassed(input, samples);
        shifter.ingestBypassed(input, samples);
    }

    // Supports identical input/output buffers, not partially overlapping ranges.
    void process(const float* input,float* output,int n) noexcept {
        if(!ready||!input||!output||n<=0)return;
        // With ready and non-null input the controller writes all count
        // entries of both arrays. Only those entries are consumed below.
        std::array<double,256> ratios, pitches;
        for(int offset=0;offset<n;){
            const int count=std::min(256,n-offset);
            controller.process(input+offset,ratios.data(),count,pitches.data());
            for(int i=0;i<count;++i)
                output[offset+i]=shifter.processSample(input[offset+i],ratios[i],pitches[i]);
            offset+=count;
        }
    }
};
}

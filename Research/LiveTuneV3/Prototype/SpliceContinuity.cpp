#include "PitchShifter.h"
#include <cstdio>
#include <vector>
#include <cmath>
#include <algorithm>

namespace {
constexpr double pi=3.14159265358979323846;
constexpr int periodSamples=200;
unsigned checks=0, failures=0;
void check(bool pass){++checks;if(!pass)++failures;}
double wave(double index){
    const double a=2*pi*index/periodSamples;
    return .31*std::sin(a)+.12*std::sin(2*a+.2)+.06*std::sin(3*a-.4);
}
double ratioAt(int i,double sr){
    const double t=i/sr;
    if(t<.10)return 1;
    if(t<.20)return .8;
    if(t<.30)return 1.2;
    if(t<.40)return .8+4*(t-.30);
    if(t<.50)return 1;
    return 1.2;
}
double projection(const std::vector<float>& y,int first,int count,double cyclesPerSample){
    double s=0,c=0;
    for(int k=0;k<count;++k){
        const double a=2*pi*cyclesPerSample*k;
        s+=y[first+k]*std::sin(a);
        c+=y[first+k]*std::cos(a);
    }
    return 2*std::hypot(s,c)/count;
}
void run(double sr,double pitchError){
    apex::v3::PitchShifter sh;
    check(sh.prepare(sr));
    const int n=int(.8*sr);
    std::vector<float> y(n);
    double idealPosition=-sh.nominalDelaySamples();
    double maxErr=0,maxStepErr=0,sumSq=0,prevIdeal=0;
    unsigned measured=0;
    for(int i=0;i<n;++i){
        const double ratio=ratioAt(i,sr);
        const double expected=wave(idealPosition);
        y[i]=sh.processSample(float(wave(i)),ratio,(sr/periodSamples)*(1+pitchError));
        check(std::isfinite(y[i]));
        if(i>=int(.10*sr)){
            const double error=std::abs(double(y[i])-expected);
            maxErr=std::max(maxErr,error);
            maxStepErr=std::max(maxStepErr,std::abs((double(y[i])-y[i-1])-(expected-prevIdeal)));
            sumSq+=error*error;
            ++measured;
            // Exact periodic, exact pitch: analytic phase-continuous oracle.
            // Tolerance accommodates cubic interpolation and float storage.
            if(pitchError==0)check(error<2e-4);
        }
        prevIdeal=expected;
        idealPosition+=ratio;
    }
    constexpr int length=10000;
    const int start=n-length;
    const double dry=projection(y,start,length,1./periodSamples);
    const double wet=projection(y,start,length,1.2/periodSamples);
    const double dryDb=20*std::log10(std::max(1e-15,dry)/std::max(1e-15,wet));
    if(pitchError==0){
        check(maxStepErr<4e-4);
        check(std::abs(wet-.31)<.001);
        check(dryDb< -50.);
    }
    // Gate residual leakage and phase error for the exact-period fixture
    // even when the supplied detector estimate is deliberately inaccurate.
    if(pitchError!=0){
        check(maxErr<.002);
        check(maxStepErr<.001);
        check(std::abs(wet-.31)<.001);
        check(dryDb< -50.);
    }
    // Synthetic periodic oracle only, not universal vocal quality.
    std::printf("Splice sr=%.0f estimate_bias=%+.3f max_error=%.9g rms_error=%.9g max_step_error=%.9g original_to_shifted_dB=%.6f shifted_amplitude=%.9g\n",
                sr,pitchError,maxErr,std::sqrt(sumSq/measured),maxStepErr,dryDb,wet);
}
}
int main(){
    for(double sr:{44100.,48000.,96000.})
        for(double error:{0.,-.01,.01,-.03,.03})run(sr,error);
    std::printf("Splice continuity: %u checks; %u failures\n",checks,failures);
    return failures!=0;
}

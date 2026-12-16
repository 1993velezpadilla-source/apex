#include "PitchShifter.h"
#include <cassert>
#include <random>
#include <vector>

using namespace apex::v3;

static void checkDetector(double rate, int frames) {
    PitchDetector fast, direct(false);
    fast.prepare(frames);
    std::vector<float> input(frames);
    std::mt19937 rng(47);
    std::uniform_real_distribution<float> noise(-1.f, 1.f);
    for (double pitch : {82.4, 185.3, 410.7, 799.1}) {
        for (double amplitude : {0., .1, .25, .45}) {
            for (int i = 0; i < frames; ++i)
                input[i] = float(.6 * std::sin(i * 6.283185307 * pitch / rate) + amplitude * noise(rng));
            for (double threshold : {.7, .8, .9}) {
                auto a = fast.analyze(input.data(), frames, rate, 55, 1000, false, .004, true, threshold);
                auto b = direct.analyze(input.data(), frames, rate, 55, 1000, false, .004, true, threshold);
                assert(a.voiced == b.voiced && std::abs(a.hz-b.hz) < 1.e-5);
            }
        }
    }
}

static int trackedFrames(double tracking) {
    CorrectionController controller;
    assert(controller.prepare(48000, AcquisitionProfile::ExperimentalRecent10ms));
    Controls controls;
    controls.tracking = tracking;
    assert(controller.setControls(controls));
    std::mt19937 rng(42);
    std::uniform_real_distribution<float> noise(-1.f, 1.f);
    int accepted = 0;
    for (int hop = 0; hop < 300; ++hop) {
        float x[480];
        double ratio[480];
        const double amplitude = .2 + .003 * (hop % 200);
        for (int i = 0; i < 480; ++i)
            x[i] = float(.65 * std::sin((480 * hop + i) * .029) + amplitude * noise(rng));
        controller.process(x, ratio, 480);
        accepted += controller.detectedHz() > 0.;
    }
    return accepted;
}

static void checkLiveCorrection() {
 for(double sr:{44100.,48000.,96000.})for(double hz:{107.,216.,448.}){
    VocalCorrectionPrototype sh;
    assert(sh.prepare(sr,TransportProfile::Live750us,AcquisitionProfile::ExperimentalRecent10ms));
    Controls ctrl;ctrl.retuneMs=5;
    assert(sh.setControls(ctrl));
    int n=int(sr);std::vector<float>x(n),y(n);
    x[0]=.7f;
    for(int i=1;i<n;++i)x[i]=float(.5*std::sin(6.283185307179586*hz*i/sr));
    sh.process(x.data(),y.data(),n);
    int onset=0;while(onset<n&&y[onset]==0)++onset;
    assert(onset==sh.nominalDelaySamples());
    int count=0;double first=0,last=0,maxdelta=0;
    for(int i=n/3;i<n;++i){
        maxdelta=std::max(maxdelta,std::abs(double(y[i]-y[i-1])));
        if(y[i-1]<=0&&y[i]>0){
            const double t=i-1-y[i-1]/(y[i]-y[i-1]);if(!count) first=t;last=t;++count;
        }
    }
    const double measured=sr*(count-1)/(last-first);
    std::printf("sr=%.0f input=%.1f latency=%d steadyPitch=%.4f step=%.6f\n",sr,hz,onset,measured,maxdelta);
    assert(std::abs(measured-(hz<150?110:hz<300?220:440))<.1);
    assert(maxdelta<.04);
 }
}

int main() {
    checkLiveCorrection();
    for (double rate : {44100., 48000., 96000.}) checkDetector(rate, int(std::ceil(rate * .04)));
    const int strict = trackedFrames(0), normal = trackedFrames(50), relaxed = trackedFrames(100);
    assert(strict < normal && normal < relaxed);
    for(double rate : {44100.,48000.,96000.}) {
        PitchShifter shifter;
        assert(shifter.prepare(rate,TransportProfile::Live750us));
        assert(shifter.nominalDelaySamples()==int(std::round(rate*.00075)));
        for(int i=0;i<rate*.03;++i)
            assert(shifter.processSample(i==0?1.f:0.f,1.,220.)==(i==shifter.nominalDelaySamples()?1.f:0.f));
        for(double ratio : {.5,.88,1.12,1.5,2.}) {
            assert(shifter.prepare(rate,TransportProfile::Live750us));
            for(int i=0;i<rate*.3;++i) {
                const double omega=6.283185307179586*55/rate;
                const float y=shifter.processSample(float(std::sin(i*omega)),ratio,55.);
                if(i>rate*.08) assert(std::abs(y-std::sin((i*ratio-shifter.nominalDelaySamples())*omega))<1.e-4);
            }
        }
    }
    for (int block : {16, 32, 64, 92, 96, 128, 192, 256, 512, 1024}) {
        VocalCorrectionPrototype dsp;
        assert(dsp.prepare(48000, TransportProfile::Live750us, AcquisitionProfile::ExperimentalRecent10ms));
        std::vector<float> x(block), y(block);
        int sample = 0;
        auto tone = [](int t){ return float(.3 * std::sin(t * (440. * 6.283185307 / 48000.))); };
        for (int i = 0; i < 60; ++i) {
            for (auto& value : x) value = tone(sample++);
            dsp.ingestBypassed(x.data(), block);
        }
        for (int j=0;j<block;++j) x[j]=tone(sample+j);
        dsp.process(x.data(), y.data(), block);
        assert(std::abs(y[0] - tone(sample - dsp.nominalDelaySamples())) < 1.e-6);
        for (int i = 1; i < block; ++i) assert(std::abs(y[i]-y[i-1]) < .025);
    }
    std::printf("Tracking accepted voiced hops: strict=%d default=%d relaxed=%d; FFT reference and bypass resume passed\n",
                strict, normal, relaxed);
}

// Standalone JUCE regression. Link the DAW test support sources used by
// TrackFreezeEngine.cpp. Exercises both Lite and normal desktop builds.
#include <JuceHeader.h>
#include "MasterCore/MasterBusEngine.h"
#include "LimiterCore/ApexLimiterProcessor.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace {
#define CHECK_METER(x) do { if (!(x)) { \
    std::fprintf(stderr, "Meter check failed at line %d: %s\n", __LINE__, #x); \
    std::exit(1); } } while (false)
bool closeDb(float a, float b) { return std::abs(a-b) < .0001f; }

void checkWindow()
{
    DAW::MixerPeakReadout level;
    DAW::MixerPeakWindow peaks;
    float l, r, dt;
    auto poll = [&](double ms) {
        const bool fresh = peaks.consume(l,r,dt);
        level.advance(ms,fresh,l,r,dt);
    };
    peaks.push(1.f,0.f,.06f);
    peaks.push(0.f,.5f,.06f);
    peaks.push(0.f,0.f,.06f);
    poll(0.);
    CHECK_METER(l == 1.f && r == .5f && level.db() == 0.f);
    poll(45.);
    CHECK_METER(level.db() == 0.f);
    peaks.push(.1f,.25f,.06f);
    poll(60.);
    CHECK_METER(closeDb(level.db(),-12.0412f));
    peaks.push(0.f,0.f,.06f);
    poll(120.);
    CHECK_METER(level.db() == DAW::MixerPeakReadout::floorDb);
    peaks.push(1.f,0.f,.06f);
    poll(180.);
    poll(310.);
    CHECK_METER(level.db() == DAW::MixerPeakReadout::floorDb);

    DAW::Track track("preview","Preview");
    track.publishMixerPeaks(.8f,.9f,.01f);
    track.setPeakLevels(.1f,.2f,.01f);
    float output;
    CHECK_METER(track.consumePeakLevels(l,r,dt,&output));
    CHECK_METER(output == .2f && l == .8f && r == .9f);
}

int checkMasterAndLimiter(int rate, int n)
{
    DAW::Track track("master","Master");
    track.setMaster(true);
    track.setVolume(1.f);
    DAW::MasterBusEngine master;
    master.bindMasterTrack(&track);
    master.prepare(rate,n);
    master.getCeiling().setMode(DAW::MasterCeilingCore::Mode::Off);
    master.getDither().setMode(DAW::MasterDitherCore::Mode::Off);
    juce::AudioBuffer<float> b(2,n);
    float *left = b.getWritePointer(0), *right = b.getWritePointer(1);
    double t = 0.;
    auto compare = [&](float peakL, float peakR) {
        float l, r, seconds, output;
        CHECK_METER(track.consumePeakLevels(l,r,seconds,&output));
        if (l != peakL || r != peakR) std::fprintf(stderr,"rate %d n %d t %g actual %.9g %.9g expected %.9g %.9g\n",rate,n,t,l,r,peakL,peakR);
        CHECK_METER(l == peakL && r == peakR && output == std::max(peakL,peakR));
        t += 20.;
        const auto display = master.getPostMeter().readDisplay(t);
        CHECK_METER(display.left.samplePeak == peakL && display.right.samplePeak == peakR);
        CHECK_METER(closeDb(display.left.samplePeakDb,DAW::MixerPeakReadout::decibels(peakL)));
        CHECK_METER(closeDb(display.right.samplePeakDb,DAW::MixerPeakReadout::decibels(peakR)));
    };
    track.readFxOutputDb();
    b.clear();
    b.setNotClear();
    left[0] = 1.f;
    right[n-1] = -.5f;
    master.processBlock(left,right,n);
    CHECK_METER(left[0] == 1.f && right[n-1] == -.5f);
    b.clear();
    master.processBlock(left,right,n);
    CHECK_METER(track.readFxOutputDb() == 0.f);
    compare(1.f,.5f);
    master.processBlock(left,right,n);
    compare(0.f,0.f);
    CHECK_METER(track.readFxOutputDb() == DAW::MixerPeakReadout::floorDb);

    master.getCeiling().setMode(DAW::MasterCeilingCore::Mode::SoftClip);
    for (int k=0;k<4;++k)
    {
        b.setNotClear();
        std::fill_n(left,n,1.f);
        std::fill_n(right,n,-.75f);
        master.processBlock(left,right,n);
        compare(b.getMagnitude(0,0,n),b.getMagnitude(1,0,n));
        CHECK_METER(track.readFxOutputDb() == 0.f);
    }
    CHECK_METER(track.getPeakLevelLeft() > .5f && track.getPeakLevelLeft() < .95f);
    if (rate == 48000 && n == 256)
        std::printf("FX 0.000 dBFS, master SoftClip %.3f dBFS\n",
                    DAW::MixerPeakReadout::decibels(track.getPeakLevelLeft()));
    master.getDither().setMode(DAW::MasterDitherCore::Mode::TPDF);

    APEX::Limiter::Processor limiter;
    limiter.prepareToPlay(rate,n);
    juce::MidiBuffer midi;
    int blocks = 0;
    for (int pass=0;pass<12;++pass)
    {
        if (pass == 4) track.setVolume(.5f);
        if (pass == 8) track.setMuted(true);
        float fxLeft=0.f, fxRight=0.f, finalLeft=0.f, finalRight=0.f;
        track.readFxOutputDb();
        for (int j=0;j<5;++j)
        {
            b.clear();
            b.setNotClear();
            if (j==0) left[0] = 1.01f;
            if (j==1) right[n/2] = -.42f;
            limiter.processBlock(b,midi);
            const float l=b.getMagnitude(0,0,n), r=b.getMagnitude(1,0,n);
            CHECK_METER(l == limiter.meterOutput(0) && r == limiter.meterOutput(1));
            fxLeft=std::max(fxLeft,l);
            fxRight=std::max(fxRight,r);
            master.processBlock(left,right,n);
            finalLeft=std::max(finalLeft,b.getMagnitude(0,0,n));
            finalRight=std::max(finalRight,b.getMagnitude(1,0,n));
            ++blocks;
        }
        float l, r, dt;
        CHECK_METER(limiter.consumeDisplayPeaks(l,r,dt) && l == fxLeft && r == fxRight);
        CHECK_METER(closeDb(track.readFxOutputDb(),DAW::MixerPeakReadout::decibels(std::max(l,r))));
        compare(finalLeft,finalRight);
    }
    master.processBlock(left,right,n,0,false);
    float l, r, dt;
    CHECK_METER(!track.consumePeakLevels(l,r,dt));
    return blocks;
}
} // namespace

int main()
{
    juce::ScopedJuceInitialiser_GUI init;
    checkWindow();
    int blocks = 0;
    for (int rate : {44100,48000,96000})
        for (int n : {32,64,127,256,512,2048})
            blocks += checkMasterAndLimiter(rate,n);
    std::printf("PASS %d limiter and final-render blocks plus unity, silence and preview\n", blocks);
}

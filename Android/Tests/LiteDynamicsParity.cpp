// Compile this file twice with the same compiler and flags (-std=c++17
// -O3 -DAPEX_LITE=1), changing only -I"<checkout>/My DAW/DAW_Core/Source".
// Give each executable an output path, then compare the two files with cmp.
// This offline test writes all samples and meter readings, including signed
// zero. It uses deterministic calibration signals only, no session data.
#include <CompressorCore/ApexPrecisionCompressorCore.h>
#include <CompressorCore/ApexOptoLevelerCore.h>
#include <GateCore/ApexPrecisionGateEngine.h>
#include <LimiterCore/ApexLimiterCore.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>

#if !defined(APEX_LITE) || !APEX_LITE
#error "Compile with APEX_LITE=1"
#endif

namespace {
struct Output
{
    std::FILE* file;
    unsigned samples=0, readings=0;

    template<std::size_t N>
    bool write(const float* left,const float* right,int count,
               const std::array<double,N>& values)
    {
        for(const double value : values)
            if(!std::isfinite(value))return false;
        for(const auto* data : {left,right})
        {
            for(int i=0;i<count;++i)
                if(!std::isfinite(data[i]))return false;
            if(std::fwrite(data,sizeof(float),count,file)!=std::size_t(count))return false;
            samples+=unsigned(count);
        }
        readings+=unsigned(N);
        return std::fwrite(values.data(),sizeof(double),N,file)==N;
    }
};

bool render(int rate,Output& output)
{
    APEX::Limiter::Core limiter;
    APEX::PrecisionC3::Core compressor;
    APEX::Compressor::ApexOptoLevelerCore opto;
    opto.prepare(rate);
    APEX::Gate::Engine gate;
    limiter.prepare(rate);
    compressor.prepare(rate);
    gate.prepare(rate);
    constexpr int sizes[]={512,448,128,64,256,512,1,7,8,9,31,37,63,127,255,511};
    std::uint32_t seed=739;
    auto noise=[&]{
        seed=1664525u*seed+1013904223u;
        return float(seed>>8)*0x1p-23f-1.f;
    };
    float left[512],right[512];
    for(int block=0;block<1024;++block)
    {
        const int n=sizes[block%std::size(sizes)];
        const int step=block%128;
        if(step==0)
        {
            limiter.reset();
            compressor.reset();
            gate.reset();
            opto.reset();
        }
        // Start linked. Change one link, then restore both with unequal
        // envelopes. Switch latency, TP resolution and bypass mid-stream.
        APEX::Limiter::Settings lim;
        lim.gainDb=12;
        lim.ceilingDb=step<48 ? -1 : -double(block%31);
        lim.detectorQuality=step<48 ? 2 : (step/7)%4;
        lim.lookaheadMs=step<64 ? 5 : step<80 ? 20 : 0.1;
        lim.channelLink=step>=48 && step<52 ? 0.3 : 1.0;
        lim.releaseLink=step>=54 && step<59 ? 0.5 : 1.0;
        lim.dcFilter=step>=70;
        lim.autoRelease=step>=80;
        lim.ditherMode=step>=90 && step<99 ? 2 : 0;
        lim.bypass=step>=100 && step<112;
        lim.unityGain=step>=112 && step<120;
        lim.audition=step>=120;
        limiter.setSettings(lim);
        for(int i=0;i<n;++i)
        {
            left[i]=noise();
            right[i]=step<8 ? left[i] : noise()*(step<32 ? 0.1f : 1.f);
        }
        if(step==42)left[0]=std::numeric_limits<float>::quiet_NaN();
        // Very quiet windows still encounter transient impulses. Move the
        // ceiling to its lowest setting while those samples are in flight.
        if((block/128)%2==0)
        {
            const double low=step<37 ? 0.0001 : step<47 ? 0.03125 :
                             step<63 ? 0.010 : step<79 ? 0.001 : 1.0;
            for(int i=0;i<n;++i){left[i]*=low;right[i]*=low;}
            if(step%19==18)left[n-1]=1.f;
            lim.ceilingDb=step%32<20?0:-30;
            if(step<48)lim.gainDb=0;
            limiter.setSettings(lim);
        }
        limiter.process(left,step==117?nullptr:right,n);
        if(!output.write(left,right,n,std::array<double,6>{
            limiter.inputPeak(),limiter.outputPeak(0),limiter.outputPeak(1),
            limiter.reductionDb(),limiter.blockReductionMaxDb(),double(limiter.latencySamples())}))
            return false;

        APEX::PrecisionC3::Parameters comp;
        comp.style=(block/17)%14;
        comp.vocalCurveProfile=(block/19)%3;
        comp.stereoLinkPercent=step<96 ? 100.0 : 73.0;
        comp.autoThreshold=step>=36;
        comp.autoRelease=step>=40;
        comp.holdMs=step<64 ? 0.0 : 12.0;
        comp.lookaheadMs=step>=80 ? 5.0 : 0.0;
        comp.oversampling2x=step>=92;
        comp.character=step>=96 ? 1 : 0;
        comp.drive=30.0;
        // Switch into and out of the clean bus specialization with live
        // gain ramps, filter histories and dry/wet alignment state.
        if(step<40 || (step>=70 && step<80) || step>=123)
        {
            comp.style=0;
            comp.oversampling2x=false;
            comp.character=0;
            comp.stereoLinkPercent=100.0;
            comp.autoThreshold=comp.autoRelease=comp.autoGain=false;
            comp.thresholdDb=-22.0;
            comp.inputDb=step<20?-4.5:2.5;
            comp.lookaheadMs=0.0;
            comp.bypass=step%10>7;
            comp.characterPre=step%2==0;
            comp.holdMs=step<20?0.:10.;
        }
        else
        {
            comp.autoGain=step<60;
            comp.sidechainBells[1].gainDb=1.0;
            comp.sidechainHighpassHz=63.;
            comp.sidechainLowpassHz=13500.;
        }
        compressor.setParameters(comp);
        // Exercise the sufficient exact-subtraction interval on both
        // sides of its boundary and values which cross 0 dB.
        if(step<32)
            for(int i=0;i<n;++i)
            {
                const float hi=std::abs(noise());
                left[i]=hi;
                right[i]=hi*hi*(1.01f+noise()*0.03f);
                if(i%17==0)right[i]=1.1f;
            }
        compressor.process(left,step==101?nullptr:right,n,step==39?right:nullptr);
        if(!output.write(left,right,n,std::array<double,5>{
            compressor.getInputPeakDb(),compressor.getOutputPeakDb(),
            compressor.getGainReductionDb(),compressor.getSignedGainActionDb(),
            double(compressor.latencySamples())}))return false;

        // Alternate settled and moving controls, both latency modes and
        // the mono, stereo, aliased and partially overlapping channel views.
        APEX::Compressor::OptoParameters op;
        op.peakReduction=step<72?41.6:double(block%101);
        op.gainDb=step<72?16.1:double(block%30);
        op.emphasis=step<72?1.:0.1*(block%11);
        op.colorDrive=step<72?1.:0.1*(block%41);
        op.mix=step<72?1.:0.1*(block%11);
        op.limit=block>=512;
        op.colorEnabled=step<90;
        op.voicing=block/150%3;
        op.bypass=step>=110;
        if(step==5||step==70)opto.setZeroLatencyMode(step==70);
        opto.setParameters(op);
        const auto m=step%17;
        for(int i=0;i<n;++i)
        {
            if(step<44){left[i]*=.1f;right[i]*=.1f;}
            else if(step>60){left[i]*=5.f;right[i]*=5.f;}
            if(step%23==5)right[i]=left[i];
        }
        auto* optoRight=m==5 ? nullptr : m==6 ? left : m==7 ? left+1 : right;
        opto.process(left,optoRight,m==7 ? std::max(0,n-1) : n);
        if(!output.write(left,right,n,std::array<double,3>{
            opto.getGainReductionDb(),opto.getCompressionMemory(),
            double(opto.latencySamples())}))return false;

        APEX::Gate::Settings settings;
        settings.threshold=step<75 ? -40.f : -60.f;
        settings.ratio=step<65 ? 10.f : step<110 ? 1.01f : 30.f;
        settings.hysteresis=step<34 ? 3.f : 9.f;
        settings.range=step<60 ? 80.f : 45.f;
        settings.hold=step<100 ? 5.f : 0.f;
        gate.setSettings(settings);
        // Long quiet spans close the gate, followed by ramps across
        // hysteresis and the full-expansion boundary.
        const float level=step<18 ? 0.35f : step<58 ? 0.f : step<100 ? 0.00001f
            : 0.0001f*std::pow(1.35f,float(step-100));
        for(int i=0;i<n;++i)
        {
            left[i]=noise()*level;
            right[i]=noise()*level;
        }
        gate.process(left,right,n);
        if(!output.write(left,right,n,std::array<double,3>{
            gate.detectorLevel(),gate.appliedGain(),double(gate.isOpen())}))return false;
    }
    return true;
}
}

int main(int argc,char** argv)
{
    if(argc!=2)return 2;
    Output output{std::fopen(argv[1],"wb")};
    if(!output.file)return 3;
    for(int rate : {8000,32000,44100,48000,88200,96000,192000})
        if(!render(rate,output))
        {
            std::fclose(output.file);
            return 4;
        }
    if(std::fclose(output.file)!=0)return 5;
    std::printf("Lite dynamics samples=%u meter_and_latency_readings=%u\n",
                output.samples,output.readings);
}

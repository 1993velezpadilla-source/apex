#pragma once
#include "KeyEstimate.h"
#include "BeatEstimate.h"
#include <JuceHeader.h>
#include "../ThirdParty/signalsmith-linear/fft.h"

namespace APEX::AutoKey {
struct FileEstimate { int key=-1; double bpm=0; };
inline FileEstimate analyzeInstrumental(const juce::AudioBuffer<float>& pcm, double rate) {
    if (rate < 1000 || pcm.getNumChannels()==0) return {};
    constexpr int size=4096, hop=2048;
    signalsmith::linear::RealFFT<float> fft(size);
    std::array<float,size> window{}, time{};
    std::array<std::complex<float>,size/2> bins{};
    std::array<float,size/2> spectrum{};
    for (int i=0;i<size;++i)
        window[i]=.5f-.5f*std::cos(juce::MathConstants<float>::twoPi*i/(size-1));
    KeyEstimate key;
    // Sample three passages so quiet intros and breakdowns do not dominate.
    const int length=pcm.getNumSamples(), span=std::min(length/3, int(rate*24));
    const float* left=pcm.getReadPointer(0);
    const float* right=pcm.getReadPointer(pcm.getNumChannels()-1);
    std::array<double,3> votes{};
    for (int k=0; k<3; ++k) {
        const int start=(length-span)/2*k;
        BeatEstimate beat;
        beat.push(left+start,right+start,span,rate);
        votes[k]=beat.result();
        for (int p=start;p+size<=start+span;p+=hop) {
            for (int i=0;i<size;++i) time[i]=window[i]*left[p+i];
            fft.fft(time.data(),bins.data());
            for (int i=0;i<size/2;++i) spectrum[i]=std::abs(bins[i]);
            if (left!=right) {
                for (int i=0;i<size;++i) time[i]=window[i]*right[p+i];
                fft.fft(time.data(),bins.data());
            }
            for (int i=0;i<size/2;++i)
                spectrum[i]=juce::Decibels::gainToDecibels((spectrum[i]+std::abs(bins[i]))/(2*size),-100.f);
            key.addSpectrum(spectrum.data(),size/2,float(rate/size));
        }
    }
    double bpm=0; int best=0;
    for (double v:votes) if (v>0) {
        int support=0;
        for (double other:votes) if (std::abs(other-v)<=2) ++support;
        if (support>best) {best=support;bpm=v;}
    }
    if (bpm==0 && length < rate*18) {
        BeatEstimate beat;beat.push(left,right,length,rate);bpm=beat.result();
    }
    return {key.result(),bpm};
}
}

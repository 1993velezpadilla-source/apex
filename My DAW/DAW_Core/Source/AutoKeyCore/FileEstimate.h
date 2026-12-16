#pragma once
#include "KeyEstimate.h"
#include "BeatEstimate.h"
#include <JuceHeader.h>
#include "../AnalysisCore/ApexSpectrumAnalyzerCore.h"

namespace APEX::AutoKey {
struct FileEstimate { int key=-1; double bpm=0; };
inline FileEstimate analyzeInstrumental(const juce::AudioBuffer<float>& pcm, double rate) {
    if (rate < 1000 || pcm.getNumChannels()==0) return {};
    using Spectrum = APEX::Analysis::SpectrumAnalyzerCore;
    constexpr int size = Spectrum::kFftSize, hop = size / 4;
    auto analyzer = std::make_unique<Spectrum>();
    const int length = pcm.getNumSamples(), span = std::min(length/3, int(rate*24));
    const float* left=pcm.getReadPointer(0);
    const float* right=pcm.getReadPointer(pcm.getNumChannels()-1);
    std::array<double,3> votes{};
    for (int k=0; k<3; ++k) {
        const int start=(length-span)/2*k;
        BeatEstimate beat;
        beat.push(left+start,right+start,span,rate);
        votes[k]=beat.result();
    }
    // Listen in time order just like the editor. Vote on stable listening windows
    // so an intro, breakdown or key change does not cancel the rest of the song.
    KeyEstimate overall, passage;
    std::array<int,24> support{};
    int previous = -1, stability = 0;
    const int maxFrames = 24 * 120;
    // Cover long songs in contiguous excerpts, keeping the analyzer cadence intact.
    const int section = std::min(length / 6, std::max(size, (maxFrames / 6) * hop));
    auto listen = [&](int start, int end) {
        passage = {}; previous = -1; stability = 0;
        for (int pos=start;pos+size<=end;pos+=hop) {
            const auto* db=analyzer->analyzeFileWindow(left+pos,right+pos,pos==start);
            const float binHz=static_cast<float>(rate/size);
            KeyEstimate frame;
            frame.addSpectrum(db,Spectrum::kSpectrumBins,binHz);
            overall.frames+=frame.frames; passage.frames+=frame.frames;
            for (size_t i=0;i<frame.energy.size();++i) {
                overall.energy[i]+=frame.energy[i];
                passage.energy[i]+=frame.energy[i];
            }
            int k=passage.result();
            if (k!=previous) { previous=k; stability=0; }
            if (k>=0 && ++stability==24) {
                ++support[size_t(k)]; passage={}; previous=-1; stability=0;
            }
        }
    };
    if (length<=maxFrames*hop) listen(0,length);
    else for (int i=0;i<6;++i) {
        const int start=int(int64_t(length-section)*i/5);
        listen(start,start+section);
    }
    int key=overall.result();
    const int winner=int(std::max_element(support.begin(),support.end())-support.begin());
    const int wins=support[size_t(winner)];
    if (key<0 && wins>0 && std::count(support.begin(),support.end(),wins)==1) key=winner;
    double bpm=0; int best=0;
    for (double v:votes) if (v>0) {
        int support=0;
        for (double other:votes) if (std::abs(other-v)<=2) ++support;
        if (support>best) {best=support;bpm=v;}
    }
    if (bpm==0 && length < rate*18) {
        BeatEstimate beat;beat.push(left,right,length,rate);bpm=beat.result();
    }
    return {key,bpm};
}
}

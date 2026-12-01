#include "ApexLiveTuneV3ResearchProcessor.h"
#include <iostream>
#include <memory>
int main(){
    juce::ScopedJuceInitialiser_GUI initialise;
    auto p=std::make_unique<apex::v3::native::Processor>();
    juce::PluginDescription d;p->fillInPluginDescription(d);
    if(d.uniqueId!=0x41544c33||d.fileOrIdentifier!="APEX::LiveTuneV3"||p->getParameters().size()!=7)return 1;
    auto* retune=p->getParameters()[0];
    retune->setValueNotifyingHost(.4f);
    juce::MemoryBlock state;p->getStateInformation(state);
    retune->setValueNotifyingHost(.1f);p->setStateInformation(state.getData(),int(state.getSize()));
    if(std::abs(retune->getValue()-.4f)>1e-5f)return 2;
    std::unique_ptr<juce::AudioProcessorEditor> editor(p->createEditor());
    if(!editor)return 3;
    editor.reset();
    juce::MidiBuffer midi;
    for(double sr:{44100.,48000.,96000.}){
        p->prepareToPlay(sr,127);
        const int delay=int(std::round(sr*.025));
        if(p->getLatencySamples()!=delay)return 4;
        for(bool bypass:{false,true}){
            p->reset();
            int at=0;
            while(at<delay+512){
                juce::AudioBuffer<float> b(1,127);b.clear();
                if(at==0)b.setSample(0,0,.5f);
                if(bypass)p->processBlockBypassed(b,midi);else p->processBlock(b,midi);
                for(int i=0;i<b.getNumSamples();++i)
                    if(std::abs(b.getSample(0,i)-(at+i==delay?.5f:0.f))>1e-6f)return 5;
                at+=b.getNumSamples();
            }
        }
        p->reset();
        double energy=0;
        for(int at=0;at<int(sr*.4);at+=127){
            juce::AudioBuffer<float>b(1,127);
            for(int i=0;i<127;++i)b.setSample(0,i,float(.3*std::sin(6.283185307179586*222.55*(at+i)/sr)));
            p->processBlock(b,midi);
            for(int i=0;i<127;++i){
                const float v=b.getSample(0,i);
                if(!std::isfinite(v))return 6;
                energy+=double(v)*v;
            }
        }
        if(energy<=0)return 7;
        p->releaseResources();
    }
    std::cout<<"V3 isolated linked JUCE research smoke PASS\n";
    return 0;
}

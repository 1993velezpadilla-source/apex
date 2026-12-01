#include "ApexLiveTuneV3ResearchProcessor.h"
#include <iostream>
#include <memory>
#include <vector>
#include <chrono>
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
    if(!editor||dynamic_cast<apex::v3::native::ResearchEditor*>(editor.get())==nullptr)return 3;
    for(auto size:{juce::Point<int>{320,460},juce::Point<int>{420,520},juce::Point<int>{1000,760}}){
        editor->setSize(size.x,size.y);
        for(auto* child:editor->getChildren())
            if(child->isVisible()&&!editor->getLocalBounds().contains(child->getBounds()))return 12;
    }
    juce::Slider* retuneKnob=nullptr;
    juce::ComboBox* rangeBox=nullptr;
    for(auto* child:editor->getChildren()){
        if(child->getComponentID()=="retune")retuneKnob=dynamic_cast<juce::Slider*>(child);
        if(child->getComponentID()=="range")rangeBox=dynamic_cast<juce::ComboBox*>(child);
    }
    if(!retuneKnob||!rangeBox||rangeBox->getNumItems()!=4)return 13;
    retuneKnob->setValue(40.,juce::sendNotificationSync);
    if(std::abs(retune->getValue()-.1f)>1e-5f)return 14;
    rangeBox->setSelectedId(4,juce::sendNotificationSync);
    bool rangeMapped=false;
    for(auto* parameter:p->getParameters())
        if(auto* id=dynamic_cast<juce::AudioProcessorParameterWithID*>(parameter))
            if(id->paramID=="range")rangeMapped=std::abs(id->getValue()-1.f)<1e-5f;
    if(!rangeMapped)return 15;
    rangeBox->setSelectedId(1,juce::sendNotificationSync);
    editor->setSize(420,520);
    {
        const auto image=editor->createComponentSnapshot(editor->getLocalBounds(),true,1.f);
        auto out=juce::File::getCurrentWorkingDirectory().getChildFile("APEX_Live_Tune_V3_Actual_JUCE.png").createOutputStream();
        juce::PNGImageFormat png;
        if(!out||!png.writeImageToStream(image,*out))return 16;
    }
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
    // Compare active native output to the exact underlying prototype,
    // using identical default controls and distinct callback partitions.
    for(double sr:{44100.,48000.,96000.}){
        using namespace apex::v3;
        auto a=std::make_unique<native::Processor>(),b=std::make_unique<native::Processor>();
        auto reference=std::make_unique<VocalCorrectionPrototype>();
        a->prepareToPlay(sr,511);b->prepareToPlay(sr,511);
        if(!reference->prepare(sr,TransportProfile::Standard25ms,AcquisitionProfile::ExperimentalRecent10ms))return 8;
        const int n=int(sr*.65),off=int(sr*.23),on=int(sr*.41);
        std::vector<float>x(n),ref(n),y(n),z(n);
        for(int i=0;i<n;++i){
            const double phase=6.283185307179586*222.55*i/sr;
            x[i]=float(.3*std::sin(phase)+.08*std::sin(2*phase+.3));
        }
        reference->process(x.data(),ref.data(),n);
        auto run=[&](native::Processor& processor,std::vector<float>& output,int maxBlock){
            for(int i=0;i<n;){
                const bool bypass=i>=off&&i<on;
                const int end=i<off?off:i<on?on:n;
                const int count=std::min(maxBlock,end-i);
                juce::AudioBuffer<float> block(1,count);
                block.copyFrom(0,0,x.data()+i,count);
                if(bypass)processor.processBlockBypassed(block,midi);else processor.processBlock(block,midi);
                std::copy_n(block.getReadPointer(0),count,output.data()+i);
                i+=count;
            }
        };
        run(*a,y,511);run(*b,z,31);
        const int delay=a->getLatencySamples(),fade=int(std::round(sr*.005))+2;
        double maxStep=0;
        for(int i=0;i<n;++i){
            if(!std::isfinite(y[i])||y[i]!=z[i])return 9;
            if(i<off||i>=on+fade)if(y[i]!=ref[i])return 10;
            if(i>=off+fade&&i<on)if(y[i]!=x[i-delay])return 11;
            if(i>0)maxStep=std::max(maxStep,std::abs(double(y[i])-y[i-1]));
        }
        std::cout<<"Native chunk and bypass parity sr="<<sr<<" max_step="<<maxStep<<"\\n";
    }
    std::cout<<"V3 isolated linked JUCE research smoke PASS\n";
    return 0;
}

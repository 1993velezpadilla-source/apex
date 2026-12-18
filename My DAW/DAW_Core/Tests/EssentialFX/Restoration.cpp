#include "../../Source/RestorationCore/RestorationProcessor.h"
#include <iostream>
#include <random>
#include <stdexcept>

namespace {
void check(bool condition,const char* message) { if(!condition)throw std::runtime_error(message); }
}
void testRestoration(const juce::File& folder) {
    using namespace APEX::Restoration;
    for(auto& d:designs) for(int rate:{44100,48000,96000}) {
        Processor p(d);p.setRateAndBufferSizeDetails(rate,257);p.prepareToPlay(rate,257);
        Editor editor(p); juce::MidiBuffer midi;
        const int latency=p.getLatencySamples(),n=rate;
        std::vector<float> original(n),input(n),output(n);
        std::mt19937 rng(31);std::uniform_real_distribution<float> random(-.06f,.06f);
        for(int i=0;i<n;++i) {
            const double t=double(i)/rate;
            const float carrier=float(std::sin(2*juce::MathConstants<double>::pi*275*t));
            if(d.mode==Mode::Peak) {
                original[i]=.70f*carrier;input[i]=std::clamp(original[i],-.42f,.42f);
            } else if(d.mode==Mode::Noise) {
                original[i]=t>.55 && t<.85?.29f*carrier:0;
                input[i]=original[i]+random(rng);
            } else {
                original[i]=t>.15 && t<.5?.5f*carrier:0;
                input[i]=original[i]+(t>=.5?.35f*float(std::exp(-25*(t-.5)))*carrier:0);
            }
        }
        const auto render=[&](bool bypass) {
            p.reset();int block=0;
            for(int off=0;off<n+latency;) {
                const int len=std::min(n+latency-off,block++%2==0?257:59);
                juce::AudioBuffer<float> b(2,len);
                for(int i=0;i<len;++i) {
                    const float x=off+i<n?input[off+i]:0;
                    b.setSample(0,i,x);b.setSample(1,i,-x);
                }
                if(bypass)p.processBlockBypassed(b,midi);else p.processBlock(b,midi);
                for(int i=0;i<len;++i) {
                    const float y=b.getSample(0,i);
                    check(std::isfinite(y) && std::abs(y+b.getSample(1,i))<.00001f,"stereo phase lost");
                    if(off+i>=latency)output[off+i-latency]=y;
                }
                if(block%4==0 && !bypass) editor.sampleMeters();
                off+=len;
            }
        };
        render(false);
        double before=0,after=0;
        const int start=d.mode==Mode::Room?n*55/100:n/4;
        for(int i=start;i<n;++i) {
            before+=std::pow(input[i]-original[i],2);after+=std::pow(output[i]-original[i],2);
        }
        const double improvement=10*std::log10(before/std::max(1.e-20,after));
        check(improvement>(d.mode==Mode::Peak?8:2),"restoration failed objective audio regression");
        if(rate==48000) for(auto size:{juce::Point<int>{640,380},{360,560},{300,280}}) {
            editor.setSize(size.x,size.y);
            for(int i=0;i<editor.getNumChildComponents();++i) {
                const auto bounds=editor.getChildComponent(i)->getBounds();
                check(bounds.getWidth()>=44 && bounds.getHeight()>=44 && editor.getLocalBounds().contains(bounds),"restoration control clipped");
                for(int j=0;j<i;++j)check(!bounds.intersects(editor.getChildComponent(j)->getBounds()),"restoration controls overlap");
            }
            juce::MemoryOutputStream png;
            check(juce::PNGImageFormat().writeImageToStream(editor.createComponentSnapshot(editor.getLocalBounds()),png),"restoration capture failed");
            check(folder.getChildFile(juce::String(d.name).removeCharacters(" ")+"-"+juce::String(size.x)+".png").replaceWithData(png.getData(),png.getDataSize()),"cannot save capture");
        }
        render(true);
        check(input==output,"host bypass lost alignment");
        p.state.getParameter("amount")->setValueNotifyingHost(0);
        p.prepareToPlay(rate,257);render(false);
        if (input!=output) {
            const auto i=std::mismatch(input.begin(),input.end(),output.begin()).first-input.begin();
            std::cerr<<d.name<<" at "<<rate<<" Hz: sample "<<i<<" delta "<<(output[i]-input[i])
                     <<" amount "<<p.state.getRawParameterValue("amount")->load()
                     <<" trim "<<p.state.getRawParameterValue("trim")->load()<<std::endl;
        }
        check(input==output,"zero amount changed input");
        juce::MemoryBlock state;p.getStateInformation(state);
        Processor recall(d);recall.setStateInformation(state.getData(),int(state.getSize()));
        check(recall.state.getRawParameterValue("amount")->load()==0,"amount not recalled");
        std::cout<<d.name<<" "<<rate<<" Hz, +"<<improvement<<" dB, latency "<<latency<<" samples\n";
    }
}

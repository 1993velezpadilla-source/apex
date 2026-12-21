#pragma once
#include <JuceHeader.h>
#include "GenesisDsp.h"
#include "../PluginHostCore/NativeFactoryPresets.h"

namespace APEX::Genesis {
inline constexpr const char* identifier="APEX::Genesis";
inline constexpr int uid=0x4158474e; // AXGN
inline juce::PluginDescription description()
{
    juce::PluginDescription d;
    d.name="APEX Genesis"; d.descriptiveName="APEX Genesis - Mix Bus";
    d.manufacturerName="APEX"; d.category="Mastering"; d.pluginFormatName="APEX Native";
    d.fileOrIdentifier=identifier; d.uniqueId=d.deprecatedUid=uid; d.version="1.0";
    d.numInputChannels=d.numOutputChannels=2;
    return d;
}
inline bool matches(const juce::PluginDescription& d)
{
    return d.pluginFormatName=="APEX Native" && d.fileOrIdentifier==identifier && d.uniqueId==uid;
}

class Processor final : public juce::AudioPluginInstance
{
    using AP=juce::AudioProcessorValueTreeState;
    using Param=juce::ParameterID;
    static AP::ParameterLayout layout()
    {
        AP::ParameterLayout p;
        auto add=[&](const char* key,const char* name,float lo,float hi,float value) {
            p.add(std::make_unique<juce::AudioParameterFloat>(Param{key,1},name,juce::NormalisableRange<float>(lo,hi,.01f),value));
        };
        add("input","Input (dB)",-18,18,0);
        add("low","Low (dB)",-6,6,0);
        add("mid","Mid (dB)",-6,6,0);
        add("high","High (dB)",-6,6,0);
        add("amount","Amount (%)",0,200,100);
        add("drive","Limiter drive (dB)",0,18,1.5f);
        add("output","Output trim (dB)",-18,6,0);
        p.add(std::make_unique<juce::AudioParameterChoice>(Param{"quality",1},"Oversampling",juce::StringArray{"1x","2x","4x","8x"},1));
        p.add(std::make_unique<juce::AudioParameterBool>(Param{"character",1},"Character",true));
        p.add(std::make_unique<juce::AudioParameterBool>(Param{"limiter",1},"Limiter",true));
        p.add(std::make_unique<juce::AudioParameterBool>(Param{"external",1},"External key",false));
        p.add(std::make_unique<juce::AudioParameterBool>(Param{"bypass",1},"Bypass",false));
        return p;
    }
public:
    Processor():AudioPluginInstance(BusesProperties()
        .withInput("Input",juce::AudioChannelSet::stereo(),true)
        .withInput("Sidechain",juce::AudioChannelSet::stereo(),false)
        .withOutput("Output",juce::AudioChannelSet::stereo(),true)),
        state(*this,nullptr,"APEXGenesis",layout()),presets(DAW::NativeFactoryPresets::find(description()))
    {
        const char* const keys[]={"input","low","mid","high","amount","drive","output","quality","character","limiter","external","bypass"};
        for(size_t i=0;i<raw.size();++i) raw[i]=state.getRawParameterValue(keys[i]);
    }
    AP state;
    std::atomic<float> inputPeak{0},outputPeak{0},inputRms{0},outputRms{0},limiterGr{0},gr[3]{};
    std::atomic<bool> sidechainActive{false};
    const juce::String getName() const override { return "APEX Genesis"; }
    void fillInPluginDescription(juce::PluginDescription& d) const override { d=description(); }
    bool isBusesLayoutSupported(const BusesLayout& b) const override
    {
        auto valid=[](const juce::AudioChannelSet& set) {
            return set==juce::AudioChannelSet::mono() || set==juce::AudioChannelSet::stereo();
        };
        if (b.inputBuses.isEmpty() || b.inputBuses.size()>2 || b.outputBuses.size()!=1) return false;
        const auto in=b.getMainInputChannelSet(),out=b.getMainOutputChannelSet();
        return valid(in) && valid(out) && in.size()<=out.size() &&
            (b.inputBuses.size()<2 || b.inputBuses[1].isDisabled() || valid(b.inputBuses[1]));
    }
    void prepareToPlay(double rate,int) override
    {
        engine.prepare(rate);
        setLatencySamples(engine.latency());
        prepared=true; reset();
    }
    void reset() override
    {
        engine.reset(); engine.set(settings(),true);
        inputPeak=0;outputPeak=0;inputRms=0;outputRms=0;limiterGr=0;sidechainActive=false;
        for(auto& g:gr) g.store(0);
    }
    void releaseResources() override {prepared=false;sidechainActive=false;}
    void processBlock(juce::AudioBuffer<float>& b,juce::MidiBuffer&) override { process(b,false); }
    void processBlockBypassed(juce::AudioBuffer<float>& b,juce::MidiBuffer&) override { process(b,true); }
    double getTailLengthSeconds() const override {return .05;}
    bool acceptsMidi() const override {return false;}
    bool producesMidi() const override {return false;}
    bool hasEditor() const override {return true;}
    juce::AudioProcessorEditor* createEditor() override;
    juce::AudioProcessorParameter* getBypassParameter() const override {return state.getParameter("bypass");}
    int getNumPrograms() override {return presets.count;}
    int getCurrentProgram() override {return std::max(0,matchingPreset());}
    int matchingPreset()
    {
        for(int i=0;i<presets.count;++i)
            if(DAW::NativeFactoryPresets::recall(*this,presets,i,true)) return i;
        return -1;
    }
    void setCurrentProgram(int i) override {DAW::NativeFactoryPresets::recall(*this,presets,i);}
    const juce::String getProgramName(int i) override
    {
        return i>=0 && i<presets.count ? presets.rows[i].name : "Custom";
    }
    void changeProgramName(int,const juce::String&) override {}
    void getStateInformation(juce::MemoryBlock& dest) override
    {
        if(auto xml=state.copyState().createXml()) copyXmlToBinary(*xml,dest);
    }
    void setStateInformation(const void* data,int n) override
    {
        if(auto xml=getXmlFromBinary(data,n);xml && xml->hasTagName(state.state.getType()))
            state.replaceState(juce::ValueTree::fromXml(*xml));
    }
private:
    const DAW::NativeFactoryPresets::Bank presets;
    std::array<std::atomic<float>*,12> raw{};
    Settings settings() const
    {
        auto read=[this](size_t i){return raw[i]->load(std::memory_order_relaxed);};
        return {read(0),read(1),read(2),read(3),read(4),read(5),read(6),int(read(7)+.5f),
                read(8)>.5f,read(9)>.5f,read(10)>.5f,read(11)>.5f};
    }
    static void publish(std::atomic<float>& m,float value)
    {
        if(m.load(std::memory_order_relaxed)<value) m.store(value,std::memory_order_relaxed);
    }
    void process(juce::AudioBuffer<float>& b,bool forceDry)
    {
        if(!prepared || b.getNumChannels()<1 || b.getNumSamples()<1) return;
        juce::ScopedNoDenormals guard;
        const int in=getMainBusNumInputChannels(),out=getMainBusNumOutputChannels();
        const int count=b.getNumChannels();
        if(in<1 || count<std::max(in,out)) return;
        const auto params=settings();
        engine.set(params);
        const int key=getBusCount(true)>1?getChannelCountOfBus(true,1):0;
        const bool valid=key>0 && count>=in+key;
        sidechainActive.store(params.external && valid,std::memory_order_relaxed);
        float inMax=0,outMax=0,limMax=0,bandMax[3]{};
        auto* samples=b.getArrayOfWritePointers();
        for(int i=0;i<b.getNumSamples();++i)
        {
            float l=samples[0][i],r=in==2?samples[1][i]:l;
            const float peak=std::max(std::abs(l),std::abs(r));
            const float left=valid?samples[in][i]:0.f, right=valid && key==2?samples[in+1][i]:left;
            engine.process(l,r,left,right,valid,forceDry);
            samples[0][i]=l;
            if(out==2) samples[1][i]=r;
            inMax=std::max(inMax,peak*engine.inputGain());
            outMax=std::max(outMax,std::max(std::abs(l),std::abs(r)));
            if((i&15)==0 || i==b.getNumSamples()-1)
            {
                limMax=std::max(limMax,engine.limiterReduction());
                for(int j=0;j<3;++j) bandMax[j]=std::max(bandMax[j],engine.bandReduction(j));
            }
        }
        publish(inputPeak,inMax);publish(outputPeak,outMax);
        inputRms=engine.inputRms();outputRms=engine.outputRms();
        if(!(forceDry || params.bypass))
        {
            publish(limiterGr,limMax);
            for(int j=0;j<3;++j) publish(gr[j],bandMax[j]);
        }
    }
    bool prepared=false;
    Engine engine;
};
}
#include "GenesisEditor.h"

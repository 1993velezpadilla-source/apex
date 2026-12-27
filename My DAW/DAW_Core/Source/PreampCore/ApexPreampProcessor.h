#pragma once
#include <JuceHeader.h>
#include "ApexPreampEngine.h"

namespace APEX::Preamp {
class Editor;
class Processor final : public juce::AudioPluginInstance {
    using AP=juce::AudioProcessorValueTreeState;
    static AP::ParameterLayout layout(){
        AP::ParameterLayout result;
        auto add=[&](const char* id,const char* label,float lo,float hi,float def){result.add(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{id,1},label,lo,hi,def));};
        add("input","Input",-24,24,0);add("drive","Drive",0,24,6);add("tone","Tone",-6,6,0);
        add("hp","Low Cut",0,300,0);add("output","Output",-24,12,0);add("mix","Colour Mix",0,100,100);
        result.add(std::make_unique<juce::AudioParameterChoice>(juce::ParameterID{"character",1},"Character",juce::StringArray{"Clean","Warm","Edge"},1));
        result.add(std::make_unique<juce::AudioParameterBool>(juce::ParameterID{"link",1},"Drive Link",true));
        result.add(std::make_unique<juce::AudioParameterBool>(juce::ParameterID{"phase",1},"Polarity",false));
        result.add(std::make_unique<juce::AudioParameterBool>(juce::ParameterID{"bypass",1},"Bypass",false));
        return result;
    }
public:
    static constexpr int kUniqueId=0x41585050;
    static constexpr const char* kFileOrIdentifier="APEX::Preamp";
    static constexpr const char* kPluginName="APEX Preamp";
    inline static constexpr const char* ids[10]={"input","drive","tone","hp","output","mix","character","link","phase","bypass"};
    inline static constexpr const char* presetNames[]={"APEX Default","Clean Input","Vocal Warmth","Airy Vocal","Drum Edge","Gentle Colour",
        "Intimate Lead","Forward Rap","Silk Doubles","Bass Weight","Acoustic Detail","Parallel Grit"};
    inline static constexpr float presets[][10]={
        {0,6,0,0,0,100,1,1,0,0},{0,0,0,0,0,100,0,1,0,0},
        {3,9,-1,70,-1,100,1,1,0,0},{0,6,2.5f,90,0,65,1,1,0,0},
        {0,12,-.5f,30,-2,75,2,1,0,0},{0,3,0,20,0,40,1,1,0,0},
        {1,5,-1,75,-1,85,1,1,0,0}, {0,8,1,95,-1,70,2,1,0,0},
        {0,7,-2,135,0,55,1,1,0,0}, {0,10,-1,25,-1,80,1,1,0,0},
        {0,2,1.5f,65,0,90,0,1,0,0}, {0,17,1,120,-2,32,2,1,0,0}};
    static constexpr int programCount = (int)std::size(presets);
    static_assert(std::size(presetNames)==programCount);
    Processor():AudioPluginInstance(BusesProperties().withInput("Input",juce::AudioChannelSet::stereo(),true).withOutput("Output",juce::AudioChannelSet::stereo(),true)),params_(*this,nullptr,"ApexPreampState",layout()){
        for(size_t i=0;i<raw_.size();++i) raw_[i]=params_.getRawParameterValue(ids[i]);
    }
    const juce::String getName() const override {return kPluginName;}
    void fillInPluginDescription(juce::PluginDescription& d) const override {
        d.name=d.descriptiveName=kPluginName;d.pluginFormatName="APEX Native";d.manufacturerName="APEX";
        d.category="Distortion";d.version="1.0";d.fileOrIdentifier=kFileOrIdentifier;d.uniqueId=d.deprecatedUid=kUniqueId;
        d.numInputChannels=d.numOutputChannels=2;d.isInstrument=false;
    }
    AP& parameters() noexcept {return params_;}
    Settings settings() const noexcept {
        const auto v=[this](size_t i){return raw_[i]->load(std::memory_order_relaxed);};
        return {v(0),v(1),v(2),v(3),v(4),v(5),juce::roundToInt(v(6)),v(7)>=.5f,v(8)>=.5f,v(9)>=.5f};
    }
    void prepareToPlay(double rate,int) override {engine_.prepare(rate,settings());}
    void releaseResources() override {}
    void reset() override {engine_.reset();input_.store(0);output_.store(0);}
    bool isBusesLayoutSupported(const BusesLayout& l) const override {
        const auto c=l.getMainInputChannelSet();return c==l.getMainOutputChannelSet()&&(c==juce::AudioChannelSet::mono()||c==juce::AudioChannelSet::stereo());
    }
    void processBlock(juce::AudioBuffer<float>& b,juce::MidiBuffer&) override {
        juce::ScopedNoDenormals guard;
        if(b.getNumChannels()<1||b.getNumSamples()==0)return;
        engine_.setSettings(settings());engine_.process(b.getWritePointer(0),b.getNumChannels()>1?b.getWritePointer(1):nullptr,b.getNumSamples());
        input_.store(engine_.inputPeak(),std::memory_order_relaxed);output_.store(engine_.outputPeak(),std::memory_order_relaxed);sequence_.fetch_add(1,std::memory_order_release);
    }
    struct Meter {float input,output;uint32_t sequence;};
    Meter meter() const noexcept {auto n=sequence_.load(std::memory_order_acquire);return {input_.load(std::memory_order_relaxed),output_.load(std::memory_order_relaxed),n};}
    bool acceptsMidi() const override {return false;}bool producesMidi() const override {return false;}bool isMidiEffect() const override {return false;}
    double getTailLengthSeconds() const override {return 2;}
    bool hasEditor() const override {return true;}juce::AudioProcessorEditor* createEditor() override;
    juce::AudioProcessorParameter* getBypassParameter() const override {return params_.getParameter("bypass");}
    int getNumPrograms() override {return programCount;}int getCurrentProgram() override {return program_.load(std::memory_order_relaxed);}
    void setCurrentProgram(int i) override {if(i<0||i>=programCount)return;for(int k=0;k<10;++k)if(auto* p=params_.getParameter(ids[k]))p->setValueNotifyingHost(p->convertTo0to1(presets[i][k]));program_.store(i,std::memory_order_relaxed);}
    const juce::String getProgramName(int i) override {return i>=0&&i<programCount?juce::String(presetNames[i]):juce::String();}
    void changeProgramName(int,const juce::String&) override {}
    bool modified() const {const int p=program_.load(std::memory_order_relaxed);for(int i=0;i<10;++i)if(std::abs(params_.getRawParameterValue(ids[i])->load()-presets[p][i])>.0001f)return true;return false;}
    void getStateInformation(juce::MemoryBlock& data) override {auto state=params_.copyState();state.setProperty("program",program_.load(std::memory_order_relaxed),nullptr);if(auto xml=state.createXml())copyXmlToBinary(*xml,data);}
    void setStateInformation(const void* data,int size) override {if(auto xml=getXmlFromBinary(data,size))if(xml->hasTagName(params_.state.getType())){auto state=juce::ValueTree::fromXml(*xml);program_.store(juce::jlimit(0,programCount-1,(int)state.getProperty("program",0)),std::memory_order_relaxed);params_.replaceState(state);}}
private:
    Engine engine_;AP params_;std::atomic<int> program_{0};
    std::array<std::atomic<float>*,std::size(ids)> raw_{};
    std::atomic<float> input_{0},output_{0};std::atomic<uint32_t> sequence_{0};
};
} // namespace APEX::Preamp
#include "../PreampUI/ApexPreampEditor.h"

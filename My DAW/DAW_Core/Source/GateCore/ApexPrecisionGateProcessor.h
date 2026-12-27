#pragma once
#include <JuceHeader.h>
#include "ApexPrecisionGateEngine.h"
namespace APEX::Gate {
class Editor;
class Processor final : public juce::AudioPluginInstance {
 using AP=juce::AudioProcessorValueTreeState;
 static AP::ParameterLayout layout(){
 AP::ParameterLayout p;
 auto add=[&](const char* id,const char* name,float lo,float hi,float def){p.add(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{id,1},name,lo,hi,def));};
 add("threshold","Threshold dB",-80,0,-40);add("range","Range dB",0,100,80);add("ratio","Ratio",1,100,10);add("attack","Attack ms",0.01f,100,1);add("hold","Hold ms",0,500,50);add("release","Release ms",1,2000,100);add("hysteresis","Hysteresis dB",0,20,3);add("hp","Highpass Hz",20,20000,20);add("lp","Lowpass Hz",20,20000,20000);return p;
 }
 APEX::Gate::Settings settings() const noexcept {
     const auto v=[this](int i){return raw_[i]->load(std::memory_order_relaxed);};
     return {v(0),v(1),v(2),v(3),v(4),v(5),v(6),v(7),v(8)};
 }
 inline static constexpr float presetValues_[][9]={{-40,80,10,1,50,100,3,20,20000},{-18,50,10,1,2,100,0,20,20000},{-22.95f,52,100,1.2f,2,300,0,20,20000},{-18,30,5,1,20,200,0,20,20000},
     {-48,12,2,3,100,240,5,110,9000}, {-38,24,4,1,75,155,4,120,8500},
     {-34,40,8,.5f,48,110,5,140,10000}, {-46,16,3,4,145,260,6,90,6500},
     {-28,60,15,.2f,36,105,3,35,180}, {-30,45,12,.15f,24,130,4,170,7200}};
 static constexpr int programCount = (int)std::size(presetValues_);
 inline static constexpr const char* parameterIds_[9]={"threshold","range","ratio","attack","hold","release","hysteresis","hp","lp"};
 APEX::Gate::Engine engine; AP params; std::atomic<int> program{0};
 // APVTS owns these atomics for the processor lifetime, including replaceState.
 // Resolve IDs once during construction, outside the audio callback.
 std::atomic<float>* raw_[std::size(parameterIds_)]{};
 std::atomic<float> detectorLevel_ {0}, appliedGain_ {1};
 std::atomic<bool> open_ {false};
 std::atomic<uint32_t> meterSequence_ {0};
public:
 Processor():AudioPluginInstance(BusesProperties().withInput("Input",juce::AudioChannelSet::stereo(),true).withOutput("Output",juce::AudioChannelSet::stereo(),true)),params(*this,nullptr,"State",layout()){
     for (size_t i=0;i<std::size(parameterIds_);++i)
         raw_[i]=params.getRawParameterValue(parameterIds_[i]);
 }
 static constexpr int kUniqueId=0x41504754;
 static constexpr const char* kFileOrIdentifier="APEX::PrecisionG";
 static constexpr const char* kPluginName="APEX Precision G";
 void fillInPluginDescription(juce::PluginDescription& d) const override {d.name=kPluginName;d.descriptiveName=kPluginName;d.pluginFormatName="APEX Native";d.category="Dynamics";d.manufacturerName="APEX";d.version="1.0";d.fileOrIdentifier=kFileOrIdentifier;d.uniqueId=kUniqueId;d.deprecatedUid=kUniqueId;d.numInputChannels=2;d.numOutputChannels=2;d.isInstrument=false;}
 const juce::String getName() const override{return "APEX Precision G";}
 void prepareToPlay(double sr,int) override{engine.setSettings(settings());engine.prepare(sr);}
 void releaseResources() override{} void reset() override{engine.reset();detectorLevel_.store(0);appliedGain_.store(1);open_.store(false);}
 bool isBusesLayoutSupported(const BusesLayout& l) const override{return l.getMainInputChannelSet()==juce::AudioChannelSet::stereo()&&l.getMainOutputChannelSet()==juce::AudioChannelSet::stereo();}
 void processBlock(juce::AudioBuffer<float>& b,juce::MidiBuffer&) override{juce::ScopedNoDenormals guard;if(b.getNumChannels()<2)return;engine.setSettings(settings());engine.process(b.getWritePointer(0),b.getWritePointer(1),b.getNumSamples());
 detectorLevel_.store(engine.detectorLevel(),std::memory_order_relaxed);
 appliedGain_.store(engine.appliedGain(),std::memory_order_relaxed);
 open_.store(engine.isOpen(),std::memory_order_relaxed);
 meterSequence_.fetch_add(1,std::memory_order_release);}
 bool acceptsMidi() const override{return false;} bool producesMidi() const override{return false;} bool isMidiEffect() const override{return false;}
 double getTailLengthSeconds() const override{return 60;}
 bool hasEditor() const override{return true;} juce::AudioProcessorEditor* createEditor() override;
 int getNumPrograms() override{return programCount;} int getCurrentProgram() override{return program;} void setCurrentProgram(int i) override{ if(i<0||i>=programCount)return; for(int k=0;k<9;++k)if(auto* p=params.getParameter(parameterIds_[k]))p->setValueNotifyingHost(p->convertTo0to1(presetValues_[i][k]));program=i;} const juce::String getProgramName(int i) override{const char* names[]={"APEX Default","Default Setting","Classic Channel Strip Gate","Beats","Quiet Booth","Clean Lead","Tight Rap","Soft Backings","Kick Isolation","Snare Focus"};static_assert(std::size(names)==programCount);return i>=0&&i<programCount?juce::String(names[i]):juce::String();} void changeProgramName(int,const juce::String&) override{}
 AP& getParameterState() noexcept {return params;}
 struct MeterSnapshot {float detector, gain;bool open;uint32_t sequence;};
 MeterSnapshot getMeterSnapshot() const noexcept {
 const auto sequence=meterSequence_.load(std::memory_order_acquire);
 return {detectorLevel_.load(std::memory_order_relaxed),appliedGain_.load(std::memory_order_relaxed),open_.load(std::memory_order_relaxed),sequence};}
 bool matchesProgram(int index) const {
 if(index<0 || index>=programCount)return false;
 for(int k=0;k<9;++k)if(std::abs(raw_[k]->load(std::memory_order_relaxed)-presetValues_[index][k])>0.0001f)return false;
 return true;}
 bool isCurrentProgramModified() const {return !matchesProgram(program.load(std::memory_order_relaxed));}
 void getStateInformation(juce::MemoryBlock& b) override{auto state=params.copyState();state.setProperty("apexGateProgram",program.load(std::memory_order_relaxed),nullptr);if(auto x=state.createXml())copyXmlToBinary(*x,b);}
 void setStateInformation(const void* data,int size) override {
 if(auto xml=getXmlFromBinary(data,size))if(xml->hasTagName(params.state.getType())){
 auto state=juce::ValueTree::fromXml(*xml);
 int selected=juce::jlimit(0,programCount-1,(int)state.getProperty("apexGateProgram",0));
 params.replaceState(state);
 if(!state.hasProperty("apexGateProgram"))for(int i=0;i<programCount;++i)if(matchesProgram(i)){selected=i;break;}
 program.store(selected,std::memory_order_relaxed);
 }}

};
}

#include "../GateUI/ApexPrecisionGateEditor.h"

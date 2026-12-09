#pragma once
#include <JuceHeader.h>
#include "ApexPrecisionGateEngine.h"
namespace APEX::Gate {
class Processor final : public juce::AudioPluginInstance {
 using AP=juce::AudioProcessorValueTreeState;
 static AP::ParameterLayout layout(){
 AP::ParameterLayout p;
 auto add=[&](const char* id,const char* name,float lo,float hi,float def){p.add(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{id,1},name,lo,hi,def));};
 add("threshold","Threshold dB",-80,0,-40);add("range","Range dB",0,100,80);add("ratio","Ratio",1,100,10);add("attack","Attack ms",0.01f,100,1);add("hold","Hold ms",0,500,50);add("release","Release ms",1,2000,100);add("hysteresis","Hysteresis dB",0,20,3);add("hp","Highpass Hz",20,20000,20);add("lp","Lowpass Hz",20,20000,20000);return p;
 }
 APEX::Gate::Settings settings(){auto v=[&](const char* id){return params.getRawParameterValue(id)->load();};return {v("threshold"),v("range"),v("ratio"),v("attack"),v("hold"),v("release"),v("hysteresis"),v("hp"),v("lp")};}
 APEX::Gate::Engine engine; AP params; int program=0;
public:
 Processor():AudioPluginInstance(BusesProperties().withInput("Input",juce::AudioChannelSet::stereo(),true).withOutput("Output",juce::AudioChannelSet::stereo(),true)),params(*this,nullptr,"State",layout()){}
 static constexpr int kUniqueId=0x41504754;
 static constexpr const char* kFileOrIdentifier="APEX::PrecisionG";
 static constexpr const char* kPluginName="APEX Precision G";
 void fillInPluginDescription(juce::PluginDescription& d) const override {d.name=kPluginName;d.descriptiveName=kPluginName;d.pluginFormatName="APEX Native";d.category="Dynamics";d.manufacturerName="APEX";d.version="1.0";d.fileOrIdentifier=kFileOrIdentifier;d.uniqueId=kUniqueId;d.deprecatedUid=kUniqueId;d.numInputChannels=2;d.numOutputChannels=2;d.isInstrument=false;}
 const juce::String getName() const override{return "APEX Precision G";}
 void prepareToPlay(double sr,int) override{engine.setSettings(settings());engine.prepare(sr);}
 void releaseResources() override{} void reset() override{engine.reset();}
 bool isBusesLayoutSupported(const BusesLayout& l) const override{return l.getMainInputChannelSet()==juce::AudioChannelSet::stereo()&&l.getMainOutputChannelSet()==juce::AudioChannelSet::stereo();}
 void processBlock(juce::AudioBuffer<float>& b,juce::MidiBuffer&) override{juce::ScopedNoDenormals guard;if(b.getNumChannels()<2)return;engine.setSettings(settings());engine.process(b.getWritePointer(0),b.getWritePointer(1),b.getNumSamples());}
 bool acceptsMidi() const override{return false;} bool producesMidi() const override{return false;} bool isMidiEffect() const override{return false;}
 double getTailLengthSeconds() const override{return 60;}
 bool hasEditor() const override{return true;} juce::AudioProcessorEditor* createEditor() override{return new juce::GenericAudioProcessorEditor(*this);}
 int getNumPrograms() override{return 4;} int getCurrentProgram() override{return program;} void setCurrentProgram(int i) override{ if(i<0||i>=4)return; static constexpr float values[4][9]={{-40,80,10,1,50,100,3,20,20000},{-18,50,10,1,2,100,0,20,20000},{-22.95f,52,100,1.2f,2,300,0,20,20000},{-18,30,5,1,20,200,0,20,20000}}; const char* ids[]={"threshold","range","ratio","attack","hold","release","hysteresis","hp","lp"}; for(int k=0;k<9;++k)if(auto* p=params.getParameter(ids[k]))p->setValueNotifyingHost(p->convertTo0to1(values[i][k]));program=i;} const juce::String getProgramName(int i) override{const char* names[]={"APEX Default","Default Setting","Classic Channel Strip Gate","Beats"};return i>=0&&i<4?juce::String(names[i]):juce::String();} void changeProgramName(int,const juce::String&) override{}
 void getStateInformation(juce::MemoryBlock& b) override{if(auto x=params.copyState().createXml())copyXmlToBinary(*x,b);}
 void setStateInformation(const void* d,int n) override{if(auto x=getXmlFromBinary(d,n))if(x->hasTagName(params.state.getType()))params.replaceState(juce::ValueTree::fromXml(*x));}
};
}

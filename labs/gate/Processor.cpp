#include <JuceHeader.h>
#include "ApexPrecisionGateEngine.h"
class Processor final : public juce::AudioProcessor {
 using AP=juce::AudioProcessorValueTreeState;
 static AP::ParameterLayout layout(){
 AP::ParameterLayout p;
 auto add=[&](const char* id,const char* name,float lo,float hi,float def){p.add(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{id,1},name,lo,hi,def));};
 add("threshold","Threshold dB",-80,0,-40);add("range","Range dB",0,100,80);add("ratio","Ratio",1,100,10);add("attack","Attack ms",0.01f,100,1);add("hold","Hold ms",0,500,50);add("release","Release ms",1,2000,100);add("hysteresis","Hysteresis dB",0,20,3);add("hp","Highpass Hz",20,20000,20);add("lp","Lowpass Hz",20,20000,20000);return p;
 }
 APEX::Gate::Settings settings(){auto v=[&](const char* id){return params.getRawParameterValue(id)->load();};return {v("threshold"),v("range"),v("ratio"),v("attack"),v("hold"),v("release"),v("hysteresis"),v("hp"),v("lp")};}
 APEX::Gate::Engine engine; AP params;
public:
 Processor():AudioProcessor(BusesProperties().withInput("Input",juce::AudioChannelSet::stereo(),true).withOutput("Output",juce::AudioChannelSet::stereo(),true)),params(*this,nullptr,"State",layout()){}
 const juce::String getName() const override{return "APEX Precision G";}
 void prepareToPlay(double sr,int) override{engine.setSettings(settings());engine.prepare(sr);}
 void releaseResources() override{} void reset() override{engine.reset();}
 bool isBusesLayoutSupported(const BusesLayout& l) const override{return l.getMainInputChannelSet()==juce::AudioChannelSet::stereo()&&l.getMainOutputChannelSet()==juce::AudioChannelSet::stereo();}
 void processBlock(juce::AudioBuffer<float>& b,juce::MidiBuffer&) override{juce::ScopedNoDenormals guard;engine.setSettings(settings());engine.process(b.getWritePointer(0),b.getWritePointer(1),b.getNumSamples());}
 bool acceptsMidi() const override{return false;} bool producesMidi() const override{return false;} bool isMidiEffect() const override{return false;}
 double getTailLengthSeconds() const override{return 60;}
 bool hasEditor() const override{return true;} juce::AudioProcessorEditor* createEditor() override{return new juce::GenericAudioProcessorEditor(*this);}
 int getNumPrograms() override{return 1;} int getCurrentProgram() override{return 0;} void setCurrentProgram(int) override{} const juce::String getProgramName(int) override{return {};} void changeProgramName(int,const juce::String&) override{}
 void getStateInformation(juce::MemoryBlock& b) override{if(auto x=params.copyState().createXml())copyXmlToBinary(*x,b);}
 void setStateInformation(const void* d,int n) override{if(auto x=getXmlFromBinary(d,n))if(x->hasTagName(params.state.getType()))params.replaceState(juce::ValueTree::fromXml(*x));}
};
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter(){return new Processor();}

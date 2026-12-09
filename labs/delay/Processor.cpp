#include <JuceHeader.h>
#include "ApexBubblegumDelayEngine.h"
class Processor final : public juce::AudioProcessor {
 using AP=juce::AudioProcessorValueTreeState;
 static AP::ParameterLayout layout(){
 AP::ParameterLayout p;
 auto add=[&](const char* id,const char* name,float lo,float hi,float def){p.add(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{id,1},name,lo,hi,def));};
 add("time","Delay ms",1,3500,375);add("feedback","Feedback percent",0,200,45);add("mix","Mix percent",0,100,35);add("output","Output dB",-18,18,0);add("hp","Highpass Hz",20,20000,20);add("lp","Lowpass Hz",20,20000,20000);add("depth","Mod depth percent",0,100,0);add("rate","Mod rate Hz",0.1f,12,0.4f);
 for(auto id:{"pingpong","lofi","phaseL","phaseR","bypass"})p.add(std::make_unique<juce::AudioParameterBool>(juce::ParameterID{id,1},id,false));
 p.add(std::make_unique<juce::AudioParameterInt>(juce::ParameterID{"analog",1},"Analog",0,4,0));return p;
 }
 APEX::Delay::Settings settings(){auto v=[&](const char* id){return params.getRawParameterValue(id)->load();};APEX::Delay::Settings s;s.sync=0;s.timeMs=v("time");s.feedback=v("feedback")/100;s.mix=v("mix")/100;s.outputDb=v("output");s.highpassHz=v("hp");s.lowpassHz=v("lp");s.modulationDepth=v("depth")/100;s.modulationHz=v("rate");s.analog=int(v("analog"));s.pingPong=v("pingpong")>0.5f;s.lofi=v("lofi")>0.5f;s.phaseLeft=v("phaseL")>0.5f;s.phaseRight=v("phaseR")>0.5f;s.bypass=v("bypass")>0.5f;return s;}
 APEX::Delay::Engine engine; AP params;
public:
 Processor():AudioProcessor(BusesProperties().withInput("Input",juce::AudioChannelSet::stereo(),true).withOutput("Output",juce::AudioChannelSet::stereo(),true)),params(*this,nullptr,"State",layout()){}
 const juce::String getName() const override{return "APEX Delay Lab";}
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

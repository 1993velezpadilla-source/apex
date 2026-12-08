#include <JuceHeader.h>
#include "CryptReverbCore.h"
class Processor final : public juce::AudioProcessor {
public:
 Processor(): AudioProcessor(BusesProperties().withInput("Input",juce::AudioChannelSet::stereo(),true).withOutput("Output",juce::AudioChannelSet::stereo(),true)), params(*this,nullptr,"State",layout()) {}
 static juce::AudioProcessorValueTreeState::ParameterLayout layout(){
  juce::AudioProcessorValueTreeState::ParameterLayout p;
  p.add(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{"amount",1},"Crypt Amount",0.f,1.f,1.f));
  p.add(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{"mix",1},"Mix",0.f,1.f,1.f)); return p;
 }
 const juce::String getName() const override {return "APEX Reverb Lab";}
 void prepareToPlay(double sr,int n) override {core.prepare(sr,n); mono.setSize(1,juce::jmax(1,n)); wet.setSize(2,juce::jmax(1,n));}
 void releaseResources() override {}
 void reset() override {core.reset();}
 bool isBusesLayoutSupported(const BusesLayout& l) const override {return l.getMainInputChannelSet()==juce::AudioChannelSet::stereo() && l.getMainOutputChannelSet()==juce::AudioChannelSet::stereo();}
 void processBlock(juce::AudioBuffer<float>& b,juce::MidiBuffer&) override {
  juce::ScopedNoDenormals guard;
  const float a=params.getRawParameterValue("amount")->load(), m=params.getRawParameterValue("mix")->load();
  for(int off=0;off<b.getNumSamples();){int n=juce::jmin(mono.getNumSamples(),b.getNumSamples()-off); if(n<=0)return;
   for(int i=0;i<n;++i)mono.setSample(0,i,0.5f*(b.getSample(0,off+i)+b.getSample(1,off+i)));
   wet.clear();core.process(mono.getReadPointer(0),wet.getWritePointer(0),wet.getWritePointer(1),n,a);
   for(int c=0;c<2;++c)for(int i=0;i<n;++i)b.setSample(c,off+i,(1-m)*b.getSample(c,off+i)+m*wet.getSample(c,i));off+=n;
  }
 }
 bool acceptsMidi() const override{return false;} bool producesMidi() const override{return false;} bool isMidiEffect() const override{return false;}
 double getTailLengthSeconds() const override{return 3.0;}
 bool hasEditor() const override{return true;} juce::AudioProcessorEditor* createEditor() override{return new juce::GenericAudioProcessorEditor(*this);}
 int getNumPrograms() override{return 1;} int getCurrentProgram() override{return 0;} void setCurrentProgram(int) override{} const juce::String getProgramName(int) override{return {};} void changeProgramName(int,const juce::String&) override{}
 void getStateInformation(juce::MemoryBlock& b) override {if(auto x=params.copyState().createXml())copyXmlToBinary(*x,b);}
 void setStateInformation(const void* d,int n) override {if(auto x=getXmlFromBinary(d,n))if(x->hasTagName(params.state.getType()))params.replaceState(juce::ValueTree::fromXml(*x));}
private: ArrangementEditor::CryptReverbCore core; juce::AudioBuffer<float> mono,wet; juce::AudioProcessorValueTreeState params;
};
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter(){return new Processor();}

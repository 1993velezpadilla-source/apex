#pragma once
#include <JuceHeader.h>
#include <array>
#include "ApexPrecisionGateEngine.h"
namespace APEX::Gate {
class GateEditor final : public juce::AudioProcessorEditor {
  using Attachment=juce::AudioProcessorValueTreeState::SliderAttachment;
  std::array<juce::Slider,9> knobs;
  std::array<juce::Label,9> labels;
  std::array<std::unique_ptr<Attachment>,9> attachments;
 public:
  GateEditor(juce::AudioProcessor& owner, juce::AudioProcessorValueTreeState& state):AudioProcessorEditor(owner){
   const char* ids[]={"threshold","range","ratio","attack","hold","release","hysteresis","hp","lp"};
   const char* names[]={"THRESHOLD","RANGE","RATIO","ATTACK","HOLD","RELEASE","HYSTERESIS","HIGH PASS","LOW PASS"};
   for(size_t i=0;i<knobs.size();++i){
    auto& k=knobs[i]; k.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag); k.setTextBoxStyle(juce::Slider::TextBoxBelow,false,76,24);
    k.setColour(juce::Slider::rotarySliderFillColourId,juce::Colour(0xffed529d)); k.setColour(juce::Slider::rotarySliderOutlineColourId,juce::Colour(0xff393347)); k.setColour(juce::Slider::thumbColourId,juce::Colour(0xfff4c3df)); k.setColour(juce::Slider::textBoxTextColourId,juce::Colours::white); k.setColour(juce::Slider::textBoxOutlineColourId,juce::Colours::transparentBlack);
    labels[i].setText(names[i],juce::dontSendNotification);labels[i].setJustificationType(juce::Justification::centred);labels[i].setColour(juce::Label::textColourId,juce::Colour(0xffc6bed1));labels[i].setFont(juce::Font(12.0f));
    addAndMakeVisible(k);addAndMakeVisible(labels[i]);attachments[i]=std::make_unique<Attachment>(state,ids[i],k);
   }
   setResizable(true,false);setResizeLimits(280,300,1400,1000);
#if JUCE_ANDROID
   setSize(360,540);
#else
   setSize(720,380);
#endif
  }
  void paint(juce::Graphics& g) override{
   g.fillAll(juce::Colour(0xff14121c));g.setColour(juce::Colour(0xff211d2c));g.fillRoundedRectangle(getLocalBounds().reduced(8).toFloat(),12);
   g.setColour(juce::Colour(0xffed529d));g.setFont(juce::Font(22.0f,juce::Font::bold));g.drawText("APEX  /  PRECISION G",16,10,getWidth()-32,30,juce::Justification::centredLeft);
   g.setColour(juce::Colour(0xffa8a0b5));g.setFont(12.0f);g.drawText("NATIVE DYNAMICS  /  NOISE GATE",16,40,getWidth()-32,20,juce::Justification::centredLeft);
  }
  void resized() override{
   auto area=getLocalBounds().reduced(12);area.removeFromTop(56);const int cols=getWidth()>getHeight()?5:3;const int rows=(9+cols-1)/cols;
   for(int i=0;i<9;++i){auto cell=juce::Rectangle<int>(area.getX()+i%cols*area.getWidth()/cols,area.getY()+i/cols*area.getHeight()/rows,area.getWidth()/cols,area.getHeight()/rows).reduced(4);labels[(size_t)i].setBounds(cell.removeFromTop(20));knobs[(size_t)i].setBounds(cell);}
  }
};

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
 bool hasEditor() const override{return true;} juce::AudioProcessorEditor* createEditor() override{return new GateEditor(*this,params);}
 int getNumPrograms() override{return 4;} int getCurrentProgram() override{return program;} void setCurrentProgram(int i) override{ if(i<0||i>=4)return; static constexpr float values[4][9]={{-40,80,10,1,50,100,3,20,20000},{-18,50,10,1,2,100,0,20,20000},{-22.95f,52,100,1.2f,2,300,0,20,20000},{-18,30,5,1,20,200,0,20,20000}}; const char* ids[]={"threshold","range","ratio","attack","hold","release","hysteresis","hp","lp"}; for(int k=0;k<9;++k)if(auto* p=params.getParameter(ids[k]))p->setValueNotifyingHost(p->convertTo0to1(values[i][k]));program=i;} const juce::String getProgramName(int i) override{const char* names[]={"APEX Default","Default Setting","Classic Channel Strip Gate","Beats"};return i>=0&&i<4?juce::String(names[i]):juce::String();} void changeProgramName(int,const juce::String&) override{}
 void getStateInformation(juce::MemoryBlock& b) override{if(auto x=params.copyState().createXml())copyXmlToBinary(*x,b);}
 void setStateInformation(const void* d,int n) override{if(auto x=getXmlFromBinary(d,n))if(x->hasTagName(params.state.getType()))params.replaceState(juce::ValueTree::fromXml(*x));}
};
}

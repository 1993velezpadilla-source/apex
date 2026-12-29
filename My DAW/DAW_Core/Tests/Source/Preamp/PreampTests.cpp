#include <JuceHeader.h>
#include "../../../Source/PreampCore/ApexPreampProcessor.h"
#include <cmath>
#include <cstring>
#include <vector>

namespace {
using namespace APEX::Preamp;
float toneAmplitude(const std::vector<float>& data,double hz,double sr){double a=0,b=0;for(size_t i=0;i<data.size();++i){const double w=juce::MathConstants<double>::twoPi*hz*(double)i/sr;a+=data[i]*std::cos(w);b+=data[i]*std::sin(w);}return (float)(2*std::hypot(a,b)/data.size());}
class PreampTests final : public juce::UnitTest {
public:
    PreampTests():juce::UnitTest("APEX Preamp DSP and editor","APEX.Preamp"){}
    void runTest() override {
        juce::ScopedJuceInitialiser_GUI init;
        testAudio();testDualMono();testState();testLayout();
       #if APEX_DSP_OPTIMIZED
        testRampPartition();
       #endif
    }
private:
    void testAudio(){
        beginTest("Finite audio, exact bypass and deterministic block partitioning");
        for(double rate:{44100.,48000.,96000.}){
            Settings s;s.drive=18;s.input=6;s.tone=2;s.hp=65;s.character=1;
            constexpr int frames=4096;
            std::vector<float> reference(frames),split(frames),right(frames);
            for(int i=0;i<frames;++i)reference[(size_t)i]=split[(size_t)i]=.7f*std::sin((float)i*.17f);
            Engine a,b;a.prepare(rate,s);b.prepare(rate,s);a.process(reference.data(),nullptr,frames);
            for(int start=0;start<frames;){int n=juce::jmin(17,frames-start);b.setSettings(s);b.process(split.data()+start,nullptr,n);start+=n;}
            float difference=0;for(int i=0;i<frames;++i){difference=juce::jmax(difference,std::abs(reference[(size_t)i]-split[(size_t)i]));expect(std::isfinite(reference[(size_t)i]),"finite coloured audio");}
            expectEquals(difference,0.f,"block partition does not change audio");
            s.bypass=true;Engine bypass;bypass.prepare(rate,s);
            for(int i=0;i<frames;++i)reference[(size_t)i]=split[(size_t)i]=right[(size_t)i]=.7f*std::sin((float)i*.17f);
            bypass.process(split.data(),right.data(),frames);
            expect(split==reference && right==reference,"settled bypass preserves input samples exactly");
            s.bypass=false;Engine stereo;stereo.prepare(rate,s);stereo.process(reference.data(),right.data(),0);
            std::fill(reference.begin(),reference.end(),0);std::fill(right.begin(),right.end(),0);stereo.process(reference.data(),right.data(),frames);
            float silence=0;for(float v:reference)silence=juce::jmax(silence,std::abs(v));expect(silence<1e-6f,"no generated noise on silence");
        }
        beginTest("Clean gain, colour, low cut, tilt and reduced alias foldback");
        constexpr int n=12000;constexpr double sr=48000;
        auto render=[sr,n](Settings s,float amplitude,double frequency){
            Engine e;e.prepare(sr,s);std::vector<float> samples(n+4096);
            for(size_t i=0;i<samples.size();++i)samples[i]=amplitude*(float)std::sin(juce::MathConstants<double>::twoPi*frequency*(double)i/sr);
            e.process(samples.data(),nullptr,(int)samples.size());return std::vector<float>(samples.begin()+4096,samples.end());
        };
        Settings clean;clean.character=0;clean.drive=0;
        auto original=render(clean,.1f,1000);const float originalLevel=toneAmplitude(original,1000,sr);
        expectWithinAbsoluteError(juce::Decibels::gainToDecibels(originalLevel),-20.f,.12f,"neutral clean reference level");
        Settings gain=clean;gain.input=6;gain.output=-3;
        expectWithinAbsoluteError(juce::Decibels::gainToDecibels(toneAmplitude(render(gain,.1f,1000),1000,sr)/originalLevel),3.f,.08f,"independent input and output gain");
        Settings hp=clean;hp.hp=120;
        expect(toneAmplitude(render(hp,.1f,30),30,sr)<toneAmplitude(render(clean,.1f,30),30,sr)*.2f,"low cut removes rumble");
        Settings tilt=clean;tilt.tone=6;
        expect(toneAmplitude(render(tilt,.1f,8000),8000,sr)>toneAmplitude(render(clean,.1f,8000),8000,sr)*1.3f,"positive tilt brightens highs");
        expect(toneAmplitude(render(tilt,.1f,80),80,sr)<toneAmplitude(render(clean,.1f,80),80,sr)*.8f,"positive tilt trims lows");
        Settings warm=clean;warm.character=1;warm.drive=15;
        auto coloured=render(warm,.25f,1000);
        expect(toneAmplitude(coloured,2000,sr)>.0001f,"warm stage generates even harmonics");
        Settings edge=warm;edge.character=2;auto harder=render(edge,.25f,1000);
        expect(toneAmplitude(harder,3000,sr)>.0001f,"edge stage generates odd harmonics");
        edge.drive=24;auto oversampled=render(edge,.8f,10000);
        std::vector<float> plain(n);for(int i=0;i<n;++i)plain[(size_t)i]=Engine::transfer(.8f*(float)std::sin(juce::MathConstants<double>::twoPi*10000*i/sr),edge);
        const float fold=toneAmplitude(oversampled,18000,sr),rawFold=toneAmplitude(plain,18000,sr);
        expect(fold<rawFold*.4f,"4x anti-alias filters reduce the 10 kHz third-harmonic fold");
        logMessage("18 kHz fold, filtered/unfiltered: "+juce::String(juce::Decibels::gainToDecibels(fold/rawFold),2)+" dB");
        Settings dry=warm;dry.mix=0;
        expectWithinAbsoluteError(toneAmplitude(render(dry,.1f,1000),1000,sr),originalLevel,.0001f,"zero colour mix shares neutral phase path");

        beginTest("Realtime parameter changes, overload safety and stereo isolation");
        Processor p;p.prepareToPlay(sr,128);juce::AudioBuffer<float> audio(2,128);juce::MidiBuffer midi;
        for(int block=0;block<100;++block){
            if(block==20)p.setCurrentProgram(4);if(block==40)p.setCurrentProgram(1);
            for(int i=0;i<128;++i){audio.setSample(0,i,(block==60 && i==0)?std::numeric_limits<float>::quiet_NaN():.1f*std::sin((float)(block*128+i)*.13f));audio.setSample(1,i,0);}
            p.processBlock(audio,midi);
            for(int c=0;c<2;++c)for(int i=0;i<128;++i)expect(std::isfinite(audio.getSample(c,i)),"automation and invalid input leave finite output");
            expect(audio.getMagnitude(1,0,128)<1e-6f,"no crossfeed into silent right channel");
        }
        #if JUCE_ENABLE_ALLOCATION_HOOKS
        beginTest("Prepared processor performs no heap allocation in processBlock");
        {juce::UnitTestAllocationChecker checker(*this);for(int i=0;i<30;++i)p.processBlock(audio,midi);}
        #endif
    }
    void testDualMono(){
        beginTest("Dual mono, one-sample stereo divergence and filter history");
        for(double rate:{44100.,48000.,96000.}){
            Settings s;s.hp=80;s.tone=2;s.drive=17;
            Engine stereo,a,b;
            for(auto* e:{&stereo,&a,&b})e->prepare(rate,s);
            for(int block=0;block<36;++block){
                if(block%9==2){
                    s.phase=!s.phase;s.character=(s.character+1)%3;s.drive=24-s.drive;
                    for(auto* e:{&stereo,&a,&b})e->setSettings(s);
                }
                if(block==17)for(auto* e:{&stereo,&a,&b})e->reset();
                const int n=block%3==0?1:block%3==1?127:512;
                std::array<float,512> l{},r{};
                for(int i=0;i<n;++i)l[i]=r[i]=.23f*std::sin(float(512*block+i)*.1f);
                if(block==5||block==23)r[n-1]=.95f;
                auto refL=l,refR=r;
                stereo.process(l.data(),r.data(),n);
                a.process(refL.data(),nullptr,n);b.process(refR.data(),nullptr,n);
                expect(std::memcmp(l.data(),refL.data(),sizeof(float)*n)==0,"left mono reference");
                expect(std::memcmp(r.data(),refR.data(),sizeof(float)*n)==0,"right mono reference");
                expectEquals(stereo.inputPeak(),juce::jmax(a.inputPeak(),b.inputPeak()));
                expectEquals(stereo.outputPeak(),juce::jmax(a.outputPeak(),b.outputPeak()));
            }
        }
    }
   #if APEX_DSP_OPTIMIZED
    void testRampPartition(){
        beginTest("4x resampling during control ramps matches scalar chunks and peak meters");
        for(double rate:{44100.,48000.,96000.}){
            Settings s;
            Engine block,scalar;
            block.prepare(rate,s);scalar.prepare(rate,s);
            for(int pass=0;pass<3;++pass){
                for(int n:{31,32,33,63,64,65,127,448,512,513}){
                    s.character=(s.character+1)%3;s.bypass=!s.bypass;
                    s.drive=24-s.drive;s.hp=125-s.hp;s.link=!s.link;
                    s.output=s.output<0?3.f:-5.f;s.tone=s.tone>0?-2.f:3.f;
                    block.setSettings(s);scalar.setSettings(s);
                    std::array<float,513> l{},r{};
                    for(int i=0;i<n;++i){
                        l[i]=pass==1?0.f:.6f*std::sin((float)i*.19f);
                        r[i]=pass==0?l[i]:-.7f*l[i];
                    }
                    auto a=l,b=r;
                    block.process(l.data(),r.data(),n);
                    float input=0,output=0;
                    for(int i=0;i<n;i+=17){
                        scalar.process(a.data()+i,b.data()+i,juce::jmin(17,n-i));
                        input=juce::jmax(input,scalar.inputPeak());
                        output=juce::jmax(output,scalar.outputPeak());
                    }
                    expect(std::memcmp(a.data(),l.data(),n*sizeof(float))==0,"left ramp");
                    expect(std::memcmp(b.data(),r.data(),n*sizeof(float))==0,"right ramp");
                    expectEquals(block.inputPeak(),input);
                    expectEquals(block.outputPeak(),output);
                }
            }
        }
    }
   #endif
    void testState(){
        beginTest("Factory programs, stable identity and session restoration");
        Processor p;expectEquals(p.getParameters().size(),10);expectEquals(p.getNumPrograms(),12);
        juce::PluginDescription d;p.fillInPluginDescription(d);expectEquals(d.fileOrIdentifier,juce::String("APEX::Preamp"));expectEquals(d.uniqueId,Processor::kUniqueId);
        for(int preset=0;preset<p.getNumPrograms();++preset){p.setCurrentProgram(preset);expect(!p.modified(),"factory values are exact");for(int i=0;i<10;++i)expectWithinAbsoluteError(p.parameters().getRawParameterValue(Processor::ids[i])->load(),Processor::presets[preset][i],.0001f,"all factory parameters");}
        p.setCurrentProgram(2);auto* drive=p.parameters().getParameter("drive");drive->setValueNotifyingHost(drive->convertTo0to1(13.7f));
        juce::MemoryBlock data;p.getStateInformation(data);Processor restored;restored.setStateInformation(data.getData(),(int)data.getSize());
        expectEquals(restored.getCurrentProgram(),2);expect(restored.modified());expectWithinAbsoluteError(restored.parameters().getRawParameterValue("drive")->load(),13.7f,.001f);
    }
    void testLayout(){
        beginTest("All preamp controls fit portrait, landscape and desktop without scrolling");
        Processor p;std::unique_ptr<juce::AudioProcessorEditor> base(p.createEditor());auto* ui=dynamic_cast<Editor*>(base.get());expect(ui!=nullptr);if(!ui)return;ui->setVisible(true);
        const std::pair<int,int> sizes[]={{357,575},{357,590},{393,715},{360,520},{320,420},{740,300},{852,340},{1080,620},{1400,900},{700,700},{600,300}};
        for(auto size:sizes){
            ui->setSize(size.first,size.second);auto& content=ui->getContent();expect(content.getBounds()==ui->getLocalBounds(),"exact host bounds");expect(!content.isTransformed());
            for(auto* child:ui->getChildren())expect(dynamic_cast<juce::Viewport*>(child)==nullptr,"no scrolling canvas");
            for(int i=0;i<6;++i){auto* knob=ui->getControl(i);expect(content.getLocalBounds().contains(knob->getBounds()),"knob contained");expect(knob->getHeight()>=40 && knob->getWidth()>=65,"usable control");
                auto* hit=ui->getComponentAt(ui->getLocalPoint(knob,knob->getLocalBounds().getCentre()));expect(hit==knob||knob->isParentOf(hit),"actual input target is visible");
                expect(!knob->getBounds().intersects(ui->getVisual().getBounds()),"graph does not cover controls");
            }
            for(auto* child:content.getChildren())expect(content.getLocalBounds().contains(child->getBounds()),"every selector and toggle is contained");
        }
        ui->getControl(1)->setValue(11.0,juce::sendNotificationSync);expectWithinAbsoluteError(p.settings().drive,11.f,.001f,"drive knob edits DSP parameter");
        ui->setCharacter(2);expectEquals(p.settings().character,2);ui->choosePreset(3);expectEquals(p.getCurrentProgram(),3);expect(!p.modified());
        ui->getToggle(1).setToggleState(true,juce::sendNotificationSync);expect(p.settings().phase,"polarity toggle bound");
        ui->setVisible(false);expect(!ui->getVisual().isActive(),"hidden editor releases presentation clock");
        ui->setVisible(true);
        expect(!ui->getVisual().isActive(),"unattached preamp preview leaves the presentation clock idle");
    }
};
static PreampTests preampTests;
}

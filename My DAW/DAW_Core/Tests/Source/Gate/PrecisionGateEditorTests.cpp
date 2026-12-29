#include <JuceHeader.h>
#include "../../../Source/GateCore/ApexPrecisionGateProcessor.h"
#include <array>
#include <cmath>

namespace {
class PrecisionGateEditorTests final : public juce::UnitTest {
public:
    PrecisionGateEditorTests():juce::UnitTest("Precision G responsive editor","APEX.GateUI"){}
    void runTest() override {
        juce::ScopedJuceInitialiser_GUI init;
        using namespace APEX::Gate;
        Processor processor;
        std::unique_ptr<juce::AudioProcessorEditor> base(processor.createEditor());
        auto* editor=dynamic_cast<Editor*>(base.get());
        beginTest("Native rotary controls and responsive hit regions");
        expect(editor!=nullptr,"custom editor replaces generic parameter bars");
        if(editor==nullptr)return;
        editor->setVisible(true);
        expect(!editor->getHistory().isPresentationActive(),"unattached editor leaves the display clock idle");
        const std::pair<int,int> sizes[]={{393,715},{360,640},{320,590},{740,300},{852,340},
            {1080,620},{1400,900},{700,700},{300,260},{600,260},{605,260},{610,260},{1000,480},{357,575},{357,590},{393,590},{360,520},{320,420}};
        for(auto size:sizes){
            editor->setSize(size.first,size.second);
            const auto caption=juce::String(size.first)+"x"+juce::String(size.second);
            auto& content=editor->getContent();
            expect(!content.isTransformed(),"no shrunken desktop canvas at "+caption);
            expectEquals(content.getWidth(),size.first,"native width with no scrollbar at "+caption);
            expectEquals(content.getHeight(),size.second,"all content fits the host height at "+caption);
            expect(content.getBounds()==editor->getLocalBounds(),"content starts at the visible origin at "+caption);
            for(auto* child:editor->getChildren())expect(dynamic_cast<juce::Viewport*>(child)==nullptr,"no scrolling container");
            expect(content.getLocalBounds().contains(editor->getHistory().getBounds()),"history contained at "+caption);
            expect(editor->getHistory().getHeight()>=40,"history stays visible at "+caption);
            for(int i=0;i<9;++i){
                auto* knob=editor->getControl(i);
                expect(knob!=nullptr,"control exists");
                if(knob==nullptr)continue;
                expect(knob->getSliderStyle()==juce::Slider::RotaryHorizontalVerticalDrag,"rotary gesture");
                expect(knob->getWidth()>=65 && knob->getHeight()>0,"control remains visible at "+caption);
                if(size.second>=400 || size.first>=600 && size.second>=300)
                    expect(knob->getHeight()>=42,"usable control in the supported phone layout at "+caption);
                expect(content.getLocalBounds().contains(knob->getBounds()),"control contained at "+caption);
                expect(!knob->getBounds().intersects(editor->getHistory().getBounds()),"control outside graph");
                for(int j=i+1;j<9;++j)expect(!knob->getBounds().intersects(editor->getControl(j)->getBounds()),"independent control regions");
                {
                    const auto point=editor->getLocalPoint(knob,knob->getLocalBounds().getCentre());
                    auto* hit=editor->getComponentAt(point);
                    expect(hit==knob || knob->isParentOf(hit),"real hierarchy routes the control at "+caption);
                }
            }
        }
        beginTest("Supported Pro-G programs and exact parameter bindings");
        const char* names[]={"APEX Default","Default Setting","Classic Channel Strip Gate","Beats"};
        const char* ids[]={"threshold","range","ratio","attack","hold","release","hysteresis","hp","lp"};
        constexpr float reference[4][9]={{-40,80,10,1,50,100,3,20,20000},{-18,50,10,1,2,100,0,20,20000},
            {-22.95f,52,100,1.2f,2,300,0,20,20000},{-18,30,5,1,20,200,0,20,20000}};
        expectEquals(processor.getNumPrograms(),10,"expanded preset bank");
        expectEquals(processor.getParameters().size(),9,"stable parameter count");
        for(int preset=0;preset<4;++preset){
            editor->choosePreset(preset);
            expectEquals(processor.getProgramName(preset),juce::String(names[preset]));
            expectEquals(processor.getCurrentProgram(),preset);
            expect(!processor.isCurrentProgramModified(),"factory preset remains exact");
            expect(editor->getPresetCaption().contains(names[preset]),"factory name is visible");
            for(int i=0;i<9;++i)expectWithinAbsoluteError(processor.getParameterState().getRawParameterValue(ids[i])->load(),reference[preset][i],0.0001f,"compatible preset value");
        }
        editor->getControl(0)->setValue(-35.0,juce::sendNotificationSync);
        expectWithinAbsoluteError(processor.getParameterState().getRawParameterValue("threshold")->load(),-35.0f,.001f,"rotary value reaches real gate");
        expect(processor.isCurrentProgramModified(),"manual edit marks custom state");
        editor->choosePreset(3);
        expectWithinAbsoluteError(processor.getParameterState().getRawParameterValue("threshold")->load(),-18.0f,.001f,"reselecting the same preset reloads it");
        expectEquals(editor->getControl(7)->valueFromTextFunction("1.25 kHz"),1250.0,"numeric kHz entry");
        for(int index:{7,8}){
            bool found=false;
            for(auto* child:editor->getControl(index)->getChildren())if(auto* label=dynamic_cast<juce::Label*>(child)){
                found=true;expect(label->getText().containsIgnoreCase("Hz"),"frequency readout shows its real unit on initial display");
            }
            expect(found,"editable frequency readout exists");
        }


        beginTest("Program identity and custom values survive project state");
        editor->choosePreset(2);
        editor->getControl(4)->setValue(17.0,juce::sendNotificationSync);
        juce::MemoryBlock state;processor.getStateInformation(state);
        Processor restored;restored.setStateInformation(state.getData(),(int)state.getSize());
        expectEquals(restored.getCurrentProgram(),2,"restored preset identity");
        expect(restored.isCurrentProgramModified(),"restored custom marker");
        expectWithinAbsoluteError(restored.getParameterState().getRawParameterValue("hold")->load(),17.0f,.001f,"restored custom hold");
        editor->choosePreset(3);
        auto legacy=processor.getParameterState().copyState();legacy.removeProperty("apexGateProgram",nullptr);
        juce::MemoryBlock oldState;
        if(auto xml=legacy.createXml())juce::AudioProcessor::copyXmlToBinary(*xml,oldState);
        restored.setStateInformation(oldState.getData(),(int)oldState.getSize());
        expectEquals(restored.getCurrentProgram(),3,"old projects infer the matching factory preset");
        expect(!restored.isCurrentProgramModified(),"legacy exact preset remains exact");

        beginTest("Threshold-line edit and visibility lifecycle");
        editor->setSize(393,715);
        auto* input=juce::Desktop::getInstance().getMouseSource(0);
        if(input!=nullptr){
            auto& history=editor->getHistory();
            const auto origin=juce::Point<float>(history.plotBounds().getCentreX(),history.thresholdY());
            auto event=[&](juce::Point<float> p){return juce::MouseEvent(*input,p,juce::ModifierKeys::leftButtonModifier,1,0,0,0,0,
                &history,&history,juce::Time::getCurrentTime(),origin,juce::Time::getCurrentTime(),1,true);};
            const auto before=processor.getParameterState().getRawParameterValue("threshold")->load();
            history.mouseDown(event(origin));
            expectWithinAbsoluteError(processor.getParameterState().getRawParameterValue("threshold")->load(),before,.001f,"threshold touch does not jump");
            history.mouseDrag(event(origin.translated(0,-12)));history.mouseUp(event(origin.translated(0,-12)));
            expect(processor.getParameterState().getRawParameterValue("threshold")->load()>before,"upward graph drag raises threshold");
        }
        editor->setVisible(false);expect(!editor->getHistory().isPresentationActive(),"hidden editor releases the display clock");
        editor->setVisible(true);
        expect(!editor->getHistory().isPresentationActive(),"unattached gate preview stays idle after a visibility toggle");

        beginTest("UI observation leaves the established gate audio unchanged");
        for(int preset=0;preset<processor.getNumPrograms();++preset){
            Processor plain,observed;plain.setCurrentProgram(preset);observed.setCurrentProgram(preset);
            plain.prepareToPlay(48000,128);observed.prepareToPlay(48000,128);
            std::unique_ptr<juce::AudioProcessorEditor> live(observed.createEditor());live->setVisible(true);
            auto* ui=dynamic_cast<Editor*>(live.get());
            juce::AudioBuffer<float> a(2,128),b(2,128);juce::MidiBuffer midi;
            float maxDifference=0;
            // The last 60 blocks used to leave only 160 ms of silence.
            // Soft Backings alone holds for 145 ms before its 260 ms release.
            // Feed 560 ms of silence so the actual reduction reaches the graph.
            constexpr int totalBlocks = 140 + 210;
            for(int block=0;block<totalBlocks;++block){
                for(int c=0;c<2;++c)for(int i=0;i<128;++i){const int t=block*128+i;
                    const float amplitude=block<70?.5f:block<140?.005f:0.0f;
                    const float v=amplitude*std::sin((float)t*(c==0?.13f:.083f));a.setSample(c,i,v);b.setSample(c,i,v);}
                plain.processBlock(a,midi);observed.processBlock(b,midi);
                if(ui)ui->getHistory().advance(128.0/48000);
                if(block == 199 && ui && plain.getParameterState().getRawParameterValue("hold")->load() <= 75.1f)
                    expect(ui->getHistory().displayedReductionDb() > 1, "short hold responds within 160 ms of silence");
                for(int c=0;c<2;++c)for(int i=0;i<128;++i)maxDifference=juce::jmax(maxDifference,std::abs(a.getSample(c,i)-b.getSample(c,i)));
            }
            expectEquals(maxDifference,0.0f,"identical output with the GUI open at preset "+juce::String(preset));
            const auto meter=observed.getMeterSnapshot();
            expect(meter.detector>=0 && meter.gain>=0 && meter.gain<=1 && meter.sequence==totalBlocks,"bounded observations from real audio");
            expect(!meter.open && meter.gain < juce::Decibels::decibelsToGain(-1.f), "real gate closes for " + processor.getProgramName(preset));
            expect(ui != nullptr, "gate editor is present");
            if(ui){expect(std::isfinite(ui->getHistory().displayedDetectorDb()),"finite detector display");expect(ui->getHistory().displayedReductionDb()>1,"real closing-gate reduction reaches the graph");}
        }
    }
};
static PrecisionGateEditorTests precisionGateEditorTests;
}

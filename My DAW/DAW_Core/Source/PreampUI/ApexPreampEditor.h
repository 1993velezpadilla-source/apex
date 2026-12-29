#pragma once
#include "../UICore/VisualRepaint.h"
#include <JuceHeader.h>
#include "../BubblegumKnobCore/NativeParameterSlider.h"
#include "../PreampCore/ApexPreampProcessor.h"
#include "../PluginHostCore/ApexInstrumentEffectLook.h"
#include "../UICore/ApexPresentationClock.h"
#include <array>

namespace APEX::Preamp {
class Visual final : public juce::Component,private DAW::ApexPresentationClock::TickReceiver {
public:
    explicit Visual(Processor& p,const SpaceUI::InstrumentEffectLook& look):processor_(p),skin(look){DAW::ApexPresentationClock::instance().addReceiver(this);}
    ~Visual() override {DAW::ApexPresentationClock::instance().removeReceiver(this);}
    void setActive(bool active){
        if(active==active_)return;
        active_=active;
        auto& clock=DAW::ApexPresentationClock::instance();
        if(active){
            sequence_=processor_.meter().sequence;
            input_=output_=-90;idle_=1;clipHold_=0;
            clock.requestContinuousUpdate(this);
        }else clock.releaseContinuousUpdate(this);
    }
    bool isActive() const noexcept {return active_;}
    void advance(double delta){
        const auto meter=processor_.meter();const float dt=(float)juce::jlimit(.001,.1,delta);
        idle_=meter.sequence==sequence_?idle_+dt:0;sequence_=meter.sequence;
        const float in=idle_<.2f?juce::Decibels::gainToDecibels(meter.input,-90.0f):-90;
        const float out=idle_<.2f?juce::Decibels::gainToDecibels(meter.output,-90.0f):-90;
        input_+=(in-input_)*(1-std::exp(-dt/(in>input_?.025f:.24f)));
        output_+=(out-output_)*(1-std::exp(-dt/(out>output_?.025f:.24f)));
        if(idle_<.2f && meter.output>1)clipHold_=1;else clipHold_=juce::jmax(0.0f,clipHold_-dt);
        // Meter values and clip LED occupy only the top two rows.
        if (paintClock_.due()) {
            const std::array<int,3> current {juce::roundToInt(input_*10), juce::roundToInt(output_*10),
                                             clipHold_>0 ? 2 : idle_>.2f ? 0 : 1};
            if(current != shown_) { shown_=current; repaint(0,0,getWidth(),juce::jmin(48,getHeight())); }
        }
    }
    void refreshCurve() {
        const auto s=processor_.settings();
        if(s.drive==curve_.drive && s.mix==curve_.mix && s.link==curve_.link
            && s.character==curve_.character) return;
        curve_=s;
        repaint();
    }
    void paint(juce::Graphics& g) override {
        using namespace APEX::SpaceUI;
        skin.screen(g,getLocalBounds());
        auto top=getLocalBounds().reduced(12,8);auto heading=top.removeFromTop(16);
        text(g,"COLOUR STAGE",heading.removeFromLeft(heading.getWidth()-70),10,skin.paper.withAlpha(.8f));
        text(g,clipHold_>0?"CLIP":idle_>.2f?"IDLE":"SIGNAL",heading,10,clipHold_>0?juce::Colours::coral:skin.trace,juce::Justification::centredRight);
        auto levels=top.removeFromTop(24);
        text(g,"IN "+juce::String(input_,1)+" dB",levels.removeFromLeft(levels.getWidth()/2),12,skin.trace);
        text(g,"OUT "+juce::String(output_,1)+" dB",levels,12,skin.paper,juce::Justification::centredRight);
       #if defined(APEX_LITE) && APEX_LITE
        if (g.getClipBounds().getBottom() <= 48) return;
       #endif
        auto plot=getLocalBounds().toFloat().reduced(18,10).withTrimmedTop(42).withTrimmedBottom(16);
        if(plot.getHeight()<5)return;
        g.setColour(skin.paper.withAlpha(.16f));
        g.drawHorizontalLine((int)plot.getCentreY(),plot.getX(),plot.getRight());
        g.drawVerticalLine((int)plot.getCentreX(),plot.getY(),plot.getBottom());
        g.setColour(skin.paper.withAlpha(.38f));g.drawLine(plot.getX(),plot.getBottom(),plot.getRight(),plot.getY(),.7f);
       #if !defined(APEX_LITE) || !APEX_LITE
        if (g.getClipBounds().getBottom() <= 48) return;
       #endif
        auto settings=processor_.settings();juce::Path curve;
        for(int i=0;i<=160;++i){
            const float x=-1+2*i/160.0f,y=Engine::transfer(x,settings);
            const float px=plot.getX()+i*plot.getWidth()/160;
            const float py=plot.getCentreY()-juce::jlimit(-1.0f,1.0f,y)*plot.getHeight()*.5f;
            if(i==0)curve.startNewSubPath(px,py);else curve.lineTo(px,py);
        }
#if !defined(APEX_LITE) || !APEX_LITE
        if(!::DAW::graphics::reduced()) {
            g.setColour(skin.paper.withAlpha(.12f));g.strokePath(curve,juce::PathStrokeType(7));
        }
#endif
        g.setColour(skin.trace);g.strokePath(curve,juce::PathStrokeType(2));
        text(g,"Input / output transfer",{12,getHeight()-22,getWidth()-24,16},9,skin.paper.withAlpha(.8f),juce::Justification::centred);
    }
private:
    Settings curve_{};
    std::array<int,3> shown_{};
    DAW::graphics::VisualRepaint paintClock_;
    void onPresentationTick(double d) override {if(isShowing())advance(d);}
    Processor& processor_;
    const SpaceUI::InstrumentEffectLook& skin;float input_=-90,output_=-90,idle_=1,clipHold_=0;uint32_t sequence_=0;bool active_=false;
};

class Editor final : public juce::AudioProcessorEditor, private juce::Timer,
                     private juce::ComponentMovementWatcher {
public:
    explicit Editor(Processor& p):juce::AudioProcessorEditor(&p),juce::ComponentMovementWatcher(this),
                                  processor_(p),visual_(p,skin_){
        setOpaque(true);setLookAndFeel(&skin_);addAndMakeVisible(content_);content_.addAndMakeVisible(visual_);
        for(int i=0;i<6;++i){
            auto& knob=knobs_[(size_t)i];knob.setName(labels_[i]);knob.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
            skin_.prepareDial(knob);knob.setViewportIgnoreDragFlag(true);content_.addAndMakeVisible(knob);
            attachments_[(size_t)i]=std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(p.parameters(),Processor::ids[i],knob);
            knob.textFromValueFunction=[i](double v){
                if(i==3)return v<1?juce::String("OFF"):juce::String(v,0)+" Hz";
                if(i==5)return juce::String(v,0)+" %";
                return (v>0?juce::String("+"):juce::String())+juce::String(v,1)+" dB";
            };
            knob.valueFromTextFunction=[](const juce::String& v){return v.containsIgnoreCase("off")?0:v.getDoubleValue();};
            auto* parameter=p.parameters().getParameter(Processor::ids[i]);
            knob.setDoubleClickReturnValue(true,parameter->convertFrom0to1(parameter->getDefaultValue()));
            if(i==3)knob.setSkewFactorFromMidPoint(70);knob.updateText();
        }
        const char* modes[]={"CLEAN","WARM","EDGE"};
        for(int i=0;i<3;++i){auto& b=characters_[(size_t)i];b.setButtonText(modes[i]);b.setRadioGroupId(2781);b.setClickingTogglesState(true);content_.addAndMakeVisible(b);b.onClick=[this,i]{if(characters_[(size_t)i].getToggleState())setCharacter(i);};}
        const char* names[]={"DRIVE LINK","POLARITY","BYPASS"};const char* flags[]={"link","phase","bypass"};
        for(int i=0;i<3;++i){auto& b=toggles_[(size_t)i];b.setButtonText(names[i]);content_.addAndMakeVisible(b);flagAttachments_[(size_t)i]=std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(p.parameters(),flags[i],b);}
        for(auto* b:{&previous_,&preset_,&next_})content_.addAndMakeVisible(b);
        previous_.setButtonText("<");next_.setButtonText(">");
        previous_.onClick=[this]{choosePreset((processor_.getCurrentProgram()+processor_.getNumPrograms()-1)%processor_.getNumPrograms());};next_.onClick=[this]{choosePreset((processor_.getCurrentProgram()+1)%processor_.getNumPrograms());};
        preset_.onClick=[this]{
            std::vector<DAW::UI::ApexSelectionSheet::Choice> choices;
            for(int i=0;i<processor_.getNumPrograms();++i)choices.push_back({i+1,processor_.getProgramName(i),"APEX original",true});
            juce::Component::SafePointer<Editor> safe(this);
            DAW::UI::ApexSelectionSheet::show(preset_,"APEX Preamp presets",std::move(choices),[safe](int id){if(safe&&id>0)safe->choosePreset(id-1);},processor_.getCurrentProgram()+1);
        };
        setResizable(true,false);setResizeLimits(300,300,2560,1800);setSize(1080,620);sync();
    }
    ~Editor() override {
        for (auto& dial : knobs_) dial.finishTouch();
        stopTimer();visual_.setActive(false);setLookAndFeel(nullptr);
    }
    void choosePreset(int i){if(i<0||i>=processor_.getNumPrograms())return;for(auto* id:Processor::ids)processor_.parameters().getParameter(id)->beginChangeGesture();processor_.setCurrentProgram(i);for(auto* id:Processor::ids)processor_.parameters().getParameter(id)->endChangeGesture();sync();}
    void setCharacter(int i){if(i<0||i>2)return;auto* p=processor_.parameters().getParameter("character");p->beginChangeGesture();p->setValueNotifyingHost(p->convertTo0to1((float)i));p->endChangeGesture();sync();}
    juce::Slider* getControl(int i){return i>=0&&i<6?&knobs_[(size_t)i]:nullptr;}
    Visual& getVisual() noexcept {return visual_;}
    juce::Component& getContent() noexcept {return content_;}
    juce::ToggleButton& getToggle(int i){return toggles_[(size_t)juce::jlimit(0,2,i)];}
    void paint(juce::Graphics& g) override {g.fillAll(skin_.chassis());}
    void resized() override {
        content_.setBounds(getLocalBounds());const int w=getWidth(),h=getHeight();
        const bool narrow=w<600,shortView=!narrow&&h<480;
        const int margin=h<620?8:12;headerHeight_=h<620?38:52;
        if(shortView)headerHeight_=32;
        const int presetHeight=h<400?34:40,y=headerHeight_+4;
        previous_.setBounds(margin,y,44,presetHeight);next_.setBounds(w-margin-44,y,44,presetHeight);preset_.setBounds(margin+50,y,w-margin*2-100,presetHeight);
        const int modeY=y+presetHeight+6,modeHeight=h<400?28:32;
        for(int i=0;i<3;++i){const int slots=narrow?3:6;const int cell=(w-2*margin)/slots;
            characters_[(size_t)i].setBounds(margin+i*cell,modeY,cell-3,modeHeight);
            toggles_[(size_t)i].setBounds(narrow?margin+i*cell:margin+(i+3)*cell,narrow?h-margin-36:modeY,cell-3,narrow?36:modeHeight);
        }
        const int top=modeY+modeHeight+8;
        const int bottom=narrow?h-margin-44:h-margin;
        const int available=juce::jmax(1,bottom-top);
        juce::Rectangle<int> grid;int columns=3;
        if(shortView){const int plotW=juce::jlimit(190,340,w/3);visual_.setBounds(margin,top,plotW,available);grid={margin+plotW+8,top,w-plotW-2*margin-8,available};}
        else{columns=w>=900?6:3;const int desiredGrid=columns==6?145:juce::jmax(130,available*3/5);const int plotH=juce::jmax(40,available-desiredGrid-8);visual_.setBounds(margin,top,w-2*margin,plotH);grid={margin,visual_.getBottom()+8,w-2*margin,juce::jmax(1,bottom-visual_.getBottom()-8)};}
        const int rows=(6+columns-1)/columns;const int order[]={0,1,4,2,3,5};
        for(int cell=0;cell<6;++cell){const int col=cell%columns,row=cell/columns;
            const int left=grid.getX()+grid.getWidth()*col/columns,right=grid.getX()+grid.getWidth()*(col+1)/columns;
            const int y0=grid.getY()+grid.getHeight()*row/rows,y1=grid.getY()+grid.getHeight()*(row+1)/rows;
            auto& k=knobs_[(size_t)order[cell]];k.setBounds(left+2,y0+18,right-left-4,juce::jmax(1,y1-y0-20));
            const bool side=shortView||y1-y0<88;k.setTextBoxStyle(side?juce::Slider::TextBoxRight:juce::Slider::TextBoxBelow,false,side?juce::jmin(72,(right-left)/2):juce::jmin(110,right-left-6),22);
        }
        content_.repaint();
    }
private:
    // Embedded hosts can hide the panel without changing the editor's
    // visible flag. Only keep a meter subscription while on screen.
    void componentMovedOrResized(bool,bool) override {}
    void componentPeerChanged() override {}
    void componentVisibilityChanged() override {
        const bool showing=isShowing();
        visual_.setActive(showing);
        if(showing){sync();startTimerHz(20);}
        else stopTimer();
    }
    class Content final : public juce::Component {
    public:explicit Content(Editor& e):editor_(e){}
        void paint(juce::Graphics& g) override {editor_.skin_.heading(g,{0,0,getWidth(),editor_.headerHeight_},"Preamp");for(int i=0;i<6;++i)editor_.skin_.caption(g,editor_.knobs_[(size_t)i],labels_[i]);}
    private:Editor& editor_;
    };
    void sync(){const int style=processor_.settings().character;for(int i=0;i<3;++i)characters_[(size_t)i].setToggleState(i==style,juce::dontSendNotification);auto name=processor_.getProgramName(processor_.getCurrentProgram());if(processor_.modified())name+=" *";name+="  "+juce::String::charToString(0x2304);if(preset_.getButtonText()!=name)preset_.setButtonText(name);visual_.refreshCurve();}
    void timerCallback() override {if(getParentComponent()==nullptr || isShowing())sync();}
    inline static constexpr const char* labels_[6]={"INPUT","DRIVE","TONE","LOW CUT","OUTPUT","COLOUR MIX"};
    Processor& processor_;SpaceUI::InstrumentEffectLook skin_{SpaceUI::preampFinish};Content content_{*this};Visual visual_;
    std::array<DAW::NativeParameterSlider,6> knobs_;std::array<std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment>,6> attachments_;
    std::array<juce::ToggleButton,3> characters_,toggles_;
    std::array<std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment>,3> flagAttachments_;
    juce::TextButton previous_,preset_,next_;int headerHeight_=52;
};
inline juce::AudioProcessorEditor* Processor::createEditor(){return new Editor(*this);}
} // namespace APEX::Preamp

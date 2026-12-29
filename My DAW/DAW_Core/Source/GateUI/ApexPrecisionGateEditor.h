#pragma once
#include "../UICore/VisualRepaint.h"
#include <JuceHeader.h>
#include "../BubblegumKnobCore/NativeParameterSlider.h"
#include "../GateCore/ApexPrecisionGateProcessor.h"
#include "../PluginHostCore/ApexInstrumentEffectLook.h"
#include "../UICore/ApexPresentationClock.h"
#include <array>

namespace APEX::Gate {

// One-way observation of the existing detector and applied gain. The audio
// thread publishes numbers only; all history, smoothing and drawing live here.
class History final : public juce::Component,
                      private DAW::ApexPresentationClock::TickReceiver {
public:
    explicit History(Processor& p,const SpaceUI::InstrumentEffectLook& look):processor_(p),skin(look) {
        setViewportIgnoreDragFlag(true);
        levels_.fill(-80.0f);
        DAW::ApexPresentationClock::instance().addReceiver(this);
    }
    ~History() override {
        finishGesture();
        DAW::ApexPresentationClock::instance().removeReceiver(this);
    }
    void setPresentationActive(bool active) {
        if(active==active_)return;
        active_=active;
        auto& clock=DAW::ApexPresentationClock::instance();
        if(active){
            lastSequence_=processor_.getMeterSnapshot().sequence;
            levels_.fill(-80.0f);next_=0;elapsed_=0;detector_=-80;reduction_=0;idleSeconds_=1;
            running_=open_=false;
            clock.requestContinuousUpdate(this);
        }
        else {finishGesture();clock.releaseContinuousUpdate(this);}
    }
    juce::Rectangle<float> plotBounds() const {
        return getLocalBounds().toFloat().reduced(12,10).withTrimmedTop(46).withTrimmedLeft(28).withTrimmedBottom(16);
    }
    float thresholdY() const {
        return yForDb(processor_.getParameterState().getRawParameterValue("threshold")->load());
    }
    void advance(double seconds) {
        const auto meter=processor_.getMeterSnapshot();
        const float dt=(float)juce::jlimit(0.001,0.1,seconds);
        idleSeconds_=meter.sequence==lastSequence_?idleSeconds_+dt:0;
        lastSequence_=meter.sequence;
        const bool running=idleSeconds_<0.2f;
        const float target=running?juce::Decibels::gainToDecibels(meter.detector,-80.0f):-80.0f;
        const float reduction=running?-juce::Decibels::gainToDecibels(meter.gain,-100.0f):0;
        detector_+=(target-detector_)*(1-std::exp(-dt/(target>detector_?0.025f:0.18f)));
        reduction_+=(reduction-reduction_)*(1-std::exp(-dt/0.05f));
        running_=running;open_=meter.open;
        elapsed_+=dt;
        while(elapsed_>=kHistoryStep){elapsed_-=kHistoryStep;levels_[(size_t)next_]=detector_;next_=(next_+1)%kHistorySize;}
        if (paintClock_.due()) repaint();
    }
    float displayedDetectorDb() const noexcept {return detector_;}
    float displayedReductionDb() const noexcept {return reduction_;}
    bool isPresentationActive() const noexcept {return active_;}
    void paint(juce::Graphics& g) override {
        using namespace APEX::SpaceUI;
        skin.screen(g,getLocalBounds());
        const auto plot=plotBounds();
        const juce::Colour thresholdInk(0xffffca8a);
        if(plot.getWidth()<1 || plot.getHeight()<1)return;
        auto title=getLocalBounds().reduced(12,9);
        auto heading=title.removeFromTop(15);
        auto stateArea=heading.removeFromRight(60);
        text(g,"SIDECHAIN DETECTOR",heading,10,skin.paper.withAlpha(.8f));
        const auto state=!running_?"IDLE":open_?"OPEN":"CLOSED";
        text(g,state,stateArea,11,!running_?skin.paper.withAlpha(.8f):open_?juce::Colour(0xff58e7c4):skin.trace,juce::Justification::centredRight);
        auto readouts=title.removeFromTop(24);
        text(g,juce::String(detector_,1)+" dB",readouts.removeFromLeft(readouts.getWidth()/2),12,skin.trace);
        text(g,"GR "+juce::String(reduction_,1)+" dB",readouts,12,skin.paper,juce::Justification::centredRight);
        for(int db=0;db>=-80;db-=getHeight()<150?40:20){
            const float y=yForDb((float)db);
            g.setColour(skin.paper.withAlpha(.16f));g.drawLine(plot.getX(),y,plot.getRight(),y,.6f);
            text(g,juce::String(db),{8,juce::roundToInt(y)-7,26,14},9,skin.paper.withAlpha(.8f));
        }
        g.saveState();g.reduceClipRegion(plot.toNearestInt());
#if defined(APEX_LITE) && APEX_LITE
        juce::Path line;
#else
        juce::Path line,fill;
#endif
        const float step=plot.getWidth()/(kHistorySize-1);
        for(int i=0;i<kHistorySize;++i){
            const float x=plot.getX()+(i-elapsed_/kHistoryStep)*step;
            const float y=yForDb(levels_[(size_t)((next_+i)%kHistorySize)]);
#if defined(APEX_LITE) && APEX_LITE
            if(i==0)line.startNewSubPath(x,y);else line.lineTo(x,y);
#else
            if(i==0){line.startNewSubPath(x,y);fill.startNewSubPath(x,plot.getBottom());fill.lineTo(x,y);}
            else {line.lineTo(x,y);fill.lineTo(x,y);}
#endif
        }
        line.lineTo(plot.getRight(),yForDb(detector_));
#if !defined(APEX_LITE) || !APEX_LITE
        fill.lineTo(plot.getRight(),yForDb(detector_));fill.lineTo(plot.getRight(),plot.getBottom());fill.closeSubPath();
        g.setGradientFill(juce::ColourGradient(skin.trace.withAlpha(.22f),plot.getTopLeft(),skin.trace.withAlpha(.015f),plot.getBottomLeft(),false));
        g.fillPath(fill);
#endif
        g.setColour(skin.trace);g.strokePath(line,juce::PathStrokeType(1.7f));
        const float y=thresholdY();
        g.setColour(thresholdInk);g.drawLine(plot.getX(),y,plot.getRight(),y,1.4f);
        g.restoreState();
        text(g,"THR "+juce::String(processor_.getParameterState().getRawParameterValue("threshold")->load(),1)+" dB",
            {juce::roundToInt(plot.getRight())-114,juce::roundToInt(juce::jlimit(plot.getY()+2,plot.getBottom()-17,thresholdY()-18)),110,16},
            10,thresholdInk,juce::Justification::centredRight);
        text(g,"6.4 s",{juce::roundToInt(plot.getX()),getHeight()-22,70,16},9,skin.paper.withAlpha(.8f));
    }
    void mouseDown(const juce::MouseEvent& e) override {
        if(!plotBounds().expanded(0,12).contains(e.position) || std::abs(e.position.y-thresholdY())>18)return;
        dragging_=true;origin_=e.position.y;startDb_=processor_.getParameterState().getRawParameterValue("threshold")->load();
    }
    void mouseDrag(const juce::MouseEvent& e) override {
        if(!dragging_ || std::abs(e.position.y-origin_)<1)return;
        auto* param=processor_.getParameterState().getParameter("threshold");
        if(!gesture_){param->beginChangeGesture();gesture_=true;}
        const float db=juce::jlimit(-80.0f,0.0f,startDb_+(origin_-e.position.y)*80.0f/juce::jmax(1.0f,plotBounds().getHeight()));
        param->setValueNotifyingHost(param->convertTo0to1(db));repaint();
    }
    void mouseUp(const juce::MouseEvent&) override {finishGesture();}
private:
    void finishGesture(){if(gesture_)processor_.getParameterState().getParameter("threshold")->endChangeGesture();gesture_=false;dragging_=false;}
    float yForDb(float db) const {const auto r=plotBounds();return r.getBottom()-juce::jlimit(0.0f,1.0f,(db+80)/80)*r.getHeight();}
    DAW::graphics::VisualRepaint paintClock_;
    void onPresentationTick(double seconds) override {if(isShowing())advance(seconds);}
    static constexpr int kHistorySize=160;
    static constexpr float kHistoryStep=.04f;
    Processor& processor_;
    const SpaceUI::InstrumentEffectLook& skin;
    std::array<float,kHistorySize> levels_{};
    int next_=0;uint32_t lastSequence_=0;
    float elapsed_=0,detector_=-80,reduction_=0,idleSeconds_=1,origin_=0,startDb_=0;
    bool active_=false,running_=false,open_=false,dragging_=false,gesture_=false;
};

class Editor final : public juce::AudioProcessorEditor, private juce::Timer,
                     private juce::ComponentMovementWatcher {
public:
    explicit Editor(Processor& p):juce::AudioProcessorEditor(&p),juce::ComponentMovementWatcher(this),
                                  processor_(p),history_(p,skin_) {
        setOpaque(true);setLookAndFeel(&skin_);
        addAndMakeVisible(content_);
        content_.addAndMakeVisible(history_);
        for(int i=0;i<9;++i){
            auto& knob=knobs_[(size_t)i];
            knob.setName(labels_[i]);knob.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
            skin_.prepareDial(knob);knob.setViewportIgnoreDragFlag(true);
            knob.setTextBoxStyle(juce::Slider::TextBoxBelow,false,100,24);
            content_.addAndMakeVisible(knob);
            attachments_[(size_t)i]=std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment>(p.getParameterState(),ids_[i],knob);
            knob.textFromValueFunction=[i](double v){
                if(i==2)return juce::String(v,1)+":1";
                if(i>=7)return v>=1000?juce::String(v/1000,2)+" kHz":juce::String(v,0)+" Hz";
                return juce::String(v,v<10?2:1)+(i>=3 && i<=5?" ms":" dB");
            };
            knob.valueFromTextFunction=[](const juce::String& value){return value.getDoubleValue()*(value.containsIgnoreCase("khz")?1000:1);};
            knob.setDoubleClickReturnValue(true,p.getParameterState().getParameter(ids_[i])->convertFrom0to1(p.getParameterState().getParameter(ids_[i])->getDefaultValue()));
            if(i==3)knob.setSkewFactorFromMidPoint(10);
            if(i==4)knob.setSkewFactorFromMidPoint(50);
            if(i==5)knob.setSkewFactorFromMidPoint(200);
            if(i>=7)knob.setSkewFactorFromMidPoint(1000);
            knob.updateText();
        }
        for(auto* button:{&preset_,&previous_,&next_})content_.addAndMakeVisible(button);
        preset_.setButtonText(p.getProgramName(p.getCurrentProgram()));
        preset_.onClick=[this]{
            std::vector<DAW::UI::ApexSelectionSheet::Choice> rows;
            for(int i=0;i<processor_.getNumPrograms();++i)rows.push_back({i+1,processor_.getProgramName(i),i>0 && i<4?"Pro-G / supported":"APEX",true});
            juce::Component::SafePointer<Editor> safe(this);
            DAW::UI::ApexSelectionSheet::show(preset_,"Precision G presets",std::move(rows),
                [safe](int id){if(safe && id>0)safe->choosePreset(id-1);},processor_.getCurrentProgram()+1);
        };
        previous_.setButtonText("<");next_.setButtonText(">");
        previous_.onClick=[this]{choosePreset((processor_.getCurrentProgram()+processor_.getNumPrograms()-1)%processor_.getNumPrograms());};
        next_.onClick=[this]{choosePreset((processor_.getCurrentProgram()+1)%processor_.getNumPrograms());};
        setResizable(true,false);setResizeLimits(300,260,2560,1800);setSize(1080,620);
        updatePresetCaption();
    }
    ~Editor() override {
        for (auto& dial : knobs_) dial.finishTouch();
        stopTimer();history_.setPresentationActive(false);setLookAndFeel(nullptr);
    }
    void choosePreset(int index){
        if(index<0 || index>=processor_.getNumPrograms())return;
        for(auto* id:ids_)processor_.getParameterState().getParameter(id)->beginChangeGesture();
        processor_.setCurrentProgram(index);
        for(auto* id:ids_)processor_.getParameterState().getParameter(id)->endChangeGesture();
        updatePresetCaption();history_.repaint();
    }
    juce::Slider* getControl(int index){return index>=0 && index<9?&knobs_[(size_t)index]:nullptr;}
    History& getHistory() noexcept {return history_;}
    juce::Component& getContent() noexcept {return content_;}
    const juce::String getPresetCaption() const {return preset_.getButtonText();}
    void paint(juce::Graphics& g) override {g.fillAll(skin_.chassis());}
    void resized() override {
        const int w=getWidth(),h=getHeight();
        content_.setBounds(getLocalBounds());
        const bool narrow=w<600,shortView=!narrow && h<480;
        const bool compact=h<620;
        headerHeight_=shortView?32:(compact?38:52);
        const int margin=compact?8:12;
        const int presetHeight=h<400?34:40;
        const int presetY=headerHeight_+4;
        previous_.setBounds(margin,presetY,44,presetHeight);
        next_.setBounds(w-margin-44,presetY,44,presetHeight);
        preset_.setBounds(margin+50,presetY,w-2*margin-100,presetHeight);
        const int top=presetY+presetHeight+8;
        const int available=juce::jmax(1,h-top-margin);
        juce::Rectangle<int> controls;
        int columns=3;
        if(shortView){
            const int plotW=juce::jlimit(190,340,w/3);
            history_.setBounds(margin,top,plotW,available);
            controls={margin+plotW+8,top,w-plotW-2*margin-8,available};
        }else{
            columns=w>=900?9:3;
            const int gap=8;
            // Fit the actual host height. The graph yields space before the
            // control grid; no virtual canvas, scrollbar or translated origin.
            const int minimumRow=compact?80:102;
            const int preferredGraph=juce::roundToInt(available*.32f);
            const int graphHeight=columns==9?juce::jmax(60,available-145-gap)
                :juce::jlimit(juce::jmin(90,available/4),220,
                    juce::jmin(preferredGraph,juce::jmax(1,available-3*minimumRow-gap)));
            history_.setBounds(margin,top,w-margin*2,graphHeight);
            controls={margin,history_.getBottom()+gap,w-margin*2,
                juce::jmax(1,h-margin-history_.getBottom()-gap)};
        }
        const int rows=(9+columns-1)/columns;
        for(int i=0;i<9;++i){
            const int col=i%columns,row=i/columns;
            const int x=controls.getX()+controls.getWidth()*col/columns;
            const int right=controls.getX()+controls.getWidth()*(col+1)/columns;
            const int y=controls.getY()+controls.getHeight()*row/rows;
            const int bottom=controls.getY()+controls.getHeight()*(row+1)/rows;
            const bool sideValue=shortView || bottom-y<88;
            const int labelHeight=bottom-y<70?14:20;
            knobs_[(size_t)i].setBounds(x+2,y+labelHeight,right-x-4,juce::jmax(1,bottom-y-labelHeight-2));
            knobs_[(size_t)i].setTextBoxStyle(sideValue?juce::Slider::TextBoxRight:juce::Slider::TextBoxBelow,false,
                sideValue?juce::jmin(70,(right-x)/2):juce::jmin(100,right-x-6),22);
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
        history_.setPresentationActive(showing);
        if(showing){updatePresetCaption();startTimerHz(20);}
        else stopTimer();
    }
    class Content final : public juce::Component {
    public:
        explicit Content(Editor& editor):editor_(editor){}
        void paint(juce::Graphics& g) override {
            using namespace APEX::SpaceUI;
            editor_.skin_.heading(g,{0,0,getWidth(),editor_.headerHeight_},"Precision G");
            for(int i=0;i<9;++i)editor_.skin_.caption(g,editor_.knobs_[(size_t)i],labels_[i]);
        }
    private:Editor& editor_;
    };
    void updatePresetCaption(){
        const int program=processor_.getCurrentProgram();
        const bool modified=!processor_.matchesProgram(program);
        if(program==captionProgram_ && modified==captionModified_)return;
        captionProgram_=program;
        captionModified_=modified;
        auto caption=processor_.getProgramName(program);
        if(modified)caption+=" *";
        caption+="  "+juce::String::charToString(0x2304);
        if(preset_.getButtonText()!=caption)preset_.setButtonText(caption);
    }
    void timerCallback() override {updatePresetCaption();}
    inline static constexpr const char* ids_[9]={"threshold","range","ratio","attack","hold","release","hysteresis","hp","lp"};
    inline static constexpr const char* labels_[9]={"THRESHOLD","RANGE","RATIO","ATTACK","HOLD","RELEASE","HYSTERESIS","DETECTOR HP","DETECTOR LP"};
    Processor& processor_;
    SpaceUI::InstrumentEffectLook skin_{SpaceUI::gateFinish};
    Content content_{*this};
    History history_;
    std::array<DAW::NativeParameterSlider,9> knobs_;
    std::array<std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment>,9> attachments_;
    juce::TextButton preset_,previous_,next_;
    int captionProgram_=-1;
    bool captionModified_=false;
    int headerHeight_=52;
};
inline juce::AudioProcessorEditor* Processor::createEditor(){return new Editor(*this);}
} // namespace APEX::Gate

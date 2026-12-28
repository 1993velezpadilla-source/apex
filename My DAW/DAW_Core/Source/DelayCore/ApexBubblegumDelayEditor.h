#pragma once
#include <JuceHeader.h>
#include "../BubblegumKnobCore/NativeParameterSlider.h"
#include "../AnalysisCore/ApexResponsePreview.h"
#include "ApexBubblegumDelayProcessor.h"
#include "../PluginHostCore/ApexInstrumentEffectLook.h"
#include <array>
#include <cmath>

namespace APEX::Delay
{
using DelayLookAndFeel = APEX::SpaceUI::InstrumentEffectLook;
class Editor final : public juce::AudioProcessorEditor, private juce::Timer
{
public:
    explicit Editor(Processor& p):juce::AudioProcessorEditor(&p),processor_(p)
    {
        setOpaque(true);
        setLookAndFeel(&skin_);
        // Text boxes provide permanent exact values and touchscreen entry.
        makeKnob(0,TimeMs,1,3500,375,1," ms");
        makeKnob(1,Feedback,0,200,45,0.1," %");
        makeKnob(2,ModDepth,0,100,0,0.1," %");
        makeKnob(3,ModRate,0.1,12,0.4,0.01," Hz");
        makeKnob(4,HiPass,20,20000,20,1," Hz");
        makeKnob(5,LowPass,20,20000,20000,1," Hz");
        makeKnob(6,Mix,0,100,35,0.1," %");
        makeKnob(7,OutputDb,-18,18,0,0.1," dB");
        makeKnob(8,ManualBpm,30,300,120,0.1," BPM");

        sync_.setName("Timing source");note_.setName("Note division");colour_.setName("Delay character");
        sync_.addItemList({"MS","HOST","BPM"},1);
        sync_.setTooltip("Manual milliseconds / host tempo / manual BPM");
        addAndMakeVisible(sync_);
        sync_.onChange=[this]{setChoice(SyncMode,sync_.getSelectedId()-1);};

        note_.addItemList({"1/32T","1/32","1/16T","1/16","1/8T",
                           "1/8.","1/8","1/4T","1/4","1/4.",
                           "1/2","1 Bar","2 Bars"},1);
        note_.setTooltip("Musical note division for host and manual tempo sync");
        addAndMakeVisible(note_);
        note_.onChange=[this]{setChoice(Note,note_.getSelectedId()-1);};

        colour_.addItemList({"CLEAN","TAPE I","TAPE II","DARK","HOT"},1);
        colour_.setTooltip("Clean or APEX tape, dark and hot characters");
        addAndMakeVisible(colour_);
        colour_.onChange=[this]{setChoice(Analog,colour_.getSelectedId()-1);};

        makeToggle(0,PingPong,"PING PONG");
        makeToggle(1,LoFi,"LO-FI");
        makeToggle(2,PhaseLeft,"PHASE L");
        makeToggle(3,PhaseRight,"PHASE R");
        makeToggle(4,Bypass,"BYPASS");
        tap_.setButtonText("TAP TEMPO");
        tap_.setTooltip("Tap at least twice to set manual tempo (quarter-note BPM)");
        tap_.onClick=[this]
        {
            const double now=juce::Time::getMillisecondCounterHiRes();
            if(lastTap_>0 && now-lastTap_>=150 && now-lastTap_<=2000)
            {
                const double bpm=juce::jlimit(30.0,300.0,60000.0/(now-lastTap_));
                setChoice(ManualBpm,static_cast<float>(bpm));
                setChoice(Note,8.0f);
                setChoice(SyncMode,2.0f);
                lastTap_=now;
            }
            else lastTap_=now;
        };
        addAndMakeVisible(tap_);
        readout_.setName("ACTIVE CONTROL VALUE");
        readout_.setJustificationType(juce::Justification::centred);
        readout_.setInterceptsMouseClicks(false,false);
        readout_.setColour(juce::Label::textColourId,juce::Colour(0xfffbdaf5));
        readout_.setFont(juce::Font(juce::FontOptions(19.0f,juce::Font::bold)));
        addAndMakeVisible(readout_);
        readout_.setVisible(false);
        setResizable(true,true);
        setResizeLimits(320,300,2560,1600);
        setSize(1000,560);
        syncFromParameters();
        startTimerHz(20);
    }
    ~Editor() override {
        for (auto& dial : knobs_) dial.finishTouch();
        stopTimer(); setLookAndFeel(nullptr);
    }

    void paint(juce::Graphics& g) override
    {
        using namespace APEX::SpaceUI;
        skin_.heading(g,{0,0,getWidth(),48},"Bubblegum Delay");
        skin_.screen(g,visual_);
        const auto ms=processor_.getEffectiveDelayMsForDisplay();
        auto a=visual_.reduced(12,5);
        auto left=a.removeFromLeft(std::min(170,a.getWidth()*2/3));
        if(visual_.getHeight()>=58)text(g,"ECHO TIME",left.removeFromTop(14),9,skin_.paper.withAlpha(.78f));
        text(g,juce::String(ms,1)+" ms",left.removeFromTop(30),visual_.getHeight()<58?19.f:25.f);
        if(left.getHeight()>=14)
        {
            const auto source=processor_.getParameterAt(SyncMode).getUnits();
            const double bpm=source==2?processor_.getParameterAt(ManualBpm).getUnits()
                                      :processor_.getHostTempoForDisplay();
            text(g,source==0?juce::String("Free time"):juce::String(bpm,1)+" BPM",left.withHeight(14),10,skin_.paper.withAlpha(.78f));
        }
        if (a.getHeight() >= 40) {
            auto caption = a.removeFromTop(14);
            text(g,"STEREO ECHO RESPONSE",caption,9,skin_.paper.withAlpha(.78f));
        }
        if (response.seconds > 0 && a.getHeight() >= 36)
            text(g,juce::String(response.seconds,1)+" s",a.removeFromBottom(12),9,skin_.paper.withAlpha(.78f),juce::Justification::centredRight);
        Analysis::ResponsePreview::draw(g,a.toFloat(),response,skin_.trace,skin_.paper);
        static constexpr const char* labels[]{"TIME","FEEDBACK","MOD DEPTH","MOD RATE",
            "HIGH PASS","LOW PASS","MIX","OUTPUT","BPM"};
        for(int i=0;i<9;++i)skin_.caption(g,knobs_[i],labels[i]);
    }
    void resized() override
    {
        const bool portrait=getWidth()<580;
        auto area=getLocalBounds().reduced(10,0);area.removeFromTop(52);
        const int rows=portrait?3:2;
        const int toggleRows=portrait?2:1;
        const int hero=juce::jlimit(40,120,area.getHeight()-50-rows*82-toggleRows*44-22);
        if(!portrait && getHeight()<380)
        {
            // Integrate the timing display into the wide header so the host's
            // own toolbar never forces the parameter hit areas to shrink.
            visual_={350,3,std::max(1,getWidth()-436),40};
        }
        else {visual_=area.removeFromTop(hero);area.removeFromTop(5);}
        auto selectors=area.removeFromTop(44);
        const int cw=selectors.getWidth()/3;
        sync_.setBounds(selectors.removeFromLeft(cw).reduced(2,0));
        note_.setBounds(selectors.removeFromLeft(cw).reduced(2,0));
        colour_.setBounds(selectors.reduced(2,0));area.removeFromTop(6);
        area.removeFromBottom(6);
        auto footer=area.removeFromBottom(toggleRows*44);area.removeFromBottom(5);
        bank_=area;
        constexpr std::array<int,9> vertical{{0,1,6,4,5,7,2,3,8}};
        constexpr std::array<int,9> horizontal{{0,1,6,7,8,4,5,2,3}};
        APEX::SpaceUI::layoutDials(knobs_,bank_.reduced(4,3),portrait?3:5,portrait?vertical:horizontal);
        const int cols=portrait?3:6;
        for(int i=0;i<6;++i)
        {
            auto box=juce::Rectangle<int>(footer.getX()+footer.getWidth()*(i%cols)/cols,
                footer.getY()+(i/cols)*44,footer.getWidth()*((i%cols)+1)/cols-footer.getWidth()*(i%cols)/cols,44).reduced(2,0);
            if(!i)tap_.setBounds(box);else toggles_[i-1].setBounds(box);
        }
        // Keep the exact value inside its own dial rather than covering others.
        readout_.setBounds({});readout_.setVisible(false);
    }

private:
    void makeKnob(int slot,int parameter,double low,double high,double initial,
                  double step,const char* unit)
    {
        auto& s=knobs_[slot]; auto& p=processor_.getParameterAt(parameter);
        s.setName(p.getName(128));
        s.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
        s.setTextBoxStyle(juce::Slider::TextBoxBelow,false,100,24);
        s.setColour(juce::Slider::textBoxTextColourId,juce::Colour(0xffedf6ff));
        s.setColour(juce::Slider::textBoxBackgroundColourId,juce::Colour(0xff0a1526));
        s.setColour(juce::Slider::textBoxOutlineColourId,juce::Colour(0xff467fac));
        s.setColour(juce::Slider::textBoxHighlightColourId,juce::Colour(0xff315d78));
        s.setRange(low,high,step);
        s.setValue(initial,juce::dontSendNotification);
        s.setTextValueSuffix(unit);
        s.setTooltip(p.getName(128));
        s.onDragStart=[this,slot,parameter]
        {
            // H-Delay-style workflow: while HOST sync is active, the BPM
            // dial displays project BPM. Touching it takes control and
            // switches to manual BPM, never silently edits an inaudible value.
            if(slot==8 && syncModeForKnob_==1)
            {
                setChoice(ManualBpm,static_cast<float>(
                    juce::jlimit(30.0,300.0,processor_.getHostTempoForDisplay())));
                setChoice(SyncMode,2.0f);
            }
            dragging_[slot]=true;
            const int target=(slot==0 && syncModeForKnob_!=0)?Note:parameter;
            dragTarget_[slot]=target;
            processor_.getParameterAt(target).beginChangeGesture();
            showValue(target);
        };
        s.onDragEnd=[this,slot]
        {
            processor_.getParameterAt(dragTarget_[slot]).endChangeGesture();
            dragging_[slot]=false;
            hideReadoutAfter_=juce::Time::getMillisecondCounterHiRes()+1500.0;
        };
        s.onValueChange=[this,slot,parameter]
        {
            if(updating_) return;
            if(slot==8 && processor_.getParameterAt(SyncMode).getUnits()==1.0f)
                setChoice(SyncMode,2.0f);
            // The large delay dial must actually change the audible delay in
            // factory HOST mode: control rhythmic division while synced and
            // exact milliseconds only in MS mode. Gesture ID is stable for
            // the entire drag, even if transport/UI sync changes in flight.
            const int target=dragging_[slot]?dragTarget_[slot]:
                ((slot==0 && syncModeForKnob_!=0)?Note:parameter);
            auto& p=processor_.getParameterAt(target);
            const bool needGesture=!dragging_[slot];
            if(needGesture) p.beginChangeGesture();
            p.setValueNotifyingHost(p.toNormalised(
                static_cast<float>(knobs_[slot].getValue())));
            if(needGesture) p.endChangeGesture();
            showValue(target);
        };
        skin_.prepareDial(s);
        s.setDoubleClickReturnValue(true,p.getUnits());
        addAndMakeVisible(s);
    }
    void makeToggle(int slot,int parameter,const char* label)
    {
        auto& b=toggles_[slot];
        b.setButtonText(label);
        b.setTooltip(label);
        b.onClick=[this,slot,parameter]
        {
            if(updating_)return;
            setChoice(parameter,toggles_[slot].getToggleState()?1.0f:0.0f);
        };
        addAndMakeVisible(b);
    }
    void setChoice(int index,float units)
    {
        if(updating_)return;
        auto& p=processor_.getParameterAt(index);
        p.beginChangeGesture();
        p.setValueNotifyingHost(p.toNormalised(units));
        p.endChangeGesture();
        showValue(index);
    }
    static juce::String divisionName(int index)
    {
        static const char* labels[]={
            "1/32T","1/32","1/16T","1/16","1/8T","1/8.",
            "1/8","1/4T","1/4","1/4.","1/2","1 BAR","2 BARS"
        };
        return labels[juce::jlimit(0,12,index)];
    }
    void showValue(int index)
    {
        const auto& p=processor_.getParameterAt(index);
        const auto value=index==Note
            ? divisionName(static_cast<int>(std::lround(p.getUnits())))
            : p.getText(p.getValue(),128);
        readout_.setVisible(false);
        readout_.setText(p.getName(128).toUpperCase()+": "+value,
                         juce::dontSendNotification);
        // Update choices immediately after a dial or tap changes the source.
        // Leave the live dial ranges alone until their captured gesture ends.
        sync_.setSelectedId(int(processor_.getParameterAt(SyncMode).getUnits())+1,juce::dontSendNotification);
        note_.setSelectedId(int(processor_.getParameterAt(Note).getUnits())+1,juce::dontSendNotification);
        colour_.setSelectedId(int(processor_.getParameterAt(Analog).getUnits())+1,juce::dontSendNotification);
        repaint(visual_);
        hideReadoutAfter_=juce::Time::getMillisecondCounterHiRes()+1600.0;
    }
    void syncFromParameters()
    {
        updating_=true;
        const int selectedSync=static_cast<int>(
            processor_.getParameterAt(SyncMode).getUnits());
        // Do not switch slider ranges mid-drag: that would change the
        // automatable target before a JUCE gesture has ended.
        if(!dragging_[0] && selectedSync!=syncModeForKnob_)
        {
            syncModeForKnob_=selectedSync;
            if(selectedSync!=0)
            {
                knobs_[0].setRange(0.0,12.0,1.0);
                knobs_[0].setDoubleClickReturnValue(true,5);
                knobs_[0].setTextValueSuffix({});
                knobs_[0].setName("SYNC DIVISION");
                knobs_[0].setTooltip("Tempo-synced subdivision: turn the delay dial");
                knobs_[0].textFromValueFunction=[](double value)
                {
                    return divisionName(static_cast<int>(std::lround(value)));
                };
                knobs_[0].valueFromTextFunction=[](const juce::String& value)
                {
                    for(int i=0;i<13;++i)
                        if(value.trim().equalsIgnoreCase(divisionName(i)))
                            return static_cast<double>(i);
                    return value.getDoubleValue();
                };
            }
            else
            {
                knobs_[0].setRange(1.0,3500.0,1.0);
                knobs_[0].setDoubleClickReturnValue(true,375);
                knobs_[0].setTextValueSuffix(" ms");
                knobs_[0].setName("DELAY (MS)");
                knobs_[0].setTooltip("Delay duration in milliseconds");
                knobs_[0].textFromValueFunction={};
                knobs_[0].valueFromTextFunction={};
            }
        }
        constexpr int which[]={TimeMs,Feedback,ModDepth,ModRate,HiPass,LowPass,
                               Mix,OutputDb,ManualBpm};
        for(int i=0;i<9;++i)
            if(!dragging_[i])
            {
                const double display=(i==8 && selectedSync==1)
                    ?juce::jlimit(30.0,300.0,processor_.getHostTempoForDisplay())
                    :processor_.getParameterAt(
                        i==0 && selectedSync!=0?Note:which[i]).getUnits();
                knobs_[i].setValue(display,juce::dontSendNotification);
            }
        knobs_[8].setTooltip(selectedSync==1
            ?"Project BPM (auto-synced); move to switch to manual BPM"
            :"Manual BPM for custom tempo");
        sync_.setSelectedId(static_cast<int>(processor_.getParameterAt(SyncMode).getUnits())+1,
                            juce::dontSendNotification);
        note_.setSelectedId(static_cast<int>(processor_.getParameterAt(Note).getUnits())+1,
                            juce::dontSendNotification);
        colour_.setSelectedId(static_cast<int>(processor_.getParameterAt(Analog).getUnits())+1,
                              juce::dontSendNotification);
        constexpr int toggleIds[]={PingPong,LoFi,PhaseLeft,PhaseRight,Bypass};
        for(int i=0;i<5;++i)
            toggles_[i].setToggleState(
                processor_.getParameterAt(toggleIds[i]).getUnits()>0.5f,
                juce::dontSendNotification);
        updating_=false;
    }
    void timerCallback() override
    {
        // Detached editors can still render host previews and follow automation.
        if (getParentComponent() != nullptr && !isShowing()) return;
        syncFromParameters();
        const double bpm=processor_.getHostTempoForDisplay();
        std::array<float,ParameterCount> values{};
        for(int i=0;i<ParameterCount;++i) values[i]=processor_.getParameterAt(i).getValue();
       #if defined(APEX_LITE) && APEX_LITE
        // Host tempo does not drive millisecond or manual-BPM delays.
        // A sync change is also captured in values, even at constant BPM.
        const bool tempoChanged=bpm!=lastBpm && processor_.getParameterAt(SyncMode).getUnits()==1.0f;
       #else
        const bool tempoChanged=bpm!=lastBpm;
       #endif
        // All 17 normalised values can be zero on the first tick.
        if(lastBpm<0 || values!=lastValues || tempoChanged) {
            lastValues=values; lastBpm=bpm;
            const auto settings=processor_.readSettings();
            const double ms=processor_.getEffectiveDelayMsForDisplay();
            const double seconds=ms<=750 ? 3. : ms<=3000 ? 12. : ms<=8000 ? 32. : 64.;
            preview.request([settings,bpm,seconds](auto& frame,const auto& cancel) {
                Engine engine;
                engine.prepare(Analysis::ResponsePreview::rate);
                engine.setHostTempo(bpm); engine.setSettings(settings); engine.reset();
                Analysis::ResponsePreview::measure(frame,seconds,[&](float* l,float* r,int n){ engine.process(l,r,n); },cancel);
            });
            repaint(visual_);
        }
        if(preview.take(response)) repaint(visual_);
        if(juce::Time::getMillisecondCounterHiRes()>hideReadoutAfter_)
        {
            readout_.setText({},juce::dontSendNotification);
            readout_.setVisible(false);
        }
    }
    Processor& processor_;
    DelayLookAndFeel skin_{APEX::SpaceUI::delayFinish};
    std::array<DAW::NativeParameterSlider,9> knobs_;
    std::array<bool,9> dragging_ {};
    std::array<int,9> dragTarget_ {};
    // -1 forces first construction to select a real source for the knob.
    int syncModeForKnob_=-1;
    std::array<juce::ToggleButton,5> toggles_;
    APEX::SpaceUI::Choice sync_,note_,colour_;
    juce::TextButton tap_;
    juce::Label readout_;
    juce::Rectangle<int> visual_,bank_;
    Analysis::ResponsePreview preview;
    Analysis::ResponsePreview::Frame response;
    std::array<float,ParameterCount> lastValues{};
    double lastBpm=-1;
    bool updating_=false;
    double lastTap_=0,hideReadoutAfter_=0;
};
inline juce::AudioProcessorEditor* Processor::createEditor() {return new Editor(*this);}
} // namespace APEX::Delay

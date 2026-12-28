#pragma once
#include "../UICore/VisualRepaint.h"
#include "../UICore/ApexInstrumentSkin.h"
namespace APEX::Restoration {
class Editor final : public juce::AudioProcessorEditor,private juce::Timer {

public:
    explicit Editor(Processor& p):AudioProcessorEditor(&p),proc(p),skin(juce::Colour(p.design.accent)),
        amountBind(p.state,"amount",amount),trimBind(p.state,"trim",trim),diffBind(p.state,"difference",diff),bypassBind(p.state,"bypass",bypass) {
        setOpaque(true);setLookAndFeel(&skin);
        amount.setName(p.design.action);amount.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
        amount.setTextBoxStyle(juce::Slider::NoTextBox,false,0,0);
        trim.setName("Output gain");trim.setSliderStyle(juce::Slider::LinearHorizontal);
        trim.setColour(juce::Slider::textBoxTextColourId,juce::Colours::white);
        trim.setColour(juce::Slider::textBoxBackgroundColourId,skin.displayInk());
        trim.setColour(juce::Slider::textBoxOutlineColourId,skin.displayInk());
        trim.setTextBoxStyle(juce::Slider::TextBoxRight,false,69,22);trim.setNumDecimalPlacesToDisplay(1);trim.setTextValueSuffix(" dB");
        diff.setButtonText(p.design.mode==Mode::Peak?"Hear repair":"Hear removed");bypass.setButtonText("Bypass");
        for(juce::Component* c:std::array<juce::Component*,4>{&amount,&trim,&diff,&bypass}) addAndMakeVisible(c);
        setResizable(true,false);setResizeLimits(300,280,1600,1200);setSize(640,380);startTimerHz(22);
    }
    ~Editor() override {stopTimer();setLookAndFeel(nullptr);}
    void resized() override {
        auto r=getLocalBounds().reduced(getWidth()<400?12:20,10);
        header=r.removeFromTop(48);r.removeFromTop(5);
        auto actions=r.removeFromBottom(44);bypass.setBounds(actions.removeFromRight(90));diff.setBounds(actions.removeFromLeft(135));
        auto gain=r.removeFromBottom(44);gainLabel=gain.removeFromLeft(54);trim.setBounds(gain);
        r.removeFromBottom(4);
        if(getWidth()<430 && getHeight()>=370) {
            dialBox=r.removeFromTop(juce::jlimit(115,200,r.getHeight()/2));r.removeFromTop(4);
        } else {
            dialBox=r.removeFromLeft(juce::jlimit(94,240,r.getWidth()*38/100));r.removeFromLeft(5);
        }
        screen=r;auto a=dialBox;knobLabel=a.removeFromBottom(23);amount.setBounds(a);
    }
    void paint(juce::Graphics& g) override {
#if defined(APEX_LITE) && APEX_LITE
        g.fillAll(LitePluginPaint::panel);
        auto h=header;
#else
        g.fillAll(juce::Colour(proc.design.paper));auto h=header;
#endif
        draw(g,"APEX",h.removeFromRight(54),15,skin.accent,true,juce::Justification::centredRight);
        draw(g,proc.design.name,h.removeFromTop(29),27,skin.ink,true);
        draw(g,proc.design.subtitle,h,13,skin.accent);
        draw(g,proc.design.action,knobLabel,14,skin.ink,true,juce::Justification::centred);
        draw(g,"Output",gainLabel,14,skin.ink);
#if defined(APEX_LITE) && APEX_LITE
        if(!g.clipRegionIntersects(screen)) return;
        LitePluginPaint::plate(g,screen.toFloat(),skin.displayInk());
#else
        g.setColour(skin.ink);g.fillRoundedRectangle(screen.toFloat(),9);
#endif
        auto a=screen.reduced(12,7);
        const auto bright=juce::Colour(proc.design.paper);
        draw(g,proc.design.mode==Mode::Peak?"Peak reconstruction":"Removed signal",a.removeFromTop(21),13,bright,true);
        auto footer=a.removeFromBottom(18);
        draw(g,"Output peak",footer,11,bright);
        const auto db=juce::Decibels::gainToDecibels(level,-90.f);
        draw(g,db<=-89.9f?"-inf dB":juce::String(db,1)+" dB",footer,12,bright,true,juce::Justification::centredRight);
        auto meter=a.removeFromBottom(4).toFloat();g.setColour(bright.withAlpha(.15f));g.fillRect(meter);
        g.setColour(db>0?juce::Colour(0xffff967c):bright);g.fillRect(meter.withWidth(meter.getWidth()*juce::jlimit(0.f,1.f,(db+60)/60)));
        a.reduce(0,5);
        if(a.isEmpty())return;
        for(int j=1;j<=3;++j) {
            g.setColour(bright.withAlpha(.1f));g.drawHorizontalLine(a.getY()+a.getHeight()*j/4,a.getX(),a.getRight());
        }
        juce::Path trace;
        for(size_t i=0;i<history.size();++i) {
            const float x=a.getX()+a.getWidth()*float(i)/(history.size()-1);
           #if defined(APEX_LITE) && APEX_LITE
            const float activity=history[(write+i)%history.size()];
           #else
            const float activity=juce::jlimit(0.f,1.f,(juce::Decibels::gainToDecibels(history[(write+i)%history.size()],-72.f)+72)/72);
           #endif
            const float y=a.getBottom()-1-activity*(a.getHeight()-2);
            if(i==0) trace.startNewSubPath(x,y);else trace.lineTo(x,y);
        }
        g.setColour(bright);g.strokePath(trace,juce::PathStrokeType(1.7f));
#if !defined(APEX_LITE) || !APEX_LITE
        trace.lineTo(a.getRight(),a.getBottom());trace.lineTo(a.getX(),a.getBottom());trace.closeSubPath();
        g.setColour(bright.withAlpha(.11f));g.fillPath(trace);
#endif
    }
private:
    static void draw(juce::Graphics& g,const juce::String& t,juce::Rectangle<int> r,float size,juce::Colour c,bool bold=false,
                     juce::Justification align=juce::Justification::centredLeft) {
#if defined(APEX_LITE) && APEX_LITE
        if(!g.clipRegionIntersects(r)) return;
#endif
        g.setColour(c);g.setFont(juce::FontOptions(size,bold?juce::Font::bold:juce::Font::plain));g.drawFittedText(t,r,align,1);
    }
    void timerCallback() override { if(isShowing()) sampleMeters(); }
public:
    void sampleMeters() {
        const float value=proc.change.exchange(0.f);
       #if defined(APEX_LITE) && APEX_LITE
        // Convert once on insertion. Zero-initialised history is the floor.
        history[write]=juce::jlimit(0.f,1.f,(juce::Decibels::gainToDecibels(value,-72.f)+72)/72);
       #else
        history[write]=value;
       #endif
        write=(write+1)%history.size();
        level=std::max(proc.peak.exchange(0.f),level*.80f);
        if(paintClock.due())repaint(screen);
    }
private:
    DAW::graphics::VisualRepaint paintClock;
    Processor& proc;APEX::UI::InstrumentSkin skin;
    juce::Slider amount,trim;juce::ToggleButton diff,bypass;
    juce::AudioProcessorValueTreeState::SliderAttachment amountBind,trimBind;
    juce::AudioProcessorValueTreeState::ButtonAttachment diffBind,bypassBind;
    juce::Rectangle<int> header,dialBox,screen,knobLabel,gainLabel;
    std::array<float,90> history{};size_t write=0;float level=0;
};
inline juce::AudioProcessorEditor* Processor::createEditor(){return new Editor(*this);}
}

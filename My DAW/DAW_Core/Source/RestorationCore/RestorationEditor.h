#pragma once
namespace APEX::Restoration {
class Editor final : public juce::AudioProcessorEditor,private juce::Timer {
    struct Skin final : juce::LookAndFeel_V4 {
        explicit Skin(juce::Colour c):accent(c) {
            setColour(juce::Slider::trackColourId,c);
            setColour(juce::Slider::thumbColourId,c);
            setColour(juce::Slider::backgroundColourId,juce::Colour(0xffc3c9c2));
            setColour(juce::Slider::textBoxTextColourId,ink);
            setColour(juce::Slider::textBoxOutlineColourId,juce::Colours::transparentBlack);
        }
        juce::Colour accent,ink{0xff1b2828};
        void drawRotarySlider(juce::Graphics& g,int x,int y,int w,int h,float value,float start,float end,juce::Slider&) override {
            const float r=juce::jmin(w,h)*.39f,cx=x+w*.5f,cy=y+h*.5f;
            for(int i=0;i<=32;++i) {
                const float angle=start+(end-start)*float(i)/32;
                auto point=[&](float radius){return juce::Point<float>(cx+radius*std::sin(angle),cy-radius*std::cos(angle));};
                g.setColour(i<=32*value?accent:ink.withAlpha(.22f));
                g.drawLine({point(r+4),point(r+((i%4)==0?10:7))},i%4==0?1.7f:1.f);
            }
            auto disc=juce::Rectangle<float>(2*r,2*r).withCentre({cx,cy});
            g.setColour(ink.withAlpha(.18f));g.fillEllipse(disc.translated(1,3));
            g.setGradientFill(juce::ColourGradient(juce::Colour(0xff394444),disc.getTopLeft(),juce::Colour(0xff172020),disc.getBottomRight(),false));
            g.fillEllipse(disc);
            const float angle=start+(end-start)*value;
            g.setColour(juce::Colours::white);
            g.drawLine(cx+r*.78f*std::sin(angle),cy-r*.78f*std::cos(angle),
                       cx+r*.94f*std::sin(angle),cy-r*.94f*std::cos(angle),2.5f);
            g.setFont(juce::FontOptions(juce::jlimit(13.f,33.f,r*.58f),juce::Font::bold));
            g.drawText(juce::String(juce::roundToInt(value*100))+"%",disc,juce::Justification::centred);
        }
        void drawToggleButton(juce::Graphics& g,juce::ToggleButton& b,bool over,bool down) override {
            auto r=b.getLocalBounds().toFloat().reduced(1,2);
            g.setColour(b.getToggleState()?accent:ink.withAlpha(over||down?.16f:.07f));g.fillRoundedRectangle(r,6);
            g.setColour(b.getToggleState()?juce::Colours::white:ink);g.setFont(juce::FontOptions(14,juce::Font::bold));
            g.drawText(b.getButtonText(),r,juce::Justification::centred);
        }
    };
public:
    explicit Editor(Processor& p):AudioProcessorEditor(&p),proc(p),skin(juce::Colour(p.design.accent)),
        amountBind(p.state,"amount",amount),trimBind(p.state,"trim",trim),diffBind(p.state,"difference",diff),bypassBind(p.state,"bypass",bypass) {
        setOpaque(true);setLookAndFeel(&skin);
        amount.setName(p.design.action);amount.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
        amount.setTextBoxStyle(juce::Slider::NoTextBox,false,0,0);
        trim.setName("Output gain");trim.setSliderStyle(juce::Slider::LinearHorizontal);
        trim.setColour(juce::Slider::textBoxTextColourId,juce::Colours::white);
        trim.setColour(juce::Slider::textBoxBackgroundColourId,skin.ink);
        trim.setColour(juce::Slider::textBoxOutlineColourId,skin.ink);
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
        g.fillAll(juce::Colour(proc.design.paper));auto h=header;
        draw(g,"APEX",h.removeFromRight(54),15,skin.accent,true,juce::Justification::centredRight);
        draw(g,proc.design.name,h.removeFromTop(29),27,skin.ink,true);
        draw(g,proc.design.subtitle,h,13,skin.accent);
        draw(g,proc.design.action,knobLabel,14,skin.ink,true,juce::Justification::centred);
        draw(g,"Output",gainLabel,14,skin.ink);
        g.setColour(skin.ink);g.fillRoundedRectangle(screen.toFloat(),9);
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
            const float activity=juce::jlimit(0.f,1.f,(juce::Decibels::gainToDecibels(history[(write+i)%history.size()],-72.f)+72)/72);
            const float y=a.getBottom()-1-activity*(a.getHeight()-2);
            if(i==0) trace.startNewSubPath(x,y);else trace.lineTo(x,y);
        }
        g.setColour(bright);g.strokePath(trace,juce::PathStrokeType(1.7f));
        trace.lineTo(a.getRight(),a.getBottom());trace.lineTo(a.getX(),a.getBottom());trace.closeSubPath();
        g.setColour(bright.withAlpha(.11f));g.fillPath(trace);
    }
private:
    static void draw(juce::Graphics& g,const juce::String& t,juce::Rectangle<int> r,float size,juce::Colour c,bool bold=false,
                     juce::Justification align=juce::Justification::centredLeft) {
        g.setColour(c);g.setFont(juce::FontOptions(size,bold?juce::Font::bold:juce::Font::plain));g.drawFittedText(t,r,align,1);
    }
    void timerCallback() override { if(isShowing()) sampleMeters(); }
public:
    void sampleMeters() {
        history[write]=proc.change.exchange(0.f);write=(write+1)%history.size();
        level=std::max(proc.peak.exchange(0.f),level*.80f);repaint(screen);
    }
private:
    Processor& proc;Skin skin;
    juce::Slider amount,trim;juce::ToggleButton diff,bypass;
    juce::AudioProcessorValueTreeState::SliderAttachment amountBind,trimBind;
    juce::AudioProcessorValueTreeState::ButtonAttachment diffBind,bypassBind;
    juce::Rectangle<int> header,dialBox,screen,knobLabel,gainLabel;
    std::array<float,90> history{};size_t write=0;float level=0;
};
inline juce::AudioProcessorEditor* Processor::createEditor(){return new Editor(*this);}
}

#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include <array>
#include <memory>
#include <cmath>
#include <algorithm>

namespace apex::v3::native {
// Isolated native editor, using the canonical ThemeCore ApexTokens palette.
// Parameter attachments remain the only path from UI to processor state.
class ResearchEditor final : public juce::AudioProcessorEditor {
    using SliderAttachment=juce::AudioProcessorValueTreeState::SliderAttachment;
    using ComboAttachment=juce::AudioProcessorValueTreeState::ComboBoxAttachment;
    static juce::Colour base(){return juce::Colour(0xff05070c);}
    static juce::Colour panel(){return juce::Colour(0xff0a0d15);}
    static juce::Colour raised(){return juce::Colour(0xff111522);}
    static juce::Colour border(){return juce::Colour(0xff22283a);}
    static juce::Colour ink(){return juce::Colour(0xfff2f4fa);}
    static juce::Colour muted(){return juce::Colour(0xffa6adbc);}
    static juce::Colour magenta(){return juce::Colour(0xffff1678);}
    static juce::Colour cyan(){return juce::Colour(0xff00c8ff);}
    static juce::Colour violet(){return juce::Colour(0xff813cff);}
    static juce::Font font(float n,bool bold=false){
        return juce::Font(juce::FontOptions(n).withStyle(bold?"Bold":"Regular"));
    }
    static juce::Colour accent(int i){return i==0?magenta():i==1?cyan():violet();}
    static int choiceIndex(const juce::ComboBox& c){
        return c.getComponentID()=="range"?0:c.getComponentID()=="key"?1:2;
    }
    static void icon(juce::Graphics& g,int i,juce::Rectangle<float> r){
        g.setColour(accent(i));
        auto x=r.getX(),y=r.getY(),w=r.getWidth(),h=r.getHeight();
        juce::Path p;
        if(i==0){
            g.drawRoundedRectangle(x+w*.35f,y+w*.08f,w*.30f,h*.53f,w*.15f,1.5f);
            p.startNewSubPath(x+w*.18f,y+h*.40f);
            p.cubicTo(x+w*.18f,y+h*.91f,x+w*.82f,y+h*.91f,x+w*.82f,y+h*.40f);
            p.startNewSubPath(x+w*.5f,y+h*.78f);p.lineTo(x+w*.5f,y+h*.97f);
            p.startNewSubPath(x+w*.29f,y+h*.97f);p.lineTo(x+w*.71f,y+h*.97f);
        }else if(i==1){
            p.startNewSubPath(x+w*.48f,y+h*.76f);p.lineTo(x+w*.48f,y+h*.10f);
            p.lineTo(x+w*.88f,y+h*.31f);p.lineTo(x+w*.88f,y+h*.45f);
            g.fillEllipse(x+w*.10f,y+h*.65f,w*.40f,h*.25f);
        }else{
            p.startNewSubPath(x+w*.5f,y+h*.08f);p.lineTo(x+w*.95f,y+h*.34f);
            p.lineTo(x+w*.5f,y+h*.60f);p.lineTo(x+w*.05f,y+h*.34f);p.closeSubPath();
            for(float a:{.55f,.72f}){
                p.startNewSubPath(x+w*.05f,y+h*a);p.lineTo(x+w*.5f,y+h*(a+.25f));p.lineTo(x+w*.95f,y+h*a);
            }
        }
        g.strokePath(p,juce::PathStrokeType(1.5f,juce::PathStrokeType::curved,juce::PathStrokeType::rounded));
    }
    class Skin final : public juce::LookAndFeel_V4 {
    public:
        Skin(){
            setColour(juce::PopupMenu::backgroundColourId,raised());
            setColour(juce::PopupMenu::textColourId,ink());
            setColour(juce::PopupMenu::highlightedBackgroundColourId,magenta().withAlpha(.25f).overlaidWith(raised().withAlpha(.15f)));
            setColour(juce::PopupMenu::highlightedTextColourId,ink());
            setColour(juce::ComboBox::textColourId,ink());
            setColour(juce::Slider::textBoxTextColourId,ink());
            setColour(juce::Slider::textBoxBackgroundColourId,raised());
            setColour(juce::Slider::textBoxOutlineColourId,border());
            setColour(juce::Slider::trackColourId,magenta());
            setColour(juce::Slider::thumbColourId,ink());
        }
        void drawRotarySlider(juce::Graphics& g,int x,int y,int w,int h,float pos,float start,float end,juce::Slider& s) override{
            const bool hero=s.getComponentID()=="retune";
            const auto a=hero?magenta():s.getComponentID()=="humanize"?cyan():violet();
            auto b=juce::Rectangle<float>(float(x),float(y),float(w),float(h));
            const float d=std::max(4.f,std::min(b.getWidth(),b.getHeight())-8.f);
            auto r=b.withSizeKeepingCentre(d,d);
            const auto c=r.getCentre();const float radius=d*.5f;
            g.setColour(base().darker(.8f));g.fillEllipse(r.translated(0,2));
            juce::ColourGradient rim(juce::Colour(0xff465064),r.getTopLeft(),base(),r.getBottomRight(),false);
            rim.addColour(.43,juce::Colour(0xff222b39));g.setGradientFill(rim);g.fillEllipse(r);
            g.setColour(juce::Colour(0xff465064).withAlpha(.65f));g.drawEllipse(r.reduced(.6f),1.f);
            auto face=r.reduced(d*.085f);
            g.setGradientFill(juce::ColourGradient(raised(),face.getTopLeft(),base(),face.getBottomRight(),false));
            g.fillEllipse(face);g.setColour(border());g.drawEllipse(face,1.f);
            // Restrained machined lip, with accent only at the lower edge.
            juce::Path lip;lip.addCentredArc(c.x,c.y,face.getWidth()*.5f-1,face.getHeight()*.5f-1,0.f,2.55f,3.73f,true);
            g.setColour(a.withAlpha(.28f));g.strokePath(lip,juce::PathStrokeType(1.f));
            const float arcR=radius*.86f,stroke=std::max(3.f,d*.058f);
            juce::Path track;track.addCentredArc(c.x,c.y,arcR,arcR,0,start,end,true);
            g.setColour(juce::Colour(0xff374050));g.strokePath(track,juce::PathStrokeType(stroke));
            const float angle=start+juce::jlimit(0.f,1.f,pos)*(end-start);
            if(pos>0.f){
                juce::Path active;active.addCentredArc(c.x,c.y,arcR,arcR,0,start,angle,true);
                g.setColour(a.withAlpha(.13f));g.strokePath(active,juce::PathStrokeType(stroke+4.f));
                g.setColour(a);g.strokePath(active,juce::PathStrokeType(stroke));
            }
            const float dx=std::sin(angle),dy=-std::cos(angle);
            g.setColour(a);g.drawLine(c.x+dx*(arcR-stroke*.65f),c.y+dy*(arcR-stroke*.65f),c.x+dx*(arcR+stroke*.55f),c.y+dy*(arcR+stroke*.55f),std::max(2.f,d*.018f));
            if(hero){
                g.setColour(muted());g.setFont(font(std::clamp(d*.078f,9.f,16.f),true));
                g.drawText("RETUNE SPEED",face.withHeight(d*.12f).withY(c.y-d*.15f).toNearestInt(),juce::Justification::centred);
            }
            const auto value=hero?juce::String(s.getValue(),1)+" ms":juce::String(juce::roundToInt(s.getValue()*100.))+"%";
            g.setColour(ink());g.setFont(font(std::clamp(d*(hero?.15f:.22f),13.f,34.f),true));
            auto valueBounds=face.withHeight(d*.27f).withY(c.y+(hero?-.005f:-.135f)*d).reduced(d*.04f,0);
            g.drawFittedText(value,valueBounds.toNearestInt(),juce::Justification::centred,1);
        }
        juce::Font getComboBoxFont(juce::ComboBox& c) override{
            return valueFont(c);
        }
        // Layout the real JUCE label only as wide as its value; paint the
        // arrow adjacent to the measured string. Whole component is hit target.
        static juce::Font valueFont(const juce::ComboBox& c){
            float size=std::clamp(float(c.getWidth())*.13f,10.f,15.f);
            const float available=float(std::max(1,c.getWidth()-16));
            auto f=font(size,true);
            while(size>8.f&&f.getStringWidthFloat(c.getText())>available){size-=.5f;f=font(size,true);}
            return f;
        }
        static juce::Rectangle<int> valueBounds(juce::ComboBox& c){
            const auto f=valueFont(c);
            const int maxWidth=std::max(1,c.getWidth()-16);
            const int tw=std::min(maxWidth,juce::roundToInt(std::ceil(f.getStringWidthFloat(c.getText()))));
            return {(c.getWidth()-tw-14)/2,c.getHeight()/2,tw,c.getHeight()/2};
        }
        void positionComboBoxText(juce::ComboBox& c,juce::Label& l) override{
            l.setFont(getComboBoxFont(c));l.setJustificationType(juce::Justification::centred);
            // Full label bounds avoid stale width when host changes value.
            // The actual value is rendered by drawComboBox below.
            l.setBounds(c.getLocalBounds());l.setAlpha(0.f);
            l.setInterceptsMouseClicks(false,false);
        }
        void drawComboBox(juce::Graphics& g,int w,int h,bool down,int,int,int,int,juce::ComboBox& c) override{
            const int i=choiceIndex(c);
            if(down||c.isMouseOver()||c.hasKeyboardFocus(true)){
                g.setColour(accent(i).withAlpha(.10f));g.fillRoundedRectangle(c.getLocalBounds().toFloat().reduced(2),5.f);
            }
            const auto label=juce::String(i==0?"RANGE":i==1?"KEY":"SCALE");
            const auto lf=font(std::clamp(float(w)*.105f,9.f,12.f),true);
            const int iw=13, gap=4, lw=juce::roundToInt(std::ceil(lf.getStringWidthFloat(label)));
            const int lx=(w-iw-gap-lw)/2;
            icon(g,i,{float(lx),float(h/4-6),float(iw),13.f});
            g.setColour(muted());g.setFont(lf);g.drawText(label,lx+iw+gap,0,lw+2,h/2,juce::Justification::centredLeft);
            const auto v=valueBounds(c);
            g.setColour(ink());g.setFont(getComboBoxFont(c));
            g.drawText(c.getText(),v,juce::Justification::centred,true);
            const float ax=float(v.getRight()+4),ay=float(v.getCentreY());
            juce::Path arrow;arrow.startNewSubPath(ax,ay-2);arrow.lineTo(ax+4,ay+2);arrow.lineTo(ax+8,ay-2);
            g.setColour(muted());g.strokePath(arrow,juce::PathStrokeType(1.4f));
        }
    };
    class SettingsButton final : public juce::Button{
    public:
        SettingsButton():juce::Button("Settings"){setComponentID("settings");setTitle("Settings");setTooltip("A4 calibration");}
        void paintButton(juce::Graphics& g,bool over,bool down) override{
            auto r=getLocalBounds().toFloat().reduced(5);
            g.setColour(over||down?raised().brighter(.25f):raised());g.fillRoundedRectangle(r,6.f);
            g.setColour(border());g.drawRoundedRectangle(r,6.f,1.f);
            const auto c=r.getCentre();const float rad=std::min(r.getWidth(),r.getHeight())*.25f;
            juce::Path gear;
            for(int k=0;k<32;++k){
                const float a=float(k)*juce::MathConstants<float>::twoPi/32.f;
                const float rr=rad*((k%4==0||k%4==3)?1.f:.77f);
                const auto p=c+juce::Point<float>(std::cos(a)*rr,std::sin(a)*rr);
                if(k==0)gear.startNewSubPath(p);else gear.lineTo(p);
            }
            gear.closeSubPath();g.setColour(ink());g.strokePath(gear,juce::PathStrokeType(1.5f));
            g.drawEllipse(c.x-rad*.34f,c.y-rad*.34f,rad*.68f,rad*.68f,1.4f);
        }
    };
    Skin theme;
    std::array<juce::Slider,4> knobs;
    std::array<juce::ComboBox,3> choices;
    std::array<juce::Label,2> labels;
    SettingsButton settings;
    juce::TextButton resetA4{"Reset to 440 Hz"};
    std::array<std::unique_ptr<SliderAttachment>,4> sliderLinks;
    std::array<std::unique_ptr<ComboAttachment>,3> comboLinks;
    bool advanced=false;
    static void eye(juce::Graphics& g,juce::Rectangle<float> b){
        const auto c=b.getCentre();juce::Path p;
        p.startNewSubPath(b.getX(),c.y);
        p.cubicTo(b.getX()+b.getWidth()*.26f,b.getY(),b.getX()+b.getWidth()*.74f,b.getY(),b.getRight(),c.y);
        p.cubicTo(b.getX()+b.getWidth()*.74f,b.getBottom(),b.getX()+b.getWidth()*.26f,b.getBottom(),b.getX(),c.y);p.closeSubPath();
        juce::ColourGradient iris(juce::Colour(0xffffb3d2),c.x-4,c.y-4,juce::Colour(0xff170a18),c.x,c.y,true);
        iris.addColour(.38,juce::Colour(0xffc81c6e));iris.addColour(.65,juce::Colour(0xff7a1454));
        g.setGradientFill(iris);g.fillPath(p);g.setColour(base());
        g.fillEllipse(c.x-b.getWidth()*.045f,c.y-b.getHeight()*.31f,b.getWidth()*.09f,b.getHeight()*.62f);
        g.setColour(juce::Colour(0xff465064));g.strokePath(p,juce::PathStrokeType(1.3f));
    }
public:
    ResearchEditor(juce::AudioProcessor& processor,juce::AudioProcessorValueTreeState& state)
        :juce::AudioProcessorEditor(processor){
        setLookAndFeel(&theme);
        const std::array<const char*,4> ids{"retune","humanize","flex","a4"};
        const std::array<const char*,4> names{"Retune Speed","Humanize","Flex Tune","A4 Reference"};
        for(size_t i=0;i<knobs.size();++i){
            auto& k=knobs[i];k.setName(names[i]);k.setTitle(names[i]);k.setComponentID(ids[i]);
            k.setSliderStyle(i==3?juce::Slider::LinearHorizontal:juce::Slider::RotaryHorizontalVerticalDrag);
            k.setTextBoxStyle(i==3?juce::Slider::TextBoxRight:juce::Slider::NoTextBox,false,90,28);
            k.setDoubleClickReturnValue(true,i==0?20.:i==3?440.:0.);
            if(i==0)k.setTextValueSuffix(" ms");
            if(i==3)k.setTextValueSuffix(" Hz");
            addAndMakeVisible(k);
            sliderLinks[i]=std::make_unique<SliderAttachment>(state,ids[i],k);
            if(i==3){
                k.textFromValueFunction=[](double v){return juce::String(v,2)+" Hz";};
                k.valueFromTextFunction=[](const juce::String& t){return t.getDoubleValue();};
                k.updateText();
            }
        }
        const std::array<const char*,3> choiceIds{"range","key","scale"};
        const std::array<const char*,3> choiceNames{"Vocal Range","Key","Scale"};
        const std::array<juce::StringArray,3> items{
            juce::StringArray{"Full","Baritone / Bass","Alto / Tenor","Soprano"},
            juce::StringArray{"C / B#","C# / Db","D","D# / Eb","E / Fb","F / E#","F# / Gb","G","G# / Ab","A","A# / Bb","B / Cb"},
            juce::StringArray{"Chromatic","Major","Minor"}};
        for(size_t i=0;i<choices.size();++i){
            auto& c=choices[i];c.setName(choiceNames[i]);c.setTitle(choiceNames[i]);c.setComponentID(choiceIds[i]);
            c.addItemList(items[i],1);addAndMakeVisible(c);
            comboLinks[i]=std::make_unique<ComboAttachment>(state,choiceIds[i],c);
        }
        for(size_t i=0;i<labels.size();++i){
            auto& l=labels[i];l.setText(i==0?"HUMANIZE":"FLEX TUNE",juce::dontSendNotification);
            l.setJustificationType(juce::Justification::centred);l.setColour(juce::Label::textColourId,muted());
            l.setFont(font(12.f,true));l.setInterceptsMouseClicks(false,false);addAndMakeVisible(l);
        }
        addAndMakeVisible(settings);
        settings.onClick=[this]{setAdvanced(!advanced);};
        addAndMakeVisible(resetA4);resetA4.setComponentID("resetA4");
        resetA4.setColour(juce::TextButton::buttonColourId,raised());
        resetA4.setColour(juce::TextButton::textColourOffId,ink());
        resetA4.onClick=[this]{knobs[3].setValue(440.,juce::sendNotificationSync);};
        setResizable(true,true);setResizeLimits(300,220,1600,1200);setSize(420,520);setAdvanced(false);
    }
    ~ResearchEditor() override{setLookAndFeel(nullptr);}
    void setAdvanced(bool open){
        advanced=open;
        for(size_t i=0;i<3;++i){knobs[i].setVisible(!open);choices[i].setVisible(!open);}
        for(auto& l:labels)l.setVisible(!open);
        knobs[3].setVisible(open);resetA4.setVisible(open);
        settings.setTitle(open?"Close settings":"Settings");
        resized();repaint();
    }
    bool isAdvanced() const noexcept{return advanced;}
    // Inspect exactly the same measured geometry used by the live paint path.
    bool selectorGeometryValid() {
        for(auto& c:choices){
            const auto v=Skin::valueBounds(c);
            const auto f=Skin::valueFont(c);
            if(f.getStringWidthFloat(c.getText())>float(v.getWidth())+.01f)return false;
            const juce::Rectangle<int> arrow(v.getRight()+4,v.getCentreY()-3,9,7);
            if(!c.getLocalBounds().contains(v)||!c.getLocalBounds().contains(arrow)||v.intersects(arrow))return false;
        }
        return true;
    }
    void paint(juce::Graphics& g) override{
        g.fillAll(base());auto b=getLocalBounds().toFloat().reduced(5);
        g.setColour(panel());g.fillRoundedRectangle(b,10.f);g.setColour(border());g.drawRoundedRectangle(b,10.f,1.f);
        const float cx=b.getCentreX();
        g.setColour(magenta());g.drawHorizontalLine(7, b.getX()+16,b.getX()+48);
        g.setColour(violet());g.drawHorizontalLine(7,b.getRight()-48,b.getRight()-16);
        eye(g,{cx-76,13,34,19});g.setColour(ink());g.setFont(font(20.f,true));
        g.drawText("APEX",juce::Rectangle<int>(int(cx-36),8,74,30),juce::Justification::centredLeft);
        const auto titleFont=font(18.f,true);
        const int titleW=juce::roundToInt(std::ceil(titleFont.getStringWidthFloat("LIVE TUNE")));
        const int titleX=int(cx)-(titleW+24)/2;
        g.setFont(titleFont);g.drawText("LIVE TUNE",titleX,35,titleW+2,26,juce::Justification::centredLeft);
        g.setFont(font(10.f,true));g.setColour(magenta());g.drawText("V3",titleX+titleW+6,39,18,20,juce::Justification::centredLeft);
        g.setColour(border());g.drawHorizontalLine(63,b.getX()+14,b.getRight()-14);
        g.setColour(cyan().withAlpha(.8f));g.drawHorizontalLine(63,cx-24,cx+24);
        if(advanced){
            g.setColour(ink());g.setFont(font(17.f,true));
            g.drawText("A4 REFERENCE",12,72,getWidth()-24,30,juce::Justification::centred);
            g.setColour(muted());g.setFont(font(12.f));
            g.drawText("Concert pitch calibration",12,100,getWidth()-24,22,juce::Justification::centred);
        }
    }
    void resized() override{
        settings.setBounds(getWidth()-49,8,44,44);
        auto body=getLocalBounds().reduced(10);body.removeFromTop(57);
        if(advanced){
            auto area=body.reduced(12);area.removeFromTop(49);
            knobs[3].setBounds(area.removeFromTop(44));
            resetA4.setBounds(area.removeFromTop(44).withSizeKeepingCentre(std::min(180,area.getWidth()),36));
            return;
        }
        auto selectors=body.removeFromBottom(52);
        // More room for long range and scale values; the visible contents are
        // centered intrinsic-width runs, not fixed-width boxes.
        const int total=std::min(selectors.getWidth(),440);
        selectors=selectors.withSizeKeepingCentre(total,selectors.getHeight());
        const int rangeW=total*38/100,keyW=total*30/100;
        choices[0].setBounds(selectors.removeFromLeft(rangeW));
        choices[1].setBounds(selectors.removeFromLeft(keyW));
        choices[2].setBounds(selectors);
        if(getWidth()>getHeight()*1.15f){
            // Center the three-knob group instead of stretching the side knobs
            // toward the edges on a wide, shallow phone display.
            const int groupW=std::min(body.getWidth(),std::max(1,body.getHeight()*3));
            body=body.withSizeKeepingCentre(groupW,body.getHeight());
            auto left=body.removeFromLeft(body.getWidth()*29/100);
            auto right=body.removeFromRight(left.getWidth());
            const int heroD=std::min(body.getWidth(),body.getHeight());
            auto side=[&](juce::Rectangle<int> r,int i){
                const int d=std::min({r.getWidth(),std::max(1,r.getHeight()-20),std::max(1,heroD*64/100)});
                auto group=r.withSizeKeepingCentre(d,d+20);
                labels[size_t(i-1)].setBounds(group.removeFromTop(20));
                knobs[size_t(i)].setBounds(group);
            };
            side(left,1);side(right,2);knobs[0].setBounds(body);
        }else{
            auto hero=body.removeFromTop(body.getHeight()*58/100);
            const int heroD=std::min({hero.getWidth(),hero.getHeight(),getWidth()*72/100});
            knobs[0].setBounds(hero.withSizeKeepingCentre(heroD,heroD));
            auto left=body.removeFromLeft(body.getWidth()/2);
            labels[0].setBounds(left.removeFromTop(20));labels[1].setBounds(body.removeFromTop(20));
            knobs[1].setBounds(left);knobs[2].setBounds(body);
        }
    }
};
}

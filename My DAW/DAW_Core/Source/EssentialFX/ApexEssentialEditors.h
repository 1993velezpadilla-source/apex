#pragma once
#include <JuceHeader.h>
#include "ApexEssentialProcessors.h"
#include "../PluginHostCore/ApexSpaceLookAndFeel.h"
#include "../UICore/ApexPresentationClock.h"

namespace APEX::EssentialFX {
template<Kind K> class Editor final : public juce::AudioProcessorEditor,
                                    private DAW::ApexPresentationClock::TickReceiver {
    using AP=juce::AudioProcessorValueTreeState;
public:
    explicit Editor(Processor<K>& p) : AudioProcessorEditor(&p),processor(p) {
        setOpaque(true);setLookAndFeel(&skin);
        const auto& spec=profile(K);
        for(int i=0;i<spec.controls;++i) {
            const auto& c=spec.control[size_t(i)];auto& dial=dials[size_t(i)];
            dial.setName(c.name);dial.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
            APEX::SpaceUI::styleDial(dial);dial.setViewportIgnoreDragFlag(true);
            dial.setTooltip(tooltip(i));
            auto* parameter=p.parameters().getParameter(c.id);
            dial.setDoubleClickReturnValue(true,parameter->convertFrom0to1(parameter->getDefaultValue()));
            addAndMakeVisible(dial);
            attachments[size_t(i)]=std::make_unique<AP::SliderAttachment>(p.parameters(),c.id,dial);
            dial.textFromValueFunction=[c](double v) { return juce::String(v,juce::String(c.unit)=="ms"?2:juce::String(c.unit)=="Hz"&&v<20?2:juce::String(c.unit)=="dB"?1:0)+" "+c.unit; };
            dial.valueFromTextFunction=[](const juce::String& s){return s.getDoubleValue();};dial.updateText();
        }
        previous.setButtonText("<");next.setButtonText(">");
        previous.setTooltip("Previous APEX preset");next.setTooltip("Next APEX preset");
        for(auto* b:{&previous,&preset,&next})addAndMakeVisible(b);
        previous.onClick=[this]{choosePreset((processor.getCurrentProgram()+3)%4);};
        next.onClick=[this]{choosePreset((processor.getCurrentProgram()+1)%4);};
        preset.onClick=[this] {
            std::vector<DAW::UI::ApexSelectionSheet::Choice> rows;
            for(int i=0;i<4;++i)rows.push_back({i+1,processor.getProgramName(i),"APEX original",true});
            juce::Component::SafePointer<Editor> safe(this);
            DAW::UI::ApexSelectionSheet::show(preset,profile(K).name,std::move(rows),
                [safe](int id){if(safe&&id>0)safe->choosePreset(id-1);},processor.getCurrentProgram()+1);
        };
        bypass.setButtonText("BYPASS");addAndMakeVisible(bypass);
        bypassAttachment=std::make_unique<AP::ButtonAttachment>(p.parameters(),"bypass",bypass);
        if(spec.optionId) {
            option.setButtonText(spec.option);addAndMakeVisible(option);
            optionAttachment=std::make_unique<AP::ButtonAttachment>(p.parameters(),spec.optionId,option);
            option.setTooltip(K==Kind::Wide?"Listen to the mono sum. Added stereo information cancels in mono.":"Listen to the removed signal. Use this to check for unwanted removal of wanted transients.");
        }
        setResizable(true,false);setResizeLimits(320,300,2560,1800);setSize(980,600);
        DAW::ApexPresentationClock::instance().addReceiver(this);clockRegistered=true;updateClock();sync();
    }
    ~Editor() override { DAW::ApexPresentationClock::instance().removeReceiver(this);setLookAndFeel(nullptr); }
    void visibilityChanged() override { updateClock(); }
    void parentHierarchyChanged() override { updateClock(); }
    juce::Slider* control(int i) noexcept { return i>=0&&i<profile(K).controls?&dials[size_t(i)]:nullptr; }
    juce::Rectangle<int> plotBounds() const noexcept { return plot; }
    juce::Rectangle<int> presetBounds() const noexcept { return preset.getBounds(); }
    juce::Rectangle<int> bypassBounds() const noexcept { return bypass.getBounds(); }
    void advance(double delta) {
        const auto m=processor.meter();const float dt=float(juce::jlimit(.001,.1,delta));
        idle=m.sequence==lastSequence?idle+dt:0;lastSequence=m.sequence;
        const float wantedIn=idle<.2f?m.input:0,wantedOut=idle<.2f?m.output:0;
        const auto follow=[dt](float current,float wanted){return current+(wanted-current)*(1-std::exp(-dt/(wanted>current?.018f:.22f)));};
        input=follow(input,wantedIn);output=follow(output,wantedOut);
        correlation=follow(correlation,idle<.2f?m.correlation:1);side=follow(side,idle<.2f?m.side:0);
        historyIn[historyWrite]=wantedIn;historyOut[historyWrite]=wantedOut;
        repairs[historyWrite]=m.repairs>lastRepairs?float(m.repairs-lastRepairs):0;
        lastRepairs=m.repairs;historyWrite=(historyWrite+1)%historyIn.size();
        sync();repaint(plot);
    }
    void resized() override {
        const int w=getWidth(),h=getHeight(),margin=10;
        const bool portrait=w<600,shortView=!portrait&&h<470;
        headerHeight=h<470?36:48;
        previous.setBounds(margin,headerHeight+4,44,44);next.setBounds(w-margin-44,headerHeight+4,44,44);
        preset.setBounds(margin+50,headerHeight+4,w-2*margin-100,44);
        bypass.setBounds(w-margin-110,h-margin-44,110,44);
        if(profile(K).optionId)option.setBounds(margin,h-margin-44,std::min(150,w-2*margin-118),44);
        const int top=headerHeight+56,bottom=h-margin-54,available=std::max(60,bottom-top);
        juce::Rectangle<int> grid;
        const int controls=profile(K).controls;
        int columns=portrait?(controls==3?3:2):(shortView?3:controls);
        if(portrait&&available<360)columns=3;
        if(portrait&&available<196) {
            // A very short floating host keeps the actual controls touchable;
            // the visualisation returns as soon as enough height is available.
            plot={margin,top,w-2*margin,0};grid={margin,top,w-2*margin,available};
        } else if(shortView) {
            const int plotWidth=juce::jlimit(190,360,w*36/100);
            plot={margin,top,plotWidth,available};grid={plot.getRight()+8,top,w-margin-8-plot.getRight(),available};
        } else {
            const int rows=(controls+columns-1)/columns;
            const int controlHeight=std::min(available-60,rows*(portrait?100:150));
            const int plotHeight=std::max(60,available-controlHeight-8);
            plot={margin,top,w-2*margin,plotHeight};grid={margin,plot.getBottom()+8,w-2*margin,bottom-plot.getBottom()-8};
        }
        const int rows=(controls+columns-1)/columns;
        for(int i=0;i<controls;++i) {
            const int col=i%columns,row=i/columns;
            const int x0=grid.getX()+grid.getWidth()*col/columns,x1=grid.getX()+grid.getWidth()*(col+1)/columns;
            const int y0=grid.getY()+grid.getHeight()*row/rows,y1=grid.getY()+grid.getHeight()*(row+1)/rows;
            auto& d=dials[size_t(i)];d.setBounds(x0+2,y0+18,std::max(1,x1-x0-4),std::max(1,y1-y0-20));
            const bool sideText=shortView&&x1-x0>=128;
            d.setTextBoxStyle(sideText?juce::Slider::TextBoxRight:juce::Slider::TextBoxBelow,false,
                std::min(sideText?66:100,x1-x0-6),22);
        }
        repaint();
    }
    void paint(juce::Graphics& g) override {
        using namespace APEX::SpaceUI;
        g.fillAll(juce::Colour(0xff0b0a12));header(g,{0,0,getWidth(),headerHeight},profile(K).title);
        for(int i=0;i<profile(K).controls;++i)dialLabel(g,dials[size_t(i)],profile(K).control[size_t(i)].name);
        if(plot.isEmpty())return;
        surface(g,plot);
        auto a=plot.reduced(14,10);
        text(g,profile(K).subtitle,a.removeFromTop(16),10,muted());
        auto levels=a.removeFromTop(20);
        text(g,"IN "+db(input),levels.removeFromLeft(levels.getWidth()/2),10,juce::Colour(0xff70e7dc));
        text(g,"OUT "+db(output),levels,10,output>1?accent():violet(),juce::Justification::centredRight);
        auto foot=a.removeFromBottom(18);a.removeFromBottom(5);
        if(a.getHeight()>12) {
            g.saveState();g.reduceClipRegion(a);
            if constexpr(K==Kind::Wide)paintWide(g,a.toFloat());
            else if constexpr(K==Kind::DeClick)paintRepair(g,a.toFloat());
            else paintModulation(g,a.toFloat());
            g.restoreState();
        }
        juce::String note;
        if constexpr(K==Kind::Wide)note="MONO SUM PRESERVED";
        else if constexpr(K==Kind::DeClick)note=juce::String(lastRepairs)+" repairs  /  "+juce::String(processor.getLatencySamples())+" samples lookahead";
        else if constexpr(K==Kind::Chorus)note="3 VOICES  /  MODULATION PREVIEW";
        else note="BIPOLAR FEEDBACK  /  SWEEP PREVIEW";
        text(g,note,foot,9,muted(),juce::Justification::centred);
        if(!profile(K).optionId)text(g,idle>.2f?"READY":"SIGNAL ACTIVE",{12,getHeight()-49,getWidth()-144,32},10,idle>.2f?muted():juce::Colour(0xff70e7dc));
    }
private:
    static juce::String db(float v) {return v>1e-5f?juce::String(juce::Decibels::gainToDecibels(v),1)+" dB":"-inf dB";}
    static juce::String tooltip(int i) {
        if constexpr(K==Kind::DeClick) {
            const char* tips[]={"Higher sensitivity detects smaller short impulses. Check Clicks Only to protect wanted transients.","Maximum impulse duration to repair. Long pops, clipping and dropouts need other tools.","Blend between delayed original and repaired audio.","Output gain after repair."};return tips[i];
        }
        if constexpr(K==Kind::Wide) {
            const char* tips[]={"Add decorrelated side information. Zero preserves the original stereo image.","Keep low frequencies out of the added width.","Output gain. Allow headroom when widening."};return tips[i];
        }
        return profile(K).control[size_t(i)].name;
    }
    void choosePreset(int p) {
        for(auto* parameter:processor.getParameters())parameter->beginChangeGesture();
        processor.setCurrentProgram(p);
        for(auto* parameter:processor.getParameters())parameter->endChangeGesture();
        sync();repaint();
    }
    void sync() {
        const juce::String name=processor.getProgramName(processor.getCurrentProgram())+(processor.modified()?" *":"")+"  "+juce::String::charToString(0x2304);
        if(preset.getButtonText()!=name)preset.setButtonText(name);
    }
    void updateClock() {
        if(!clockRegistered||clockActive==isShowing())return;
        auto& clock=DAW::ApexPresentationClock::instance();clockActive=isShowing();
        if(clockActive)clock.requestContinuousUpdate(this);else clock.releaseContinuousUpdate(this);
    }
    void onPresentationTick(double delta) override { advance(delta); }
    void paintWide(juce::Graphics& g,juce::Rectangle<float> a) {
        using namespace APEX::SpaceUI;
        const float width=float(dials[0].getValue()/200),cx=a.getCentreX(),cy=a.getCentreY();
        for(int i=0;i<35;++i) {
            const float u=(i-17)/17.f,spread=.1f+width*.84f;
            g.setColour((i%2?accent():violet()).withAlpha(.18f+.5f*(1-std::abs(u))));
            const float x=cx+u*a.getWidth()*.48f*spread;
            const float size=a.getHeight()*(.18f+.28f*std::abs(u));
            g.drawLine(x-7,cy+size,x+7,cy-size,1.5f);
        }
        auto badge=juce::Rectangle<int>(int(cx)-47,int(cy)-18,94,36);
        g.setColour(juce::Colour(0xee110e1d));g.fillRoundedRectangle(badge.toFloat(),12);
        text(g,juce::String(dials[0].getValue(),0)+"%",badge,24,juce::Colours::white,juce::Justification::centred);
        if(a.getHeight()>95) {
            const float y=a.getBottom()-9;
            g.setColour(juce::Colour(0xff352840));g.drawLine(a.getX()+8,y,a.getRight()-8,y,3);
            g.setColour(juce::Colour(0xff70e7dc));g.fillEllipse(cx+correlation*(a.getWidth()*.45f)-3,y-3,6,6);
        }
    }
    void paintModulation(juce::Graphics& g,juce::Rectangle<float> a) {
        using namespace APEX::SpaceUI;
        g.setColour(juce::Colour(0xff30243d));g.drawHorizontalLine(int(a.getCentreY()),a.getX(),a.getRight());
        const int voices=K==Kind::Chorus?3:2;
        for(int v=0;v<voices;++v) {
            juce::Path path;
            for(int i=0;i<=160;++i) {
                const float u=i/160.f;
                const float cycle=1+float(dials[0].getValue())*.35f;
                const float wave=std::sin(float(2*pi)*(u*cycle+v/float(voices)));
                const float x=a.getX()+u*a.getWidth();
                const float y=a.getCentreY()+wave*a.getHeight()*.38f*float(dials[1].getValue()/100);
                if(i==0)path.startNewSubPath(x,y);else path.lineTo(x,y);
            }
            const auto colour=v==0?accent():v==1?violet():juce::Colour(0xff70e7dc);
            g.setColour(colour.withAlpha(.07f));g.strokePath(path,juce::PathStrokeType(9));
            g.setColour(colour.withAlpha(.8f));g.strokePath(path,juce::PathStrokeType(1.7f));
        }
    }
    void paintRepair(juce::Graphics& g,juce::Rectangle<float> a) {
        using namespace APEX::SpaceUI;
        for(int which=0;which<2;++which) {
            juce::Path path;
            for(size_t i=0;i<historyIn.size();++i) {
                const auto index=(historyWrite+i)%historyIn.size();
                const float amplitude=which==0?historyIn[index]:historyOut[index];
                const float x=a.getX()+float(i)*a.getWidth()/float(historyIn.size()-1);
                const float y=a.getBottom()-std::clamp(amplitude,0.f,1.f)*a.getHeight()*.86f;
                if(i==0)path.startNewSubPath(x,y);else path.lineTo(x,y);
                if(which==0&&repairs[index]>0) {
                    g.setColour(accent().withAlpha(.35f));g.drawLine(x,a.getY(),x,a.getBottom(),1);
                }
            }
            g.setColour(which==0?accent().withAlpha(.65f):juce::Colour(0xff70e7dc));g.strokePath(path,juce::PathStrokeType(which==0?1:2));
        }
        text(g,"INPUT / OUTPUT ENVELOPE",a.toNearestInt().withHeight(14),9,muted());
    }
    Processor<K>& processor;APEX::SpaceUI::LookAndFeel skin;
    std::array<juce::Slider,6> dials;
    std::array<std::unique_ptr<AP::SliderAttachment>,6> attachments;
    juce::TextButton previous,preset,next;juce::ToggleButton bypass,option;
    std::unique_ptr<AP::ButtonAttachment> bypassAttachment,optionAttachment;
    juce::Rectangle<int> plot;int headerHeight=48;bool clockRegistered=false,clockActive=false;
    float input=0,output=0,correlation=1,side=0,idle=1;uint32_t lastSequence=0;uint64_t lastRepairs=0;
    std::array<float,96> historyIn{},historyOut{},repairs{};size_t historyWrite=0;
};
template<Kind K> inline juce::AudioProcessorEditor* Processor<K>::createEditor() {return new Editor<K>(*this);}
} // namespace APEX::EssentialFX

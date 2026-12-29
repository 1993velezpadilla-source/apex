#pragma once
#include "../UICore/GraphicsQuality.h"
#include "../UICore/VisualRepaint.h"
#include <JuceHeader.h>
#include "../BubblegumKnobCore/NativeParameterSlider.h"
#include "ApexEssentialProcessors.h"
#include "../PluginHostCore/ApexInstrumentEffectLook.h"
#include "../UICore/ApexPresentationClock.h"

namespace APEX::EssentialFX {
template<Kind K> class Editor final : public juce::AudioProcessorEditor,
                                    private DAW::ApexPresentationClock::TickReceiver,
                                    private juce::ComponentMovementWatcher {
    using AP=juce::AudioProcessorValueTreeState;
public:
    explicit Editor(Processor<K>& p) : AudioProcessorEditor(&p),juce::ComponentMovementWatcher(this),processor(p) {
        setOpaque(true);setLookAndFeel(&skin);
        const auto& spec=profile(K);
        for(int i=0;i<spec.controls;++i) {
            const auto& c=spec.control[size_t(i)];auto& dial=dials[size_t(i)];
            dial.setName(c.name);dial.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
            skin.prepareDial(dial);dial.setViewportIgnoreDragFlag(true);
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
        previous.onClick=[this]{choosePreset((processor.getCurrentProgram()+processor.getNumPrograms()-1)%processor.getNumPrograms());};
        next.onClick=[this]{choosePreset((processor.getCurrentProgram()+1)%processor.getNumPrograms());};
        preset.onClick=[this] {
            std::vector<DAW::UI::ApexSelectionSheet::Choice> rows;
            for(int i=0;i<processor.getNumPrograms();++i)rows.push_back({i+1,processor.getProgramName(i),"APEX original",true});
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
    ~Editor() override {
        for (auto& dial : dials) dial.finishTouch();
        DAW::ApexPresentationClock::instance().removeReceiver(this);setLookAndFeel(nullptr);
    }
    // Embedded hosts add the editor before their window becomes visible.
    void componentVisibilityChanged() override { updateClock(); }
    void componentPeerChanged() override { updateClock(); }
    void componentMovedOrResized(bool,bool) override {}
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
        side=follow(side,idle<.2f?m.side:0.f);
        corr=follow(corr,idle<.2f?m.correlation:1.f);
        if constexpr (K==Kind::Flanger || K==Kind::Chorus)
            if (idle<.2f) phase=std::fmod(phase+dt*dials[0].getValue(),Modulation::cycle);
        historyIn[historyWrite]=wantedIn;historyOut[historyWrite]=wantedOut;
        repairs[historyWrite]=m.repairs>lastRepairs?float(m.repairs-lastRepairs):0;
        lastRepairs=m.repairs;historyWrite=(historyWrite+1)%historyIn.size();
        if (paintClock.due()) { sync(); repaint(plot); }
    }
    void resized() override {
        const int w=getWidth(),h=getHeight(),margin=10;
        if (usesDesktopLayout()) {
            layoutDesktop();
            repaint();
            return;
        }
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
        if (usesDesktopLayout()) {
            paintDesktop(g);
            return;
        }
        skin.heading(g,{0,0,getWidth(),headerHeight},juce::String(profile(K).name).fromFirstOccurrenceOf(" ",false,false));
        for(int i=0;i<profile(K).controls;++i)
            skin.caption(g,dials[size_t(i)],profile(K).control[size_t(i)].name);
        if(plot.isEmpty())return;
        skin.screen(g,plot);
        auto a=plot.reduced(14,10);
        text(g,profile(K).subtitle,a.removeFromTop(16),10,skin.paper.withAlpha(.77f));
        auto levels=a.removeFromTop(20);
        text(g,"IN "+db(input),levels.removeFromLeft(levels.getWidth()/2),10,skin.paper);
        text(g,"OUT "+db(output),levels,10,output>1?juce::Colours::coral:skin.paper,juce::Justification::centredRight);
        auto foot=a.removeFromBottom(18);a.removeFromBottom(5);
        if(a.getHeight()>12) {
            g.saveState();g.reduceClipRegion(a);
            if constexpr(K==Kind::Wide)paintWide(g,a.toFloat());
            else if constexpr(K==Kind::DeClick)paintRepair(g,a.toFloat());
            else paintModulation(g,a.toFloat());
            g.restoreState();
        }
        juce::String note;
        if constexpr(K==Kind::Wide)note="SIDE "+db(side)+"    /    CORRELATION "+juce::String(corr,2);
        else if constexpr(K==Kind::DeClick)note=juce::String(lastRepairs)+" repairs  /  "+juce::String(processor.getLatencySamples())+" samples lookahead";
        else if constexpr(K==Kind::Chorus)note="3 VOICES  /  MODULATION PREVIEW";
        else note="BIPOLAR FEEDBACK  /  SWEEP PREVIEW";
        text(g,note,foot,9,skin.paper.withAlpha(.77f),juce::Justification::centred);
        if(!profile(K).optionId)text(g,idle>.2f?"READY":"SIGNAL ACTIVE",{12,getHeight()-49,getWidth()-144,32},10,idle>.2f?skin.ink:skin.accent);
    }
private:
    bool usesDesktopLayout() const noexcept {
       #if JUCE_ANDROID || JUCE_IOS
        return false;
       #else
        return getWidth() >= 840 && getHeight() >= 480;
       #endif
    }

    void layoutDesktop() {
        auto body=getLocalBounds().reduced(18,14);
        auto toolbar=body.removeFromTop(48);
        bypass.setBounds(toolbar.removeFromRight(96));
        toolbar.removeFromRight(12);
        next.setBounds(toolbar.removeFromRight(44));
        preset.setBounds(toolbar.removeFromRight(juce::jlimit(168,240,getWidth()/5)));
        previous.setBounds(toolbar.removeFromRight(44));
        body.removeFromTop(16);
        deck=body.removeFromRight(juce::jlimit(280,440,body.getWidth()/3));
        body.removeFromRight(12);
        plot=body;
        auto grid=deck.reduced(12,12);
        const int count=profile(K).controls;
        if (profile(K).optionId && count==4) {
            option.setBounds(grid.removeFromBottom(46).reduced(6,0));
        }
        const int rows=(count+1)/2;
        for (int i=0;i<rows*2;++i) {
            const int row=i/2,col=i%2;
            const int cellTop=grid.getY()+grid.getHeight()*row/rows;
            juce::Rectangle<int> cell(grid.getX()+grid.getWidth()*col/2,cellTop,
                grid.getWidth()*(col+1)/2-grid.getWidth()*col/2,
                grid.getY()+grid.getHeight()*(row+1)/rows-cellTop);
            if (i==count) {
                option.setBounds(cell.withSizeKeepingCentre(std::min(130,cell.getWidth()-8),48));
                continue;
            }
            auto slot=cell.withSizeKeepingCentre(cell.getWidth()-12,std::min(132,cell.getHeight()-8));
            slot.removeFromTop(23);
            auto& dial=dials[size_t(i)];
            dial.setBounds(slot);
            dial.setTextBoxStyle(juce::Slider::TextBoxBelow,false,std::min(112,slot.getWidth()),24);
        }
    }

    void levelBar(juce::Graphics& g,juce::Rectangle<int> row,const char* name,
                         float value,juce::Colour ink) {
        using namespace APEX::SpaceUI;
        text(g,name,row.removeFromLeft(38),12,skin.paper.withAlpha(.77f));
        text(g,db(value),row.removeFromRight(77),14,juce::Colours::white,juce::Justification::centredRight);
        auto bar=row.withSizeKeepingCentre(row.getWidth(),6).toFloat();
        g.setColour(skin.paper.withAlpha(.12f));g.fillRoundedRectangle(bar,3);
        const float fraction=juce::jlimit(0.f,1.f,(juce::Decibels::gainToDecibels(value,-60.f)+60.f)/60.f);
        g.setColour(value>1?juce::Colours::coral:ink);g.fillRoundedRectangle(bar.withWidth(bar.getWidth()*fraction),3);
    }

    void paintDesktop(juce::Graphics& g) {
        using namespace APEX::SpaceUI;
        const auto cream=skin.paper;
        const auto mint=skin.paper;
        skin.heading(g,{0,0,previous.getX()-10,69},juce::String(profile(K).name).fromFirstOccurrenceOf(" ",false,false));
        g.setColour(skin.ink.withAlpha(.14f));g.drawHorizontalLine(69,18,float(getWidth()-18));
        for (int i=0;i<profile(K).controls;++i) {
            const auto& dial=dials[size_t(i)];
            auto caption=dial.getBounds().withHeight(24).translated(0,-24);
            text(g,profile(K).control[size_t(i)].name,caption,14,skin.ink,juce::Justification::centred);
        }

        skin.screen(g,plot);
        auto inner=plot.reduced(20,16);
        auto head=inner.removeFromTop(36);
        const char* heading=K==Kind::Wide?"Stereo field":K==Kind::DeClick?"Impulse repair":
                            K==Kind::Chorus?"Voice modulation":"Delay sweep";
        text(g,heading,head,23,cream);
        juce::String legend;
        if constexpr(K==Kind::Wide) legend=juce::String(corr,2)+"  correlation";
        else if constexpr(K==Kind::DeClick) legend=juce::String(lastRepairs)+"  repairs";
        else legend=juce::String(dials[0].getValue(),2)+" Hz";
        text(g,legend,head,16,cream,juce::Justification::centredRight);
        inner.removeFromTop(8);
        auto levels=inner.removeFromBottom(44);
        levelBar(g,levels.removeFromTop(22),"IN",input,mint);
        levelBar(g,levels,"OUT",output,skin.trace);
        auto annotation=inner.removeFromBottom(34);
        juce::String detail;
        if constexpr(K==Kind::Wide) detail="Side  "+db(side);
        else if constexpr(K==Kind::DeClick) detail=juce::String(processor.getLatencySamples())+" samples lookahead";
        else detail=K==Kind::Chorus?"3 voices":"Stereo sweep";
        text(g,detail,annotation,13,skin.paper.withAlpha(.77f));
        if constexpr(K!=Kind::Wide) {
            const bool repair=K==Kind::DeClick;
            auto legendBox=annotation.removeFromRight(repair?155:120);
            for(int channel=0;channel<2;++channel) {
                g.setColour(channel==0?skin.trace:mint);
                auto swatch=legendBox.removeFromLeft(16);
                g.fillRect(swatch.withSizeKeepingCentre(13,2));
                text(g,repair?(channel==0?"Input":"Output"):(channel==0?"Left":"Right"),
                     legendBox.removeFromLeft(repair?60:44),13,skin.paper.withAlpha(.77f));
            }
        }
        auto graph=inner.toFloat();
        g.setColour(skin.displayInk().darker(.22f));g.fillRoundedRectangle(graph,5);
        g.setColour(skin.paper.withAlpha(.12f));g.drawRoundedRectangle(graph,5,1);
        graph.reduce(12,12);
        g.saveState();g.reduceClipRegion(graph.toNearestInt());
        if constexpr(K==Kind::Wide) paintWide(g,graph);
        else if constexpr(K==Kind::DeClick) paintRepair(g,graph);
        else paintModulation(g,graph);
        g.restoreState();
    }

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
    DAW::graphics::VisualRepaint paintClock;
    void onPresentationTick(double delta) override {
        // A different receiver may be keeping the shared clock active.
        if(!clockActive || !isShowing()) return;
        advance(delta);
    }
    void paintWide(juce::Graphics& g,juce::Rectangle<float> a) {
        using namespace APEX::SpaceUI;
        const auto centre=a.getCentre();
        const float rx=a.getWidth()*.44f, ry=a.getHeight()*.42f;
        g.setColour(skin.paper.withAlpha(.12f));
        g.drawLine(centre.x-rx,centre.y,centre.x+rx,centre.y);
        g.drawLine(centre.x,centre.y-ry,centre.x,centre.y+ry);
        // Mid/side energy ellipse. Negative correlation tips energy towards Side.
        const float midAxis=ry*std::sqrt(std::clamp((1+corr)*.5f,0.f,1.f));
        const float sideAxis=rx*std::sqrt(std::clamp((1-corr)*.5f,0.f,1.f));
        for(int ring=3;ring>=1;--ring) {
            const float scale=ring/3.f;
            juce::Rectangle<float> ellipse(2*std::max(1.f,sideAxis*scale),2*std::max(1.f,midAxis*scale));
            ellipse=ellipse.withCentre(centre);
            g.setColour(skin.paper.withAlpha(.09f)); g.fillEllipse(ellipse);
            g.setColour(skin.trace.withAlpha(.35f)); g.drawEllipse(ellipse,1.2f);
        }
        text(g,juce::String(dials[0].getValue(),0)+"% width",a.toNearestInt().withHeight(18),12,juce::Colours::white);
    }
    void paintModulation(juce::Graphics& g,juce::Rectangle<float> a) {
        using namespace APEX::SpaceUI;
        const bool chorus=K==Kind::Chorus;
        const int voices=chorus?3:1;
        const double delay=dials[2].getValue(),depth=dials[1].getValue(),mix=dials[4].getValue()*.01;
        // Zoom around the base delay so a 2 ms chorus excursion is legible.
        const double halfRange=chorus ? 7.0 : std::max(.35,delay);
        const double bottomMs=std::max(0.,delay-halfRange), topMs=delay+halfRange;
        const double rate=dials[0].getValue(), spread=dials[3].getValue();
        const double visibleSeconds=std::clamp(1.5/rate,.5,4.);
        for(int i=1;i<4;++i) {
            g.setColour(skin.paper.withAlpha(.12f));
            g.drawHorizontalLine(int(a.getY()+a.getHeight()*i/4),a.getX(),a.getRight());
        }
        for(int channel=0;channel<2;++channel) for(int v=0;v<voices;++v) {
            juce::Path path;
            for(int i=0;i<=144;++i) {
                const float u=i/144.f;
                const double t=phase+u*visibleSeconds*rate;
                const double ms=Modulation::tapMs(chorus,t,v,channel,float(rate),
                                                  float(depth),float(delay),float(spread));
                const float x=a.getX()+u*a.getWidth(), y=a.getBottom()-float((ms-bottomMs)/(topMs-bottomMs))*a.getHeight();
                if(i==0)path.startNewSubPath(x,y);else path.lineTo(x,y);
            }
            const auto colour=channel==0?skin.trace:skin.paper;
            if (!::DAW::graphics::reduced()) {
                g.setColour(colour.withAlpha(.07f));g.strokePath(path,juce::PathStrokeType(7));
            }
            const float thickness=chorus?1.4f:1.2f+float(std::abs(spread)*.018);
            g.setColour(colour.withAlpha(float(.2+.75*mix)));g.strokePath(path,juce::PathStrokeType(thickness));
        }
        auto legend=a.toNearestInt().withHeight(15);
        text(g,juce::String(topMs,1)+" ms",legend,10,skin.paper.withAlpha(.77f));
        text(g,juce::String(visibleSeconds,1)+" s",legend,10,skin.paper.withAlpha(.77f),juce::Justification::centredRight);
    }
    void paintRepair(juce::Graphics& g,juce::Rectangle<float> a) {
        using namespace APEX::SpaceUI;
        g.setColour(skin.paper.withAlpha(.12f));
        for(int i=1;i<4;++i)g.drawHorizontalLine(int(a.getY()+i*a.getHeight()/4),a.getX(),a.getRight());
        for(int which=0;which<2;++which) {
            juce::Path path;
            for(size_t i=0;i<historyIn.size();++i) {
                const auto index=(historyWrite+i)%historyIn.size();
                const float amplitude=which==0?historyIn[index]:historyOut[index];
                const float x=a.getX()+float(i)*a.getWidth()/float(historyIn.size()-1);
                const float y=a.getBottom()-std::clamp((juce::Decibels::gainToDecibels(amplitude,-60.f)+60.f)/66.f,0.f,1.f)*a.getHeight()*.86f;
                if(i==0)path.startNewSubPath(x,y);else path.lineTo(x,y);
                if(which==0&&repairs[index]>0) {
                    g.setColour(skin.trace.withAlpha(.35f));g.drawLine(x,a.getY(),x,a.getBottom(),1);
                }
            }
            if (!::DAW::graphics::isLite())
            {
                if(which==1) {
                    auto fill=path; fill.lineTo(a.getBottomRight());fill.lineTo(a.getBottomLeft());fill.closeSubPath();
                    g.setGradientFill(juce::ColourGradient(skin.paper.withAlpha(.25f),a.getTopLeft(),
                        skin.paper.withAlpha(.025f),a.getBottomLeft(),false));g.fillPath(fill);
                }
            }
            g.setColour(which==0?skin.trace.withAlpha(.65f):skin.paper);g.strokePath(path,juce::PathStrokeType(which==0?1:2));
        }
        text(g,"INPUT / OUTPUT ENVELOPE",a.toNearestInt().withHeight(14),9,skin.paper.withAlpha(.77f));
    }
    Processor<K>& processor;APEX::SpaceUI::InstrumentEffectLook skin{
        K==Kind::Wide ? APEX::SpaceUI::haloFinish : K==Kind::Flanger ? APEX::SpaceUI::fluxFinish :
        K==Kind::DeClick ? APEX::SpaceUI::clickFinish : APEX::SpaceUI::bloomFinish};
    std::array<DAW::NativeParameterSlider,6> dials;
    std::array<std::unique_ptr<AP::SliderAttachment>,6> attachments;
    juce::TextButton previous,preset,next;juce::ToggleButton bypass,option;
    std::unique_ptr<AP::ButtonAttachment> bypassAttachment,optionAttachment;
    juce::Rectangle<int> plot,deck;int headerHeight=48;bool clockRegistered=false,clockActive=false;
    double phase=0; float side=0,corr=1;
    float input=0,output=0,idle=1;uint32_t lastSequence=0;uint64_t lastRepairs=0;
    std::array<float,96> historyIn{},historyOut{},repairs{};size_t historyWrite=0;
};
template<Kind K> inline juce::AudioProcessorEditor* Processor<K>::createEditor() {return new Editor<K>(*this);}
} // namespace APEX::EssentialFX

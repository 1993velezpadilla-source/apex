#pragma once
#include "../../../My DAW/DAW_Core/Source/BubblegumKnobCore/DialSlider.h"
#include "../../../My DAW/DAW_Core/Source/UICore/GraphicsQuality.h"
#include "../../../My DAW/DAW_Core/Source/PluginHostCore/ApexLitePluginPaint.h"
#include <juce_audio_processors/juce_audio_processors.h>
#include <array>
#include <memory>
#include <cmath>
#include <algorithm>
#include <atomic>
#include <functional>
#include "VoiceTools.h"

namespace apex::v3::native {
// Isolated native editor, using the canonical ThemeCore ApexTokens palette.
// Parameter attachments and host-notified gestures keep edits in processor state.
struct VoiceVisualSignal {
    RangeCapture rangeCapture;
    std::atomic<float> peak{0.f};
    std::atomic<bool> enabled{false};
    // -1 = no fresh update, 0 = no valid pitch, otherwise both MIDI notes
    // encoded in one atomic snapshot (detected+1 in high byte, target+1 low).
    std::atomic<int> notes{-1};
    std::atomic<float> cents{0.f};
    static int pack(int input,int target) noexcept {
        return input>=0&&input<=127&&target>=0&&target<=127?((input+1)<<8)|(target+1):0;
    }
    static int inputNote(int packed) noexcept {return packed>0?(packed>>8)-1:-1;}
    static int targetNote(int packed) noexcept {return packed>0?(packed&255)-1:-1;}
};
// Standalone-only header controls. Retain a 44-point touch width, with no
// permanently visible button rectangle. Text/title remain accessible.
class MonitorHeaderButton final : public juce::TextButton {
public:
    explicit MonitorHeaderButton(bool settings=false):isSettings(settings){}
    void setMonitorPowerState(bool live){
        setToggleState(live,juce::dontSendNotification);
        const auto name=live?"Bypass pitch correction":"Enable pitch correction";
        setButtonText(name);setTitle(name);setTooltip(name);
        repaint();
    }
    void paintButton(juce::Graphics& g,bool over,bool down) override {
        auto b=getLocalBounds().toFloat();
        if(over||down||hasKeyboardFocus(true)){
            g.setColour(juce::Colour(0xff212838));
            g.fillRoundedRectangle(b.reduced(3.f),5.f);
        }
        const auto c=b.getCentre();
        if(isSettings&&getButtonText()!="BACK"){
            const float radius=8.4f;
            juce::Path gear;
            for(int i=0;i<32;++i){
                const float a=juce::MathConstants<float>::twoPi*float(i)/32.f;
                const float r=(i%4==1||i%4==2)?radius:radius*.73f;
                const float x=c.x+std::cos(a)*r,y=c.y+std::sin(a)*r;
                if(i==0)gear.startNewSubPath(x,y);else gear.lineTo(x,y);
            }
            gear.closeSubPath();
            g.setColour(juce::Colour(over?0xfff2f4fa:0xffa6adbc));
            g.strokePath(gear,juce::PathStrokeType(1.2f));
            g.drawEllipse(c.x-3.f,c.y-3.f,6.f,6.f,1.2f);
        }else if(isSettings){
            g.setColour(juce::Colour(0xffa6adbc));
            g.setFont(juce::Font(juce::FontOptions(11.f)));
            g.drawFittedText("Back",getLocalBounds().reduced(3),juce::Justification::centred,1);
        }else{
            const bool live=getToggleState();
            const auto pink=juce::Colour(0xffff1678);
            const auto blue=juce::Colour(0xff00c8ff);
            const auto purple=juce::Colour(0xff813cff);
            const auto graphite=juce::Colour(0xff788292);
            juce::Path ring;
            ring.addCentredArc(c.x,c.y,8.f,8.f,0.f,.60f,juce::MathConstants<float>::twoPi-.60f,true);
            juce::Path stem;stem.startNewSubPath(c.x,c.y-10.f);stem.lineTo(c.x,c.y-1.f);
            const auto stroke=juce::PathStrokeType(1.65f,juce::PathStrokeType::curved,juce::PathStrokeType::rounded);
            if(live){
                if (::DAW::graphics::isLite())
                {
                    g.setColour(pink);
                    g.strokePath(ring,stroke);
                }
                else
                {
                    // Same APEX accent family as the Retune/Humanize/Flex dials.
                    // No animation or glow when monitoring is stopped.
                    juce::ColourGradient aura(pink.withAlpha(.17f),c.x-13.f,c.y,
                                             blue.withAlpha(.16f),c.x+13.f,c.y,false);
                    aura.addColour(.5,purple.withAlpha(.12f));
                    g.setGradientFill(aura);
                    g.fillEllipse(c.x-13.f,c.y-13.f,26.f,26.f);
                    juce::ColourGradient energy(pink,c.x-9.f,c.y,blue,c.x+9.f,c.y,false);
                    energy.addColour(.5,purple.interpolatedWith(pink,.45f));
                    g.setGradientFill(energy);g.strokePath(ring,stroke);
                }
                g.setColour(pink.interpolatedWith(juce::Colours::white,.38f));
                g.strokePath(stem,stroke);
            }else{
                g.setColour(graphite);
                g.strokePath(ring,stroke);g.strokePath(stem,stroke);
            }
        }
    }
private:
    bool isSettings;
};

class ResearchEditor final : public juce::AudioProcessorEditor, private juce::Timer {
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
        auto f=juce::Font(juce::FontOptions(n));
        return bold?f.boldened():f;
    }
    static juce::Font valueTypeface(float n){
        // Instrument readouts use fixed digit widths to avoid visual jitter.
        return juce::Font(juce::FontOptions(juce::Font::getDefaultMonospacedFontName(),n,juce::Font::plain));
    }
    static juce::Font captionTypeface(float n){
        return font(n,false).withExtraKerningFactor(.035f);
    }
    static constexpr int headerHeight=40;
    // A responsive two-column selector bank on tall displays uses real
    // touch area rather than decorative filler or oversize empty margins.
    static bool tallPortrait(int w,int h) noexcept {return h>=w*1.5f&&w>=300;}
    static float digitRunWidth(const juce::String& number,float h){
        float w=0.f;
        for(auto c:number)w+=(c=='.'?.34f:.76f)*h;
        return std::max(0.f,w-.12f*h);
    }
    // Original continuous-stroke instrument numerals. All digits share
    // an advance; their chamfered corners echo the APEX vector wordmark.
    static void drawInstrumentNumber(juce::Graphics& g,const juce::String& number,
                                     juce::Rectangle<float> area,float h){
        float x=area.getCentreX()-digitRunWidth(number,h)*.5f;
        const float y=area.getCentreY()-h*.5f;
        g.setColour(ink());
        for(auto c:number){
            if(c=='.'){
                g.fillRoundedRectangle(x+.035f*h,y+.86f*h,.13f*h,.13f*h,.025f*h);
                x+=.34f*h;continue;
            }
            juce::Path glyph;
            auto m=[&](float a,float b){glyph.startNewSubPath(a,b);};
            auto l=[&](float a,float b){glyph.lineTo(a,b);};
            switch(c){
                case '0':m(.15f,0);l(.47f,0);l(.62f,.15f);l(.62f,.85f);l(.47f,1);l(.15f,1);l(0,.85f);l(0,.15f);glyph.closeSubPath();break;
                case '1':m(.12f,.21f);l(.33f,0);l(.33f,1);m(.09f,1);l(.58f,1);break;
                case '2':m(0,.17f);l(.17f,0);l(.46f,0);l(.62f,.16f);l(.62f,.39f);l(0,.84f);l(0,1);l(.62f,1);break;
                case '3':m(0,.13f);l(.14f,0);l(.46f,0);l(.62f,.16f);l(.62f,.39f);l(.49f,.5f);l(.62f,.61f);l(.62f,.84f);l(.46f,1);l(.14f,1);l(0,.87f);m(.23f,.5f);l(.49f,.5f);break;
                case '4':m(.46f,0);l(0,.66f);l(.62f,.66f);m(.46f,.38f);l(.46f,1);break;
                case '5':m(.62f,0);l(0,0);l(0,.45f);l(.46f,.45f);l(.62f,.61f);l(.62f,.84f);l(.46f,1);l(.14f,1);l(0,.86f);break;
                case '6':m(.62f,.12f);l(.46f,0);l(.15f,0);l(0,.16f);l(0,.85f);l(.15f,1);l(.47f,1);l(.62f,.85f);l(.62f,.61f);l(.47f,.46f);l(.15f,.46f);l(0,.61f);break;
                case '7':m(0,0);l(.62f,0);l(.21f,1);break;
                case '8':m(.15f,.5f);l(0,.35f);l(0,.15f);l(.15f,0);l(.47f,0);l(.62f,.15f);l(.62f,.35f);l(.47f,.5f);l(.62f,.65f);l(.62f,.85f);l(.47f,1);l(.15f,1);l(0,.85f);l(0,.65f);glyph.closeSubPath();m(.15f,.5f);l(.47f,.5f);break;
                case '9':m(.62f,.39f);l(.47f,.54f);l(.15f,.54f);l(0,.39f);l(0,.15f);l(.15f,0);l(.47f,0);l(.62f,.15f);l(.62f,.84f);l(.46f,1);l(.15f,1);l(0,.88f);break;
                default:break;
            }
            glyph.applyTransform(juce::AffineTransform::scale(h).translated(x,y));
            g.strokePath(glyph,juce::PathStrokeType(std::max(1.f,h*.092f),juce::PathStrokeType::curved,juce::PathStrokeType::rounded));
            x+=.76f*h;
        }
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
        float voice=0.f;
        int notePair=0;
        float deviation=0.f;
        static juce::String noteName(int midi){
            static constexpr const char* names[]={"C","C#","D","D#","E","F","F#","G","G#","A","A#","B"};
            if(midi<0||midi>127)return {};
            return juce::String(names[midi%12])+juce::String(midi/12-1);
        }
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
            // Input-energy halo, independent of the parameter position.
            // Remains dark when no audio is received.
            if(voice>.005f){
                const float glow=voice*(hero?1.f:.48f);
                const float outer=radius+1.f;
                juce::Path edge;edge.addCentredArc(c.x,c.y,outer,outer,0.f,-1.75f,1.75f,true);
                if (::DAW::graphics::isLite())
                {
                    g.setColour(a.withAlpha(glow));
                    g.strokePath(edge,juce::PathStrokeType(1.7f));
                }
                else
                {
                    juce::ColourGradient spectrum(a.withAlpha(glow),r.getX(),c.y,
                        (hero?cyan():a).withAlpha(glow),r.getRight(),c.y,false);
                    if(hero)spectrum.addColour(.5,ink().withAlpha(glow*.65f));
                    g.setGradientFill(spectrum);
                    g.strokePath(edge,juce::PathStrokeType(6.f,juce::PathStrokeType::curved,juce::PathStrokeType::rounded));
                    g.setColour(base().withAlpha(.60f));g.strokePath(edge,juce::PathStrokeType(4.5f));
                    g.setGradientFill(spectrum);g.strokePath(edge,juce::PathStrokeType(1.7f));
                }
            }
            const auto face=r.reduced(d*.108f);
            if (::DAW::graphics::isLite())
            {
                ::APEX::LitePluginPaint::dial(g,c.x,c.y,radius*.86f,start,end,pos,a);
            }
            else
            {
                // Layered graphite construction, a directional metallic bevel
                // and satin face, drawn entirely with native JUCE geometry.
                g.setColour(juce::Colour(0xff020306));g.fillEllipse(r.translated(0,2));
                juce::ColourGradient rim(juce::Colour(0xff515a69),r.getX()+d*.28f,r.getY(),
                                          juce::Colour(0xff090c12),r.getRight()-d*.12f,r.getBottom(),false);
                rim.addColour(.12,juce::Colour(0xff343c49));
                rim.addColour(.38,juce::Colour(0xff191e28));
                rim.addColour(.72,juce::Colour(0xff10141c));
                rim.addColour(.90,juce::Colour(0xff282e39));
                g.setGradientFill(rim);g.fillEllipse(r);
                g.setColour(juce::Colour(0xff536174).withAlpha(.42f));g.drawEllipse(r.reduced(.6f),1.f);
                // Fine directional reflection follows the rim, not the value.
                juce::Path edgeLight;
                edgeLight.addCentredArc(c.x,c.y,radius-1.6f,radius-1.6f,0.f,-1.23f,.38f,true);
                juce::ColourGradient edgeMetal(ink().withAlpha(.04f),r.getX(),c.y,
                                             ink().withAlpha(.48f),c.x,r.getY(),false);
                g.setGradientFill(edgeMetal);
                g.strokePath(edgeLight,juce::PathStrokeType(std::max(1.f,d*.008f)));
                auto shoulder=r.reduced(d*.035f);
                g.setColour(juce::Colour(0xff080b11));g.fillEllipse(shoulder);
                auto ring=r.reduced(d*.052f);
                juce::ColourGradient metal(juce::Colour(0xff424d60),c.x,ring.getY(),
                                           juce::Colour(0xff111722),c.x,ring.getBottom(),false);
                metal.addColour(.36,juce::Colour(0xff293343));
                g.setGradientFill(metal);g.fillEllipse(ring);
                juce::ColourGradient satin(juce::Colour(0xff252c38),face.getX()+face.getWidth()*.32f,face.getY()+face.getHeight()*.16f,
                                           juce::Colour(0xff080b12),face.getRight(),face.getBottom(),true);
                satin.addColour(.30,juce::Colour(0xff1a202b));
                satin.addColour(.66,juce::Colour(0xff10141d));
                satin.addColour(.86,juce::Colour(0xff090c13));
                g.setGradientFill(satin);g.fillEllipse(face);
                // A broad, subdued reflection inside the dial gives depth without
                // adding chrome or motion to the controls.
                if(hero&&voice>.005f){
                    juce::Graphics::ScopedSaveState clip(g);
                    juce::Path disc;disc.addEllipse(face);g.reduceClipRegion(disc);
                    juce::ColourGradient bloom(magenta().withAlpha(voice*.095f),face.getX(),c.y,
                                              magenta().withAlpha(0.f),c.x,c.y,true);
                    g.setGradientFill(bloom);g.fillEllipse(face);
                    juce::ColourGradient cool(cyan().withAlpha(voice*.07f),face.getRight(),c.y,
                                              cyan().withAlpha(0.f),c.x,c.y,true);
                    g.setGradientFill(cool);g.fillEllipse(face);
                }
                g.setColour(juce::Colour(0xff04060a));g.drawEllipse(face,1.5f);
                juce::Path bevel;
                bevel.addCentredArc(c.x,c.y,face.getWidth()*.5f-1,face.getHeight()*.5f-1,0.f,-1.05f,1.05f,true);
                g.setColour(ink().withAlpha(.14f));g.strokePath(bevel,juce::PathStrokeType(1.f));
                // Restrained machined lip, with accent only at the lower edge.
                juce::Path lip;lip.addCentredArc(c.x,c.y,face.getWidth()*.5f-1,face.getHeight()*.5f-1,0.f,2.55f,3.73f,true);
                g.setColour(a.withAlpha(.28f+voice*.55f));g.strokePath(lip,juce::PathStrokeType(1.f+voice*1.5f));
            }
            if(hero&&voice>.005f){
                juce::Path energy;
                const float ir=face.getWidth()*.5f-3.f;
                if(ir>1.f){
                    energy.addCentredArc(c.x,c.y,ir,ir,0.f,3.14159f-voice*.95f,3.14159f+voice*.95f,true);
                    if (!::DAW::graphics::isLite())
                    {
                        g.setColour(magenta().withAlpha(voice*.26f));g.strokePath(energy,juce::PathStrokeType(7.f));
                        g.setColour(magenta().withAlpha(voice*.53f));g.strokePath(energy,juce::PathStrokeType(3.5f));
                    }
                    g.setColour(magenta().brighter(.30f).withAlpha(voice));g.strokePath(energy,juce::PathStrokeType(1.6f));
                }
            }
            if (!::DAW::graphics::isLite())
            {
                const float arcR=radius*.86f,stroke=std::max(2.5f,d*.043f);
                juce::Path track;track.addCentredArc(c.x,c.y,arcR,arcR,0,start,end,true);
                g.setColour(base());g.strokePath(track,juce::PathStrokeType(stroke+3.f));
                juce::ColourGradient trackShade(juce::Colour(0xff455061),c.x,r.getY(),
                                                juce::Colour(0xff202735),c.x,r.getBottom(),false);
                g.setGradientFill(trackShade);g.strokePath(track,juce::PathStrokeType(stroke));
                for(int tick=0;tick<=12;++tick){
                    const float t=start+(end-start)*float(tick)/12.f;
                    const float inner=arcR-stroke*.85f,outer=inner-std::max(2.f,d*.018f);
                    g.setColour(muted().withAlpha(tick%3==0?.42f:.18f));
                    g.drawLine(c.x+std::sin(t)*inner,c.y-std::cos(t)*inner,
                               c.x+std::sin(t)*outer,c.y-std::cos(t)*outer,1.f);
                }
                const float angle=start+juce::jlimit(0.f,1.f,pos)*(end-start);
                if(pos>0.f){
                    juce::Path active;active.addCentredArc(c.x,c.y,arcR,arcR,0,start,angle,true);
                    g.setColour(a.withAlpha(.08f));g.strokePath(active,juce::PathStrokeType(stroke+6.f));
                    g.setColour(a.withAlpha(.16f));g.strokePath(active,juce::PathStrokeType(stroke+2.f));
                    juce::ColourGradient energy(a.brighter(.28f),c.x,r.getY(),a.darker(.18f),c.x,r.getBottom(),false);
                    g.setGradientFill(energy);g.strokePath(active,juce::PathStrokeType(stroke));
                }
                const float dx=std::sin(angle),dy=-std::cos(angle);
                const auto px=c.x+dx*(arcR-stroke*.65f),py=c.y+dy*(arcR-stroke*.65f);
                const auto qx=c.x+dx*(arcR+stroke*.55f),qy=c.y+dy*(arcR+stroke*.55f);
                const float marker=std::max(2.f,d*.018f);
                g.setColour(a.withAlpha(.35f));g.drawLine(px,py,qx,qy,marker+3.f);
                g.setColour(a);g.drawLine(px,py,qx,qy,marker);
                g.setColour(a.interpolatedWith(ink(),.72f));g.drawLine(px,py,qx,qy,std::max(1.f,marker*.45f));
            }
            if(hero){
                // The center now has an upper pitch readout and a compact lower
                // Retune caption. Display the selected target, not a claim of
                // measured output pitch (retune/flex/humanize can limit correction).
                const int detected=VoiceVisualSignal::inputNote(notePair);
                const int target=VoiceVisualSignal::targetNote(notePair);
                const float nf=std::clamp(d*.15f,10.f,32.f);
                auto noteBox=face.withHeight(d*.19f).withY(c.y-d*.28f).reduced(d*.10f,0);
                if(target>=0){
                    const auto from=noteName(detected);
                    const auto to=noteName(target);
                    const auto noteFont=valueTypeface(nf);
                    const auto fromFont=valueTypeface(nf*.69f);
                    const int toW=int(std::ceil(noteFont.getStringWidthFloat(to)))+3;
                    const int fromW=int(std::ceil(fromFont.getStringWidthFloat(from)))+3;
                    const int arrowW=std::max(9,int(nf*.72f));
                    const int total=fromW+arrowW+toW+4;
                    if(detected!=target&&total<=noteBox.getWidth()){
                        auto row=noteBox.toNearestInt().withSizeKeepingCentre(total,noteBox.toNearestInt().getHeight());
                        g.setFont(fromFont);g.setColour(muted());g.drawText(from,row.removeFromLeft(fromW),juce::Justification::centred);
                        auto arrow=row.removeFromLeft(arrowW).toFloat();
                        const auto cp=arrow.getCentre();
                        juce::Path path;path.startNewSubPath(cp.x-4.f,cp.y);path.lineTo(cp.x+4.f,cp.y);
                        path.startNewSubPath(cp.x+1.f,cp.y-3.f);path.lineTo(cp.x+4.f,cp.y);path.lineTo(cp.x+1.f,cp.y+3.f);
                        g.setColour(cyan().withAlpha(.8f));g.strokePath(path,juce::PathStrokeType(1.15f));
                        g.setFont(noteFont);g.setColour(cyan());g.drawFittedText(to,row,juce::Justification::centred,1);
                    }else{
                        g.setFont(noteFont);g.setColour(cyan());g.drawFittedText(to,noteBox.toNearestInt(),juce::Justification::centred,1);
                    }
                    g.setColour(cyan().withAlpha(.52f));g.drawHorizontalLine(int(noteBox.getBottom()),c.x-d*.055f,c.x+d*.055f);
                }else{
                    g.setColour(muted().withAlpha(.45f));g.setFont(font(nf*.75f));
                    g.drawText("--",noteBox.toNearestInt(),juce::Justification::centred);
                }
                const auto meter=juce::Rectangle<float>(c.x-d*.22f,c.y+d*.105f,d*.44f,std::max(3.f,d*.018f));
                g.setColour(base());g.fillRoundedRectangle(meter,2.f);
                g.setColour(muted().withAlpha(.45f));
                for(int tick=-2;tick<=2;++tick){const float tx=meter.getCentreX()+tick*meter.getWidth()*.25f;g.drawVerticalLine(int(tx),meter.getY()-2.f,meter.getBottom()+2.f);}
                if(target>=0){
                    const float px=meter.getCentreX()+std::clamp(deviation/50.f,-1.f,1.f)*meter.getWidth()*.5f;
                    const auto tint=cyan().interpolatedWith(magenta(),std::min(1.f,std::abs(deviation)/50.f));
                    g.setColour(tint.withAlpha(.22f+voice*.35f));g.fillRoundedRectangle(juce::Rectangle<float>(std::min(px,meter.getCentreX()),meter.getY(),std::abs(px-meter.getCentreX()),meter.getHeight()),2.f);
                    g.setColour(tint);g.fillRoundedRectangle(juce::Rectangle<float>(px-2.f,meter.getY()-1.f,4.f,meter.getHeight()+2.f),2.f);
                }
                g.setColour(muted());g.setFont(captionTypeface(std::clamp(d*.057f,8.f,12.f)));
                g.drawFittedText("Retune speed",face.withHeight(d*.10f).withY(c.y+d*.14f).reduced(d*.09f,0).toNearestInt(),juce::Justification::centred,1);
            }
            const auto number=hero?juce::String(s.getValue(),1):juce::String(juce::roundToInt(s.getValue()*(s.getComponentID()=="tracking"?1.:100.)));
            const auto unit=juce::String(hero?" ms":s.getComponentID()=="tracking"?"":"%");
            const float valueSize=std::clamp(d*(hero?.125f:.17f),10.f,31.f);
            auto valueBounds=face.withHeight(d*.23f).withY(c.y-.115f*d).reduced(d*.04f,0);
            const auto uf=font(valueSize*.69f);
            const int uw=int(std::ceil(uf.getStringWidthFloat(unit)))+2;
            const float digitH=std::min(valueSize,std::max(1.f,(valueBounds.getWidth()-uw-5.f)/digitRunWidth(number,1.f)));
            const int nw=int(std::ceil(digitRunWidth(number,digitH)))+3;
            auto line=valueBounds.withSizeKeepingCentre(float(nw+uw+3),valueBounds.getHeight());
            drawInstrumentNumber(g,number,line.removeFromLeft(float(nw)),digitH);
            line.removeFromLeft(3.f);
            g.setColour(muted());g.setFont(uf);
            g.drawFittedText(unit,line.toNearestInt(),juce::Justification::centred,1);
        }
        juce::Font getComboBoxFont(juce::ComboBox& c) override{
            return valueFont(c);
        }
        // Layout the real JUCE label only as wide as its value; paint the
        // arrow adjacent to the measured string. Whole component is hit target.
        static juce::Font valueFont(const juce::ComboBox& c){
            float size=13.f;
            const float available=float(std::max(1,c.getWidth()-16));
            auto f=font(size,false);
            while(size>8.f&&f.getStringWidthFloat(c.getText())>available){size-=.5f;f=font(size,false);}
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
            const auto lf=captionTypeface(10.f);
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
    // Keep JUCE ComboBox attachments, keyboard/accessibility entry points and
    // actual item IDs. Replace only the platform popup presentation.
    class CompactChoice final : public juce::ComboBox {
    public:
        std::function<void()> onOpen;
        void showPopup() override {if(isEnabled()&&onOpen)onOpen();}
    };
    class ChoiceRow final : public juce::TextButton {
    public:
        juce::Colour tint{0xff00c8ff};
        void paintButton(juce::Graphics& g,bool over,bool down) override {
            auto r=getLocalBounds().toFloat().reduced(2.f,1.f);
            const bool selected=getToggleState();
            if(selected||over||down||hasKeyboardFocus(true)){
                g.setColour(tint.withAlpha(selected?.17f:.08f));
                g.fillRoundedRectangle(r,4.f);
            }
            if(selected){
                g.setColour(tint);
                g.fillRoundedRectangle(r.getX()+3.f,r.getCentreY()-6.f,2.f,12.f,1.f);
            }
            g.setColour(selected?ink():muted());
            g.setFont(font(13.f,selected));
            g.drawFittedText(getButtonText(),getLocalBounds().reduced(11,2),juce::Justification::centred,1,.85f);
        }
    };
    class ChoiceOverlay final : public juce::Component {
    public:
        juce::Rectangle<int> card;
        std::array<ChoiceRow,12> rows;
        std::function<void()> dismiss;
        ChoiceOverlay(){
            setWantsKeyboardFocus(true);
            for(size_t i=0;i<rows.size();++i){
                rows[i].setComponentID("choiceMenuItem"+juce::String(int(i+1)));
                addChildComponent(rows[i]);
            }
        }
        void paint(juce::Graphics& g) override{
            const auto b=card.toFloat();
            g.setColour(base().withAlpha(.78f));g.fillRoundedRectangle(b.translated(0.f,3.f),7.f);
            g.setColour(raised());g.fillRoundedRectangle(b,7.f);
            g.setColour(border().brighter(.2f));g.drawRoundedRectangle(b,7.f,1.f);
        }
        void mouseDown(const juce::MouseEvent& event) override{
            if(!card.contains(event.getPosition())&&dismiss)dismiss();
        }
        bool keyPressed(const juce::KeyPress& key) override{
            if(key==juce::KeyPress::escapeKey&&dismiss){dismiss();return true;}
            return false;
        }
    };
    class CalibrationButton final : public juce::TextButton {
    public:
        CalibrationButton():juce::TextButton("440.00 Hz"){
            setComponentID("settings");setTitle("A4 reference calibration");setTooltip("Adjust A4 concert pitch");
        }
        void paintButton(juce::Graphics& g,bool over,bool down) override{
            const auto b=getLocalBounds();
            if(over||down||getToggleState()||hasKeyboardFocus(true)){
                g.setColour(muted().withAlpha(.08f));g.fillRoundedRectangle(b.toFloat().reduced(2),5.f);
            }
            g.setColour(muted());g.setFont(captionTypeface(10.f));
            g.drawText("A4",b.withHeight(b.getHeight()/2),juce::Justification::centred);
            g.setColour(ink());g.setFont(font(11.f));
            g.drawFittedText(getButtonText(),b.withTrimmedTop(b.getHeight()/2).reduced(2,0),
                             juce::Justification::centred,1);
        }
    };
    class CalibrationCard final : public juce::Component {
    public:
        void paint(juce::Graphics& g) override{
            auto b=getLocalBounds().toFloat().reduced(1.f);
            g.setColour(raised());g.fillRoundedRectangle(b,8.f);
            g.setColour(border().brighter(.15f));g.drawRoundedRectangle(b,8.f,1.f);
            g.setColour(muted());g.setFont(captionTypeface(11.f));
            g.drawText("A4 REFERENCE",getLocalBounds().withHeight(23),juce::Justification::centred);
        }
    };
    VoiceVisualSignal& visual;
    Skin theme;
    int framesWithoutNote=0;
    float lastPaintedVoice=0.f;
    int visualPhase=0;
    bool pendingPitchPaint=false, pendingNeedlePaint=false;
    void timerCallback() override {
        if(!isShowing()){
            if(visual.enabled.load(std::memory_order_relaxed))refreshVisuals(false);
            if(analysis)stopLearn();
            visualPhase=0;
            return;
        }
        // Meter release, pitch expiry and Learn all depend on the 45 Hz clock.
        // Coalesce only painting, retaining changes until a frame is due.
        visualPhase+=::DAW::graphics::visualHz(45);
        const bool draw=visualPhase>=45;
        if(draw)visualPhase-=45;
        refreshVisuals(true,draw);
        if(analysis)pollLearn();
    }
    void refreshVisuals(bool visible,bool draw=true) {
        visual.enabled.store(visible,std::memory_order_relaxed);
        const float peak=visual.peak.exchange(0.f,std::memory_order_relaxed);
        const float target=visible?std::sqrt(std::clamp(peak,0.f,1.f)):0.f;
        const float next=theme.voice+(target-theme.voice)*(target>theme.voice?.68f:.20f);
        const float settled=!visible||next<.005f?0.f:next;
        const int fresh=visual.notes.exchange(-1,std::memory_order_relaxed);
        int nextPair=theme.notePair;
        if(!visible){nextPair=0;framesWithoutNote=0;}
        else if(fresh>=0){nextPair=fresh;framesWithoutNote=0;}
        else if(++framesWithoutNote>=5){nextPair=0;framesWithoutNote=5;}
        const bool notesChanged=nextPair!=theme.notePair;
        theme.notePair=nextPair;
        if(noteMaskParameter){const int mask=int(std::lround(noteMaskParameter->convertFrom0to1(noteMaskParameter->getValue())));if(mask!=pitchKeys.custom){pitchKeys.custom=mask;pendingPitchPaint=true;}}
        if(pitchKeys.pair!=nextPair){pitchKeys.pair=nextPair;pendingPitchPaint=true;}
        const float oldDeviation=theme.deviation;
        theme.deviation=nextPair>0?oldDeviation+(visual.cents.load(std::memory_order_relaxed)-oldDeviation)*.38f:0.f;
        // Advance the envelope on every tick. Quantize only the repaint
        // decision: quantizing the envelope itself stalls the release tail.
        theme.voice=settled;
        const bool levelChanged=std::abs(settled-lastPaintedVoice)>=.004f
                             ||(settled==0.f&&lastPaintedVoice!=0.f);
        pendingNeedlePaint|=notesChanged||std::abs(theme.deviation-oldDeviation)>.05f;
        if(visible&&!draw)return;
        if(visible){
            if(pendingPitchPaint)pitchKeys.repaint();
            if(levelChanged){
                lastPaintedVoice=settled;
                for(int i : {0, 1, 2, 4}) knobs[size_t(i)].repaint();
            }else if(pendingNeedlePaint)knobs[0].repaint();
        }else lastPaintedVoice=0.f;
        pendingPitchPaint=pendingNeedlePaint=false;
    }
    class PitchKeys final : public juce::Component {
    public:
        int pair=0, root=0, scale=0, custom=0;
        std::function<void(int)> choose;
        juce::Rectangle<float> keyBounds(int n) const {
            static constexpr int slots[]={0,1,2,3,4,6,7,8,9,10,11,12};
            const bool sharp=n==1||n==3||n==6||n==8||n==10;
            auto b=getLocalBounds().toFloat().reduced(3.f);
            const float unit=b.getWidth()/14.f, h=b.getHeight();
            return {b.getX()+unit*slots[n]+2.f,b.getY()+(sharp?0.f:h*.46f),
                    std::max(1.f,unit*2.f-4.f),h*(sharp?.43f:.54f)};
        }
        void paint(juce::Graphics& g) override {
            static constexpr const char* names[]={"C","C#","D","D#","E","F","F#","G","G#","A","A#","B"};
            const int input=VoiceVisualSignal::inputNote(pair), target=VoiceVisualSignal::targetNote(pair);
            for(int n=0;n<12;++n){
                const int rel=(n-root+12)%12;
                const bool allowed=custom!=0?(custom&(1<<n))!=0:scale==0||((scale==1?0xAB5:0x5AD)&(1<<rel))!=0;
                const bool active=input>=0&&input%12==n, corrected=target>=0&&target%12==n;
                auto b=keyBounds(n); const float radius=std::min(b.getWidth(),b.getHeight())*.43f;
                auto tint=juce::Colour(0xff16b9ad);
                if (::DAW::graphics::isLite())
                {
                    g.setColour(active?tint:allowed?juce::Colour(0xff126c68) : ::APEX::LitePluginPaint::control);
                }
                else
                {
                    if(active){g.setColour(tint.withAlpha(.22f));g.fillRoundedRectangle(b.expanded(2.f),radius+2.f);}
                    auto top=active?tint.brighter(.55f):allowed?juce::Colour(0xff126c68):juce::Colour(0xff242b37);
                    auto bottom=active?tint:allowed?juce::Colour(0xff103b40):juce::Colour(0xff111722);
                    g.setGradientFill(juce::ColourGradient(top,b.getCentreX(),b.getY(),bottom,b.getCentreX(),b.getBottom(),false));
                }
                g.fillRoundedRectangle(b,radius);
                g.setColour(corrected?cyan():active?ink():allowed?tint.withAlpha(.65f):border().brighter(.3f));
                g.drawRoundedRectangle(b.reduced(.5f),radius,corrected?1.8f:1.f);
                g.setColour(active?ink():allowed?ink().withAlpha(.9f):muted());
                g.setFont(font(std::clamp(b.getHeight()*.38f,8.f,13.f),true));
                g.drawText(names[n],b.toNearestInt(),juce::Justification::centred);
            }
        }
        void mouseUp(const juce::MouseEvent& e) override {
            for(int n=0;n<12;++n)if(keyBounds(n).contains(e.position)){if(choose)choose(n);break;}
        }
    };
    PitchKeys pitchKeys;
    juce::TextButton resetNotes{"Reset Notes"};
    juce::RangedAudioParameter* noteMaskParameter=nullptr;
    void setNoteMask(int mask){if(noteMaskParameter){noteMaskParameter->beginChangeGesture();noteMaskParameter->setValueNotifyingHost(noteMaskParameter->convertTo0to1(float(mask)));noteMaskParameter->endChangeGesture();}pitchKeys.custom=mask;pitchKeys.repaint();}
    std::array<::DAW::DialSlider,5> knobs;
    std::array<CompactChoice,3> choices;
    juce::TextButton styleButton{"Vocal Style"}, learnButton{"Learn Range"};
    std::array<juce::RangedAudioParameter*,3> styleParameters{};
    ChoiceOverlay quickMenu;
    std::unique_ptr<RangeAnalysis> analysis;
    unsigned idleTicks=0;
    int quickRows=0;
    int activeStyle() const {
        for(size_t i=0;i<vocalStyles.size();++i){
            const auto& s=vocalStyles[i];
            if(std::abs(knobs[0].getValue()-s.retuneMs)<.001 &&
               std::abs(knobs[1].getValue()-s.humanize)<.001 &&
               std::abs(knobs[2].getValue()-s.flex)<.001)return int(i);
        }
        return -1;
    }
    void layoutQuickMenu(){
        if(!quickRows)return;
        quickMenu.setBounds(getLocalBounds());
        auto card=panelBounds().reduced(5);
        const int h=std::max(1,std::min(44,(card.getHeight()-8)/quickRows));
        card=card.withSizeKeepingCentre(std::min(218,card.getWidth()),h*quickRows+8);
        quickMenu.card=card;
        auto items=card.reduced(4);
        for(int i=0;i<quickRows;++i)quickMenu.rows[size_t(i)].setBounds(items.removeFromTop(h));
        quickMenu.repaint();
    }
    void closeQuickMenu(){quickMenu.setVisible(false);quickRows=0;}
    void showQuickMenu(int suggestion=-1){
        dismissChoiceMenu();
        if(advanced)setAdvanced(false);
        const bool styles=suggestion<0;
        quickRows=styles?4:2;
        const int selected=activeStyle();
        for(size_t i=0;i<quickMenu.rows.size();++i){
            auto& row=quickMenu.rows[i];
            row.setVisible(int(i)<quickRows);
            if(!row.isVisible())continue;
            const bool cancel=int(i)==quickRows-1;
            const juce::String text=cancel?juce::String("Cancel"):styles?
                juce::String(vocalStyles[i].name)+"  /  "+juce::String(int(vocalStyles[i].retuneMs))+" ms":
                juce::String("Apply ")+choices[0].getItemText(suggestion);
            row.setButtonText(text);row.setTitle(text);
            row.setToggleState(styles&&!cancel&&int(i)==selected,juce::dontSendNotification);
            row.onClick=[this,cancel,suggestion,i]{
                closeQuickMenu();
                if(cancel)return;
                if(suggestion>=0){
                    choices[0].setSelectedId(suggestion+1,juce::sendNotificationSync);
                    return;
                }
                const auto& s=vocalStyles[i];
                const float values[]={s.retuneMs,s.humanize,s.flex};
                for(size_t k=0;k<styleParameters.size();++k){
                    auto* parameter=styleParameters[k];
                    if(!parameter)continue;
                    const auto v=parameter->convertTo0to1(values[k]);
                    if(parameter->getValue()==v)continue;
                    parameter->beginChangeGesture();
                    parameter->setValueNotifyingHost(v);
                    parameter->endChangeGesture();
                }
            };
        }
        layoutQuickMenu();
        quickMenu.setVisible(true);quickMenu.toFront(false);
        if(quickMenu.isShowing())quickMenu.grabKeyboardFocus();
    }
    void stopLearn(const juce::String& text="Learn Range"){
        visual.rangeCapture.stop();analysis.reset();
        learnButton.setButtonText(text);
        learnButton.setToggleState(false,juce::dontSendNotification);
    }
    void toggleLearn(){
        if(analysis){stopLearn();return;}
        if(advanced)setAdvanced(false);
        analysis=std::make_unique<RangeAnalysis>(knobs[4].getValue());
        idleTicks=0;
        visual.rangeCapture.start();
        learnButton.setToggleState(true,juce::dontSendNotification);
        learnButton.setButtonText("Sing 5 s");
    }
    void pollLearn(){
        const auto before=analysis->observations();
        const auto status=analysis->poll(visual.rangeCapture);
        const auto done=analysis->observations();
        if(status==RangeAnalysis::Status::interrupted ||
           (done==before&&++idleTicks>225)){
            stopLearn("Retry Learn");return;
        }
        if(status==RangeAnalysis::Status::complete){
            const auto result=analysis->suggestion();
            stopLearn(result?"Learn Range":"Retry Learn");
            if(result)showQuickMenu(int(*result));
            return;
        }
        if(done!=before){
            idleTicks=0;
            if(done/100!=before/100)learnButton.setButtonText("Sing "+juce::String(5-int(done/100))+" s");
        }
    }
    ChoiceOverlay choiceOverlay;
    int openChoice=-1;
    std::array<juce::Label,3> labels;
    CalibrationButton settings;
    CalibrationCard calibrationCard;
    juce::TextButton resetA4{"Reset 440 Hz"};
    std::array<std::unique_ptr<SliderAttachment>,5> sliderLinks;
    std::array<std::unique_ptr<ComboAttachment>,3> comboLinks;
    bool advanced=false;
    void layoutChoiceMenu(){
        if(openChoice<0)return;
        choiceOverlay.setBounds(getLocalBounds());
        const auto& box=choices[size_t(openChoice)];
        const int count=box.getNumItems();
        auto safe=panelBounds().getIntersection(getLocalBounds()).reduced(6);
        constexpr int rowH=44,pad=4;
        const int columns=openChoice==1?(safe.getHeight()>=6*rowH+2*pad?2:3):1;
        const int rows=(count+columns-1)/columns;
        const int width=std::min(safe.getWidth(),openChoice==0?152:openChoice==2?120:columns*88+2*pad);
        const int height=rows*rowH+2*pad;
        const int x=juce::jlimit(safe.getX(),std::max(safe.getX(),safe.getRight()-width),box.getBounds().getCentreX()-width/2);
        const int y=juce::jlimit(safe.getY(),std::max(safe.getY(),safe.getBottom()-height),box.getY()-height-5);
        choiceOverlay.card={x,y,width,height};
        const auto inner=choiceOverlay.card.reduced(pad);
        for(int i=0;i<count;++i){
            const int col=i/rows,row=i%rows;
            const int x0=inner.getX()+inner.getWidth()*col/columns;
            const int x1=inner.getX()+inner.getWidth()*(col+1)/columns;
            choiceOverlay.rows[size_t(i)].setBounds(x0,inner.getY()+row*rowH,x1-x0,rowH);
        }
        choiceOverlay.repaint();
    }
    void openChoiceMenu(int index){
        if(analysis)stopLearn();
        if(openChoice==index)return;
        dismissChoiceMenu();
        if(advanced)setAdvanced(false);
        openChoice=index;
        auto& box=choices[size_t(index)];
        for(size_t i=0;i<choiceOverlay.rows.size();++i){
            auto& row=choiceOverlay.rows[i];
            const bool used=int(i)<box.getNumItems();
            row.setVisible(used);
            if(!used)continue;
            const int id=box.getItemId(int(i));
            row.tint=accent(index);
            row.setButtonText(box.getItemText(int(i)));
            row.setTitle("Choose "+box.getItemText(int(i)));
            row.setToggleState(id==box.getSelectedId(),juce::dontSendNotification);
            row.onClick=[this,index,id]{
                dismissChoiceMenu();
                choices[size_t(index)].setSelectedId(id,juce::sendNotificationSync);
            };
        }
        layoutChoiceMenu();
        choiceOverlay.setVisible(true);choiceOverlay.toFront(false);
        if(choiceOverlay.isShowing())choiceOverlay.grabKeyboardFocus();
    }
    // Original geometric wordmark, built from four connected-style glyphs.
    // No font dependency, no external logo asset, no raster decoration.
    static void wordmark(juce::Graphics& g,juce::Rectangle<float> b){
        juce::Path mark;
        // A: chamfered apex and crossbar, P: squared bowl, E: stepped arms, X: diagonal.
        mark.startNewSubPath(0.f,15.f);mark.lineTo(7.f,1.f);mark.lineTo(14.f,15.f);
        mark.startNewSubPath(3.4f,9.f);mark.lineTo(10.6f,9.f);
        mark.startNewSubPath(19.f,15.f);mark.lineTo(19.f,1.f);mark.lineTo(29.f,1.f);
        mark.lineTo(32.f,4.f);mark.lineTo(32.f,7.f);mark.lineTo(29.f,10.f);mark.lineTo(19.f,10.f);
        mark.startNewSubPath(49.f,1.f);mark.lineTo(37.f,1.f);mark.lineTo(37.f,15.f);mark.lineTo(49.f,15.f);
        mark.startNewSubPath(37.f,8.f);mark.lineTo(46.f,8.f);
        mark.startNewSubPath(54.f,1.f);mark.lineTo(67.f,15.f);
        mark.startNewSubPath(67.f,1.f);mark.lineTo(54.f,15.f);
        mark.applyTransform(juce::AffineTransform::scale(b.getWidth()/67.f,b.getHeight()/15.f)
                            .translated(b.getX(),b.getY()));
        if (::DAW::graphics::isLite())
        {
            g.setColour(::APEX::LitePluginPaint::ink);
        }
        else
        {
            juce::ColourGradient metal(ink(),b.getX(),b.getY(),muted(),b.getX(),b.getBottom(),false);
            g.setGradientFill(metal);
        }
        g.strokePath(mark,juce::PathStrokeType(std::max(1.1f,b.getHeight()*.115f),juce::PathStrokeType::mitered,juce::PathStrokeType::square));
    }
public:
    ResearchEditor(juce::AudioProcessor& processor,juce::AudioProcessorValueTreeState& state,VoiceVisualSignal& signal)
        :juce::AudioProcessorEditor(processor),visual(signal){
        setLookAndFeel(&theme);
        const std::array<const char*,5> ids{"retune","humanize","flex","a4","tracking"};
        const std::array<const char*,5> names{"Retune Speed","Humanize","Flex Tune","A4 Reference","Tracking"};
        for(size_t i=0;i<knobs.size();++i){
            auto& k=knobs[i];k.setName(names[i]);k.setTitle(names[i]);k.setComponentID(ids[i]);
            k.setSliderStyle(i==3?juce::Slider::LinearHorizontal:juce::Slider::RotaryVerticalDrag);
            k.setTextBoxStyle(i==3?juce::Slider::TextBoxRight:juce::Slider::NoTextBox,false,90,28);
            k.setDoubleClickReturnValue(true,i==0?20.:i==3?440.:i==4?50.:0.);
            if(i==0)k.setTextValueSuffix(" ms");
            if(i==3)k.setTextValueSuffix(" Hz");
            addAndMakeVisible(k);
            if(i<styleParameters.size())styleParameters[i]=state.getParameter(ids[i]);
            sliderLinks[i]=std::make_unique<SliderAttachment>(state,ids[i],k);
            if(i==3){
                k.textFromValueFunction=[](double v){return juce::String(v,2);};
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
            c.setScrollWheelEnabled(false);
            c.onOpen=[this,i]{openChoiceMenu(int(i));};
            comboLinks[i]=std::make_unique<ComboAttachment>(state,choiceIds[i],c);
        }
        for(size_t i=0;i<labels.size();++i){
            auto& l=labels[i];l.setText(i==0?"Humanize":i==1?"Flex tune":"Tracking",juce::dontSendNotification);
            l.setJustificationType(juce::Justification::centred);l.setColour(juce::Label::textColourId,muted());
            l.setFont(captionTypeface(12.f));l.setInterceptsMouseClicks(false,false);addAndMakeVisible(l);
        }
        addAndMakeVisible(settings);
        settings.onClick=[this]{setAdvanced(!advanced);};
        addChildComponent(calibrationCard);calibrationCard.setComponentID("a4Card");
        addAndMakeVisible(resetA4);resetA4.setComponentID("resetA4");
        resetA4.setColour(juce::TextButton::buttonColourId,raised());
        resetA4.setColour(juce::TextButton::textColourOffId,ink());
        resetA4.onClick=[this]{knobs[3].setValue(440.,juce::sendNotificationSync);};
        addAndMakeVisible(styleButton);addAndMakeVisible(learnButton);
        styleButton.setComponentID("vocalStyle");learnButton.setComponentID("learnRange");
        styleButton.setColour(juce::TextButton::buttonColourId,raised());
        learnButton.setColour(juce::TextButton::buttonColourId,raised());
        learnButton.setColour(juce::TextButton::buttonOnColourId,cyan().darker(.6f));
        styleButton.setTooltip("Choose a correction intensity without changing the key or scale");
        learnButton.setTooltip("Sing or play a solo vocal for five seconds. Tap again to cancel.");
        styleButton.onClick=[this]{if(analysis)stopLearn();showQuickMenu();};
        learnButton.onClick=[this]{toggleLearn();};
        quickMenu.setComponentID("vocalToolsMenu");
        quickMenu.dismiss=[this]{closeQuickMenu();};
        for(size_t i=0;i<quickMenu.rows.size();++i)
            quickMenu.rows[i].setComponentID("vocalAction"+juce::String(int(i+1)));
        addChildComponent(quickMenu);
        addAndMakeVisible(pitchKeys);
        pitchKeys.setTitle("Live chromatic pitch keyboard; tap to toggle correction note");
        noteMaskParameter=state.getParameter("noteMask");
        addAndMakeVisible(resetNotes);resetNotes.setColour(juce::TextButton::buttonColourId,raised());resetNotes.onClick=[this]{setNoteMask(0);};
        pitchKeys.choose=[this](int n){int mask=pitchKeys.custom;if(mask==0){const int baseMask=pitchKeys.scale==1?0xAB5:pitchKeys.scale==2?0x5AD:0xFFF;mask=((baseMask<<pitchKeys.root)|(baseMask>>(12-pitchKeys.root)))&0xFFF;}const int next=mask^(1<<n);if(next!=0)setNoteMask(next);};
        for(auto& choice:choices)choice.onChange=[this]{if(pitchKeys.root!=choices[1].getSelectedId()-1||pitchKeys.scale!=choices[2].getSelectedId()-1)setNoteMask(0);pitchKeys.root=std::max(0,choices[1].getSelectedId()-1);pitchKeys.scale=std::max(0,choices[2].getSelectedId()-1);pitchKeys.repaint();resized();repaint();};
        pitchKeys.root=std::max(0,choices[1].getSelectedId()-1);
        pitchKeys.scale=std::max(0,choices[2].getSelectedId()-1);
        knobs[3].onValueChange=[this]{
            settings.setButtonText(juce::String(knobs[3].getValue(),2)+" Hz");
            resized();repaint();
        };
        settings.setButtonText(juce::String(knobs[3].getValue(),2)+" Hz");
        choiceOverlay.setComponentID("choiceMenu");
        choiceOverlay.dismiss=[this]{dismissChoiceMenu();};
        addChildComponent(choiceOverlay);
        setWantsKeyboardFocus(true);
        setResizable(true,true);setResizeLimits(300,220,1600,1200);setSize(420,520);setAdvanced(false);startTimerHz(45);
    }
    ~ResearchEditor() override{stopTimer();visual.rangeCapture.stop();visual.enabled.store(false,std::memory_order_relaxed);visual.peak.store(0.f,std::memory_order_relaxed);visual.notes.store(0,std::memory_order_relaxed);setLookAndFeel(nullptr);}
    void dismissChoiceMenu(){
        const int old=openChoice;openChoice=-1;
        choiceOverlay.setVisible(false);
        if(old>=0)choices[size_t(old)].hidePopup();
    }
    void visibilityChanged() override {
        if(!isVisible()){dismissChoiceMenu();closeQuickMenu();stopLearn();}
    }
    bool choiceMenuGeometryValid() const {
        if(openChoice<0||!choiceOverlay.isVisible())return false;
        const auto card=choiceOverlay.card;
        if(!getLocalBounds().contains(card)||!panelBounds().contains(card))return false;
        const auto& box=choices[size_t(openChoice)];
        for(size_t i=0;i<choiceOverlay.rows.size();++i){
            const auto& row=choiceOverlay.rows[i];
            if(row.isVisible()!=(int(i)<box.getNumItems()))return false;
            if(!row.isVisible())continue;
            if(row.getButtonText()!=box.getItemText(int(i))||!card.contains(row.getBounds())||
               row.getHeight()!=44||row.getWidth()<44)return false;
            for(size_t j=0;j<i;++j)if(choiceOverlay.rows[j].getBounds().intersects(row.getBounds()))return false;
        }
        return true;
    }
    int visibleChoiceCount() const {
        int count=0;for(const auto& row:choiceOverlay.rows)if(row.isVisible())++count;
        return choiceOverlay.isVisible()?count:0;
    }
    void setAdvanced(bool open){
        if(open){dismissChoiceMenu();if(analysis)stopLearn();}
        advanced=open;
        calibrationCard.setVisible(open);
        knobs[3].setVisible(open);resetA4.setVisible(open);
        settings.setToggleState(open,juce::dontSendNotification);
        settings.setTitle(open?"Close A4 calibration":"A4 reference calibration");
        resized();
        if(open){
            calibrationCard.toFront(false);
            knobs[3].toFront(false);resetA4.toFront(false);
            settings.toFront(false);
        }
        repaint();
    }
    bool keyPressed(const juce::KeyPress& key) override {
        if(quickRows&&key==juce::KeyPress::escapeKey){closeQuickMenu();return true;}
        if(analysis&&key==juce::KeyPress::escapeKey){stopLearn();return true;}
        if(openChoice>=0&&key==juce::KeyPress::escapeKey){dismissChoiceMenu();return true;}
        if(advanced&&key==juce::KeyPress::escapeKey){setAdvanced(false);return true;}
        return juce::AudioProcessorEditor::keyPressed(key);
    }
    bool isAdvanced() const noexcept{return advanced;}
    // The linked research harness renders off-screen snapshots. Consume the
    // same actual processor telemetry through the normal GUI refresh path.
    void refreshEvidenceFrame(){refreshVisuals(true);}
    int displayedNotePair() const noexcept{return theme.notePair;}
    float displayedVoiceLevel() const noexcept{return theme.voice;}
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
    juce::Rectangle<int> panelBounds() const {
        auto frame=getLocalBounds().reduced(5);
        auto content=knobs[0].getBounds().getUnion(knobs[1].getBounds()).getUnion(knobs[2].getBounds()).getUnion(knobs[4].getBounds());
        for(const auto& choice:choices)content=content.getUnion(choice.getBounds());
        content=content.getUnion(settings.getBounds()).getUnion(pitchKeys.getBounds());
        if(advanced)content=content.getUnion(calibrationCard.getBounds());
        if(getWidth()>getHeight()*1.15f){
            const int w=std::min(frame.getWidth(),std::max(300,content.getWidth()+28));
            frame=frame.withSizeKeepingCentre(w,frame.getHeight());
        }
        if(!content.isEmpty())frame.setBottom(std::min(frame.getBottom(),content.getBottom()+12));
        return frame;
    }
    static juce::Rectangle<int> monitorHeaderBounds(juce::Rectangle<int> frame,bool settings) noexcept{
        return {settings?frame.getRight()-49:frame.getX()+5,frame.getY()+1,44,36};
    }
    void paint(juce::Graphics& g) override{
        g.fillAll(base());
        auto b=panelBounds().toFloat();
        if(b.isEmpty())return;
        if (::DAW::graphics::isLite())
        {
            ::APEX::LitePluginPaint::plate(g,b);
            if(!g.clipRegionIntersects(b.withHeight(float(headerHeight)).getSmallestIntegerContainer())) return;
        }
        else
        {
            juce::ColourGradient chassis(juce::Colour(0xff101521),b.getCentreX(),b.getY(),
                                        panel(),b.getCentreX(),b.getBottom(),false);
            chassis.addColour(.30,panel());
            g.setGradientFill(chassis);g.fillRoundedRectangle(b,9.f);
            g.setColour(border().brighter(.12f));g.drawRoundedRectangle(b,9.f,1.f);
        }
        // One-line instrument header. All corner strokes and the old eye are gone.
        const auto productFont=font(16.f,true).withExtraKerningFactor(.065f);
        const int productW=int(std::ceil(productFont.getStringWidthFloat("Live Tune")))+3;
        const float total=78.f+float(productW)+5.f+21.f;
        const float x=b.getCentreX()-total*.5f;
        const float y=b.getY()+9.f;
        wordmark(g,{x,y+4.f,62.f,14.f});
        g.setColour(border().brighter(.23f));g.drawVerticalLine(int(x+69.f),y+2.f,y+20.f);
        if (::DAW::graphics::isLite())
        {
            g.setColour(ink());g.setFont(productFont);
        }
        else
        {
            juce::ColourGradient titleMetal(ink(),x+78.f,y,muted(),x+78.f,y+23.f,false);
            g.setGradientFill(titleMetal);g.setFont(productFont);
        }
        g.drawText("Live Tune",int(x+78.f),int(y),productW,23,juce::Justification::centredLeft);
        auto rev=juce::Rectangle<float>(x+78.f+productW+5.f,y+4.f,21.f,14.f);
        g.setColour(magenta().withAlpha(.085f));g.fillRoundedRectangle(rev,3.f);
        g.setColour(magenta().interpolatedWith(ink(),.34f));g.setFont(valueTypeface(10.f));g.drawText("V3",rev.toNearestInt(),juce::Justification::centred);
        // A single recessed seam, no decorative neon corner marks.
        g.setColour(border());g.drawHorizontalLine(int(b.getY())+headerHeight-3,b.getX()+10,b.getRight()-10);
    }
    // Widths follow the currently selected string, not the full editor width.
    int utilityWidth(const juce::ComboBox& c) const {
        const auto label=juce::String(choiceIndex(c)==0?"RANGE":choiceIndex(c)==1?"KEY":"SCALE");
        const int top=17+int(std::ceil(captionTypeface(10.f).getStringWidthFloat(label)));
        const int bottom=14+int(std::ceil(font(13.f,false).getStringWidthFloat(c.getText())));
        return std::max({44,top+6,bottom+6});
    }
    void resized() override{
        auto body=getLocalBounds().reduced(10);
        body.removeFromTop(headerHeight-2);
        if(body.isEmpty())return;
        const bool tall=tallPortrait(getWidth(),getHeight());
        const int utilityH=tall?54:44;
        constexpr int labelH=16;
        constexpr int gap=8;
        std::array<int,4> widths{utilityWidth(choices[0]),utilityWidth(choices[1]),
                                 utilityWidth(choices[2]),78};
        int total=widths[0]+widths[1]+widths[2]+widths[3]+3*gap;
        // Preserve invisible touch targets and fit long enharmonic/range names
        // without wasting screen width. Only wrap A4 when genuinely necessary.
        const bool wrap=total>body.getWidth();
        int rowWidth=wrap?widths[0]+widths[1]+widths[2]+2*gap:total;
        while(rowWidth>body.getWidth()){
            auto largest=std::max_element(widths.begin(),widths.begin()+3);
            if(*largest<=44)break;
            --*largest;--rowWidth;
        }
        const int utilityTotal=utilityH+((wrap||tall)?utilityH:0)+(tall?6:0);
        const bool landscape=getWidth()>getHeight()*1.15f;
        const int toolsH=std::clamp((body.getHeight()-utilityTotal)/5,22,44);
        const int keysH=std::clamp(body.getHeight()/6,38,82)+toolsH;
        const int available=std::max(1,body.getHeight()-utilityTotal-12-keysH);
        int heroD=0,sideD=0,knobHeight=0;
        if(landscape){
            heroD=std::max(1,std::min(available, (body.getWidth()-3*gap)*100/280));
            sideD=std::max(1,heroD*60/100);
            knobHeight=std::max(heroD,sideD+labelH);
        }else{
            const int sideRatio=tall?54:48;
            heroD=std::max(1,std::min(body.getWidth()*(tall?82:73)/100,(available-labelH-gap)*100/(100+sideRatio)));
            sideD=std::max(1,std::min(heroD*sideRatio/100,(body.getWidth()-2*gap)/3));
            knobHeight=heroD+gap+labelH+sideD;
        }
        const int clusterH=std::min(body.getHeight(),knobHeight+12+keysH+utilityTotal);
        auto cluster=body.withSizeKeepingCentre(body.getWidth(),clusterH);
        // Anchor the instruments just below the header in both orientations.
        // Do not vertically center a short control group inside a tall panel.
        cluster.setY(body.getY()+std::min(3,std::max(0,body.getHeight()-clusterH)));
        auto knobArea=cluster.removeFromTop(knobHeight);
        auto side=[&](juce::Rectangle<int> bounds,int i){
            labels[size_t(i==4?2:i-1)].setBounds(bounds.removeFromTop(labelH));
            knobs[size_t(i)].setBounds(bounds);
        };
        if(landscape){
            const int clusterW=heroD+3*sideD+3*gap;
            auto row=knobArea.withSizeKeepingCentre(clusterW,knobHeight);
            side(row.removeFromLeft(sideD).withSizeKeepingCentre(sideD,sideD+labelH),1);
            row.removeFromLeft(gap);
            knobs[0].setBounds(row.removeFromLeft(heroD).withSizeKeepingCentre(heroD,heroD));
            row.removeFromLeft(gap);
            side(row.removeFromLeft(sideD).withSizeKeepingCentre(sideD,sideD+labelH),2);
            row.removeFromLeft(gap);
            side(row.removeFromLeft(sideD).withSizeKeepingCentre(sideD,sideD+labelH),4);
        }else{
            knobs[0].setBounds(knobArea.removeFromTop(heroD).withSizeKeepingCentre(heroD,heroD));
            knobArea.removeFromTop(gap);
            const int sideGap=gap;
            auto row=knobArea.withSizeKeepingCentre(3*sideD+2*sideGap,labelH+sideD);
            side(row.removeFromLeft(sideD),1);
            row.removeFromLeft(sideGap);
            side(row.removeFromLeft(sideD),2);
            row.removeFromLeft(sideGap);
            side(row.removeFromLeft(sideD),4);
        }
        cluster.removeFromTop(6);
        auto keysRow=cluster.removeFromTop(keysH);
        const int toolsW=std::min(418,keysRow.getWidth());
        auto tools=keysRow.removeFromTop(toolsH).withSizeKeepingCentre(toolsW,toolsH);
        const int toolWidth=toolsW/3;
        styleButton.setBounds(tools.removeFromLeft(toolWidth).reduced(2,1));
        learnButton.setBounds(tools.removeFromLeft(toolWidth).reduced(2,1));
        resetNotes.setBounds(tools.reduced(2,1));
        pitchKeys.setBounds(keysRow.withSizeKeepingCentre(std::min(keysRow.getWidth(),440),keysH-toolsH));
        cluster.removeFromTop(6);
        if(tall){
            const int colW=(std::min(body.getWidth(),360)-gap)/2;
            auto row=cluster.removeFromTop(utilityH).withSizeKeepingCentre(2*colW+gap,utilityH);
            choices[0].setBounds(row.removeFromLeft(colW));row.removeFromLeft(gap);
            choices[1].setBounds(row);
            cluster.removeFromTop(6);
            row=cluster.removeFromTop(utilityH).withSizeKeepingCentre(2*colW+gap,utilityH);
            choices[2].setBounds(row.removeFromLeft(colW));row.removeFromLeft(gap);
            settings.setBounds(row);
        }else{
            auto row=cluster.removeFromTop(utilityH).withSizeKeepingCentre(rowWidth,utilityH);
            for(size_t i=0;i<3;++i){
                choices[i].setBounds(row.removeFromLeft(widths[i]));
                if(i<2||!wrap)row.removeFromLeft(gap);
            }
            if(wrap)settings.setBounds(cluster.removeFromTop(utilityH).withSizeKeepingCentre(78,utilityH));
            else settings.setBounds(row.removeFromLeft(widths[3]));
        }
        if(advanced){
            const int cardW=std::min(258,body.getWidth());
            const int cardH=100;
            // Prefer the unused space below the utility row when available.
            // Otherwise anchor above it, without ever extending outside the editor.
            const int below=settings.getBottom()+4;
            const int lastY=std::max(body.getY(),getHeight()-cardH-8);
            const int cardY=below<=lastY?below:
                juce::jlimit(body.getY(),lastY,settings.getY()-cardH-4);
            auto card=juce::Rectangle<int>((getWidth()-cardW)/2,cardY,cardW,cardH);
            calibrationCard.setBounds(card);
            auto inner=card.reduced(10);inner.removeFromTop(14);
            knobs[3].setBounds(inner.removeFromTop(32));
            resetA4.setBounds(inner.removeFromTop(32).withSizeKeepingCentre(132,30));
        }
        layoutChoiceMenu();layoutQuickMenu();
    }
};
}

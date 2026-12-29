#pragma once
#include "../UICore/GraphicsQuality.h"
#include <JuceHeader.h>
#include "../PluginHostCore/ApexLitePluginPaint.h"
#include "KeyEstimate.h"

namespace APEX::AutoKey::Panel {
using Rect = juce::Rectangle<float>;
using Colour = juce::Colour;

inline void label(juce::Graphics& g, const juce::String& value, Rect r, float size,
                  Colour ink, int style=juce::Font::plain, float spacing=0,
                  juce::Justification align=juce::Justification::centredLeft)
{
    g.setFont(juce::Font(juce::FontOptions(size,style)).withExtraKerningFactor(spacing));
    g.setColour(ink);
    g.drawText(value,r,align,false);
}

inline void brushedMetal(juce::Graphics& g, Rect bounds)
{
    if (::DAW::graphics::isLite())
    {
        LitePluginPaint::plate(g,bounds);
    }
    else
    {
        juce::ColourGradient finish(Colour(0xff444348),bounds.getTopLeft(),
                                    Colour(0xff25232a),bounds.getBottomRight(),false);
        finish.addColour(.24,Colour(0xff39373c));
        finish.addColour(.75,Colour(0xff302f34));
        g.setGradientFill(finish);
        g.fillRect(bounds);
        for(int y=1;y<bounds.getBottom();y+=3) {
            g.setColour(juce::Colours::white.withAlpha(y%4==0?.021f:.011f));
            g.drawHorizontalLine(y,bounds.getX(),bounds.getRight());
        }
    }
}

inline void screw(juce::Graphics& g, juce::Point<float> centre)
{
    Rect r(7,7); r=r.withCentre(centre);
    g.setColour(Colour(0xff1b191f)); g.fillEllipse(r.expanded(1));
    g.setGradientFill(juce::ColourGradient(Colour(0xff97959a),r.getTopLeft(),
                                          Colour(0xff4a484e),r.getBottomRight(),false));
    g.fillEllipse(r);
    g.setColour(Colour(0xff27252a));
    g.drawLine(centre.x-1.7f,centre.y+1.7f,centre.x+1.7f,centre.y-1.7f,1.3f);
}

class Button final : public juce::TextButton {
public:
    explicit Button(bool primary) : send(primary) {}
    void paintButton(juce::Graphics& g,bool over,bool down) override {
        const bool active=isEnabled();
        auto r=getLocalBounds().toFloat().reduced(1.2f);
        if (::DAW::graphics::isLite())
        {
            auto fill = send && active ? Colour(0xffed9abc) : LitePluginPaint::control;
            LitePluginPaint::plate(g,r,down?fill.darker(.15f):over?fill.brighter(.12f):fill,
                                   hasKeyboardFocus(true)?LitePluginPaint::ink:LitePluginPaint::edge);
        }
        else
        {
            const auto top=send && active ? Colour(0xffed9abc) : Colour(0xff45434a);
            const auto bottom=send && active ? Colour(0xffd67b9f) : Colour(0xff333138);
            g.setColour(Colour(0xff17151a)); g.fillRoundedRectangle(r.translated(0,1),6);
            g.setGradientFill(juce::ColourGradient(over?top.brighter(.08f):top,r.getTopLeft(),
                                    down?bottom.darker(.2f):bottom,r.getBottomLeft(),false));
            g.fillRoundedRectangle(r,6);
            g.setColour(hasKeyboardFocus(true)?juce::Colours::white:top.brighter(.24f));
            g.drawRoundedRectangle(r.reduced(.5f),6,hasKeyboardFocus(true)?2.f:1.f);
        }
        const auto ink=active?(send?Colour(0xff2b1723):Colour(0xfff3eef0)):Colour(0xffaaa4aa);
        const float size=juce::jlimit(12.f,16.f,r.getWidth()*.093f);
        auto font=juce::Font(juce::FontOptions(size,juce::Font::bold));
        const float width=juce::GlyphArrangement::getStringWidth(font,getButtonText());
        if (width+26 > r.getWidth()) {
            g.setColour(ink); g.setFont(font);
            g.drawFittedText(getButtonText(),r.toNearestInt().reduced(3,0),juce::Justification::centred,2);
            return;
        }
        const float left=r.getCentreX()-(width+22)*.5f, cy=r.getCentreY();
        juce::Path icon;
        if(send) {
            icon.startNewSubPath(left,cy); icon.lineTo(left+13,cy);
            icon.startNewSubPath(left+8,cy-5); icon.lineTo(left+13,cy); icon.lineTo(left+8,cy+5);
        } else {
            icon.addCentredArc(left+7,cy,5.7f,5.7f,0,-1.f,4.f,true);
            icon.startNewSubPath(left,cy-5); icon.lineTo(left+1,cy); icon.lineTo(left+6,cy-1);
        }
        g.setColour(ink);g.strokePath(icon,juce::PathStrokeType(1.8f,juce::PathStrokeType::curved,
                                                               juce::PathStrokeType::rounded));
        g.setFont(font);g.drawText(getButtonText(),Rect(left+22,r.getY(),width+2,r.getHeight()),
                                  juce::Justification::centredLeft,false);
    }
private:
    bool send;
};

inline juce::String noteName(int pitch,bool flats=false)
{
    static constexpr const char* sharp[]{"C","C\xe2\x99\xaf","D","D\xe2\x99\xaf","E","F","F\xe2\x99\xaf","G","G\xe2\x99\xaf","A","A\xe2\x99\xaf","B"};
    static constexpr const char* flat[]{"C","D\xe2\x99\xad","D","E\xe2\x99\xad","E","F","G\xe2\x99\xad","G","A\xe2\x99\xad","A","B\xe2\x99\xad","B"};
    return juce::String::fromUTF8(flats?flat[pitch]:sharp[pitch]);
}

inline void pitches(juce::Graphics& g,Rect a,const KeyEstimate& data,int key)
{
    const int tonic=key<0?-1:key%12;
    const double peak=*std::max_element(data.energy.begin(),data.energy.end());
    if(peak==0 && key>=0) {
        label(g,"SCALE NOTES",a.removeFromTop(16),10,Colour(0xffc6a8b7),juce::Font::bold,.12f);
        const int mask=key<12?0xab5:0x5ad;
        juce::String line;
        int count=0;
        for(int i=0;i<12;++i) if(mask & (1<<i)) {
            if(line.isNotEmpty()) line+="  ";
            line+=noteName((tonic+i)%12);
            if(++count==4) {
                label(g,line,a.removeFromTop(a.getHeight()/2),14,Colour(0xfff4cfb3));line.clear();
            }
        }
        label(g,line,a,14,Colour(0xfff4cfb3));
        return;
    }
    label(g,"NOTE ENERGY",a.removeFromTop(16),10,Colour(0xffc6a8b7),juce::Font::bold,.12f);
    a.reduce(0,2);
    auto axis=a.removeFromBottom(a.getHeight()>=40?12.f:0.f);
    const float step=a.getWidth()/12;
    if(!axis.isEmpty()) for(int i : {0,4,7,11})
        label(g,noteName(i),Rect(axis.getX()+i*step,axis.getY(),step,axis.getHeight()),9,
              Colour(0xffb9a8b1),juce::Font::plain,0,juce::Justification::centred);
    for(int i=0;i<12;++i) {
        const auto ink=i==tonic?Colour(0xffffc18c):Colour(0xffe79ab9);
        const double level=peak>0 ? data.energy[size_t(i)]/peak : 0;
        const float x=a.getX()+step*i+1;
        const int cells=juce::jlimit(3,16,int(a.getHeight()/4));
        const float h=a.getHeight()/cells;
        for(int j=0;j<cells;++j) {
            const float threshold=(j+.5f)/cells;
            g.setColour(level>=threshold?ink.withAlpha(.66f+.32f*threshold):Colour(0xff372d37));
            g.fillRect(Rect(x,a.getBottom()-(j+1)*h,std::max(1.f,step-2),std::max(1.f,h-1)));
        }
    }
}

inline void keybed(juce::Graphics& g,Rect bounds,int key)
{
    const auto r=bounds.reduced(2);
    g.setColour(Colour(0xff121116));g.fillRoundedRectangle(bounds,5);
    const int root=key<0?-1:key%12;
    const int scale=key<12?0xab5:0x5ad;
    const float w=r.getWidth()/7;
    const auto paintKey=[&](int pitch,Rect b,bool black) {
        const bool tonic=pitch==root;
        const bool inScale=key>=0 && (scale & (1<<((pitch-root+12)%12)))!=0;
        if (::DAW::graphics::isLite())
        {
            g.setColour(tonic?Colour(0xfff4a9c5):black?LitePluginPaint::canvas:Colour(0xffe1dbd2));
            g.fillRect(b);
        }
        else
        {
            const auto top=black?Colour(0xff37333c):Colour(0xffb6b2b0);
            const auto low=black?Colour(0xff18161c):Colour(0xfff4ede4);
            juce::ColourGradient ivory(top,b.getTopLeft(),low,b.getBottomLeft(),false);
            ivory.addColour(.22,black?Colour(0xff201c23):Colour(0xffe1dbd2));
            if(tonic) {
                ivory=juce::ColourGradient(Colour(0xffa55479),b.getTopLeft(),
                                          Colour(0xfff4a9c5),b.getBottomLeft(),false);
            }
            g.setGradientFill(ivory);g.fillRoundedRectangle(b,2.4f);
        }
        const float h=b.getHeight();
        const float inset=std::min(4.f,b.getWidth()*.13f);
        if(inScale) {
            g.setColour(tonic?Colour(0xff6b2849):(black?Colour(0xffeab98b):Colour(0xff946943)));
            g.fillRoundedRectangle(b.getX()+inset,b.getBottom()-4,b.getWidth()-2*inset,2,1);
        }
        if(h>=22) {
            const auto ink=tonic?Colour(0xff351725):(black?Colour(0xffe1d7d8):Colour(0xff514b50));
            label(g,noteName(pitch),b.withTrimmedBottom(5).withTop(b.getBottom()-std::min(h,23.f)),
                  juce::jlimit(9.f,13.f,h*.26f),ink,juce::Font::bold,0,juce::Justification::centred);
        }
    };
    constexpr int whites[]{0,2,4,5,7,9,11};
    for(int i=0;i<7;++i) paintKey(whites[i],Rect(r.getX()+i*w+.65f,r.getY(),w-1.3f,r.getHeight()),false);
    for(int i=0;i<6;++i) if(whites[i+1]-whites[i]==2) {
        Rect b(r.getX()+(i+1)*w-w*.305f,r.getY(),w*.61f,r.getHeight()*.61f);
        g.setColour(Colour(0x65000000));g.fillRoundedRectangle(b.translated(1.5f,2),2.5f);
        paintKey(whites[i]+1,b,true);
    }
}
}

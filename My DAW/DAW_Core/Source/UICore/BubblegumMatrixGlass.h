#pragma once
#include "BubblegumMatrixLayout.h"
#include "BubblegumGlass.h"

namespace DAW::BubblegumGlass
{
// The eye remains a shortcut in either view.
inline void matrixSwitch(G& g, Box hit, bool matrix, bool hot, bool pressed)
{
    if (hit.isEmpty()) return;
    const auto face = BubblegumMatrix::buttonFace(int(hit.getX()), int(hit.getWidth()), pressed);
    const Box box(float(face.x), float(face.y), float(face.w), float(face.h));
    const auto x = box.getX(), y = box.getCentreY();
    const bool text = box.getWidth() > 56.f;
    const float cx = text ? x + 11.f : box.getCentreX();
    if constexpr (hardware::liteHardware)
    {
        g.setColour(Ink(hot || pressed ? 0xffff4788 : 0xff424755));
        g.fillRect(box);
        g.setColour(Ink(pressed ? 0xff412037 : 0xff252833));
        g.fillRect(box.reduced(1.f));
    }
    else
    {
        juce::ColourGradient edge(Ink(0xffff46c7), box.getTopLeft(), Ink(0xff2deaff), box.getBottomRight(), false);
        edge.addColour(.5, Ink(0xffa579ff));
        if (hot || pressed)
        {
            glow(g,cx,y,14.f,Ink(0x8122dfff));
            g.setGradientFill(edge);
            g.fillRoundedRectangle(box,9.f);
        }
        g.setGradientFill(juce::ColourGradient(Ink(hot?0xff512950:0xff33183c),box.getTopLeft(),
                                               Ink(pressed?0xff155278:0xff0a223b),box.getBottomRight(),false));
        g.fillRoundedRectangle(box,9.f);
        g.setGradientFill(edge);
        g.drawRoundedRectangle(box,9.f,hot?1.6f:1.05f);
    }
    if (matrix)
    {
        g.setColour(Ink(0xff7af6ff));
        g.drawLine(cx-6.f,y,cx+6.f,y,1.4f);
        g.drawLine(cx-6.f,y,cx-1.f,y-5.f,1.4f);
        g.drawLine(cx-6.f,y,cx-1.f,y+5.f,1.4f);
    }
    else
    {
        for (int i=0; i<4; ++i)
        {
            g.setColour(Ink(i==0?0xffff70d3:i==3?0xff42f4ff:0xffc8abff));
            g.fillRoundedRectangle(cx+(i%2?1.f:-5.f),y+(i/2?1.f:-5.f),4.f,4.f,1.f);
        }
    }
    if (text)
    {
        g.setColour(Ink(0xfff8f5ff));
        g.setFont(juce::Font(juce::FontOptions(12.5f,juce::Font::bold)));
        g.drawFittedText(matrix ? "Sends" : "Matrix",box.withTrimmedLeft(20.f).withTrimmedRight(4.f).toNearestInt(),
                         juce::Justification::centred,1,.9f);
    }
}

inline void matrixSource(G& g, Box frame, Box rows, int number, const juce::String& name, Ink accent)
{
    G::ScopedSaveState saved(g);
    g.reduceClipRegion(frame.toNearestInt());
    lens(g,frame,true);
    // Scrolling a destination row cannot change the card header.
    if constexpr (hardware::liteHardware)
        if (!g.clipRegionIntersects(frame.withHeight(66.f).getSmallestIntegerContainer())) return;
    const auto x=frame.getX(), y=frame.getY();
    const auto ink=accent.withAlpha(1.f).withMultipliedBrightness(1.38f);
    emblem(g,Box(x+12.f,y+9.f,36.f,28.f));
    float left=x+52.f;
    if (frame.getWidth()>=238.f)
    {
        g.setFont(juce::Font(juce::FontOptions(13.f)));
        g.setColour(Ink(0xffdfd4ed));
        g.drawText("Source",Box(left,y+12.f,45.f,22.f),juce::Justification::centredLeft);
        g.setColour(Ink(0xffff44be));
        g.fillRect(left+45.f,y+16.f,1.2f,14.f);
        left+=54.f;
    }
    const float numWidth=number>99?30.f:23.f;
    g.setFont(juce::Font(juce::FontOptions(15.f,juce::Font::bold)));
    g.setColour(ink);
    g.drawText(juce::String(number).paddedLeft('0',2),Box(left,y+12.f,numWidth,22.f),
               juce::Justification::centredLeft);
    left+=numWidth;
    g.setColour(Ink(0xfffcfaff));
    g.setFont(juce::Font(juce::FontOptions(17.5f,juce::Font::bold)));
    if (frame.getRight()>left+16.f)
        g.drawFittedText(name,Box(left,y+11.f,frame.getRight()-left-16.f,24.f).toNearestInt(),
                         juce::Justification::centredLeft,1,.83f);
    if constexpr (hardware::liteHardware)
    {
        g.setColour(Ink(0xffff4788));
    }
    else
    {
        juce::ColourGradient line(Ink(0xfffd33bc),x+15.f,y+40.f,Ink(0x664294ff),frame.getRight()-15.f,y+40.f,false);
        line.addColour(.50,Ink(0xffc454fc));
        g.setGradientFill(line);
    }
    g.fillRect(x+15.f,y+40.f,juce::jmax(1.f,frame.getWidth()-30.f),1.f);
    glow(g,x+49.f,y+40.f,6.f,Ink(0xa7ef249a));
    labels(g,Box(rows.getX(),y+42.f,rows.getWidth(),21.f));
}
} // namespace DAW::BubblegumGlass

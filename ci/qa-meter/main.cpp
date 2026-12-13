#include <JuceHeader.h>
#include "ChannelStripCore/LevelMeter.h"
#include "AnalogVuMeterCore/AnalogVuMeterComponent.h"
#include "BubblegumFloatingPanelCore/BubblegumPanelHeaderCore.h"
#include <iostream>

int main()
{
    juce::ScopedJuceInitialiser_GUI gui;
    DAW::FaderRangeCore faders;
    DAW::FaderRangeCore::setGlobalInstance(&faders);
    for (const auto range : {DAW::FaderRangeCore::Range::Plus6, DAW::FaderRangeCore::Range::Plus12})
    {
        faders.setRange(range);
        for (bool horizontal : {false, true})
            for (float db : {-12.0f, -3.0f, 0.0f, 3.0f})
            {
                DAW::LevelMeter meter;
                meter.setHorizontal(horizontal);
                meter.setClipIndicatorVisible(false);
                meter.setSize(horizontal ? 500 : 12, horizontal ? 12 : 500);
                meter.setLevel(juce::Decibels::decibelsToGain(db));
                meter.tick();
                juce::Image image(juce::Image::ARGB, meter.getWidth(), meter.getHeight(), true,
                                  juce::SoftwareImageType{});
                juce::Graphics graphics(image);
                meter.paint(graphics);
                int cyan = 0, amber = 0, red = 0;
                for (int y = 0; y < image.getHeight(); ++y)
                    for (int x = 0; x < image.getWidth(); ++x)
                    {
                        const auto pixel = image.getPixelAt(x,y).getARGB();
                        if (pixel == 0xff22e7ee) ++cyan;
                        if (pixel == 0xffffbf47) ++amber;
                        if (pixel == 0xffff3b30) ++red;
                    }
                std::cout << (horizontal ? "horizontal" : "vertical") << " range +" << faders.getMaxDb()
                          << " signal " << db << " dBFS, cyan " << cyan << " amber " << amber << " red " << red << std::endl;
                if (cyan == 0 || ((amber > 0) != (db > -6.0f)) || ((red > 0) != (db > 0.0f))) return 1;
                meter.setClipOverDb(3.2f);
                if (!meter.isClipLatched() || meter.getClipOverDb() != 3.2f) return 2;
                meter.clearClip();
                if (meter.isClipLatched()) return 3;
            }
    }
    DAW::FaderRangeCore::setGlobalInstance(nullptr);
    DAW::BubblegumPanelHeaderCore header;
    header.setSize(360,60);
    int start = 0, drag = 0, close = 0;
    header.onDragStarted = [&](const auto&) { ++start; };
    header.onDragged = [&](const auto&) { ++drag; };
    header.onCloseClicked = [&] { ++close; };
    auto source = juce::Desktop::getInstance().getMainMouseSource();
    auto event = [&](juce::Point<float> position)
    {
        return juce::MouseEvent(source, position, juce::ModifierKeys::leftButtonModifier,
            1.0f,0.0f,0.0f,0.0f,0.0f,&header,&header,juce::Time::getCurrentTime(),
            {24,20},juce::Time::getCurrentTime(),1,true);
    };
    header.mouseDown(event({24,20}));
    header.mouseDrag(event({54,40}));
    header.mouseUp(event({54,40}));
    header.mouseDown(event({331,23}));
    if (start != 1 || drag != 1 || close != 1) return 4;
    for (const auto size : {juce::Point<int>(328,204),juce::Point<int>(311,166)})
    {
        DAW::AnalogVuMeterComponent vu;
        vu.setSize(size.x,size.y);
        juce::Image pixels(juce::Image::ARGB,size.x,size.y,true,juce::SoftwareImageType{});
        juce::Graphics g(pixels);
        vu.paint(g);
        const auto name = size.x == 328 ? "vu-portrait.png" : "vu-landscape.png";
        const auto output = juce::File::getCurrentWorkingDirectory().getChildFile(name);
        juce::FileOutputStream stream(output);
        if (!stream.openedOk() || !juce::PNGImageFormat().writeImageToStream(pixels,stream)) return 5;
    }
    std::cout << "PASS: threshold colours, stereo layouts, both ranges, clip reset and header callbacks" << std::endl;
    return 0;
}

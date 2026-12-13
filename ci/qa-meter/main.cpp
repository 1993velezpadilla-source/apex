#include <JuceHeader.h>
#include "ChannelStripCore/LevelMeter.h"
#include <iostream>

int main()
{
    juce::ScopedJuceInitialiser_GUI gui;
    DAW::FaderRangeCore faders;
    DAW::FaderRangeCore::setGlobalInstance(&faders);
    for (const auto range : { DAW::FaderRangeCore::Range::Plus6, DAW::FaderRangeCore::Range::Plus12 })
    {
        faders.setRange(range);
        for (bool horizontal : {false, true})
        {
            DAW::LevelMeter meter;
            meter.setHorizontal(horizontal);
            meter.setClipIndicatorVisible(false);
            meter.setSize(horizontal ? 100 : 12, horizontal ? 12 : 100);
            meter.setLevels(0.75f, 0);
            meter.tick();
            juce::Image pixels(juce::Image::ARGB, meter.getWidth(), meter.getHeight(), true,
                               juce::SoftwareImageType{});
            juce::Graphics g(pixels);
            meter.paint(g);
            const auto active = horizontal ? pixels.getPixelAt(1, 2) : pixels.getPixelAt(4, 94);
            const auto silent = horizontal ? pixels.getPixelAt(1, 8) : pixels.getPixelAt(8, 94);
            const auto gap = horizontal ? pixels.getPixelAt(4, 2) : pixels.getPixelAt(4, 92);
            std::cout << (horizontal ? "horizontal" : "vertical") << " max dB " << faders.getMaxDb()
                      << " active " << active.toString() << " silent " << silent.toString()
                      << " gap alpha " << int(gap.getAlpha()) << std::endl;
            if (active.getARGB() != 0xff22e7ee || silent.getARGB() != 0xff163038 || gap.getAlpha() != 0)
                return 1;
        }
    }
    DAW::FaderRangeCore::setGlobalInstance(nullptr);
    return 0;
}

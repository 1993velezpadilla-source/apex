// C++17 with JUCE graphics. In-memory checks only, no audio or display device.
#include "../../Source/UICore/MixerHardware.h"
#include <cmath>
#include <cstdio>

int main()
{
    unsigned checked = 0;
    // Exercise both LED densities and sample between the segment boundaries.
    for (const int width : {40, 80, 120})
        for (const int scale : {1, 2, 3})
            for (int pan = -100; pan <= 100; ++pan)
            {
                const int height = width * 4 / 5;
                juce::Image img(juce::Image::ARGB, width*scale, height*scale,
                                true, juce::SoftwareImageType{});
                {
                    juce::Graphics g(img);
                    g.addTransform(juce::AffineTransform::scale(float(scale)));
                    DAW::hardware::dial(g, {0.f,0.f,float(width),float(height)}, pan*.01f);
                }
                const float d = .60f * width * scale;
                const float radius = .582f * d;
                const float cx = .5f * img.getWidth(), cy = .5f * img.getHeight() + .047f*d;
                const float expected = std::abs(pan) * 1.35f * juce::MathConstants<float>::pi / 180.f;
                const juce::Image::BitmapData data(img, juce::Image::BitmapData::readOnly);
                float edge = 0.f;
                bool spill = false;
                for (int y = 0; y < data.height; ++y)
                    for (int x = 0; x < data.width; ++x)
                    {
                        const auto colour = data.getPixelColour(x,y);
                        if (colour.getGreen() < 150 || colour.getBlue() < 150
                            || colour.getRed() > 80 || colour.getAlpha() < 70) continue;
                        const float dx = (x+.5f-cx) * (pan < 0 ? -1.f : 1.f);
                        const float dy = cy-y-.5f;
                        if (dx*dx + dy*dy < .54f*.54f*d*d) continue; // Index is inside this radius.
                        spill |= pan == 0 || dx < 0.f;
                        edge = std::max(edge, std::atan2(dx,dy));
                    }
                // Endpoint error in pixels, allowing for subpixel coverage.
                const float error = std::abs(edge - expected) * radius;
                if (spill || error > 1.25f)
                {
                    std::fprintf(stderr, "PAN %d at %dx%d @%dx: spill %d, endpoint error %.2f px\n",
                                 pan,width,height,scale,int(spill),error);
                    return 1;
                }
                ++checked;
            }
    std::printf("PAN pointer and LED sweep passed (%u checks).\n",checked);
}

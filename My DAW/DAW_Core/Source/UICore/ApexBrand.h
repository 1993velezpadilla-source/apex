#pragma once
#if defined(APEX_LITE) && APEX_LITE
#include "ApexLitePaint.h"
#endif
#include <JuceHeader.h>
#include <array>
#include "ApexBrandData.h"

namespace DAW {
class ApexBrand final
{
public:
    static const ApexBrand& get()
    {
        static const ApexBrand brand;
        return brand;
    }

    void wordmark(juce::Graphics& g, juce::Rectangle<float> area, bool tint) const
    {
        juce::Graphics::ScopedSaveState state(g);
#if defined(APEX_LITE) && APEX_LITE
        const float width = juce::jmin(area.getWidth(), area.getHeight()*6.4f);
        auto mark = area.withSizeKeepingCentre(width, area.getHeight());
        auto badge = mark.removeFromRight(width*.265f);
        if (!tint) g.setColour(lite::ink);
        g.drawImage(mask, mark.reduced(width*.02f,0.f), juce::RectanglePlacement::centred, true);
        const float h = juce::jmin(area.getHeight()*.66f, badge.getWidth()*.52f);
        badge = badge.withSizeKeepingCentre(badge.getWidth(), h);
        g.setColour(lite::mint);
        g.fillRoundedRectangle(badge, 2.5f);
        g.setColour(lite::canvas);
        g.setFont(juce::FontOptions(h*.80f, juce::Font::bold));
        g.drawText("LITE", badge, juce::Justification::centred, false);
#else
        g.setImageResamplingQuality(juce::Graphics::highResamplingQuality);
        if (!tint) g.setOpacity(1.f);
        g.drawImage(tint ? mask : silver, area, juce::RectanglePlacement::centred, tint);
#endif
    }

    void eye(juce::Graphics& g, juce::Rectangle<float> area, double seconds) const
    {
        if (area.isEmpty()) return;
#if defined(APEX_LITE) && APEX_LITE
        juce::ignoreUnused(seconds);
        lite::eye(g,area);
#else
        // Play the original lids backwards then forwards, resting wide open.
        const auto t = std::fmod(seconds, 5.8);
        const auto frame = juce::jlimit(0, 8, juce::roundToInt(
            t < 5.42 ? 8.0 : (t < 5.56 ? (5.56 - t) / .14 : (t - 5.6) / .20) * 8.0));
        const float dy = juce::jmin(1.8f, area.getHeight() * .065f)
                       * static_cast<float>(std::sin(seconds * 2.1));
        juce::Graphics::ScopedSaveState state(g);
        g.setOpacity(1.f);
        g.setImageResamplingQuality(juce::Graphics::highResamplingQuality);
        g.drawImage(eyes[(size_t)frame], area.translated(0, dy), juce::RectanglePlacement::centred);
#endif
    }

private:
#if defined(APEX_LITE) && APEX_LITE
    juce::Image mask;
#else
    juce::Image silver, mask;
    std::array<juce::Image, 9> eyes;

#endif
    static juce::Image decode(int index, bool silhouette = false)
    {
        juce::MemoryOutputStream bytes;
        if (!juce::Base64::convertFromBase64(bytes, BrandData::images[index])) return {};
        const auto rgb = juce::ImageFileFormat::loadFrom(bytes.getData(), bytes.getDataSize());
        if (!rgb.isValid()) return {};
        juce::Image image(juce::Image::ARGB, rgb.getWidth(), rgb.getHeight(), true,
                          juce::SoftwareImageType());
        // Remove the black matte once and preserve the metallic highlights.
        juce::Image::BitmapData in(rgb, juce::Image::BitmapData::readOnly);
        juce::Image::BitmapData out(image, juce::Image::BitmapData::writeOnly);
        for (int y = 0; y < rgb.getHeight(); ++y)
            for (int x = 0; x < rgb.getWidth(); ++x)
            {
                const auto c = in.getPixelColour(x, y);
                const int peak = juce::jmax(c.getRed(), c.getGreen(), c.getBlue());
                const int alpha = juce::jlimit(0, 255, (peak - (index ? 21 : 12)) * (silhouette ? 16 : 4));
                out.setPixelColour(x, y, c.withAlpha((juce::uint8)alpha));
            }
        return image;
    }

#if defined(APEX_LITE) && APEX_LITE
    ApexBrand() : mask(decode(0, true)) {}
#else
    ApexBrand() : silver(decode(0)), mask(decode(0, true))
    {
        for (size_t i = 0; i < eyes.size(); ++i) eyes[i] = decode(int(i) + 1);
    }
#endif
};
}

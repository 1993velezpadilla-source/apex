#pragma once
#include <juce_graphics/juce_graphics.h>

namespace DAW::hardware
{
// UI-thread cache for a pair of LED ladders. The two device-resolution
// layers are independent of the live levels. Normal updates only clip the
// lit layer to the current signal and the held peak on each channel.
class MixerLedMeter
{
public:
    void paint(juce::Graphics& g, juce::Rectangle<float> bounds, bool horizontal,
               float left, float right, float peakLeft, float peakRight,
               float warning, float unity, float idle = 0.f, float pulse = 1.f)
    {
        if (bounds.getWidth() < 4.f || bounds.getHeight() < 4.f
            || !g.clipRegionIntersects(bounds.getSmallestIntegerContainer()))
            return;

        const auto scale = juce::jlimit(1.f, 4.f, g.getInternalContext().getPhysicalPixelScaleFactor());
        const auto area = bounds.withZeroOrigin();
        if (area != area_ || horizontal != horizontal_ || warning != warning_ || unity != unity_ || scale != scale_)
            prepare(area, horizontal, warning, unity, scale);

        juce::Graphics::ScopedSaveState state(g);
        g.setOpacity(1.f);
        g.drawImage(unlit_, bounds);
        const auto channel = [&](float value, float peak, int index)
        {
            const auto band = channels_[index].translated(bounds.getX(), bounds.getY());
            auto draw = [&](int first, int last, float opacity)
            {
                if (first >= last) return;
                const auto from = edge(first), to = edge(last);
                const auto window = horizontal ? band.withX(band.getX() + from).withWidth(to - from)
                                               : band.withY(band.getBottom() - to).withHeight(to - from);
                juce::Graphics::ScopedSaveState clip(g);
                if (!g.reduceClipRegion(window.toNearestInt())) return;
                g.setOpacity(opacity);
                g.drawImage(lit_, bounds);
            };
            const int count = segments(value);
            draw(0, count, 1.f);
            if (const int hold = segments(peak); hold > count)
                draw(hold - 1, hold, pulse);
            if (count == 0 && idle > 0.f)
                draw(0, 1, idle);
        };
        channel(left, peakLeft, 0);
        channel(right, peakRight, 1);
    }

private:
    // Place cell boundaries exactly at -6 and 0 dBFS in either gain range.
    // A partial first amber/red cell only lights *above* its threshold.
    int segments(float norm) const noexcept
    {
        if (!(norm > 0.f)) return 0;
        if (norm > unity_)
            return unityCell_ + juce::jlimit(1, cells_ - unityCell_,
                juce::roundToInt((juce::jmin(1.f, norm) - unity_) * (cells_ - unityCell_) / (1.f - unity_)));
        if (norm > warning_)
            return warningCell_ + juce::jlimit(1, unityCell_ - warningCell_,
                juce::roundToInt((norm - warning_) * (unityCell_ - warningCell_) / (unity_ - warning_)));
        return juce::roundToInt(norm * warningCell_ / warning_);
    }

    float edge(int cell) const noexcept
    {
        if (cell < warningCell_) return length_ * warning_ * cell / warningCell_;
        if (cell < unityCell_)
            return length_ * (warning_ + (unity_ - warning_) * (cell - warningCell_) / (unityCell_ - warningCell_));
        return length_ * (unity_ + (1.f - unity_) * (cell - unityCell_) / (cells_ - unityCell_));
    }

    juce::Colour emission(int cell) const noexcept
    {
        if (cell >= unityCell_) return juce::Colour(0xffff3b30);
        if (cell >= warningCell_) return juce::Colour(0xffffe21b).interpolatedWith(
            juce::Colour(0xffffa113), (cell + 1.f - warningCell_) / (unityCell_ - warningCell_));
        const float t = (cell + .5f) / warningCell_;
        const juce::Colour cyan(0xff00eff7), mint(0xff00ffa9), green(0xff41ff36), lime(0xffe2ff06);
        if (t < .25f) return cyan;
        if (t < .58f) return cyan.interpolatedWith(mint, (t - .25f) / .33f);
        if (t < .80f) return mint.interpolatedWith(green, (t - .58f) / .22f);
        return green.interpolatedWith(lime, (t - .80f) / .20f);
    }

    void prepare(juce::Rectangle<float> area, bool horizontal, float warning, float unity, float scale)
    {
        area_ = area;
        horizontal_ = horizontal;
        warning_ = warning;
        unity_ = unity;
        scale_ = scale;
        const float w = area.getWidth(), h = area.getHeight();
        const int px = juce::roundToInt(w * scale), py = juce::roundToInt(h * scale);
        unlit_ = juce::Image(juce::Image::ARGB, px, py, true, juce::SoftwareImageType{});
        lit_ = juce::Image(juce::Image::ARGB, px, py, true, juce::SoftwareImageType{});
        juce::Graphics off(unlit_), on(lit_);
        const auto toPixels = juce::AffineTransform::scale(px / w, py / h);
        off.addTransform(toPixels);
        on.addTransform(toPixels);
        const auto pad = horizontal ? 0.f : juce::jmin(5.f, w * .12f, h * .06f);
        auto core = area.reduced(0.f, pad);
        if (!horizontal)
        {
            const float radius = juce::jmin(6.f, w * .13f, h * .12f);
            off.setColour(juce::Colour(0xff050507));
            off.fillRoundedRectangle(area, radius);
            juce::ColourGradient rim(juce::Colour(0xff87898b), 0.f, 0.f,
                                     juce::Colour(0xff606265), 0.f, h, false);
            rim.addColour(.08, juce::Colour(0xff252527));
            rim.addColour(.91, juce::Colour(0xff202023));
            off.setGradientFill(rim);
            off.drawRoundedRectangle(area.reduced(.45f), radius, .85f);
        }
        channels_[0] = horizontal ? core.removeFromTop(h * .5f) : core.removeFromLeft(w * .5f);
        channels_[1] = core;
        length_ = horizontal ? w : core.getHeight();
        cells_ = juce::jlimit(9, 60, juce::roundToInt(length_ / (horizontal ? 7.f : 6.7f)));
        warningCell_ = juce::jlimit(1, cells_ - 2, juce::roundToInt(cells_ * warning));
        unityCell_ = juce::jlimit(warningCell_ + 1, cells_ - 1, juce::roundToInt(cells_ * unity));
        for (int i = 0; i < cells_; ++i)
        {
            const auto colour = emission(i);
            const auto start = edge(i), pitch = edge(i+1) - start;
            const float gap = pitch * (horizontal ? .15f : .29f);
            for (const auto& lane : channels_)
            {
                const auto cell = horizontal
                    ? lane.withX(start).withWidth(pitch).reduced(.5f * gap, h * .081f)
                    : lane.withY(lane.getBottom() - start - pitch).withHeight(pitch).reduced(w * .105f, .5f * gap);
                if (cell.isEmpty()) continue;
                const float r = juce::jmin(.85f, cell.getWidth() * .16f, cell.getHeight() * .16f);
                off.setColour(juce::Colour(0xff1c1c1f));
                off.fillRoundedRectangle(cell, r);
                on.setColour(colour.withAlpha(.12f));
                on.fillRoundedRectangle(cell.expanded(1.8f), r + 1.5f);
                on.setColour(colour.withAlpha(.25f));
                on.fillRoundedRectangle(cell.expanded(.55f), r + .55f);
                on.setColour(colour);
                on.fillRoundedRectangle(cell, r);
            }
        }
    }

    juce::Image unlit_, lit_;
    juce::Rectangle<float> area_, channels_[2];
    float length_ = 0.f, scale_ = 0.f, warning_ = 0.f, unity_ = 0.f;
    int cells_ = 0, warningCell_ = 0, unityCell_ = 0;
    bool horizontal_ = false;
};

inline void ledMeter(juce::Graphics& g, juce::Rectangle<float> bounds, bool horizontal,
                     float leftNorm, float rightNorm, float peakLeftNorm = 0.f, float peakRightNorm = 0.f,
                     float warningNorm = .748878f, float unityNorm = .88f)
{
    MixerLedMeter{}.paint(g, bounds, horizontal, leftNorm, rightNorm, peakLeftNorm, peakRightNorm,
                          warningNorm, unityNorm);
}
}

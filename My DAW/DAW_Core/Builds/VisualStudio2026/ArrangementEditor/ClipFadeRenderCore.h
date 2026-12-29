// ===========================================================================
// ClipFadeRenderCore.h
// Renders fade-in and fade-out gradient triangles inside clips.
// ===========================================================================
#pragma once
#include <JuceHeader.h>
#include "ArrangementClipModel.h"
#include "ClipFadeCore.h"
#include "../../../Source/SoundEngineCore/ApexClipGainFadeCore.h"

namespace ArrangementEditor
{
    class ClipFadeRenderCore
    {
    public:
        static float sampleFadeCurve(float t, float shape)
        {
            return DAW::SoundEngine::ApexClipGainFadeCore::curve(t, int(shape));
        }

        static juce::Path buildFadePath(const juce::Rectangle<float>& r, float shape, bool in)
        {
            juce::Path path;
            // Steep bends still need a smooth edge on narrow, tall clips.
            // An even segment count also samples the exact centre grip.
            const bool steep = std::abs(DAW::SoundEngine::ApexClipGainFadeCore::bend(int(shape))) > 1.f;
            const int n = shape == 0.f ? 1 : 2 * juce::jlimit(steep ? 12 : 4, 48, int(r.getWidth()*.25f));
            for (int i=0; i<=n; ++i)
            {
                const float t = float(i)/float(n);
                const auto x = r.getX() + (in ? t : 1.f-t) * r.getWidth();
                const auto y = r.getBottom() - sampleFadeCurve(t, shape)*r.getHeight();
                if (i == 0) path.startNewSubPath(x,y);
                else path.lineTo(x,y);
            }
            return path;
        }

        static void drawRamp(juce::Graphics& g, juce::Rectangle<float> b,
                             const ArrangementClipModel& clip, double pps, bool in)
        {
            const float width = juce::jmin(b.getWidth(), float((in ? clip.fadeInLength : clip.fadeOutLength)*pps));
            if (width <= .5f) return;
            const auto r = in ? b.withWidth(width) : b.withLeft(b.getRight()-width);
            if (!g.clipRegionIntersects(r.expanded(2.f).getSmallestIntegerContainer())) return;
            auto path = buildFadePath(r, in ? clip.fadeInCurve : clip.fadeOutCurve, in);
            auto wedge = path;
            wedge.lineTo(in ? r.getX() : r.getRight(), r.getY());
            wedge.closeSubPath();
            g.setColour(juce::Colours::black.withAlpha(.55f));
            g.fillPath(wedge);
            g.setColour(juce::Colours::white.withAlpha(.9f));
            g.strokePath(path,juce::PathStrokeType(1.6f));
        }

        static void drawFadeIn(juce::Graphics& g, const juce::Rectangle<float>& b,
                               const ArrangementClipModel& c, double pps, juce::Colour)
        { drawRamp(g,b,c,pps,true); }
        static void drawFadeOut(juce::Graphics& g, const juce::Rectangle<float>& b,
                                const ArrangementClipModel& c, double pps, juce::Colour)
        { drawRamp(g,b,c,pps,false); }
    };
}

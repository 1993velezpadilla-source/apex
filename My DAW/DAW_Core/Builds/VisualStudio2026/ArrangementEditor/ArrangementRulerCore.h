// ===========================================================================
// ArrangementRulerCore.h
// Time ruler at the top of the arrangement view.
// Shows bars + beats, playhead position, loop region.
// Click to seek. Drag to pan, or to edit the range while looping.
// ===========================================================================
#pragma once
#include <JuceHeader.h>
#include "ArrangementZoomCore.h"
#include "../../../Source/ApexHoldRipple.h"
#include "../../../Source/UICore/TouchGlide.h"
#include <functional>

namespace ArrangementEditor
{
    class ArrangementRulerCore : public juce::Component
    {
    public:
        ArrangementRulerCore(const TimelineZoomController& zoom);

        void setTempo(double bpm);
        void setPlayheadPosition(double timeSeconds);
        void setLoopRegion(double startTime, double endTime);
        void setScrollOffsetX(int scrollOffsetX, bool boundsMovePending = false);

        void paint(juce::Graphics& g) override;
        void resized() override { glide.stop(); }

        void mouseDown(const juce::MouseEvent& e) override;
        void mouseDrag(const juce::MouseEvent& e) override;
        void mouseUp(const juce::MouseEvent& e) override;

        // Query transport at input time, including between presentation ticks.
        std::function<bool()> isLoopEnabled;
        void cancelForPinch();
        bool stopCoasting()
        {
            const bool moving = glide.x.active();
            glide.stop();
            return moving;
        }
        std::function<bool()> onBeginPinch, onBrakeTimeline;
        std::function<void(double)> onPlayheadMoved;
        std::function<void(double, double)> onLoopRegionChanged;

    private:
        const TimelineZoomController& m_zoom;

        double m_bpm = 120.0;
        double m_playheadTime = 0.0;
        double m_loopStart = -1.0;
        double m_loopEnd = -1.0;
        int m_scrollOffsetX = 0;

        bool m_cancelled = false;
        int m_pointer = -1;
        double m_loopAnchor = 0.0;
        double m_savedStart = -1.0, m_savedEnd = -1.0;
        bool m_editLoop = false;
        bool m_brakeTouch = false;
        bool m_dragging = false;
        int m_scrollStart = 0;
        void coast(double now);
        DAW::TouchGlide glide { *this, [this](double now) { coast(now); } };
        bool loopEnabled() const { return isLoopEnabled && isLoopEnabled(); }
        juce::Point<int> m_dragStart;

        static constexpr int rangeHoldMs = 520;
        static constexpr int rangeHoldSlop = 8;
        ::apex::HoldRipple m_rangeRipple;
        bool m_rangeHoldCandidate = false;
        void cancelRangeHold();
        void showRangeMenu();
        void drawGrid(juce::Graphics& g);
        void drawPlayhead(juce::Graphics& g);
        void drawLoopRegion(juce::Graphics& g);

        double xToTime(int x) const;
        int timeToX(double time) const;

        static juce::Colour fromU32(uint32_t c)
        {
            return juce::Colour(
                (uint8_t)(c >> 16), (uint8_t)(c >> 8),
                (uint8_t)c,         (uint8_t)(c >> 24));
        }
    };

} // namespace ArrangementEditor

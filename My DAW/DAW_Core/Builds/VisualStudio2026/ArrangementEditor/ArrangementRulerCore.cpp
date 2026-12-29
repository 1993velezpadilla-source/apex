#include "../../../Source/UICore/GraphicsQuality.h"
// ===========================================================================
// ArrangementRulerCore.cpp
// ===========================================================================
#include "../../../Source/UICore/ApexSelectionSheet.h"
#include "ArrangementRulerCore.h"
#include "../../../Source/DiagnosticsCore/TimelinePaintMetrics.h"

#if JUCE_ANDROID && defined(JUCE_APEX_OPAQUE_IMAGE_BLIT)
 #include <charconv>
namespace juce
{
    bool drawApexAndroidRulerNumerals(Graphics&, Span<const char>, Rectangle<int>);
   #if defined(APEX_ANDROID_UI_BENCHMARK) && APEX_ANDROID_UI_BENCHMARK
    void recordApexAndroidRulerLabel(int bar, bool atlas) noexcept;
   #endif
}
#endif

namespace ArrangementEditor
{
    namespace Col
    {
        // APEX signal-core tokens (see ThemeCore::ApexTokens)
        constexpr uint32_t bg = 0xFF070A10;          // deepestB
        constexpr uint32_t panel = 0xFF0A0D15;       // panelA
        constexpr uint32_t text = 0xFFA6ADBC;        // textSecondary
        constexpr uint32_t textDim = 0xFF687083;     // textMuted
        constexpr uint32_t accent = 0xFFFF2A91;      // magentaBright (playhead)
        constexpr uint32_t gridLine = 0xFF22283A;    // borderSoftB
        constexpr uint32_t gridLineMajor = 0xFF2A3348; // bars read above beats
        constexpr uint32_t loopRegion = 0x33813CFF;  // violet wash
    }

    ArrangementRulerCore::ArrangementRulerCore(const TimelineZoomController& zoom)
        : m_zoom(zoom)
    {
        setViewportIgnoreDragFlag(true);
        setSize(800, 32);
    }

    void ArrangementRulerCore::setTempo(double bpm)
    {
        if (m_bpm == bpm)
            return;
        m_bpm = bpm;
        repaint();
    }

    // ── Local helper: ruler playhead dirty rect (F1 bounded repaint) ─────
    namespace {
        /** Ruler playhead: 1px line + 10px-wide triangle marker (x-5..x+5)
         *  + 1px antialiasing margin = 13px wide centered on playheadX.
         *  Clamped to ruler local bounds. */
        constexpr int kRulerPlayheadHalfWidth = 6;

        /** The ruler rounds to the nearest second for its m:ss label. */
        int labelSeconds(double seconds)
        {
            return juce::jmax(0, (int) std::llround(seconds));
        }

       #if JUCE_ANDROID && defined(JUCE_APEX_OPAQUE_IMAGE_BLIT)
        bool drawRulerDigits(juce::Graphics& g, juce::Rectangle<int> box,
                             int number, int seconds = -1)
        {
            // Enough space for an int and the optional colon and seconds.
            char digits[24];
            auto* end = std::to_chars(digits, digits + sizeof(digits) - 3, number).ptr;
            if (seconds >= 0)
            {
                *end++ = ':';
                *end++ = (char) ('0' + seconds / 10);
                *end++ = (char) ('0' + seconds % 10);
            }
            return juce::drawApexAndroidRulerNumerals(g, { digits, (size_t) (end - digits) }, box);
        }
       #endif

        juce::Rectangle<int> rulerPlayheadDirtyRect(
            int playheadX, int rulerWidth, int rulerHeight) noexcept
        {
            const auto bounds = juce::Rectangle<int>(0, 0, rulerWidth, rulerHeight);
            const auto glow = juce::Rectangle<int>(
                playheadX - kRulerPlayheadHalfWidth, 0,
                kRulerPlayheadHalfWidth * 2 + 1, rulerHeight);
            return glow.getIntersection(bounds);
        }
    } // anonymous namespace

    void ArrangementRulerCore::setPlayheadPosition(double timeSeconds)
    {
        const double oldTime = m_playheadTime;
        const int oldX = timeToX(oldTime);
        m_playheadTime = timeSeconds;
        const int newX = timeToX(timeSeconds);

        if (oldX == newX)
            return;

        const bool metricsActive = TimelinePaintMetrics::active.load(std::memory_order_relaxed);
        for (const int x : { oldX, newX })
        {
            const auto dirty = rulerPlayheadDirtyRect(x, getWidth(), getHeight());
            if (dirty.isEmpty())
                continue;
            repaint(dirty);
            if (metricsActive)
            {
                const auto area = static_cast<uint64_t>(dirty.getWidth()) * dirty.getHeight();
                TimelinePaintMetrics::requestedPartialRepaints.fetch_add(1);
                TimelinePaintMetrics::requestedDirtyAreaPixels.fetch_add(static_cast<int64_t>(area));
                TimelinePaintMetrics::requestedDirtyAreaPixelsRing.push(area);
            }
        }
    }

    void ArrangementRulerCore::setScrollOffsetX(int scrollOffsetX, bool boundsMovePending)
    {
        scrollOffsetX = juce::jmax(0, scrollOffsetX);
        if (m_scrollOffsetX == scrollOffsetX)
            return;

        m_scrollOffsetX = scrollOffsetX;
        // The horizontal viewport pan immediately moves these pinned bounds.
        // JUCE dirties the old/new areas there; a second full ruler repaint
        // before setBounds() is redundant. Zoom-only changes still repaint.
        if (!boundsMovePending)
            repaint();
    }

    void ArrangementRulerCore::setLoopRegion(double startTime, double endTime)
    {
        if (m_pointer >= 0 || (startTime == m_loopStart && endTime == m_loopEnd)) return;
        m_loopStart = startTime;
        m_loopEnd = endTime;
        repaint();
    }

    void ArrangementRulerCore::paint(juce::Graphics& g)
    {
        if (TimelinePaintMetrics::active.load(std::memory_order_relaxed))
            TimelinePaintMetrics::rulerPaintCount.fetch_add(1);
        auto b = getLocalBounds().toFloat();

        // Background
        if (::DAW::graphics::isLite())
        {
            g.setColour(juce::Colour(0xff15171e));
            g.fillRect(b);
        }
        else
        {
            g.setColour(fromU32(Col::panel));
            g.fillRect(b);

        }
        // Grid + labels
        drawGrid(g);

        // Loop region
        if (loopEnabled() && m_loopStart >= 0.0 && m_loopEnd > m_loopStart)
            drawLoopRegion(g);

        // Playhead
        drawPlayhead(g);

        // Bottom border
        g.setColour(fromU32(Col::gridLine));
        g.drawHorizontalLine((int)b.getBottom() - 1, b.getX(), b.getRight());
    }

    void ArrangementRulerCore::drawGrid(juce::Graphics& g)
    {
        const auto dirty = g.getClipBounds().getIntersection(getLocalBounds());
        if (dirty.isEmpty())
            return;

        const double beatDuration = 60.0 / m_bpm;
        const double barDuration = beatDuration * 4.0;
        const double pxPerBeat = beatDuration * m_zoom.getPixelsPerSecond();
        const double pxPerBar = barDuration * m_zoom.getPixelsPerSecond();
        if (!std::isfinite(pxPerBar) || pxPerBar <= 0.0)
            return;

        const int barStep = GridLodPolicy::barStep(pxPerBar);
        const int labelStep = GridLodPolicy::barLabelStep(pxPerBar);
        const bool drawBeats = !GridLodPolicy::suppressBeats(pxPerBeat);
        const bool singleLine = getHeight() <= 20;
        const bool drawSeconds = pxPerBar >= (singleLine ? 84.0 : 60.0);
        const int labelReach = singleLine ? 84 : 46;
        const int majorY = singleLine ? getHeight() - 6 : 20;
        const int beatY = singleLine ? getHeight() - 3 : 24;
        const int firstBar = static_cast<int>(
            xToTime(juce::jmax(0, dirty.getX() - labelReach)) / barDuration);
        const int lastBar = static_cast<int>(xToTime(dirty.getRight()) / barDuration) + 1;
        static const juce::Font barFont("Segoe UI", 9.f, juce::Font::plain);
        static const juce::Font secondsFont("Segoe UI", 8.f, juce::Font::plain);
        const float bottom = static_cast<float>(getHeight());

        for (int bar = firstBar - firstBar % barStep; bar <= lastBar; bar += barStep)
        {
            const double barTime = bar * barDuration;
            const int x = timeToX(barTime);
            if (x >= dirty.getRight())
                break;

            if (dirty.intersects(juce::Rectangle<int>{ x, majorY, 1, getHeight() - majorY }))
            {
                g.setColour(fromU32(Col::gridLineMajor));
                g.drawVerticalLine(x, (float)majorY, bottom);
            }

            if (bar % labelStep == 0)
            {
                const juce::Rectangle<int> barLabel(x + 2, singleLine ? 1 : 4, 40, 14);
                if (dirty.intersects(barLabel))
                {
                    g.setColour(fromU32(Col::text));
                    g.setFont(barFont);
                    bool drawn = false;
                   #if JUCE_ANDROID && defined(JUCE_APEX_OPAQUE_IMAGE_BLIT)
                    drawn = drawRulerDigits(g, barLabel, bar + 1);
                   #if defined(APEX_ANDROID_UI_BENCHMARK) && APEX_ANDROID_UI_BENCHMARK
                    juce::recordApexAndroidRulerLabel(bar + 1, drawn);
                   #endif
                   #endif
                    if (!drawn)
                        g.drawText(juce::String(bar + 1), barLabel, juce::Justification::centredLeft);
                }
                const juce::Rectangle<int> secondsLabel(x + (singleLine ? 36 : 2), singleLine ? 2 : 18, 44, 12);
                if (drawSeconds && dirty.intersects(secondsLabel))
                {
                    g.setColour(fromU32(Col::textDim));
                    g.setFont(secondsFont);
                    const auto total = labelSeconds(barTime);
                    bool drawn = false;
                   #if JUCE_ANDROID && defined(JUCE_APEX_OPAQUE_IMAGE_BLIT)
                    drawn = drawRulerDigits(g, secondsLabel, total / 60, total % 60);
                   #if defined(APEX_ANDROID_UI_BENCHMARK) && APEX_ANDROID_UI_BENCHMARK
                    juce::recordApexAndroidRulerLabel(0, drawn);
                   #endif
                   #endif
                    if (!drawn)
                        g.drawText(juce::String::formatted("%d:%02d", total / 60, total % 60),
                                   secondsLabel, juce::Justification::centredLeft);
                }
            }

            if (!drawBeats || dirty.getBottom() <= beatY)
                continue;

            g.setColour(fromU32(Col::gridLine).withAlpha(0.3f));
            for (int beat = 1; beat < 4; ++beat)
            {
                const int beatX = timeToX(barTime + beat * beatDuration);
                if (beatX >= dirty.getX() && beatX < dirty.getRight())
                    g.drawVerticalLine(beatX, (float)beatY, bottom);
            }
        }
    }

    void ArrangementRulerCore::drawPlayhead(juce::Graphics& g)
    {
        int x = timeToX(m_playheadTime);
        if (x < 0 || x > getWidth())
            return;

        g.setColour(fromU32(Col::accent));
        g.drawVerticalLine(x, 0.f, (float)getHeight());

        // Triangle marker
        juce::Path triangle;
        triangle.addTriangle((float)x - 5.f, 0.f,
                             (float)x + 5.f, 0.f,
                             (float)x, 8.f);
        g.fillPath(triangle);
    }

    void ArrangementRulerCore::drawLoopRegion(juce::Graphics& g)
    {
        int x1 = timeToX(m_loopStart);
        int x2 = timeToX(m_loopEnd);

        if (x2 <= 0 || x1 >= getWidth())
            return;

        juce::Rectangle<float> loopRect((float)x1, 0.f,
                                         (float)(x2 - x1), (float)getHeight());

        g.setColour(fromU32(Col::loopRegion));
        g.fillRect(loopRect);

        g.setColour(fromU32(0xFFA34CFF)); // violetBright loop edge
        g.drawRect(loopRect, 1.f);
    }

    void ArrangementRulerCore::showRangeMenu()
    {
        juce::PopupMenu menu;
        menu.addItem(1, "Remove loop range");
        ::DAW::UI::showApexMenu(menu, juce::PopupMenu::Options().withTargetComponent(this),
            [safe = juce::Component::SafePointer<ArrangementRulerCore>(this)](int result)
            {
                if (result == 1 && safe && safe->loopEnabled() && safe->onLoopRegionChanged)
                    safe->onLoopRegionChanged(0.0, 0.0);
            });
    }

    void ArrangementRulerCore::cancelRangeHold()
    {
        m_rangeHoldCandidate = false;
        m_rangeRipple.cancel();
    }

    void ArrangementRulerCore::coast(double now)
    {
        auto* viewport = findParentComponentOfClass<juce::Viewport>();
        if (!viewport || !viewport->getViewedComponent() || loopEnabled() || m_pointer >= 0)
            return glide.stop();
        const int width = viewport->getViewedComponent()->getWidth();
        const int next = juce::roundToInt(glide.x.advance(viewport->getViewPositionX(), 0,
            juce::jmax(0, width - viewport->getViewWidth()), now));
        if (next != viewport->getViewPositionX())
            viewport->setViewPosition(next, viewport->getViewPositionY());
    }

    void ArrangementRulerCore::cancelForPinch()
    {
        glide.stop();
        if (m_pointer < 0 || m_cancelled) return;
        cancelRangeHold();
        m_cancelled = true;
        m_loopStart = m_savedStart;
        m_loopEnd = m_savedEnd;
        repaint();
    }

    void ArrangementRulerCore::mouseDown(const juce::MouseEvent& e)
    {
        const bool rulerMoving = stopCoasting();
        const bool timelineMoving = onBrakeTimeline && onBrakeTimeline();
        const bool brake = e.source.isTouch() && (rulerMoving || timelineMoving);
        if (e.source.isTouch() && onBeginPinch && onBeginPinch())
        {
            cancelForPinch();
            return;
        }
        if (m_pointer >= 0 || (e.source.isTouch()
            && juce::Desktop::getInstance().getNumDraggingMouseSources() > 1))
        {
            cancelForPinch();
            return;
        }
        m_editLoop = loopEnabled();
        const auto time = xToTime(e.x);
        const bool inside = m_editLoop && m_loopStart >= 0.0 && m_loopEnd > m_loopStart
            && time >= m_loopStart && time <= m_loopEnd;
        if (e.mods.isPopupMenu()) { if (inside) showRangeMenu(); return; }
        m_rangeHoldCandidate = inside && e.source.isTouch();
        if (m_rangeHoldCandidate)
            m_rangeRipple.begin(e, rangeHoldMs, rangeHoldSlop);
        m_pointer = e.source.getIndex();
        m_cancelled = m_dragging = false;
        m_brakeTouch = brake;
        m_savedStart = m_loopStart;
        m_savedEnd = m_loopEnd;
        m_dragStart = e.getPosition();
        m_scrollStart = m_scrollOffsetX;
        if (!m_editLoop)
        {
            if (auto* viewport = findParentComponentOfClass<juce::Viewport>())
                m_scrollStart = viewport->getViewPositionX();
            if (e.source.isTouch()) glide.x.begin(m_scrollStart, glide.now());
            return;
        }
        m_loopAnchor = juce::jmax(0.0, time);
        if (m_loopEnd > m_loopStart && m_loopStart >= 0.0)
        {
            const int d1 = std::abs(e.x - timeToX(m_loopStart));
            const int d2 = std::abs(e.x - timeToX(m_loopEnd));
            const int hit = e.source.isTouch() ? 14 : 7;
            if (juce::jmin(d1, d2) <= hit)
                m_loopAnchor = d1 <= d2 ? m_loopEnd : m_loopStart;
        }
    }

    void ArrangementRulerCore::mouseDrag(const juce::MouseEvent& e)
    {
        if (m_pointer != e.source.getIndex() || m_cancelled) return;
        if (m_editLoop != loopEnabled() || (e.source.isTouch()
            && juce::Desktop::getInstance().getNumDraggingMouseSources() > 1))
        {
            cancelForPinch();
            return;
        }
        // The ruler is pinned to the viewport. Use the original down anchor,
        // never add cumulative motion to the already scrolled position.
        const auto delta = e.getPosition() - m_dragStart;
        if (!m_dragging && std::abs(delta.y) > rangeHoldSlop && std::abs(delta.y) > std::abs(delta.x))
        { cancelForPinch(); return; }
        if (!m_dragging && std::abs(delta.x) < (e.source.isTouch() ? 6 : 3))
        {
            if (m_rangeHoldCandidate && e.getPosition().getDistanceFrom(m_dragStart) > rangeHoldSlop)
                cancelForPinch();
            return;
        }
        m_dragging = true;
        cancelRangeHold();
        if (!m_editLoop)
        {
            if (auto* viewport = findParentComponentOfClass<juce::Viewport>())
            {
                viewport->setViewPosition(juce::jmax(0, m_scrollStart - delta.x),
                                          viewport->getViewPositionY());
                if (e.source.isTouch()) glide.x.sample(viewport->getViewPositionX(), glide.now());
            }
            return;
        }
        const auto current = juce::jmax(0.0, xToTime(e.x));
        m_loopStart = juce::jmin(current, m_loopAnchor);
        m_loopEnd = juce::jmax(current, m_loopAnchor);
        repaint();
    }

    void ArrangementRulerCore::mouseUp(const juce::MouseEvent& e)
    {
        if (m_pointer != e.source.getIndex()) return;
        // A drag can start even after the wave turns mint. Check the final
        // position before handing this release to the menu, edit or seek.
        mouseDrag(e);
        const bool openMenu = m_rangeHoldCandidate && !m_cancelled && !m_dragging
            && e.getLengthOfMousePress() >= rangeHoldMs;
        cancelRangeHold();
        m_pointer = -1;
        const bool commit = !m_cancelled && m_editLoop && m_dragging && m_loopEnd > m_loopStart;
        const bool seek = !m_brakeTouch && !m_cancelled && !m_dragging;
        if (!m_cancelled && !m_editLoop && m_dragging && e.source.isTouch())
            glide.release();
        else
            glide.stop();
        m_dragging = false;
        if (!commit)
        {
            m_loopStart = m_savedStart;
            m_loopEnd = m_savedEnd;
        }
        repaint();
        if (openMenu)
        {
            if (isShowing() && isEnabled()) showRangeMenu();
            return;
        }
        if (commit && onLoopRegionChanged) onLoopRegionChanged(m_loopStart, m_loopEnd);
        else if (seek && onPlayheadMoved) onPlayheadMoved(juce::jmax(0.0, xToTime(e.x)));
    }

    double ArrangementRulerCore::xToTime(int x) const
    {
        return m_zoom.xToTime((double)(x + m_scrollOffsetX));
    }

    int ArrangementRulerCore::timeToX(double time) const
    {
        return (int)m_zoom.timeToX(time) - m_scrollOffsetX;
    }

} // namespace ArrangementEditor

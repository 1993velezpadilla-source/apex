// ===========================================================================
// ClipRenderCore.cpp
// ===========================================================================
#include "ClipRenderCore.h"
#if JUCE_ANDROID
 #include "WaveformColumnCache.h"
 #include "LiteWaveformPeakCache.h"
#endif
#include "../../../Source/UICore/GraphicsQuality.h"
#include "../../../Source/UICore/BeatMakingFeaturePolicy.h"
#include "TouchNavigationMath.h"
#include "../../../Source/UICore/ApexPointerPolicy.h"
#include "ClipPitchCore.h"
#include "ClipGainCore.h"
#include "ClipWaveformColourCore.h"
#include "../../../Source/UICore/PlaylistWaveformGeometryCore.h"
#include "ClipBodyColourCore.h"
#include "ArrangementViewCore.h"
#include "ArrangementToolCursor.h"
#include "EditorToolCore.h"
#include "../../../Source/UICore/ApexPhoneToolsVisuals.h"
#include "PatternClipRenderer.h"
#include "../../../Source/DiagnosticsCore/TimelinePaintMetrics.h"
#include "../../../Source/UICore/CursorThemeCore.h"

namespace ArrangementEditor
{
    namespace Col
    {
        // APEX signal-core tokens (see ThemeCore::ApexTokens)
        constexpr uint32_t bg           = 0xFF05070C;
        constexpr uint32_t text         = 0xFFF2F4FA;
        constexpr uint32_t textDim      = 0xFF687083;
        constexpr uint32_t accent       = 0xFFFF1678;
        constexpr uint32_t border       = 0xFF1A2233;
        constexpr uint32_t clipBase     = 0xFF0E111B;
        constexpr uint32_t waveform     = 0xCCFFFFFF; // unused: waveform now follows clip colour
        constexpr uint32_t muteOverlay  = 0xBB05070C;
    }

    ClipRenderCore::ClipRenderCore(ArrangementClipModel& model,
                                   const TimelineZoomController& zoom,
                                   DAW::AudioFileManager::CachedAudioHandle cachedAudio,
                                   bool allowFileFallback)
        : m_clipData(model), m_clipId(model.id), m_zoom(zoom),
          m_cachedAudio(std::move(cachedAudio)), m_allowFileFallback(allowFileFallback)
    {
        // CRITICAL: Disable JUCE's automatic component image caching
        // This was causing waveforms to not update when clip properties changed
        setCachedComponentImage(nullptr);
        setBufferedToImage(false);

        m_waveformCache = std::make_unique<ClipWaveformCacheCore>();
        auto safe = juce::Component::SafePointer<ClipRenderCore>(this);
        m_waveformCache->onPeaksReady = [safe]() { if (safe != nullptr) safe->repaint(); };

        m_pianoRollBtn = std::make_unique<PianoRollButtonCore>(PianoRollButtonCore::Style::ClipOverlay);
        m_pianoRollBtn->onClick = [this]() {
            if (DAW::BeatMakingFeaturePolicy::kPianoRollEnabled && onPianoRollClick)
                onPianoRollClick();
        };
        // Retain the component and callback for the future beat-making
        // update, but do not render or intercept touch/mouse/Pencil today.
        addChildComponent(*m_pianoRollBtn);
        m_pianoRollBtn->setEnabled(DAW::BeatMakingFeaturePolicy::kPianoRollEnabled);
        m_pianoRollBtn->setInterceptsMouseClicks(DAW::BeatMakingFeaturePolicy::kPianoRollEnabled, false);

        setSize(100, 80);
    }

    ClipRenderCore::~ClipRenderCore()
    {
        DBG("[CRASH TRACE] action=cliprender_destroyed");
        if (m_waveformCache)
            m_waveformCache->onPeaksReady = nullptr;
    }

    void ClipRenderCore::setModel(ArrangementClipModel& model)
    {
        updateClipData(model);
        repaint();
    }

    void ClipRenderCore::refresh()
    {
        TimelinePaintMetrics::inc(TimelinePaintMetrics::waveformRefreshes);
        std::lock_guard<std::recursive_mutex> lock(m_dataMutex);
        if (m_model)
        {
            // Tiny clips retain their block/selection visuals but do not need
            // waveform analysis.  Defer source work until a later zoom makes
            // the waveform readable again.
            if (!shouldRenderWaveform())
            {
                repaint();
                return;
            }

            const int widthPx = (int)(m_model->length * m_zoom.getPixelsPerSecond());

            // Visible-source hint â†’ zoom-adaptive peak resolution.
            int64_t visibleSamples = m_model->sourceEndSample - m_model->sourceStartSample;
            if (visibleSamples <= 0)
                visibleSamples = (int64_t)std::llround(juce::jmax(0.0, m_model->length) * engineSampleRate_);

            bool waveformRequestScheduled = false;
            if (m_cachedAudio)
                waveformRequestScheduled = m_waveformCache->setPeaksFromCachedOverview(m_cachedAudio);

            if (!waveformRequestScheduled && m_allowFileFallback && !m_model->sourcePath.empty())
            {
                m_waveformCache->requestPeaks(m_model->sourcePath, widthPx, visibleSamples);
                waveformRequestScheduled = true;
            }

            // A deferred processed/bounced buffer is captured by the cache but
            // intentionally does not start a worker while its renderer is
            // hidden or too small.  Once this visible renderer is refreshed,
            // activate that pending request alongside normal source requests.
            if (m_waveformCache->hasPendingBuffer())
                m_waveformCache->requestPeaksUpdate();

            if (waveformRequestScheduled)
                m_waveformNeedsUpdate = false;
        }
        repaint();
    }

    void ClipRenderCore::setCachedAudioHandle(DAW::AudioFileManager::CachedAudioHandle cachedAudio,
                                               bool allowFileFallback)
    {
        bool changed = false;
        {
            std::lock_guard<std::recursive_mutex> lock(m_dataMutex);
            changed = m_cachedAudio != cachedAudio || m_allowFileFallback != allowFileFallback;
            if (!changed)
                return;

            m_cachedAudio = std::move(cachedAudio);
            m_allowFileFallback = allowFileFallback;
            m_waveformNeedsUpdate = true;
        }

        if (isShowing() && shouldRenderWaveform())
            refresh();
    }

    void ClipRenderCore::setSelected(bool selected)
    {
        m_selected = selected;
        if (!selected) m_fadeEdit = false;
        repaint();
    }

    void ClipRenderCore::paint(juce::Graphics& g)
    {
        // Direct2D may paint on its swap-chain thread while the message thread
        // updates or drags m_clipData.  Serialize the complete read instead of
        // temporarily redirecting the shared m_model pointer to a stack object.
        // The old pointer swap was itself a cross-thread race and could expose
        // a dangling stack address during shutdown.
        std::lock_guard<std::recursive_mutex> lock(m_dataMutex);
        if (!m_model) return;

        // DEBUG: Increment paint counter to verify paint() is being called
        ++m_paintDebugCounter;
        if (TimelinePaintMetrics::active.load(std::memory_order_relaxed))
        {
            TimelinePaintMetrics::clipRenderPaints.fetch_add(1);
            TimelinePaintMetrics::clipsPainted.fetch_add(1);
        }

        auto b = getLocalBounds().toFloat();

        // Layer 1: Background
        drawBackground(g);

        // Layer 2: Waveform
        drawWaveform(g);

        // Layer 2b: Pattern step grid (for pattern clips)
        if (m_model->patternId.isNotEmpty() && !m_model->patternLanes.isEmpty()
            && ArrangementClipLodPolicy::drawPatternGrid(getWidth(), getHeight()))
        {
            auto waveArea = getLocalBounds().toFloat().reduced (2.0f);
            waveArea.removeFromTop (14.0f); // name bar

            PatternClipRenderer::paint (g, waveArea, m_model->patternLanes,
                                        m_model->patternTotalSteps,
                                        m_model->patternStepsPerBeat,
                                        m_model->patternBeatsPerBar,
                                        m_model->colour);
        }

        // The guide and its shading follow F. Waveform gain above always includes the fades.
        if (fadeEditing())
            drawFades(g);

        // Clip gain is shown by waveform height and the existing gain controls.

        // Layer 6: Mute overlay
        if (m_model->muted)
            drawMuteOverlay(g);

        // A horizontal pan usually paints a narrow clip-local stripe.
        // The four outer edges still paint normally, but no offscreen
        // decoration should allocate a font/path for a central stripe.
        const auto dirty = g.getClipBounds().getIntersection(getLocalBounds());
        const bool headerVisible = dirty.getY() < clipHeaderHeight() && !dirty.isEmpty();

        // Layer 7: Lock icon occupies (4,4)-(20,20) even below the header.
        if (m_model->locked && dirty.intersects(juce::Rectangle<int>(4, 4, 16, 16)))
            drawLockIcon(g);

        // Layer 8: Clip name (at the left edge of the clip)
        if (headerVisible && ArrangementClipLodPolicy::drawClipName(getWidth(), getHeight()))
            drawClipName(g);

        // Layer 9b: status badges live near the clip's bottom-left.
        // The offline HQ "Rendering..." banner alone spans the full width,
        // so keep its visual during a center-of-clip horizontal pan.
        const bool fullWidthStatus = m_renderingStretch
            && static_cast<int>(m_model->timePitch.mode) == 6;
        if (ArrangementClipLodPolicy::drawSecondaryDetails(getWidth(), getHeight())
            && (dirty.getX() < 240 || fullWidthStatus))
            drawTimePitchStatus(g);

        // Layer 10: Selection highlight
        if (m_selected)
            drawSelectionHighlight(g);

        // Layer 11: Hover glow
        if (m_hovered && ArrangementClipLodPolicy::drawSecondaryDetails(getWidth(), getHeight()))
            drawHoverGlow(g);

        // Layer 11b: Interactive handles (fade corners, edge resize, volume btn)
        drawClipHandles(g);
        // M / S / V / F share the left edge. The header
        // remains visible on every horizontal pan, but those buttons do
        // not need to be rebuilt when we repaint a distant clip column.
        if (headerVisible && dirty.intersects(juce::Rectangle<int>(0, 0, juce::jmin(getWidth(), 4 * (kHeaderButtonW + 2) + 2), clipHeaderHeight())))
        {
            drawMuteButton(g);
            drawSoloButton(g);
            drawVolumeButton(g);
            if (visibleHeaderButtons() >= 4 && !m_automationActive && !m_model->locked)
            {
                const auto r = headerButtonRect(3).toFloat().reduced(1.f,2.f);
                const bool on = fadeEditing();
                g.setColour(on ? juce::Colour(0xff58e1f1) : juce::Colours::black.withAlpha(.45f));
                g.fillRoundedRectangle(r,2.f);
                g.setColour(on ? juce::Colours::black : juce::Colours::white);
                g.drawText("F",r.toNearestInt(),juce::Justification::centred,false);
            }
        }
        // Drag status is now painted in the pinned ruler by ArrangementViewCore.
        // Never cover waveform pixels with the opaque trim/fade information.

        const float zoomGuide = m_zoomGuideFraction.load(std::memory_order_relaxed);
        if (zoomGuide >= 0.f)
        {
            const int x = juce::roundToInt(zoomGuide * (getWidth()-1));
            const float top = (float)clipHeaderHeight();
            g.setColour(juce::Colour(0xfff4bbdf));
            g.drawVerticalLine(x, top, (float)getHeight());
            juce::Path tip;
            tip.addTriangle(x-4.f, top, x+4.f, top, (float)x, top+5.f);
            g.fillPath(tip);
        }
        const int bladeX = m_bladePreviewX.load(std::memory_order_relaxed);
        if (bladeX >= 0)
        {
            const auto accent = juce::Colour(Col::accent);
            g.setColour(accent); g.drawVerticalLine(bladeX,0.f,(float)getHeight());
            const auto marker = bladeHandleRect();
            g.setColour(juce::Colour(Col::bg)); g.fillRoundedRectangle(marker,6.f);
            {
                juce::Graphics::ScopedSaveState save(g);
                g.addTransform(juce::AffineTransform::rotation(juce::MathConstants<float>::pi,
                    marker.getCentreX(), marker.getCentreY()));
                DAW::phoneui::drawGlyph(g, DAW::phoneui::Glyph::Split,
                    marker.reduced(marker.getWidth() * 0.12f), accent);
            }
            for (int i = 0; i < 2; ++i)
            {
                const float y = marker.getBottom() + 3.f + i * 6.f;
                if (y + 4.f >= getHeight()) break;
                const float x = (float) bladeX;
                g.setColour(accent.withAlpha(i == 0 ? 1.f : 0.68f));
                g.drawLine(x-4.f,y,x,y+4.f,1.7f);
                g.drawLine(x+4.f,y,x,y+4.f,1.7f);
            }
        }

        // Layer 12: Automation-active dim overlay
        if (m_automationActive)
        {
            g.setColour(juce::Colour(0xFF05070A).withAlpha(0.72f));
            g.fillRoundedRectangle(b, 3.0f);
        }

    }

    juce::Rectangle<float> ClipRenderCore::bladeHandleRect() const
    {
        const float side = float(juce::jmin(getWidth(), getHeight(), juce::jmax(1,clipHeaderHeight())));
        return {juce::jlimit(0.f, juce::jmax(0.f, float(getWidth())-side),
                             float(m_bladePreviewX.load(std::memory_order_relaxed))-side*0.5f),
                float(m_bladePreviewY.load(std::memory_order_relaxed)), side, side};
    }

    void ClipRenderCore::aimTouchBlade(int screenX)
    {
        auto* view = findParentComponentOfClass<ArrangementViewCore>();
        if (!view || !m_model) return;
        const auto p = view->getLocalPoint(nullptr, juce::Point<int>(screenX, 0));
        const double end = m_model->startTime + m_model->visualLength();
        if (end <= m_model->startTime) return;
        // Exact edges stay exact. The split command rejects them instead of
        // turning an edge snap into a one-sample fragment.
        m_bladeTime = juce::jlimit(m_model->startTime, end,
                                   view->snapTimeToGrid(view->screenXToTime(p.x)));
        const int x = juce::roundToInt((m_bladeTime-m_model->startTime)*m_zoom.getPixelsPerSecond());
        m_bladePreviewX.store(juce::jlimit(0, juce::jmax(0,getWidth()-1), x), std::memory_order_relaxed);
    }

    void ClipRenderCore::clearTouchBlade()
    {
        m_touchBlade.cancel();
        m_bladeSource.reset();
        m_bladeTime = -1.0;
        m_bladePreviewX.store(-1, std::memory_order_relaxed);
        m_bladePreviewY.store(0, std::memory_order_relaxed);
    }

    void ClipRenderCore::resized()
    {
        // Position Piano Roll button in top-right corner only when the clip is
        // wide enough to keep header controls usable and avoid overlapping the
        // lock icon (drawn at x=4, width=16).
        if (m_pianoRollBtn)
        {
            const bool showPianoRollButton = DAW::BeatMakingFeaturePolicy::kPianoRollEnabled
                && getWidth() >= 40;
            m_pianoRollBtn->setVisible(showPianoRollButton);
            // An invisible button must not reserve any hit region or overlap
            // audio clip badges.
            m_pianoRollBtn->setBounds(showPianoRollButton
                ? juce::Rectangle<int>(getWidth() - 24, 1, 22, 14)
                : juce::Rectangle<int>());
        }

        if (m_bladeTime >= 0.0 && m_model)
        {
            const int x = juce::roundToInt((m_bladeTime-m_model->startTime)*m_zoom.getPixelsPerSecond());
            m_bladePreviewX.store(juce::jlimit(0,juce::jmax(0,getWidth()-1),x),std::memory_order_relaxed);
        }

        // Zoom changes the projection of the source peaks. The arrangement's
        // visibility update requests peaks for newly drawable, dirty clips.
    }

    // -----------------------------------------------------------------------
    // Handle hit-zones â€” geometry helpers
    // -----------------------------------------------------------------------
    // Fade handles SLIDE with the fade length so the grab triangle always
    // sits at the fade's end point (like Pro Tools / Logic / Live).
    // Edge zones do TRIM (left-edge trim does not slip the audio inside).
    static constexpr int kHandleSize = 14;
    static constexpr int kEdgeWidth  = 10;

    juce::Rectangle<int> ClipRenderCore::fadeInHandleRect() const
    {
        // The fade-in grab zone is the LEFT half of the dedicated fade band
        // (the strip between the header and the green divider line). The grab
        // box tracks the end of the current fade-in so the triangle apex stays
        // under the cursor (Pro Tools / Logic style).
        if (!m_model) return {};
        const float pps = (float)m_zoom.getPixelsPerSecond();
        int fadePx = juce::jlimit(0, juce::jmax(0, getWidth() - 1),
                                   (int)std::lround(m_model->fadeInLength * pps));
        const int x = juce::jmax(0, fadePx - kHandleSize);
        return { x, clipHeaderHeight(), juce::jmin(kHandleSize, getWidth()), fadeBandRect().getHeight() };
    }

    juce::Rectangle<int> ClipRenderCore::fadeOutHandleRect() const
    {
        if (!m_model) return {};
        const float pps = (float)m_zoom.getPixelsPerSecond();
        int fadePx = juce::jlimit(0, juce::jmax(0, getWidth() - 1),
                                   (int)std::lround(m_model->fadeOutLength * pps));
        const int x = juce::jlimit(0, juce::jmax(0, getWidth() - kHandleSize),
                                    getWidth() - fadePx);
        return { x, clipHeaderHeight(), juce::jmin(kHandleSize, getWidth()), fadeBandRect().getHeight() };
    }

    // The full fade band (header bottom â†’ green divider line). Hit-testing in
    // this band is reserved exclusively for fades.
    juce::Rectangle<int> ClipRenderCore::fadeBandRect() const
    {
        return { 0, clipHeaderHeight(), getWidth(), juce::jmin(m_selected ? 26 : kHandleSize, juce::jmax(0, getHeight() - clipHeaderHeight())) };
    }

    juce::Rectangle<int> ClipRenderCore::leftEdgeRect() const
    {
        // Edge trim/stretch strip lives BELOW the green fade divider line so
        // the band directly under the header is reserved exclusively for the
        // fade in/out handles. This stops the edge zone from stealing grabs
        // meant for the fade triangles.
        const int top = fadeBandRect().getBottom();
        return { 0, top, m_selected ? juce::jmin(22, getWidth() / 4) : kEdgeWidth,
                 juce::jmax(0, getHeight() - top) };
    }

    juce::Rectangle<int> ClipRenderCore::rightEdgeRect() const
    {
        const int top = fadeBandRect().getBottom();
        const int width = m_selected ? juce::jmin(22, getWidth() / 4) : kEdgeWidth;
        return { getWidth() - width, top, width,
                 juce::jmax(0, getHeight() - top) };
    }

    juce::Rectangle<int> ClipRenderCore::moveGripRect() const
    {
        if (!m_selected || !m_model || m_model->locked) return {};
        const auto header=getLocalBounds().withHeight(clipHeaderHeight());
        const int right=m_pianoRollBtn && m_pianoRollBtn->isVisible()
                          ? m_pianoRollBtn->getX() : header.getRight();
        return header.withLeft(headerLayout().nameX).withRight(right);
    }

    juce::Rectangle<int> ClipRenderCore::moveDotsRect() const
    {
        if (moveGripRect().isEmpty() || getWidth()<68 || getHeight()-clipHeaderHeight()<14) return {};
        return juce::Rectangle<int>(26,10).withCentre({getWidth()/2,clipHeaderHeight()+5});
    }

    bool ClipRenderCore::isMoveHandle(juce::Point<int> pos) const
    {
        if (moveGripRect().contains(pos)) return true;
        return moveDotsRect().contains(pos)
            && (!fadeEditing() || (!fadeInHandleRect().expanded(8,0).contains(pos)
            && !fadeOutHandleRect().expanded(8,0).contains(pos)));
    }

    juce::Rectangle<float> ClipRenderCore::trimMarkerRect(bool left) const
    {
        if (!m_selected || !m_model || m_model->locked || getWidth()<24 || getHeight()<24) return {};
        const float width=5.5f;
        const float roomBelowFade=float(getHeight()-2*(clipHeaderHeight()+12));
        const float height=juce::jlimit(6.f,28.f,roomBelowFade);
        return {left ? 0.75f : getWidth()-width-0.75f,(getHeight()-height)*0.5f,width,height};
    }

    juce::Rectangle<int> ClipRenderCore::volumeButtonRect() const
    {
        // Third small pill after M/S. All three controls remain in the
        // 16-pixel clip header, not over the waveform or text.
        return headerButtonRect(2);
    }

    juce::Rectangle<int> ClipRenderCore::muteButtonRect() const
    {
        return headerButtonRect(0);
    }

    juce::Rectangle<int> ClipRenderCore::soloButtonRect() const
    {
        return headerButtonRect(1);
    }

    void ClipRenderCore::toggleFadeEditing()
    {
        if (!m_model || m_model->locked || m_automationActive) return;
        m_fadeEdit = !m_fadeEdit;
        repaint();
        if (m_fadeEdit && !m_selected && onClick) onClick(juce::ModifierKeys{});
    }

    juce::Rectangle<float> ClipRenderCore::bendHandle(bool incoming) const
    {
        if (!fadeEditing()) return {};
        const auto length = incoming ? m_model->fadeInLength : m_model->fadeOutLength;
        const float w = juce::jmin(float(getWidth()), float(length * m_zoom.getPixelsPerSecond()));
        if (w <= 0.f) return {};
        const int shape = int(incoming ? m_model->fadeInCurve : m_model->fadeOutCurve);
        const auto grip=DAW::mobile::fadeGrip(fadeEditing(),incoming,w,
            DAW::SoundEngine::ApexClipGainFadeCore::curve(.5f,shape),
            getWidth(),getHeight(),clipHeaderHeight());
        if (!grip.visible) return {};
        juce::Point<float> centre {grip.x,grip.y};
        // A steep midpoint can reach the opposite length square when the
        // fades overlap. Keep both controls usable without moving the curve.
        const auto left = fadeInHandleRect().withHeight(kHandleSize).toFloat();
        const auto right = fadeOutHandleRect().withHeight(kHandleSize).toFloat();
        if (left.expanded(6.f).contains(centre) || right.expanded(6.f).contains(centre))
        {
            const float clearY = left.getBottom() + 7.f;
            if (clearY <= getHeight() - 6.f)
                centre.y = clearY;
            else
            {
                // A short lane has no room below the squares. Choose the
                // nearest free spot in this grip's half of the clip.
                const float lo = incoming ? 12.f : getWidth() * .5f + 6.f;
                const float hi = incoming ? getWidth() * .5f - 6.f : getWidth() - 12.f;
                for (float gap : {6.f, 3.f, 1.f})
                {
                    const auto a = left.expanded(gap), b = right.expanded(gap);
                    float best = float(getWidth());
                    for (float x : {a.getX(), a.getRight(), b.getX(), b.getRight()})
                    {
                        if (x < lo || x > hi || (x > a.getX() && x < a.getRight())
                            || (x > b.getX() && x < b.getRight())) continue;
                        const float distance = std::abs(x - grip.x);
                        if (distance < best) { centre.x = x; best = distance; }
                    }
                    if (best < getWidth()) break;
                }
            }
        }
        return juce::Rectangle<float>(10.f,10.f).withCentre(centre);
    }

    ClipRenderCore::Zone ClipRenderCore::hitTestZone(juce::Point<int> pos, bool direct) const
    {
        if (!m_model) return Zone::None;

        if (muteButtonRect().contains(pos)) return Zone::MuteBtn;
        if (soloButtonRect().contains(pos)) return Zone::SoloBtn;
        if (volumeButtonRect().contains(pos)) return Zone::VolumeBtn;
        if (!m_model->locked && !m_automationActive && headerButtonRect(3).contains(pos)) return Zone::FadeBtn;
        if (fadeEditing() && pos.y >= clipHeaderHeight())
        {
            // Keep length controls and the trim grips reachable when zoomed out.
            if (fadeInHandleRect().withHeight(kHandleSize).contains(pos)) return Zone::FadeIn;
            if (fadeOutHandleRect().withHeight(kHandleSize).contains(pos)) return Zone::FadeOut;
            if (trimMarkerRect(true).contains(pos.toFloat())) return Zone::ResizeLeft;
            if (trimMarkerRect(false).contains(pos.toFloat())) return Zone::ResizeRight;
            const auto a = bendHandle(true), b = bendHandle(false);
            const float r = direct ? 12.f : 7.f;
            const auto da = a.isEmpty() ? 1.e6f : a.getCentre().getDistanceFrom(pos.toFloat());
            const auto db = b.isEmpty() ? 1.e6f : b.getCentre().getDistanceFrom(pos.toFloat());
            if (juce::jmin(da,db) <= r) return da <= db ? Zone::BendIn : Zone::BendOut;
        }

        // The fade band (header bottom â†’ green divider line) is reserved
        // exclusively for fade in/out. The left half grows fade-in, the right
        // half grows fade-out. Edges never steal grabs from this band.
        if (isMoveHandle(pos)) return Zone::None;
        // In short lanes the geometric centre can overlap the fade band.
        // Only the painted trim grip takes priority there. Header buttons above already won.
        if (trimMarkerRect(true).contains(pos.toFloat())) return Zone::ResizeLeft;
        if (trimMarkerRect(false).contains(pos.toFloat())) return Zone::ResizeRight;
        const auto fadeBand = fadeBandRect();
        const int grip = juce::jmin(m_selected ? 22 : direct ? 18 : 10, getWidth() / 4);
        if (fadeEditing() && fadeBand.contains(pos))
        {
            const int padding = direct ? 8 : 3;
            const auto in = fadeInHandleRect().expanded(padding, 0);
            const auto out = fadeOutHandleRect().expanded(padding, 0);
            const bool hitsIn = in.contains(pos), hitsOut = out.contains(pos);
            if (hitsIn && hitsOut)
                return std::abs(pos.x - in.getCentreX()) <= std::abs(pos.x - out.getCentreX())
                    ? Zone::FadeIn : Zone::FadeOut;
            if (hitsIn) return Zone::FadeIn;
            if (hitsOut) return Zone::FadeOut;
            return (pos.x < getWidth() / 2) ? Zone::FadeIn : Zone::FadeOut;
        }

        // Below the green line: edges do trim / stretch.
        if (direct && m_selected && pos.y >= fadeBand.getBottom())
        {
            const int reach = juce::jmin(36, getWidth() / 3);
            if (pos.x < reach) return Zone::ResizeLeft;
            if (pos.x >= getWidth() - reach) return Zone::ResizeRight;
        }
        if (direct && pos.y >= fadeBandRect().getBottom())
        {
            if (pos.x < grip) return Zone::ResizeLeft;
            if (pos.x >= getWidth() - grip) return Zone::ResizeRight;
        }
        if (leftEdgeRect().contains(pos))      return Zone::ResizeLeft;
        if (rightEdgeRect().contains(pos))     return Zone::ResizeRight;
        return Zone::None;
    }

    void ClipRenderCore::updateCursorForZone(Zone z, const juce::MouseEvent& e)
    {
        using C = DAW::CursorThemeCore;
        if (!m_model || s_viewOnlyMode.load(std::memory_order_relaxed)
            || z == Zone::MuteBtn || z == Zone::SoloBtn || z == Zone::VolumeBtn || z == Zone::FadeBtn)
            return setMouseCursor(C::getDefaultArrow());
        auto* view = findParentComponentOfClass<ArrangementViewCore>();
        const auto tool = view ? view->getToolState().getActiveTool() : EditorTool::Select;
        if (tool != EditorTool::Select) return setMouseCursor(cursorForTool(tool));
        if (!m_selected || m_model->locked) return setMouseCursor(C::getDefaultArrow());
        if (z == Zone::BendIn || z == Zone::BendOut)
            return setMouseCursor(juce::MouseCursor::UpDownResizeCursor);
        if (z != Zone::None) return setMouseCursor(C::getResizeWE());
        if (e.y < clipHeaderHeight() && !moveGripRect().contains(e.getPosition()))
            return setMouseCursor(C::getDefaultArrow());
        // Selected body and title both forward to handleSelectTool. Ctrl
        // toggles the selection instead of moving it. The buttons won above.
        const bool move = !e.mods.isCtrlDown() && !e.mods.isCommandDown() && !e.mods.isRightButtonDown();
        setMouseCursor(move ? C::getHand() : C::getDefaultArrow());
    }

    void ClipRenderCore::mouseEnter(const juce::MouseEvent& e)
    {
        m_hovered = true;
        m_hoveredZone = hitTestZone(e.getPosition(), e.source.isTouch());
        updateCursorForZone(m_hoveredZone, e);
        repaint();
    }

    void ClipRenderCore::mouseExit(const juce::MouseEvent&)
    {
        m_hovered = false;
        m_hoveredZone = Zone::None;
        setMouseCursor(DAW::CursorThemeCore::getStandard(juce::MouseCursor::NormalCursor));
        repaint();
    }

    void ClipRenderCore::mouseMove(const juce::MouseEvent& e)
    {
        const Zone z = hitTestZone(e.getPosition(), e.source.isTouch());
        updateCursorForZone(z, e);
        if (z != m_hoveredZone)
        {
            m_hoveredZone = z;
            repaint();
        }
    }

    void ClipRenderCore::cancelPointerEdit(bool keepBlade)
    {
        const bool editing = m_gainDragActive || bending() || getActiveGroupEditKind() != ClipGroupEditCore::Kind::None;
        const bool visibleGesture = editing || m_toolTapPending || m_headerTouchPending
            || m_touchMenuPending || m_showTrimTooltip || m_activeZone != Zone::None
            || m_bladePreviewX.load(std::memory_order_relaxed) >= 0;
        m_cancelledPointerEdit = true;
        m_zoomGuideFraction.store(-1.f, std::memory_order_relaxed);
        m_toolTapPending = false;
        m_toolTapCancelled = true;
        if (keepBlade && m_bladeTime >= 0.0)
        {
            m_touchBlade.cancel();
            m_bladeSource.reset();
            m_bladePreviewY.store(0, std::memory_order_relaxed);
        }
        else clearTouchBlade();
        m_touchMenuPending = false;
        m_headerTouchPending = false;
        m_delegatesTouchPan = false;
        m_gainDragActive = false;
        m_activeZone = Zone::None;
        m_showTrimTooltip = false;
        m_trimTooltipText = {};
        if (visibleGesture) repaint();
        // The callback may replace this renderer. No member access afterwards.
        if (editing)
        {
            auto rollback = onEditCancel;
            if (rollback) rollback();
        }
    }

    void ClipRenderCore::mouseDown(const juce::MouseEvent& e)
    {
        if (e.source.isTouch())
            if (auto* view = findParentComponentOfClass<ArrangementViewCore>())
                if (view->beginClipPinch()) return;
        if (m_touchBlade.active)
        {
            cancelPointerEdit(true);
            return;
        }
        m_cancelledPointerEdit = false;
        m_delegatesTouchPan = false;
        m_touchMenuPending = false;
        m_headerTouchPending = false;
        m_toolTapPending = m_toolTapCancelled = false;
        m_touchBlade.cancel();
        repaint();
        if (!m_model)
        {
            if (auto* parent = getParentComponent())
                parent->mouseDown(e.getEventRelativeTo(parent));
            return;
        }

        // Free View Mode guard (global flag): cannot be bypassed by any
        // creation path or renderer rebuild.
        if (s_viewOnlyMode.load(std::memory_order_relaxed))
            return;

        // Touching a region claims the prior fling even on a stationary tap.
        // A clip owns this pointer, so parent mouseDown is not guaranteed to
        // see it; stop the old inertia before selection callbacks run.
        if (e.source.getType() == juce::MouseInputSource::InputSourceType::touch)
            if (auto* view = findParentComponentOfClass<ArrangementViewCore>())
                if (view->stopTouchMomentumOnClipPress())
                {
                    // A touch that stops a moving timeline cannot also
                    // trigger edit, mute, erase, split or selection.
                    m_activeZone = Zone::None;
                    m_delegatesTouchPan = true;
                    view->beginTouchPanGesture(e, true);
                    return;
                }

        // Right-click must reach the parent context menu without selecting,
        // trimming, muting or disturbing an existing multi-selection.
        if (e.mods.isRightButtonDown())
        {
            if (auto* parent = getParentComponent())
                parent->mouseDown(e.getEventRelativeTo(parent));
            return;
        }

        const Zone z = hitTestZone(e.getPosition(), e.source.isTouch());

        if (!e.source.isTouch()) updateCursorForZone(z, e);

        // Explicit tools take precedence over the Select tool's first-tap
        // selection and edge handles. Destructive touch edits wait for release.
        if (auto* view = findParentComponentOfClass<ArrangementViewCore>())
        {
            const auto tool = view->getToolState().getActiveTool();
            const bool bladeHandle = tool == EditorTool::Split && view->getToolState().useTouchBladeSwipe()
                && m_bladePreviewX.load(std::memory_order_relaxed) >= 0
                && bladeHandleRect().expanded(8.f).contains(e.position);
            const bool header = !bladeHandle && (z == Zone::VolumeBtn || z == Zone::MuteBtn || z == Zone::SoloBtn || z == Zone::FadeBtn);
            if (!header && tool != EditorTool::Select && tool != EditorTool::Stretch)
            {
                if (tool == EditorTool::Split || tool == EditorTool::MultiSelect || DAW::ApexPointerPolicy::isDirect(e))
                {
                    if (tool == EditorTool::Split && m_model->locked) return;
                    if (tool == EditorTool::Split && view->getToolState().useTouchBladeSwipe())
                    {
                        m_toolTapPending = true;
                        m_toolTapEpoch = view->getTouchGestureEpoch();
                        m_toolTapMode = (int)tool;
                        // A stationary marker survives finger-up. Only a press on
                        // that visible scissors handle can enter the cut animation.
                        const bool onHandle = m_bladePreviewX.load(std::memory_order_relaxed) >= 0
                            && bladeHandleRect().expanded(8.f).contains(e.position);
                        auto visible = getLocalBounds();
                        if (auto* vp = findParentComponentOfClass<juce::Viewport>())
                            visible = visible.getIntersection(getLocalArea(vp, vp->getLocalBounds()));
                        view->claimBlade(this);
                        m_bladeTop = visible.getY();
                        const int bottom = juce::jmax(m_bladeTop + 1, visible.getBottom() - int(bladeHandleRect().getHeight()));
                        m_bladePreviewY.store(m_bladeTop, std::memory_order_relaxed);
                        m_touchBlade.begin(e.source.getIndex(), e.getScreenX(), e.getScreenY(),
                                           onHandle, bottom-m_bladeTop);
                        if (!onHandle) aimTouchBlade(e.getScreenX());
                        m_bladeSource = *m_model;
                        repaint();
                        return;
                    }
                    // Scrub is continuous seeking rather than a destructive tap.
                    // Pinch remains owned by the global two-finger navigation.
                    if (tool == EditorTool::TimeScrub)
                    {
                        m_toolTapPending = true;
                        m_toolTapEpoch = view->getTouchGestureEpoch();
                        m_toolTapMode = (int)tool;
                        m_toolTapScreen = e.getScreenPosition();
                        view->mouseDown(e.getEventRelativeTo(view));
                        return;
                    }
                    m_toolTapPending = true;
                    m_toolTapEpoch = view->getTouchGestureEpoch();
                    m_toolTapMode = (int)tool;
                    m_toolTapScreen = e.getScreenPosition();
                    if (e.source.isTouch() && tool != EditorTool::Zoom)
                    {
                        // Erase, split-by-tap, and multiselect stay pending
                        // while the viewport decides between tap and swipe.
                        m_delegatesTouchPan = true;
                        view->beginTouchPanGesture(e);
                    }
                    if (tool == EditorTool::Zoom)
                    {
                        m_zoomPressScale = view->getZoom().getPixelsPerSecond();
                        m_zoomGuideFraction.store(juce::jlimit(0.f, 1.f, e.position.x / juce::jmax(1, getWidth()-1)),
                                                  std::memory_order_relaxed);
                        repaint();
                    }
                    return;
                }
                view->mouseDown(e.getEventRelativeTo(view));
                return;
            }
        }

        if (DAW::ApexPointerPolicy::isDirect(e) && (z == Zone::VolumeBtn || z == Zone::MuteBtn || z == Zone::SoloBtn || z == Zone::FadeBtn))
        {
            if (auto* view = findParentComponentOfClass<ArrangementViewCore>())
            {
                m_headerTouchPending = true;
                m_headerTouchEpoch = view->getTouchGestureEpoch();
                m_headerTouchSource = e.source.getIndex();
                m_activeZone = z;
                if (e.source.isTouch())
                {
                    m_delegatesTouchPan = true;
                    view->beginTouchPanGesture(e);
                }
                return;
            }
        }

        // Volume / Mute buttons â†’ fire callback and consume
        if (z == Zone::FadeBtn)
        {
            m_activeZone = z;
            toggleFadeEditing();
            return;
        }
        if (z == Zone::VolumeBtn)
        {
            if (onVolumeButtonClicked) onVolumeButtonClicked();
            m_activeZone = Zone::VolumeBtn; // marks the gesture as consumed
            return;
        }
        if (z == Zone::MuteBtn)
        {
            if (onMuteButtonClicked) onMuteButtonClicked();
            m_activeZone = Zone::MuteBtn;
            return;
        }
        if (z == Zone::SoloBtn)
        {
            if (onSoloButtonClicked) onSoloButtonClicked();
            m_activeZone = Zone::SoloBtn;
            return;
        }

        // First tap selects. Dragging a finger over an unselected region
        // must not change the track, inspector, FX panel or clip group.
        if (!m_selected)
        {
            if (e.source.isTouch())
                if (auto* view = findParentComponentOfClass<ArrangementViewCore>())
                {
                    m_activeZone = Zone::None;
                    m_delegatesTouchPan = true;
                    view->beginTouchPanGesture(e);
                    return;
                }
            m_activeZone = Zone::VolumeBtn;
            const auto select = onClick;
            if (select) select(e.mods);
            return;
        }

        // At overview zoom the fade and trim targets can cover the entire
        // body. A stationary tap is still a menu gesture. Movement edits.
        const bool compactTap = DAW::ApexPointerPolicy::isDirect(e)
            && (getWidth() < 104 || getHeight() - clipHeaderHeight() < 54);
        if ((compactTap || (z == Zone::None && !isMoveHandle(e.getPosition())))
            && e.mods.isLeftButtonDown() && !e.mods.isAnyModifierKeyDown())
        {
            if (auto* view = findParentComponentOfClass<ArrangementViewCore>())
            {
                m_touchMenuPending = view->getToolState().getActiveTool() == EditorTool::Select;
                m_touchMenuGestureEpoch = view->getTouchGestureEpoch();
                m_touchMenuDownScreen = e.getScreenPosition();
            }
        }

        // NOTE: the Alt+drag waveform clip-gain gesture is DISABLED for now —
        // it conflicted with the expected waveform interactions. The dedicated
        // gain handle remains the way to adjust clip gain.

        // A locked clip remains selectable but its edge and fade controls
        // cannot mutate the underlying source window.
        if (m_model->locked && z != Zone::None) return;

        // Fade / resize handles begin an interactive edit
        if (z != Zone::None)
        {
            m_activeZone        = z;
            m_dragStartX        = e.getScreenPosition().x;
            m_lastEditDeltaSeconds = 0.0;
            m_dragStartLength   = m_model->length;
            m_dragStartFadeIn   = m_model->fadeInLength;
            m_dragStartFadeOut  = m_model->fadeOutLength;
            m_dragStartTime     = m_model->startTime;
            m_dragStartSrcOff   = m_model->sourceOffset;
            m_dragStartSrcStart = m_model->sourceStartSample;
            m_dragStartSrcEnd   = m_model->sourceEndSample;
            m_dragStartStretch  = m_model->timePitch.stretchRatio;
            m_dragStartCurveIn  = m_model->fadeInCurve;
            m_dragStartCurveOut = m_model->fadeOutCurve;
            // Stretch mode is engaged either by the dedicated Stretch tool
            // or by holding Shift during an edge drag (power-user fallback).
            bool toolIsStretch = false;
            if (auto* arrView = findParentComponentOfClass<ArrangementViewCore>())
                toolIsStretch = (arrView->getToolState().getActiveTool() == EditorTool::Stretch);
            m_dragStretchMode   = toolIsStretch || e.mods.isShiftDown();

            m_bendStartY = e.getScreenY();
            if (bending()) m_touchMenuPending = false;
            if (onEditBegin) onEditBegin();
            if (bending() && e.getNumberOfClicks() == 2)
            {
                (z == Zone::BendIn ? m_model->fadeInCurve : m_model->fadeOutCurve) = 0.f;
                m_activeZone = Zone::None;
                if (onEditLive) onEditLive();
                if (onEditCommit) onEditCommit();
                m_cancelledPointerEdit = true;
                repaint();
            }
            return;
        }

        // Otherwise forward to parent for normal click/select/drag-move
        if (auto* parent = getParentComponent())
            parent->mouseDown(e.getEventRelativeTo(parent));
    }

    void ClipRenderCore::mouseDrag(const juce::MouseEvent& e)
    {
        if (m_cancelledPointerEdit) return;
        if (m_delegatesTouchPan)
        {
            if (auto* parent = getParentComponent())
                parent->mouseDrag(e.getEventRelativeTo(parent));
            return;
        }
        if (m_toolTapPending)
        {
            if (m_toolTapMode == (int)EditorTool::Split && m_touchBlade.active)
            {
                auto* view = findParentComponentOfClass<ArrangementViewCore>();
                if (!view || view->getTouchGestureEpoch() != m_toolTapEpoch || view->getToolState().getActiveTool() != EditorTool::Split
                    || !view->getToolState().useTouchBladeSwipe() || s_viewOnlyMode.load(std::memory_order_relaxed))
                    m_touchBlade.cancel();
                else m_touchBlade.move(e.source.getIndex(),e.getScreenX(),e.getScreenY());
                if (m_touchBlade.active && m_model && view)
                {
                    if (!m_touchBlade.armed) aimTouchBlade(m_touchBlade.aimX);
                    m_bladePreviewY.store(m_bladeTop + m_touchBlade.travel, std::memory_order_relaxed);
                }
                else { m_toolTapCancelled = true; clearTouchBlade(); }
                repaint(); return;
            }
            if (m_toolTapMode == (int)EditorTool::TimeScrub)
            {
                if (auto* view = findParentComponentOfClass<ArrangementViewCore>())
                    if (!s_viewOnlyMode.load(std::memory_order_relaxed)
                        && view->getTouchGestureEpoch() == m_toolTapEpoch
                        && view->getToolState().getActiveTool() == EditorTool::TimeScrub)
                        view->mouseDrag(e.getEventRelativeTo(view));
                return;
            }
            if (m_toolTapMode == (int)EditorTool::Zoom)
            {
                const int travel = e.getScreenY() - m_toolTapScreen.y;
                if (!m_toolTapCancelled && std::abs(travel) < 6) return;
                m_toolTapCancelled = true; // release must not also perform a tap zoom
                auto* view = findParentComponentOfClass<ArrangementViewCore>();
                auto* viewport = findParentComponentOfClass<juce::Viewport>();
                if (view && viewport && view->getTouchGestureEpoch() == m_toolTapEpoch
                    && view->getToolState().getActiveTool() == EditorTool::Zoom && !s_viewOnlyMode.load())
                {
                    auto scale = view->getZoom().scale();
                    scale.pixelsPerSecond = TimelineZoomController::clipDragScale(m_zoomPressScale, travel);
                    const auto focus = viewport->getLocalPoint(nullptr, m_toolTapScreen);
                    view->zoomTo(scale, {(double)focus.x, (double)focus.y}, true);
                }
                return;
            }
            if (!TouchNavigationMath::withinTapSlop(m_toolTapScreen.x,m_toolTapScreen.y,
                e.getScreenPosition().x,e.getScreenPosition().y))
                m_toolTapCancelled = true;
            return;
        }
        if (m_headerTouchPending) return;
        if (m_touchMenuPending && ! TouchNavigationMath::withinTapSlop(
                m_touchMenuDownScreen.x, m_touchMenuDownScreen.y,
                e.getScreenPosition().x, e.getScreenPosition().y))
        {
            m_touchMenuPending = false;
            repaint();
        }

        if (m_touchMenuPending && m_activeZone != Zone::None) return;

        // Free View Mode guard (global flag): a drag that began before the
        // mode was switched on must not keep moving the clip.
        if (s_viewOnlyMode.load(std::memory_order_relaxed))
            return;


        std::lock_guard<std::recursive_mutex> lock(m_dataMutex);
        if (m_activeZone == Zone::None || !m_model)
        {
            if (auto* parent = getParentComponent())
                parent->mouseDrag(e.getEventRelativeTo(parent));
            return;
        }

        if (m_model->locked) return;
        const double pps     = juce::jmax(1.0, m_zoom.getPixelsPerSecond());
        // Use SCREEN x for the drag delta. Left-edge trim calls setBounds() on
        // this component every frame (the clip's left edge / local origin moves),
        // so a component-local getPosition().x would be measured from a shifting
        // origin and oscillate â€” producing visible jitter. Screen coordinates are
        // immune to the component being repositioned mid-drag.
        if (bending())
        {
            using Fade = DAW::SoundEngine::ApexClipGainFadeCore;
            const bool in = m_activeZone == Zone::BendIn;
            const float initial = Fade::bend(int(in ? m_dragStartCurveIn : m_dragStartCurveOut));
            const float dy = float(m_bendStartY - e.getScreenY());
            const int shape = Fade::fromBend(initial + dy / juce::jmax(24.f,(getHeight()-clipHeaderHeight())*.25f));
            auto& target = in ? m_model->fadeInCurve : m_model->fadeOutCurve;
            if (target == float(shape)) return;
            target = float(shape);
            m_model->bumpWaveformVisualVersion();
            if (onEditLive) onEditLive();
            repaint();
            return;
        }
        const double dxPx    = (double)e.getScreenPosition().x - m_dragStartX;
        if (e.source.isTouch() && !m_gainDragActive && m_lastEditDeltaSeconds == 0.0
            && std::abs(dxPx) < 4.0) return;
        const double dxSecs  = dxPx / pps;
        m_lastEditDeltaSeconds = dxSecs;

        m_showTrimTooltip = false;
        m_trimTooltipText = {};

        if (m_gainDragActive)
        {
            // Drag up = louder; 0.01 gain per pixel across the 0..4 range.
            const float dy = m_gainDragStartY - (float)e.getScreenPosition().y;
            m_model->gain = juce::jlimit(0.0f, 4.0f, m_gainDragStartGain + dy * 0.01f);
            m_model->bumpWaveformVisualVersion();
            return;
        }

        switch (m_activeZone)
        {
            case Zone::FadeIn:
            {
                // Drag right = grow fade-in. Clamp to clip length.
                double newFadeIn = juce::jlimit(0.0,
                                                m_dragStartLength,
                                                m_dragStartFadeIn + dxSecs);
                m_model->fadeInLength = (float)newFadeIn;
                m_model->bumpWaveformVisualVersion();
                break;
            }
            case Zone::FadeOut:
            {
                // Drag left = grow fade-out (negative dx).
                double newFadeOut = juce::jlimit(0.0,
                                                 m_dragStartLength,
                                                 m_dragStartFadeOut - dxSecs);
                m_model->fadeOutLength = (float)newFadeOut;
                m_model->bumpWaveformVisualVersion();
                break;
            }
            case Zone::ResizeRight:
            {
                // DEFAULT = TRIM. Only the Stretch tool (or Shift override)
                // engages time-stretch on edge drag. Plain trim must never
                // extend the visible region past the actual source audio â€”
                // we hard-cap newLen at the remaining source material so a
                // user that drags outward past the source end just stops
                // (instead of silently stretching).
                double requestedLen = m_dragStartLength + dxSecs;

                if (m_dragStretchMode)
                {
                    // BUTTER-SMOOTH 1:1 STRETCH. The clip's visual width is
                    // length * stretchRatio. Keep `length` (the amount of source
                    // content) FIXED during a stretch and move ONLY stretchRatio
                    // so the right edge follows the cursor exactly like a trim.
                    // (Previously length AND stretchRatio both moved, making the
                    // visual width grow with newLenÂ² â€” quadratic, hyper-sensitive.)
                    const double startVisual = m_dragStartLength * juce::jmax(0.01, (double)m_dragStartStretch);
                    const double newVisual   = juce::jmax(0.05, startVisual + dxSecs);
                    if (m_dragStartLength > 0.001)
                        m_model->timePitch.stretchRatio = (float)juce::jlimit(0.25,
                            4.0, newVisual / m_dragStartLength);
                }
                else
                {
                    // Cap visible length at the remaining source material
                    // (sourceTotalSamples - sourceStartSample), converted to seconds.
                    const double srcRate = (m_model->sourceSampleRate > 0.0)
                        ? m_model->sourceSampleRate : 44100.0;
                    double maxLen = std::numeric_limits<double>::infinity();
                    if (m_model->sourceTotalSamples > 0)
                    {
                        const int64_t available = juce::jmax((int64_t)0,
                            m_model->sourceTotalSamples - m_dragStartSrcStart);
                        maxLen = (double)available / srcRate;
                    }
                    const double newLen = juce::jlimit(0.01, maxLen, requestedLen);
                    m_model->length = newLen;

                    const int64_t newEnd = m_dragStartSrcStart
                        + (int64_t)std::llround(newLen * srcRate);
                    m_model->sourceEndSample = juce::jmax(m_dragStartSrcStart + 1, newEnd);
                }
                break;
            }
            case Zone::ResizeLeft:
            {
                // DEFAULT = TRIM left (no slip â€” audio stays in place).
                // Stretch tool / Shift = stretch from the left edge.
                const double requestedLen = m_dragStartLength - dxSecs;

                if (m_dragStretchMode)
                {
                    // BUTTER-SMOOTH 1:1 left-edge stretch. Keep the RIGHT edge
                    // anchored and `length` fixed; move only stretchRatio and
                    // startTime so the left edge tracks the cursor 1:1. dxSecs
                    // is negative when dragging left (clip grows wider).
                    const double startStretch = juce::jmax(0.01, (double)m_dragStartStretch);
                    const double startVisual  = m_dragStartLength * startStretch;
                    const double rightAnchor  = m_dragStartTime + startVisual; // fixed
                    const double newVisual     = juce::jmax(0.05, startVisual - dxSecs);
                    if (m_dragStartLength > 0.001)
                        m_model->timePitch.stretchRatio = (float)juce::jlimit(0.25,
                            4.0, newVisual / m_dragStartLength);
                    const double appliedVisual = m_dragStartLength
                        * (double)m_model->timePitch.stretchRatio;
                    m_model->startTime = rightAnchor - appliedVisual;
                }
                else
                {
                    // Trim from the head: we can only consume what's available
                    // before the original sourceStartSample (== drag outward to
                    // reveal more head material) and we cannot trim past the
                    // existing sourceEndSample (== drag inward to shrink).
                    const double srcRate = (m_model->sourceSampleRate > 0.0)
                        ? m_model->sourceSampleRate : 44100.0;
                    const double maxGrow = (double)m_dragStartSrcStart / srcRate; // reveal headroom
                    const double maxShrink = m_dragStartLength - 0.01;            // keep min length
                    // delta > 0 means we are growing the clip to the left (revealing head).
                    // delta < 0 means we are shrinking the clip from the left.
                    const double appliedDelta = juce::jlimit(-maxGrow, maxShrink,
                                                              m_dragStartLength - requestedLen);
                    const double newLen   = m_dragStartLength - appliedDelta;

                    m_model->startTime    = m_dragStartTime + appliedDelta;
                    m_model->length       = newLen;
                    m_model->sourceOffset = juce::jmax(0.0, m_dragStartSrcOff + appliedDelta);

                    const int64_t deltaSamples = (int64_t)std::llround(appliedDelta * srcRate);
                    m_model->sourceStartSample = juce::jmax((int64_t)0,
                        m_dragStartSrcStart + deltaSamples);
                    // Anchor the tail at the original end. If the drag-start end was
                    // unset (0), fall back to the full source length so the right
                    // edge stays put while the head trims.
                    int64_t anchorEnd = m_dragStartSrcEnd;
                    if (anchorEnd <= m_model->sourceStartSample)
                        anchorEnd = (m_model->sourceTotalSamples > 0)
                            ? m_model->sourceTotalSamples
                            : m_model->sourceStartSample + (int64_t)std::llround(newLen * srcRate);
                    m_model->sourceEndSample = juce::jmax(m_model->sourceStartSample + 1, anchorEnd);
                }
                break;
            }
            default: break;
        }

        // Populate the trim-feedback tooltip for edge/fade gestures.
        auto fmtSeconds = [](double s) -> juce::String
        {
            const bool neg = s < 0;
            s = std::abs(s);
            const int mins = (int)(s / 60.0);
            const double rem = s - mins * 60.0;
            char buf[48];
            if (mins > 0) std::snprintf(buf, sizeof(buf), "%s%d:%06.3f", neg ? "-" : "", mins, rem);
            else          std::snprintf(buf, sizeof(buf), "%s%.3fs",     neg ? "-" : "", rem);
            return juce::String(buf);
        };

        switch (m_activeZone)
        {
            case Zone::ResizeRight:
            case Zone::ResizeLeft:
            {
                const double delta = m_model->length - m_dragStartLength;
                const int64_t deltaSamp = (int64_t)std::llround(delta * engineSampleRate_);
                m_trimTooltipText = juce::String("len ") + fmtSeconds(m_model->length)
                    + " (" + (delta >= 0 ? "+" : "") + fmtSeconds(delta)
                    + " / " + juce::String((juce::int64)deltaSamp) + " smp)";
                m_showTrimTooltip = true;
                break;
            }
            case Zone::FadeIn:
            {
                m_trimTooltipText = juce::String("fade in ") + fmtSeconds(m_model->fadeInLength);
                m_showTrimTooltip = true;
                break;
            }
            case Zone::FadeOut:
            {
                m_trimTooltipText = juce::String("fade out ") + fmtSeconds(m_model->fadeOutLength);
                m_showTrimTooltip = true;
                break;
            }
            default: break;
        }

        if (onEditLive) onEditLive();
        repaint();
    }

    void ClipRenderCore::mouseUp(const juce::MouseEvent& e)
    {
        if (m_cancelledPointerEdit) return;
        if (!e.source.isTouch()) updateCursorForZone(hitTestZone(e.getPosition()), e);
        if (m_delegatesTouchPan)
        {
            m_delegatesTouchPan = false;
            auto* view = findParentComponentOfClass<ArrangementViewCore>();
            const juce::Component::SafePointer<ClipRenderCore> alive(this);
            const bool tap = view && view->finishDelegatedTouchPan(e);
            if (!alive) return;
            if (!tap || s_viewOnlyMode.load(std::memory_order_relaxed))
            {
                m_toolTapPending = m_headerTouchPending = false;
                m_activeZone = Zone::None;
                repaint();
                return;
            }
            if (!m_toolTapPending && !m_headerTouchPending)
            {
                const auto select = onClick;
                if (select && getLocalBounds().contains(e.getPosition())) select(e.mods);
                return;
            }
        }
        if (m_toolTapPending)
        {
            m_toolTapPending = false;
            if (m_zoomGuideFraction.exchange(-1.f, std::memory_order_relaxed) >= 0.f) repaint();
            if (m_toolTapMode == (int)EditorTool::Split && m_touchBlade.active)
            {
                m_touchBlade.move(e.source.getIndex(), e.getScreenX(), e.getScreenY());
                if (m_touchBlade.active && !m_touchBlade.armed) aimTouchBlade(m_touchBlade.aimX);
                const bool cut = m_touchBlade.release(e.source.getIndex(), e.getScreenX(), e.getScreenY());
                m_bladePreviewY.store(m_bladeTop, std::memory_order_relaxed);
                repaint();
                auto* view = findParentComponentOfClass<ArrangementViewCore>();
                if (cut && view && m_model && m_bladeSource && !m_model->locked
                    && !s_viewOnlyMode.load(std::memory_order_relaxed)
                    && view->getTouchGestureEpoch() == m_toolTapEpoch
                    && view->getToolState().getActiveTool() == EditorTool::Split
                    && view->getToolState().useTouchBladeSwipe())
                {
                    const auto snapshot = *m_bladeSource;
                    const auto time = m_bladeTime;
                    const auto epoch = m_toolTapEpoch;
                    clearTouchBlade();
                    juce::MessageManager::callAsync([safe=juce::Component::SafePointer<ArrangementViewCore>(view),snapshot,time,epoch]
                    {
                        if (safe && safe->getTouchGestureEpoch() == epoch
                            && safe->getToolState().getActiveTool() == EditorTool::Split
                            && safe->getToolState().useTouchBladeSwipe())
                            safe->performSplit(snapshot,time);
                    });
                }
                return;
            }
            if (m_toolTapMode == (int)EditorTool::TimeScrub) return;
            if (auto* view = findParentComponentOfClass<ArrangementViewCore>())
                if (!m_toolTapCancelled && !s_viewOnlyMode.load(std::memory_order_relaxed)
                    && view->getTouchGestureEpoch() == m_toolTapEpoch
                    && (int)view->getToolState().getActiveTool() == m_toolTapMode
                    && TouchNavigationMath::withinTapSlop(m_toolTapScreen.x,m_toolTapScreen.y,
                        e.getScreenPosition().x,e.getScreenPosition().y))
                {
                    // A short tap on a narrow clip must not edit the adjacent
                    // clip just because the finger drifted across its edge.
                    const auto event = e.getEventRelativeTo(view);
                    const auto* target = view->findClipAt(event.getPosition());
                    if (target != nullptr && target->id == m_clipId)
                        view->mouseDown(event);
                }
            return;
        }
        if (m_headerTouchPending)
        {
            const auto zone = m_activeZone;
            m_headerTouchPending = false;
            m_activeZone = Zone::None;
            auto* view = findParentComponentOfClass<ArrangementViewCore>();
            if (view && !s_viewOnlyMode.load(std::memory_order_relaxed)
                && e.source.getIndex() == m_headerTouchSource
                && view->getTouchGestureEpoch() == m_headerTouchEpoch
                && (e.source.isTouch() || !e.mouseWasDraggedSinceMouseDown())
                && hitTestZone(e.getPosition(), e.source.isTouch()) == zone)
            {
                if (zone == Zone::FadeBtn) toggleFadeEditing();
                else if (zone == Zone::VolumeBtn && onVolumeButtonClicked) onVolumeButtonClicked();
                else if (zone == Zone::MuteBtn && onMuteButtonClicked) onMuteButtonClicked();
                else if (zone == Zone::SoloBtn && onSoloButtonClicked) onSoloButtonClicked();
            }
            return;
        }
        const auto* touchView = findParentComponentOfClass<ArrangementViewCore>();
        const bool requestTouchMenu = m_touchMenuPending
            && touchView != nullptr && touchView->getTouchGestureEpoch() == m_touchMenuGestureEpoch
            && !e.mods.isPopupMenu()
            && TouchNavigationMath::selectedClipTapReady(
                true, e.getLengthOfMousePress(),
                m_touchMenuDownScreen.x, m_touchMenuDownScreen.y,
                e.getScreenPosition().x, e.getScreenPosition().y)
            && ! s_viewOnlyMode.load(std::memory_order_relaxed);
        m_touchMenuPending = false;
        if (requestTouchMenu && m_activeZone != Zone::None)
        {
            const auto open = onTouchContextMenu;
            const auto screen = e.getScreenPosition();
            const auto local = getParentComponent() ? e.getEventRelativeTo(getParentComponent()).getPosition() : e.getPosition();
            m_activeZone = Zone::None;
            repaint();
            // The slop guard prevented all edit deltas. Discard the snapshot
            // without writing unchanged fade/trim data back to the engine.
            if (onDiscardUntouchedEdit) onDiscardUntouchedEdit();
            if (open) open(screen, local);
            return;
        }
        // Invalidate the completed hold ring immediately (no ghost dot).
        repaint();

        if (m_gainDragActive)
        {
            m_gainDragActive = false;
            m_activeZone = Zone::None;
            m_showTrimTooltip = false;
            m_trimTooltipText = {};
            repaint();
            if (onEditCommit) onEditCommit();
            return;
        }

        if (m_activeZone == Zone::VolumeBtn || m_activeZone == Zone::MuteBtn
            || m_activeZone == Zone::SoloBtn || m_activeZone == Zone::FadeBtn)
        {
            // Button gesture already consumed on mouseDown â€” do not forward
            // to the parent (which would deselect / reselect the wrong clip).
            m_activeZone = Zone::None;
            return;
        }
        if (m_activeZone != Zone::None)
        {
            m_activeZone = Zone::None;
            m_showTrimTooltip = false;
            m_trimTooltipText = {};
            repaint();
            if (onEditCommit) onEditCommit();
            return;
        }

        if (auto* parent = getParentComponent())
        {
            const auto localPos = e.getEventRelativeTo(parent).getPosition();
            const auto screenPos = e.getScreenPosition();
            if (requestTouchMenu)
                if (auto* view = findParentComponentOfClass<ArrangementViewCore>())
                    view->preserveMenuSelection();
            // Parent mouseUp may commit/cancel edits and rebuild renderers.
            // Only call back after verifying this component is still alive.
            juce::Component::SafePointer<ClipRenderCore> safeThis(this);
            parent->mouseUp(e.getEventRelativeTo(parent));
            if (safeThis != nullptr && requestTouchMenu && onTouchContextMenu)
                onTouchContextMenu(screenPos, localPos);
        }
    }

    void ClipRenderCore::mouseDoubleClick(const juce::MouseEvent& e)
    {
        // Selected-body presses open the menu on release. Header controls
        // and edit grips keep their own gestures on rapid repeated presses.
        juce::ignoreUnused(e);
    }

    // -----------------------------------------------------------------------
    // Layer rendering methods
    // -----------------------------------------------------------------------

    void ClipRenderCore::drawBackground(juce::Graphics& g)
    {
        auto b = getLocalBounds().toFloat();

        // Logic Pro style: solid header strip, darker body — both derived
        // from the canonical TRACK colour (deep desaturated family tint) so
        // the clip visually belongs to its track. An explicit per-clip colour
        // override (ClipColourPickerCore → explicitClipColourOverride)
        // replaces the tint SOURCE hue; the waveform authority remains
        // trackColour. The old clip-colour body (engine default violet) is
        // gone by design — no unrelated purple without an explicit override.
        const juce::Colour* overrideColour = m_model->explicitClipColourOverride ? &m_model->colour : nullptr;
        const juce::Colour headerCol = ClipBodyColourCore::resolveClipHeaderColour(m_model->trackColour, overrideColour);
        const juce::Colour bodyCol   = ClipBodyColourCore::resolveClipBodyColour(
            m_model->trackColour, m_selected, m_model->muted, m_hovered, overrideColour);

        const auto dirty = g.getClipBounds().getIntersection(getLocalBounds());
       #if defined(APEX_LITE) && APEX_LITE
        constexpr bool flatClip = true;
       #else
        const bool flatClip = ::DAW::graphics::reduced();
       #endif
        if (flatClip)
        {
            // Cheap rectangular chrome. Leave the waveform, edits and hit areas intact.
            g.setColour(bodyCol);
            if (::DAW::graphics::isLite())
            {
                // The solid header covers these pixels. Avoid writing them twice.
                g.fillRect(dirty.getIntersection(getLocalBounds().withTrimmedTop(clipHeaderHeight())));
            }
            else
            {
                g.fillRect(dirty);
            }
            g.setColour(headerCol);
            g.fillRect(dirty.getIntersection(getLocalBounds().withHeight(clipHeaderHeight())));
            g.setColour(fromU32(Col::border));
            g.drawRect(getLocalBounds());
            return;
        }
        const bool insideStraightEdges = dirty.getX() >= 5 && dirty.getRight() <= getWidth() - 5;

        // Large zoomed clips usually cross the whole viewport. Inside the
        // straight edges, the body and header occupy ordinary rectangles.
        g.setColour(bodyCol);
        if (insideStraightEdges)
            g.fillRect(dirty);
        else
            g.fillRoundedRectangle(b, 4.f);

        // Header strip (solid colour, same as clip colour)
        juce::Rectangle<float> header(b.getX(), b.getY(), b.getWidth(), (float)clipHeaderHeight());
        if (dirty.getY() < clipHeaderHeight())
        {
            const auto visibleHeader = header.getIntersection(dirty.toFloat());
            g.setColour(headerCol);
            g.fillRect(visibleHeader);
            if (insideStraightEdges)
                g.fillRect(visibleHeader);
            else
                g.fillRoundedRectangle(header, 4.f);
            g.fillRect(visibleHeader.withTop(juce::jmax(4.f, visibleHeader.getY())));
        }

        // Border
        g.setColour(fromU32(Col::border));
        if (insideStraightEdges)
        {
            const auto left = static_cast<float>(dirty.getX());
            const auto right = static_cast<float>(dirty.getRight());
            if (dirty.getY() == 0)
                g.drawHorizontalLine(0, left, right);
            if (dirty.getBottom() == getHeight())
                g.drawHorizontalLine(getHeight() - 1, left, right);
        }
        else
        {
            g.drawRoundedRectangle(b.reduced(0.5f), 4.f, 1.f);
        }
    }

    void ClipRenderCore::drawWaveform(juce::Graphics& g)
    {
        if (!shouldRenderWaveform())
            return;

        const auto full = getLocalBounds();
        const auto dirty = g.getClipBounds().getIntersection(full.withTrimmedTop(clipHeaderHeight()));
        if (dirty.isEmpty())
            return;

        // Immutable ownership survives a background cache refresh; render
        // only the current visible waveform columns without holding peaksLock_.
        const auto peaksSnapshot = m_waveformCache->getPeaksSnapshot();
        if (!peaksSnapshot)
            return;
        const auto& peaks = *peaksSnapshot;
        const auto& minimums = peaks.minimums();
        const auto& maximums = peaks.maximums();
        if (!peaks.valid || minimums.empty() || maximums.empty())
            return;

        // Waveform area starts BELOW the name bar so they never overlap.
        const float areaTop   = (float)(full.getY() + clipHeaderHeight());
        const float areaBot   = (float)full.getBottom();
        const float areaH     = areaBot - areaTop;
        if (areaH < 4.f) return;

        const float centreY   = areaTop + areaH * 0.5f;
        const float halfHeight = areaH * 0.42f;
        const double clipW = full.getWidth();

        // The component width already includes the timeline stretch. Map the
        // complete retained source interval across that width exactly once.
        // Applying 1/stretch here again shifts or truncates its transients.
        const int totalPeaks = static_cast<int>(std::min(minimums.size(), maximums.size()));
        const double samplesPerPeak = peaks.sourceSamplesPerPeak();
        if (totalPeaks <= 0 || !std::isfinite(samplesPerPeak) || samplesPerPeak <= 0.0)
            return;
        const double totalSamples = peaks.totalSamples > 0
            ? static_cast<double>(peaks.totalSamples) : totalPeaks * samplesPerPeak;
        const double sourceRate = peaks.sourceSampleRate > 0.0 ? peaks.sourceSampleRate : 44100.0;
        const double offset = m_model->sourceOffset * sourceRate;
        if (!std::isfinite(offset) || !std::isfinite(m_model->length))
            return;
        double firstSample = std::max({0.0, offset, static_cast<double>(m_model->sourceStartSample)});
        double lastSample = m_model->sourceEndSample > 0
            ? std::min(totalSamples, static_cast<double>(m_model->sourceEndSample)) : totalSamples;
        const double used = std::min(lastSample - firstSample, std::max(0.0, m_model->length) * sourceRate);
        if (used <= 0.0)
            return;
        if (m_model->reversed) firstSample = lastSample - used;
        else lastSample = firstSample + used;
        const double firstPeak = std::clamp(firstSample / samplesPerPeak, 0.0, static_cast<double>(totalPeaks));
        const double endPeak = std::clamp(lastSample / samplesPerPeak, firstPeak, static_cast<double>(totalPeaks));
        const int visibleStartPeak = std::clamp(static_cast<int>(std::floor(firstPeak)), 0, totalPeaks - 1);
        const int lastPeak = std::clamp(static_cast<int>(std::ceil(endPeak)) - 1, visibleStartPeak, totalPeaks - 1);
        const int visiblePeakCount = lastPeak - visibleStartPeak + 1;

        // â”€â”€ Visual gain/fade multipliers (REALTIME, NO CACHE REGEN) â”€â”€â”€â”€â”€â”€
        // This is the KEY FIX:
        //   displayPeak = cachedPeak * clipGainLinear * fadeMultiplier
        //
        // The cached peaks are from the source audio at 1:1 gain.
        // We apply the clip gain + fade envelope visually at draw time.
        // This makes gain/fade knobs update instantly without async peak regen.

        const float clipGainLinear = m_model->gain; // already in linear 0..4

        // Both Main and alternate lanes use the engine fade shapes over the
        // processed project duration. Sample the centre of each pixel column,
        // not the unstretched source position; reverse changes the source
        // window but never reverses the project-time gain envelope.
        const double visualSampleRate = engineSampleRate_;
        const double visualLengthSamples = m_model->visualLength() * visualSampleRate;
        if (!std::isfinite(visualLengthSamples) || visualLengthSamples <= 0.0)
            return;
        const int64_t clipLengthSamples = (int64_t)std::llround(visualLengthSamples);
        const int64_t fadeInSamp = m_model->fadeInSamples(visualSampleRate);
        const int64_t fadeOutSamp = m_model->fadeOutSamples(visualSampleRate);
        const bool hasFade = fadeInSamp > 0 || fadeOutSamp > 0;
        const bool reversed = m_model->reversed;
        const auto getFadeGainAtPixel = [&](double centre) -> float
        {
            return DAW::PlaylistWaveformGeometryCore::fadeGain(
                centre / clipW * clipLengthSamples,
                clipLengthSamples, fadeInSamp, fadeOutSamp,
                static_cast<int>(m_model->fadeInCurve),
                static_cast<int>(m_model->fadeOutCurve));
        };

        // Waveform follows the TRACK colour (canonical authority â€” mirrored
        // into m_model->trackColour), with the canonical small contrast
        // adjustment. Clip colour and the audio analysis cache are NOT
        // involved: changing a track colour only changes this paint colour.
        g.setColour(ClipWaveformColourCore::resolveWaveformColour(
            m_model->trackColour, m_model->muted, m_selected));

        // â”€â”€ Pro waveform rendering â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€
        TimelinePaintMetrics::ScopedTimer waveformTimer(TimelinePaintMetrics::waveformDurationNs);
        using Detail = DAW::PlaylistWaveformGeometryCore::Detail;
        const auto* pcm = peaks.detailBuffer();
        const auto density = used / clipW;
        const auto detail = pcm ? Detail::borrow(pcm->getArrayOfReadPointers(),
            pcm->getNumChannels(), pcm->getNumSamples(), firstSample, lastSample,
            density, samplesPerPeak) : Detail{};
        // At high zoom a Retina/HiDPI pixel can represent a single sample.
        // Anchor the subdivision grid to the clip, including partial repaints.
        const double scale = detail && density <= 16.0
            ? juce::jlimit(1.0, 4.0, double(g.getInternalContext().getPhysicalPixelScaleFactor()))
            : 1.0;
        const double columns = clipW * scale;
        const double columnWidth = 1.0 / scale;
        const double samplesPerColumn = used / columns;
        const double peaksPerPixel = (endPeak - firstPeak) / columns;
        const int left = dirty.getX() - full.getX();
        const int64_t startPx = int64_t(std::floor(left * scale));
        const int64_t endPx = int64_t(std::ceil((dirty.getRight() - full.getX()) * scale));

        // Use local integer columns. Fractional DPI must not turn adjacent
        // rectangles into overlapping floats, which defeats Android Canvas
        // batching and can push peaks sideways far from the clip origin.
        juce::Graphics::ScopedSaveState columnState(g);
        g.setOrigin(full.getX() + left, 0);
        if (scale != 1.0)
            g.addTransform(juce::AffineTransform::scale(float(columnWidth), 1.0f)
                .translated(float(double(startPx) * columnWidth - left), 0.0f));

        // JUCE explicitly recommends fillRectList() for many same-colour
        // rectangles. The old path called Graphics::fillRect once PER
        // waveform column, triggering repeated graphics-context dispatch,
        // clipping and state machinery during every horizontal pan.
        // Keep the exact floating-point geometry and envelope; never hide
        // the waveform while moving. Small overview damage strips avoid
        // allocating a list when direct rectangles are cheaper.
        const bool batchColumns = detail || endPx - startPx >= 12;
        TimelinePaintMetrics::inc(TimelinePaintMetrics::waveformDrawCalls);
        const auto submitColumns = [&](const juce::RectangleList<float>& waveformColumns)
        {
            bool rendered = false;
           #if JUCE_ANDROID && defined(JUCE_APEX_OPAQUE_IMAGE_BLIT)
            // The benchmark toggles the Android arranger paint changes together.
            if (juce::isApexAndroidArrangerDamageClippingEnabled())
                if (auto* software = dynamic_cast<juce::LowLevelGraphicsSoftwareRenderer*>(&g.getInternalContext()))
                    rendered = software->fillApexWaveformColumns(waveformColumns);
           #endif
            if (!rendered)
                g.fillRectList(waveformColumns);
            TimelinePaintMetrics::inc(TimelinePaintMetrics::waveformBatchedPaints);
        };

        juce::RectangleList<float> localColumns;
       #if JUCE_ANDROID
        // Direct Canvas may ask for the full viewport on every playhead step.
        // Replay the exact submitted geometry until its visible range changes.
        using Cache = WaveformColumnCache<juce::RectangleList<float>>;
        Cache::Result cached;
        if (batchColumns && ::DAW::graphics::reduced()
            && juce::MessageManager::getInstance()->isThisTheMessageThread())
        {
            static Cache cache;
            cached = cache.acquire(peaksSnapshot, {
                startPx, endPx, clipW, scale, firstSample, lastSample,
                areaTop, areaBot, clipGainLinear, clipLengthSamples, fadeInSamp, fadeOutSamp,
                static_cast<int>(m_model->fadeInCurve), static_cast<int>(m_model->fadeOutCurve),
                reversed, static_cast<bool>(detail)
            });
            if (cached.hit)
            {
                submitColumns(*cached.columns);
                TimelinePaintMetrics::inc(TimelinePaintMetrics::waveformCachedDraws);
                return;
            }
        }
        auto& waveformColumns = cached.columns ? *cached.columns : localColumns;
       #else
        auto& waveformColumns = localColumns;
       #endif
        if (batchColumns)
            waveformColumns.ensureStorageAllocated(int(endPx - startPx));
        float prevTop = 0.f, prevBot = 0.f;
        bool  havePrev = false;

       #if JUCE_ANDROID
        LiteWaveformPeakCache::Window raw;
        // Acquire only when the full interval will be read. A pan can
        // bypass its entire overlap and must not publish a partial array.
        if (DAW::graphics::isLite() && cached.columns && !cached.previous && (detail || peaksPerPixel >= 4.0))
        {
            static LiteWaveformPeakCache peakCache;
            raw = peakCache.acquire(peaksSnapshot, { startPx, endPx, columns,
                firstSample, lastSample, samplesPerColumn, reversed, static_cast<bool>(detail) });
        }
        if (!raw.hit)
       #endif
            TimelinePaintMetrics::inc(TimelinePaintMetrics::waveformPeaksWalked,
                                      static_cast<uint64_t>(visiblePeakCount));

        // Include the preceding column when drawing a partial stripe so
        // the connected waveform has the same edge as a full paint.
        for (int64_t px = std::max<int64_t>(0, startPx - 1); px < endPx; ++px)
        {
            bool bridgeOnly = px < startPx;
           #if JUCE_ANDROID
            if (cached.previous && px == cached.reuseStart)
            {
                // The old Y extents already include their preceding column.
                // Rebase X only. Do not rescan audio for the shared interior.
                auto* previous = cached.previous->begin() + (px - cached.previousStart);
                for (; px < cached.reuseEnd; ++px, ++previous)
                    waveformColumns.addWithoutMerging(previous->withX(float(px - startPx)));
                if (px == endPx)
                    break;

                // Re-read the last reused column for the raw (unconnected)
                // extrema needed by the first newly exposed column on the right.
                --px;
                bridgeOnly = true;
            }
           #endif
            // Map output pixel â†’ source peak range
            const double visualPx = reversed ? columns - 1.0 - double(px) : double(px);
            const double fStart = firstPeak + static_cast<double>(visualPx) * peaksPerPixel;

            float rawMin, rawMax;

           #if JUCE_ANDROID
            const auto rawIndex = static_cast<size_t>(px - startPx + 1);
            if (raw.hit)
            {
                rawMin = raw.peaks[rawIndex].low;
                rawMax = raw.peaks[rawIndex].high;
            }
            else
           #endif
            if (detail)
            {
                detail.read(firstSample + std::max(0.0, visualPx) * samplesPerColumn,
                            firstSample + std::min(columns, visualPx + 1.0) * samplesPerColumn,
                            rawMin, rawMax);
            }
            else if (peaksPerPixel >= 1.0)
            {
                // Aggregate every peak column under this pixel
                int i0 = static_cast<int>(std::floor(fStart));
                int i1 = static_cast<int>(std::ceil(fStart + peaksPerPixel)) - 1;
                i0 = juce::jlimit(visibleStartPeak, lastPeak, i0);
                i1 = juce::jlimit(i0, lastPeak, i1);

                rawMin = minimums[(size_t)i0];
                rawMax = maximums[(size_t)i0];
                for (int i = i0 + 1; i <= i1; ++i)
                {
                    rawMin = juce::jmin(rawMin, minimums[(size_t)i]);
                    rawMax = juce::jmax(rawMax, maximums[(size_t)i]);
                }
            }
            else
            {
                // Sub-peak zoom: smooth interpolation between neighbours
                const double centre = fStart + peaksPerPixel * 0.5 - 0.5;
                const double fl     = std::floor(centre);
                const float  t      = (float)(centre - fl);

                const int ia = juce::jlimit(visibleStartPeak, lastPeak,
                                            static_cast<int>(fl));
                const int ib = juce::jlimit(visibleStartPeak, lastPeak, ia + 1);

                rawMin = minimums[(size_t)ia]
                       + (minimums[(size_t)ib] - minimums[(size_t)ia]) * t;
                rawMax = maximums[(size_t)ia]
                       + (maximums[(size_t)ib] - maximums[(size_t)ia]) * t;
            }

            // â”€â”€ APPLY VISUAL TRANSFORMS â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€
           #if JUCE_ANDROID
            if (raw.peaks && !raw.hit)
                raw.peaks[rawIndex] = { rawMin, rawMax };
           #endif
            const float fadeGain = hasFade ? getFadeGainAtPixel((double(px) + 0.5) * columnWidth) : 1.0f;
            const float totalGain = clipGainLinear * fadeGain;

            const float displayMin = rawMin * totalGain;
            const float displayMax = rawMax * totalGain;

            float top = centreY - displayMax * halfHeight;
            float bot = centreY - displayMin * halfHeight;

            // Connect with the previous column so the shape stays continuous
            if (havePrev)
            {
                top = juce::jmin(top, prevBot);
                bot = juce::jmax(bot, prevTop);
            }
            prevTop  = centreY - displayMax * halfHeight;
            prevBot  = centreY - displayMin * halfHeight;
            havePrev = true;

            if (bridgeOnly)
                continue;

            // Guarantee at least a hairline so silence still draws a centreline
            if (bot - top < 1.0f)
            {
                const float mid = (top + bot) * 0.5f;
                top = mid - 0.5f;
                bot = mid + 0.5f;
            }

            const float x = float(px - startPx);
            if (batchColumns)
                waveformColumns.addWithoutMerging({ x, top, 1.0f, bot - top });
            else
                g.fillRect(x, top, 1.0f, bot - top);

            // Red clipping markers are NOT a source-waveform decoration.
            // ArrangementViewCore now paints only playback-observed output
            // over-0 dBFS markers, so a limiter/gain change clears them on
            // the next listen pass rather than producing false positives.
        }
        if (batchColumns && !waveformColumns.isEmpty())
            submitColumns(waveformColumns);
    }

    void ClipRenderCore::drawFades(juce::Graphics& g)
    {
        if (!ArrangementClipLodPolicy::drawFades(getWidth(), getHeight()))
            return;

        // Keep fade visuals strictly below the header strip so the dim wedge
        // and ramp line never paint over the V/M buttons or clip name.
        auto b = getLocalBounds().toFloat().withTop((float)clipHeaderHeight());
        if (b.getHeight() <= 1.f) return;

        juce::Colour fadeCol = m_model->colour.brighter(0.2f);

        ClipFadeRenderCore::drawFadeIn(g, b, *m_model, m_zoom.getPixelsPerSecond(), fadeCol);
        ClipFadeRenderCore::drawFadeOut(g, b, *m_model, m_zoom.getPixelsPerSecond(), fadeCol);
    }

    void ClipRenderCore::drawMuteOverlay(juce::Graphics& g)
    {
        auto b = getLocalBounds().toFloat();
        g.setColour(fromU32(Col::muteOverlay));
        g.fillRoundedRectangle(b, 3.f);
    }

    void ClipRenderCore::drawLockIcon(juce::Graphics& g)
    {
        if (!ArrangementClipLodPolicy::drawSecondaryDetails(getWidth(), getHeight()))
            return;

        g.setColour(fromU32(Col::textDim));
        g.setFont(juce::Font("Segoe UI", 10.f, juce::Font::plain));
        g.drawText(juce::CharPointer_UTF8("\xf0\x9f\x94\x92"), 4, 4, 16, 16, juce::Justification::centred);
    }

    void ClipRenderCore::drawClipName(juce::Graphics& g)
    {
        if (!ArrangementClipLodPolicy::drawClipName(getWidth(), getHeight()))
            return;

        // â”€â”€ Name bar: sits at the very top of the clip, clipHeaderHeight() pixels tall.
        // A semi-opaque background strip guarantees text never overlaps waveform.
        // The waveform drawWaveform() starts its bounds at clipHeaderHeight(), so they can
        // never intersect.
        const auto b   = getLocalBounds();
        const int  bx  = b.getX();
        const int  bw  = b.getWidth();
        const int  textX = bx + headerLayout().nameX;
        const int textW = bw - (textX - bx) - 5;

        if (textW <= 0)
            return;

        // Header is already drawn in drawBackground() with the clip colour.
        // Cull BEFORE constructing the string or measuring font glyphs.
        // Use the measured width of the currently cached name, NOT an
        // arbitrary 300px cap: very long artist/clip labels must remain
        // visible when the viewport intersects their actual painted text.
        // updateClipData invalidates the measurement on every rename.
        const int labelExtent = measuredClipNameWidth > 0
            ? juce::jmin(textW, measuredClipNameWidth + 4) : textW;
        if (!g.clipRegionIntersects({ textX, 1, labelExtent, clipHeaderHeight() - 2 }))
            return;
        TimelinePaintMetrics::ScopedTimer nameTimer(TimelinePaintMetrics::clipNameDurationNs);
        const juce::String name(m_model->clipName.empty() ? "(unnamed)" : m_model->clipName);
        int labelWidth = textW;
       #if JUCE_ANDROID
        static const juce::Font font(juce::FontOptions(juce::Font::getDefaultSansSerifFontName(),
            9.5f, juce::Font::bold).withMetricsKind(juce::TypefaceMetricsKind::legacy));
       #else
        static const juce::Font font("Segoe UI", 9.5f, juce::Font::bold);
       #endif
        // Keep JUCE's cached glyph layout keyed to the name's width
        // whenever the entire name fits at the current zoom.
        if (measuredClipName != name)
        {
            measuredClipName = name;
            measuredClipNameWidth = juce::GlyphArrangement::getStringWidthInt(font, name);
        }
        if (measuredClipNameWidth > 0)
            labelWidth = juce::jmin(textW, measuredClipNameWidth + 4);
        if (!g.clipRegionIntersects({ textX, 1, labelWidth, clipHeaderHeight() - 2 }))
            return;
        g.setColour(juce::Colours::white.withAlpha(0.92f));
        g.setFont(font);
        g.drawText(name, textX, 1, labelWidth, clipHeaderHeight() - 2,
                   juce::Justification::centredLeft, true);
    }

    void ClipRenderCore::drawTimePitchStatus(juce::Graphics& g)
    {
        if (!ArrangementClipLodPolicy::drawSecondaryDetails(getWidth(), getHeight()))
            return;

        const auto b = getLocalBounds().toFloat();
        const int  bx = getLocalBounds().getX();

        // â”€â”€ Bottom-left badge row â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€
        int badgeX = bx + 3;
        const int badgeY = (int)(b.getBottom() - 13.f);
        const int badgeH = 11;

        if (::DAW::graphics::isLite())
        {
            if (!m_frozen && !m_hqRendered && !m_cpuDraft
                && !(static_cast<int>(m_model->timePitch.mode) == 6 && (m_renderingStretch || m_usingFallback)))
                return;
        }
        g.setFont(juce::Font("Segoe UI", 7.5f, juce::Font::bold));

        auto drawBottomBadge = [&](const char* label, juce::Colour col)
        {
            const juce::String s(label);
            const int tw = g.getCurrentFont().getStringWidth(s) + 6;
            g.setColour(col.withAlpha(0.88f));
            g.fillRoundedRectangle((float)badgeX, (float)badgeY,
                                   (float)tw, (float)badgeH, 2.f);
            g.setColour(juce::Colours::white);
            g.drawText(s, badgeX, badgeY, tw, badgeH,
                       juce::Justification::centred);
            badgeX += tw + 3;
        };

        // Frozen badge (highest priority, leftmost)
        if (m_frozen)
            drawBottomBadge("\xf0\x9f\xa7\x8a FROZEN", juce::Colour(0xFF2255AA));

        // HQ Rendered
        if (m_hqRendered && !m_frozen)
            drawBottomBadge("HQ\xe2\x9c\x93", juce::Colour(0xFF228844));

        // CPU Draft forced
        if (m_cpuDraft)
            drawBottomBadge("DRAFT", juce::Colour(0xFF886622));

        // â”€â”€ Rendering... banner (OfflineHQ in progress) â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€â”€
        const int mode = static_cast<int>(m_model->timePitch.mode);
        if (m_renderingStretch && mode == 6)
        {
            const float bannerH = 13.f;
            const juce::Rectangle<float> banner {
                b.getX(), b.getBottom() - bannerH - (m_frozen ? 14.f : 0.f),
                b.getWidth(), bannerH };

            g.setColour(juce::Colour(0xCC1A3A5A));
            g.fillRect(banner);
            g.setColour(juce::Colour(0xFF7AC0FF));
            g.setFont(juce::Font("Segoe UI", 8.f, juce::Font::plain));
            g.drawText("Rendering HQ stretch\xe2\x80\xa6", banner.toNearestInt(),
                       juce::Justification::centred);
        }
        else if (m_usingFallback && mode == 6)
        {
            // Realtime fallback dot (orange, bottom-left, after any badges)
            g.setColour(juce::Colour(0xFFFF1678).withAlpha(0.85f));
            g.fillEllipse((float)(badgeX), b.getBottom() - 7.f, 5.f, 5.f);
        }
    }

    void ClipRenderCore::drawSelectionHighlight(juce::Graphics& g)
    {
        auto b = getLocalBounds().toFloat();
        g.setColour(fromU32(Col::accent));
        if (::DAW::graphics::reduced())
            g.drawRect(getLocalBounds(), 2);
        else
            g.drawRoundedRectangle(b.reduced(.8f), 3.f, 1.6f);
    }

    void ClipRenderCore::drawHoverGlow(juce::Graphics& g)
    {
        if (DAW::graphics::quality() != DAW::graphics::Quality::High
            || !ArrangementClipLodPolicy::drawSecondaryDetails(getWidth(), getHeight()))
            return;

        auto b = getLocalBounds().toFloat();
        g.setColour(fromU32(Col::accent).withAlpha(0.15f));
        g.drawRoundedRectangle(b.reduced(0.5f), 3.f, 1.5f);
    }

    void ClipRenderCore::drawClipHandles(juce::Graphics& g)
    {
        if (getWidth() < 24 || getHeight() < 24) return; // too tiny â€” skip handle visuals

        auto highlight = [&](Zone z) -> float
        {
            if (m_activeZone == z)  return 0.95f;
            if (m_hoveredZone == z) return 0.70f;
            return 0.35f;
        };

        const juce::Colour handleCol = juce::Colours::white;

        if (fadeEditing())
        for (auto zone : { Zone::FadeIn, Zone::FadeOut })
        {
            const bool incoming = zone == Zone::FadeIn;
            const auto bend = bendHandle(incoming);
            if (!bend.isEmpty())
            {
                const auto length=incoming ? m_model->fadeInLength : m_model->fadeOutLength;
                const auto half=float(length*m_zoom.getPixelsPerSecond()*.5);
                const float mid=incoming ? half : getWidth()-half;
                const auto shape=int(incoming ? m_model->fadeInCurve : m_model->fadeOutCurve);
                const float midY=getHeight()-(getHeight()-clipHeaderHeight())*
                    DAW::SoundEngine::ApexClipGainFadeCore::curve(.5f,shape);
                if (std::abs(mid-bend.getCentreX())>.5f || std::abs(midY-bend.getCentreY())>.5f)
                {
                    g.setColour(juce::Colour(0xff58e1f1));
                    g.drawLine(mid,midY,
                               bend.getCentreX(),bend.getCentreY(),1.f);
                }
                g.setColour(juce::Colour(0xff081823));
                g.fillEllipse(bend.expanded(1.5f));
                g.setColour(juce::Colour(0xff58e1f1));
                g.fillEllipse(bend);
            }
            const auto handle = incoming ? fadeInHandleRect() : fadeOutHandleRect();
            if (!g.clipRegionIntersects(handle)) continue;
            const auto r=handle.toFloat();
            const float size=juce::jmin(11.f,r.getHeight()-1.f,r.getWidth()-1.f);
            if (size<4.f) continue;
            const float x=r.getCentreX()-size*.5f, y=r.getY()+1.f;
            juce::Rectangle<float> tile(x,y,size,size);
            g.setColour(juce::Colour(0xff26303b));
            g.fillRoundedRectangle(tile,2.f);
            g.setColour(handleCol.withAlpha(.78f+.21f*highlight(zone)));
            const float dot = size * .25f;
            for (const float t : { .32f, .68f })
            {
                const float cy = y + size * (incoming ? 1.f - t : t);
                g.fillEllipse(x + t * size - dot * .5f, cy - dot * .5f, dot, dot);
            }
        }

        if (m_selected && !m_model->locked)
        {
            for (auto zone : { Zone::ResizeLeft, Zone::ResizeRight })
            {
                const auto marker=trimMarkerRect(zone==Zone::ResizeLeft);
                if (marker.isEmpty() || !g.clipRegionIntersects(marker.getSmallestIntegerContainer())) continue;
                g.setColour(juce::Colour(0xff101b26));
                g.fillRoundedRectangle(marker,2.6f);
                g.setColour(juce::Colour(0xffffda4d).withAlpha(.94f+.06f*highlight(zone)));
                g.fillRoundedRectangle(marker.reduced(.7f),2.f);
            }
            const auto dots=moveDotsRect();
            if (!dots.isEmpty() && isMoveHandle(dots.getCentre()) && g.clipRegionIntersects(dots))
            {
                const auto centre=dots.getCentre().toFloat();
                for (float dx : { -4.f,0.f,4.f }) {
                    g.setColour(juce::Colour(0xff151b25));
                    g.fillEllipse(centre.x+dx-1.7f,centre.y-1.7f,3.4f,3.4f);
                    g.setColour(juce::Colour(0xffd8d6e3));
                    g.fillEllipse(centre.x+dx-1.f,centre.y-1.f,2.f,2.f);
                }
            }
        }

    }

    void ClipRenderCore::drawTrimTooltip(juce::Graphics& g)
    {
        if (m_trimTooltipText.isEmpty()) return;

        g.setFont(juce::Font("Consolas", 11.f, juce::Font::plain));
        const int textW = g.getCurrentFont().getStringWidth(m_trimTooltipText) + 12;
        const int textH = 18;
        int x = juce::jlimit(2, juce::jmax(2, getWidth() - textW - 2),
                              (getWidth() - textW) / 2);
        int y = juce::jmax(clipHeaderHeight() + 2, getHeight() - textH - 4);
        juce::Rectangle<int> r(x, y, textW, textH);
        g.setColour(juce::Colours::black.withAlpha(0.85f));
        g.fillRoundedRectangle(r.toFloat(), 3.f);
        g.setColour(juce::Colours::white);
        g.drawText(m_trimTooltipText, r, juce::Justification::centred, false);
    }

    void ClipRenderCore::drawVolumeButton(juce::Graphics& g)
    {
        if (visibleHeaderButtons() < 3)
            return; // no overlapping M/S/name on tiny clips

        auto r = volumeButtonRect().toFloat().reduced(1.f,2.f);
        const bool hot = (m_hoveredZone == Zone::VolumeBtn);

        g.setColour(juce::Colours::black.withAlpha(hot ? 0.55f : 0.35f));
        g.fillRoundedRectangle(r, 2.f);

        g.setColour(juce::Colours::white.withAlpha(hot ? 0.95f : 0.78f));
        g.setFont(juce::Font(juce::FontOptions(juce::jmin(14.f, (float)(clipHeaderHeight() - 5)), juce::Font::bold)));
        g.drawText("V", r.toNearestInt(), juce::Justification::centred, false);
    }

    void ClipRenderCore::drawMuteButton(juce::Graphics& g)
    {
        if (visibleHeaderButtons() < 1)
            return; // need room for the second pill and a usable lane height

        auto r = muteButtonRect().toFloat().reduced(1.f,2.f);
        const bool hot   = (m_hoveredZone == Zone::MuteBtn);
        const bool muted = m_model && m_model->muted;

        // Background pill: red when muted, dark otherwise.
        if (muted)
            g.setColour(juce::Colour(0xFFE04848).withAlpha(hot ? 1.0f : 0.85f));
        else
            g.setColour(juce::Colours::black.withAlpha(hot ? 0.55f : 0.35f));
        g.fillRoundedRectangle(r, 2.f);

        g.setColour(juce::Colours::white.withAlpha(muted ? 1.0f : (hot ? 0.95f : 0.78f)));
        g.setFont(juce::Font(juce::FontOptions(juce::jmin(14.f, (float)(clipHeaderHeight() - 5)), juce::Font::bold)));
        g.drawText("M", r.toNearestInt(), juce::Justification::centred, false);
    }

    void ClipRenderCore::drawSoloButton(juce::Graphics& g)
    {
        if (visibleHeaderButtons() < 2)
            return;
        const auto r = soloButtonRect().toFloat().reduced(1.f,2.f);
        const bool hot = (m_hoveredZone == Zone::SoloBtn);
        g.setColour(m_soloActive ? juce::Colour(0xFFFFCC49)
                                 : juce::Colours::black.withAlpha(hot ? 0.55f : 0.35f));
        g.fillRoundedRectangle(r, 2.0f);
        g.setColour(m_soloActive ? juce::Colours::black
                                 : juce::Colours::white.withAlpha(0.86f));
        g.setFont(juce::Font(juce::FontOptions(juce::jmin(14.f, (float)(clipHeaderHeight() - 5)), juce::Font::bold)));
        g.drawText("S", r.toNearestInt(), juce::Justification::centred, false);
    }

} // namespace ArrangementEditor

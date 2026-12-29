// ===========================================================================
// ArrangementViewCore.cpp
// ===========================================================================
#include "../../../Source/UICore/ApexSelectionSheet.h"
#include "../../../Source/UICore/GraphicsQuality.h"
#include "../../../Source/TrackCore/TrackPlaylistCompCore.h"
#include "ArrangementViewCore.h"
#include "ArrangementToolCursor.h"
#include "RecordedAutomationLane.h"
#include "AutomationPanelGeometry.h"
#include "../../../Source/UICore/ArrangementHeaderLayout.h"
#include "../../../Source/UICore/ApexPhoneToolsVisuals.h"
#include "../../../Source/UICore/AutomationPointVisual.h"
#include "../../../Source/CommandCore/GeneralCommands.h"
#include "TouchNavigationMath.h"
#include "ArrangementHorizontalRingCore.h"
#include "../../../Source/UICore/BeatMakingFeaturePolicy.h"
#include "../../../Source/UICore/TrackPlaylistInlineLayoutCore.h"
#include "../../../Source/AutomationCore/AutomationGroupedCurveCore.h"
#include "../../../Source/AutomationCore/AutomationMacroMappingCore.h"
#include "../../../Source/AutomationCore/AutomationMacroVst3TargetCore.h"
#include "../../../Source/PluginHostCore/PluginChainCore.h"
#include "ClipSplitCore.h"
#include "ClipGroupMoveCore.h"
#include "ClipGlueStaticJobCore.h"
#include "ClipGlueHistoryCore.h"
#include "ClipCheckedDeleteCore.h"
#include "ClipMuteCore.h"
#include "ClipEraserCore.h"
#include "ClipTimePitchBridgeCore.h"
#include "TimePitchPresetsCore.h"
#include "TimePitchUndoActions.h"
#include "VoiceCleanerOfflineCore.h"
#include <thread>
#include "../../../Source/PluginHostCore/ClipRegionPluginCore.h"
#include <set>
#include "../Source/ClipCore/Clip.h"
#include "../Source/MidiCore/MidiClip.h"
#include "../Source/AudioEngineCore/AudioFileManager.h"
#include "../Source/TrackCore/Track.h"
#include "../Source/UICore/CursorThemeCore.h"
#include <algorithm>
#include <functional>
#include <limits>

#if JUCE_ANDROID && defined(JUCE_APEX_OPAQUE_IMAGE_BLIT)
namespace juce
{
    void setApexTimelineViewport(Viewport& viewport, int headerHeight);
}
#endif
#if JUCE_ANDROID && defined(APEX_ANDROID_UI_BENCHMARK) && APEX_ANDROID_UI_BENCHMARK
namespace juce
{
    void noteApexTimelineMotion(Component& viewport);
    bool isApexLegacyHorizontalFilterEnabled() noexcept;
    bool isApexSlowPanReplayEnabled() noexcept;
    bool isApexViewportPreparationEnabled() noexcept;
    void recordApexTouchPanForBenchmark(Point<float> finger, Point<int> origin) noexcept;
}
#endif

namespace ArrangementEditor
{
    namespace Col
    {
        // APEX signal-core tokens (see ThemeCore::ApexTokens)
        constexpr uint32_t bg = 0xFF05070C;          // deepestA — creative space
        constexpr uint32_t trackBg = 0xFF0A0D15;     // panelA
        constexpr uint32_t trackLine = 0xFF1A2233;   // borderSoftA
        constexpr uint32_t gridBeat = 0xFF1A2233;    // beat grid (drawn at low alpha)
        constexpr uint32_t gridBar = 0xFF22283A;     // bar grid
        constexpr uint32_t folderBand = 0xFF070A10;  // folder grouping band
    }

    namespace
    {
        static int getAutomationLaneVisualHeight(int trackHeight) noexcept
        {
            return juce::jmax(24, trackHeight - 4);
        }

        static float valueToAutomationValueForDisplay(const juce::String& parameterId, float normalised) noexcept
        {
            normalised = juce::jlimit(0.0f, 1.0f, normalised);

            if (parameterId == DAW::AutomationLaneCore::trackPanParameterId)
                return normalised * 2.0f - 1.0f;

            if (parameterId.startsWith("clip.") && parameterId.endsWith(DAW::AutomationLaneCore::clipPitchSuffix))
                return normalised * 72.0f - 36.0f;

            if (parameterId.startsWith("clip.") && parameterId.endsWith(DAW::AutomationLaneCore::clipStretchSuffix))
                return 0.1f + normalised * 3.9f;

            if (parameterId.startsWith("plugin.") || parameterId.startsWith("instrument.") || parameterId == DAW::AutomationLaneCore::trackTapeStopParameterId)
                return normalised;

            return normalised * 2.0f;
        }

        static bool isApexAutomationKeyForTrack(const juce::String& trackId, const juce::String& parameterId)
        {
            return parameterId.startsWith("track." + trackId + ".")
                || parameterId.startsWith("plugin." + trackId + ".");
        }

        static apex::automation::ParameterID apexIdForVisibleTarget(const juce::String& trackId, const juce::String& parameterId)
        {
            auto& registry = apex::automation::AutomationParameterKeyRegistry::getInstance();

            if (isApexAutomationKeyForTrack(trackId, parameterId))
                return registry.findID(parameterId);

            if (parameterId == DAW::AutomationLaneCore::trackVolumeParameterId)
                return registry.findID(apex::automation::AutomationParameterKeyRegistry::trackVolumeKey(trackId));

            if (parameterId == DAW::AutomationLaneCore::trackPanParameterId)
                return registry.findID(apex::automation::AutomationParameterKeyRegistry::trackPanKey(trackId));

            if (parameterId == "track.mute")
                return registry.findID(apex::automation::AutomationParameterKeyRegistry::trackMuteKey(trackId));

            if (parameterId == "track.solo")
                return registry.findID(apex::automation::AutomationParameterKeyRegistry::trackSoloKey(trackId));

            return apex::automation::kInvalidParameterID;
        }

        static void addOrReplaceApexPoint(const juce::String& parameterKey, double timeSeconds, float normalisedValue, double bpm)
        {
            if (parameterKey.isEmpty())
                return;

            auto& registry = apex::automation::AutomationParameterKeyRegistry::getInstance();
            const auto id = registry.getOrCreateID(parameterKey);
            auto& lane = apex::automation::AutomationLaneStore::getInstance().getOrCreateLane(id);
            auto snap = lane.getSnapshot();
            apex::automation::AutomationLane::PointVector next = snap ? *snap : apex::automation::AutomationLane::PointVector{};
            // Convert seconds to PPQ beats with the real project tempo. The
            // previous hardcoded 2.0 beats/second (120 BPM) placed points at
            // wrong PPQ positions at any other tempo, so APEX playback of
            // these lanes fired at the wrong time.
            const double ppq = juce::jmax(0.0, timeSeconds) * (juce::jmax(1.0, bpm) / 60.0);
            const float value = juce::jlimit(0.0f, 1.0f, normalisedValue);

            for (auto& point : next)
            {
                if (std::abs(point.timePPQ - ppq) < 1.0e-6)
                {
                    point.normalizedValue = value;
                    lane.replacePoints(std::move(next));
                    return;
                }
            }

            next.push_back({ ppq, value, apex::automation::CurveType::Linear, 0.0f });
            lane.replacePoints(std::move(next));
        }

        static float normaliseAutomationValueForDisplay(const juce::String& parameterId, float value) noexcept
        {
            if (parameterId == DAW::AutomationLaneCore::trackPanParameterId)
                return juce::jlimit(0.0f, 1.0f, (value + 1.0f) * 0.5f);

            if (parameterId == DAW::AutomationLaneCore::trackTapeStopParameterId)
                return juce::jlimit(0.0f, 1.0f, value);

            if (parameterId.startsWith("clip.") && parameterId.endsWith(DAW::AutomationLaneCore::clipPitchSuffix))
                return juce::jlimit(0.0f, 1.0f, (value + 36.0f) / 72.0f);

            if (parameterId.startsWith("clip.") && parameterId.endsWith(DAW::AutomationLaneCore::clipStretchSuffix))
                return juce::jlimit(0.0f, 1.0f, (value - 0.1f) / 3.9f);

            if (parameterId.startsWith("plugin.") || parameterId.startsWith("instrument."))
                return juce::jlimit(0.0f, 1.0f, value);

            return juce::jlimit(0.0f, 1.0f, value * 0.5f);
        }

        static juce::Colour getAutomationLaneColour(const juce::String& parameterId,
                                                    juce::Colour fallback) noexcept
        {
            if (parameterId == DAW::AutomationLaneCore::trackVolumeParameterId)
                return juce::Colour(0xFFFFD84D);
            if (parameterId == DAW::AutomationLaneCore::trackPanParameterId)
                return juce::Colour(0xFF62D8FF);
            if (parameterId == "track.mute")
                return juce::Colour(0xFFFF7AB8);
            if (parameterId == "track.solo")
                return juce::Colour(0xFF7DFF9B);
            if (parameterId == DAW::AutomationLaneCore::trackTapeStopParameterId)
                return juce::Colour(0xFFC08BFF);
            if (parameterId.startsWith("plugin."))
                return juce::Colour(0xFF4DFFD8);
            if (parameterId.startsWith("instrument."))
                return juce::Colour(0xFFFF9CF2);
            if (parameterId.startsWith("clip."))
                return juce::Colour(0xFFFFB15A);

            return fallback.brighter(0.25f);
        }
    }

    #include "AutomationPanel.h"

   #if JUCE_ANDROID && defined(JUCE_APEX_OPAQUE_IMAGE_BLIT)
    class ArrangementViewCore::ViewportPaintCache final : public juce::CachedComponentImage
    {
    public:
        explicit ViewportPaintCache(ArrangementViewCore& owner)
            : view(owner), pixelsPerSecond(owner.m_zoom.getPixelsPerSecond()),
              laneHeight(owner.m_zoom.getTrackHeightPx()) {}

        void paint(juce::Graphics& graphics) override
        {
            auto* software = dynamic_cast<juce::LowLevelGraphicsSoftwareRenderer*>(
                &graphics.getInternalContext());
            const auto scale = graphics.getInternalContext().getPhysicalPixelScaleFactor();
            const auto visible = view.getViewportVisibleBounds().getIntersection(view.getLocalBounds());
            const auto zoom = view.m_zoom.getPixelsPerSecond();
            const auto height = view.m_zoom.getTrackHeightPx();
            const bool zoomChanged = pixelsPerSecond != zoom || laneHeight != height;
            const bool separateForeground = juce::isApexAndroidFramePacingEnabled();
            const bool preparePreviously = canPrepare;
            canPrepare = false;
            if (zoomChanged)
                invalidateAll();
            if (separateForeground != paintsForegroundSeparately)
            {
                invalidateAll();
                paintsForegroundSeparately = separateForeground;
            }
            pixelsPerSecond = zoom;
            laneHeight = height;

            // JUCE's software raster uses single-precision coordinates. Keep
            // the existing direct path at deep offsets, while zooming, and
            // when an offscreen paint doesn't have a real viewport.
            constexpr double maxRasterCoordinate = 1 << 21;
            constexpr int64_t maxImagePixels = 4'000'000;
            if (software == nullptr || !view.isOpaque() || view.getAlpha() != 1.0f
                || visible.isEmpty() || !std::isfinite(scale) || scale <= 0.0f
                || visible.getRight() * static_cast<double>(scale) >= maxRasterCoordinate
                || visible.getBottom() * static_cast<double>(scale) >= maxRasterCoordinate
                || view.findParentComponentOfClass<juce::Viewport>() == nullptr)
            {
                invalidateAll();
                view.paintEntireComponent(graphics, false);
                return;
            }

            const int headerHeight = juce::jmin(visible.getHeight(), view.arrangementContentTop());
            const auto header = visible.withHeight(headerHeight);
            const auto body = visible.withTrimmedTop(headerHeight);
            juce::RectangleList<int> pixels;
            bool splitHeader = juce::isApexAndroidArrangerDamageClippingEnabled();
            if (splitHeader)
            {
                juce::Graphics::ScopedSaveState bodyClip(graphics);
                if (graphics.reduceClipRegion(body))
                    splitHeader = software->getApexDeviceClip(scale, pixels);
            }
            if (splitHeader != paintsHeaderSeparately)
            {
                invalidateAll();
                paintsHeaderSeparately = splitHeader;
            }

            const auto deviceView = toPixels(visible, scale);
            // The horizontal backing store is a ring, not a periodically
            // shifted bitmap. Every X movement advances the logical frame and
            // the image storage offset by the same amount, so retained pixels
            // NEVER move in RAM when a swipe crosses a halo boundary.
            //
            // Y retains its existing contiguous copy path (smooth on phone).
            // Painting/blitting remain clipped to the real viewport. Clips,
            // live REC waveforms, gain and fades are never hidden.
            const auto viewSize = toPixels(visible.withZeroOrigin(), scale).getBottomRight()
                + juce::Point<int>(5, 5);
            if (static_cast<int64_t>(viewSize.x) * viewSize.y > maxImagePixels)
            {
                releaseResources();
                view.paintEntireComponent(graphics, false);
                return;
            }

            const auto spareColumns = juce::jmax<int64_t>(
                0, maxImagePixels / juce::jmax(1, viewSize.y) - viewSize.x);
            const int haloX = static_cast<int>(juce::jmin<int64_t>(
                viewSize.x / 3, spareColumns / 2));
            const auto size = viewSize + juce::Point<int>(haloX * 2, 0);
            const bool reset = !image.isValid()
                || image.getBounds().getBottomRight() != size || scale != pixelScale;
            // The physical X address of a content column is:
            // (contentX - frameX + ringX) modulo imageWidth. Advancing both
            // frameX and ringX by delta leaves that address invariant.
            const juce::Rectangle<int> nextFrame(
                deviceView.getX() - 2 - haloX, deviceView.getY() - 2,
                size.x, size.y);

            if (reset)
            {
                preparationPending = true;
                image = juce::Image(juce::Image::ARGB, size.x, size.y,
                                    false, juce::SoftwareImageType());
                valid.clear();
                pixelScale = scale;
                ringX = 0;
            }
            else if (nextFrame != frame)
            {
                preparationPending = true;
                valid.clipTo(nextFrame);
                // Preserve the original efficient vertical move: copy ONLY
                // the cached valid columns, not the full ring allocation.
                // The physical X span can be split at the circular seam.
                // Horizontal-only navigation still copies ZERO bitmap bytes.
                if (nextFrame.getY() != frame.getY())
                {
                    // The overscan is horizontal. Drop pixels outside the
                    // previous viewport before shifting rows. At fractional
                    // DPI its clipped bottom row can become interior.
                    valid.clipTo(toPixels(previousView, scale));
                    const auto overlap = valid.getBounds();
                    if (!overlap.isEmpty())
                    {
                        const int sourceY = overlap.getY() - frame.getY();
                        const int destinationY = overlap.getY() - nextFrame.getY();
                        if (sourceY != destinationY)
                        {
                            const int seam = frame.getX()
                                + ArrangementHorizontalRingCore::seamOffset(ringX, size.x);
                            const auto first = overlap.getIntersection(
                                juce::Rectangle<int>::leftTopRightBottom(
                                    frame.getX(), overlap.getY(), seam, overlap.getBottom()));
                            const auto second = overlap.getIntersection(
                                juce::Rectangle<int>::leftTopRightBottom(
                                    seam, overlap.getY(), frame.getRight(), overlap.getBottom()));
                            uint64_t copiedPixels = 0;
                            const auto copyColumns = [&] (const juce::Rectangle<int>& part, int wrapShift)
                            {
                                if (part.isEmpty())
                                    return;
                                const int imageX = part.getX() - frame.getX() + ringX + wrapShift;
                                image.moveImageSection(imageX, destinationY, imageX, sourceY,
                                                       part.getWidth(), part.getHeight());
                                copiedPixels += static_cast<uint64_t>(part.getWidth())
                                               * part.getHeight();
                            };
                            copyColumns(first, 0);
                            copyColumns(second, -size.x);
                            if (copiedPixels > 0
                                && TimelinePaintMetrics::active.load(std::memory_order_relaxed))
                            {
                                TimelinePaintMetrics::inc(TimelinePaintMetrics::arrangerCacheRebases);
                                TimelinePaintMetrics::inc(TimelinePaintMetrics::arrangerCacheCopyPixels,
                                    copiedPixels);
                            }
                        }
                    }
                }
                ringX = ArrangementHorizontalRingCore::advance(
                    ringX, static_cast<int64_t>(nextFrame.getX()) - frame.getX(), size.x);
            }

            if (visible.getY() != previousView.getY() || (!splitHeader && visible != previousView))
            {
                // Toolbar and ruler are pinned to screen space, not to the
                // timeline's world coordinates. Always invalidate both old
                // and new header positions even when the backing bitmap
                // stays fixed across a pan. Otherwise labels ghost.
                const int header = view.arrangementContentTop();
                valid.subtract(toPixels(previousView.withHeight(header), scale).expanded(2));
                valid.subtract(toPixels(visible.withHeight(header), scale).expanded(2));
            }
            frame = nextFrame;
            previousView = visible;
            canPrepare = splitHeader && separateForeground;
            preparationPending |= canPrepare && !preparePreviously;

            if (zoomChanged)
            {
                // Draw this zoom frame directly. Keep its new cache geometry
                // ready so the first horizontal gesture can use prepared edges.
                view.paintEntireComponent(graphics, false);
                return;
            }

            if (splitHeader)
            {
                // Paint only the requested device pixels. Gaps between a
                // playhead and a waveform update already have valid pixels.
                // Keep a one-device-pixel margin for rounding in the two
                // independently translated blits across the ring seam.
                juce::RectangleList<int> padded;
                for (const auto& area : pixels)
                    padded.add(area.expanded(1).getIntersection(frame));
                pixels = std::move(padded);
            }
            else
            {
                const auto dirty = graphics.getClipBounds().getIntersection(visible);
                if (dirty.isEmpty())
                    return;
                pixels.add(toPixels(dirty, scale).expanded(1).getIntersection(frame));
            }
            auto missing = pixels;
            missing.subtract(valid);
            if (missing.getNumRectangles() > 32)
                missing = pixels;

            const int seamX = frame.getX()
                + ArrangementHorizontalRingCore::seamOffset(ringX, size.x);
            rasterMissing(missing, seamX);

            // Each half maps one contiguous physical image into its original
            // world-space columns. Both are clipped to the viewport; their
            // destination spans meet at the seam without overlap or gaps.
            const auto blitHalf = [&] (int shiftX) -> bool
            {
                const auto toUser = juce::AffineTransform::scale(1.0f / scale)
                    .translated(static_cast<float>(frame.getX() - ringX + shiftX) / scale,
                                static_cast<float>(frame.getY()) / scale);
                return software->blitOpaqueImage(image, toUser);
            };
            bool copied = true;
            if (!pixels.isEmpty())
            {
                juce::Graphics::ScopedSaveState viewportClip(graphics);
                if (graphics.reduceClipRegion(splitHeader ? body : visible))
                {
                    const auto pixelBounds = pixels.getBounds();
                    if (pixelBounds.getX() < seamX)
                        copied = blitHalf(0);
                    if (copied && pixelBounds.getRight() > seamX)
                        copied = blitHalf(size.x);
                }
            }
            if (!copied)
            {
                canPrepare = false;
                invalidateAll();
                view.paintEntireComponent(graphics, false);
                return;
            }

            const bool collectMetrics = TimelinePaintMetrics::active.load(std::memory_order_relaxed);
            uint64_t headerPixels = 0;
            if (splitHeader)
            {
                // The toolbar and ruler are pinned to the screen. Draw them
                // once, even when the world-coordinate ring crosses a seam.
                juce::Graphics::ScopedSaveState headerClip(graphics);
                if (graphics.reduceClipRegion(header))
                {
                    if (collectMetrics)
                    {
                        juce::RectangleList<int> headerDamage;
                        if (software->getApexDeviceClip(scale, headerDamage))
                            headerPixels = countPixels(headerDamage);
                    }
                    const juce::ScopedValueSetter<bool> backgroundOnly(
                        view.m_paintingViewportBackground, separateForeground);
                    view.paintEntireComponent(graphics, true);
                }
            }

            if (separateForeground)
                view.paintTimelineForeground(graphics);

            if (collectMetrics)
            {
                const auto drawn = countPixels(missing);
                TimelinePaintMetrics::inc(TimelinePaintMetrics::arrangerRasterPixels, headerPixels + drawn);
                TimelinePaintMetrics::inc(TimelinePaintMetrics::arrangerReusePixels,
                    countPixels(pixels) - drawn);
            }
        }

        void prepareOutsideViewport()
        {
            if (!canPrepare || !preparationPending || !image.isValid() || !view.isShowing()
                || view.m_drag.active || view.m_drag.pending || view.m_rubberBand.isVisible()
                || pixelsPerSecond != view.m_zoom.getPixelsPerSecond()
                || laneHeight != view.m_zoom.getTrackHeightPx()
                || previousView != view.getViewportVisibleBounds().getIntersection(view.getLocalBounds()))
                return;

            const auto visible = toPixels(previousView, pixelScale);
            const auto body = toPixels(previousView.withTrimmedTop(view.arrangementContentTop()),
                                       pixelScale);
            if (body.getHeight() <= 1)
                return;
            const auto local = toPixels(overscannedView(), pixelScale);
            // Skip the antialiased boundary shared with the pinned ruler.
            // Only prepare within the existing ring and the clip overscan.
            const auto range = frame.withY(body.getY() + 1).withHeight(body.getHeight() - 1)
                .getIntersection(local);
            juce::RectangleList<int> missing(range);
            missing.subtract(visible.expanded(1, 0));
            missing.subtract(valid);
            if (missing.isEmpty())
            {
                preparationPending = false;
                return;
            }

            // One small stripe per idle display callback. Start at the edge
            // closest to the viewport so the first movement benefits first.
            int bestDistance = std::numeric_limits<int>::max();
            juce::Rectangle<int> next;
            for (const auto& rect : missing)
            {
                const auto left = rect.getRight() <= visible.getX();
                const int distance = left ? visible.getX() - rect.getRight()
                                          : rect.getX() - visible.getRight();
                if (distance < bestDistance)
                {
                    bestDistance = distance;
                    const int width = juce::jmin(rect.getWidth(), 24,
                                                 juce::jmax(1, 32000 / rect.getHeight()));
                    next = left ? rect.withLeft(rect.getRight() - width) : rect.withWidth(width);
                }
            }
            const int seamX = frame.getX()
                + ArrangementHorizontalRingCore::seamOffset(ringX, image.getWidth());
            rasterMissing(juce::RectangleList<int>(next), seamX);
            TimelinePaintMetrics::inc(TimelinePaintMetrics::arrangerPreparedPixels,
                                      static_cast<uint64_t>(next.getWidth()) * next.getHeight());
        }

        bool invalidateAll() override
        {
            valid.clear();
            preparationPending = true;
            return true;
        }

        bool invalidate(const juce::Rectangle<int>& area) override
        {
            if (image.isValid())
            {
                const auto logicalDamage = area.getIntersection(overscannedView().expanded(4));
                if (logicalDamage.isEmpty())
                    return true;
                const auto dirty = toPixels(logicalDamage, pixelScale).expanded(2).getIntersection(frame);
                if (!dirty.isEmpty())
                {
                    valid.subtract(dirty);
                    preparationPending |= !toPixels(previousView, pixelScale).contains(dirty);
                }
                if (valid.getNumRectangles() > 64)
                    invalidateAll();
            }
            return true;
        }

        void releaseResources() override
        {
            image = {};
            invalidateAll();
        }

    private:
        juce::Rectangle<int> overscannedView() const
        {
            return previousView.expanded(previousView.getWidth() / 2, 0)
                .getIntersection(view.getLocalBounds());
        }

        void rasterMissing(const juce::RectangleList<int>& missing, int seamX)
        {
            if (missing.isEmpty())
                return;
            // A world-space dirty rectangle may cross the ring seam.
            // Split it into at most two image-space clips, with separate
            // transforms; no texture copy or whole-frame regeneration.
            juce::RectangleList<int> firstHalf, secondHalf;
            const auto beforeSeam = juce::Rectangle<int>::leftTopRightBottom(
                frame.getX(), frame.getY(), seamX, frame.getBottom());
            const auto afterSeam = juce::Rectangle<int>::leftTopRightBottom(
                seamX, frame.getY(), frame.getRight(), frame.getBottom());
            for (const auto& area : missing)
            {
                const auto first = area.getIntersection(beforeSeam);
                if (!first.isEmpty())
                    firstHalf.add(first.withPosition(
                        first.getX() - frame.getX() + ringX,
                        first.getY() - frame.getY()));
                const auto second = area.getIntersection(afterSeam);
                if (!second.isEmpty())
                    secondHalf.add(second.withPosition(
                        second.getX() - frame.getX() + ringX - image.getWidth(),
                        second.getY() - frame.getY()));
            }
            const auto rasterHalf = [&] (const juce::RectangleList<int>& local, int shiftX)
            {
                if (local.isEmpty())
                    return;
                juce::Graphics raster(image);
                raster.reduceClipRegion(local);
                raster.addTransform(juce::AffineTransform::scale(pixelScale)
                    .translated(static_cast<float>(-frame.getX() + ringX + shiftX),
                                static_cast<float>(-frame.getY())));
                const juce::ScopedValueSetter<bool> backgroundOnly(
                    view.m_paintingViewportBackground, paintsForegroundSeparately);
                const juce::ScopedValueSetter<bool> overscan(
                    view.m_paintingViewportOverscan, paintsHeaderSeparately);
                view.paintEntireComponent(raster, true);
            };
            rasterHalf(firstHalf, 0);
            rasterHalf(secondHalf, -image.getWidth());
            valid.add(missing);
            valid.consolidate();
        }

        static uint64_t countPixels(const juce::RectangleList<int>& region)
        {
            uint64_t pixels = 0;
            for (const auto& area : region)
                pixels += static_cast<uint64_t>(area.getWidth()) * area.getHeight();
            return pixels;
        }

        static juce::Rectangle<int> toPixels(juce::Rectangle<int> bounds, float scale)
        {
            return (bounds.toDouble() * static_cast<double>(scale)).getSmallestIntegerContainer();
        }

        ArrangementViewCore& view;
        double pixelsPerSecond;
        int laneHeight;
        bool paintsForegroundSeparately = false;
        bool paintsHeaderSeparately = false;
        bool canPrepare = false;
        bool preparationPending = false;
        float pixelScale = 0.0f;
        juce::Image image;
        juce::Rectangle<int> frame;
        int ringX = 0;
        juce::Rectangle<int> previousView;
        juce::RectangleList<int> valid;
    };
   #endif

   #if JUCE_ANDROID
    void ArrangementViewCore::setViewportPaintCacheEnabled(bool enabled)
    {
       #if defined(JUCE_APEX_OPAQUE_IMAGE_BLIT)
        if (enabled != (getCachedComponentImage() != nullptr))
            setCachedComponentImage(enabled ? new ViewportPaintCache(*this) : nullptr);
       #else
        juce::ignoreUnused(enabled);
       #endif
    }
   #endif

    ArrangementViewCore::ArrangementViewCore()
        : m_toolbar(m_toolState)
        , m_ruler(m_zoom)
        , m_pianoRollBtn(PianoRollButtonCore::Style::ToolbarButton)
        , m_ghostOverlay(*this)
    {
        setOpaque(true); // paint() fills the entire surface
       #if JUCE_ANDROID && (!defined(APEX_ANDROID_DIRECT_TIMELINE) || !APEX_ANDROID_DIRECT_TIMELINE)
        setViewportPaintCacheEnabled(true);
       #endif
        // Initialize timers for deferred clip work.
        m_rebuildDeferTimer = std::make_unique<RebuildDeferTimer>(*this);
        m_waveformLoadTimer = std::make_unique<WaveformLoadTimer>(*this);

        addAndMakeVisible(m_headerClipGuard);
        addAndMakeVisible(m_toolbar);
        addAndMakeVisible(m_ruler);
        addChildComponent(m_rubberBand);
        m_rubberBand.setVisible(false);
        addAndMakeVisible(m_splitIndicator);
        // Keep the existing Piano Roll component, but do not display or
        // activate it during APEX's audio-first release.
        addChildComponent(m_pianoRollBtn);
        m_pianoRollBtn.setEnabled(DAW::BeatMakingFeaturePolicy::kPianoRollEnabled);
        m_pianoRollBtn.setInterceptsMouseClicks(DAW::BeatMakingFeaturePolicy::kPianoRollEnabled, false);
        addChildComponent(m_ghostOverlay);

        m_arrangementDebugPanel = std::make_unique<ArrangementDebugPanelCore>();
        m_arrangementDebugPanel->onRequestText = [this]() { return buildArrangementDebugText(); };
        m_arrangementDebugPanel->onCopy = [this]() { m_arrangementDebugLog.copyToClipboard(); };
        m_arrangementDebugPanel->onClear = [this]() { m_arrangementDebugLog.clear(); };
        addChildComponent(*m_arrangementDebugPanel);

        // Register as tool state listener so cursor + repaint stay in sync
        m_toolState.addListener(this);

        // Listen to the global undo/redo stack so the timeline refreshes
        // immediately after Ctrl+Z / Ctrl+Y — no frame of latency.
        DAW::CommandManager::getInstance().addListener(this);

        DBG("[ArrangementView] Created with shared ToolState");

        // Create the clip properties floating window
        m_propertiesWindow = std::make_unique<ClipPropertiesWindowCore>();
        m_propertiesWindow->setEngineSampleRate (m_engineSampleRate);

        m_ruler.onBeginPinch = [this] { return beginClipPinch(); };
        m_ruler.onBrakeTimeline = [this]
        {
            if (!m_pan.coasting()) return false;
            stopTouchNavigation();
            return true;
        };
        m_ruler.onLoopRegionChanged = [this](double start, double end)
        {
            if (onLoopRangeEdited) onLoopRangeEdited(start, end);
        };
        m_ruler.onPlayheadMoved = [this](double timeSeconds)
        {
            setPlayheadPosition(timeSeconds);
            if (onPlayheadMoved)
                onPlayheadMoved(timeSeconds);
        };

        m_toolbar.setSelectedSnapModeIndex(getSnapModeIndex());
        m_toolbar.onToolChanged = [this](EditorTool tool)
        {
            if (tool == EditorTool::Glue) requestGlueSelected();
        };
        m_toolbar.onSnapModeSelected = [this](int index)
        {
            switch (index)
            {
            case 1:  setSnapMode(SnapMode::ThirtySecond); break;
            case 2:  setSnapMode(SnapMode::Sixteenth); break;
            case 3:  setSnapMode(SnapMode::Eighth); break;
            case 4:  setSnapMode(SnapMode::Quarter); break;
            case 5:  setSnapMode(SnapMode::Half); break;
            case 6:  setSnapMode(SnapMode::Bar); break;
            case 7:  setSnapMode(SnapMode::Bar2); break;
            case 8:  setSnapMode(SnapMode::Bar4); break;
            default: setSnapMode(SnapMode::Free); break;
            }
        };

        // Visual-only changes (gain, fade, mute) — repaint only, no peak regen
        m_propertiesWindow->onModelChanged = [this](ArrangementClipModel& m)
        {
            m_clipState.updateClip(m);

            // Bump visual version so renderer knows to repaint
            m.bumpWaveformVisualVersion();

            // Find the renderer for this specific clip and force immediate repaint
            // The renderer already has a valid pointer to m (the vector element),
            // so the updated gain/fade/pitch values will be read in paint().
            auto* renderer = findClipRendererFor(m.id);
            if (renderer)
            {
                // Force immediate synchronous repaint to show changes in real-time
                renderer->forceUpdate();
            }

            // Also trigger a full view repaint to ensure parent updates
            repaint();
        };

        // Processed waveform invalidation (pitch, stretch, mode changes)
        m_propertiesWindow->onProcessedWaveformInvalidated = [this](ArrangementClipModel& m)
        {
            DBG("[ArrangementView] onProcessedWaveformInvalidated callback fired for clip: " << m.clipName);
            DBG("[ArrangementView]   pitch=" << m.timePitch.pitchSemitones << " stretch=" << m.timePitch.stretchRatio << " mode=" << (int)m.timePitch.mode);

            m_clipState.updateClip(m);

            // Bump processed version to invalidate cache
            m.bumpProcessedWaveformVersion();

            // CRITICAL: Sync ArrangementClipModel → DAW::AudioClip so audio engine sees pitch/stretch/mode changes
            syncClipToEngine(m);

            // Rebuild renderers to recalculate visualLength() and request new peaks
            rebuildClipRenderers();

            // Mark renderer as rendering if needed and force immediate repaint
            auto* renderer = findClipRendererFor(m.id);
            if (renderer)
            {
                renderer->setRenderingStretch(m.needsProcessedWaveform());
                // Force immediate repaint to show updated waveform
                renderer->repaint();
                repaint();
                if (auto* parent = getParentComponent())
                    parent->repaint();
                DBG("[ArrangementView]   Forced immediate repaint for processed waveform");
            }
        };

        // Wire Piano Roll button
        m_pianoRollBtn.onClick = [this]() {
            if (!DAW::BeatMakingFeaturePolicy::kPianoRollEnabled)
                return;
            DBG("Piano Roll button clicked");
            if (onOpenPianoRollRequested)
                onOpenPianoRollRequested();
        };

        // Wire clip state callbacks
        m_clipState.onClipAdded = [this](const juce::Uuid&) {
            rebuildClipRenderers();
        };

        m_clipState.onClipRemoved = [this](const juce::Uuid& id) {
            if (m_propertiesWindow)
                m_propertiesWindow->closeIfShowingClip(id);
            m_selection.deselectClip(id);
            rebuildClipRenderers();
        };

        m_clipState.onClipChanged = [this](const juce::Uuid&) {
            repaint();
        };

        // Wire selection callbacks
        m_selection.onSelectionChanged = [this]() {
            const auto current = m_selection.getSelectedIds();
            if (current == m_lastVisualSelection)
                return;

            std::set<juce::Uuid> changed;
            std::set_symmetric_difference(m_lastVisualSelection.begin(),
                                          m_lastVisualSelection.end(),
                                          current.begin(), current.end(),
                                          std::inserter(changed, changed.end()));
            for (const auto& id : changed)
                if (auto* renderer = findClipRendererFor(id))
                    renderer->setSelected(current.count(id) > 0);

            m_lastVisualSelection = current;

            std::set<juce::Uuid> coreIds(m_selection.getSelectedIds().begin(), m_selection.getSelectedIds().end());
            const auto visualIds = getVisualSelectedClipIds();
            std::set<juce::Uuid> visualSet(visualIds.begin(), visualIds.end());
            if (coreIds != visualSet)
            {
                appendDebugLog("[WARNING selectionMismatch] core=" + juce::String(coreIds.size())
                    + " visual=" + juce::String(visualSet.size()));
            }

            repaint();
        };

        // Wire rubber band
        m_rubberBand.onSelectionChanged = [this](juce::Rectangle<int> bounds)
        {
            updateRubberBandSelection(bounds);
        };
        m_rubberBand.onSelectionComplete = [this](juce::Rectangle<int> bounds) {
            updateRubberBandSelection(bounds);
            m_marqueeHitGeometry.clear();
            appendDebugLog("[rubberBandSelection] bounds=" + formatRect(bounds)
                + " selected=" + juce::String(m_selection.getSelectionCount()));
        };

       #if JUCE_IOS
        // Automation children handle Pencil tool gestures before the canvas.
        getProperties().set("apexPencilAutomation", true);
       #endif
        setSize(1200, 800);
        setWantsKeyboardFocus(true);
        setMouseCursorForActiveTool();
        appendDebugLog("[ArrangementDebug] initialized");
    }

   #if JUCE_IOS
    void ArrangementViewCore::handleCommandMessage(int command)
    {
        using Pen = DAW::AutomationPencilGesture;
        if ((command != Pen::toggleEraser && command != Pen::togglePrevious)
            || m_viewOnlyMode || m_drag.active || m_drag.pending || m_twoFingerGestureActive
            || glueRenderBusy || m_voiceCleanerBusy || pencilOwnsArrangement()
            || juce::Desktop::getInstance().getNumDraggingMouseSources() != 0)
            return;
        m_toolState.recallPencilTool(command == Pen::toggleEraser);
    }
   #endif

    ArrangementViewCore::~ArrangementViewCore()
    {
        DBG("[CRASH TRACE] action=arrangementview_destroyed");
        if (m_rebuildDeferTimer)
            m_rebuildDeferTimer->stopTimer();
        if (m_waveformLoadTimer)
            m_waveformLoadTimer->stopTimer();
        cancelClipDrag();
        m_rubberBand.setVisible(false);
        m_propertiesWindow.reset();
        m_bounceCore.onBounceComplete = nullptr;
        m_pianoRollBtn.onClick = nullptr;
        m_rubberBand.onSelectionComplete = nullptr;
        m_selection.onSelectionChanged = nullptr;
        m_clipState.onClipAdded = nullptr;
        m_clipState.onClipRemoved = nullptr;
        m_clipState.onClipChanged = nullptr;
        m_clipState.onStateChanged = nullptr;
        m_toolState.removeListener(this);
        DAW::CommandManager::getInstance().removeListener(this);
    }

    void ArrangementViewCore::undoHistoryChanged()
    {
        invalidateLaneStack();
        // Force an immediate, synchronous refresh of the timeline so undo/redo
        // is visible in real-time instead of waiting for the next paint tick.
        rebuildClipRenderers();
        for (auto& [trackId, container] : m_automationContainers)
            if (container != nullptr)
                container->invalidateAllCurvePaths();
        repaint();
    }

    // -----------------------------------------------------------------------
    // Audio engine bridge
    // -----------------------------------------------------------------------

    void ArrangementViewCore::setAudioEngineBridge(DAW::ClipManager*      clipManager,
                                                   DAW::AudioFileManager* audioFileManager,
                                                   DAW::TrackManager*     trackManager,
                                                   double                 engineSampleRate,
                                                   DAW::ClipRegionPluginCore* clipRegionPlugins,
                                                   juce::AudioPluginFormatManager* pluginFormatManager)
    {
        m_engineClipManager   = clipManager;
        m_engineAudioFiles    = audioFileManager;
        m_engineTrackManager  = trackManager;
        refreshTrackHeights();
        m_engineSampleRate    = juce::jmax(1.0, engineSampleRate);
        m_clipRegionPlugins   = clipRegionPlugins;
        m_pluginFormatManager = pluginFormatManager;

        if (m_engineClipManager == nullptr || m_engineAudioFiles == nullptr)
            return;

        // ---- onClipAdded: create a matching engine clip and cache the ID ----
        m_clipState.onClipAdded = [this](const juce::Uuid& uuid)
        {
            if (m_suppressEngineClipCreation)
                return;

            // Bind the new ID before the first paint request. Duplicate/paste
            // previously started a second file scan before PCM was available.
            const juce::ScopeGuard rebuildOnExit { [this] { rebuildClipRenderers(); } };

            if (m_engineClipManager == nullptr || m_engineAudioFiles == nullptr)
                return;

            auto* aclip = m_clipState.findClip(uuid);
            if (!aclip || aclip->sourcePath.empty())
                return;

            const juce::File srcFile (aclip->sourcePath);
            juce::String clipNameStr = aclip->clipName.empty()
                                           ? juce::String("Clip")
                                           : juce::String(aclip->clipName);
            juce::ScopedValueSetter<bool> syncGuard(m_syncingArrangementToEngine, true);
            auto* ec = m_engineClipManager->createAudioClip(clipNameStr, srcFile);
            if (!ec) return;

            // Load audio
            if (!m_engineAudioFiles->hasAudio(ec->getID()))
            {
                auto res = m_engineAudioFiles->loadForClip(ec->getID(), srcFile);
                if (res.success)
                {
                    auto tl = (DAW::SamplePosition)std::llround(
                        (double)res.numSamples * m_engineSampleRate / (res.sampleRate > 0.0 ? res.sampleRate : 44100.0));
                    ec->setLength(juce::jmax((DAW::SamplePosition)1, tl));

                    if (aclip->sourceEndSample <= aclip->sourceStartSample)
                    {
                        ec->setSourceStartSample(0);
                        ec->setSourceEndSample((int64_t)res.numSamples);
                    }

                    // Cache the file's true sample count on the model so the
                    // clip renderer can cap right-edge trim at the real audio
                    // end (no accidental stretch when extending past source).
                    if (auto* mutClip = m_clipState.findClip(uuid))
                    {
                        mutClip->sourceTotalSamples = (int64_t)res.numSamples;
                        mutClip->sourceSampleRate = res.sampleRate;
                    }
                }
            }

            const double srcRate = m_engineAudioFiles->getSourceSampleRate(ec->getID());
            // Arrangement time is expressed in seconds.  Timeline positions
            // and lengths belong to the engine sample-rate domain; only the
            // source offset belongs to the decoded file's sample-rate domain.
            ec->setStartPosition((DAW::SamplePosition)std::llround(aclip->startTime * m_engineSampleRate));
            ec->setLength(juce::jmax((DAW::SamplePosition)1,
                          (DAW::SamplePosition)std::llround(aclip->length * m_engineSampleRate)));
            ec->setSourceOffset(juce::jmax((DAW::SamplePosition)0,
                                (DAW::SamplePosition)std::llround(aclip->sourceOffset * srcRate)));
            if (aclip->sourceEndSample > aclip->sourceStartSample)
            {
                ec->setSourceStartSample(aclip->sourceStartSample);
                ec->setSourceEndSample(aclip->sourceEndSample);
            }
            ec->setMuted(aclip->muted);

            // Arrangement indices include the master strip; engine indices do
            // not.  Keep the conversion identical to syncClipToEngine().
            if (m_engineTrackManager != nullptr && aclip->trackIndex < m_engineTrackManager->getNumTracks())
            {
                const int masterOffset = m_engineTrackManager->hasMasterTrack() ? 1 : 0;
                const int engineTrackIndex = aclip->trackIndex - masterOffset;
                if (engineTrackIndex >= 0
                    && engineTrackIndex < m_engineTrackManager->getNumTracks())
                if (auto* t = m_engineTrackManager->getTrack(engineTrackIndex))
                    ec->setTrackID(t->getID());
            }

            m_uuidToEngineId[uuid] = ec->getID();

            // Push the complete model state after the ID mapping exists.  In
            // particular, do not replace the user's pitch/time mode with the
            // legacy Resample/1.0 defaults during import or project restore.
            {
                juce::ScopedValueSetter<bool> syncGuard(m_syncingArrangementToEngine, true);
                syncClipToEngine(*aclip);
            }
            refreshAutoCrossfadesForAllTracks();

            DBG("[EngineSync] onClipAdded uuid=" << uuid.toString()
                << " engineId=" << ec->getID()
                << " src=" << aclip->sourcePath
                << " stretchRatio=" << aclip->timePitch.stretchRatio
                << " mode=" << static_cast<int>(aclip->timePitch.mode));
        };

        // ---- onClipRemoved: delete matching engine clip ----
        m_clipState.onClipRemoved = [this](const juce::Uuid& uuid)
        {
            if (m_propertiesWindow)
                m_propertiesWindow->closeIfShowingClip(uuid);
            m_selection.deselectClip(uuid);
            rebuildClipRenderers();

            if (m_engineClipManager == nullptr) return;

            auto it = m_uuidToEngineId.find(uuid);
            if (it != m_uuidToEngineId.end())
            {
                const auto engineId = it->second;
                DBG("[EngineSync] onClipRemoved uuid=" << uuid.toString()
                    << " engineId=" << engineId);

                // deleteClip() can synchronously notify listeners that re-enter
                // clipRemoved/onClipRemoved and mutate this map. Erase by key first
                // and never keep/use an iterator across that callback path.
                m_uuidToEngineId.erase(uuid);
                m_engineClipManager->deleteClip(engineId);
            }

            refreshAutoCrossfadesForAllTracks();
        };

        DBG("[EngineSync] Bridge wired. sampleRate=" << m_engineSampleRate);

        // ---- onClipChanged: sync pitch/stretch/gain into the engine AudioClip ----
        m_clipState.onClipChanged = [this](const juce::Uuid& uuid)
        {
            repaint();

            if (m_syncingEngineToArrangement)
                return;

            if (m_engineClipManager == nullptr) return;
            const auto it = m_uuidToEngineId.find(uuid);
            if (it == m_uuidToEngineId.end()) return;

            const auto* aclip = m_clipState.findClip(uuid);
            if (!aclip) return;

            auto* ec = dynamic_cast<DAW::AudioClip*>(m_engineClipManager->getClip(it->second));
            if (!ec) return;

            // The model is authoritative for clip time/pitch state.  The
            // bridge writes pitch and stretch independently, so PitchOnly does
            // not become a playback-rate edit and Stretch does not invent a
            // pitch change.
            {
                juce::ScopedValueSetter<bool> syncGuard(m_syncingArrangementToEngine, true);
                syncClipToEngine(*aclip);
            }

            DBG("[EngineSync] onClipChanged uuid=" << uuid.toString()
                << " pitch=" << aclip->timePitch.pitchSemitones
                << " stretch=" << aclip->timePitch.stretchRatio
                << " mode=" << static_cast<int>(aclip->timePitch.mode));
        };
    }

    void ArrangementViewCore::setPlayheadPosition(double timeSeconds)
    {
        timeSeconds = juce::jmax(0.0, timeSeconds);
        if (std::abs(m_playheadTimeSeconds - timeSeconds) < 0.0001)
            return;

        const int oldX = timeToScreenX(m_playheadTimeSeconds);
        m_playheadTimeSeconds = timeSeconds;
        const int newX = timeToScreenX(timeSeconds);
        m_ruler.setPlayheadPosition(timeSeconds);
        if (laneStack && laneStack->isVisible() && !laneStack->minimised && oldX!=newX)
            for (const int x : {oldX,newX})
                laneStack->repaint(laneStack->lineX(x)-7,0,15,laneStack->getHeight());
        if (oldX == newX)
            return;

        const auto body = getViewportVisibleBounds().getIntersection(
            getLocalBounds().withTop(m_ruler.getBottom()));
        const bool metricsActive = TimelinePaintMetrics::active.load(std::memory_order_relaxed);
       #if JUCE_ANDROID && defined(JUCE_APEX_OPAQUE_IMAGE_BLIT)
        auto* overlayParent = getCachedComponentImage() != nullptr
                           && juce::isApexAndroidFramePacingEnabled() ? getParentComponent() : nullptr;
       #endif
        for (const int x : { oldX, newX })
        {
            // The 5 px glow needs one extra pixel of antialiasing margin.
            const auto dirty = body.getIntersection({ x - 3, body.getY(), 7, body.getHeight() });
            if (dirty.isEmpty())
                continue;
           #if JUCE_ANDROID && defined(JUCE_APEX_OPAQUE_IMAGE_BLIT)
            // Redraw the old and new line from cached clip/background pixels.
            if (overlayParent != nullptr)
                overlayParent->repaint(overlayParent->getLocalArea(this, dirty));
            else
           #endif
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

    void ArrangementViewCore::addOrUpdateEngineClipModel(const ArrangementClipModel& model, const juce::String& engineClipId)
    {
        if (engineClipId.isEmpty())
            return;

        juce::ScopedValueSetter<bool> syncGuard(m_syncingEngineToArrangement, true);

        for (const auto& mapped : m_uuidToEngineId)
        {
            if (mapped.second == engineClipId)
            {
                auto updated = model;
                updated.id = mapped.first;
                m_suppressEngineClipCreation = true;
                m_clipState.updateClip(updated);
                m_suppressEngineClipCreation = false;
                if (m_engineClipBatchDepth == 0)
                {
                    upsertClipRenderer(updated.id);
                    repaint();
                    refreshAutoCrossfadesForAllTracks();
                }
                return;
            }
        }

        m_suppressEngineClipCreation = true;
        m_clipState.addClip(model);
        m_suppressEngineClipCreation = false;
        m_uuidToEngineId[model.id] = engineClipId;
        if (m_engineClipBatchDepth == 0)
        {
            upsertClipRenderer(model.id);
            repaint();
        }
        if (m_engineClipBatchDepth == 0)
            refreshAutoCrossfadesForAllTracks();
    }

    void ArrangementViewCore::beginEngineClipBatch(bool clearExisting)
    {
        if (m_engineClipBatchDepth++ == 0)
        {
            m_clipState.beginBatch();
            if (clearExisting)
            {
                m_clipState.clear();
                m_uuidToEngineId.clear();
                m_selection.deselectAll();
            }
        }
    }

    void ArrangementViewCore::endEngineClipBatch()
    {
        if (m_engineClipBatchDepth <= 0)
            return;
        if (--m_engineClipBatchDepth == 0)
        {
            m_clipState.endBatch();
            refreshAutoCrossfadesForAllTracks();
            rebuildClipRenderers();
            repaint();
        }
    }

    void ArrangementViewCore::paint(juce::Graphics& g)
    {
        const bool metricsActive = TimelinePaintMetrics::active.load(std::memory_order_relaxed);

        if (metricsActive)
            TimelinePaintMetrics::paintCount.fetch_add(1);
        TimelinePaintMetrics::ScopedTimer paintTimer(TimelinePaintMetrics::paintDurationNs);

        // Record the area actually delivered by the Graphics clip region.
        // This is the union of coalesced repaint regions after JUCE's
        // repaint coalescing and native-window clipping.
        if (metricsActive)
        {
            auto clipArea = g.getClipBounds();
            auto safeW = static_cast<uint64_t>(std::max(0, clipArea.getWidth()));
            auto safeH = static_cast<uint64_t>(std::max(0, clipArea.getHeight()));
            auto area = safeW * safeH;
            TimelinePaintMetrics::actualPaintClipAreaPixels.push(area);
            if (clipArea != getLocalBounds())
                TimelinePaintMetrics::actualPartialPaintInvocations.fetch_add(1);
            else
                TimelinePaintMetrics::actualFullPaintInvocations.fetch_add(1);
        }

        g.fillAll(fromU32(Col::bg));

        // Draw track lanes
        const int trackCount = getArrangementTrackCount();
        const int contentTop = arrangementContentTop();
        const auto visibleBounds = getViewportPaintBounds().getIntersection(g.getClipBounds());
        if (visibleBounds.isEmpty())
            return;

        // The unfolded take bands consume real vertical content height. Do
        // not cull the physical tracks below using uniform-height division.
        const int firstVisibleTrack = juce::jlimit(0, trackCount,
            juce::jmax(0, getLaneIndexForY(visibleBounds.getY()) < 0
                ? (getInlineExpandedLaneIndex() >= 0
                    ? getInlineExpandedLaneIndex() : 0)
                : getLaneIndexForY(visibleBounds.getY())));
        const int lastVisibleTrack = juce::jlimit(firstVisibleTrack, trackCount,
            juce::jmax(firstVisibleTrack + 1, getLaneIndexForY(visibleBounds.getBottom() - 1) + 2));
        const int visibleTrackCount = juce::jmax(0, lastVisibleTrack - firstVisibleTrack);

        // These counters are only incremented when metrics are active,
        // but trackIteration is a proxy for "how much work was done"
        // and is cheap regardless. Guarding it avoids ~1-2ns fetch_add
        // per paint when benchmarking is inactive.
        if (metricsActive)
        {
            TimelinePaintMetrics::tracksIterated.fetch_add(static_cast<uint64_t>(visibleTrackCount));
            TimelinePaintMetrics::tracksCulled.fetch_add(
                static_cast<uint64_t>(juce::jmax(0, trackCount - visibleTrackCount)));
        }

        for (int i = firstVisibleTrack; i < lastVisibleTrack; ++i)
        {
            const int trackH = getPhysicalLaneHeight(i);
            if (trackH == 0) continue;
            const int y = getLaneTopForIndex(i);
            if (i % 2 == 0)
            {
                g.setColour(fromU32(Col::trackBg));
                g.fillRect(visibleBounds.getIntersection(
                    { visibleBounds.getX(), y, visibleBounds.getWidth(), trackH }));
            }
            g.setColour(fromU32(Col::trackLine));
            g.drawHorizontalLine(y + trackH - 1, static_cast<float>(visibleBounds.getX()),
                                 static_cast<float>(visibleBounds.getRight()));
        }

        // ── Beat/bar grid across lanes ──────────────────────────────────────
        // Restrained cool tones: bars read above beats, grid never competes
        // with clips. LOD policy shared with ArrangementRulerCore via
        // GridLodPolicy.
        if (std::isfinite(m_tempoBpm))
        {
            const double beatDuration = 60.0 / juce::jmax(1.0, m_tempoBpm);
            const double barDuration  = beatDuration * 4.0;
            const float  gridTop      = (float)juce::jmax(contentTop, visibleBounds.getY());
            const float  gridBottom   = (float)juce::jmin(getHeight(), visibleBounds.getBottom());

            // The grid is drawn in CONTENT coordinates — this component IS the
            // scrolled content, so it must NOT subtract the scroll offset.
            // Subtracting it shifted every bar line away from the clips and
            // the ruler as soon as the view scrolled.
            auto timeToLaneX = [this](double t) { return timeToScreenX(t); };
            const int gridVisibleX0 = visibleBounds.getX();
            const int gridVisibleX1 = visibleBounds.getRight();
            const double pxPerBeat = beatDuration * m_zoom.getPixelsPerSecond();
            const double pxPerBar = barDuration * m_zoom.getPixelsPerSecond();
            const int barStep = GridLodPolicy::barStep(pxPerBar);
            const bool noBeats = GridLodPolicy::suppressBeats(pxPerBeat);
            // A long project only visits bars intersecting this paint. The
            // aligned preceding bar can still supply visible beat subdivisions.
            const auto first = static_cast<int64_t>(gridVisibleX0 / pxPerBar);
            const auto last = static_cast<int64_t>(gridVisibleX1 / pxPerBar);
            for (auto bar = first - first % barStep; bar <= last; bar += barStep)
            {
                const double barTime = bar * barDuration;
                const int x = timeToLaneX(barTime);
                if (x >= gridVisibleX0 && x <= gridVisibleX1)
                {
                    g.setColour(fromU32(Col::gridBar).withAlpha(0.55f));
                    g.drawVerticalLine(x, gridTop, gridBottom);
                    if (metricsActive)
                        TimelinePaintMetrics::gridBarsGenerated.fetch_add(1);
                }

                // Beat lines — suppressed when beats are too dense
                if (noBeats)
                    continue;

                g.setColour(fromU32(Col::gridBeat).withAlpha(0.22f));
                for (int beat = 1; beat < 4; ++beat)
                {
                    const int beatX = timeToLaneX(barTime + beat * beatDuration);
                    if (beatX >= gridVisibleX0 && beatX <= gridVisibleX1)
                    {
                        g.drawVerticalLine(beatX, gridTop, gridBottom);
                        if (metricsActive)
                            TimelinePaintMetrics::gridBeatsGenerated.fetch_add(1);
                    }
                }
            }
        }

        // ── Folder Track hierarchy — branch/continuity guides ───────────────
        // All folder guides lie along the start of the canvas.
        constexpr int maxDepth = 16;
        constexpr int indent = 6;
        constexpr int guideRight = 2 + (maxDepth - 1) * indent + 1;
        if (visibleBounds.getX() < guideRight && m_engineTrackManager != nullptr)
        {
            // Lane 0 is the MASTER lane when a master track exists; engine
            // tracks sit at lane = engineIndex + masterOffset (mirrors the
            // automation-lane mapping used elsewhere in this file).
            const int masterOffset = m_engineTrackManager->hasMasterTrack() ? 1 : 0;
            for (int i = firstVisibleTrack; i < lastVisibleTrack; ++i)
            {
                const int trackH = getPhysicalLaneHeight(i);
                if (trackH == 0) continue;
                const int laneY = getLaneTopForIndex(i);
                if (i < masterOffset)
                {
                    // MASTER lane identity — subtle magenta edge, coherent
                    // with the Phase 4 master header treatment.
                    g.setColour(juce::Colour(0xFFE91572).withAlpha(0.10f));
                    g.fillRect(0, laneY, 4, trackH);
                    g.setColour(juce::Colour(0xFFE91572).withAlpha(0.55f));
                    g.fillRect(0, laneY, 2, trackH);
                    continue;
                }

                auto* track = m_engineTrackManager->getTrack(i - masterOffset);
                if (track == nullptr || track->isMaster())
                    continue;

                // Collapsed folder: children lanes render as empty bands —
                // no identity, no grouping guides (content is hidden).
                if (isTrackHiddenByCollapsedFolder(track))
                    continue;

                // Resolve depth + nearest ancestor accent (bounded walk)
                int depth = 0;
                juce::Colour parentAccent = track->getColor();
                {
                    DAW::Track* cursor = track;
                    juce::String parentId = cursor->getParentTrackID();
                    while (parentId.isNotEmpty() && depth < maxDepth)
                    {
                        auto* parent = m_engineTrackManager->getTrack(parentId);
                        if (parent == nullptr) break;
                        parentAccent = parent->getColor();
                        ++depth;
                        cursor = parent;
                        parentId = cursor->getParentTrackID();
                    }
                }

                const bool isFolder = (track->getRole() == DAW::TrackRole::FolderBus);

                if (isFolder)
                {
                    // Folder lane: subtle shared accent wash at the left edge —
                    // reads as "group", never as a boxed container.
                    g.setColour(track->getColor().withAlpha(0.10f));
                    g.fillRect(0, laneY, 4, trackH);
                    g.setColour(track->getColor().withAlpha(0.55f));
                    g.fillRect(0, laneY, 2, trackH);
                }
                else if (depth > 0)
                {
                    // Child lane: darker grouping band + branch guide in the
                    // parent's accent, stepping right with nesting depth.
                    const int bandW = juce::jmin(4 + (depth - 1) * indent, 22);
                    g.setColour(fromU32(Col::folderBand).withAlpha(0.60f));
                    g.fillRect(0, laneY, bandW, trackH);

                    for (int d = 0; d < depth; ++d)
                    {
                        g.setColour(parentAccent.withAlpha(d == depth - 1 ? 0.50f : 0.28f));
                        g.fillRect(2 + d * indent, laneY, 1, trackH);
                    }
                }
            }
        }

        // ── Lock button (horizontal clip lock) ──
        // Drawn in paintOverChildren(): the opaque HeaderClipGuard child
        // covers everything painted here, which is why this button was
        // invisible. See drawLockButton().
    }

    void ArrangementViewCore::drawLockButton(juce::Graphics& g)
    {
        if (m_lockBtnBounds.isEmpty())
            return;

        const auto rb = m_lockBtnBounds.toFloat();
        g.setColour(fromU32(m_lockHorizontal ? 0xFFFF1678 : (m_lockBtnHovered ? 0xFF1A2233 : 0xFF111522)));
        g.fillRoundedRectangle(rb, 4.f);
        g.setColour(fromU32(m_lockHorizontal ? 0xFFFF1678 : 0xFF22283A));
        g.drawRoundedRectangle(rb.reduced(0.5f), 4.f, 1.f);

        // Vector lock glyph — emoji fonts are not guaranteed to exist on
        // every Windows install, which left this button looking empty.
        const auto glyphCol = fromU32(m_lockHorizontal ? 0xFFFFFFFF : 0xFFA6ADBC);
        const float cx = rb.getCentreX();
        const float bodyW = 12.0f;
        const float bodyH = 9.0f;
        const juce::Rectangle<float> body(cx - bodyW * 0.5f,
                                          rb.getCentreY() - 0.5f,
                                          bodyW, bodyH);
        g.setColour(glyphCol);
        g.fillRoundedRectangle(body, 1.5f);

        juce::Path shackle;
        shackle.addCentredArc(cx, body.getY() + 0.5f, 3.8f, 4.2f, 0.0f,
                              juce::MathConstants<float>::pi,
                              juce::MathConstants<float>::twoPi, true);
        g.strokePath(shackle, juce::PathStrokeType(1.6f,
                       juce::PathStrokeType::curved,
                       juce::PathStrokeType::rounded));

        // ── Free View Mode button (eye glyph) ──
        if (! m_viewOnlyBtnBounds.isEmpty())
        {
            const auto vb = m_viewOnlyBtnBounds.toFloat();
            g.setColour(fromU32(m_viewOnlyMode ? 0xFF5BC8FF : (m_viewOnlyBtnHovered ? 0xFF1A2233 : 0xFF111522)));
            g.fillRoundedRectangle(vb, 4.f);
            g.setColour(fromU32(m_viewOnlyMode ? 0xFF5BC8FF : 0xFF22283A));
            g.drawRoundedRectangle(vb.reduced(0.5f), 4.f, 1.f);

            const auto eyeCol = fromU32(m_viewOnlyMode ? 0xFF0A0A0C : 0xFFA6ADBC);
            const float cx = vb.getCentreX();
            const float cy = vb.getCentreY();
            juce::Path eye;
            eye.startNewSubPath(cx - 8.0f, cy);
            eye.quadraticTo(cx, cy - 6.0f, cx + 8.0f, cy);
            eye.quadraticTo(cx, cy + 6.0f, cx - 8.0f, cy);
            g.setColour(eyeCol);
            g.strokePath(eye, juce::PathStrokeType(1.5f));
            g.fillEllipse(cx - 2.2f, cy - 2.2f, 4.4f, 4.4f);

            if (m_viewOnlyMode)
            {
                // Universal "view only" mark: a slash through the eye, so the
                // state is unmistakable even if the colour alone is misread.
                g.drawLine(cx - 7.0f, cy + 6.0f, cx + 7.0f, cy - 6.0f, 1.8f);
            }
        }
    }

    void ArrangementViewCore::onEmptySpaceHold()
    {
        // Held still on empty space → arm the marquee (Logic-style
        // hold-to-select). A drag before the hold scrolls instead.
        if (m_viewOnlyMode || m_gestureMoved || ! m_marqueePending)
            return;

        m_holdFired = true;
        m_marqueePending = false;

        m_selection.deselectAll();

        m_marqueeHitGeometry.clear();
        m_marqueeHitGeometry.reserve(m_clipRenderers.size());
        for (const auto& renderer : m_clipRenderers)
            if (renderer != nullptr)
                m_marqueeHitGeometry.emplace_back(renderer->getClipId(), renderer->getBounds());

        m_rubberBand.startDrag(m_gestureDownPos);
        if (onEngineClipSelectionCleared)
            onEngineClipSelectionCleared();
    }

    void ArrangementViewCore::timelineDisplayFrame(double seconds)
    {
        if (m_touchNavigationArmed)
        {
            const double frames = m_previousTouchFrame > 0.0 && seconds > m_previousTouchFrame
                ? juce::jlimit(0.06, 3.0, (seconds - m_previousTouchFrame) * 60.0) : 1.0;
            m_previousTouchFrame = seconds;
            if (!applyTouchPanInertia(frames))
                stopTouchNavigation();
        }
        presentPendingZoom();
       #if JUCE_ANDROID && defined(JUCE_APEX_OPAQUE_IMAGE_BLIT)
        if (onDisplayFrame && juce::isApexAndroidFramePacingEnabled())
            onDisplayFrame();
       #if defined(APEX_ANDROID_UI_BENCHMARK) && APEX_ANDROID_UI_BENCHMARK
        if (!m_touchNavigationArmed && !m_pendingZoom && juce::isApexViewportPreparationEnabled())
            if (auto* cache = dynamic_cast<ViewportPaintCache*>(getCachedComponentImage()))
                cache->prepareOutsideViewport();
       #endif
       #endif
    }

    void ArrangementViewCore::stopTouchNavigation() noexcept
    {
        m_pan.reset();
        m_panFinger = -1;
        m_touchScrollActive = m_smoothedTouchValid = m_twoFingerGestureActive = false;
        m_touchNavigationArmed = false;
        m_previousTouchFrame = 0.0;
    }

    void ArrangementViewCore::AutomationNavigation::mouseDown(const juce::MouseEvent& e)
    {
        // The child consumes the original event. Arm the existing viewport
        // controller only for unclaimed fingers, never a second gesture.
        if (e.source.isPen() || owner.pencilOwnsArrangement())
        {
            owner.stopTouchMomentumOnClipPress();
            return;
        }
        if (!e.source.isTouch() || owner.beginClipPinch()) return;
        if (auto* lane = dynamic_cast<DAW::AutomationLaneComponent*>(e.originalComponent))
            if (lane->ownsTouchEdit()) return;
        owner.cancelBackgroundHold();
        owner.beginTouchPanGesture(e);
    }

    bool ArrangementViewCore::pencilOwnsArrangement() const
    {
        if (laneStack && laneStack->isVisible())
            for (const auto& row : laneStack->rows)
                if ((row->beats && row->beats->ownsPencilEdit()) ||
                    (row->samples && row->samples->ownsPencilEdit())) return true;
        for (const auto& entry : m_automationContainers)
            if (entry.second->isVisible() && entry.second->ownsPencilEdit()) return true;
        for (const auto& entry : m_recordedLanes)
            if (entry.second->isVisible() && entry.second->ownsPencilEdit()) return true;
        return false;
    }

    bool ArrangementViewCore::applyTouchPanInertia(double frames)
    {
        // A resting palm cannot change the time/value origin or turn a
        // Pencil stroke into a pinch. Finger-only gestures still navigate.
        if (pencilOwnsArrangement())
        {
            cancelBackgroundHold();
            m_holdActive = m_holdDragging = false;
            return false;
        }
        auto* viewport = findParentComponentOfClass<juce::Viewport>();
        if (viewport == nullptr || !isShowing() || !isEnabled())
            return false;

        // Sample all contacts together at display time so a hardware event
        // containing both fingers yields one coherent pinch.
        int touchCount = 0;
        int gestureAreaFingerCount = 0;
        int firstFinger = -1, pinchFingerA = -1, pinchFingerB = -1;
        bool ownsDirectGesture = false;
        DAW::AutomationLaneComponent* editingLane = nullptr;
        juce::Point<float> firstTouch, secondTouch;
        juce::Point<float> firstGestureFinger, secondGestureFinger;
        // Capture the VALUE, not a pointer: getMouseSources() returns the array
        // by value, so a pointer into it dangles after the loop and reading the
        // down time from freed memory produced random stops and reversals
        // mid-swipe.
        juce::Time firstTouchDownTime;
        for (auto& source : juce::Desktop::getInstance().getMouseSources())
        {
            if (! source.isDragging()
                || source.getType() != juce::MouseInputSource::InputSourceType::touch)
                continue;

            // A fader, plug-in or popover must own its own fingers. The old
            // desktop-global scan counted touches anywhere on the app and
            // could unexpectedly pan/zoom the arrangement during mixing.
            auto* hit = source.getComponentUnderMouse();
            if (hit == nullptr || (hit != this && ! isParentOf(hit)))
                continue;
            // A captured pointer remains ours when the finger leaves the
            // viewport. Crossing its boundary is neither UP nor a new pinch.

            // Two fingers claim navigation even if one initially landed on a
            // selected region or an edit handle. Capture *all* arrangement
            // fingers separately so the wheel/pinch is not lost when one of
            // the two is on a region; the edit is cancelled below.
            if (gestureAreaFingerCount == 0)
            {
                firstGestureFinger = source.getScreenPosition();
                pinchFingerA = source.getIndex();
            }
            else if (gestureAreaFingerCount == 1)
            {
                secondGestureFinger = source.getScreenPosition();
                pinchFingerB = source.getIndex();
            }
            ++gestureAreaFingerCount;

            // The pinned ruler and automation handles process their own
            // movement. Count their contacts for pinch, never for a second
            // simultaneous one-finger viewport scroll or long press.
            if (hit == &m_ruler)
            {
                ownsDirectGesture = true;
                continue;
            }
            if (auto* lane = dynamic_cast<DAW::AutomationLaneComponent*>(hit))
            {
                if (lane->ownsTouchEdit())
                {
                    editingLane = lane;
                    ownsDirectGesture = true;
                    continue;
                }
            }

            // Only a clip which explicitly delegates a drag may pan.
            // Selected region moves and trim/fade handles own their finger.
            auto* owningClip = dynamic_cast<ClipRenderCore*>(hit);
            for (auto* ancestor = hit->getParentComponent();
                 owningClip == nullptr && ancestor != nullptr && ancestor != this;
                 ancestor = ancestor->getParentComponent())
                owningClip = dynamic_cast<ClipRenderCore*>(ancestor);
            if (owningClip != nullptr
                && !owningClip->delegatesTouchPan())
                continue;

            if (touchCount == 0)
            {
                firstFinger = source.getIndex();
                firstTouch = source.getScreenPosition();
                firstTouchDownTime = source.getLastMouseDownTime();
            }
            else if (touchCount == 1)
            {
                secondTouch = source.getScreenPosition();
            }
            ++touchCount;
        }

        if (ownsDirectGesture && gestureAreaFingerCount == 1)
        {
            m_touchScrollActive = m_smoothedTouchValid = m_twoFingerGestureActive = false;
            m_holdActive = m_holdDragging = false;
            m_pan.reset();
            return false;
        }
        if (gestureAreaFingerCount >= 2)
        {
            m_ruler.cancelForPinch();
            if (editingLane != nullptr) editingLane->cancelForPinch();
            touchCount = 2;
            firstTouch = firstGestureFinger;
            secondTouch = secondGestureFinger;
        }

        if (touchCount >= 2)
        {
            if (m_rubberBand.isVisible())
                m_rubberBand.endDrag();
            m_marqueePending = false;
            // A second finger changes the gesture owner from region editing
            // to navigation. Discard the uncommitted move rather than
            // allowing viewport pinch + clip drag in the same transaction.
            if (m_drag.pending || m_drag.active)
                cancelClipDragForTouchNavigation();

            // Two fingers share a single navigation owner. Switching from one
            // finger to two must cancel its hold/fling, never inherit its anchor.
            m_touchScrollActive = false;
            m_smoothedTouchValid = false;
            m_holdActive = false;
            m_holdDragging = false;
            m_pan.reset();

            const auto a = viewport->getLocalPoint(nullptr, firstTouch);
            const auto b = viewport->getLocalPoint(nullptr, secondTouch);
            const TimelineZoomController::Point centre{ (a.x + b.x) * 0.5, (a.y + b.y) * 0.5 };
            const TimelineZoomController::Point distance{ b.x - a.x, b.y - a.y };
            if (!m_twoFingerGestureActive || pinchFingerA != m_pinchFingerA || pinchFingerB != m_pinchFingerB)
            {
                m_pinchFingerA = pinchFingerA;
                m_pinchFingerB = pinchFingerB;
                cancelOutstandingClipEdits(true);
                m_twoFingerGestureActive = true;
                m_zoomPinch.begin(centre, distance);
                return true;
            }

            const auto scroll = viewport->getViewPosition();
            queueZoom(m_zoomPinch.move(m_zoom, { (double)scroll.x, (double)scroll.y },
                                       zoomLanes(), centre, distance, requestedZoom()), false);
            return true;
        }

        // A remaining contact gets its own pan origin.
        m_twoFingerGestureActive = false;

        // A completed swipe and an edit must never share a release.
        if (touchCount == 0 && m_touchScrollActive)
            endTouchPanGesture();

        if (touchCount == 1)
        {
            // Selected clip drag owns this finger. Do not let stale kinetic
            // frames keep moving the viewport under a region in flight.
            if (m_drag.pending || m_drag.active)
            {
                m_touchScrollActive = false;
                m_pan.reset();
                m_smoothedTouchValid = false;

                return false;
            }
            // One finger pans the timeline — anchored, with a 6 px slop so a
            // small nudge does not register, and the release velocity tracked
            // for the iOS momentum.
            // Use one continuous filter for both axes on Android. A
            // threshold bypass can alternate a stationary frame and a jump
            // during a slow, steady drag.
            // Invalidate the filter BEFORE reading a replacement finger.
            if (firstFinger != m_panFinger || firstTouchDownTime != m_gestureTouchDownTime)
                m_touchScrollActive = m_smoothedTouchValid = false;
            const auto localRaw = firstTouch; // screen-space; never shifts as the viewport pans
            if (! m_smoothedTouchValid)
            {
                m_smoothedTouchPos   = localRaw;
                m_smoothedTouchValid = true;
            }
            else
            {
                double filterFrames = frames;
               #if JUCE_ANDROID
                bool legacyHorizontalFilter = false;
                #if defined(APEX_ANDROID_UI_BENCHMARK) && APEX_ANDROID_UI_BENCHMARK
                legacyHorizontalFilter = juce::isApexLegacyHorizontalFilterEnabled();
                // Replay consecutive 60 Hz input samples independently of
                // the emulator's rendering cadence.
                if (juce::isApexSlowPanReplayEnabled())
                    filterFrames = 1.0;
                #endif
               #else
                constexpr bool legacyHorizontalFilter = false;
               #endif
                const auto retained = static_cast<float>(std::pow(0.6, filterFrames));
                m_smoothedTouchPos.x = legacyHorizontalFilter
                    ? TouchNavigationMath::followHorizontalPan(m_smoothedTouchPos.x, localRaw.x, retained)
                    : TouchNavigationMath::smoothTouchPan(m_smoothedTouchPos.x, localRaw.x, retained);
                m_smoothedTouchPos.y = TouchNavigationMath::smoothTouchPan(
                    m_smoothedTouchPos.y, localRaw.y, retained);
            }
            // Keep slow movements smooth, but never trail a fast finger by
            // more than a few logical pixels. This also bounds the UP correction.
            m_smoothedTouchPos.x = juce::jlimit(localRaw.x - 3.f, localRaw.x + 3.f, m_smoothedTouchPos.x);
            m_smoothedTouchPos.y = juce::jlimit(localRaw.y - 3.f, localRaw.y + 3.f, m_smoothedTouchPos.y);
            const auto posScreen = m_smoothedTouchPos.roundToInt();
            const auto local = getLocalPoint(nullptr, posScreen).toFloat();

            if (!m_touchScrollActive)
            {
                // After a pinch, establish a fresh origin at the remaining
                // finger. A resumed pan can never arm a stationary hold.
                m_touchScrollActive = true;
                m_panFinger = firstFinger;
                m_gestureTouchDownTime = firstTouchDownTime;
                m_holdActive = m_holdDragging = false;
                m_pan.begin({posScreen.x, posScreen.y}, {viewport->getViewPositionX(), viewport->getViewPositionY()},
                            juce::Time::getMillisecondCounterHiRes());
                return true;
            }

            // Fast touch menu: a still finger for 320 ms arms the marquee under
            // it. Release at that point = right click; move = marquee.
            const auto finger = localRaw.roundToInt();
            if (!m_pan.moved({finger.x, finger.y}))
            {
                if (m_menuFinger == firstFinger && !m_holdActive
                    && juce::Time::getMillisecondCounterHiRes() - m_holdStartMs >= 320.0)
                {
                    m_holdActive   = true;
                    m_holdLocalPos = local;
                }

                return true;
            }

            cancelBackgroundHold();

            // Hold + drag = marquee (the hold armed it).
            if (m_holdActive && ! m_holdDragging)
            {
                m_holdDragging = true;
                m_selection.deselectAll();
                m_marqueeHitGeometry.clear();
                m_marqueeHitGeometry.reserve(m_clipRenderers.size());
                for (const auto& renderer : m_clipRenderers)
                    if (renderer != nullptr)
                        m_marqueeHitGeometry.emplace_back(renderer->getClipId(), renderer->getBounds());
                m_rubberBand.startDrag(m_holdLocalPos.toInt());
                if (onEngineClipSelectionCleared)
                    onEngineClipSelectionCleared();
            }

            if (m_holdDragging)
            {
                if (m_rubberBand.isVisible())
                    m_rubberBand.updateDrag(local.toInt());
                return true;
            }

            sampleTouchPan(*viewport, posScreen);
           #if JUCE_ANDROID && defined(APEX_ANDROID_UI_BENCHMARK) && APEX_ANDROID_UI_BENCHMARK
            if (juce::isApexSlowPanReplayEnabled())
                juce::recordApexTouchPanForBenchmark(localRaw, viewport->getViewPosition());
           #endif

            return true;
        }

        const auto& desktop = juce::Desktop::getInstance();
        if (!m_pan.coasting() || desktop.getNumDraggingMouseSources() > 0) return false;
        const auto before = viewport->getViewPosition();
        const auto next = m_pan.advance({before.x, before.y},
            {juce::jmax(0, getWidth() - viewport->getViewWidth()),
             juce::jmax(0, getHeight() - viewport->getViewHeight())},
            juce::Time::getMillisecondCounterHiRes(),
            desktop.getMouseButtonClickCounter(), desktop.getMouseWheelMoveCounter());
        if (TouchNavigationMath::touchPanChangesViewport(before.x, before.y, next.x, next.y))
            viewport->setViewPosition(next.x, next.y);
        return m_pan.coasting();
    }

    void ArrangementViewCore::sampleTouchPan(juce::Viewport& viewport, juce::Point<int> screen)
    {
        const auto next = m_pan.target({screen.x, screen.y},
            {juce::jmax(0, getWidth() - viewport.getViewWidth()),
             juce::jmax(0, getHeight() - viewport.getViewHeight())});
        if (TouchNavigationMath::touchPanChangesViewport(viewport.getViewPositionX(), viewport.getViewPositionY(), next.x, next.y))
            viewport.setViewPosition(next.x, next.y);
        m_pan.sample({viewport.getViewPositionX(), viewport.getViewPositionY()}, juce::Time::getMillisecondCounterHiRes());
    }

    bool ArrangementViewCore::stopTouchMomentumOnClipPress() noexcept
    {
        const bool brake = m_ruler.stopCoasting() || m_pan.coasting();
        cancelBackgroundHold();
        // Stop the previous fling as soon as a region takes a new finger.
        // Simply selecting a clip must not reuse a stale viewport anchor or
        // keep moving after finger-up (the reported timeline-flying bug).
        ++m_touchGestureEpoch;
        stopTouchNavigation();
        m_holdActive = m_holdDragging = false;
        return brake;
    }

    void ArrangementViewCore::beginTouchPanGesture(const juce::MouseEvent& e, bool brakeOnly)
    {
        auto* viewport = findParentComponentOfClass<juce::Viewport>();
        if (!viewport || !e.source.isTouch() || pencilOwnsArrangement()) return;
        const auto down = e.getScreenPosition();
        m_panFinger = e.source.getIndex();
        m_gestureTouchDownTime = e.source.getLastMouseDownTime();
        m_smoothedTouchPos = down.toFloat();
        m_smoothedTouchValid = m_touchScrollActive = m_touchNavigationArmed = true;
        m_holdActive = m_holdDragging = false;
        m_holdStartMs = juce::Time::getMillisecondCounterHiRes();
        m_pan.begin({down.x, down.y}, {viewport->getViewPositionX(), viewport->getViewPositionY()}, m_holdStartMs, brakeOnly);
    }

    bool ArrangementViewCore::finishDelegatedTouchPan(const juce::MouseEvent& e)
    {
        if (!m_touchScrollActive || m_panFinger != e.source.getIndex())
            return false;
        const auto p = e.getScreenPosition();
        const bool tap = m_pan.mayTap({p.x, p.y});
        endTouchPanGesture(&e);
        return tap;
    }

    void ArrangementViewCore::endTouchPanGesture(const juce::MouseEvent* release)
    {
        m_touchScrollActive = m_smoothedTouchValid = false;
        m_panFinger = -1;
        if (m_holdActive || m_holdDragging)
            m_pan.reset();
        else if (release != nullptr)
        {
            const auto p = release->getScreenPosition();
            if (m_pan.moved({p.x, p.y}))
                if (auto* viewport = findParentComponentOfClass<juce::Viewport>())
                    sampleTouchPan(*viewport, p);
        }
        m_holdActive = m_holdDragging = false;
        const auto& desktop = juce::Desktop::getInstance();
        m_pan.release(juce::Time::getMillisecondCounterHiRes(),
                      desktop.getMouseButtonClickCounter(), desktop.getMouseWheelMoveCounter());
        if (!m_pan.coasting()) stopTouchNavigation();
    }

    void ArrangementViewCore::applyViewOnlyMode()
    {
        if (m_viewOnlyMode) cancelOutstandingClipEdits();
        // Publish to the global flag FIRST: every clip renderer reads it live,
        // so the guard applies even to renderers not in the local list.
        ClipRenderCore::s_viewOnlyMode.store(m_viewOnlyMode, std::memory_order_relaxed);
        // Free View Mode: the timeline becomes view-only — scroll and zoom keep
        // working, but clips and automation lanes stop receiving mouse events
        // entirely, so nothing can be moved or edited by accident.
        for (auto& renderer : m_clipRenderers)
            if (renderer != nullptr)
                renderer->setInterceptsMouseClicks(! m_viewOnlyMode, false);

        for (auto& [trackId, container] : m_automationContainers)
            if (container != nullptr)
                container->setInterceptsMouseClicks(! m_viewOnlyMode, ! m_viewOnlyMode);
        for (auto& entry : m_recordedLanes)
            entry.second->setEditable(!m_viewOnlyMode);
        layoutLaneStack(true);

        if (m_viewOnlyMode)
        {
            // Entering Free View clears the selection: nothing stays selected
            // (so nothing can look movable) while the timeline is view-only,
            // and no half-state can survive the mode.
            m_selection.deselectAll();
            for (auto& renderer : m_clipRenderers)
                if (renderer != nullptr)
                    renderer->setSelected(false);

            if (onEngineClipSelectionCleared)
                onEngineClipSelectionCleared();

            if (m_rubberBand.isVisible())
                m_rubberBand.endDrag();

            repaint();
        }
    }

    void ArrangementViewCore::drawPhase1VolumeAutomation(juce::Graphics& g)
    {
        if (m_engineTrackManager == nullptr)
            return;

        uint64_t phase1LanesDrawn = 0;


        for (int i = 0; i < m_engineTrackManager->getNumTracks(); ++i)
        {
            auto* track = m_engineTrackManager->getTrack(i);
            if (track == nullptr || !track->isAutomationVisible() || track->isAutomationMuted())
                continue;

            const auto activeParameterId = track->getActiveAutomationParameterId().isNotEmpty()
                ? track->getActiveAutomationParameterId()
                : juce::String(DAW::AutomationLaneCore::trackVolumeParameterId);

            bool hasVisibleCoreLane = false;
            if (m_automationManager != nullptr)
            {
                if (const auto* activeLane = m_automationManager->findLane(track->getID(), activeParameterId))
                    hasVisibleCoreLane = activeLane->isEnabled() && !activeLane->points.empty();
            }

            if (hasVisibleCoreLane)
                continue;
            if (auto it = m_recordedLanes.find(track->getID()); it != m_recordedLanes.end()
                && it->second->isVisible() && it->second->parameter == activeParameterId)
                continue; // the PPQ editor already drew the visible snapshot and gesture preview

            const auto apexId = apexIdForVisibleTarget(track->getID(), activeParameterId);
            if (!hasApexAutomationLane(apexId))
                continue;

            const int masterOffset = (m_engineTrackManager->hasMasterTrack() ? 1 : 0);
            const int trackH = getPhysicalLaneHeight(i + masterOffset);
            if (trackH == 0) continue;
            const float yTop = (float)getLaneTopForIndex(i + masterOffset);
            const float laneHeight = (float)getAutomationLaneVisualHeight(trackH);
            const auto laneBounds = juce::Rectangle<float>(0.0f,
                                                           yTop + (float)trackH - laneHeight - 2.0f,
                                                           (float)getWidth(),
                                                           laneHeight);
            const auto colour = getAutomationLaneColour(activeParameterId, track->getColor());
            const auto laneFillBounds = laneBounds.reduced(2.0f, 0.0f);

            // Draw a stronger foreground lane plate so clips read clearly behind automation
            // whenever automation is visible on the track.
            g.setColour(juce::Colour(0xFF0E111B).withAlpha(0.88f));
            g.fillRoundedRectangle(laneFillBounds, 4.0f);

            g.setColour(colour.withAlpha(0.16f));
            g.fillRoundedRectangle(laneFillBounds, 4.0f);

            g.setColour(colour.withAlpha(0.42f));
            g.drawRoundedRectangle(laneFillBounds, 4.0f, 1.0f);

            g.setColour(juce::Colours::white.withAlpha(0.42f));
            g.setFont(juce::Font(10.0f, juce::Font::plain));
            g.drawText(activeParameterId, laneBounds.reduced(8.0f, 2.0f).toNearestInt(), juce::Justification::topRight, true);

            drawApexAutomationLane(g,
                                   apexId,
                                   laneBounds,
                                   colour,
                                   activeParameterId.endsWith(".bypass") || activeParameterId == "track.mute" || activeParameterId == "track.solo");
            ++phase1LanesDrawn;
        }

        if (TimelinePaintMetrics::active.load(std::memory_order_relaxed))
            TimelinePaintMetrics::automationPhase1LanesDrawn.fetch_add(phase1LanesDrawn);
    }

    void ArrangementViewCore::drawCoreAutomationLane(juce::Graphics& g,
                                                     const DAW::AutomationLaneCore& lane,
                                                     juce::Rectangle<float> laneBounds,
                                                     juce::Colour colour)
    {
        if (lane.points.empty())
            return;

        const double sampleRate = juce::jmax(1.0, m_engineSampleRate);
        juce::Path path;
        bool started = false;
        float firstVisibleY = laneBounds.getCentreY();

        for (size_t i = 0; i < lane.points.size(); ++i)
        {
            const auto& point = lane.points[i];
            const float x = (float)m_zoom.timeToX((double)point.timeSamples / sampleRate);
            const float y = laneBounds.getBottom()
                          - normaliseAutomationValueForDisplay(lane.parameterId, point.value) * laneBounds.getHeight();

            if (x < -20.0f || x > (float)getWidth() + 20.0f)
                continue;

            if (!started)
            {
                path.startNewSubPath(x, y);
                firstVisibleY = y;
                started = true;
            }
            else
            {
                path.lineTo(x, y);
            }

            DAW::drawAutomationPoint(g, x, y, colour);
        }

        if (!started)
            return;

        if (lane.points.size() == 1)
        {
            g.setColour(colour.withAlpha(0.50f));
            g.drawHorizontalLine(juce::roundToInt(firstVisibleY), 0.0f, (float)getWidth());
        }
        else
        {
            g.setColour(colour.withAlpha(0.22f));
            g.strokePath(path, juce::PathStrokeType(5.0f));
            g.setColour(colour.withAlpha(0.95f));
            g.strokePath(path, juce::PathStrokeType(2.0f));
        }
    }

    void ArrangementViewCore::drawApexAutomationLane(juce::Graphics& g,
                                                     apex::automation::ParameterID paramID,
                                                     juce::Rectangle<float> laneBounds,
                                                     juce::Colour colour,
                                                     bool stepped)
    {
        if (paramID == apex::automation::kInvalidParameterID)
            return;

        auto lane = apex::automation::AutomationLaneStore::getInstance().findLane(paramID);
        if (lane == nullptr)
            return;

        auto snap = lane->getSnapshot();
        if (snap == nullptr || snap->empty())
            return;

        // Convert APEX PPQ beats back to seconds for display using the real
        // project tempo, matching the write-side conversion in
        // addOrReplaceApexPoint / syncApexLaneFromCoreLane.
        const double ppqPerSecond = juce::jmax(1.0, m_tempoBpm) / 60.0;
        juce::Path path;
        bool started = false;
        std::vector<juce::Point<float>> visiblePoints;
        visiblePoints.reserve(snap->size());

        for (size_t i = 0; i < snap->size(); ++i)
        {
            const auto& bp = snap->at(i);
            const float x = (float)m_zoom.timeToX(bp.timePPQ / ppqPerSecond);
            if (x < -20.0f || x > (float)getWidth() + 20.0f)
                continue;

            const float y = laneBounds.getBottom() - juce::jlimit(0.0f, 1.0f, bp.normalizedValue) * laneBounds.getHeight();
            if (!started)
            {
                path.startNewSubPath(x, y);
                started = true;
            }
            else if (stepped && i > 0)
            {
                const auto& prev = snap->at(i - 1);
                const float prevY = laneBounds.getBottom() - juce::jlimit(0.0f, 1.0f, prev.normalizedValue) * laneBounds.getHeight();
                path.lineTo(x, prevY);
                path.lineTo(x, y);
            }
            else
            {
                path.lineTo(x, y);
            }

            visiblePoints.emplace_back(x, y);
        }

        if (started)
        {
            g.setColour(colour.withAlpha(0.22f));
            g.strokePath(path, juce::PathStrokeType(5.0f));
            g.setColour(colour.withAlpha(0.95f));
            g.strokePath(path, juce::PathStrokeType(2.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

            for (auto p : visiblePoints)
                DAW::drawAutomationPoint(g, p.x, p.y, colour.brighter(0.35f));
        }
    }

    bool ArrangementViewCore::hasApexAutomationLane(apex::automation::ParameterID paramID) const
    {
        if (paramID == apex::automation::kInvalidParameterID)
            return false;

        auto lane = apex::automation::AutomationLaneStore::getInstance().findLane(paramID);
        if (lane == nullptr)
            return false;

        auto snap = lane->getSnapshot();
        return snap != nullptr && !snap->empty();
    }

    namespace
    {
        constexpr double masterPreviewHz = 25.0;
        constexpr size_t maxMasterPreviewBins = 45000; // 30 minutes

        double previewBinX(int64_t bin, double pixelsPerSecond) noexcept
        {
            return bin / masterPreviewHz * pixelsPerSecond;
        }
    }

    void ArrangementViewCore::recordMasterOutputPreview(
        double seconds, float leftPeak, float rightPeak, bool playing)
    {
       #if JUCE_ANDROID && defined(APEX_ANDROID_UI_BENCHMARK) && APEX_ANDROID_UI_BENCHMARK
        // A/B diagnostic only: never hide master output in normal playback/REC.
        if (juce::isApexAndroidMasterPreviewBenchSuppressed())
            return;
       #endif
        TimelinePaintMetrics::ScopedTimer updateTimer(
            TimelinePaintMetrics::masterPreviewUpdateDurationNs);
        TimelinePaintMetrics::inc(TimelinePaintMetrics::masterPreviewUpdateCalls);
        if (!playing || !std::isfinite(seconds) || seconds < 0.0)
        {
            m_masterPreviewWasPlaying = false;
            return;
        }

        const auto bin = static_cast<int64_t>(std::floor(seconds * masterPreviewHz));
        const bool resetPreview = m_masterPreviewBins.empty() || !m_masterPreviewWasPlaying
            || bin < m_masterPreviewBins.back().timeBin
            || bin - m_masterPreviewBins.back().timeBin > 2500;
        if (resetPreview)
            m_masterPreviewBins.clear();
        m_masterPreviewWasPlaying = true;

        const float l = std::isfinite(leftPeak) ? juce::jlimit(0.0f, 8.0f, leftPeak) : 0.0f;
        const float r = std::isfinite(rightPeak) ? juce::jlimit(0.0f, 8.0f, rightPeak) : 0.0f;
        bool binChanged = true;
        std::optional<int64_t> expiredBin;
        if (!m_masterPreviewBins.empty() && m_masterPreviewBins.back().timeBin == bin)
        {
            auto& latest = m_masterPreviewBins.back();
            binChanged = l > latest.left || r > latest.right;
            latest.left = juce::jmax(latest.left, l);
            latest.right = juce::jmax(latest.right, r);
        }
        else
        {
            m_masterPreviewBins.push_back({ bin, l, r });
            if (m_masterPreviewBins.size() > maxMasterPreviewBins)
            {
                expiredBin = m_masterPreviewBins.front().timeBin;
                m_masterPreviewBins.pop_front();
            }
        }

        const auto visible = getViewportVisibleBounds().withTrimmedTop(arrangementContentTop());
        auto damage = visible;
       #if JUCE_ANDROID && defined(JUCE_APEX_OPAQUE_IMAGE_BLIT)
        if (getCachedComponentImage() != nullptr)
            damage = damage.withX(0).withWidth(getWidth());
       #endif
        const auto pps = m_zoom.getPixelsPerSecond();
        const int x = static_cast<int>(std::floor(previewBinX(bin, pps)));
        const auto masterLane = damage.withY(getLaneTopForIndex(0))
            .withHeight(getPhysicalLaneHeight(0)).getIntersection(damage);
        const auto repaintMaster = [this, visible](juce::Rectangle<int> dirty)
        {
            if (dirty.isEmpty())
                return;
            repaint(dirty);
            dirty = dirty.getIntersection(visible);
            if (dirty.isEmpty())
                return;
            TimelinePaintMetrics::inc(TimelinePaintMetrics::masterPreviewRepaintCalls);
            TimelinePaintMetrics::inc(TimelinePaintMetrics::masterPreviewDirtyPixels,
                static_cast<uint64_t>(dirty.getWidth()) * dirty.getHeight());
        };

        // A new pass removes the previous meter history. During a pass only
        // the columns where a peak changed or expired need repainting.
        if (resetPreview)
            repaintMaster(masterLane);
        else if (!masterLane.isEmpty())
        {
            if (binChanged)
                repaintMaster(masterLane.getIntersection({ x - 1, masterLane.getY(),
                                                           4, masterLane.getHeight() }));
            if (expiredBin)
            {
                const int expiredX = static_cast<int>(std::floor(previewBinX(*expiredBin, pps)));
                repaintMaster(masterLane.getIntersection({ expiredX - 1, masterLane.getY(),
                                                           4, masterLane.getHeight() }));
            }
        }

        if (m_engineTrackManager == nullptr)
            return;

        // Look for a clip only if the track clips or a previously observed
        // marker in this bin may need clearing when it is heard again.
        const bool binHasMarker = std::any_of(m_playbackClippedClipBins.begin(),
            m_playbackClippedClipBins.end(), [bin](const auto& entry)
            { return entry.second.find(bin) != entry.second.end(); });
        const int masterOffset = m_engineTrackManager->hasMasterTrack() ? 1 : 0;
        for (int index = 0; index < m_engineTrackManager->getNumTracks(); ++index)
        {
            auto* track = m_engineTrackManager->getTrack(index);
            if (track == nullptr || track->isMaster())
                continue;

            const float peak = juce::jmax(track->getPeakLevelLeft(), track->getPeakLevelRight());
            const bool clipped = std::isfinite(peak) && peak > 1.0f;
            if (!clipped && !binHasMarker)
                continue;

            const ArrangementClipModel* active = nullptr;
            int owners = 0;
            for (const auto& candidate : m_clipState.allClips())
            {
                if (candidate.trackIndex != index + masterOffset
                    || candidate.muted || candidate.startTime > seconds)
                    continue;
                const double duration = candidate.length
                    * juce::jmax(0.01, static_cast<double>(candidate.timePitch.stretchRatio));
                if (seconds < candidate.startTime + duration)
                {
                    active = &candidate;
                    if (++owners > 1)
                        break;
                }
            }

            if (owners != 1 || active == nullptr)
                continue;
            bool markerChanged = false;
            if (clipped)
            {
                markerChanged = m_playbackClippedClipBins[active->id].insert(bin).second;
            }
            else if (auto it = m_playbackClippedClipBins.find(active->id);
                     it != m_playbackClippedClipBins.end())
            {
                markerChanged = it->second.erase(bin) > 0;
                if (it->second.empty())
                    m_playbackClippedClipBins.erase(it);
            }
            if (markerChanged)
                if (auto* renderer = findClipRendererFor(active->id))
                {
                    const int y = juce::jmax(renderer->getY() + 17, visible.getY());
                    repaint(damage.getIntersection({ x - 1, y, 4, 7 }));
                }
        }
    }

    void ArrangementViewCore::drawReadOnlyMasterPreview(juce::Graphics& g)
    {
       #if JUCE_ANDROID && defined(APEX_ANDROID_UI_BENCHMARK) && APEX_ANDROID_UI_BENCHMARK
        if (juce::isApexAndroidMasterPreviewBenchSuppressed())
            return;
       #endif
        TimelinePaintMetrics::ScopedTimer paintTimer(
            TimelinePaintMetrics::masterPreviewPaintDurationNs);
        TimelinePaintMetrics::inc(TimelinePaintMetrics::masterPreviewPaintCalls);
        if (m_masterPreviewBins.empty() || m_engineTrackManager == nullptr
            || !m_engineTrackManager->hasMasterTrack())
            return;

        const int laneHeight = getPhysicalLaneHeight(0);
        const int laneY = getLaneTopForIndex(0);
        const auto visible = getViewportPaintBounds().withTrimmedTop(arrangementContentTop());
        const auto dirty = visible.withY(laneY).withHeight(laneHeight)
            .getIntersection(visible).getIntersection(g.getClipBounds());
        if (dirty.isEmpty() || laneHeight <= 22)
            return;

        juce::Graphics::ScopedSaveState clipToLane(g);
        if (!g.reduceClipRegion(dirty))
            return;

        const float centre = laneY + laneHeight * 0.5f;
        const float half = laneHeight * 0.5f - 11.0f;
        const float top = centre - half;
        const double pps = m_zoom.getPixelsPerSecond();
        const auto teal = juce::Colour(0xFF5DDAD0);
        const auto waveform = teal.withAlpha(0.76f);
        const auto clipping = juce::Colour(0xFFFF3B30);
        g.setColour(teal.withAlpha(0.28f));
        g.drawHorizontalLine(static_cast<int>(centre),
                             static_cast<float>(dirty.getX()), static_cast<float>(dirty.getRight()));
        g.setColour(waveform);

        const auto firstBin = static_cast<int64_t>(std::floor((dirty.getX() - 2) / pps * masterPreviewHz));
        const auto first = std::lower_bound(m_masterPreviewBins.begin(),
            m_masterPreviewBins.end(), firstBin,
            [](const MasterPreviewBin& item, int64_t query)
            { return item.timeBin < query; });
        for (auto it = first; it != m_masterPreviewBins.end(); ++it)
        {
            const float x = static_cast<float>(previewBinX(it->timeBin, pps));
            if (x >= dirty.getRight())
                break;
            TimelinePaintMetrics::inc(TimelinePaintMetrics::masterPreviewBinsDrawn);
            const float left = juce::jmin(1.0f, it->left);
            const float right = juce::jmin(1.0f, it->right);
            g.fillRect(x, centre - left * half, 1.5f, left * half);
            g.fillRect(x, centre, 1.5f, right * half);

            if (it->left > 1.0f || it->right > 1.0f)
            {
                g.setColour(clipping);
                g.fillRect(x, top, 2.0f, juce::jmax(3.0f, laneHeight * 0.125f));
                g.setColour(waveform);
            }
        }
    }

    void ArrangementViewCore::paintOverChildren(juce::Graphics& g)
    {
        const bool metricsActive = TimelinePaintMetrics::active.load(std::memory_order_relaxed);
        if (metricsActive)
            TimelinePaintMetrics::paintOverChildrenCount.fetch_add(1);
        TimelinePaintMetrics::ScopedTimer paintChildrenTimer(TimelinePaintMetrics::paintChildrenDurationNs);

        // The optional master lane only displays automation.

        // Playback clipping history comes from channel meters when a single
        // clip owns the playing track. Draw only ticks in the dirty area.
        if (!m_playbackClippedClipBins.empty())
        {
            const auto visible = getViewportPaintBounds().withTrimmedTop(arrangementContentTop());
            const auto dirty = visible.getIntersection(g.getClipBounds());
            if (!dirty.isEmpty())
            {
                const auto pps = m_zoom.getPixelsPerSecond();
                const auto firstBin = static_cast<int64_t>(
                    std::floor((dirty.getX() - 2) / pps * masterPreviewHz));
                const auto lastBin = static_cast<int64_t>(
                    std::ceil(dirty.getRight() / pps * masterPreviewHz));
                g.setColour(juce::Colour(0xFFFF3B30));
                for (const auto& entry : m_playbackClippedClipBins)
                {
                    const auto* renderer = findClipRendererFor(entry.first);
                    if (renderer == nullptr)
                        continue;
                    const auto bounds = renderer->getBounds();
                    const int top = juce::jmax(bounds.getY() + 17, visible.getY());
                    if (top >= bounds.getBottom() || top >= dirty.getBottom()
                        || top + 6 <= dirty.getY() || !bounds.intersects(dirty.expanded(2, 0)))
                        continue;
                    for (auto it = entry.second.lower_bound(firstBin);
                         it != entry.second.end() && *it <= lastBin; ++it)
                    {
                        const float x = static_cast<float>(previewBinX(*it, pps));
                        if (x >= bounds.getX() && x < bounds.getRight())
                            g.fillRect(x, static_cast<float>(top), 2.0f, 6.0f);
                    }
                }
            }
        }

        // Automation lanes drawn here so they always appear above clip components
        drawPhase1VolumeAutomation(g);

        if (m_drag.active)
            drawGhost(g);

       #if JUCE_ANDROID && defined(JUCE_APEX_OPAQUE_IMAGE_BLIT)
        if (m_paintingViewportBackground)
            return;
       #endif
        paintTimelineForeground(g);
    }

    void ArrangementViewCore::paintTimelineForeground(juce::Graphics& g)
    {
        const int x = timeToScreenX(m_playheadTimeSeconds);
        if (x >= 0 && x <= getWidth())
        {
            const auto accent = juce::Colour(0xFFFF1678);
            const int top = m_ruler.getBottom();

            if (!::DAW::graphics::reduced())
            {
                g.setColour(accent.withAlpha(0.24f));
                g.fillRect(x - 2, top, 5, juce::jmax(0, getHeight() - top));
            }
            g.setColour(accent);
            g.drawVerticalLine(x, (float)top, (float)getHeight());
        }

        // Full-value trim/fade feedback lives in the PINNED RULER, never
        // inside a clip: the waveform remains completely unobstructed, even
        // during a multi-clip left/right edge gesture.
        // Clip edit values moved to the left-hand TRACKS header above MASTER.
        // The ruler remains uncluttered and only shows background job status.
        const juce::String rulerEditReadout = m_voiceCleanerStatus;
        if (rulerEditReadout.isNotEmpty())
        {
            const auto rulerBounds = m_ruler.getBounds();
            if (rulerBounds.getWidth() >= 90)
            {
                const juce::Font font("Consolas", 11.f, juce::Font::plain);
                g.setFont(font);
                const int maxWidth = juce::jmax(36, rulerBounds.getWidth() - 16);
                const int width = juce::jmin(maxWidth,
                    g.getCurrentFont().getStringWidth(rulerEditReadout) + 20);
                const juce::Rectangle<int> pill(
                    rulerBounds.getRight() - width - 8, rulerBounds.getY() + 5,
                    width, juce::jmin(22, rulerBounds.getHeight() - 8));
                g.setColour(juce::Colour(0xFF070B16).withAlpha(0.96f));
                g.fillRoundedRectangle(pill.toFloat(), 4.0f);
                g.setColour(juce::Colour(0xFF419BFF));
                g.drawRoundedRectangle(pill.toFloat().reduced(0.5f), 4.0f, 1.0f);
                g.setColour(juce::Colours::white);
                g.drawFittedText(rulerEditReadout, pill.reduced(9, 1),
                                 juce::Justification::centred, 1, 0.8f);
            }
        }

        // The opaque HeaderClipGuard child covers the header, so the lock
        // button must be drawn here (above all children) to be visible.
        drawLockButton(g);

        if (m_arrangementDebugPanelVisible && m_arrangementDebugPanel != nullptr)
            m_arrangementDebugPanel->toFront(false);
    }

    void ArrangementViewCore::resized()
    {
        if (m_applyingZoom)
            return;
        updatePinnedViewportControls();
        updateClipRendererVisibility();
        updateAutomationLayout();
    }

    TimelineZoomController::Lanes ArrangementViewCore::zoomLanes() const noexcept
    {
        return { arrangementContentTop(), m_zoom.getTrackHeightPx(),
                 getInlineExpandedLaneIndex(), m_inlinePlaylistExtraPixels, &m_laneOffsets };
    }

    TimelineZoomController::Scale ArrangementViewCore::requestedZoom() const noexcept
    {
        return m_pendingZoom ? m_pendingZoom->scale : m_zoom.scale();
    }

    TimelineZoomController::Point ArrangementViewCore::zoomFocus(const juce::MouseEvent& event) const
    {
        if (auto* viewport = findParentComponentOfClass<juce::Viewport>())
        {
            const auto p = event.getEventRelativeTo(viewport).position;
            return { p.x, p.y };
        }
        return {};
    }

    void ArrangementViewCore::zoomTo(TimelineZoomController::Scale scale,
                                      TimelineZoomController::Point focus, bool nextFrame)
    {
        const auto viewport = findParentComponentOfClass<juce::Viewport>();
        const auto actual = viewport ? viewport->getViewPosition() : juce::Point<int>();
        scale = TimelineZoomController::clamp(scale, requestedZoom());
        const auto anchor = TimelineZoomController::capture(m_zoom.scale(),
            m_zoom.origin({ (double)actual.x, (double)actual.y }), focus, zoomLanes());
        queueZoom({ scale, anchor, focus,
                    scale.pixelsPerSecond != m_zoom.getPixelsPerSecond(),
                    TimelineZoomController::displayHeight(scale.laneHeight) != m_zoom.getTrackHeightPx() },
                  nextFrame);
    }

    void ArrangementViewCore::zoomStep(bool vertical, bool in)
    {
        const auto viewport = findParentComponentOfClass<juce::Viewport>();
        auto scale = requestedZoom();
        const double factor = vertical ? 1.15 : 1.25;
        (vertical ? scale.laneHeight : scale.pixelsPerSecond) *= in ? factor : 1.0 / factor;
        zoomTo(scale, { viewport ? viewport->getViewWidth() * 0.5 : 0.0,
                        viewport ? viewport->getViewHeight() * 0.5 : 0.0 });
    }

    void ArrangementViewCore::zoomScrollbar(bool vertical, bool startEdge, double ratio,
                                             TimelineZoomController::Scale reference,
                                             TimelineZoomController::Point origin)
    {
        const auto viewport = findParentComponentOfClass<juce::Viewport>();
        if (!viewport || !std::isfinite(ratio) || ratio <= 0.0)
            return;
        auto target = requestedZoom();
        (vertical ? target.laneHeight : target.pixelsPerSecond)
            = ratio * (vertical ? reference.laneHeight : reference.pixelsPerSecond);
        const TimelineZoomController::Point focus{
            !vertical && startEdge ? (double)viewport->getViewWidth() : 0.0,
             vertical && startEdge ? (double)viewport->getViewHeight() : 0.0
        };
        auto lanes = zoomLanes();
        const int takeCount = lanes.takePixels / DAW::TrackPlaylistInlineLayoutCore::takeHeightForTrackHeight(lanes.heightAt(lanes.expandedLane));
        reference = TimelineZoomController::clamp(reference, m_zoom.scale());
        lanes.trackHeight = TimelineZoomController::displayHeight(reference.laneHeight);
        std::vector<int> referenceOffsets;
        if (lanes.trackHeight != m_zoom.getTrackHeightPx() && !m_laneOffsets.empty())
        {
            buildLaneOffsets(lanes.trackHeight, referenceOffsets);
            lanes.offsets = &referenceOffsets;
        }
        lanes.takePixels = takeCount * DAW::TrackPlaylistInlineLayoutCore::takeHeightForTrackHeight(
            lanes.heightAt(lanes.expandedLane));
        queueZoom({ TimelineZoomController::clamp(target, requestedZoom()),
                    TimelineZoomController::capture(reference, origin, focus, lanes),
                    focus, !vertical, vertical }, false);
    }

    void ArrangementViewCore::queueZoom(TimelineZoomController::Request request, bool nextFrame)
    {
        if (m_applyingZoom || !std::isfinite(request.focus.x) || !std::isfinite(request.focus.y))
            return;

        m_pendingZoom = request;
        if (!nextFrame || getPeer() == nullptr || !isShowing())
            presentPendingZoom();
    }

    void ArrangementViewCore::presentPendingZoom()
    {
        if (!m_pendingZoom || m_applyingZoom)
            return;

        TimelinePaintMetrics::ScopedTimer zoomTimer(TimelinePaintMetrics::viewportZoomDurationNs);
        auto request = *m_pendingZoom;
        m_pendingZoom.reset();
        if (m_drag.active || m_drag.pending || m_rubberBand.isVisible())
            return;

        const auto viewport = findParentComponentOfClass<juce::Viewport>();
        const auto start = viewport ? viewport->getViewPosition() : juce::Point<int>();
        const auto exactStart = m_zoom.origin({ (double)start.x, (double)start.y });
        const auto oldHeight = m_zoom.getTrackHeightPx();
        const auto oldScale = m_zoom.getPixelsPerSecond();
        m_zoom.apply(request.scale);
        request.scale = m_zoom.scale();
        const bool heightChanged = oldHeight != m_zoom.getTrackHeightPx();
        if (heightChanged)
        {
            // A deliberate vertical zoom of the whole timeline restores a
            // common row height. Horizontal zoom and layout never clear edits.
            m_trackHeights.globalHeightZoom(hasMultipleSelectedTracks && hasMultipleSelectedTracks());
            refreshTrackHeights();
        }
        const bool scaleChanged = heightChanged || oldScale != m_zoom.getPixelsPerSecond();
        if (!scaleChanged && !request.projectX && !request.projectY)
            return;

        auto exact = exactStart;
        auto projected = start;
        {
            const juce::ScopedValueSetter<bool> transaction(m_applyingZoom, true);
            if (scaleChanged && onZoomLayout)
                onZoomLayout(heightChanged);
            if (viewport != nullptr)
            {
                exact = TimelineZoomController::projectOrigin(request, zoomLanes(), exactStart,
                    { (double)(getWidth() - viewport->getViewWidth()),
                      (double)(getHeight() - viewport->getViewHeight()) });
                projected = { juce::roundToInt(exact.x), juce::roundToInt(exact.y) };
                if (projected != viewport->getViewPosition())
                    viewport->setViewPosition(projected);
            }
        }

        const auto actual = viewport ? viewport->getViewPosition() : juce::Point<int>();
        m_zoom.remember(exact, { (double)projected.x, (double)projected.y },
                       { (double)actual.x, (double)actual.y });
        if (scaleChanged)
        {
            TimelinePaintMetrics::inc(TimelinePaintMetrics::arrangementZoomUpdates);
            m_viewportScrollX = actual.x;
            m_viewportScrollY = actual.y;
            updatePinnedViewportControls(heightChanged || actual.y != start.y);
            m_ruler.setScrollOffsetX(actual.x);
            updateClipRendererVisibility(heightChanged ? ClipBoundsUpdate::all : ClipBoundsUpdate::time);
            updateAutomationLayout(heightChanged);
           #if JUCE_ANDROID && defined(APEX_ANDROID_UI_BENCHMARK) && APEX_ANDROID_UI_BENCHMARK
            if (viewport != nullptr && m_touchNavigationArmed)
                juce::noteApexTimelineMotion(*viewport);
           #endif
            repaint(getViewportVisibleBounds());
        }
        else
            setViewportScrollOffset(actual.x, actual.y);

        if ((scaleChanged || start != actual) && onZoomPresented)
            onZoomPresented();
    }

    void ArrangementViewCore::setCompactPhoneHeader(bool compact, bool landscape)
    {
        if (m_compactPhoneHeader == compact && m_landscapePhoneHeader == landscape) return;
        m_landscapePhoneHeader = landscape;
        m_compactPhoneHeader = compact;
        updatePinnedViewportControls(true);
        m_clipVisibilityGuard = {};
        updateClipRendererVisibility(ClipBoundsUpdate::all);
        updateAutomationLayout();
        repaint();
    }

    void ArrangementViewCore::updatePinnedViewportControls(bool restack)
    {
        layoutLaneStack(false);
        const auto viewportWidth = [this]() -> int
        {
            if (auto* viewport = findParentComponentOfClass<juce::Viewport>())
                return juce::jmax(1, viewport->getViewWidth());
            return getWidth();
        }();

        int w = getWidth();
        const int toolbarH = DAW::mobile::arrangementToolbarHeight(m_compactPhoneHeader, m_landscapePhoneHeader);
        const int rulerH = DAW::mobile::arrangementRulerHeight(m_compactPhoneHeader, m_landscapePhoneHeader);

        // This is an explicit occlusion boundary for all scrollable content.
        // It moves with the pinned controls in content coordinates, therefore
        // the Viewport presents it at a fixed screen-space top edge.
        m_headerClipGuard.setBounds(m_viewportScrollX, m_viewportScrollY,
                                    viewportWidth, toolbarH + rulerH);
        // The transport owns the rightmost two buttons on a mobile wide deck.
        // The shield and both painted controls use the very same coordinates.
        const auto header = DAW::mobile::arrangementHeader(viewportWidth, toolbarH,
            m_landscapePhoneHeader, DAW::BeatMakingFeaturePolicy::kPianoRollEnabled);
        const auto pinned = [this](DAW::mobile::PanelBounds item) -> juce::Rectangle<int>
        {
            if (item.width <= 0 || item.height <= 0) return {};
            return {m_viewportScrollX + item.x, m_viewportScrollY + item.y, item.width, item.height};
        };
        m_toolbar.setBounds(m_viewportScrollX, m_viewportScrollY, header.stripWidth, toolbarH);
        m_toolbar.setVisible(header.stripWidth > 0 && toolbarH > 0);
        m_lockBtnBounds = pinned(header.lock);
        m_viewOnlyBtnBounds = pinned(header.eye);

        // Shield over the pinned-button cluster: clips scroll underneath it,
        // so without this they swallow the clicks meant for the buttons.
        if (! m_headerButtonShield)
        {
            m_headerButtonShield = std::make_unique<HeaderButtonShield>(*this);
            addAndMakeVisible(*m_headerButtonShield);
        }
        // The hidden Piano Roll must not leave a transparent mouse/touch
        // interception region. Shield only the two active buttons (Free View
        // and Lock), preserving the right-hand arranger interaction area.
        m_headerButtonShield->setBounds(pinned(header.shield));
        m_headerButtonShield->setVisible(header.shield.width > 0);
        if (restack)
        {
            m_headerButtonShield->toFront(false);
            m_pianoRollBtn.toFront(false);
        }

        m_pianoRollBtn.setBounds(pinned(header.piano));
        m_pianoRollBtn.setVisible(header.piano.width > 0);
        m_ruler.setBounds(m_viewportScrollX, m_viewportScrollY + toolbarH, viewportWidth, rulerH);
        m_ghostOverlay.setBounds(getLocalBounds());

        if (m_arrangementDebugPanel != nullptr)
            m_arrangementDebugPanel->setBounds(juce::Rectangle<int>(juce::jmax(20, w - 460), toolbarH + rulerH + 8, 440, juce::jmax(220, getHeight() - (toolbarH + rulerH + 16))));
    }

    void ArrangementViewCore::setViewportScrollOffset(int scrollX, int scrollY)
    {
        if (m_applyingZoom)
            return;
        auto* viewport = findParentComponentOfClass<juce::Viewport>();
       #if JUCE_ANDROID && defined(JUCE_APEX_OPAQUE_IMAGE_BLIT)
        if (viewport != nullptr)
            juce::setApexTimelineViewport(*viewport, arrangementContentTop());
       #endif
        m_zoom.observeScroll({ (double)scrollX, (double)scrollY });
        scrollX = juce::jmax(0, scrollX);
        scrollY = juce::jmax(0, scrollY);

        if (m_viewportScrollX == scrollX && m_viewportScrollY == scrollY)
        {
            // Folding Tracks or resizing the window need not move the scroll
            // origin or change the width of the whole (zoomed) song.
            const int visibleWidth = viewport ? juce::jmax(1, viewport->getViewWidth()) : getWidth();
            if (visibleWidth != m_headerClipGuard.getWidth())
            {
                updatePinnedViewportControls(false);
                updateClipRendererVisibility();
                repaint(m_headerClipGuard.getBounds());
            }
            return;
        }

        const bool verticalMoved = m_viewportScrollY != scrollY;
        const bool horizontalMoved = m_viewportScrollX != scrollX;
        m_viewportScrollX = scrollX;
        m_viewportScrollY = scrollY;
        m_ruler.setScrollOffsetX(scrollX, horizontalMoved);

       #if JUCE_ANDROID && defined(APEX_ANDROID_UI_BENCHMARK) && APEX_ANDROID_UI_BENCHMARK
        if (m_touchNavigationArmed && viewport != nullptr)
            juce::noteApexTimelineMotion(*viewport);
       #endif

        TimelinePaintMetrics::inc(TimelinePaintMetrics::arrangementScrollEvents);
        const juce::ScopedValueSetter<bool> scrollGuard(m_inViewportScroll, true);

        // Scrolling changes only the viewport-relative controls and which
        // existing clip components are eligible to paint.  It is not a
        // structural resize: clip models, bounds, automation layout, and
        // renderer ownership remain unchanged.
        updatePinnedViewportControls(verticalMoved);
        updateClipRendererVisibility();

        // Moving the viewed JUCE component already invalidates the viewport.
        // A detached arranger can still receive an explicit offset in tests.
        if (viewport != nullptr)
            if (viewport->getViewPosition() == juce::Point<int>(scrollX, scrollY))
                return;
        const auto visibleRepaint = getViewportVisibleBounds().getIntersection(getLocalBounds());
        if (!visibleRepaint.isEmpty())
        {
            TimelinePaintMetrics::inc(TimelinePaintMetrics::arrangementScrollPartialRepaints);
            if (TimelinePaintMetrics::active.load(std::memory_order_relaxed))
            {
                const auto area = static_cast<int64_t>(
                    static_cast<uint64_t>(juce::jmax(0, visibleRepaint.getWidth()))
                    * static_cast<uint64_t>(juce::jmax(0, visibleRepaint.getHeight())));
                TimelinePaintMetrics::inc(TimelinePaintMetrics::arrangementScrollDirtyAreaPixels, area);
            }
            repaint(visibleRepaint);
        }
        else
        {
            // Defensive fallback for an invalid/un-sized viewport.  Normal
            // production scrolls have a non-empty intersection and therefore
            // never take this broad invalidation path.
            TimelinePaintMetrics::inc(TimelinePaintMetrics::arrangementScrollFullRepaints);
            repaint();
        }
    }

    void ArrangementViewCore::setSnapMode(SnapMode mode)
    {
        m_snapMode = mode;
        m_toolbar.setSelectedSnapModeIndex(getSnapModeIndex());
        repaint();
    }

    int ArrangementViewCore::getSnapModeIndex() const noexcept
    {
        switch (m_snapMode)
        {
        case SnapMode::ThirtySecond: return 1;
        case SnapMode::Sixteenth:    return 2;
        case SnapMode::Eighth:       return 3;
        case SnapMode::Quarter:      return 4;
        case SnapMode::Half:         return 5;
        case SnapMode::Bar:          return 6;
        case SnapMode::Bar2:         return 7;
        case SnapMode::Bar4:         return 8;
        default:                                          return 0;
        }
    }

    void ArrangementViewCore::setEngineSampleRate(double sr)
    {
        double oldSr = m_engineSampleRate;
        double newSr = juce::jmax(1.0, sr);

        // Only recalculate if the rate actually changed
        if (std::abs(newSr - oldSr) > 0.1)
        {
            DBG("[EngineSync] Sample rate changed: " << oldSr << " -> " << newSr);
            m_engineSampleRate = newSr;
            m_engineSampleRateInitialized = true;

            // If we have engine clips, recalculate their positions/lengths
            // for the new sample rate
            if (m_engineClipManager && oldSr > 0.0)
            {
                const double ratioFactor = newSr / oldSr;
                int clipCount = 0;

                // Iterate all clips and scale their sample-domain positions
                for (const auto& [uuid, engineId] : m_uuidToEngineId)
                {
                    auto* ec = dynamic_cast<DAW::AudioClip*>(m_engineClipManager->getClip(engineId));
                    if (!ec) continue;

                    // Rescale the engine sample positions by the rate ratio
                    auto oldStartPos = ec->getStartPosition();
                    auto oldLength = ec->getLength();
                    auto oldSourceOffset = ec->getSourceOffset();

                    ec->setStartPosition((DAW::SamplePosition)std::llround((double)oldStartPos * ratioFactor));
                    ec->setLength(juce::jmax((DAW::SamplePosition)1,
                                  (DAW::SamplePosition)std::llround((double)oldLength * ratioFactor)));
                    ec->setSourceOffset(juce::jmax((DAW::SamplePosition)0,
                                        (DAW::SamplePosition)std::llround((double)oldSourceOffset * ratioFactor)));
                    clipCount++;
                }

                if (clipCount > 0)
                    DBG("[EngineSync] Recalculated " << clipCount << " clips for new sample rate (factor=" << ratioFactor << ")");
            }
        }
        else
        {
            m_engineSampleRate = newSr;
            m_engineSampleRateInitialized = true;
        }

        // Push the authoritative rate to every consumer that converts
        // seconds<->samples in this view (automation panels, clip renderers).
        if (m_propertiesWindow)
            m_propertiesWindow->setEngineSampleRate (m_engineSampleRate);
        for (auto& renderer : m_clipRenderers)
            if (renderer != nullptr)
                renderer->setEngineSampleRate (m_engineSampleRate);

        // Crossfade ranges are timeline-sample coordinates, so republish the
        // derived plan after any engine-rate conversion.
        refreshAutoCrossfadesForAllTracks();
    }

    void ArrangementViewCore::recalculateEngineClipsForNewSampleRate(double oldSr, double newSr)
    {
        const double ratioFactor = newSr / oldSr;
        int clipCount = 0;

        for (const auto& [uuid, engineId] : m_uuidToEngineId)
        {
            auto* ec = dynamic_cast<DAW::AudioClip*>(m_engineClipManager->getClip(engineId));
            if (!ec) continue;

            auto oldStartPos = ec->getStartPosition();
            auto oldLength = ec->getLength();
            auto oldSourceOffset = ec->getSourceOffset();

            ec->setStartPosition((DAW::SamplePosition)std::llround((double)oldStartPos * ratioFactor));
            ec->setLength(juce::jmax((DAW::SamplePosition)1,
                          (DAW::SamplePosition)std::llround((double)oldLength * ratioFactor)));
            ec->setSourceOffset(juce::jmax((DAW::SamplePosition)0,
                                (DAW::SamplePosition)std::llround((double)oldSourceOffset * ratioFactor)));
            clipCount++;
        }

        if (clipCount > 0)
            DBG("[EngineSync] Recalculated " << clipCount << " clips for sample rate change (factor=" << ratioFactor << ")");
    }

    void ArrangementViewCore::setTempoBpm(double bpm)
    {
        bpm = juce::jmax(1.0, bpm);
        if (m_tempoBpm == bpm)
            return;
        m_tempoBpm = bpm;
        m_ruler.setTempo(bpm);
        if (!m_recordedLanes.empty() || !m_automationContainers.empty()) updateAutomationLayout(false);
       #if JUCE_ANDROID && defined(JUCE_APEX_OPAQUE_IMAGE_BLIT)
        if (getCachedComponentImage() != nullptr)
            repaint(); // Regenerate the body grid at the new tempo.
       #endif
    }

    void ArrangementViewCore::rebuildClipRenderers()
    {
        // Guard against recursive rebuild calls (e.g., from zoom callbacks)
        if (m_rebuildInProgress)
        {
            m_deferredRebuildRequested = true;
            return;
        }

        juce::ScopedValueSetter<bool> guard(m_rebuildInProgress, true);
        rebuildClipRenderersInternal();

        // If another rebuild was requested while we were running, defer it
        if (m_deferredRebuildRequested)
        {
            m_deferredRebuildRequested = false;
            m_rebuildDeferTimer->startTimer(1);  // Defer 1ms to avoid immediate recursion
        }
    }

    void ArrangementViewCore::rebuildClipRenderersInternal()
    {
        TimelinePaintMetrics::inc(TimelinePaintMetrics::arrangementRendererRebuilds);
        std::set<juce::Uuid> liveClipIds;
        for (const auto& clip : m_clipState.allClips())
            liveClipIds.insert(clip.id);

        for (auto it = m_clipRenderers.begin(); it != m_clipRenderers.end();)
        {
            // Use the stable UUID stored in the renderer — never dereference
            // m_model here because removeClip() may have already erased the
            // backing ArrangementClipModel from m_clipState, leaving m_model dangling.
            const auto& rid = (*it)->getClipId();
            if (rid.isNull() || liveClipIds.find(rid) == liveClipIds.end())
            {
                m_rendererByClipId.erase(rid);
                removeChildComponent(it->get());
                it = m_clipRenderers.erase(it);
            }
            else
            {
                ++it;
            }
        }

        if (!m_clipAuditionSoloId.isNull()
            && m_clipState.findClip(m_clipAuditionSoloId) == nullptr)
        {
            m_clipAuditionSoloId = juce::Uuid::null();
            juce::ScopedValueSetter<bool> guard(m_syncingArrangementToEngine, true);
            for (const auto& model : m_clipState.allClips())
                syncClipToEngine(model);
        }
        for (auto& clip : m_clipState.allClips())
            upsertClipRenderer(clip.id);

        updateClipRendererVisibility();

        // Automation containers + pinned toolbar/ruler z-order (the toolbar
        // must stay above clip lanes so the Quick New Track button can never
        // be covered by scrolled content).
        ensureToolbarZOrder();

        updateClipAutomationDim();

        // Queue waveform loads for any clips that need them
        for (auto& clip : m_clipState.allClips())
            if (auto* renderer = findClipRendererFor(clip.id))
                if (renderer->isVisible()
                    && renderer->shouldRenderWaveform()
                    && renderer->getClip() != nullptr
                    && !renderer->getClip()->sourcePath.empty()
                    && renderer->needsWaveformUpdate())
                    m_waveformLoadQueue.push(clip.id);

        // Start waveform loading if queue is not empty
        if (!m_waveformLoadQueue.empty() && m_waveformLoadTimer)
            m_waveformLoadTimer->startTimer(16);  // ~60 FPS
    }

    juce::Rectangle<int> ArrangementViewCore::projectClipBounds(const ArrangementClipModel& clip) const
    {
        const int trackH = getPhysicalLaneHeight(clip.trackIndex);

        int x = timeToScreenX(clip.startTime);
        const int w = juce::jmax(4, timeToScreenX(clip.visualLength()));
        int y = getLaneTopForIndex(clip.trackIndex);
        int h = trackH - 2;

        // Collapsed folder: keep the renderer alive but park it offscreen so
        // expanding the folder restores every clip instantly. laneIndex 0 is
        // the MASTER lane; regular tracks sit at laneIndex = index + offset.
        if (m_engineTrackManager != nullptr && !m_collapsedFolderIds.empty())
        {
            const int masterOffset = m_engineTrackManager->hasMasterTrack() ? 1 : 0;
            if (clip.trackIndex >= masterOffset)
                if (auto* track = m_engineTrackManager->getTrack(clip.trackIndex - masterOffset))
                    if (isTrackHiddenByCollapsedFolder(track))
                    {
                        y = -100000;
                        h = 1;
                    }
        }

        return { x, y, w, h };
    }

    void ArrangementViewCore::upsertClipRenderer(const juce::Uuid& clipId)
    {
        auto* clip = m_clipState.findClip(clipId);
        if (clip == nullptr)
            return;

        DAW::AudioFileManager::CachedAudioHandle cachedAudio;
        bool hasEngineAudioOwner = false;
        if (m_engineAudioFiles != nullptr)
        {
            const auto mapped = m_uuidToEngineId.find(clipId);
            if (mapped != m_uuidToEngineId.end())
            {
                hasEngineAudioOwner = true;
                cachedAudio = m_engineAudioFiles->getCachedAudioSnapshot(mapped->second);
            }
        }

        const auto targetBounds = projectClipBounds(*clip);

        if (auto* renderer = findClipRendererFor(clipId))
        {
            renderer->updateClipData(*clip);
            renderer->setCachedAudioHandle(cachedAudio, !hasEngineAudioOwner);
            if (renderer->getBounds() != targetBounds)
            {
                m_clipVisibilityGuard = {};
                renderer->setBounds(targetBounds);
            }
            renderer->setSelected(m_selection.isSelected(clip->id));
            renderer->setSoloActive(!m_clipAuditionSoloId.isNull()
                && clip->id == m_clipAuditionSoloId);
            renderer->setVisible(shouldShowClipRenderer(*renderer));
            if (renderer->isVisible() && renderer->shouldRenderWaveform()
                && renderer->getClip() != nullptr
                && !renderer->getClip()->sourcePath.empty()
                && renderer->needsWaveformUpdate())
                renderer->refresh();
            renderer->repaint();
            return;
        }

        auto renderer = std::make_unique<ClipRenderCore>(
            const_cast<ArrangementClipModel&>(*clip), m_zoom,
            std::move(cachedAudio), !hasEngineAudioOwner);
        renderer->setEngineSampleRate (m_engineSampleRate);
        renderer->setBounds(targetBounds);
        renderer->setSelected(m_selection.isSelected(clip->id));

        // Wire interactive handle callbacks (fade corners, edge resize, volume btn)
        const juce::Uuid clipUuid = clip->id;
        auto* rendererPtr = renderer.get();

        // Snapshot of the clip when an edit begins — used to build the undo command.
        auto preEdit = std::make_shared<std::vector<ArrangementClipModel>>();

        rendererPtr->onEditBegin = [this, clipUuid, preEdit]()
        {
            preEdit->clear();
            if (auto* c = m_clipState.findClip(clipUuid))
            {
                preEdit->push_back(*c);
                if (m_selection.isSelected(clipUuid))
                {
                    for (const auto& id : m_selection.getSelectedIds())
                    {
                        if (id == clipUuid) continue;
                        if (auto* other = m_clipState.findClip(id))
                            if (!other->locked) preEdit->push_back(*other);
                    }
                }
            }
        };

        rendererPtr->onEditLive = [this, clipUuid, preEdit]()
        {
            // Realtime feedback during drag: refresh model timestamps + engine sync
            // so the playback engine reflects the new length/fade/trim immediately.
            if (auto* c = m_clipState.findClip(clipUuid))
            {
                // The renderer edits its OWN ArrangementClipModel copy (m_clipData)
                // during a fade/trim drag. Adopt that edited copy into the
                // authoritative state model BEFORE syncing. Without this, the stale
                // state would be pushed to the engine and then re-copied back over
                // the renderer by upsertClipRenderer() below — reverting every drag
                // delta so edge resizes and fade handles appear to "do nothing".
                if (auto* renderer = findClipRendererFor(clipUuid))
                    *c = *renderer->getClip();

                c->bumpWaveformVisualVersion();

                // CRITICAL: guard the whole live edit. Both m_clipState.updateClip()
                // (via onClipChanged) and syncClipToEngine() call the engine AudioClip
                // setters (setLength / setSourceOffset / setTimeStretch / ...), and each
                // setter fires Clip::clipPropertyChanged back into
                // ArrangementView::mirrorEngineClipIntoArrangement(). Without the guard
                // that callback re-mirrors STALE engine state over the freshly-dragged
                // model mid-sync — e.g. setLength fires before pushToAudioClip() writes
                // the new sourceEndSample, leaving the model with a short length but the
                // full source window. The waveform then squeezes the whole file into the
                // shrunken box, which looks exactly like a time-stretch, and left-edge
                // trim gets its startTime/sourceOffset clobbered. Suppressing the
                // re-entrant mirror keeps trim behaving as a pure trim.
                {
                    juce::ScopedValueSetter<bool> syncGuard(m_syncingArrangementToEngine, true);
                    m_clipState.updateClip(*c);
                    syncClipToEngine(*c);
                }

                refreshAutoCrossfadesForTrack(c->trackIndex);

                if (auto* editedRenderer = findClipRendererFor(clipUuid))
                {
                    m_activeClipEditInfo = editedRenderer->getEditInfoText();
                    if (m_activeClipEditInfo.isNotEmpty() && preEdit->size() > 1)
                        m_activeClipEditInfo = juce::String((int)preEdit->size())
                            + " CLIPS  |  " + m_activeClipEditInfo;
                    if (onClipEditInfoChanged)
                        onClipEditInfoChanged(m_activeClipEditInfo);
                    repaint(m_ruler.getBounds());
                }

                // Apply the same raw mouse displacement to EVERY clip in the
                // selection, against each clip's own drag-start geometry.
                // Each source has independent trim bounds and source offsets.
                if (preEdit->size() > 1)
                {
                    if (auto* anchor = findClipRendererFor(clipUuid))
                    {
                        const auto kind = anchor->getActiveGroupEditKind();
                        const double dx = anchor->getEditDeltaSeconds();
                        const bool stretch = anchor->isStretchEdgeEdit();
                        if (kind != ClipGroupEditCore::Kind::None)
                        {
                            for (size_t i = 1; i < preEdit->size(); ++i)
                            {
                                const auto& original = (*preEdit)[i];
                                if (auto* other = m_clipState.findClip(original.id))
                                {
                                    if (other->locked) continue;
                                    auto changed = ClipGroupEditCore::apply(original, kind, dx, stretch);
                                    changed.bumpWaveformVisualVersion();
                                    {
                                        juce::ScopedValueSetter<bool> syncGuard(m_syncingArrangementToEngine, true);
                                        m_clipState.updateClip(changed);
                                        syncClipToEngine(changed);
                                    }
                                    refreshAutoCrossfadesForTrack(changed.trackIndex);
                                    upsertClipRenderer(changed.id);
                                }
                            }
                        }
                    }
                }

                // Re-position the renderer so trim/resize visually shrinks the
                // clip box in realtime (matches Pro Tools / Logic / Live behavior).
                upsertClipRenderer(clipUuid);
            }
        };

        rendererPtr->onVolumeButtonClicked = [this, clipUuid]()
        {
            auto* anchor = findClipRendererFor(clipUuid);
            if (!anchor) return;

            // V is a compact controller for the SAME canonical AudioClip
            // gain shown by Clip Properties. N sits INSIDE V's popup only.
            // Normalization toggles just the anchor clip, while gain can
            // preserve the existing multi-selection relative adjustment.
            class QuickGainPopup : public juce::Component,
                                   private juce::Slider::Listener,
                                   private juce::Timer
            {
            public:
                QuickGainPopup(ArrangementViewCore& v, juce::Uuid anchorId)
                    : view(v), safeView(&v), uuid(anchorId)
                {
                    setSize(184, 220);
                    title.setText("Clip Volume", juce::dontSendNotification);
                    title.setJustificationType(juce::Justification::centred);
                    title.setFont(juce::Font(juce::FontOptions(13.f, juce::Font::bold)));
                    title.setColour(juce::Label::textColourId, DAW::Theme::getInstance().apex.color.textPrimary);
                    addAndMakeVisible(title);

                    knob.setSliderStyle(juce::Slider::RotaryVerticalDrag);
                    knob.setTextBoxStyle(juce::Slider::TextBoxBelow, false, 110, 26);
                    const auto& colours = DAW::Theme::getInstance().apex.color;
                    knob.setColour(juce::Slider::textBoxTextColourId, colours.textPrimary);
                    knob.setColour(juce::Slider::textBoxBackgroundColourId, colours.deepestA);
                    knob.setColour(juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
                    knob.setColour(juce::Slider::textBoxHighlightColourId, colours.magenta.withAlpha(0.3f));
                    knob.setRange(-60.0, 12.0, 0.1);
                    knob.setSkewFactorFromMidPoint(0.0);
                    knob.setRotaryParameters(juce::MathConstants<float>::pi * 1.25f, juce::MathConstants<float>::pi * 2.75f, true);
                    knob.setLookAndFeel(&DAW::phoneui::clipGainLook());
                    knob.textFromValueFunction = [](double v)
                    {
                        return juce::String(v, 1) + " dB";
                    };
                    knob.setDoubleClickReturnValue(true, 0.0);
                    knob.addListener(this);
                    addAndMakeVisible(knob);

                    normalizeBtn.setButtonText("Normalize: Off");
                    normalizeBtn.setTooltip("Normalize / Revert Normalize (synced with Clip Properties)");
                    normalizeBtn.setColour(juce::TextButton::buttonOnColourId,
                                           juce::Colour(0xFF2FC58C));
                    normalizeBtn.setClickingTogglesState(false);
                    normalizeBtn.onClick = [this]
                    {
                        if (!safeView) return;
                        // Finish any in-progress gain gesture before N resets
                        // clip gain to 1x. An old popup baseline must NEVER
                        // undo that reset when the popup closes.
                        commitGainGesture();
                        view.toggleClipPeakNormalize(uuid);
                        captureBaseline();
                        refreshNormalizeButton();
                    };
                    addAndMakeVisible(normalizeBtn);

                    normalizeLabel.setJustificationType(juce::Justification::centredLeft);
                    normalizeLabel.setFont(juce::Font(juce::FontOptions(11.0f)));
                    // State is shown by the custom Normalize control itself.
                    captureBaseline();
                    refreshNormalizeButton();
                    startTimerHz(10);
                }

                ~QuickGainPopup() override
                {
                    stopTimer();
                    knob.removeListener(this);
                    knob.setLookAndFeel(nullptr);
                    if (safeView) commitGainGesture();
                }

                void resized() override
                {
                    auto area = getLocalBounds().reduced(8);
                    title.setBounds(area.removeFromTop(24));
                    normalizeBtn.setBounds(area.removeFromBottom(48));
                    knob.setBounds(area);
                }

            private:
                void refreshNormalizeButton()
                {
                    if (!safeView) return;
                    const bool valid = view.m_engineAudioFiles != nullptr
                        && view.m_engineClipManager != nullptr
                        && view.m_clipState.findClip(uuid) != nullptr;
                    const bool normalized = valid && view.isClipPeakNormalized(uuid);
                    normalizeBtn.setEnabled(valid);
                    normalizeBtn.setToggleState(normalized, juce::dontSendNotification);
                    normalizeBtn.setButtonText(normalized ? "Normalize: On" : "Normalize: Off");
                }

                void captureBaseline()
                {
                    before.clear();
                    if (!safeView) return;
                    if (auto* c = view.m_clipState.findClip(uuid))
                    {
                        const float engineGain = view.getCanonicalClipGain(uuid);
                        initialDb = juce::Decibels::gainToDecibels(engineGain, -60.0f);
                        knob.setValue(initialDb, juce::dontSendNotification);
                        before.emplace_back(uuid, engineGain);
                        if (view.m_selection.isSelected(uuid))
                            for (const auto& id : view.m_selection.getSelectedIds())
                            {
                                if (id == uuid) continue;
                                if (view.m_clipState.findClip(id) != nullptr)
                                    before.emplace_back(id, view.getCanonicalClipGain(id));
                            }
                    }
                    gainGestureTouched = false;
                }

                void commitGainGesture()
                {
                    if (!safeView || !gainGestureTouched || before.empty())
                        return;
                    std::vector<std::pair<juce::Uuid, float>> after;
                    bool changed = false;
                    for (const auto& entry : before)
                    {
                        if (view.m_clipState.findClip(entry.first) == nullptr)
                            return;
                        const float gain = view.getCanonicalClipGain(entry.first);
                        after.emplace_back(entry.first, gain);
                        changed = changed || std::abs(gain - entry.second) > 1.0e-5f;
                    }
                    if (!changed) { gainGestureTouched = false; return; }
                    auto apply = [&v = view](const std::vector<std::pair<juce::Uuid, float>>& values)
                    {
                        {
                            juce::ScopedValueSetter<bool> guard(v.m_syncingArrangementToEngine, true);
                            for (const auto& entry : values)
                                if (auto* c = v.m_clipState.findClip(entry.first))
                                {
                                    c->gain = entry.second;
                                    c->bumpWaveformVisualVersion();
                                    v.m_clipState.updateClip(*c);
                                    v.syncClipToEngine(*c);
                                    if (auto* renderer = v.findClipRendererFor(entry.first))
                                        renderer->repaint();
                                }
                        }
                        for (const auto& entry : values)
                            v.notifyEngineClipPropertiesChanged(entry.first);
                    };
                    view.m_undo.executeCommand(std::make_unique<LambdaArrangementCommand>(
                        before.size() > 1 ? "Change Selected Clip Gains" : "Change Clip Gain",
                        [apply, after]() { apply(after); },
                        [apply, values = before]() { apply(values); }, true));
                    gainGestureTouched = false;
                }

                void sliderDragStarted(juce::Slider* slider) override
                {
                    if (slider != &knob || !safeView) return;
                    commitGainGesture();
                    captureBaseline();
                }

                void sliderDragEnded(juce::Slider* slider) override
                {
                    if (slider != &knob || !safeView) return;
                    commitGainGesture();
                    captureBaseline();
                }

                void sliderValueChanged(juce::Slider* slider) override
                {
                    if (!safeView || slider != &knob || before.empty())
                        return;
                    gainGestureTouched = true;
                    const float deltaDb = (float)knob.getValue() - initialDb;
                    const float multiplier = juce::Decibels::decibelsToGain(deltaDb);
                    {
                        juce::ScopedValueSetter<bool> guard(view.m_syncingArrangementToEngine, true);
                        for (const auto& entry : before)
                            if (auto* c = view.m_clipState.findClip(entry.first))
                            {
                                c->gain = juce::jlimit(0.0f, 4.0f,
                                    entry.second > 0.0f
                                        ? entry.second * multiplier
                                        : juce::Decibels::decibelsToGain((float)knob.getValue(), -60.0f));
                                c->bumpWaveformVisualVersion();
                                view.m_clipState.updateClip(*c);
                                view.syncClipToEngine(*c);
                                if (auto* renderer = view.findClipRendererFor(entry.first))
                                    renderer->repaint();
                            }
                    }
                    // Refresh the live Clip Properties gain knob, not just the
                    // renderer model; edits from either surface stay canonical.
                    for (const auto& entry : before)
                        view.notifyEngineClipPropertiesChanged(entry.first);
                }

                void timerCallback() override
                {
                    if (!safeView || view.m_clipState.findClip(uuid) == nullptr)
                    {
                        stopTimer();
                        knob.setEnabled(false);
                        normalizeBtn.setEnabled(false);
                        return;
                    }
                    refreshNormalizeButton();
                    // If the Clip Properties gain knob changes while this
                    // popup is open, mirror it when not editing locally.
                    if (!gainGestureTouched && !before.empty())
                    {
                        const float gain = view.getCanonicalClipGain(uuid);
                        if (std::abs(gain - before.front().second) > 1.0e-4f)
                            captureBaseline();
                    }
                }

                ArrangementViewCore& view;
                juce::Component::SafePointer<ArrangementViewCore> safeView;
                juce::Uuid uuid;
                juce::Slider knob;
                juce::Label title, normalizeLabel;
                DAW::phoneui::ToolButton normalizeBtn;
                float initialDb = 0.0f;
                bool gainGestureTouched = false;
                std::vector<std::pair<juce::Uuid, float>> before;
            };

            auto popup = std::make_unique<QuickGainPopup>(*this, clipUuid);
            auto& callout = juce::CallOutBox::launchAsynchronously(std::move(popup), anchor->getScreenBounds(), nullptr);
            callout.setLookAndFeel(&DAW::phoneui::clipGainLook());
        };

        rendererPtr->onMuteButtonClicked = [this, clipUuid]()
        {
            auto* anchor = m_clipState.findClip(clipUuid);
            if (!anchor) return;
            const bool targetMute = !anchor->muted;
            std::vector<std::pair<juce::Uuid, bool>> before;
            before.push_back({ clipUuid, anchor->muted });
            if (m_selection.isSelected(clipUuid))
                for (const auto& id : m_selection.getSelectedIds())
                {
                    if (id == clipUuid) continue;
                    if (auto* other = m_clipState.findClip(id))
                        before.push_back({ id, other->muted });
                }
            auto apply = [this](const std::vector<std::pair<juce::Uuid, bool>>& states)
            {
                juce::ScopedValueSetter<bool> guard(m_syncingArrangementToEngine, true);
                for (const auto& [id, muted] : states)
                    if (auto* c = m_clipState.findClip(id))
                    {
                        c->muted = muted;
                        c->bumpWaveformVisualVersion();
                        m_clipState.updateClip(*c);
                        syncClipToEngine(*c);
                    }
            };
            auto after = before;
            for (auto& entry : after) entry.second = targetMute;
            apply(after);
            m_undo.executeCommand(std::make_unique<LambdaArrangementCommand>(
                before.size() > 1 ? "Mute Selected Clips" : "Mute Clip",
                [apply, after]() { apply(after); },
                [apply, before]() { apply(before); }, true));
        };

        rendererPtr->onSoloButtonClicked = [this, clipUuid]()
        {
            // Same action/authority as the SOLO pill in Clip Properties.
            const auto mapped = m_uuidToEngineId.find(clipUuid);
            if (mapped != m_uuidToEngineId.end())
                toggleClipSoloByEngineId(mapped->second);
        };

        rendererPtr->onPianoRollClick = [this, clipUuid]()
        {
            if (m_engineClipManager != nullptr)
            {
                const auto mapped = m_uuidToEngineId.find(clipUuid);
                if (mapped != m_uuidToEngineId.end())
                {
                    if (auto* engineClip = m_engineClipManager->getClip(mapped->second))
                    {
                        if (auto* midiClip = dynamic_cast<DAW::MidiClip*>(engineClip))
                        {
                            if (onEngineMidiClipDoubleClicked)
                                onEngineMidiClipDoubleClicked(*midiClip);
                        }
                    }
                }
            }
        };

        rendererPtr->onTouchContextMenu = [this, clipUuid](juce::Point<int> screenPos,
                                                            juce::Point<int> localPos)
        {
            // Resolve by stable UUID, never a renderer/model pointer that
            // might be invalidated by an edit or undo.
            if (m_viewOnlyMode || m_toolState.getActiveTool() != EditorTool::Select)
                return;
            if (auto* clip = m_clipState.findClip(clipUuid))
                if (m_selection.isSelected(clipUuid))
                    showClipContextMenu(clip, screenPos, localPos);
        };

        rendererPtr->onClick = [this, clipUuid](juce::ModifierKeys mods)
        {
            // Ctrl adds/removes; plain click is ALWAYS an exclusive selection.
            // Renderer consumes first tap for touch-safe anti-accidental edit.
            if (mods.isCtrlDown() || mods.isCommandDown())
            {
                toggleTappedClip(clipUuid);
                return;
            }
            else
                m_selection.setSelection({clipUuid});
            for (auto& r : m_clipRenderers)
                if (r != nullptr)
                    r->setSelected(m_selection.isSelected(r->getClipId()));
            // A first finger tap previously only changed the painted selection,
            // without updating selected clip/track in ApplicationState. Keep
            // plugin panels and inspectors synchronized with the real clip.
            if (m_selection.isSelected(clipUuid)
                && m_engineClipManager != nullptr && onEngineClipSelected)
            {
                const auto mapped = m_uuidToEngineId.find(clipUuid);
                if (mapped != m_uuidToEngineId.end())
                    if (auto* engineClip = m_engineClipManager->getClip(mapped->second))
                        onEngineClipSelected(*engineClip);
            }
            repaint();
        };

        rendererPtr->onDiscardUntouchedEdit = [preEdit] { preEdit->clear(); };
        rendererPtr->onEditCancel = [this, preEdit]()
        {
            const auto before = std::move(*preEdit);
            preEdit->clear();
            std::set<int> tracks;
            {
                juce::ScopedValueSetter<bool> syncGuard(m_syncingArrangementToEngine, true);
                for (const auto& original : before)
                    if (auto* current = m_clipState.findClip(original.id))
                    {
                        *current = original;
                        current->bumpWaveformVisualVersion();
                        m_clipState.updateClip(*current);
                        syncClipToEngine(*current);
                        tracks.insert(current->trackIndex);
                    }
            }
            for (int track : tracks) refreshAutoCrossfadesForTrack(track);
            for (const auto& original : before) upsertClipRenderer(original.id);
            m_activeClipEditInfo.clear();
            if (onClipEditInfoChanged) onClipEditInfoChanged({});
            repaint();
        };

        rendererPtr->onEditCommit = [this, preEdit]()
        {
            m_activeClipEditInfo.clear();
            if (onClipEditInfoChanged)
                onClipEditInfoChanged({});
            repaint(m_ruler.getBounds());
            if (preEdit->empty()) return;
            const std::vector<ArrangementClipModel> before = *preEdit;
            preEdit->clear();

            std::vector<ArrangementClipModel> after;
            after.reserve(before.size());
            bool anyChanged = false;
            for (const auto& old : before)
            {
                auto* current = m_clipState.findClip(old.id);
                if (current == nullptr) return; // no partial transaction
                after.push_back(*current);
                const auto& now = after.back();
                anyChanged = anyChanged ||
                    old.startTime != now.startTime || old.length != now.length ||
                    old.sourceOffset != now.sourceOffset ||
                    old.sourceStartSample != now.sourceStartSample ||
                    old.sourceEndSample != now.sourceEndSample ||
                    old.timePitch.stretchRatio != now.timePitch.stretchRatio ||
                    old.fadeInLength != now.fadeInLength ||
                    old.fadeOutLength != now.fadeOutLength ||
                    old.fadeInCurve != now.fadeInCurve ||
                    old.fadeOutCurve != now.fadeOutCurve;
            }
            if (!anyChanged) return;

            // One atomic entry in APEX's global history for the whole group.
            // Playback, waveform and crossfades are restored on undo AND redo.
            auto apply = [this](const std::vector<ArrangementClipModel>& states)
            {
                std::set<int> tracks;
                {
                    juce::ScopedValueSetter<bool> syncGuard(m_syncingArrangementToEngine, true);
                    for (const auto& original : states)
                        if (auto* c = m_clipState.findClip(original.id))
                        {
                            *c = original;
                            c->bumpWaveformVisualVersion();
                            m_clipState.updateClip(*c);
                            syncClipToEngine(*c);
                            tracks.insert(c->trackIndex);
                        }
                }
                for (int track : tracks) refreshAutoCrossfadesForTrack(track);
                for (const auto& original : states) upsertClipRenderer(original.id);
            };

            m_undo.executeCommand(std::make_unique<LambdaArrangementCommand>(
                before.size() > 1 ? "Edit Selected Clips" : "Edit Clip",
                [apply, after]() { apply(after); },
                [apply, before]() { apply(before); },
                /*alreadyApplied*/ true));
        };

        auto* addedRenderer = renderer.get();
        m_clipVisibilityGuard = {};
        addAndMakeVisible(*addedRenderer);
        addedRenderer->setVisible(shouldShowClipRenderer(*addedRenderer));
        if (addedRenderer->isVisible() && addedRenderer->shouldRenderWaveform()
            && addedRenderer->getClip() != nullptr
            && !addedRenderer->getClip()->sourcePath.empty()
            && addedRenderer->needsWaveformUpdate())
            addedRenderer->refresh();
        m_clipRenderers.push_back(std::move(renderer));
        m_rendererByClipId[clipId] = addedRenderer;

        // The pinned toolbar + ruler must stay above every clip lane so a
        // vertically-scrolled clip can never draw over them (or swallow the
        // clicks meant for the toolbar, e.g. the add-track button).
        ensureToolbarZOrder();
    }

    // ── Pinned-strip z-order enforcement (click-through fix) ───────────────
    void ArrangementViewCore::ensureToolbarZOrder()
    {
        // Always keep automation containers above clips
        for (auto& [trackId, container] : m_automationContainers)
            if (container != nullptr && container->isVisible())
                container->toFront(false);

        for (auto& entry : m_recordedLanes)
            if (entry.second->isVisible()) entry.second->toFront(false);

        for (auto& entry : laneControls)
        {
            entry.second->target.toFront(false);
            entry.second->arrow.toFront(false);
        }

        // Keep the occlusion mask below the actual controls, but above every
        // scrollable clip/automation component.
        m_headerClipGuard.toFront(false);
        // The pinned toolbar + ruler must stay above every clip lane so a
        // vertically-scrolled clip can never draw over them (or swallow the
        // clicks meant for the toolbar, e.g. the add-track button). The
        // interactive overlays stay above the toolbar for drag feedback.
        m_toolbar.toFront(false);
        m_ruler.toFront(false);
        // Clip rebuilds and scrolling may add new children after the pinned
        // button shield. Restore its z-order on every mutation, otherwise
        // Lock/Free View taps can resolve to the clip underneath.
        if (m_headerButtonShield != nullptr)
            m_headerButtonShield->toFront(false);
        m_pianoRollBtn.toFront(false);
        m_rubberBand.toFront(false);
        m_splitIndicator.toFront(false);
        m_ghostOverlay.toFront(false);
    }

    bool ArrangementViewCore::isAutomationComponentAt(juce::Point<int> pos) const
    {
        for (const auto& [trackId, container] : m_automationContainers)
        {
            if (container == nullptr || !container->isVisible())
                continue;

            const auto local = pos - container->getPosition();
            if (!container->getLocalBounds().contains(local))
                continue;

            for (const auto& parameterId : container->getAllParameterIds())
            {
                if (auto* lane = container->getLane(parameterId))
                {
                    const auto laneLocal = local - lane->getPosition();
                    if (lane->isVisible() && lane->hitTest(laneLocal.x, laneLocal.y))
                        return true;
                }
            }
        }

        return false;
    }

    bool ArrangementViewCore::isAutomationInteractionBlockingClipAt(juce::Point<int> pos) const
    {
        if (m_engineTrackManager == nullptr)
            return false;

        const int laneIndex = getLaneIndexForY(pos.y);
        if (laneIndex < 0)
            return false;

        DAW::Track* track = nullptr;
        if (m_engineTrackManager->hasMasterTrack())
        {
            if (laneIndex == 0)
                track = m_engineTrackManager->getMasterTrack();
            else
                track = m_engineTrackManager->getTrack(laneIndex - 1);
        }
        else
        {
            track = m_engineTrackManager->getTrack(laneIndex);
        }

        if (track == nullptr || !track->isAutomationVisible() || track->isAutomationMuted())
            return false;

        const auto trackId = track->getID();
        const auto activeParameterId = track->getActiveAutomationParameterId().isNotEmpty()
            ? track->getActiveAutomationParameterId()
            : juce::String(DAW::AutomationLaneCore::trackVolumeParameterId);

        if (auto it = m_automationContainers.find(trackId); it != m_automationContainers.end())
            if (it->second != nullptr && it->second->isVisible())
                if (auto* lane = it->second->getLane(activeParameterId))
                    if (lane->isVisible())
                        return true;

        const auto apexId = apexIdForVisibleTarget(trackId, activeParameterId);
        return hasApexAutomationLane(apexId);
    }

    void ArrangementViewCore::updateClipAutomationDim()
    {
        for (auto& renderer : m_clipRenderers)
        {
            auto* clip = renderer->getClip();
            if (clip == nullptr) { renderer->setAutomationActive(false); continue; }

            bool dimmed = false;
            if (m_engineTrackManager != nullptr)
            {
                // Map clip trackIndex to engine track
                const int masterOffset = m_engineTrackManager->hasMasterTrack() ? 1 : 0;
                const int engineIdx    = clip->trackIndex - masterOffset;
                DAW::Track* track = nullptr;
                if (masterOffset > 0 && clip->trackIndex == 0)
                    track = m_engineTrackManager->getMasterTrack();
                else if (engineIdx >= 0 && engineIdx < m_engineTrackManager->getNumTracks())
                    track = m_engineTrackManager->getTrack(engineIdx);

                if (track != nullptr && track->isAutomationVisible() && !track->isAutomationMuted())
                {
                    // Check there is actually a visible container with lanes for this track
                    auto it = m_automationContainers.find(track->getID());
                    if (it != m_automationContainers.end() && it->second != nullptr
                        && it->second->isVisible() && it->second->getNumLanes() > 0)
                        dimmed = true;
                    else
                        dimmed = isAutomationInteractionBlockingClipAt(
                            juce::Point<int>(0, renderer->getY() + renderer->getHeight() / 2));
                }
            }
            renderer->setAutomationActive(dimmed);
        }
    }

    // -----------------------------------------------------------------------
    // Tool state listener
    // -----------------------------------------------------------------------

    void ArrangementViewCore::claimBlade(ClipRenderCore* owner)
    {
        for (const auto& renderer : m_clipRenderers)
            if (renderer && renderer.get() != owner) renderer->dismissBlade();
    }

    bool ArrangementViewCore::beginClipPinch()
    {
        if (pencilOwnsArrangement()) return true;
        int contacts = 0;
        for (const auto& source : juce::Desktop::getInstance().getMouseSources())
        {
            auto* hit = source.getComponentUnderMouse();
            if (!source.isTouch() || !source.isDragging() || !hit
                || (hit != this && !isParentOf(hit))) continue;
            if (++contacts == 2)
            {
                // A blade owns its first press, so no parent mouseDown may
                // have started the frame clock. Invalidate both releases now.
                stopTouchNavigation();
                m_touchNavigationArmed = true;
                m_ruler.cancelForPinch();
                cancelOutstandingClipEdits(true);
                return true;
            }
        }
        return false;
    }

    void ArrangementViewCore::cancelOutstandingClipEdits(bool keepBlade)
    {
        cancelBackgroundHold();
        ++m_touchGestureEpoch;
        cancelClipDragForTouchNavigation();
        m_pendingExclusiveOnRelease.reset();
        m_marqueePending = false;
        m_holdActive = false;
        m_holdDragging = false;
        if (m_rubberBand.isVisible()) m_rubberBand.endDrag();

        // Rollback callbacks may update renderer membership. Never keep an
        // iterator into that container across the callback.
        std::vector<juce::Component::SafePointer<ClipRenderCore>> pending;
        pending.reserve(m_clipRenderers.size());
        for (const auto& renderer : m_clipRenderers)
            if (renderer) pending.emplace_back(renderer.get());
        for (const auto& renderer : pending)
            if (renderer) renderer->cancelPointerEdit(keepBlade);
    }

    void ArrangementViewCore::activeToolChanged(EditorTool newTool)
    {
        cancelOutstandingClipEdits();
        for (const auto& entry : m_automationContainers)
            if (entry.second)
                entry.second->setPointTools(newTool == EditorTool::Draw, newTool == EditorTool::Eraser);
        DBG("[ArrangementView] Active tool changed to: " << toolName(newTool));
        if (!m_recordedLanes.empty()) updateAutomationLayout(false);
        setMouseCursorForActiveTool();
        juce::Desktop::getInstance().getMainMouseSource().triggerFakeMove();
        repaint();
    }

    void ArrangementViewCore::setMouseCursorForActiveTool()
    {
        setMouseCursor(cursorForTool(m_toolState.getActiveTool()));
    }

    void ArrangementViewCore::mouseDown(const juce::MouseEvent& e)
    {
        cancelBackgroundHold();
        // Pinch wins immediately, even when the second finger lands in
        // empty space and lifts before the next presentation frame.
        if (e.source.isTouch() && beginClipPinch()) return;
        const bool brake = m_ruler.stopCoasting() || m_pan.coasting();
        if (m_pan.coasting()) stopTouchNavigation();
        if (e.source.isTouch() && brake)
        {
            beginTouchPanGesture(e, true);
            return;
        }
        DBG("[ArrangementView] MouseDown with active tool: " << toolName(m_toolState.getActiveTool()));

        m_lastMousePos = e.getPosition();
        m_lastMouseMods = e.mods;
        if (auto* clip = findClipAt(e.getPosition()))
        {
            m_lastMouseDownSource = "ClipRenderCore";
            m_lastMouseDownClipId = clip->id;
        }
        else
        {
            m_lastMouseDownSource = "ArrangementViewCore";
            m_lastMouseDownClipId = juce::Uuid();
        }

        appendDebugLog("[mouseDown] pos=" + e.getPosition().toString()
            + " mods ctrl=" + juce::String(e.mods.isCtrlDown() ? 1 : 0)
            + " shift=" + juce::String(e.mods.isShiftDown() ? 1 : 0)
            + " alt=" + juce::String(e.mods.isAltDown() ? 1 : 0)
            + " left=" + juce::String(e.mods.isLeftButtonDown() ? 1 : 0)
            + " right=" + juce::String(e.mods.isRightButtonDown() ? 1 : 0)
            + " clipHit=" + juce::String(findClipAt(e.getPosition()) != nullptr ? "yes" : "no")
            + " clipId=" + formatUuidShort(m_lastMouseDownClipId));
        appendDebugLog("[preSelect] coreSelectionCount=" + juce::String(m_selection.getSelectionCount())
            + " visualSelectedCount=" + juce::String(getVisualSelectedClipCount()));

        if (e.mods.isMiddleButtonDown())
        {
            m_middleMousePanActive = true;
            m_middleMousePanScreenPos = e.getScreenPosition();
            setMouseCursor(DAW::CursorThemeCore::getStandard(juce::MouseCursor::DraggingHandCursor));
            return;
        }

        // Pinned controls are never lane edit targets, even after vertical scrolling.
        const int stripTop = m_viewportScrollY;
        const int stripBottom = stripTop + DAW::mobile::arrangementToolbarHeight(m_compactPhoneHeader, m_landscapePhoneHeader);
        if (m_viewOnlyBtnBounds.contains(e.getPosition()))
        {
            toggleViewOnly();
            return;
        }
        if (m_lockBtnBounds.contains(e.getPosition()))
        {
            toggleHorizontalLock();
            return;
        }
        if (e.y >= stripTop && e.y < stripBottom) return;

        // Free View applies everywhere, not just inside the desktop toolbar.
        if (m_viewOnlyMode && e.source.isTouch()) beginTouchPanGesture(e);
        if (m_viewOnlyMode || e.mods.isRightButtonDown()) return;
        if (e.y < m_viewportScrollY + arrangementContentTop()) return;

        m_gestureDownPos = e.getPosition();
        m_holdFired = false;
        m_gestureMoved = false;

        if (m_automationManager != nullptr && m_engineTrackManager != nullptr && m_toolState.getActiveTool() == EditorTool::Draw)
        {
            // Lane container components handle all interaction when visible — let them own it
            if (isAutomationComponentAt(e.getPosition()) || isAutomationInteractionBlockingClipAt(e.getPosition()))
                return;

            const int trackIndex = getLaneIndexForY(e.y);
            const int trackH = getPhysicalLaneHeight(trackIndex);
            const int masterOffset = m_engineTrackManager->hasMasterTrack() ? 1 : 0;
            const int engineTrackIndex = trackIndex - masterOffset;

            if (engineTrackIndex >= 0 && engineTrackIndex < m_engineTrackManager->getNumTracks())
            {
                if (auto* track = m_engineTrackManager->getTrack(engineTrackIndex))
                {
                    if (track->isAutomationVisible() && !track->isAutomationMuted())
                    {
                        const auto activeParameterId = track->getActiveAutomationParameterId().isNotEmpty()
                            ? track->getActiveAutomationParameterId()
                            : juce::String(DAW::AutomationLaneCore::trackVolumeParameterId);
                        const float yTop = (float)getLaneTopForIndex(trackIndex);
                        const auto laneBounds = juce::Rectangle<float>(0.0f, yTop, (float)getWidth(), (float)trackH).reduced(0.0f, 7.0f);

                        if (laneBounds.contains(e.position) && e.getNumberOfClicks() == 2)
                        {
                            const float normalised = 1.0f - ((e.position.y - laneBounds.getY()) / juce::jmax(1.0f, laneBounds.getHeight()));
                            const double timeSeconds = juce::jmax(0.0, screenXToTime(e.x));

                            if (isApexAutomationKeyForTrack(track->getID(), activeParameterId))
                            {
                                addOrReplaceApexPoint(activeParameterId, timeSeconds, normalised, m_tempoBpm);
                            }
                            else
                            {
                                m_automationManager->addOrReplacePoint(track->getID(), activeParameterId,
                                    (int64_t)std::llround(timeSeconds * juce::jmax(1.0, m_engineSampleRate)),
                                    valueToAutomationValueForDisplay(activeParameterId, normalised));
                            }

                            repaint();
                            return;
                        }
                    }
                }
            }
        }

        // Start the gesture clock on touch DOWN, not the first drag event.
        // Stationary long-presses on empty space otherwise never fire.
        if (e.source.getType() == juce::MouseInputSource::InputSourceType::touch
            && m_toolState.getActiveTool() == EditorTool::Select
            && !m_viewOnlyMode && findClipAt(e.getPosition()) == nullptr)
        {
            beginTouchPanGesture(e);
        }

        grabKeyboardFocus();

        if (m_toolState.getActiveTool() != EditorTool::Split
            && m_toolState.getActiveTool() != EditorTool::Draw
            && (isAutomationComponentAt(e.getPosition()) || isAutomationInteractionBlockingClipAt(e.getPosition())))
            return;

        switch (m_toolState.getActiveTool())
        {
        case EditorTool::MultiSelect:
            if (auto* clip = findClipAt(e.getPosition())) toggleTappedClip(clip->id);
            break;
        case EditorTool::Select:
            handleSelectTool(e);
            if (e.source.isTouch() && !m_viewOnlyMode && !m_twoFingerGestureActive
                && !findClipAt(e.getPosition())
                && juce::Desktop::getInstance().getNumDraggingMouseSources()<=1)
            {
                m_menuFinger=e.source.getIndex();
                m_menuRipple.begin(e,320,7);
            }
            break;

        case EditorTool::Split:
            handleSplitTool(e);
            break;

        case EditorTool::RazorEdit:
            m_toolState.setActiveTool(EditorTool::Select);
            handleSelectTool(e);
            break;

        case EditorTool::Eraser:
            handleEraserTool(e);
            break;

        case EditorTool::Draw:
            handleDrawTool(e);
            break;

        case EditorTool::Glue:
            handleGlueTool(e);
            break;

        case EditorTool::Mute:
            handleMuteTool(e);
            break;

        case EditorTool::Zoom:
        {
            auto scale = requestedZoom();
            scale.pixelsPerSecond *= e.mods.isAltDown() || e.mods.isShiftDown() ? 0.8 : 1.25;
            zoomTo(scale, zoomFocus(e), true);
            break;
        }

        case EditorTool::TimeScrub:
        {
            const auto time = juce::jmax(0.0, screenXToTime(e.x));
            setPlayheadPosition(time);
            if (onPlayheadMoved) onPlayheadMoved(time);
            break;
        }

        default:
            break;
        }
    }

    void ArrangementViewCore::mouseDrag(const juce::MouseEvent& e)
    {
        if (e.source.isTouch() && pencilOwnsArrangement()) return;
        if (m_menuFinger>=0 && (m_menuFinger!=e.source.getIndex()
            || !TouchNavigationMath::withinTapSlop(e.getMouseDownScreenPosition().x,
                e.getMouseDownScreenPosition().y,e.getScreenPosition().x,e.getScreenPosition().y)))
            cancelBackgroundHold();
        // Latch a crossing even when the finger comes back within tap
        // slop before the next frame. Do not dispatch a second edit on UP.
        if (e.source.isTouch() && m_touchScrollActive && m_panFinger == e.source.getIndex())
        {
            m_pan.moved({e.getScreenX(), e.getScreenY()});
            return;
        }
        // Touch navigation (pan / pinch) works in EVERY mode — Free View's
        // whole purpose is free navigation, so this must come before the
        // view-only guard below.
        if (!m_viewOnlyMode && m_toolState.getActiveTool() == EditorTool::TimeScrub)
        {
            const auto time = juce::jmax(0.0, screenXToTime(e.x));
            setPlayheadPosition(time);
            if (onPlayheadMoved) onPlayheadMoved(time);
            return;
        }
        if (e.source.getType() == juce::MouseInputSource::InputSourceType::touch)
        {
            // Logic iPad: first drag of an unselected clip pans; after
            // selecting it, the NEXT drag moves it. The previous blanket
            // touch return made selected regions impossible to move.
            if (!m_viewOnlyMode
                && m_toolState.getActiveTool() == EditorTool::Select
                && (m_drag.pending || m_drag.active))
            {
                // A simultaneous second finger cancels this pending edit;
                // the display callback takes ownership of navigation.
                if (beginClipPinch()) return;

                updateClipDrag(e.getPosition());
                return;
            }
            m_touchNavigationArmed = true;
            return;
        }

        // Free View Mode: no clip drags and no marquee (mouse editing only).
        if (m_viewOnlyMode)
            return;

        m_lastMousePos = e.getPosition();
        m_lastMouseMods = e.mods;

        if (m_middleMousePanActive)
        {
            if (auto* viewport = findParentComponentOfClass<juce::Viewport>())
            {
                const auto currentScreenPos = e.getScreenPosition();
                const auto delta = currentScreenPos - m_middleMousePanScreenPos;
                m_middleMousePanScreenPos = currentScreenPos;

                const int maxX = juce::jmax(0, getWidth() - viewport->getViewWidth());
                const int maxY = juce::jmax(0, getHeight() - viewport->getViewHeight());
                viewport->setViewPosition(juce::jlimit(0, maxX, viewport->getViewPositionX() - delta.x),
                                          juce::jlimit(0, maxY, viewport->getViewPositionY() - delta.y));
            }

            return;
        }

        if (m_toolState.getActiveTool() != EditorTool::Split
            && !m_drag.active
            && !m_drag.pending
            && (isAutomationComponentAt(e.getPosition()) || isAutomationInteractionBlockingClipAt(e.getPosition())))
            return;

        if (m_toolState.getActiveTool() == EditorTool::Select)
        {
            if (m_drag.active || m_drag.pending)
            {
                updateClipDrag(e.getPosition());
                return;
            }

            // Rubber band select.  Keep updating while the pointer crosses
            // clips; ClipRenderCore forwards body drags here and the old
            // findClipAt() gate froze the marquee over any clip.
            if (m_rubberBand.isVisible())
                m_rubberBand.updateDrag(e.getPosition());
        }
    }

    void ArrangementViewCore::mouseUp(const juce::MouseEvent& e)
    {
        if (e.source.isTouch() && pencilOwnsArrangement()) return;
        DBG("[CRASH TRACE] action=mouseUp file=ArrangementViewCore track=" << trackIndexAt(e.getPosition())
            << " clip=" << formatUuidShort(m_lastMouseDownClipId));
        m_lastMousePos = e.getPosition();
        m_lastMouseMods = e.mods;

        const bool releaseMenu = e.source.isTouch() && m_menuFinger == e.source.getIndex()
            && !m_holdDragging && !m_viewOnlyMode && m_toolState.getActiveTool() == EditorTool::Select
            && TouchNavigationMath::withinTapSlop(e.getMouseDownScreenPosition().x,
                e.getMouseDownScreenPosition().y, e.getScreenX(), e.getScreenY());
        cancelBackgroundHold();
        if (releaseMenu)
        {
            m_selection.deselectAll();
            m_pendingExclusiveOnRelease.reset();
            for (auto& renderer : m_clipRenderers)
                if (renderer) renderer->setSelected(false);
            if (onEngineClipSelectionCleared) onEngineClipSelectionCleared();
            repaint();
        }
        // Background short-hold (320 ms) = native context menu.
        // No mouse emulation or destructive tool operation.
        if (e.source.getType() == juce::MouseInputSource::InputSourceType::touch
            && !m_viewOnlyMode && m_toolState.getActiveTool() == EditorTool::Select
            && releaseMenu && TouchNavigationMath::contextHoldReady(
                e.getLengthOfMousePress(),
                e.getMouseDownScreenPosition().x, e.getMouseDownScreenPosition().y,
                e.getScreenPosition().x, e.getScreenPosition().y)
            && !m_holdDragging
            && m_selection.getSelectionCount() == 0
            && findClipAt(e.getPosition()) == nullptr)
        {
            m_holdActive = m_holdDragging = false;
            stopTouchNavigation();
            showEmptyTrackContextMenu(e.getScreenPosition(), e.getPosition());
            repaint(juce::Rectangle<int>(e.x - 48, e.y - 48, 96, 96));
            return;
        }

        // Touch pan finished → start the iOS-style momentum (slow stop).
        if (e.source.isTouch() && m_touchScrollActive && m_panFinger == e.source.getIndex())
        {
            const auto oldHoldPos = m_holdLocalPos.toInt();
            endTouchPanGesture(&e);
            m_holdActive = false;
            m_holdDragging = false;
            // A hold ring must disappear immediately after finger-up.
            repaint(juce::Rectangle<int>(oldHoldPos.x - 48, oldHoldPos.y - 48, 96, 96));
        }

        if (m_middleMousePanActive)
        {
            m_middleMousePanActive = false;
            setMouseCursorForActiveTool();
            return;
        }

        if (m_viewOnlyMode) return;

        // Pinned-strip guard (mirror of mouseDown): a release inside the
        // strip layer never finalizes lane interactions (rubber band,
        // clip drags, context menus) unless a real drag began on the lanes
        // below and is still active.
        {
            const int stripTop = m_viewportScrollY;
            const int stripBottom = m_viewportScrollY + DAW::mobile::arrangementToolbarHeight(m_compactPhoneHeader, m_landscapePhoneHeader);
            if (e.getPosition().y >= stripTop && e.getPosition().y < stripBottom
                && !m_drag.active && !m_drag.pending)
                return;
        }

        if (m_toolState.getActiveTool() != EditorTool::Split
            && !m_drag.active
            && (isAutomationComponentAt(e.getPosition()) || isAutomationInteractionBlockingClipAt(e.getPosition())))
            return;

        if (m_rubberBand.isVisible())
            m_rubberBand.endDrag();

        // Commit clip drag
        const bool didMoveClips = m_drag.active;
        if (m_drag.active)
        {
            if (!e.mods.isRightButtonDown())
                commitClipDrag();
            else
                cancelClipDrag();
        }
        else if (m_drag.pending)
        {
            m_drag.pending = false;
            m_drag.clipIds.clear();
            m_drag.items.clear();
            m_drag.clipId = {};
        }

        if (m_pendingExclusiveOnRelease.has_value())
        {
            if (!didMoveClips && !e.mods.isRightButtonDown())
            {
                m_selection.setSelection({*m_pendingExclusiveOnRelease});
                if (onClipGroupSelected) onClipGroupSelected(selectedEngineClipIds());
            }
            m_pendingExclusiveOnRelease.reset();
        }

        // Right-click → clip context menu or empty track menu
        if (e.mods.isRightButtonDown())
        {
            auto* clip = findClipAt(e.getPosition());
            if (clip)
                showClipContextMenu(clip, e.getScreenPosition(), e.getPosition());
            else
                showEmptyTrackContextMenu(e.getScreenPosition(), e.getPosition());
        }
    }

    void ArrangementViewCore::mouseExit(const juce::MouseEvent& e)
    {
        DBG("[CRASH TRACE] action=mouseExit file=ArrangementViewCore track=" << trackIndexAt(e.getPosition())
            << " clip=" << formatUuidShort(m_lastMouseDownClipId));
        if (m_middleMousePanActive)
        {
            m_middleMousePanActive = false;
            setMouseCursorForActiveTool();
        }
        if (m_drag.active)
            cancelClipDrag();
        m_pendingExclusiveOnRelease.reset();
        if (m_rubberBand.isVisible())
            m_rubberBand.endDrag();
    }

    void ArrangementViewCore::mouseMove(const juce::MouseEvent& e)
    {
        m_lastMousePos = e.getPosition();
        m_lastMouseMods = e.mods;

        if (m_middleMousePanActive)
            return;

        // Lock button hover
        const bool wasHovered = m_lockBtnHovered;
        m_lockBtnHovered = m_lockBtnBounds.contains(e.getPosition());
        if (wasHovered != m_lockBtnHovered)
            repaint();

        const bool wasViewOnlyHovered = m_viewOnlyBtnHovered;
        m_viewOnlyBtnHovered = m_viewOnlyBtnBounds.contains(e.getPosition());
        if (wasViewOnlyHovered != m_viewOnlyBtnHovered)
            repaint();

        setMouseCursorForActiveTool();

        if (m_toolState.getActiveTool() == EditorTool::Split)
        {
            auto* clip = findClipAt(e.getPosition());
            if (clip)
            {
                double time = screenXToTime(e.x);
                m_splitIndicator.setPosition(time);
                m_splitIndicator.setVisible(true);

                int x = timeToScreenX(time);
                m_splitIndicator.setBounds(x - 1, e.y - 40, 2, 80);
            }
            else
            {
                m_splitIndicator.setVisible(false);
            }
        }
    }

    void ArrangementViewCore::mouseDoubleClick(const juce::MouseEvent& e)
    {
        // Only a physical mouse/pen double-click opens Clip Properties.
        // Touchscreen fingers use the selected-clip second-tap context
        // action instead. Guard the parent too: JUCE may dispatch a synthetic
        // mouseDoubleClick directly here instead of via ClipRenderCore.
        if (m_viewOnlyMode || m_toolState.getActiveTool() != EditorTool::Select
            || !TouchNavigationMath::mouseDoubleClickMayOpenProperties(
                e.source.getType() == juce::MouseInputSource::InputSourceType::touch,
                e.mods.isRightButtonDown()))
            return;

        DBG("[ArrangementView] mouseDoubleClick pos=" << e.getPosition().toString());

        if (isAutomationComponentAt(e.getPosition()) || isAutomationInteractionBlockingClipAt(e.getPosition()))
            return;

        auto* clip = findClipAt(e.getPosition());
        DBG("[ArrangementView] findClipAt result=" << (clip ? clip->clipName : "null"));

        if (!clip)
            return;

        openClipProperties(clip);
    }

    void ArrangementViewCore::openClipProperties(ArrangementClipModel* clip)
    {
        if (clip == nullptr)
            return;
        // MIDI clips may open the piano roll/editor on double-click.
        if (m_engineClipManager != nullptr)
        {
            const auto mapped = m_uuidToEngineId.find(clip->id);
            if (mapped != m_uuidToEngineId.end())
            {
                if (auto* engineClip = m_engineClipManager->getClip(mapped->second))
                {
                    if (auto* midiClip = dynamic_cast<DAW::MidiClip*>(engineClip))
                    {
                        if (onEngineMidiClipDoubleClicked)
                        {
                            onEngineMidiClipDoubleClicked(*midiClip);
                            return;
                        }
                    }
                    else if (auto* audioClip = dynamic_cast<DAW::AudioClip*>(engineClip))
                    {
                        if (onEngineClipDoubleClicked)
                        {
                            onEngineClipDoubleClicked(*audioClip);
                            return;
                        }
                    }
                }
            }
        }

        // Do not fall through to the obsolete ArrangementClipModel properties
        // window: the production APEX panel is owned by MainComponent through
        // onEngineClipDoubleClicked. Missing/unloaded engine clips are not
        // editable, and must not silently open a different editor.
        DBG("[ArrangementView] clip properties unavailable for unmapped clip: " << clip->clipName);
    }

    bool ArrangementViewCore::zoomWheel(const juce::MouseEvent& event, const juce::MouseWheelDetails& wheel)
    {
        if (!event.mods.isCtrlDown() && !event.mods.isAltDown())
            return false;
        auto scale = requestedZoom();
        auto& axis = event.mods.isCtrlDown() ? scale.pixelsPerSecond : scale.laneHeight;
        axis *= TimelineZoomController::wheelFactor(wheel.deltaY);
        zoomTo(scale, zoomFocus(event), true);
        return true;
    }

    void ArrangementViewCore::mouseWheelMove(const juce::MouseEvent& event,
                                             const juce::MouseWheelDetails& wheel)
    {
        if (zoomWheel(event, wheel))
            return;
        if (auto* viewport = findParentComponentOfClass<juce::Viewport>())
            viewport->mouseWheelMove(event.getEventRelativeTo(viewport), wheel);
    }

    void ArrangementViewCore::mouseMagnify(const juce::MouseEvent& event, float scaleFactor)
    {
        if (std::isfinite(scaleFactor) && scaleFactor > 0.0f)
        {
            auto scale = requestedZoom();
            scale.pixelsPerSecond *= scaleFactor;
            zoomTo(scale, zoomFocus(event), true);
        }
    }

    void ArrangementViewCore::deleteSelectedRegions()
    {
        if (m_viewOnlyMode) return;
        purgeInvalidSelectedClips();
        auto selected = m_selection.getSelectedIds();

        // Snapshot every clip so the whole multi-delete is one undo step.
        std::vector<ArrangementClipModel> snapshots;
        for (auto& id : selected)
            if (auto* c = m_clipState.findClip(id))
                snapshots.push_back(*c);

        if (!snapshots.empty() && m_engineClipManager)
        {
            deleteAudioSnapshotsChecked(snapshots, snapshots.size() > 1 ? "Delete Clips" : "Delete Clip");
            return;
        }
        if (!snapshots.empty())
        {
            m_undo.executeCommand(std::make_unique<LambdaArrangementCommand>(
                snapshots.size() > 1 ? "Delete Clips" : "Delete Clip",
                [this, snapshots]()
                {
                    for (const auto& s : snapshots)
                        m_clipState.removeClip(s.id);
                    m_selection.deselectAll();
                },
                [this, snapshots]()
                {
                    m_selection.deselectAll();
                    for (const auto& s : snapshots)
                    {
                        m_clipState.addClip(s);
                        m_selection.selectClip(s.id);
                    }
                }));
        }
    }

    bool ArrangementViewCore::keyPressed(const juce::KeyPress& key)
    {
        if (key == juce::KeyPress('d', juce::ModifierKeys::ctrlModifier | juce::ModifierKeys::altModifier, 0))
        {
            toggleArrangementDebugPanel();
            return true;
        }

        // Undo/redo
        if ((key.getKeyCode() == 'y' || key.getKeyCode() == 'Y') && key.getModifiers().isCtrlDown())
        {
            DAW::ActionManager::getInstance().dispatch(DAW::ActionID::EditRedo);
            return true;
        }

        if ((key.getKeyCode() == 'z' || key.getKeyCode() == 'Z') && key.getModifiers().isCtrlDown() && key.getModifiers().isShiftDown())
        {
            DAW::ActionManager::getInstance().dispatch(DAW::ActionID::EditRedo);
            return true;
        }

        if ((key.getKeyCode() == 'z' || key.getKeyCode() == 'Z') && key.getModifiers().isCtrlDown())
        {
            DAW::ActionManager::getInstance().dispatch(DAW::ActionID::EditUndo);
            return true;
        }

        char c = (char)std::toupper(key.getTextCharacter());

        // Tool shortcuts are single-key only; modified shortcuts belong to the command layer.
        if (!key.getModifiers().isAnyModifierKeyDown())
        {
            if (c == 'S') { m_toolState.setActiveTool(EditorTool::Select); return true; }
            if (c == 'B') { m_toolState.setActiveTool(EditorTool::Split); return true; }
            if (c == 'R') { m_toolState.setActiveTool(EditorTool::Select); return true; }
            if (c == 'E') { m_toolState.setActiveTool(EditorTool::Eraser); return true; }
            if (c == 'D') { m_toolState.setActiveTool(EditorTool::Draw); return true; }
            if (c == 'G') { requestGlueSelected(); return true; }
            if (c == 'X') { m_toolState.setActiveTool(EditorTool::Stretch); return true; }
            if (c == 'M') { m_toolState.setActiveTool(EditorTool::Mute); return true; }
            if (c == 'Z') { m_toolState.setActiveTool(EditorTool::Zoom); return true; }
            if (c == 'T') { m_toolState.setActiveTool(EditorTool::TimeScrub); return true; }
        }

        // Copy / Cut / Paste / Duplicate
        if (key == juce::KeyPress('c', juce::ModifierKeys::ctrlModifier, 0))
        {
            copySelectedClipsToClipboard(false);
            return true;
        }
        if (key == juce::KeyPress('x', juce::ModifierKeys::ctrlModifier, 0))
        {
            copySelectedClipsToClipboard(true);
            return true;
        }
        if (key == juce::KeyPress('v', juce::ModifierKeys::ctrlModifier, 0))
        {
            // Paste the whole clipboard group right after the group's original
            // span, preserving relative positions and tracks.
            if (!m_clipboardClips.empty())
            {
                double groupEnd = 0.0;
                int    anchorTrack = std::numeric_limits<int>::max();
                for (const auto& c : m_clipboardClips)
                {
                    groupEnd = juce::jmax(groupEnd, c.endTime());
                    anchorTrack = juce::jmin(anchorTrack, c.trackIndex);
                }
                onClipPaste(groupEnd, anchorTrack);
            }
            return true;
        }
        if (key == juce::KeyPress('d', juce::ModifierKeys::ctrlModifier, 0))
        {
            duplicateSelectedClips();
            return true;
        }

        // Delete selected clips
        if (key == juce::KeyPress::deleteKey || key == juce::KeyPress::backspaceKey)
        {
            deleteSelectedRegions();
            return true;
        }

        return false;
    }

    // -----------------------------------------------------------------------
    // Tool handlers
    // -----------------------------------------------------------------------

    std::vector<juce::String> ArrangementViewCore::selectedEngineClipIds(const juce::String& preferred) const
    {
        std::vector<juce::String> result;
        for (const auto& id : m_selection.getSelectedIds())
        {
            const auto found = m_uuidToEngineId.find(id);
            if (found != m_uuidToEngineId.end()) result.push_back(found->second);
        }
        auto primary = std::find(result.begin(), result.end(), preferred);
        if (primary != result.end()) std::iter_swap(result.begin(), primary);
        return result;
    }

    void ArrangementViewCore::toggleTappedClip(const juce::Uuid& id)
    {
        m_pendingExclusiveOnRelease.reset();
        m_selection.toggleClip(id);
        const auto mapped = m_uuidToEngineId.find(id);
        const auto ids = selectedEngineClipIds(mapped == m_uuidToEngineId.end() ? juce::String{} : mapped->second);
        if (!ids.empty())
        {
            if (onClipGroupSelected) onClipGroupSelected(ids);
        }
        else if (onEngineClipSelectionCleared) onEngineClipSelectionCleared();
    }

    void ArrangementViewCore::handleSelectTool(const juce::MouseEvent& e)
    {
        auto* clip = findClipAt(e.getPosition());

        if (clip)
        {
            // The second finger may land on a selected clip while the first
            // owns a move transaction. Pinch navigation must win without
            // replacing the selected clip, starting a second transaction or
            // rebuilding the renderer under its captured pointer.
            if (e.source.getType() == juce::MouseInputSource::InputSourceType::touch)
            {
                int arrangementFingers = 0;
                for (const auto& source : juce::Desktop::getInstance().getMouseSources())
                    if (source.getType() == juce::MouseInputSource::InputSourceType::touch
                        && source.isDragging()
                        && source.getComponentUnderMouse() != nullptr
                        && (source.getComponentUnderMouse() == this
                            || isParentOf(source.getComponentUnderMouse())))
                        ++arrangementFingers;
                if (arrangementFingers > 1)
                {
                    cancelClipDragForTouchNavigation();
                    m_touchNavigationArmed = true;
                    return;
                }
            }
            if (e.mods.isRightButtonDown())
                return; // handled in mouseUp

            const bool isDuplicate = e.mods.isAltDown();

            if (isDuplicate)
            {
                // Alt+drag duplicates the current selection; do not toggle selection here.
                if (!m_selection.isSelected(clip->id))
                    m_selection.selectClip(clip->id);
            }
            else if (e.mods.isCtrlDown() || e.mods.isCommandDown())
            {
                // Ctrl toggles individual selection; it does not initiate a move.
                toggleTappedClip(clip->id);
                return;
            }
            else if (m_selection.isSelected(clip->id) && m_selection.getSelectionCount() > 1)
            {
                // Keep group while resolving click vs drag.
                m_pendingExclusiveOnRelease = clip->id;
            }
            else
            {
                m_pendingExclusiveOnRelease.reset();
                m_selection.setSelection({clip->id});
            }

            // Allow moving selected clips together without holding Ctrl.
            if (!e.mods.isRightButtonDown())
                startClipDrag(clip, e.getPosition(), e.mods);

            juce::StringArray selected;
            for (const auto& id : m_selection.getSelectedIds())
                selected.add(formatUuidShort(id));
            appendDebugLog("[postSelect] coreSelectionCount=" + juce::String(m_selection.getSelectionCount())
                + " selectedIds=" + selected.joinIntoString(","));

            if (m_engineClipManager != nullptr && onEngineClipSelected)
            {
                const auto mapped = m_uuidToEngineId.find(clip->id);
                if (mapped != m_uuidToEngineId.end())
                    if (auto* engineClip = m_engineClipManager->getClip(mapped->second))
                        onEngineClipSelected(*engineClip);
            }
        }
        else
        {
            if (e.source.getType() == juce::MouseInputSource::InputSourceType::touch)
            {
                // Resolve the tap on UP. Merely panning or beginning a
                // two-finger zoom must preserve the current clip group.
                m_pendingExclusiveOnRelease.reset();
                return;
            }

            // Marquee for MOUSE input only: one finger on touch pans the
            // timeline (see the gesture timer).
            if (e.source.getType() != juce::MouseInputSource::InputSourceType::touch)
            {
                if (!e.mods.isCtrlDown())
                    m_selection.deselectAll();

                m_marqueeHitGeometry.clear();
                m_marqueeHitGeometry.reserve(m_clipRenderers.size());
                for (const auto& renderer : m_clipRenderers)
                    if (renderer != nullptr)
                        m_marqueeHitGeometry.emplace_back(renderer->getClipId(), renderer->getBounds());

                m_rubberBand.startDrag(e.getPosition());
                if (onEngineClipSelectionCleared)
                    onEngineClipSelectionCleared();
            }
        }
    }

    void ArrangementViewCore::handleSplitTool(const juce::MouseEvent& e)
    {
        if (m_toolState.useTouchBladeSwipe()) return;
        auto* clip = findClipAt(e.getPosition());
        if (!clip || clip->locked || m_viewOnlyMode) return;
        const auto snapshot = *clip;
        const double splitTime = snapTimeToGrid(screenXToTime(e.x));
        const auto epoch = getTouchGestureEpoch();
        juce::Component::SafePointer<ArrangementViewCore> safe(this);
        juce::MessageManager::callAsync([safe,snapshot,splitTime,epoch]
        {
            if (safe && safe->getTouchGestureEpoch() == epoch
                && safe->getToolState().getActiveTool() == EditorTool::Split
                && !safe->getToolState().useTouchBladeSwipe())
                safe->performSplit(snapshot, splitTime);
        });
    }

    void ArrangementViewCore::performSplit(const ArrangementClipModel& clipSnapshot, double splitTime)
    {
        auto* clip = m_clipState.findClip(clipSnapshot.id);
        if (clip == nullptr || clip->locked || !canEditClipsNow())
            return;

        // The deferred blade command is tied to the source and geometry
        // the user actually aimed at, not a moved/replaced clip.
        if (clip->trackIndex != clipSnapshot.trackIndex
            || clip->startTime != clipSnapshot.startTime
            || clip->length != clipSnapshot.length
            || clip->sourcePath != clipSnapshot.sourcePath
            || clip->sourceOffset != clipSnapshot.sourceOffset
            || clip->sourceStartSample != clipSnapshot.sourceStartSample
            || clip->sourceEndSample != clipSnapshot.sourceEndSample
            || clip->timePitch.stretchRatio != clipSnapshot.timePitch.stretchRatio
            || clip->reversed != clipSnapshot.reversed)
            return;

        const auto splitResult = ClipSplitCore::splitClip(*clip, splitTime);
        if (!splitResult.valid)
            return;

        struct SplitUndoContext
        {
            ArrangementClipModel origVisual;
            ArrangementClipModel leftVisual;
            ArrangementClipModel rightVisual;
            std::set<juce::Uuid> preSelection;
            juce::ValueTree origEngineState;
            juce::ValueTree leftEngineState;
            juce::ValueTree rightEngineState;
            juce::ValueTree origAutomationState;
            DAW::ClipRegionPluginCore::ClipStateSnapshot origPluginState;
            DAW::AudioFileManager::CachedAudioHandle audioSnapshot;
            std::shared_ptr<const apex::vocaltune::ApexTuneIntegrationCore::EditSnapshot> tuning;
            apex::vocaltune::ApexTuneIntegrationCore* integration = nullptr;
            DAW::ClipID origEngineId;
            DAW::ClipID rightEngineId;
            int64_t splitSample = 0;
            bool hasEngine = false;
        };

        const auto origUuid = clip->id;
        auto ctx = std::make_shared<SplitUndoContext>();
        ctx->origVisual = *clip;
        ctx->leftVisual = splitResult.left;
        // The left fragment retains the original arrangement identity.  The
        // right fragment keeps the one generated by ClipSplitCore and is
        // retained in the command context for deterministic Redo.
        ctx->leftVisual.id = origUuid;
        ctx->rightVisual = splitResult.right;
        ctx->preSelection = m_selection.getSelectedIds();

        const bool partialEngineBridge = (m_engineClipManager != nullptr) != (m_engineAudioFiles != nullptr);
        if (partialEngineBridge)
            return;

        if (m_engineClipManager != nullptr && m_engineAudioFiles != nullptr)
        {
            const auto mapIt = m_uuidToEngineId.find(origUuid);
            if (mapIt == m_uuidToEngineId.end())
                return;

            if (!glueHasVocalTuneState) return;
            if (glueHasVocalTuneState(mapIt->second))
            {
                ctx->integration = editVocalTuneIntegration ? editVocalTuneIntegration() : nullptr;
                auto snapshot = std::make_shared<apex::vocaltune::ApexTuneIntegrationCore::EditSnapshot>();
                if (!ctx->integration || !glueTransportStopped || !glueTransportStopped()
                    || !ctx->integration->captureEditSnapshot(mapIt->second, *snapshot))
                {
                    if (onClipEditInfoChanged) onClipEditInfoChanged("Split: close Vocal Tune and finish its render first.");
                    return;
                }
                ctx->tuning = std::move(snapshot);
            }
            auto* original = m_engineClipManager->getClip(mapIt->second);
            if (original == nullptr)
                return;

            ctx->hasEngine = true;
            ctx->origEngineId = mapIt->second;
            ctx->origEngineState = original->getState();
            ctx->audioSnapshot = m_engineAudioFiles->getCachedAudioSnapshot(ctx->origEngineId);

            if (m_clipRegionPlugins != nullptr)
            {
                ctx->origPluginState = m_clipRegionPlugins->captureClipState(ctx->origEngineId);
                std::vector<juce::String> pluginInstanceIds;
                pluginInstanceIds.reserve(ctx->origPluginState.size());
                for (const auto& entry : ctx->origPluginState)
                    pluginInstanceIds.push_back(entry.instanceId);

                if (m_automationManager != nullptr)
                    ctx->origAutomationState = m_automationManager->captureClipAutomationState(
                        ctx->origEngineId, pluginInstanceIds);
            }
            else if (m_automationManager != nullptr)
            {
                ctx->origAutomationState = m_automationManager->captureClipAutomationState(
                    ctx->origEngineId);
            }

            auto leftState = ctx->origEngineState.createCopy();
            auto rightState = ctx->origEngineState.createCopy();
            auto* audioClip = dynamic_cast<DAW::AudioClip*>(original);

            const auto origStart = original->getStartPosition();
            const auto origLength = original->getLength();
            const auto origTimelineLength = audioClip != nullptr
                ? audioClip->getProcessedTimelineLength()
                : origLength;
            const auto origSourceOffset = original->getSourceOffset();
            const double sourceRate = juce::jmax(1.0,
                m_engineAudioFiles->getSourceSampleRate(ctx->origEngineId));
            const auto sourceTotalSamples = m_engineAudioFiles->getSourceNumSamples(ctx->origEngineId);
            const double totalTimelineSeconds = juce::jmax(0.000001, clip->visualLength());
            const double leftTimelineSeconds = juce::jmax(0.0, splitTime - clip->startTime);
            const double splitFraction = juce::jlimit(0.0, 1.0,
                                                       leftTimelineSeconds / totalTimelineSeconds);

            const auto leftEngineLength = (DAW::SamplePosition)std::llround(
                (double)origLength * splitFraction);
            const auto rightEngineLength = origLength - leftEngineLength;
            const auto leftTimelineLength = (DAW::SamplePosition)std::llround(
                (double)origTimelineLength * splitFraction);
            if (leftEngineLength <= 0 || rightEngineLength <= 0
                || leftTimelineLength <= 0 || leftTimelineLength >= origTimelineLength)
                return;
            const auto splitSample = origStart + leftTimelineLength;
            const auto rightSourceOffset = origSourceOffset
                + (DAW::SamplePosition)std::llround(
                    (double)leftEngineLength * (sourceRate / juce::jmax(1.0, m_engineSampleRate)));

            int64_t leftSourceStart = splitResult.left.sourceStartSample;
            int64_t leftSourceEnd = splitResult.left.sourceEndSample;
            int64_t rightSourceStart = splitResult.right.sourceStartSample;
            int64_t rightSourceEnd = splitResult.right.sourceEndSample;
            if (leftSourceEnd <= leftSourceStart || rightSourceEnd <= rightSourceStart)
            {
                leftSourceStart = juce::jmax<int64_t>(0, (int64_t)origSourceOffset);
                rightSourceStart = juce::jmax<int64_t>(leftSourceStart + 1,
                                                       (int64_t)rightSourceOffset);
                rightSourceEnd = juce::jmax<int64_t>(rightSourceStart + 1,
                    leftSourceStart + (int64_t)std::llround(
                        juce::jmax(0.0, clip->length) * sourceRate));
                if (sourceTotalSamples > 0)
                    rightSourceEnd = juce::jlimit<int64_t>(rightSourceStart + 1,
                                                           (int64_t)sourceTotalSamples,
                                                           rightSourceEnd);
                leftSourceEnd = rightSourceStart;
            }

            // Only allow splits whose source traversal and outer fades
            // remain identical under the modern identity playback path.
            if (ctx->tuning)
            {
                const auto& t = *ctx->tuning;
                const bool exact = audioClip && ctx->audioSnapshot && t.render.valid()
                    && t.cachedRenderVersion == t.state.renderVersion
                    && t.render.sampleRate == sourceRate
                    && sourceTotalSamples > 0
                    && t.render.audio->size() == static_cast<std::size_t>(sourceTotalSamples)
                    && t.state.sourceFile == audioClip->getSourceFile()
                    && audioClip->getSourceStartSample() == origSourceOffset
                    && origTimelineLength == origLength
                    && ClipSplitCore::preservesIdentityReadAtSplit(
                        origSourceOffset, audioClip->getSourceEndSample(), sourceTotalSamples,
                        leftSourceStart, leftSourceEnd, rightSourceStart, rightSourceEnd,
                        leftEngineLength, rightEngineLength, sourceRate, m_engineSampleRate,
                        audioClip->isReversed(), audioClip->getFadeInLength(), audioClip->getFadeOutLength())
                    && (audioClip->isReversed() || rightSourceStart == rightSourceOffset)
                    && !audioClip->hasBakedStereoMix()
                    && audioClip->getGain() == 1.0f && audioClip->getClipPan() == 0.0f
                    && !audioClip->getAutoCrossfadeState().hasAnyRange()
                    && audioClip->getTimePitchMode() != DAW::TimePitchModeIds::Resample
                    && DAW::SoundEngine::ApexFallbackTimePitchContractCore::isIdentityModernMode(
                        audioClip->getPitch(), audioClip->getFineTuneCents(), audioClip->getTimeStretch(),
                        audioClip->getFormantSemitones(), audioClip->getPreserveFormants())
                    && ctx->origPluginState.empty()
                    && ctx->origAutomationState.getNumChildren() == 0
                    && !ctx->audioSnapshot->hasReversibleNormalization();
                if (!exact)
                {
                    if (onClipEditInfoChanged) onClipEditInfoChanged("Split: this tuned clip needs the extended DSP path.");
                    return;
                }
            }

            auto leftOffset = origSourceOffset;
            auto rightOffset = rightSourceOffset;
            if (audioClip != nullptr && audioClip->isReversed())
            {
                if (leftSourceEnd <= leftSourceStart || rightSourceEnd <= rightSourceStart
                    || leftSourceStart != rightSourceEnd
                    || rightSourceStart != juce::jmax<int64_t>(origSourceOffset, audioClip->getSourceStartSample())
                    || (sourceTotalSamples > 0 && leftSourceEnd > sourceTotalSamples))
                    return;
                leftOffset = leftSourceStart;
                rightOffset = rightSourceStart;
            }
            leftState.setProperty("sourceOffset", (juce::int64)leftOffset, nullptr);
            leftState.setProperty("length", (juce::int64)leftEngineLength, nullptr);
            rightState.setProperty("startPosition", (juce::int64)splitSample, nullptr);
            rightState.setProperty("length", (juce::int64)rightEngineLength, nullptr);
            rightState.setProperty("sourceOffset", (juce::int64)rightOffset, nullptr);
            if (audioClip != nullptr)
            {
                leftState.setProperty("sourceStartSample", (juce::int64)leftSourceStart, nullptr);
                leftState.setProperty("sourceEndSample", (juce::int64)leftSourceEnd, nullptr);
                rightState.setProperty("sourceStartSample", (juce::int64)rightSourceStart, nullptr);
                rightState.setProperty("sourceEndSample", (juce::int64)rightSourceEnd, nullptr);
            }
            if (leftState.hasProperty("fadeOutLength"))
                leftState.setProperty("fadeOutLength", (juce::int64)0, nullptr);
            if (rightState.hasProperty("fadeInLength"))
                rightState.setProperty("fadeInLength", (juce::int64)0, nullptr);

            ctx->leftEngineState = leftState;
            ctx->rightEngineState = rightState;
            ctx->splitSample = (int64_t)splitSample;
        }
        else if (m_automationManager != nullptr)
        {
            ctx->origAutomationState = m_automationManager->captureClipAutomationState(
                origUuid.toString());
            ctx->splitSample = (int64_t)std::llround(
                splitTime * juce::jmax(1.0, m_engineSampleRate));
        }

        const auto restoreVisual = [this, ctx]()
        {
            juce::ScopedValueSetter<bool> suppressEngineCreation(m_suppressEngineClipCreation, true);
            m_clipState.beginBatch();
            if (m_clipState.findClip(ctx->rightVisual.id) != nullptr)
                m_clipState.removeClip(ctx->rightVisual.id);
            if (m_clipState.findClip(ctx->origVisual.id) != nullptr)
                m_clipState.updateClip(ctx->origVisual);
            else
                m_clipState.addClip(ctx->origVisual);
            m_clipState.endBatch();
            m_selection.setSelection(ctx->preSelection);
            rebuildClipRenderers();
        };

        const auto applyVisual = [this, ctx]()
        {
            juce::ScopedValueSetter<bool> suppressEngineCreation(m_suppressEngineClipCreation, true);
            m_clipState.beginBatch();
            if (m_clipState.findClip(ctx->origVisual.id) != nullptr)
                m_clipState.updateClip(ctx->leftVisual);
            else
                m_clipState.addClip(ctx->leftVisual);
            if (m_clipState.findClip(ctx->rightVisual.id) != nullptr)
                m_clipState.updateClip(ctx->rightVisual);
            else
                m_clipState.addClip(ctx->rightVisual);
            m_clipState.endBatch();

            // Keep the left selection identity stable.  The right fragment is
            // not implicitly selected, matching the pre-split selection set.
            m_selection.setSelection(ctx->preSelection);
            rebuildClipRenderers();
        };

        std::function<bool()> restoreOriginal;
        restoreOriginal = [this, ctx, restoreVisual]()
        {
            bool success = true;

            if (ctx->hasEngine)
            {
                juce::ScopedValueSetter<bool> syncGuard(m_syncingArrangementToEngine, true);

                if (m_clipRegionPlugins != nullptr)
                    m_clipRegionPlugins->removeAllEntriesForClip(ctx->rightEngineId);

                if (ctx->rightEngineId.isNotEmpty()
                    && ctx->rightEngineId != ctx->origEngineId)
                {
                    if (m_engineClipManager->getClip(ctx->rightEngineId) != nullptr
                        && !m_engineClipManager->deleteClip(ctx->rightEngineId))
                        success = false;
                    if (ctx->tuning && !m_engineClipManager->getClip(ctx->rightEngineId))
                        ctx->integration->onClipDeleted(ctx->rightEngineId);
                    m_engineAudioFiles->unloadClip(ctx->rightEngineId);
                }

                auto* original = m_engineClipManager->getClip(ctx->origEngineId);
                if (original == nullptr)
                    original = m_engineClipManager->recreateClipFromStateWithId(
                        ctx->origEngineState, ctx->origEngineId);

                if (original == nullptr)
                {
                    success = false;
                }
                else
                {
                    {
                        // Same short critical section as clip creation. Never hold
                        // it over plugin work, listener calls or visual rebuilds.
                        const juce::ScopedLock editLock(m_engineClipManager->getLock());
                        original->restoreState(ctx->origEngineState);
                    }
                    m_uuidToEngineId[ctx->origVisual.id] = ctx->origEngineId;

                    if (m_clipRegionPlugins != nullptr)
                    {
                        if (m_pluginFormatManager != nullptr)
                            success = m_clipRegionPlugins->restoreClipState(
                                ctx->origEngineId, ctx->origPluginState,
                                *m_pluginFormatManager) && success;
                        else if (!ctx->origPluginState.empty())
                            success = false;
                        else
                            m_clipRegionPlugins->removeAllEntriesForClip(ctx->origEngineId);
                    }
                }

                m_uuidToEngineId.erase(ctx->rightVisual.id);
                if (ctx->audioSnapshot != nullptr && original != nullptr
                    && m_engineAudioFiles->getCachedAudioSnapshot(ctx->origEngineId) == nullptr)
                    m_engineAudioFiles->shareSnapshotForClip(ctx->audioSnapshot, ctx->origEngineId);
            }

            if (m_automationManager != nullptr && ctx->origAutomationState.isValid())
            {
                const auto originalAutomationId = ctx->hasEngine
                    ? ctx->origEngineId : ctx->origVisual.id.toString();
                const auto rightAutomationId = ctx->hasEngine
                    ? ctx->rightEngineId : ctx->rightVisual.id.toString();
                success = m_automationManager->restoreClipAutomationState(
                    ctx->origAutomationState,
                    { originalAutomationId, rightAutomationId }) && success;
            }

            restoreVisual();
            return success;
        };

        const auto applyVisualAndPublish = [this, ctx, applyVisual]()
        {
            applyVisual();
            if (ctx->hasEngine)
                m_uuidToEngineId[ctx->rightVisual.id] = ctx->rightEngineId;
        };

        const auto shouldFail = [this](const juce::String& stage)
        {
            return splitTransactionFailureInjector != nullptr
                && splitTransactionFailureInjector(stage);
        };

        std::function<bool(const DAW::ClipID&)> applySplit;
        applySplit = [this, ctx, restoreOriginal, applyVisualAndPublish, shouldFail](const DAW::ClipID& requestedRightId)
        {
            if (!ctx->hasEngine)
            {
                if (m_automationManager != nullptr && ctx->origAutomationState.isValid())
                    if (!m_automationManager->applySplitClipAutomation(
                            ctx->origAutomationState,
                            ctx->origVisual.id.toString(),
                            ctx->rightVisual.id.toString(),
                            ctx->splitSample))
                    {
                        (void)restoreOriginal();
                        return false;
                    }
                applyVisualAndPublish();
                return true;
            }

            bool success = true;
            juce::ScopedValueSetter<bool> syncGuard(m_syncingArrangementToEngine, true);

            if (ctx->rightEngineId.isNotEmpty()
                && ctx->rightEngineId != ctx->origEngineId)
            {
                if (m_clipRegionPlugins != nullptr)
                    m_clipRegionPlugins->removeAllEntriesForClip(ctx->rightEngineId);
                if (m_engineClipManager->getClip(ctx->rightEngineId) != nullptr
                    && !m_engineClipManager->deleteClip(ctx->rightEngineId))
                    success = false;
                m_engineAudioFiles->unloadClip(ctx->rightEngineId);
            }

            auto* original = m_engineClipManager->getClip(ctx->origEngineId);
            if (original == nullptr)
                original = m_engineClipManager->recreateClipFromStateWithId(
                    ctx->origEngineState, ctx->origEngineId);

            if (original == nullptr)
                success = false;

            DAW::Clip* right = nullptr;
            if (success)
            {
                {
                    const juce::ScopedLock editLock(m_engineClipManager->getLock());
                    original->restoreState(ctx->leftEngineState);
                }

                if (m_clipRegionPlugins != nullptr)
                {
                    if (m_pluginFormatManager != nullptr)
                        success = m_clipRegionPlugins->restoreClipState(
                            ctx->origEngineId, ctx->origPluginState,
                            *m_pluginFormatManager);
                    else if (!ctx->origPluginState.empty())
                        success = false;
                    else
                        m_clipRegionPlugins->removeAllEntriesForClip(ctx->origEngineId);
                }

                const auto targetRightId = requestedRightId.isNotEmpty()
                    ? requestedRightId
                    : ctx->rightEngineId;
                right = m_engineClipManager->recreateClipFromStateWithId(
                    ctx->rightEngineState, targetRightId);
                if (right == nullptr)
                    success = false;
                else if (ctx->rightEngineId.isEmpty())
                    ctx->rightEngineId = right->getID();
                else if (right->getID() != ctx->rightEngineId)
                    success = false;
            }

            if (success && ctx->audioSnapshot != nullptr)
                m_engineAudioFiles->shareSnapshotForClip(ctx->audioSnapshot, ctx->rightEngineId);

            if (success && shouldFail("engine"))
                success = false;

            std::vector<std::pair<juce::String, juce::String>> pluginInstanceMap;
            if (success && m_clipRegionPlugins != nullptr)
            {
                if (m_pluginFormatManager != nullptr)
                    success = m_clipRegionPlugins->restoreClipState(
                        ctx->rightEngineId, ctx->origPluginState,
                        *m_pluginFormatManager, false);
                else if (!ctx->origPluginState.empty())
                    success = false;
                else
                    m_clipRegionPlugins->removeAllEntriesForClip(ctx->rightEngineId);

                if (success)
                    pluginInstanceMap = m_clipRegionPlugins->getInstanceIdMapping(
                        ctx->origPluginState, ctx->rightEngineId);
            }

            if (success && shouldFail("plugins"))
                success = false;

            if (success && m_automationManager != nullptr && ctx->origAutomationState.isValid())
            {
                success = m_automationManager->applySplitClipAutomation(
                    ctx->origAutomationState,
                    ctx->origEngineId,
                    ctx->rightEngineId,
                    ctx->splitSample,
                    pluginInstanceMap);
            }

            if (success && shouldFail("automation"))
                success = false;

            if (success && ctx->tuning)
                success = ctx->integration->cloneEditSnapshotForSplit(
                    ctx->origEngineId, ctx->rightEngineId, *ctx->tuning);
            if (success && shouldFail("tuning"))
                success = false;

            if (success)
            {
                m_uuidToEngineId[ctx->origVisual.id] = ctx->origEngineId;
                m_uuidToEngineId[ctx->rightVisual.id] = ctx->rightEngineId;
                if (shouldFail("maps"))
                {
                    (void)restoreOriginal();
                    return false;
                }
                applyVisualAndPublish();
                return true;
            }

            (void)restoreOriginal();
            return false;
        };

        if (!applySplit({}))
            return;

        // Vocal Tune edits can occur outside the arrangement history. A
        // subsequent Undo/Redo must not delete or overwrite those edits.
        const auto safe = juce::Component::SafePointer<ArrangementViewCore>(this);
        auto* manager = m_engineClipManager;
        auto* files = m_engineAudioFiles;
        const auto project = glueProjectFile ? glueProjectFile() : juce::File();
        const bool hasProjectScope = bool(glueProjectFile);
        const auto canReplay = [safe, ctx, manager, files, project, hasProjectScope](bool undo)
        {
            if (!safe || safe->m_viewOnlyMode) return false;
            if (!ctx->hasEngine) return true;
            if (safe->m_engineClipManager != manager || safe->m_engineAudioFiles != files
                || (hasProjectScope && (!safe->glueProjectFile || safe->glueProjectFile() != project))
                || !safe->canEditClipsNow()
                || !safe->glueHasVocalTuneState)
                return false;
            if (ctx->tuning)
            {
                if (!safe->editVocalTuneIntegration || safe->editVocalTuneIntegration() != ctx->integration
                    || !safe->glueTransportStopped || !safe->glueTransportStopped()
                    || !ctx->integration->matchesEditSnapshot(ctx->origEngineId, *ctx->tuning)
                    || (undo ? !ctx->integration->matchesEditSnapshot(ctx->rightEngineId, *ctx->tuning)
                             : ctx->integration->hasEditingState(ctx->rightEngineId)))
                    return false;
            }
            else if (safe->glueHasVocalTuneState(ctx->origEngineId)
                     || safe->glueHasVocalTuneState(ctx->rightEngineId))
                return false;
            if (!manager || !files || !manager->getClip(ctx->origEngineId)
                || !safe->playlistClipUnlocked(ctx->origEngineId)
                || !safe->playlistClipUnlocked(ctx->rightEngineId)) return false;
            auto matches=[&](const DAW::ClipID& id,const juce::ValueTree& state)
            {
                const auto* live=manager->getClip(id);
                if (!live) return false;
                auto actual=live->getState().createCopy();
                auto expected=state.createCopy();
                expected.setProperty("id",id,nullptr);
                actual.removeProperty("selected",nullptr);
                expected.removeProperty("selected",nullptr);
                if (!actual.isEquivalentTo(expected)) return false;
                if (ctx->audioSnapshot)
                {
                    const auto pcm=files->getCachedAudioSnapshot(id);
                    if (!pcm || &pcm->getBufferRef()!=&ctx->audioSnapshot->getBufferRef()
                        || pcm->sampleRate!=ctx->audioSnapshot->sampleRate) return false;
                }
                return true;
            };
            if (!matches(ctx->origEngineId,undo?ctx->leftEngineState:ctx->origEngineState))
                return false;
            if (undo) return matches(ctx->rightEngineId,ctx->rightEngineState);
            return !manager->getClip(ctx->rightEngineId)
                && !files->getCachedAudioSnapshot(ctx->rightEngineId)
                && (!safe->m_clipRegionPlugins || !safe->m_clipRegionPlugins->hasPluginsForClip(ctx->rightEngineId))
                && (!safe->m_automationManager
                    || safe->m_automationManager->captureClipAutomationState(ctx->rightEngineId).getNumChildren()==0);
        };
        const auto redoFn = [applySplit, ctx, canReplay]() mutable
        {
            return canReplay(false) && applySplit(ctx->rightEngineId);
        };
        const auto undoFn = [restoreOriginal, canReplay]() mutable
        {
            return canReplay(true) && restoreOriginal();
        };

        m_undo.executeCommand(std::make_unique<CheckedLambdaArrangementCommand>(
            "Split Clip", redoFn, undoFn, /*alreadyApplied*/ true));
        repaint();
    }

    void ArrangementViewCore::handleEraserTool(const juce::MouseEvent& e)
    {
        if (!canEditClipsNow() || e.mods.isPopupMenu()) return;
        const auto* hit = findClipAt(e.getPosition());
        if (!hit || hit->locked) return;
        const auto hitId = hit->id;
        const bool group = m_selection.isSelected(hitId) && m_selection.getSelectionCount() > 1;
        const auto targets = group ? m_selection.getSelectedIds() : std::set<juce::Uuid>{hitId};

        // Capture the intent at the tap. A queued callback must never erase a
        // different selection or part of a locked/replaced group.
        if (m_engineClipManager)
        {
            std::map<juce::Uuid, DAW::ClipID> expected;
            for (const auto& id : targets)
            {
                const auto found = m_uuidToEngineId.find(id);
                if (found == m_uuidToEngineId.end()) return;
                expected.emplace(id, found->second);
            }
            juce::Component::SafePointer<ArrangementViewCore> safe(this);
            juce::MessageManager::callAsync([safe, group, targets, expected, manager = m_engineClipManager]
            {
                if (!safe || safe->m_engineClipManager != manager || !safe->canEditClipsNow()
                    || (group && safe->m_selection.getSelectedIds() != targets)) return;
                std::vector<ArrangementClipModel> snapshots;
                for (const auto& entry : expected)
                {
                    const auto live = safe->m_uuidToEngineId.find(entry.first);
                    const auto* model = safe->m_clipState.findClip(entry.first);
                    if (!model || live == safe->m_uuidToEngineId.end() || live->second != entry.second) return;
                    snapshots.push_back(*model);
                }
                safe->deleteAudioSnapshotsChecked(snapshots, group ? "Erase Clips" : "Erase Clip");
            });
            return;
        }
        if (group)
        {
            for (const auto& id : targets)
            {
                const auto* model = m_clipState.findClip(id);
                if (!model || model->locked) return;
            }
            deleteSelectedRegions();
            return;
        }
        const ArrangementClipModel snapshot = *hit;
        m_undo.executeCommand(std::make_unique<LambdaArrangementCommand>(
            "Erase Clip",
            [this, snapshot]() { m_selection.deselectClip(snapshot.id); ClipEraserCore::eraseClip(m_clipState, snapshot.id); },
            [this, snapshot]() { m_clipState.addClip(snapshot); m_selection.deselectAll(); m_selection.selectClip(snapshot.id); }));
    }

    void ArrangementViewCore::handleDrawTool(const juce::MouseEvent& e)
    {
        if (e.mods.isRightButtonDown())
            return;

        if (isAutomationComponentAt(e.getPosition()) || isAutomationInteractionBlockingClipAt(e.getPosition()))
            return;

        // Use the same coordinate mapping as the rendered lanes. A virtual
        // playlist take or a click above the ruler cannot create a new clip.
        const int trackIndex = getLaneIndexForY(e.y);

        const int firstTrack = m_engineTrackManager && m_engineTrackManager->hasMasterTrack() ? 1 : 0;
        const int laneCount = m_engineTrackManager ? m_engineTrackManager->getNumTracks() + firstTrack : getArrangementTrackCount();
        if (trackIndex < firstTrack || trackIndex >= laneCount || findClipAt(e.getPosition())) return;
        if (m_engineClipManager != nullptr) return; // no phantom source-less audio clip

        double startTime = juce::jmax(0.0, snapTimeToGrid(screenXToTime(e.x)));
        double length = 4.0; // default 4 seconds

        auto newClip = ArrangementClipModel::createNew(trackIndex, startTime, length);
        newClip.clipName = "New Clip";
        newClip.colour = juce::Colour(0xFFFF1678);

        m_undo.executeCommand(std::make_unique<LambdaArrangementCommand>(
            "Draw Clip",
            [this, newClip]() { m_clipState.addClip(newClip); },
            [this, newClip]() { m_selection.deselectClip(newClip.id); m_clipState.removeClip(newClip.id); }));
    }

    void ArrangementViewCore::handleGlueTool(const juce::MouseEvent& e)
    {
        auto* hit = findClipAt(e.getPosition());
        if (!hit || !m_selection.isSelected(hit->id)) return;
        requestGlueSelected();
    }

    void ArrangementViewCore::requestGlueSelected()
    {
        using namespace GlueRender;
        auto message = [this](const juce::String& text)
        {
            if (onClipEditInfoChanged) onClipEditInfoChanged(text);
            juce::AlertWindow::showMessageBoxAsync(juce::AlertWindow::WarningIcon, "APEX Glue", text);
        };
        if (m_viewOnlyMode || glueRenderBusy || m_voiceCleanerBusy) return;
        // Glue snapshots only committed edit state, not a half-finished trim.
        cancelOutstandingClipEdits();
        if (!m_engineClipManager || !m_engineAudioFiles || !glueTransportStopped
            || !glueProjectFile || !glueHasVocalTuneState || !glueTransportStopped())
        {
            message("Stop playback and recording before consolidating.");
            return;
        }
        const auto project = glueProjectFile();
        if (!project.existsAsFile())
        {
            message("Save the project before consolidating audio.");
            return;
        }
        std::vector<DAW::ClipID> ids;
        for (const auto& uuid : m_selection.getSelectedIds())
        {
            const auto mapped = m_uuidToEngineId.find(uuid);
            if (mapped == m_uuidToEngineId.end())
            {
                message("Every selected clip must contain loaded audio.");
                return;
            }
            ids.push_back(mapped->second);
        }
        auto locked = [this](const DAW::ClipID& id)
        {
            for (const auto& mapping : m_uuidToEngineId)
                if (mapping.second == id)
                    if (auto* model = m_clipState.findClip(mapping.first))
                        return model->locked;
            return true;
        };
        auto* tuning = editVocalTuneIntegration ? editVocalTuneIntegration() : nullptr;
        auto* clips = m_engineClipManager;
        auto* files = m_engineAudioFiles;
        const auto selection = preflightSelection(*m_engineClipManager, *m_engineAudioFiles,
            ids, locked, glueHasVocalTuneState, m_automationManager, m_clipRegionPlugins,
            staticJobFrameLimit, tuning);
        if (!selection.valid())
        {
            message(selection.error);
            return;
        }

        const auto rate = m_engineSampleRate;
        const auto output = project.getParentDirectory().getChildFile("_APEX_Processed")
            .getChildFile("Glue_" + juce::Uuid().toString() + ".wav");
        const juce::Component::SafePointer<ArrangementViewCore> safe(this);
        glueRenderBusy = true;
        if (onClipEditInfoChanged) onClipEditInfoChanged("Glue: rendering selection...");
        std::thread([safe, project, rate, ids, selection, output, tuning, clips, files]()
        {
            auto result = std::make_shared<StaticJobResult>();
            try { *result = renderStaticSelection(selection, rate, output); }
            catch (...) { result->error = "Glue: offline render failed. Original clips unchanged."; }
            const bool posted = juce::MessageManager::callAsync([safe, project, rate, ids, selection, output, result, tuning, clips, files]()
            {
                if (!safe) { output.deleteFile(); return; }
                auto& view = *safe.getComponent();
                view.glueRenderBusy = false;
                auto fail = [&](const juce::String& error)
                {
                    output.deleteFile();
                    if (view.onClipEditInfoChanged) view.onClipEditInfoChanged(error);
                    juce::AlertWindow::showMessageBoxAsync(juce::AlertWindow::WarningIcon, "APEX Glue", error);
                };
                auto guard = [safe, project, rate, tuning, clips, files]()
                {
                    return safe && !safe->m_viewOnlyMode && safe->glueTransportStopped
                        && safe->glueTransportStopped() && safe->glueProjectFile
                        && safe->glueProjectFile() == project && safe->m_engineSampleRate == rate
                        && safe->m_engineClipManager == clips && safe->m_engineAudioFiles == files
                        && (!tuning || (safe->editVocalTuneIntegration && safe->editVocalTuneIntegration() == tuning));
                };
                if (!result->valid()) { fail(result->error); return; }
                if (!guard() || !view.m_engineClipManager || !view.m_engineAudioFiles)
                {
                    fail("Glue: project or transport changed during rendering.");
                    return;
                }
                auto lockedNow = [&view](const DAW::ClipID& id)
                {
                    for (const auto& mapping : view.m_uuidToEngineId)
                        if (mapping.second == id)
                            if (auto* model = view.m_clipState.findClip(mapping.first)) return model->locked;
                    return true;
                };
                const auto current = preflightSelection(*view.m_engineClipManager,
                    *view.m_engineAudioFiles, ids, lockedNow, view.glueHasVocalTuneState,
                    view.m_automationManager, view.m_clipRegionPlugins, staticJobFrameLimit, tuning);
                if (!current.valid()) { fail(current.error); return; }
                auto noExternalEffects = [safe](const DAW::ClipID& id)
                {
                    return safe && safe->m_clipRegionPlugins && safe->m_automationManager
                        && !safe->m_clipRegionPlugins->hasPluginsForClip(id)
                        && safe->m_automationManager->captureClipAutomationState(id).getNumChildren() == 0;
                };
                auto transaction = std::make_unique<ClipGlueTransaction>(*view.m_engineClipManager,
                    *view.m_engineAudioFiles, selection.originals, result->staged, result->prepared,
                    tuning, noExternalEffects);
                auto changed = [safe, ids](bool applied, const DAW::ClipID& merged)
                {
                    if (!safe) return;
                    std::set<juce::Uuid> selected;
                    for (const auto& mapping : safe->m_uuidToEngineId)
                        if (applied ? mapping.second == merged
                                    : std::find(ids.begin(), ids.end(), mapping.second) != ids.end())
                            selected.insert(mapping.first);
                    safe->m_selection.setSelection(selected);
                    safe->refreshAutoCrossfadesForAllTracks();
                    if (safe->onClipEditInfoChanged)
                        safe->onClipEditInfoChanged(applied ? "Glue: consolidated audio" : "Glue: original clips restored");
                };
                auto command = std::make_unique<GlueHistoryCommand>(std::move(transaction), guard, changed);
                if (!DAW::CommandManager::getInstance().executeChecked(std::move(command)))
                    fail("Glue: clips changed during rendering. Original audio preserved.");
            });
            if (!posted) output.deleteFile();
        }).detach();
    }

    void ArrangementViewCore::handleMuteTool(const juce::MouseEvent& e)
    {
        auto* clip = findClipAt(e.getPosition());
        if (clip && !clip->locked && !m_viewOnlyMode)
        {
            const bool before = clip->muted;
            const bool after  = !before;
            const juce::Uuid id = clip->id;

            auto apply = [this, id](bool m)
            {
                if (auto* cc = m_clipState.findClip(id))
                {
                    cc->muted = m;
                    cc->bumpWaveformVisualVersion();
                    m_clipState.updateClip(*cc);
                    syncClipToEngine(*cc);
                }
            };

            m_undo.executeCommand(std::make_unique<LambdaArrangementCommand>(
                after ? "Mute Clip" : "Unmute Clip",
                [apply, after]()  { apply(after);  },
                [apply, before]() { apply(before); }));
        }
    }

    // -----------------------------------------------------------------------
    // Helpers
    // -----------------------------------------------------------------------

    juce::Rectangle<int> ArrangementViewCore::getViewportVisibleBounds() const
    {
        int viewW = getWidth();
        int viewH = getHeight();
        if (auto* viewport = findParentComponentOfClass<juce::Viewport>())
        {
            viewW = juce::jmax(1, viewport->getViewWidth());
            viewH = juce::jmax(1, viewport->getViewHeight());
        }

        return { m_viewportScrollX, m_viewportScrollY, viewW, viewH };
    }

    juce::Rectangle<int> ArrangementViewCore::getViewportPaintBounds() const
    {
        const auto visible = getViewportVisibleBounds();
       #if JUCE_ANDROID && defined(JUCE_APEX_OPAQUE_IMAGE_BLIT)
        if (m_paintingViewportOverscan)
            return visible.expanded(visible.getWidth() / 2, 0).getIntersection(getLocalBounds());
       #endif
        return visible;
    }

    bool ArrangementViewCore::shouldShowClipRenderer(const ClipRenderCore& renderer) const
    {
        // Keep active edits alive if the user drags an item across a viewport
        // edge.  This is visual culling only; the authoritative clip model is
        // never removed or changed by visibility.
        if (m_drag.active || renderer.isEditGestureActive())
            return true;

        const auto bounds = renderer.getBounds();
        // A model-only edit must not hide a previously prepared clip inside
        // the guard. Inserts and bounds changes invalidate the guard first.
        return (renderer.isVisible() && m_clipVisibilityGuard.intersects(bounds))
            || ArrangementClipLodPolicy::intersectsViewport(bounds,
                getViewportVisibleBounds(), m_zoom.getTrackHeightPx());
    }

    void ArrangementViewCore::updateClipRendererVisibility(ClipBoundsUpdate update)
    {
        const auto viewport = getViewportVisibleBounds();
        if (update == ClipBoundsUpdate::none && m_inViewportScroll
            && !m_drag.active && m_clipVisibilityGuard.contains(viewport))
            return;

        const int trackHeight = m_zoom.getTrackHeightPx();
        const auto region = ArrangementClipLodPolicy::renderRegion(viewport, trackHeight);
        auto guard = ArrangementClipLodPolicy::visibilityGuard(viewport, getWidth(), trackHeight);
        for (auto& renderer : m_clipRenderers)
        {
            if (renderer == nullptr)
                continue;

            const auto* clip = renderer->getClip();
            const auto oldBounds = renderer->getBounds();
            auto nextBounds = oldBounds;
            if (clip != nullptr)
            {
                if (update == ClipBoundsUpdate::time)
                    nextBounds = oldBounds.withX(timeToScreenX(clip->startTime))
                        .withWidth(juce::jmax(4, timeToScreenX(clip->visualLength())));
                else if (update == ClipBoundsUpdate::all)
                    nextBounds = projectClipBounds(*clip);
            }
            const bool wasVisible = renderer->isVisible();
            const bool shouldBeVisible = m_drag.active || renderer->isEditGestureActive()
                                          || region.intersects(nextBounds);
            if (!shouldBeVisible)
                ArrangementClipLodPolicy::excludeHiddenClip(guard, viewport, nextBounds, trackHeight);
            if (m_inViewportScroll)
            {
                TimelinePaintMetrics::inc(TimelinePaintMetrics::arrangementScrollClipIterations);
                if (wasVisible != shouldBeVisible)
                    TimelinePaintMetrics::inc(TimelinePaintMetrics::arrangementScrollVisibilityChanges);
            }
            // Project hidden clips before showing them so the old bounds
            // never dirty another area during a zoom transaction.
            if (wasVisible && !shouldBeVisible)
                renderer->setVisible(false);
            if (nextBounds != oldBounds)
                renderer->setBounds(nextBounds);
            if (!wasVisible && shouldBeVisible)
                renderer->setVisible(true);

            if (TimelinePaintMetrics::active.load(std::memory_order_relaxed)
                && !shouldBeVisible)
                TimelinePaintMetrics::clipsCulled.fetch_add(1);

            // Waveform work is activated only after the renderer enters the
            // visible/overscanned region and only when the current LOD needs it.
            // Tiny or non-audio clips therefore never start a cache worker just
            // because their renderer exists.
            if (shouldBeVisible && renderer->shouldRenderWaveform()
                && clip != nullptr && !clip->sourcePath.empty()
                && renderer->needsWaveformUpdate())
            {
                if (m_inViewportScroll)
                    TimelinePaintMetrics::inc(TimelinePaintMetrics::arrangementScrollWaveformRefreshes);
                renderer->refresh();
            }
        }
        // An active drag can force offscreen clips visible. Re-evaluate
        // once after the drag so that temporary visibility is retired.
        m_clipVisibilityGuard = m_drag.active ? juce::Rectangle<int>() : guard;
    }

    void ArrangementViewCore::updateRubberBandSelection(const juce::Rectangle<int>& bounds)
    {
        std::set<juce::Uuid> selectedIds;
        if (!m_marqueeHitGeometry.empty())
        {
            for (const auto& entry : m_marqueeHitGeometry)
                if (bounds.intersects(entry.second))
                    selectedIds.insert(entry.first);
        }
        else
        {
            for (const auto& renderer : m_clipRenderers)
                if (renderer != nullptr && bounds.intersects(renderer->getBounds()))
                    selectedIds.insert(renderer->getClipId());
        }

        // ArrangementSelectionCore suppresses notification when the
        // intersected set has not changed, keeping stationary marquee updates
        // out of the renderer/repaint hot path.
        m_selection.setSelection(selectedIds);
    }

    ClipRenderCore* ArrangementViewCore::findClipRendererAt(juce::Point<int> pos)
    {
        for (auto& renderer : m_clipRenderers)
        {
            if (renderer->getBounds().contains(pos))
                return renderer.get();
        }
        return nullptr;
    }

    ClipRenderCore* ArrangementViewCore::findClipRendererFor(const juce::Uuid& clipId) const
    {
        const auto it = m_rendererByClipId.find(clipId);
        return it != m_rendererByClipId.end() ? it->second : nullptr;
    }

    void ArrangementViewCore::refreshAutoCrossfadesForTrack(int trackIndex)
    {
        if (m_engineClipManager == nullptr || trackIndex < 0)
            return;

        struct PendingPlan
        {
            const ArrangementClipModel* model = nullptr;
            DAW::SoundEngine::ClipCrossfadeState state;
        };

        std::vector<PendingPlan> plans;
        for (auto* model : m_clipState.clipsOnTrack(trackIndex))
        {
            if (model == nullptr)
                continue;

            const auto mapped = m_uuidToEngineId.find(model->id);
            if (mapped == m_uuidToEngineId.end())
                continue;

            if (dynamic_cast<DAW::AudioClip*>(m_engineClipManager->getClip(mapped->second)) == nullptr)
                continue;

            plans.push_back({ model, {} });
        }

        // Crossfade ownership is deterministic: clips are ordered by timeline
        // start, then stable UUID.  Only adjacent audio clips on a track form a
        // relationship, so three-way overlaps cannot create ambiguous fan-in.
        std::sort(plans.begin(), plans.end(), [](const PendingPlan& a, const PendingPlan& b)
        {
            if (a.model->startTime != b.model->startTime)
                return a.model->startTime < b.model->startTime;
            return a.model->id.toString() < b.model->id.toString();
        });

        const double sampleRate = juce::jmax(1.0, m_engineSampleRate);
        const auto toTimelineSample = [sampleRate](double seconds) noexcept -> DAW::SamplePosition
        {
            return (DAW::SamplePosition)std::llround(juce::jmax(0.0, seconds) * sampleRate);
        };

        for (size_t i = 0; i + 1 < plans.size(); ++i)
        {
            const auto& left  = *plans[i].model;
            const auto& right = *plans[i + 1].model;
            const auto leftStart  = toTimelineSample(left.startTime);
            const auto leftEnd    = juce::jmax(leftStart + (DAW::SamplePosition)1,
                                               toTimelineSample(left.endTime()));
            const auto rightStart = toTimelineSample(right.startTime);
            const auto rightEnd   = juce::jmax(rightStart + (DAW::SamplePosition)1,
                                               toTimelineSample(right.endTime()));

            // The earlier clip owns the cosine fade-out and the later clip
            // owns the sine fade-in.  The overlap is the exact intersection;
            // no fixed duration, stale edge length, or manual curve mutation.
            DAW::SoundEngine::ApexClipCrossfadeCore::prepareAdjacentRelationship(
                { leftStart, leftEnd },
                { rightStart, rightEnd },
                plans[i].state,
                plans[i + 1].state);
        }

        // Publish the complete prepared state only after all relationships have
        // been derived.  The AudioClip setter uses a bounded atomic seqlock so
        // the callback never reads a partially written range.
        for (const auto& plan : plans)
        {
            const auto mapped = m_uuidToEngineId.find(plan.model->id);
            if (mapped == m_uuidToEngineId.end())
                continue;

            if (auto* audioClip = dynamic_cast<DAW::AudioClip*>(
                    m_engineClipManager->getClip(mapped->second)))
                audioClip->setAutoCrossfadeRanges(plan.state);
        }
    }

    void ArrangementViewCore::refreshAutoCrossfadesForAllTracks()
    {
        if (m_engineClipManager == nullptr)
            return;

        std::set<int> trackIndices;
        for (const auto& model : m_clipState.allClips())
            trackIndices.insert(model.trackIndex);

        for (const int trackIndex : trackIndices)
            refreshAutoCrossfadesForTrack(trackIndex);
    }

    void ArrangementViewCore::syncClipToEngine(const ArrangementClipModel& clip)
    {
        if (m_engineClipManager == nullptr)
            return;

        const auto it = m_uuidToEngineId.find(clip.id);
        if (it == m_uuidToEngineId.end())
            return;

        auto* baseClip = m_engineClipManager->getClip(it->second);
        auto* audioClip = dynamic_cast<DAW::AudioClip*>(baseClip);
        if (audioClip == nullptr)
            return;

        // Keep the engine's canonical name (and therefore Clip Properties)
        // synchronized with Radial/Classic Rename and Undo/Redo.
        if (audioClip->getName() != juce::String(clip.clipName))
            audioClip->setName(juce::String(clip.clipName));
        audioClip->setStartPosition((DAW::SamplePosition) std::llround(clip.startTime * m_engineSampleRate));
        audioClip->setLength(juce::jmax((DAW::SamplePosition) 1,
                            (DAW::SamplePosition) std::llround(clip.length * m_engineSampleRate)));

        const double srcRate = (m_engineAudioFiles != nullptr)
            ? m_engineAudioFiles->getSourceSampleRate(audioClip->getID())
            : m_engineSampleRate;

        audioClip->setSourceOffset(juce::jmax((DAW::SamplePosition) 0,
                                   (DAW::SamplePosition) std::llround(clip.sourceOffset * srcRate)));
        audioClip->setGain(clip.gain);
        audioClip->setMuted(clip.muted
            || (!m_clipAuditionSoloId.isNull() && clip.id != m_clipAuditionSoloId));
        audioClip->setFadeInLength((DAW::SamplePosition) std::llround(clip.fadeInLength * m_engineSampleRate));
        audioClip->setFadeOutLength((DAW::SamplePosition) std::llround(clip.fadeOutLength * m_engineSampleRate));
        if (audioClip->getFadeInCurve() != int(clip.fadeInCurve))
            audioClip->setFadeInCurve(int(clip.fadeInCurve));
        if (audioClip->getFadeOutCurve() != int(clip.fadeOutCurve))
            audioClip->setFadeOutCurve(int(clip.fadeOutCurve));

        const int masterOffset = (m_engineTrackManager != nullptr && m_engineTrackManager->hasMasterTrack()) ? 1 : 0;
        const int engineTrackIndex = clip.trackIndex - masterOffset;
        if (m_engineTrackManager != nullptr && engineTrackIndex >= 0 && engineTrackIndex < m_engineTrackManager->getNumTracks())
            if (auto* t = m_engineTrackManager->getTrack(engineTrackIndex))
                audioClip->setTrackID(t->getID());

        ClipTimePitchBridgeCore::pushToAudioClip(clip, audioClip);
    }

    ArrangementClipModel* ArrangementViewCore::findClipAt(juce::Point<int> pos)
    {
        auto* renderer = findClipRendererAt(pos);
        if (renderer)
        {
            return m_clipState.findClip(renderer->getClipId());
        }
        return nullptr;
    }

    double ArrangementViewCore::screenXToTime(int x) const
    {
        return m_zoom.xToTime((double)x);
    }

    int ArrangementViewCore::timeToScreenX(double time) const
    {
        return m_zoom.timeToPixel(time);
    }

    int ArrangementViewCore::arrangementContentTop() const
    {
        return DAW::mobile::arrangementHeaderHeight(m_compactPhoneHeader, m_landscapePhoneHeader);
    }

    int ArrangementViewCore::computeClampedDragAnchorX() const
    {
        return juce::jmax(0, m_drag.currentMouse.x - m_drag.mouseOffsetX);
    }

    double ArrangementViewCore::snapTimeToGrid(double time) const
    {
        return juce::jmax(0.0, ArrangementSnapCore::snapToGrid(time, m_tempoBpm, m_snapMode));
    }

    int ArrangementViewCore::computeSnappedDragAnchorX() const
    {
        const int clampedAnchorX = computeClampedDragAnchorX();
        if (m_snapMode == SnapMode::Free)
            return clampedAnchorX;

        return juce::jmax(0, timeToScreenX(snapTimeToGrid(screenXToTime(clampedAnchorX))));
    }

    double ArrangementViewCore::translatedDragTime(double originalTime, int64_t deltaSamples) const
    {
        if (deltaSamples == 0) return originalTime;
        const double rate = juce::jmax(1.0, m_engineSampleRate);
        return double((int64_t)std::llround(originalTime * rate) + deltaSamples) / rate;
    }

    std::pair<int64_t, int> ArrangementViewCore::computeGroupDragDelta() const
    {
        if (m_drag.items.empty()) return {};
        const double rate = juce::jmax(1.0, m_engineSampleRate);
        int64_t earliest = std::numeric_limits<int64_t>::max(), latest = 0;
        int first = std::numeric_limits<int>::max(), last = 0;
        double anchorTime = m_drag.items.front().clip.startTime;
        int anchorTrack = m_drag.items.front().clip.trackIndex;
        for (const auto& item : m_drag.items)
        {
            const auto sample = (int64_t)std::llround(item.clip.startTime * rate);
            earliest = std::min(earliest, sample);
            latest = std::max(latest, sample);
            first = std::min(first, item.clip.trackIndex);
            last = std::max(last, item.clip.trackIndex);
            if (item.clipId == m_drag.clipId)
            {
                anchorTime = item.clip.startTime;
                anchorTrack = item.clip.trackIndex;
            }
        }
        const int anchorX = m_drag.currentMouse.x - m_drag.mouseOffsetX;
        const double rawTime = anchorTime + double(anchorX - m_drag.anchorOriginalBounds.getX())
            / juce::jmax(1.0, m_zoom.getPixelsPerSecond());
        const double targetTime = m_snapMode == SnapMode::Free ? rawTime : snapTimeToGrid(rawTime);
        const auto requested = m_lockHorizontal ? int64_t(0)
            : (int64_t)std::llround(targetTime * rate) - (int64_t)std::llround(anchorTime * rate);
        const int h = juce::jmax(1, (int)m_zoom.getTrackHeightPx());
        const int dy = m_drag.currentMouse.y - m_drag.mouseOffsetY - m_drag.anchorOriginalBounds.getY();
        const int requestedTracks = getInlineExpandedLaneIndex() >= 0 ? 0
            : !m_laneOffsets.empty() ? getLaneIndexForY(m_drag.currentMouse.y) - anchorTrack
            : (dy + (dy >= 0 ? h/2 : -h/2))/h;
        const int firstAllowed = m_engineTrackManager && m_engineTrackManager->hasMasterTrack() ? 1 : 0;
        const int lastAllowed = m_engineTrackManager ? firstAllowed + m_engineTrackManager->getNumTracks()-1
            : getArrangementTrackCount()-1;
        const auto delta = ClipGroupMoveCore::clamp(requested, requestedTracks,
            earliest, latest, first, last, firstAllowed, lastAllowed);
        return {delta.samples, delta.tracks};
    }

    int ArrangementViewCore::trackIndexAt(juce::Point<int> pos) const
    {
        const int trackHeight = juce::jmax(1, (int)m_zoom.getTrackHeightPx());
        return juce::jlimit(0, juce::jmax(0, getArrangementTrackCount() - 1),
                            getLaneIndexForY(pos.y));
    }

    int ArrangementViewCore::getArrangementTrackCount() const
    {
        // Always derive minimum from actual clip data so clampTrackIndex
        // never collapses clips on higher tracks to track 0.
        int maxTrack = 0;
        for (const auto& clip : m_clipState.allClips())
            maxTrack = juce::jmax(maxTrack, clip.trackIndex);
        for (const auto& item : m_drag.items)
            maxTrack = juce::jmax(maxTrack, item.clip.trackIndex);

        const int fromClips = juce::jmax(3, maxTrack + 1);

        if (m_engineTrackManager != nullptr)
            return juce::jmax(fromClips, m_engineTrackManager->getNumTracks() + (m_engineTrackManager->hasMasterTrack() ? 1 : 0));

        return fromClips;
    }

    int ArrangementViewCore::clampTrackIndex(int trackIndex) const
    {
        const int count = getArrangementTrackCount();
        const int maxTrack = juce::jmax(0, count - 1);
        return juce::jlimit(0, maxTrack, trackIndex);
    }

    std::vector<juce::Uuid> ArrangementViewCore::getVisualSelectedClipIds() const
    {
        std::vector<juce::Uuid> ids;
        for (const auto& renderer : m_clipRenderers)
            if (renderer != nullptr && renderer->isSelected())
                ids.push_back(renderer->getClipId());
        return ids;
    }

    int ArrangementViewCore::getVisualSelectedClipCount() const
    {
        return (int)getVisualSelectedClipIds().size();
    }

    void ArrangementViewCore::purgeInvalidSelectedClips()
    {
        m_selection.purgeInvalidSelection([this](const juce::Uuid& id)
        {
            return m_clipState.findClip(id) != nullptr;
        });
    }

    juce::String ArrangementViewCore::formatUuidShort(const juce::Uuid& id) const
    {
        const auto s = id.toString();
        return s.isEmpty() ? "none" : s.substring(0, juce::jmin(8, s.length()));
    }

    juce::String ArrangementViewCore::formatRect(const juce::Rectangle<int>& r) const
    {
        return "[x=" + juce::String(r.getX())
            + " y=" + juce::String(r.getY())
            + " w=" + juce::String(r.getWidth())
            + " h=" + juce::String(r.getHeight()) + "]";
    }

    bool ArrangementViewCore::areAllDragItemBoundsIdentical() const
    {
        if (m_drag.items.size() < 2)
            return false;

        const auto first = m_drag.items.front().bounds;
        for (const auto& item : m_drag.items)
            if (item.bounds != first)
                return false;
        return true;
    }

    bool ArrangementViewCore::areAllGhostPositionsIdentical() const
    {
        if (m_drag.items.size() < 2 || !m_drag.active)
            return false;

        const int trackH = (int)m_zoom.getTrackHeightPx();
        const int contentTop = arrangementContentTop();
        const int newAnchorX = m_drag.currentMouse.x - m_drag.mouseOffsetX;
        const int newAnchorY = m_drag.currentMouse.y - m_drag.mouseOffsetY;
        const int dx = newAnchorX - m_drag.anchorOriginalBounds.getX();
        const int dy = newAnchorY - m_drag.anchorOriginalBounds.getY();
        const int trackDelta = (getInlineExpandedLaneIndex() >= 0 ? 0
            : (dy + (dy >= 0 ? trackH / 2 : -(trackH / 2))) / trackH);
        const int snappedDy = trackDelta * trackH;

        juce::Point<int> first;
        bool firstSet = false;
        for (const auto& item : m_drag.items)
        {
            const int rawDestY = item.bounds.getY() + snappedDy;
            const juce::Point<int> p(item.bounds.getX() + dx, rawDestY);
            if (!firstSet)
            {
                first = p;
                firstSet = true;
            }
            else if (p != first)
            {
                return false;
            }
        }

        return true;
    }

    juce::String ArrangementViewCore::buildArrangementDebugText() const
    {
        juce::StringArray lines;
        const auto* anchorRenderer = m_drag.active ? findClipRendererFor(m_drag.clipId) : nullptr;
        const bool isDuplicateDrag = m_lastMouseMods.isCtrlDown() && m_lastMouseMods.isShiftDown();
        const int trackH = (int)m_zoom.getTrackHeightPx();
        const int contentTop = arrangementContentTop();
        const int trackCount = getArrangementTrackCount();

        lines.add("HEADER");
        lines.add("activeTool=" + toolName(m_toolState.getActiveTool()));
        lines.add("mouse=" + m_lastMousePos.toString());
        lines.add("lastMouseDownSource=" + m_lastMouseDownSource + " clip=" + formatUuidShort(m_lastMouseDownClipId));
        lines.add("mods ctrl=" + juce::String(m_lastMouseMods.isCtrlDown() ? 1 : 0)
            + " shift=" + juce::String(m_lastMouseMods.isShiftDown() ? 1 : 0)
            + " alt=" + juce::String(m_lastMouseMods.isAltDown() ? 1 : 0)
            + " left=" + juce::String(m_lastMouseMods.isLeftButtonDown() ? 1 : 0)
            + " right=" + juce::String(m_lastMouseMods.isRightButtonDown() ? 1 : 0));
        lines.add("isDuplicateDrag=" + juce::String(isDuplicateDrag ? "true" : "false"));
        lines.add("rubberBand visible=" + juce::String(m_rubberBand.isVisible() ? "true" : "false"));
        lines.add("drag active=" + juce::String(m_drag.active ? "true" : "false")
            + " duplicate=" + juce::String(m_drag.duplicate ? "true" : "false"));
        lines.add({});

        lines.add("SELECTION STATE");
        juce::StringArray coreIds;
        for (const auto& id : m_selection.getSelectedIds())
            coreIds.add(formatUuidShort(id));
        const auto visualIds = getVisualSelectedClipIds();
        juce::StringArray visualIdStrings;
        for (const auto& id : visualIds)
            visualIdStrings.add(formatUuidShort(id));
        lines.add("selectionCount=" + juce::String(m_selection.getSelectionCount()));
        lines.add("selectedIds=" + coreIds.joinIntoString(", "));
        lines.add("primaryClip=" + formatUuidShort(m_drag.clipId));
        lines.add("visualSelectedCount=" + juce::String((int)visualIds.size()));
        lines.add("visualSelectedIds=" + visualIdStrings.joinIntoString(", "));
        std::set<juce::Uuid> coreSet(m_selection.getSelectedIds().begin(), m_selection.getSelectedIds().end());
        std::set<juce::Uuid> visualSet(visualIds.begin(), visualIds.end());
        if (coreSet != visualSet)
            lines.add("WARNING: visual selection != selection core");
        lines.add({});

        lines.add("DRAG STATE");
        int dx = 0;
        int dy = 0;
        int trackDelta = 0;
        int snappedDy = 0;
        if (m_drag.active)
        {
            const int newAnchorX = m_drag.currentMouse.x - m_drag.mouseOffsetX;
            const int newAnchorY = m_drag.currentMouse.y - m_drag.mouseOffsetY;
            dx = newAnchorX - m_drag.anchorOriginalBounds.getX();
            dy = newAnchorY - m_drag.anchorOriginalBounds.getY();
            trackDelta = (getInlineExpandedLaneIndex() >= 0 ? 0
            : (dy + (dy >= 0 ? trackH / 2 : -(trackH / 2))) / trackH);
            snappedDy = trackDelta * trackH;
        }
        lines.add("m_drag.active=" + juce::String(m_drag.active ? "true" : "false"));
        lines.add("m_drag.duplicate=" + juce::String(m_drag.duplicate ? "true" : "false"));
        lines.add("m_drag.clipId=" + formatUuidShort(m_drag.clipId));
        lines.add("m_drag.clipIds.size=" + juce::String((int)m_drag.clipIds.size()));
        lines.add("m_drag.items.size=" + juce::String((int)m_drag.items.size()));
        lines.add("mouseOffset=" + juce::String(m_drag.mouseOffsetX) + "," + juce::String(m_drag.mouseOffsetY));
        lines.add("currentMouse=" + m_drag.currentMouse.toString());
        lines.add("anchorOriginalBounds=" + formatRect(m_drag.anchorOriginalBounds));
        lines.add("anchor renderer bounds=" + (anchorRenderer ? formatRect(anchorRenderer->getBounds()) : juce::String("missing")));
        lines.add("dx/dy=" + juce::String(dx) + "/" + juce::String(dy));
        lines.add("trackDelta/snappedDy=" + juce::String(trackDelta) + "/" + juce::String(snappedDy));
        lines.add("trackCount=" + juce::String(trackCount));
        if (trackCount > 3)
            lines.add("hardcoded clamp warning: legacy 0..2 clamp must not be used");
        if (m_drag.active && anchorRenderer == nullptr)
            lines.add("WARNING: anchor renderer missing during drag");
        lines.add({});

        lines.add("DRAG ITEMS TABLE");
        for (int i = 0; i < (int)m_drag.items.size(); ++i)
        {
            const auto& item = m_drag.items[(size_t)i];
            const auto* renderer = findClipRendererFor(item.clipId);
            lines.add("#" + juce::String(i)
                + " id=" + formatUuidShort(item.clipId)
                + " name=" + juce::String(item.clip.clipName)
                + " track=" + juce::String(item.clip.trackIndex)
                + " start=" + juce::String(item.clip.startTime, 3)
                + " bounds=" + formatRect(item.bounds)
                + " renderer=" + juce::String(renderer != nullptr ? "yes" : "no")
                + " rendererBounds=" + (renderer ? formatRect(renderer->getBounds()) : juce::String("n/a"))
                + " visible=" + juce::String(renderer != nullptr && renderer->isVisible() ? "yes" : "no")
                + " selected=" + juce::String(renderer != nullptr && renderer->isSelected() ? "yes" : "no"));
        }
        lines.add({});

        lines.add("GHOST TABLE");
        int ghostCount = 0;
        for (int i = 0; i < (int)m_drag.items.size(); ++i)
        {
            const auto& item = m_drag.items[(size_t)i];
            const int rawDestY = item.bounds.getY() + snappedDy;
            const int destTrack = clampTrackIndex((rawDestY - contentTop) / trackH);
            const int ghostY = rawDestY;
            const int ghostX = item.bounds.getX() + dx;
            const juce::Rectangle<int> ghostRect(ghostX, ghostY + 1, juce::jmax(4, item.bounds.getWidth()), juce::jmax(8, item.bounds.getHeight()) - 3);
            const bool visible = ghostRect.getWidth() >= 4 && ghostRect.getHeight() >= 4;
            if (visible)
                ++ghostCount;
            lines.add("#" + juce::String(i)
                + " id=" + formatUuidShort(item.clipId)
                + " ghostX=" + juce::String(ghostX)
                + " ghostY=" + juce::String(ghostY)
                + " destTrack=" + juce::String(destTrack)
                + " rect=" + formatRect(ghostRect)
                + " visible=" + juce::String(visible ? "yes" : "no")
                + " skipped=" + juce::String(visible ? "none" : "too small"));
        }
        lines.add({});

        lines.add("WARNINGS");
        if (m_selection.getSelectionCount() > 1 && (int)m_drag.items.size() <= 1)
            lines.add("BUG: multi-selection not captured into drag items");
        if (areAllDragItemBoundsIdentical())
            lines.add("BUG: drag item bounds identical, findClipRendererFor likely wrong");
        if (ghostCount > 1 && areAllGhostPositionsIdentical())
            lines.add("BUG: ghosts overlap perfectly");
        if (trackCount > 3)
        {
            for (const auto& item : m_drag.items)
            {
                const int rawDestY = item.bounds.getY() + snappedDy;
                const int unclamped = (rawDestY - contentTop) / trackH;
                if (unclamped > 2)
                {
                    lines.add("BUG: hardcoded 3-track clamp");
                    break;
                }
            }
        }
        if (m_drag.active && anchorRenderer == nullptr)
            lines.add("WARNING: anchor renderer missing during drag");
        lines.add({});

        lines.add("EVENT LOG");
        lines.add(m_arrangementDebugLog.getText());
        return lines.joinIntoString("\n");
    }

    void ArrangementViewCore::appendDebugLog(const juce::String& line)
    {
        m_arrangementDebugLog.addLine(line);
        if (m_arrangementDebugPanelVisible && m_arrangementDebugPanel != nullptr)
            m_arrangementDebugPanel->refreshNow();
    }

    void ArrangementViewCore::toggleArrangementDebugPanel()
    {
        m_arrangementDebugPanelVisible = !m_arrangementDebugPanelVisible;
        if (m_arrangementDebugPanel != nullptr)
        {
            m_arrangementDebugPanel->setVisible(m_arrangementDebugPanelVisible);
            if (m_arrangementDebugPanelVisible)
            {
                m_arrangementDebugPanel->refreshNow();
                m_arrangementDebugPanel->toFront(false);
            }
        }

        appendDebugLog("[debugPanel] visible=" + juce::String(m_arrangementDebugPanelVisible ? "true" : "false"));
        repaint();
    }

    // =========================================================================
    // Clip context menu — right-click on arrangement clip
    // =========================================================================

    bool ArrangementViewCore::isClipSoloedByEngineId(
        const juce::String& engineClipId) const
    {
        if (engineClipId.isEmpty() || m_clipAuditionSoloId.isNull())
            return false;
        const auto mapped = m_uuidToEngineId.find(m_clipAuditionSoloId);
        return mapped != m_uuidToEngineId.end() && mapped->second == engineClipId;
    }

    void ArrangementViewCore::toggleClipSoloByEngineId(
        const juce::String& engineClipId)
    {
        if (engineClipId.isEmpty() || m_engineClipManager == nullptr
            || m_engineClipManager->getClip(engineClipId) == nullptr)
            return;

        // Resolve a canonical engine ClipID, not a transient renderer pointer.
        auto selectedId = juce::Uuid::null();
        for (const auto& mapped : m_uuidToEngineId)
        {
            if (mapped.second == engineClipId
                && m_clipState.findClip(mapped.first) != nullptr)
            {
                selectedId = mapped.first;
                break;
            }
        }
        if (selectedId.isNull())
            return;

        const juce::Uuid previousId = m_clipAuditionSoloId;
        m_clipAuditionSoloId = previousId == selectedId ? juce::Uuid::null() : selectedId;

        // Solo is deliberately transient audition masking. Do not toggle
        // persisted model Mute or the track's own Solo/Automation lanes.
        // The existing core sync applies model.muted || non-soloed clip.
        {
            juce::ScopedValueSetter<bool> guard(m_syncingArrangementToEngine, true);
            for (const auto& model : m_clipState.allClips())
                syncClipToEngine(model);
        }
        for (const auto& renderer : m_clipRenderers)
            if (renderer != nullptr)
                renderer->setSoloActive(
                    !m_clipAuditionSoloId.isNull()
                    && renderer->getClipId() == m_clipAuditionSoloId);

        // Notify both windows: switching solo away from a previously active
        // clip must clear that clip's Solo pill, not just light the new one.
        if (!previousId.isNull() && previousId != selectedId)
            notifyEngineClipPropertiesChanged(previousId);
        notifyEngineClipPropertiesChanged(selectedId);
    }

    float ArrangementViewCore::getCanonicalClipGain(const juce::Uuid& clipId) const
    {
        if (m_engineClipManager != nullptr)
        {
            const auto mapped = m_uuidToEngineId.find(clipId);
            if (mapped != m_uuidToEngineId.end())
                if (auto* audio = dynamic_cast<DAW::AudioClip*>(
                        m_engineClipManager->getClip(mapped->second)))
                    return audio->getGain();
        }
        if (const auto* model = m_clipState.findClip(clipId))
            return model->gain;
        return 1.0f;
    }

    bool ArrangementViewCore::isClipPeakNormalized(const juce::Uuid& clipId) const
    {
        if (m_engineAudioFiles == nullptr)
            return false;
        const auto mapped = m_uuidToEngineId.find(clipId);
        return mapped != m_uuidToEngineId.end()
            && m_engineAudioFiles->isPeakNormalized(mapped->second);
    }

    void ArrangementViewCore::notifyEngineClipPropertiesChanged(const juce::Uuid& clipId)
    {
        if (onEngineClipPropertiesChanged == nullptr || m_engineClipManager == nullptr)
            return;
        const auto mapped = m_uuidToEngineId.find(clipId);
        if (mapped == m_uuidToEngineId.end())
            return;
        if (auto* audio = dynamic_cast<DAW::AudioClip*>(
                m_engineClipManager->getClip(mapped->second)))
            onEngineClipPropertiesChanged(*audio);
    }

    bool ArrangementViewCore::toggleClipPeakNormalize(const juce::Uuid& clipId)
    {
        // Canonical normalization operation shared by the Radial/Classic menu
        // and the N pill inside the V popup. Identical source range/state to
        // ClipPropertiesPanel::normalizeClip(), never a second UI-only flag.
        if (m_engineAudioFiles == nullptr || m_engineClipManager == nullptr)
            return false;
        const auto mapped = m_uuidToEngineId.find(clipId);
        if (mapped == m_uuidToEngineId.end())
            return false;
        auto* audio = dynamic_cast<DAW::AudioClip*>(
            m_engineClipManager->getClip(mapped->second));
        if (audio == nullptr)
            return false;
        auto* buffer = m_engineAudioFiles->getBuffer(audio->getID());
        if (buffer == nullptr || buffer->getNumSamples() < 1)
            return false;

        const auto start = juce::jlimit<DAW::SamplePosition>(0,
            (DAW::SamplePosition)buffer->getNumSamples() - 1,
            (DAW::SamplePosition)juce::jmax<int64_t>(
                (int64_t)audio->getSourceOffset(), audio->getSourceStartSample()));
        const auto end = audio->getSourceEndSample() > 0
            ? juce::jlimit<DAW::SamplePosition>(start + 1,
                (DAW::SamplePosition)buffer->getNumSamples(),
                (DAW::SamplePosition)audio->getSourceEndSample())
            : (DAW::SamplePosition)buffer->getNumSamples();
        const auto result = m_engineAudioFiles->togglePeakNormalize(
            audio->getID(), start, end, 0.0f);
        if (result != DAW::AudioFileManager::NormalizeResult::Applied)
            return false;

        const bool normalizedNow = m_engineAudioFiles->isPeakNormalized(audio->getID());
        {
            // Persist the desired cache transform on the clip model.  The
            // audio cache itself is rebuilt from the source file at project
            // load, so it cannot be the sole owner of Normalize state.
            const juce::ScopedValueSetter<bool> guard(m_syncingArrangementToEngine, true);
            audio->setPeakNormalizeState(normalizedNow, start, end, 0.0f);
            if (normalizedNow)
            {
                // Source normalization changes samples; clip gain returns to
                // 1x exactly as in the full Clip Properties panel.
                audio->setGain(1.0f);
                if (auto* model = m_clipState.findClip(clipId))
                {
                    model->gain = 1.0f;
                    model->bumpWaveformVisualVersion();
                    m_clipState.updateClip(*model);
                }
            }
        }
        notifyEngineClipPropertiesChanged(clipId);
        if (auto* renderer = findClipRendererFor(clipId))
            renderer->repaint();
        repaint();
        return true;
    }

    void ArrangementViewCore::showClipContextMenu(ArrangementClipModel* clip,
                                                   juce::Point<int> screenPos,
                                                   juce::Point<int> localPos)
    {
        const ClipFreezeState* fs = nullptr;
        auto it = m_freezeStates.find(clip->id);
        if (it != m_freezeStates.end()) fs = &it->second;

        ClipContextCallbacks cb;
        const juce::Component::SafePointer<ArrangementViewCore> weakOwner(this);
        cb.resolveClipById = [weakOwner](const juce::Uuid& id) -> ArrangementClipModel*
        {
            return weakOwner != nullptr ? weakOwner->m_clipState.findClip(id) : nullptr;
        };
        cb.clickTime  = screenXToTime(localPos.x);
        cb.clickTrack = trackIndexAt(localPos);

        cb.cutClip       = [this](ArrangementClipModel* c) { onClipCut(c);       };
        cb.copyClip      = [this](ArrangementClipModel* c) { onClipCopy(c);      };
        cb.duplicateClip = [this](ArrangementClipModel* c) { onClipDuplicate(c); };
        cb.playlistDestinations = [weakOwner](ArrangementClipModel* c, bool move)
        {
            juce::PopupMenu menu;
            if (!weakOwner || !c || c->locked || !weakOwner->m_engineClipManager
                || !weakOwner->m_engineTrackManager || !weakOwner->glueTransportStopped
                || !weakOwner->glueTransportStopped()) return menu;
            const auto mapped = weakOwner->m_uuidToEngineId.find(c->id);
            if (mapped == weakOwner->m_uuidToEngineId.end()) return menu;
            auto* source = dynamic_cast<DAW::AudioClip*>(weakOwner->m_engineClipManager->getClip(mapped->second));
            if (!source) return menu;
            auto* track = weakOwner->m_engineTrackManager->getTrack(source->getTrackID());
            if (!track) return menu;
            const auto stableId = c->id;
            const auto sourceId = source->getID();
            const auto trackId = source->getTrackID();
            const auto sourcePlaylist = source->getPlaylistId();
            for (const auto& playlist : track->getPlaylists())
            {
                if (playlist.id == sourcePlaylist) continue;
                // Role labels distinguish a visible Main from the comp
                // destination, without reordering the saved take identities.
                juce::String label=playlist.name;
                const bool main=playlist.id==track->getMainPlaylistId();
                const bool target=playlist.id==track->getTargetPlaylistId();
                if (main && target) label+=" (Main / Target)";
                else if (main) label+=" (Main)";
                else if (target) label+=" (Target)";
                juce::PopupMenu::Item item(label);
                item.action = [weakOwner,stableId,sourceId,trackId,sourcePlaylist,id=playlist.id,move]
                {
                    if (!weakOwner || !weakOwner->m_engineClipManager) return;
                    auto* current = weakOwner->m_clipState.findClip(stableId);
                    auto* engine = weakOwner->m_engineClipManager->getClip(sourceId);
                    if (!current || current->locked || !engine || engine->getTrackID()!=trackId
                        || engine->getPlaylistId()!=sourcePlaylist) return;
                    const auto mappedNow=weakOwner->m_uuidToEngineId.find(stableId);
                    if (mappedNow==weakOwner->m_uuidToEngineId.end() || mappedNow->second!=sourceId) return;
                    if (!move)
                    {
                        weakOwner->publishCopiedAudio(weakOwner->captureCopyAudio({*current}),
                            {*current},"Copy to Playlist",id);
                        return;
                    }
                    if (!weakOwner->glueProjectFile || !weakOwner->glueTransportStopped
                        || !weakOwner->glueTransportStopped()) return;
                    const auto project=weakOwner->glueProjectFile();
                    auto* manager=weakOwner->m_engineClipManager;
                    auto* tracks=weakOwner->m_engineTrackManager;
                    auto guard=[weakOwner,project,manager,tracks,sourceId]()
                    {
                        if (!weakOwner || weakOwner->m_viewOnlyMode || weakOwner->glueRenderBusy
                            || weakOwner->m_voiceCleanerBusy || weakOwner->m_engineClipManager!=manager
                            || weakOwner->m_engineTrackManager!=tracks || !weakOwner->glueProjectFile
                            || weakOwner->glueProjectFile()!=project || !weakOwner->glueTransportStopped
                            || !weakOwner->glueTransportStopped()) return false;
                        return weakOwner->playlistClipUnlocked(sourceId);
                    };
                    auto exists=[tracks](const DAW::TrackID& tid,const juce::String& pid)
                    {
                        auto* t=tracks ? tracks->getTrack(tid) : nullptr;
                        return t && std::any_of(t->getPlaylists().begin(),t->getPlaylists().end(),
                            [&](const auto& p){return p.id==pid;});
                    };
                    auto changed=[weakOwner](bool applied)
                    {
                        if (!weakOwner) return;
                        weakOwner->refreshAutoCrossfadesForAllTracks();
                        weakOwner->repaint();
                        if (weakOwner->onClipEditInfoChanged)
                            weakOwner->onClipEditInfoChanged(applied ? "Moved to playlist" : "Playlist move undone");
                    };
                    auto failMove=[]
                    {
                        juce::AlertWindow::showMessageBoxAsync(juce::AlertWindow::WarningIcon,
                            "APEX Playlists","Cannot safely replace this destination. Check locked or partially covered clips.");
                    };
                    if (!guard() || !exists(trackId,id) || !exists(trackId,sourcePlaylist)
                        || !weakOwner->m_engineAudioFiles) { failMove(); return; }
                    const auto* sourceAudio=dynamic_cast<DAW::AudioClip*>(engine);
                    if (!sourceAudio || sourceAudio->getProcessedTimelineLength()!=sourceAudio->getLength())
                        { failMove(); return; }
                    const auto first=engine->getStartPosition(), last=engine->getEndPosition();
                    if (first<0 || last<=first) { failMove(); return; }
                    std::vector<DAW::ClipID> coveredIds;
                    for (auto* other:manager->getClipsOnTrack(trackId))
                    {
                        if (!other || other->getPlaylistId()!=id) continue;
                        int64_t otherFirst=0,otherLast=0;
                        if (!playlistClipSpan(*other,otherFirst,otherLast)) { failMove(); return; }
                        if (otherFirst>=last || otherLast<=first) continue;
                        if (!dynamic_cast<DAW::AudioClip*>(other)) { failMove(); return; }
                        if (!weakOwner->playlistClipUnlocked(other->getID())) { failMove(); return; }
                        coveredIds.push_back(other->getID());
                    }
                    std::unique_ptr<DAW::Command> action;
                    if (coveredIds.empty())
                        action=std::make_unique<ClipCheckedPlaylistMove>(*manager,sourceId,trackId,
                            sourcePlaylist,id,guard,exists,changed);
                    else
                    {
                        auto covered=weakOwner->captureCopyAudioById(coveredIds);
                        if (covered.size()!=coveredIds.size()) { failMove(); return; }
                        auto* files=weakOwner->m_engineAudioFiles;
                        auto* tuning=weakOwner->editVocalTuneIntegration
                            ? weakOwner->editVocalTuneIntegration():nullptr;
                        const CheckedClipFx fx{weakOwner->m_clipRegionPlugins,weakOwner->m_pluginFormatManager,
                            weakOwner->m_automationManager,tuning};
                        auto replacementGuard=[weakOwner,guard,files,tuning,exists,trackId,id,sourcePlaylist,
                            manager,sourceId,first,last]()
                        {
                            if (!guard() || !weakOwner) return false;
                            const auto* live=manager->getClip(sourceId);
                            return live && live->getStartPosition()==first && live->getEndPosition()==last
                                && weakOwner->m_engineAudioFiles==files
                                && exists(trackId,id) && exists(trackId,sourcePlaylist)
                                && (!tuning || (weakOwner->editVocalTuneIntegration
                                    && weakOwner->editVocalTuneIntegration()==tuning));
                        };
                        auto validate=[weakOwner,manager](const DAW::ClipID& clipId)
                        {
                            return weakOwner && manager->getClip(clipId)
                                && weakOwner->playlistClipUnlocked(clipId);
                        };
                        std::vector<ClipCheckedCopy::Snapshot> tails;
                        std::vector<ClipCheckedCopy::Destination> tailDest;
                        for (const auto& old:covered)
                        {
                            const auto* live=dynamic_cast<DAW::AudioClip*>(manager->getClip(old.id));
                            if (!live || live->getProcessedTimelineLength()!=live->getLength()
                                || ((live->getStartPosition()<first || live->getEndPosition()>last)
                                    && live->getAutoCrossfadeState().hasAnyRange())
                                || !planPlaylistReplacementTails(old,first,last,weakOwner->m_engineSampleRate,
                                    tails,tailDest)) { failMove(); return; }
                        }
                        auto before=playlistOriginalSpans(covered);
                        before.push_back({sourceId,trackId,sourcePlaylist,first,last-first});
                        auto after=playlistCopySpans(tails,tailDest);
                        after.push_back({sourceId,trackId,id,first,last-first});
                        auto preflight=playlistReplacementPreflight(*manager,std::move(before),
                            std::move(after),replacementGuard);
                        auto remove=std::make_unique<ClipCheckedDelete>(*manager,*files,std::move(covered),
                            "Replace covered playlist clips",replacementGuard,validate,
                            ClipCheckedDelete::Changed{},fx,true);
                        std::unique_ptr<DAW::Command> transfer=std::make_unique<ClipCheckedPlaylistMove>(
                            *manager,sourceId,trackId,sourcePlaylist,id,replacementGuard,exists);
                        if (!tails.empty())
                        {
                            auto tailGuard=[replacementGuard,manager,tails,tailDest,weakOwner]()
                            {
                                if (!replacementGuard()
                                    || !playlistTailDestinationsClear(*manager,tails,tailDest)) return false;
                                for(const auto& d:tailDest)
                                    if (manager->getClip(d.id) && !weakOwner->playlistClipUnlocked(d.id)) return false;
                                return true;
                            };
                            auto retain=std::make_unique<ClipCheckedCopy>(*manager,*files,tails,tailDest,
                                "Retain playlist edges",tailGuard,ClipCheckedCopy::Changed{},fx);
                            transfer=std::make_unique<ClipCheckedPlaylistReplace>(std::move(transfer),
                                std::move(retain),"Move and retain edges");
                        }
                        action=std::make_unique<ClipCheckedPlaylistReplace>(std::move(remove),
                            std::move(transfer),"Move to Playlist",changed,preflight);
                    }
                    if (!DAW::CommandManager::getInstance().executeChecked(std::move(action))) failMove();
                };
                menu.addItem(item);
            }
            return menu;
        };
        cb.deleteClip    = [this](ArrangementClipModel* c) { onClipDelete(c);    };
        if (m_selection.getSelectionCount() > 1 && m_selection.isSelected(clip->id))
        {
            const auto selected = m_selection.getSelectedIds();
            cb.deleteSelection = [weakOwner, selected]
            {
                if (weakOwner && weakOwner->m_selection.getSelectedIds() == selected)
                    weakOwner->deleteSelectedRegions();
            };
        }
        cb.renameClip    = [this](ArrangementClipModel* c) { onClipRename(c);    };
        cb.openClipProperties = [this](ArrangementClipModel* c) { openClipProperties(c); };
        cb.muteClip      = [this](ArrangementClipModel* c) { onClipMute(c);      };
        cb.canPaste      = [this]() { return !m_clipboardClips.empty(); };
        cb.pasteClip     = [this](double t, int tr) { onClipPaste(t, tr); };

        cb.openTimePitchPanel = [this](ArrangementClipModel* c)
        {
            if (m_propertiesWindow) m_propertiesWindow->openForClip(c);
        };
        cb.applyPreset    = [this](ArrangementClipModel* c, const std::string& name) { onClipPreset(c, name); };
        cb.isTapeStopActive = [this](ArrangementClipModel* c) -> bool
        {
            if (c == nullptr || m_automationManager == nullptr || m_engineClipManager == nullptr)
                return false;
            const auto mapped = m_uuidToEngineId.find(c->id);
            if (mapped == m_uuidToEngineId.end()) return false;
            const auto* engine = m_engineClipManager->getClip(mapped->second);
            if (engine == nullptr) return false;
            const auto param = DAW::AutomationLaneCore::makeClipTapeStopParameterId(mapped->second);
            const auto* lane = m_automationManager->findLane(engine->getTrackID(), param);
            return lane != nullptr && !lane->points.empty();
        };
        cb.toggleTapeStop = [this](ArrangementClipModel* c)
        {
            if (c == nullptr || m_automationManager == nullptr || m_engineClipManager == nullptr)
                return;
            const auto mapped = m_uuidToEngineId.find(c->id);
            if (mapped == m_uuidToEngineId.end()) return;
            const auto* engine = m_engineClipManager->getClip(mapped->second);
            if (engine == nullptr) return;
            const auto trackId = engine->getTrackID();
            const auto param = DAW::AutomationLaneCore::makeClipTapeStopParameterId(mapped->second);
            const auto* existing = m_automationManager->findLane(trackId, param);
            if (existing != nullptr && !existing->points.empty())
            {
                // Re-selecting Tape Stop removes ONLY this clip's tape lane,
                // not pitch/stretch/track or other clips' automation.
                m_automationManager->clearLane(trackId, param);
                hideAutomationLane(trackId, param);
            }
            else
            {
                // Audible tape stop over final 0.8s of this clip.
                const auto first = (int64_t)std::llround(c->startTime * m_engineSampleRate);
                const auto last = first + juce::jmax<int64_t>(
                    1, (int64_t)std::llround(c->length * m_engineSampleRate));
                const auto start = juce::jmax(first,
                    last - (int64_t)std::llround(0.8 * m_engineSampleRate));
                m_automationManager->addPoint(trackId, param, first, 0.0f);
                m_automationManager->addPoint(trackId, param, start, 0.0f);
                m_automationManager->addPoint(trackId, param, last, 1.0f);
                showAutomationLane(trackId, param);
            }
            repaint();
        };
        cb.recolorClip = [this](ArrangementClipModel* c, juce::Colour color, bool explicitOverride)
        {
            if (c == nullptr) return;
            const auto id = c->id;
            const auto previous = *c;
            auto apply = [this, id](juce::Colour tint, bool overrideTint)
            {
                auto* model = m_clipState.findClip(id);
                if (model == nullptr) return;
                model->explicitClipColourOverride = overrideTint;
                model->colour = overrideTint ? tint : model->trackColour;
                m_clipState.updateClip(*model);
                if (auto* renderer = findClipRendererFor(id))
                    renderer->updateClipData(*model);
                if (m_engineClipManager != nullptr)
                    if (auto mapped = m_uuidToEngineId.find(id); mapped != m_uuidToEngineId.end())
                        if (auto* engine = m_engineClipManager->getClip(mapped->second))
                            engine->setColor(model->colour);
                repaint();
            };
            m_undo.executeCommand(std::make_unique<LambdaArrangementCommand>(
                "Recolor Clip",
                [apply, color, explicitOverride]() { apply(color, explicitOverride); },
                [apply, previous]() { apply(previous.colour, previous.explicitClipColourOverride); }));
        };
        cb.bounceClip     = [this](ArrangementClipModel* c) { onClipBounce(c);   };
        cb.freezeClip     = [this](ArrangementClipModel* c) { onClipFreeze(c);   };
        cb.unfreezeClip   = [this](ArrangementClipModel* c) { onClipUnfreeze(c); };
        cb.resetTimePitch = [this](ArrangementClipModel* c) { onClipResetTP(c);  };
        cb.isPresetCurveVisible = [this](const ArrangementClipModel* c) { return isPresetCurveVisible(c); };
        cb.togglePresetCurveVisibility = [this](const ArrangementClipModel* c) { togglePresetCurveVisibility(c); };
        cb.createAutomationForClip = [this](ArrangementClipModel* c, const juce::String& parameterId)
        {
            if (c == nullptr)
                return;

            appendDebugLog("[automationQuickCreate] clip=" + juce::String(c->clipName)
                + " parameter=" + parameterId
                + " start=" + juce::String(c->startTime, 3)
                + " length=" + juce::String(c->length, 3));
        };

        cb.openAutomateClipPanel = [this](ArrangementClipModel* c) { onClipOpenAutomationPanel(c); };
        cb.removeClipAutomation = m_automationManager != nullptr
            ? std::function<void(ArrangementClipModel*)>([this](ArrangementClipModel* c)
            {
                if (c == nullptr || m_automationManager == nullptr)
                    return;
                const auto mapped = m_uuidToEngineId.find(c->id);
                if (mapped == m_uuidToEngineId.end())
                    return;
                const juce::String clipId = mapped->second;
                // Snapshot affected lane keys before removing them. This is
                // clip-scoped removal; track volume/pan/send lanes survive.
                std::vector<std::pair<DAW::TrackID, juce::String>> affected;
                for (const auto& lane : m_automationManager->getLanes())
                    if (DAW::AutomationLaneCore::tryExtractClipIdFromParameterId(lane.parameterId) == clipId)
                        affected.emplace_back(lane.trackId, lane.parameterId);
                if (!m_automationManager->removeClipAutomationForIds({clipId}))
                    return;
                for (const auto& lane : affected)
                    hideAutomationLane(lane.first, lane.second);
                if (auto* renderer = findClipRendererFor(c->id))
                    renderer->setAutomationActive(false);
                repaint();
            }) : std::function<void(ArrangementClipModel*)>{};
        cb.openVocalTune = [this](ArrangementClipModel* c)
        {
            if (c == nullptr || m_engineClipManager == nullptr || onEngineClipVocalTuneRequested == nullptr)
                return;

            const auto mapped = m_uuidToEngineId.find(c->id);
            if (mapped == m_uuidToEngineId.end())
                return;

            if (auto* engineClip = m_engineClipManager->getClip(mapped->second))
                if (auto* audioClip = dynamic_cast<DAW::AudioClip*>(engineClip))
                    onEngineClipVocalTuneRequested(*audioClip);
        };

        cb.toggleVocalTuneBypass = [this](ArrangementClipModel* c)
        {
            if (c == nullptr || m_engineClipManager == nullptr || !onEngineClipVocalTuneBypassToggled)
                return;
            const auto mapped = m_uuidToEngineId.find(c->id);
            if (mapped == m_uuidToEngineId.end()) return;
            if (auto* engineClip = m_engineClipManager->getClip(mapped->second))
                if (auto* audioClip = dynamic_cast<DAW::AudioClip*>(engineClip))
                    onEngineClipVocalTuneBypassToggled(*audioClip);
        };

        cb.isVocalTuneBypassed = [this](ArrangementClipModel* c) -> bool
        {
            if (c == nullptr || m_engineClipManager == nullptr || !onEngineClipIsVocalTuneBypassed)
                return false;
            const auto mapped = m_uuidToEngineId.find(c->id);
            if (mapped == m_uuidToEngineId.end()) return false;
            if (auto* engineClip = m_engineClipManager->getClip(mapped->second))
                if (auto* audioClip = dynamic_cast<DAW::AudioClip*>(engineClip))
                    return onEngineClipIsVocalTuneBypassed(*audioClip);
            return false;
        };

        cb.normalizeClip = [this](ArrangementClipModel* c)
        {
            if (c != nullptr)
                toggleClipPeakNormalize(c->id);
        };

        cb.isClipNormalized = [this](ArrangementClipModel* c) -> bool
        {
            return c != nullptr && isClipPeakNormalized(c->id);
        };

        ClipContextMenuCore::show(clip, screenPos, cb, fs, this);
    }

    void ArrangementViewCore::showEmptyTrackContextMenu(juce::Point<int> screenPos,
                                                        juce::Point<int> localPos)
    {
        ClipContextCallbacks cb;
        cb.clickTime  = screenXToTime(localPos.x);
        cb.clickTrack = trackIndexAt(localPos);
        cb.canPaste   = [this]() { return !m_clipboardClips.empty(); };
        cb.pasteClip  = [this](double t, int tr) { onClipPaste(t, tr); };

        ClipContextMenuCore::showOnEmptyTrack(screenPos, cb, this);
    }

    void ArrangementViewCore::onClipVoiceCleaner(ArrangementClipModel* clip)
    {
        if (clip == nullptr || m_voiceCleanerBusy)
            return;
        const auto id = clip->id;

        // Preview is a temporary, in-memory, per-clip playback cache.
        // Render on a worker, publish the immutable audio cache on the UI
        // thread, then the existing AudioEngine picks it up on its NEXT audio
        // block through AudioFileManager's atomic change generation.
        // Never run the long offline STFT inside the realtime callback.
        class VoiceCleanerPanel final : public juce::Component, private juce::Timer
        {
        public:
            std::function<void(float, float, int)> onApply;

            VoiceCleanerPanel(ArrangementViewCore& view, juce::Uuid selected)
                : owner(&view), clipUuid(selected)
            {
                setSize(218, 273);
                title.setText("VOICE CLEANER", juce::dontSendNotification);
                title.setTooltip("Audition this clip while the DAW plays. Apply uses these settings on all selected clips.");
                title.setJustificationType(juce::Justification::centred);
                title.setColour(juce::Label::textColourId, juce::Colour(0xFF59F5CE));
                title.setFont(juce::Font("Segoe UI", 13.0f, juce::Font::bold));
                addAndMakeVisible(title);

                amount.setSliderStyle(juce::Slider::RotaryVerticalDrag);
                amount.setTextBoxStyle(juce::Slider::TextBoxBelow, false, 70, 19);
                amount.setRange(0.0, 100.0, 1.0);
                amount.setValue(68.0, juce::dontSendNotification);
                amount.setTextValueSuffix("%");
                amount.setTooltip("During playback the knob re-renders a background audition. Apply commits the same settings.");
                amount.onValueChange = [this] { requestPreview(); };
                addAndMakeVisible(amount);

                focusLabel.setText("FOCUS", juce::dontSendNotification);
                focusLabel.setJustificationType(juce::Justification::centredLeft);
                addAndMakeVisible(focusLabel);
                focus.addItem("Auto", 1);
                focus.addItem("Crickets", 2);
                focus.addItem("Hiss / Room", 3);
                focus.setSelectedId(2, juce::dontSendNotification);
                focus.onChange = [this] { requestPreview(); };
                focus.setTooltip("Auto balances tones/noise. Crickets learns narrow tonal chirps.");
                addAndMakeVisible(focus);

                protect.setButtonText("Protect vocal detail");
                protect.setToggleState(true, juce::dontSendNotification);
                protect.onClick = [this] { requestPreview(); };
                addAndMakeVisible(protect);

                bypass.setButtonText("Bypass / compare dry");
                bypass.onClick = [this] { requestPreview(); };
                bypass.setTooltip("Instant dry comparison; turning bypass off restores preview.");
                addAndMakeVisible(bypass);

                status.setText("Preparing audition...", juce::dontSendNotification);
                status.setFont(juce::Font("Segoe UI", 9.5f, juce::Font::plain));
                status.setJustificationType(juce::Justification::centred);
                addAndMakeVisible(status);

                apply.setButtonText("Apply");
                apply.setColour(juce::TextButton::buttonColourId, juce::Colour(0xFF197E70));
                apply.onClick = [this]
                {
                    // Return playback to the actual source BEFORE the existing
                    // non-destructive offline batch records its original state.
                    stopPreview();
                    if (onApply)
                        onApply((float)amount.getValue() / 100.0f,
                                protect.getToggleState() ? 0.85f : 0.35f,
                                focus.getSelectedId());
                    if (auto* box = findParentComponentOfClass<juce::CallOutBox>())
                        box->dismiss();
                };
                cancel.setButtonText("Cancel");
                cancel.onClick = [this]
                {
                    stopPreview();
                    if (auto* box = findParentComponentOfClass<juce::CallOutBox>())
                        box->dismiss();
                };
                addAndMakeVisible(apply);
                addAndMakeVisible(cancel);

                // The cache is captured BEFORE any preview modification;
                // never read a mutated preview as the next "original".
                if (owner != nullptr && owner->m_engineAudioFiles != nullptr)
                {
                    const auto id = owner->m_uuidToEngineId.find(clipUuid);
                    if (id != owner->m_uuidToEngineId.end())
                    {
                        engineId = id->second;
                        original = owner->m_engineAudioFiles->getCachedAudioSnapshot(engineId);
                        const bool normalized = owner->m_engineAudioFiles->isPeakNormalized(engineId);
                        if (normalized)
                            previewError = "Disable Normalize to audition";
                    }
                }
                if (original == nullptr)
                    previewError = "No loaded audio to audition";
                else if (original->getBufferRef().getNumChannels() > 2
                      || original->sampleRate <= 0.0
                      || (double)original->getBufferRef().getNumSamples()
                            > original->sampleRate * 300.0)
                    previewError = "Preview supports clips up to 5 min";
                if (previewError.isNotEmpty())
                    status.setText(previewError, juce::dontSendNotification);
                else
                    previewPending = true;

                startTimer(125); // coalesce rapid touch knob movements
            }

            ~VoiceCleanerPanel() override
            {
                stopTimer();
                stopPreview();
            }

            void paint(juce::Graphics& g) override
            {
                g.fillAll(juce::Colour(0xFF16232B));
                g.setColour(juce::Colour(0xFFFF1F83).withAlpha(0.70f));
                g.drawRoundedRectangle(getLocalBounds().toFloat().reduced(0.7f),
                                       7.0f, 1.0f);
            }

            void resized() override
            {
                auto area = getLocalBounds().reduced(9, 6);
                title.setBounds(area.removeFromTop(22));
                amount.setBounds(area.removeFromTop(88));
                auto row = area.removeFromTop(28);
                focusLabel.setBounds(row.removeFromLeft(56));
                focus.setBounds(row);
                protect.setBounds(area.removeFromTop(25));
                bypass.setBounds(area.removeFromTop(26));
                status.setBounds(area.removeFromTop(25));
                area.removeFromTop(5);
                auto buttons = area.removeFromTop(31);
                apply.setBounds(buttons.removeFromLeft(94).reduced(2));
                cancel.setBounds(buttons.removeFromRight(94).reduced(2));
            }

        private:
            void restoreOriginal()
            {
                if (owner == nullptr || original == nullptr || engineId.isEmpty()
                    || owner->m_engineAudioFiles == nullptr || previewPublished == nullptr)
                    return;
                auto* files = owner->m_engineAudioFiles;
                // External Normalize, import, Undo or another processor owns
                // the source if this pointer no longer matches our preview.
                if (files->getCachedAudioSnapshot(engineId) == previewPublished)
                    files->shareSnapshotForClip(original, engineId);
                previewPublished.reset();
            }

            void requestPreview()
            {
                ++requestedVersion;
                previewPending = true;
                if (bypass.getToggleState() || amount.getValue() <= 0.0)
                {
                    restoreOriginal(); // bypass is immediate, not queued
                    status.setText("DRY / bypass", juce::dontSendNotification);
                    previewPending = false;
                }
                else if (previewError.isNotEmpty())
                {
                    status.setText(previewError, juce::dontSendNotification);
                    previewPending = false;
                }
                else
                    status.setText("Updating live audition...", juce::dontSendNotification);
            }

            void stopPreview()
            {
                ++requestedVersion; // invalidate worker results after close
                previewPending = false;
                restoreOriginal();
            }

            void timerCallback() override
            {
                if (!previewPending || rendering || previewError.isNotEmpty()
                    || bypass.getToggleState() || amount.getValue() <= 0.0)
                    return;
                if (owner == nullptr || original == nullptr
                    || owner->m_clipState.findClip(clipUuid) == nullptr)
                {
                    previewPending = false;
                    status.setText("Clip unavailable", juce::dontSendNotification);
                    return;
                }

                previewPending = false;
                rendering = true;
                const int version = requestedVersion;
                const auto base = original;
                const auto settings = currentOptions();
                const int key = currentProfileKey();
                const auto cachedWet = key == wetProfileKey ? wetProfile : nullptr;
                const juce::Component::SafePointer<VoiceCleanerPanel> safePanel(this);

                // Learn+clean once for a given Focus/Protect profile. Moving
                // ONLY Amount then blends immutable dry and 100%-wet arrays
                // on a worker, so touch adjustments do NOT repeat FFT work.
                // The offline Apply uses the identical dry/wet DSP law.
                std::thread([base, settings, key, cachedWet, version, safePanel]()
                {
                    DAW::AudioFileManager::PreparedAudio result;
                    std::shared_ptr<const DAW::AudioFileManager::CachedAudio> wet = cachedWet;
                    juce::String error;
                    try
                    {
                        const auto& in = base->getBufferRef();
                        const int channels = in.getNumChannels();
                        const int samples = in.getNumSamples();
                        if (channels < 1 || channels > 2 || samples <= 0)
                            error = "Preview source unavailable";
                        else
                        {
                            if (!wet)
                            {
                                auto decodedWet = std::make_shared<DAW::AudioFileManager::CachedAudio>();
                                decodedWet->sampleRate = base->sampleRate;
                                decodedWet->buffer.setSize(channels, samples);
                                auto full = settings;
                                full.strength = 1.0f;
                                for (int ch = 0; ch < channels; ++ch)
                                {
                                    if (!VoiceCleanerDspCore::process(
                                            in.getReadPointer(ch),
                                            decodedWet->buffer.getWritePointer(ch),
                                            samples, base->sampleRate, full))
                                    {
                                        error = "Cannot analyze audition";
                                        break;
                                    }
                                }
                                if (error.isEmpty())
                                    wet = std::move(decodedWet);
                            }

                            if (error.isEmpty() && wet)
                            {
                                auto decoded = std::make_shared<DAW::AudioFileManager::CachedAudio>();
                                decoded->sampleRate = base->sampleRate;
                                decoded->buffer.setSize(channels, samples);
                                const auto& filtered = wet->getBufferRef();
                                for (int ch = 0; ch < channels; ++ch)
                                {
                                    const float* dry = in.getReadPointer(ch);
                                    const float* fx = filtered.getReadPointer(ch);
                                    float* dst = decoded->buffer.getWritePointer(ch);
                                    for (int i = 0; i < samples; ++i)
                                        dst[i] = dry[i] + settings.strength * (fx[i] - dry[i]);
                                }
                                result.decodedSource = std::move(decoded);
                                result.result.success = true;
                                result.result.sampleRate = base->sampleRate;
                                result.result.numChannels = channels;
                                result.result.numSamples = samples;
                            }
                        }
                    }
                    catch (const std::exception& e)
                    {
                        error = juce::String("Preview failed: ") + e.what();
                    }
                    catch (...)
                    {
                        error = "Preview processing failed";
                    }
                    juce::MessageManager::callAsync(
                        [safePanel, version, key, wet = std::move(wet),
                         result = std::move(result), error]() mutable
                        {
                            if (safePanel != nullptr)
                                safePanel->finishPreview(version, key, std::move(wet),
                                                         std::move(result), error);
                        });
                }).detach();
            }

            int currentProfileKey() const
            {
                return focus.getSelectedId() * 2
                    + (protect.getToggleState() ? 1 : 0);
            }

            VoiceCleanerDspCore::Options currentOptions() const
            {
                VoiceCleanerDspCore::Options options;
                options.strength = (float)amount.getValue() / 100.0f;
                options.voiceProtection =
                    protect.getToggleState() ? 0.85f : 0.35f;
                options.focus = focus.getSelectedId() == 2
                    ? VoiceCleanerDspCore::Focus::Crickets
                    : focus.getSelectedId() == 3
                        ? VoiceCleanerDspCore::Focus::Broadband
                        : VoiceCleanerDspCore::Focus::Auto;
                return options;
            }

            void finishPreview(
                               int version, int profileKey,
                               std::shared_ptr<const DAW::AudioFileManager::CachedAudio> wet,
                               DAW::AudioFileManager::PreparedAudio prepared,
                               const juce::String& error)
            {
                rendering = false;
                // A knob-only change can reuse the expensive spectral
                // analysis even when its audition version went stale.
                if (wet && profileKey == currentProfileKey())
                {
                    wetProfile = std::move(wet);
                    wetProfileKey = profileKey;
                }
                if (version != requestedVersion || bypass.getToggleState()
                    || amount.getValue() <= 0.0)
                {
                    previewPending = version != requestedVersion
                        && amount.getValue() > 0.0 && !bypass.getToggleState();
                    return;
                }
                if (owner == nullptr || owner->m_engineAudioFiles == nullptr
                    || owner->m_clipState.findClip(clipUuid) == nullptr)
                    return;
                if (error.isNotEmpty() || !prepared.result.success)
                {
                    status.setText(error.isNotEmpty() ? error
                        : "Preview render failed", juce::dontSendNotification);
                    return;
                }

                auto* files = owner->m_engineAudioFiles;
                const auto current = files->getCachedAudioSnapshot(engineId);
                if (current != original && current != previewPublished)
                {
                    // Somebody changed the canonical source while this worker
                    // ran. Refuse to overwrite newer edits.
                    status.setText("Source changed; reopen cleaner",
                                   juce::dontSendNotification);
                    previewError = "Source changed";
                    return;
                }
                if (files->publishPreparedForClip(engineId, prepared).success)
                {
                    previewPublished = files->getCachedAudioSnapshot(engineId);
                    status.setText("PREVIEW ACTIVE (this clip)", juce::dontSendNotification);
                }
                else
                    status.setText("Could not audition clip", juce::dontSendNotification);
            }

            juce::Component::SafePointer<ArrangementViewCore> owner;
            juce::Uuid clipUuid;
            juce::String engineId;
            DAW::AudioFileManager::CachedAudioHandle original, previewPublished;
            std::shared_ptr<const DAW::AudioFileManager::CachedAudio> wetProfile;
            int wetProfileKey = -1;
            juce::String previewError;
            int requestedVersion = 0;
            bool previewPending = false;
            bool rendering = false;
            juce::Label title, focusLabel, status;
            juce::Slider amount;
            ::DAW::UI::ApexChoiceBox focus;
            juce::ToggleButton protect, bypass;
            juce::TextButton apply, cancel;
        };

        auto panel = std::make_unique<VoiceCleanerPanel>(*this, id);
        juce::Component::SafePointer<ArrangementViewCore> safeOwner(this);
        panel->onApply = [safeOwner, id](float strength, float voiceProtect, int focus)
        {
            if (safeOwner != nullptr)
                if (auto* active = safeOwner->m_clipState.findClip(id))
                    safeOwner->runClipVoiceCleaner(active, strength, voiceProtect, focus);
        };
        auto* renderer = findClipRendererFor(id);
        const auto anchor = renderer != nullptr
            ? renderer->getScreenBounds().withWidth(juce::jmin(100, renderer->getWidth()))
            : getScreenBounds().withSizeKeepingCentre(20, 20);
        juce::CallOutBox::launchAsynchronously(std::move(panel), anchor, nullptr);
    }

    void ArrangementViewCore::runClipVoiceCleaner(ArrangementClipModel* clip,
                                                   float strength,
                                                   float voiceProtection,
                                                   int focus)
    {
        if (clip == nullptr || m_voiceCleanerBusy || m_engineClipManager == nullptr
            || m_engineAudioFiles == nullptr)
            return;

        // A right-click NEVER changes the multi-selection. Capture the exact
        // selection at Apply time and keep stable IDs across background work.
        // A click on an unselected clip applies to that clip only.
        struct CleanItem
        {
            juce::Uuid id;
            juce::String engineId;
            juce::File original;
            juce::File rendered;
            DAW::AudioFileManager::CachedAudioHandle originalCache;
            VoiceCleanerOfflineCore::RenderResult result;
        };
        auto items = std::make_shared<std::vector<CleanItem>>();
        juce::String unsupportedCacheState;
        auto add = [this, &items, &unsupportedCacheState](const juce::Uuid& id)
        {
            auto* model = m_clipState.findClip(id);
            if (!model || model->sourcePath.empty())
                return;
            const auto mapped = m_uuidToEngineId.find(id);
            if (mapped == m_uuidToEngineId.end())
                return;
            auto* engineClip = dynamic_cast<DAW::AudioClip*>(
                m_engineClipManager->getClip(mapped->second));
            if (engineClip == nullptr)
                return;
            // The offline worker renders from a file path. Do NOT silently
            // discard a pending AudioFileManager normalization that lives in
            // the current in-memory cache rather than in that source file.
            // Until a cache-authoritative offline renderer is implemented,
            // abort the entire batch with an actionable message.
            if (m_engineAudioFiles->isPeakNormalized(mapped->second))
            {
                unsupportedCacheState = "One or more selected clips have an active Normalize state. "
                    "Turn Normalize off before Voice Cleaner, or bounce the clip first; "
                    "the original and normalized audio were not changed.";
                return;
            }
            auto originalCache = m_engineAudioFiles->getCachedAudioSnapshot(mapped->second);
            if (!originalCache)
                return;
            const juce::File original(juce::String(model->sourcePath));
            if (!original.existsAsFile()) return;

            const auto parent = original.getParentDirectory();
            const auto dir = parent.getFileName() == "_APEX_Processed"
                ? parent : parent.getChildFile("_APEX_Processed");
            const auto output = dir.getChildFile(original.getFileNameWithoutExtension()
                + "_VoiceCleaner_" + juce::Uuid().toString() + ".wav");
            items->push_back({ id, mapped->second, original, output,
                               std::move(originalCache), {} });
        };
        if (m_selection.isSelected(clip->id))
            for (const auto& id : m_selection.getSelectedIds())
                add(id);
        else
            add(clip->id);

        if (items->empty() || unsupportedCacheState.isNotEmpty())
        {
            juce::AlertWindow::showMessageBoxAsync(juce::AlertWindow::WarningIcon,
                "APEX Voice Cleaner",
                unsupportedCacheState.isNotEmpty() ? unsupportedCacheState
                    : "Select at least one loaded audio clip.");
            return;
        }

        // Guard against reentrant click/undo while worker prepares the batch.
        // No blocking file I/O, FFT or allocations enter the audio callback.
        m_voiceCleanerBusy = true;
        m_voiceCleanerStatus = "VOICE CLEANER  |  Processing "
            + juce::String((int)items->size()) + " clip(s)";
        repaint(m_ruler.getBounds());
        appendDebugLog("[VoiceCleaner] rendering " + juce::String((int)items->size())
            + " audio clip(s), sources untouched");

        const juce::Component::SafePointer<ArrangementViewCore> weakOwner(this);
        VoiceCleanerDspCore::Options settings;
        settings.strength = juce::jlimit(0.0f, 1.0f, strength);
        settings.voiceProtection = juce::jlimit(0.0f, 1.0f, voiceProtection);
        settings.focus = focus == 2 ? VoiceCleanerDspCore::Focus::Crickets
                       : focus == 3 ? VoiceCleanerDspCore::Focus::Broadband
                                    : VoiceCleanerDspCore::Focus::Auto;
        std::thread([weakOwner, items, settings]()
        {
            juce::String error;
            try
            {
                int rendered = 0;
                for (auto& item : *items)
                {
                    item.result = VoiceCleanerOfflineCore::render(item.original,
                                                                  item.rendered, settings);
                    if (!item.result.success)
                    {
                        error = item.original.getFileName() + ": " + item.result.error;
                        break;
                    }
                    const int done = ++rendered;
                    const int total = (int)items->size();
                    juce::MessageManager::callAsync([weakOwner, done, total]()
                    {
                        if (weakOwner == nullptr || !weakOwner->m_voiceCleanerBusy) return;
                        weakOwner->m_voiceCleanerStatus = "VOICE CLEANER  |  Processed "
                            + juce::String(done) + " / " + juce::String(total);
                        weakOwner->repaint(weakOwner->m_ruler.getBounds());
                    });
                }
            }
            catch (const std::exception& e)
            {
                error = juce::String("DSP failed: ") + juce::String(e.what());
            }
            catch (...)
            {
                error = "Unexpected offline render failure.";
            }

            // No partial batch publish. Remove only this operation's unique
            // generated files on failure, never delete source recordings.
            if (error.isNotEmpty())
                for (const auto& item : *items)
                    item.rendered.deleteFile();

            juce::MessageManager::callAsync([weakOwner, items, error]()
            {
                if (weakOwner == nullptr) return;
                auto& view = *weakOwner.getComponent();
                view.m_voiceCleanerBusy = false;
                view.m_voiceCleanerStatus.clear();
                view.repaint(view.m_ruler.getBounds());
                if (error.isNotEmpty())
                {
                    view.appendDebugLog("[VoiceCleaner] failed: " + error);
                    juce::AlertWindow::showMessageBoxAsync(
                        juce::AlertWindow::WarningIcon, "APEX Voice Cleaner", error);
                    return;
                }

                // Abort if any target was removed, remapped or edited since
                // dispatch; never apply stale processed audio over a new take.
                for (const auto& item : *items)
                {
                    auto* current = view.m_clipState.findClip(item.id);
                    const auto mapped = view.m_uuidToEngineId.find(item.id);
                    if (current == nullptr || mapped == view.m_uuidToEngineId.end()
                        || mapped->second != item.engineId
                        || juce::String(current->sourcePath) != item.original.getFullPathName()
                        || !item.result.success
                        || item.result.prepared.decodedSource == nullptr)
                    {
                        view.appendDebugLog("[VoiceCleaner] discarded stale batch");
                        for (const auto& stale : *items) stale.rendered.deleteFile();
                        return;
                    }
                }

                struct AppliedClean
                {
                    juce::Uuid id;
                    juce::String engineId;
                    juce::File beforeFile;
                    juce::File afterFile;
                    DAW::AudioFileManager::CachedAudioHandle before;
                    DAW::AudioFileManager::CachedAudioHandle after;
                };
                std::vector<AppliedClean> changes;
                changes.reserve(items->size());
                for (auto& item : *items)
                {
                    const auto loaded = view.m_engineAudioFiles->publishPreparedForClip(
                        item.engineId, item.result.prepared);
                    if (!loaded.success)
                    {
                        for (const auto& changed : changes)
                            view.m_engineAudioFiles->shareSnapshotForClip(changed.before,
                                                                           changed.engineId);
                        for (const auto& failure : *items) failure.rendered.deleteFile();
                        juce::AlertWindow::showMessageBoxAsync(
                            juce::AlertWindow::WarningIcon, "APEX Voice Cleaner",
                            "Could not publish processed audio. Original clips preserved.");
                        return;
                    }
                    changes.push_back({ item.id, item.engineId,
                                        item.original, item.rendered,
                                        item.originalCache,
                                        view.m_engineAudioFiles->getCachedAudioSnapshot(item.engineId) });
                }

                // The originals and per-generation WAVs stay untouched,
                // allowing Ctrl+Z/Redo to walk 5, 50 or more applications
                // within APEX's existing global history depth (10,000).
                auto apply = [weakOwner, changes](bool processed)
                {
                    if (weakOwner == nullptr) return;
                    auto& v = *weakOwner.getComponent();
                    if (v.m_engineAudioFiles == nullptr || v.m_engineClipManager == nullptr)
                        return;

                    juce::ScopedValueSetter<bool> guard(v.m_syncingArrangementToEngine, true);
                    for (const auto& item : changes)
                    {
                        auto* model = v.m_clipState.findClip(item.id);
                        const auto mapped = v.m_uuidToEngineId.find(item.id);
                        if (model == nullptr || mapped == v.m_uuidToEngineId.end()
                            || mapped->second != item.engineId)
                            continue;
                        auto* ec = dynamic_cast<DAW::AudioClip*>(
                            v.m_engineClipManager->getClip(item.engineId));
                        if (ec == nullptr) continue;

                        v.m_engineAudioFiles->shareSnapshotForClip(
                            processed ? item.after : item.before, item.engineId);
                        const auto file = processed ? item.afterFile : item.beforeFile;
                        model->sourcePath = file.getFullPathName().toStdString();
                        model->bumpWaveformVisualVersion();
                        model->bumpProcessedWaveformVersion();
                        ec->setSourceFile(file);
                        v.m_clipState.updateClip(*model);
                        v.syncClipToEngine(*model);
                        v.upsertClipRenderer(item.id);
                    }
                };

                // Caches are staged but no engine paths were changed yet.
                // Commit once now, then enter ONE unified Undo/Redo command.
                apply(true);
                view.m_undo.executeCommand(std::make_unique<LambdaArrangementCommand>(
                    changes.size() > 1 ? "Voice Cleaner Selected Clips" : "Voice Cleaner",
                    [apply]() { apply(true); },
                    [apply]() { apply(false); },
                    true));
                view.appendDebugLog("[VoiceCleaner] committed " +
                    juce::String((int)changes.size()) + " audio clip(s) to global undo");
            });
        }).detach();
    }

    void ArrangementViewCore::onClipBounce(ArrangementClipModel* clip)
    {
        // Load source buffer from file
        juce::File f(clip->sourcePath);
        if (!f.existsAsFile()) return;

        juce::AudioFormatManager fmt;
        fmt.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> reader(fmt.createReaderFor(f));
        if (!reader) return;

        const int srcLen = (int)reader->lengthInSamples;
        juce::AudioBuffer<float> src((int)reader->numChannels, srcLen);
        reader->read(&src, 0, srcLen, 0, true, true);

        // The bounce stretches decoded frames without changing the file rate.
        const double sourceRate = reader->sampleRate > 0.0 ? reader->sampleRate : m_engineSampleRate;
        m_bounceCore.onBounceComplete = [this, clipId = clip->id, sourceRate]
            (const ArrangementClipModel& newModel, juce::AudioBuffer<float>&& buf)
        {
            // Update clip, update waveform from bounced buffer
            auto* c = m_clipState.findClip(clipId);
            if (!c) return;
            c->timePitch = newModel.timePitch; // identity after bounce

            // Update waveform from the processed audio
            if (auto* renderer = findClipRendererFor(clipId))
            {
                const bool activateNow = renderer->isVisible()
                    && renderer->shouldRenderWaveform();
                renderer->getWaveformCache().requestOwnedBuffer(std::move(buf), sourceRate, activateNow);
                renderer->setHQRendered(true);
                renderer->setRenderingStretch(false);
            }
        };

        m_bounceCore.bounceClip(*clip, src, m_engineSampleRate);

        // Show "rendering" badge while bouncing
        if (auto* renderer = findClipRendererFor(clip->id))
            renderer->setRenderingStretch(true);
    }

    void ArrangementViewCore::onClipFreeze(ArrangementClipModel* clip)
    {
        juce::File f(clip->sourcePath);
        if (!f.existsAsFile()) return;

        juce::AudioFormatManager fmt;
        fmt.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> reader(fmt.createReaderFor(f));
        if (!reader) return;

        const int srcLen = (int)reader->lengthInSamples;
        juce::AudioBuffer<float> src((int)reader->numChannels, srcLen);
        reader->read(&src, 0, srcLen, 0, true, true);

        auto& fs = m_freezeStates[clip->id];
        m_bounceCore.freezeClip(*clip, fs, src, m_engineSampleRate);

        if (auto* renderer = findClipRendererFor(clip->id))
        {
            renderer->setFrozen(true);
            renderer->setRenderingStretch(false);
        }
    }

    void ArrangementViewCore::onClipUnfreeze(ArrangementClipModel* clip)
    {
        auto it = m_freezeStates.find(clip->id);
        if (it == m_freezeStates.end()) return;

        m_bounceCore.unfreezeClip(*clip, it->second);
        m_freezeStates.erase(it);

        if (auto* renderer = findClipRendererFor(clip->id))
            renderer->setFrozen(false);
    }

    void ArrangementViewCore::onClipPreset(ArrangementClipModel* clip,
                                             const std::string& presetName)
    {
        if (!clip) return;
        const TimePitchState oldState = TimePitchPresetsCore::applyPreset(presetName, *clip);

        // Keep the curve's on-screen visibility across preset applies.
        const bool curveWasVisible = isPresetCurveVisible(clip);

        // Create undo action
        m_undo.perform(new TimePitchSetStateAction(
            clip->id, juce::String(clip->clipName),
            oldState, clip->timePitch,
            [this, clipId = clip->id](const TimePitchState& s)
            {
                if (auto* c = m_clipState.findClip(clipId))
                {
                    c->timePitch = s;
                    clearPresetAutomationLanes(c);
                    createPresetAutomationLanes(c, s);
                    syncClipToEngine(*c);
                    rebuildClipRenderers();
                }
            }));

        // The preset's pitch/stretch curve is created (so it can be seen and
        // edited) but its lane rows are NOT forced into the timeline: the
        // Presets menu's "Show Preset Curve" toggle reveals them on demand.
        // The engine reads the values from the engine clip (pushToAudioClip);
        // an enabled lane curve overrides them inside its drawn region.
        clearPresetAutomationLanes(clip);
        createPresetAutomationLanes(clip, clip->timePitch);
        if (curveWasVisible)
            setPresetCurveVisible(clip, true);

        // Apply the preset to the clip itself so it is audible immediately
        // and the Presets menu check mark matches. The curve above overrides
        // this value between its dots.
        syncClipToEngine(*clip);

        rebuildClipRenderers();
    }

    void ArrangementViewCore::onClipResetTP(ArrangementClipModel* clip)
    {
        if (!clip) return;
        const TimePitchState oldState = clip->timePitch;
        clip->timePitch = TimePitchState{}; // identity

        m_undo.perform(new TimePitchSetStateAction(
            clip->id, juce::String(clip->clipName),
            oldState, clip->timePitch,
            [this, clipId = clip->id](const TimePitchState& s)
            {
                if (auto* c = m_clipState.findClip(clipId))
                {
                    c->timePitch = s;
                    clearPresetAutomationLanes(c);
                    createPresetAutomationLanes(c, s);
                    syncClipToEngine(*c);
                    rebuildClipRenderers();
                }
            }));

        // Reset clears the preset curve entirely (identity state) and hides
        // its lane rows.
        clearPresetAutomationLanes(clip);
        setPresetCurveVisible(clip, false);

        // Push the identity state to the engine clip so the reset is audible.
        syncClipToEngine(*clip);

        rebuildClipRenderers();
    }

    void ArrangementViewCore::clearPresetAutomationLanes(ArrangementClipModel* clip)
    {
        if (clip == nullptr || m_automationManager == nullptr || m_engineClipManager == nullptr)
            return;

        const auto mapped = m_uuidToEngineId.find(clip->id);
        if (mapped == m_uuidToEngineId.end())
            return;

        auto* engineClip = m_engineClipManager->getClip(mapped->second);
        if (engineClip == nullptr)
            return;

        const DAW::TrackID trackId = engineClip->getTrackID();
        const juce::String engineClipId = mapped->second;

        // Presets write pitch/stretch through ClipTimePitchBridgeCore and must
        // not leave automation lanes behind: an enabled clip pitch/stretch lane
        // overrides the clip's own parameters inside the drawn region, so a
        // leftover preset lane makes the knobs look broken. Remove both the
        // model lane (so the override stops) and the lane row (so it goes away).
        const juce::String pitchParam = DAW::AutomationLaneCore::makeClipPitchParameterId(engineClipId);
        const juce::String stretchParam = DAW::AutomationLaneCore::makeClipStretchParameterId(engineClipId);

        m_automationManager->clearLane(trackId, pitchParam);
        m_automationManager->clearLane(trackId, stretchParam);
        hideAutomationLane(trackId, pitchParam);
        hideAutomationLane(trackId, stretchParam);

        m_automationManager->publishSnapshot();
    }

    void ArrangementViewCore::createPresetAutomationLanes(ArrangementClipModel* clip,
                                                          const TimePitchState& state)
    {
        if (clip == nullptr || m_automationManager == nullptr || m_engineClipManager == nullptr)
            return;

        const auto mapped = m_uuidToEngineId.find(clip->id);
        if (mapped == m_uuidToEngineId.end())
            return;

        auto* engineClip = m_engineClipManager->getClip(mapped->second);
        if (engineClip == nullptr)
            return;

        const DAW::TrackID trackId = engineClip->getTrackID();
        const juce::String engineClipId = mapped->second;
        const int64_t startSample   = (int64_t)std::llround(clip->startTime * m_engineSampleRate);
        const int64_t lengthSamples = juce::jmax<int64_t>(1, (int64_t)std::llround(clip->length * m_engineSampleRate));

        // Preset curves cover only the final window (default 0.5 s), not the
        // whole clip: the engine applies a lane only between its first and
        // last dot, so the clip plays normally and the effect ramps in at the
        // end — a real curve down, localised where it belongs.
        const double presetCurveSr = m_engineSampleRate > 0.0 ? m_engineSampleRate : 48000.0;
        const int64_t curveWindow = juce::jmax<int64_t>(1, juce::jmin<int64_t>(
            lengthSamples, (int64_t) std::llround(0.5 * presetCurveSr)));
        const int64_t curveStart = startSample + lengthSamples - curveWindow;

        // Clip pitch lane — ramps from identity at the window start to the
        // preset's pitch at the clip end (a curve down for a pitch drop).
        const juce::String pitchParam = DAW::AutomationLaneCore::makeClipPitchParameterId(engineClipId);
        if (std::abs(state.pitchSemitones) > 0.05f)
        {
            auto& lane = m_automationManager->getOrCreateLane(trackId, pitchParam);
            lane.clear();
            lane.setDefaultValue(0.0f);
            lane.addPoint(curveStart, 0.0f);
            lane.addPoint(curveStart + curveWindow / 2, state.pitchSemitones * 0.35f);
            lane.addPoint(startSample + lengthSamples, state.pitchSemitones);
            lane.setCurveToNext(0, DAW::AutomationCurveType::Smooth);
            lane.setCurveToNext(1, DAW::AutomationCurveType::Smooth);
            lane.setVisible(true);
            lane.setEnabled(true);
        }
        else
        {
            m_automationManager->clearLane(trackId, pitchParam);
        }

        // Clip stretch lane — ramps 1.0 -> the preset's stretch ratio.
        const juce::String stretchParam = DAW::AutomationLaneCore::makeClipStretchParameterId(engineClipId);
        if (std::abs(state.stretchRatio - 1.0) > 0.01f)
        {
            auto& lane = m_automationManager->getOrCreateLane(trackId, stretchParam);
            lane.clear();
            lane.setDefaultValue(1.0f);
            lane.addPoint(curveStart, 1.0f);
            lane.addPoint(startSample + lengthSamples, state.stretchRatio);
            lane.setCurveToNext(0, DAW::AutomationCurveType::Smooth);
            lane.setVisible(true);
            lane.setEnabled(true);
        }
        else
        {
            m_automationManager->clearLane(trackId, stretchParam);
        }

        m_automationManager->publishSnapshot();

        // If the curve rows are currently on screen, rebuild them so the new
        // ramp is drawn instead of a stale lane that still shows the old
        // (flat) curve.
        if (isPresetCurveVisible(clip))
        {
            setPresetCurveVisible(clip, false);
            setPresetCurveVisible(clip, true);
        }
    }

    void ArrangementViewCore::applyPresetCurveEngineState(ArrangementClipModel* clip)
    {
        // The automation curve owns pitch/stretch between its dots. The clip's
        // static values stay at identity so before the first dot and after the
        // last dot the clip plays normally with no residual effect.
        if (clip == nullptr || m_engineClipManager == nullptr)
            return;

        const auto mapped = m_uuidToEngineId.find(clip->id);
        if (mapped == m_uuidToEngineId.end())
            return;

        auto* audioClip = dynamic_cast<DAW::AudioClip*>(m_engineClipManager->getClip(mapped->second));
        if (audioClip == nullptr)
            return;

        audioClip->setPitchTargetSemitones(0.0f);
        audioClip->setFineTuneCents(0.0f);
        audioClip->setTimeStretch(1.0f);
    }

    bool ArrangementViewCore::isPresetCurveVisible(const ArrangementClipModel* clip)
    {
        if (clip == nullptr || m_engineClipManager == nullptr)
            return false;

        const auto mapped = m_uuidToEngineId.find(clip->id);
        if (mapped == m_uuidToEngineId.end())
            return false;

        auto* engineClip = m_engineClipManager->getClip(mapped->second);
        if (engineClip == nullptr)
            return false;

        const auto containerIt = m_automationContainers.find(engineClip->getTrackID());
        if (containerIt == m_automationContainers.end() || containerIt->second == nullptr)
            return false;

        const juce::String engineClipId = mapped->second;
        return containerIt->second->hasLane(DAW::AutomationLaneCore::makeClipPitchParameterId(engineClipId))
            || containerIt->second->hasLane(DAW::AutomationLaneCore::makeClipStretchParameterId(engineClipId))
            || containerIt->second->hasLane(DAW::AutomationLaneCore::makeClipTapeStopParameterId(engineClipId));
    }

    void ArrangementViewCore::setPresetCurveVisible(const ArrangementClipModel* clip, bool visible)
    {
        if (clip == nullptr || m_engineClipManager == nullptr)
            return;

        const auto mapped = m_uuidToEngineId.find(clip->id);
        if (mapped == m_uuidToEngineId.end())
            return;

        auto* engineClip = m_engineClipManager->getClip(mapped->second);
        if (engineClip == nullptr)
            return;

        const DAW::TrackID trackId = engineClip->getTrackID();
        const juce::String engineClipId = mapped->second;

        const auto applyToLane = [this, trackId, visible](const juce::String& parameterId)
        {
            if (visible)
            {
                // Only reveal lanes that actually hold a preset curve — an
                // empty lane row would be visual noise.
                if (m_automationManager != nullptr)
                {
                    const auto* lane = m_automationManager->findLane(trackId, parameterId);
                    if (lane == nullptr || !lane->isEnabled() || lane->points.empty())
                        return;
                }
                showAutomationLane(trackId, parameterId);
            }
            else
            {
                hideAutomationLane(trackId, parameterId);
            }
        };

        applyToLane(DAW::AutomationLaneCore::makeClipPitchParameterId(engineClipId));
        applyToLane(DAW::AutomationLaneCore::makeClipStretchParameterId(engineClipId));
        applyToLane(DAW::AutomationLaneCore::makeClipTapeStopParameterId(engineClipId));
    }

    void ArrangementViewCore::togglePresetCurveVisibility(const ArrangementClipModel* clip)
    {
        setPresetCurveVisible(clip, !isPresetCurveVisible(clip));
    }

    // =========================================================================
    // Automate This Clip panel
    // =========================================================================

    void ArrangementViewCore::onClipOpenAutomationPanel(ArrangementClipModel* clip)
    {
        if (!clip) return;

        // Resolve the engine clip ID for correct parameter naming in automation lanes.
        juce::String resolvedEngineClipId;
        {
            const auto mapped = m_uuidToEngineId.find(clip->id);
            if (mapped != m_uuidToEngineId.end())
                resolvedEngineClipId = mapped->second;
        }

        // Fire the optional host-side callback so the main Clip Properties
        // workflow can handle automation from its own Automate button.
        if (m_engineClipManager != nullptr && onEngineClipAutomationRequested && resolvedEngineClipId.isNotEmpty())
        {
            if (auto* engineClip = m_engineClipManager->getClip(resolvedEngineClipId))
                onEngineClipAutomationRequested(*engineClip);
        }
    }

    // =========================================================================
    // Standard DAW clip operations
    // =========================================================================

    std::vector<ClipCheckedCopy::Snapshot> ArrangementViewCore::captureCopyAudio(
        const std::vector<ArrangementClipModel>& models)
    {
        std::vector<DAW::ClipID> ids;
        for (const auto& model:models)
        {
            const auto mapped=m_uuidToEngineId.find(model.id);
            if (mapped==m_uuidToEngineId.end()) return {};
            ids.push_back(mapped->second);
        }
        return captureCopyAudioById(ids);
    }

    bool ArrangementViewCore::playlistClipUnlocked(const DAW::ClipID& id) const
    {
        if (playlistHiddenLockedClips.count(id)) return false;
        for (const auto& mapping:m_uuidToEngineId)
            if (mapping.second==id)
                if (const auto* model=m_clipState.findClip(mapping.first))
                    return !model->locked;
        return true; // an alternate take need not have a visible arranger model
    }

    std::vector<ClipCheckedCopy::Snapshot> ArrangementViewCore::captureCopyAudioById(
        const std::vector<DAW::ClipID>& ids)
    {
        if (!m_engineClipManager || !m_engineAudioFiles || !m_automationManager
            || !m_clipRegionPlugins || !glueHasVocalTuneState || !glueProjectFile)
            return {};
        for (const auto& id:ids)
        {
            auto* audio=dynamic_cast<DAW::AudioClip*>(m_engineClipManager->getClip(id));
            auto cache=m_engineAudioFiles->getCachedAudioSnapshot(id);
            if (!audio || !cache || (audio->isPeakNormalizeActive()
                && !cache->hasReversibleNormalization())) return {};
        }
        auto snapshots=GlueRender::ClipGlueTransaction::capture(*m_engineClipManager,*m_engineAudioFiles,ids);
        if (snapshots.size()!=ids.size()) return {};
        try
        {
            for (auto& snapshot:snapshots)
            {
                if (m_clipRegionPlugins->hasPluginsForClip(snapshot.id)
                    && (!m_pluginFormatManager || !glueTransportStopped || !glueTransportStopped())) return {};
                auto chain=m_clipRegionPlugins->captureClipState(snapshot.id);
                std::vector<juce::String> pluginIds;
                for (const auto& entry:chain) pluginIds.push_back(entry.instanceId);
                if (glueHasVocalTuneState(snapshot.id))
                {
                    auto* integration=editVocalTuneIntegration?editVocalTuneIntegration():nullptr;
                    auto saved=std::make_shared<apex::vocaltune::ApexTuneIntegrationCore::EditSnapshot>();
                    if (!integration || !integration->captureEditSnapshot(snapshot.id,*saved)) return {};
                    auto* clip=dynamic_cast<DAW::AudioClip*>(m_engineClipManager->getClip(snapshot.id));
                    if (!clip || saved->state.sourceFile!=clip->getSourceFile()) return {};
                    if (saved->render.valid() && (saved->render.sampleRate!=snapshot.audio->sampleRate
                        || saved->render.audio->size()!=static_cast<size_t>(snapshot.audio->getBufferRef().getNumSamples())))
                        return {};
                    snapshot.tuning=std::move(saved);
                }
                snapshot.automation=m_automationManager->captureClipAutomationState(snapshot.id,pluginIds);
                if (!snapshot.automation.isValid()) return {};
                if (!chain.empty())
                    snapshot.fx=std::make_shared<const DAW::ClipRegionPluginCore::ClipStateSnapshot>(std::move(chain));
            }
        }
        catch (...) { return {}; }
        return snapshots;
    }

    void ArrangementViewCore::notifyPlaylistEditCommitted(const DAW::TrackID& trackId,bool applied)
    {
        ++m_playlistEditRevision;
        if(onPlaylistEditCommitted)
            onPlaylistEditCommitted(trackId,m_playlistEditRevision,applied);
    }

    bool ArrangementViewCore::editPlaylistChecked(const DAW::TrackID& trackId,
        const juce::StringArray& lanes,const juce::String& renameTo)
    {
        if(m_viewOnlyMode || glueRenderBusy || m_voiceCleanerBusy || !m_engineTrackManager
            || !m_engineClipManager || !m_engineAudioFiles || !glueProjectFile
            || !glueTransportStopped || !glueTransportStopped() || lanes.isEmpty()) return false;
        auto* tracks=m_engineTrackManager;
        auto* manager=m_engineClipManager;
        auto* files=m_engineAudioFiles;
        auto* track=tracks->getTrack(trackId);
        if(!track) return false;
        const auto project=glueProjectFile();
        const auto rate=m_engineSampleRate;
        auto* tuning=editVocalTuneIntegration?editVocalTuneIntegration():nullptr;
        const juce::Component::SafePointer<ArrangementViewCore> safe(this);
        auto guard=[safe,tracks,manager,files,trackId,project,rate,tuning]()
        {
            return safe && !safe->m_viewOnlyMode && !safe->glueRenderBusy && !safe->m_voiceCleanerBusy
                && safe->m_engineTrackManager==tracks && safe->m_engineClipManager==manager
                && safe->m_engineAudioFiles==files && safe->m_engineSampleRate==rate
                && safe->glueProjectFile && safe->glueProjectFile()==project
                && safe->glueTransportStopped && safe->glueTransportStopped()
                && tracks->getTrack(trackId)
                && (!tuning || (safe->editVocalTuneIntegration && safe->editVocalTuneIntegration()==tuning));
        };
        auto changed=[safe,tracks,manager,trackId](bool applied)
        {
            if(!safe) return;
            DAW::TrackPlaylistCompCore::publishPlaybackVisibility(*tracks,*manager);
            safe->refreshAutoCrossfadesForAllTracks();
            safe->notifyPlaylistEditCommitted(trackId,applied);
        };
        if(renameTo.isNotEmpty())
        {
            if(lanes.size()!=1 || renameTo.trim().isEmpty()) return false;
            for(const auto& lane:track->getPlaylists())
                if(lane.id==lanes[0])
                    return DAW::CommandManager::getInstance().executeChecked(
                        std::make_unique<ClipCheckedRenamePlaylist>(*tracks,trackId,lane.id,
                            lane.name,renameTo.trim(),guard,changed));
            return false;
        }
        if(track->getAuditionPlaylistId().isNotEmpty()) return false;
        auto before=track->getPlaylistState();
        auto after=before.createCopy();
        juce::StringArray unique;
        for(const auto& id:lanes)
        {
            if(id.isEmpty() || id=="main" || id==track->getMainPlaylistId()
                || id==track->getTargetPlaylistId() || unique.contains(id)) return false;
            bool found=false;
            for(int i=after.getNumChildren()-1;i>=0;--i)
                if(after.getChild(i).getProperty("id").toString()==id)
                {after.removeChild(i,nullptr);found=true;break;}
            if(!found) return false;
            unique.add(id);
        }
        std::vector<DAW::ClipID> ids;
        for(auto* clip:manager->getClipsOnTrack(trackId))
            if(clip && unique.contains(clip->getPlaylistId()))
            {
                if(!dynamic_cast<DAW::AudioClip*>(clip) || !playlistClipUnlocked(clip->getID()))
                    return false;
                ids.push_back(clip->getID());
            }
        std::unique_ptr<ClipCheckedDelete> removal;
        if(!ids.empty())
        {
            auto snapshots=captureCopyAudioById(ids);
            if(snapshots.size()!=ids.size()) return false;
            const CheckedClipFx fx{m_clipRegionPlugins,m_pluginFormatManager,m_automationManager,tuning};
            auto validate=[safe,manager](const DAW::ClipID& id)
            {
                return safe && manager->getClip(id) && safe->playlistClipUnlocked(id);
            };
            removal=std::make_unique<ClipCheckedDelete>(*manager,*files,std::move(snapshots),
                "Delete playlist clips",guard,validate,ClipCheckedDelete::Changed{},fx,true);
        }
        return DAW::CommandManager::getInstance().executeChecked(
            std::make_unique<ClipCheckedRemovePlaylist>(*tracks,*manager,trackId,before,after,
                unique,std::set<DAW::ClipID>(ids.begin(),ids.end()),std::move(removal),guard,changed));
    }

    bool ArrangementViewCore::createPlaylistChecked(const DAW::TrackID& trackId,
        const juce::String& duplicateSource)
    {
        if (m_viewOnlyMode || glueRenderBusy || m_voiceCleanerBusy || !m_engineTrackManager
            || !m_engineClipManager || !m_engineAudioFiles || !glueProjectFile
            || !glueTransportStopped || !glueTransportStopped()) return false;
        auto* tracks=m_engineTrackManager;
        auto* manager=m_engineClipManager;
        auto* files=m_engineAudioFiles;
        auto* track=tracks->getTrack(trackId);
        if(!track) return false;
        const auto project=glueProjectFile();
        const auto rate=m_engineSampleRate;
        auto* tuning=editVocalTuneIntegration?editVocalTuneIntegration():nullptr;
        const juce::Component::SafePointer<ArrangementViewCore> safe(this);
        auto guard=[safe,tracks,manager,files,trackId,project,rate,tuning]()
        {
            return safe && !safe->m_viewOnlyMode && !safe->glueRenderBusy && !safe->m_voiceCleanerBusy
                && safe->m_engineTrackManager==tracks && safe->m_engineClipManager==manager
                && safe->m_engineAudioFiles==files && safe->m_engineSampleRate==rate
                && safe->glueProjectFile && safe->glueProjectFile()==project
                && safe->glueTransportStopped && safe->glueTransportStopped()
                && tracks->getTrack(trackId)
                && (!tuning || (safe->editVocalTuneIntegration && safe->editVocalTuneIntegration()==tuning));
        };
        const auto before=track->getPlaylistState();
        auto after=before.createCopy();
        const auto newId=juce::Uuid().toString();
        juce::StringArray names;
        bool known=duplicateSource.isEmpty();
        for(const auto& lane:track->getPlaylists())
        {
            names.add(lane.name);
            known|=lane.id==duplicateSource;
        }
        if(!known) return false;
        int number=1;
        juce::String name;
        do {name=track->getName()+"."+juce::String(number++).paddedLeft('0',2);}
        while(names.contains(name,true));
        juce::ValueTree lane("Playlist");
        lane.setProperty("id",newId,nullptr);
        lane.setProperty("name",name,nullptr);
        after.addChild(lane,-1,nullptr);
        after.setProperty("main",newId,nullptr);
        after.setProperty("target",newId,nullptr);
        std::vector<DAW::ClipID> ids;
        if(duplicateSource.isNotEmpty())
            for(auto* clip:manager->getClipsOnTrack(trackId))
                if(clip && clip->getPlaylistId()==duplicateSource)
                {
                    // Other clip types need their own checked duplication.
                    if(!dynamic_cast<DAW::AudioClip*>(clip)) return false;
                    ids.push_back(clip->getID());
                }
        std::set<DAW::ClipID> newIds;
        std::unique_ptr<ClipCheckedCopy> copy;
        if(!ids.empty())
        {
            const auto snapshots=captureCopyAudioById(ids);
            if(snapshots.size()!=ids.size()) return false;
            std::vector<ClipCheckedCopy::Destination> dest;
            for(const auto& item:snapshots)
            {
                const auto id=juce::Uuid().toString();
                newIds.insert(id);
                dest.push_back({id,trackId,newId,(int64_t)(juce::int64)item.state.getProperty("startPosition")});
            }
            auto copyGuard=[guard,safe,manager,newIds]()
            {
                if(!guard()) return false;
                for(const auto& id:newIds)
                    if(manager->getClip(id) && !safe->playlistClipUnlocked(id)) return false;
                return true;
            };
            const CheckedClipFx fx{m_clipRegionPlugins,m_pluginFormatManager,m_automationManager,tuning};
            copy=std::make_unique<ClipCheckedCopy>(*manager,*files,snapshots,dest,
                "Duplicate playlist clips",copyGuard,ClipCheckedCopy::Changed{},fx);
        }
        auto changed=[safe,tracks,manager,trackId](bool applied)
        {
            if(!safe) return;
            DAW::TrackPlaylistCompCore::publishPlaybackVisibility(*tracks,*manager);
            safe->refreshAutoCrossfadesForAllTracks();
            safe->notifyPlaylistEditCommitted(trackId,applied);
            if(safe->onClipEditInfoChanged)
                safe->onClipEditInfoChanged(applied?"Playlist created":"Playlist creation undone");
        };
        return DAW::CommandManager::getInstance().executeChecked(
            std::make_unique<ClipCheckedCreatePlaylist>(*tracks,*manager,trackId,before,after,
                track->getAuditionPlaylistId(),newId,std::move(newIds),std::move(copy),guard,changed,
                duplicateSource.isEmpty()?"New Playlist":"Duplicate Playlist"));
    }

    int64_t ArrangementViewCore::snapPlaylistMoveDestination(int64_t original,int64_t requested) const
    {
        if (original<0 || requested<0 || !std::isfinite(m_engineSampleRate)
            || m_engineSampleRate<=0.0) return -1;
        if (m_lockHorizontal) return original;
        if (m_snapMode==SnapMode::Free) return requested;
        const double target=snapTimeToGrid(static_cast<double>(requested)/m_engineSampleRate)*m_engineSampleRate;
        if (!std::isfinite(target) || target<0.0
            || target>=static_cast<double>(std::numeric_limits<int64_t>::max())) return -1;
        return static_cast<int64_t>(std::llround(target));
    }

    bool ArrangementViewCore::moveAlternatePlaylistClipChecked(const DAW::TrackID& trackId,
        const juce::String& lane,const DAW::ClipID& id,int64_t from,int64_t to)
    {return moveAlternatePlaylistClipToLaneChecked(trackId,lane,lane,id,from,to);}

    bool ArrangementViewCore::moveAlternatePlaylistClipToLaneChecked(const DAW::TrackID& trackId,
        const juce::String& lane,const juce::String& destinationLane,const DAW::ClipID& id,int64_t from,int64_t to)
    {
        if (id.isEmpty() || lane.isEmpty() || destinationLane.isEmpty() || from<0 || to<0
            || (from==to && lane==destinationLane)
            || m_viewOnlyMode || glueRenderBusy || m_voiceCleanerBusy
            || !m_engineTrackManager || !m_engineClipManager || !m_engineAudioFiles
            || !glueProjectFile || !glueTransportStopped || !glueTransportStopped()) return false;
        auto* tracks=m_engineTrackManager;auto* manager=m_engineClipManager;auto* files=m_engineAudioFiles;
        auto* track=tracks->getTrack(trackId);
        auto* clip=dynamic_cast<DAW::AudioClip*>(manager->getClip(id));
        if (!track || !clip || clip->getTrackID()!=trackId || clip->getPlaylistId()!=lane
            || clip->getStartPosition()!=from || lane==track->getMainPlaylistId()
            || destinationLane==track->getMainPlaylistId()
            || track->getAuditionPlaylistId().isNotEmpty() || !playlistClipUnlocked(id)) return false;
        const auto project=glueProjectFile();const auto rate=m_engineSampleRate;
        const auto manifest=track->getPlaylistState().createCopy();
        auto* tuning=editVocalTuneIntegration?editVocalTuneIntegration():nullptr;
        const juce::Component::SafePointer<ArrangementViewCore> safe(this);
        auto guard=[safe,tracks,manager,files,trackId,lane,destinationLane,id,project,rate,manifest,tuning]()
        {
            if (!safe || safe->m_viewOnlyMode || safe->glueRenderBusy || safe->m_voiceCleanerBusy
                || safe->m_engineTrackManager!=tracks || safe->m_engineClipManager!=manager
                || safe->m_engineAudioFiles!=files || safe->m_engineSampleRate!=rate
                || !safe->glueProjectFile || safe->glueProjectFile()!=project
                || !safe->glueTransportStopped || !safe->glueTransportStopped()
                || !safe->playlistClipUnlocked(id)
                || (tuning && (!safe->editVocalTuneIntegration || safe->editVocalTuneIntegration()!=tuning)))
                return false;
            auto* current=tracks->getTrack(trackId);
            return current && current->getMainPlaylistId()!=lane
                && current->getMainPlaylistId()!=destinationLane && current->getAuditionPlaylistId().isEmpty()
                && playlistMetadataMatches(current->getPlaylistState(),manifest)
                && std::any_of(current->getPlaylists().begin(),current->getPlaylists().end(),
                    [&](const auto& p){return p.id==lane;})
                && std::any_of(current->getPlaylists().begin(),current->getPlaylists().end(),
                    [&](const auto& p){return p.id==destinationLane;});
        };
        if (!guard()) return false;
        auto originals=captureCopyAudioById({id});
        if (originals.size()!=1) return false;
        const auto& original=originals.front();
        // Position-dependent automation and stateful DSP need their own
        // relocation contract. Do not silently detach or retime them.
        if (original.tuning || (original.fx && !original.fx->empty())
            || original.automation.getNumChildren()!=0 || clip->isPeakNormalizeActive()
            || clip->getTimeStretch()!=1.0f || clip->getPitch()!=0.0f
            || clip->getFineTuneCents()!=0.0f || clip->getFormantSemitones()!=0.0f
            || clip->getPreserveFormants() || clip->getTimePitchMode()==DAW::TimePitchModeIds::Resample) return false;
        const CheckedClipFx fx{m_clipRegionPlugins,m_pluginFormatManager,m_automationManager,tuning};
        auto changed=[safe,tracks,manager,trackId](bool applied)
        {
            if (!safe) return;
            DAW::TrackPlaylistCompCore::publishPlaybackVisibility(*tracks,*manager);
            safe->refreshAutoCrossfadesForAllTracks();
            safe->notifyPlaylistEditCommitted(trackId,applied);
            if(safe->onClipEditInfoChanged)
                safe->onClipEditInfoChanged(applied?"Moved alternate clip":"Alternate clip move undone");
        };
        return DAW::CommandManager::getInstance().executeChecked(
            std::make_unique<ClipCheckedPlaylistTimelineMove>(*manager,*files,original,to,guard,changed,fx,destinationLane));
    }

    bool ArrangementViewCore::splitAlternatePlaylistClipChecked(const DAW::TrackID& trackId,
        const juce::String& lane,int64_t cursor)
    { return editAlternatePlaylistClipChecked(trackId,lane,cursor,cursor,true); }

    bool ArrangementViewCore::trimAlternatePlaylistClipChecked(const DAW::TrackID& trackId,
        const juce::String& lane,int64_t first,int64_t last)
    { return editAlternatePlaylistClipChecked(trackId,lane,first,last,false); }

    bool ArrangementViewCore::editAlternatePlaylistClipChecked(const DAW::TrackID& trackId,
        const juce::String& lane,int64_t cursor,int64_t selectionEnd,bool split)
    {
        if (lane.isEmpty() || cursor<0 || (split ? selectionEnd!=cursor : selectionEnd<=cursor)
            || m_viewOnlyMode || glueRenderBusy || m_voiceCleanerBusy
            || !m_engineTrackManager || !m_engineClipManager || !m_engineAudioFiles
            || !glueProjectFile || !glueTransportStopped || !glueTransportStopped()) return false;
        auto* tracks=m_engineTrackManager;
        auto* manager=m_engineClipManager;
        auto* files=m_engineAudioFiles;
        auto* track=tracks->getTrack(trackId);
        if (!track || lane==track->getMainPlaylistId()
            || track->getAuditionPlaylistId().isNotEmpty()) return false;
        const auto project=glueProjectFile();
        const auto rate=m_engineSampleRate;
        const auto manifest=track->getPlaylistState().createCopy();
        auto* tuning=editVocalTuneIntegration?editVocalTuneIntegration():nullptr;
        const juce::Component::SafePointer<ArrangementViewCore> safe(this);
        auto guard=[safe,tracks,manager,files,trackId,lane,project,rate,manifest,tuning]()
        {
            if (!safe || safe->m_viewOnlyMode || safe->glueRenderBusy || safe->m_voiceCleanerBusy
                || safe->m_engineTrackManager!=tracks || safe->m_engineClipManager!=manager
                || safe->m_engineAudioFiles!=files || safe->m_engineSampleRate!=rate
                || !safe->glueProjectFile || safe->glueProjectFile()!=project
                || !safe->glueTransportStopped || !safe->glueTransportStopped()
                || (tuning && (!safe->editVocalTuneIntegration || safe->editVocalTuneIntegration()!=tuning)))
                return false;
            auto* current=tracks->getTrack(trackId);
            return current && current->getMainPlaylistId()!=lane
                && current->getAuditionPlaylistId().isEmpty()
                && current->getPlaylistState().isEquivalentTo(manifest)
                && std::any_of(current->getPlaylists().begin(),current->getPlaylists().end(),
                    [&](const auto& p){return p.id==lane;});
        };
        if (!guard()) return false;
        DAW::ClipID id;
        int64_t begin=0,end=0;
        for (auto* item:manager->getClipsOnTrack(trackId))
        {
            if (!item || item->getPlaylistId()!=lane) continue;
            int64_t a=0,b=0;
            if (!playlistClipSpan(*item,a,b)) return false;
            if (split ? (cursor<=a || cursor>=b) : (selectionEnd<=a || cursor>=b)) continue;
            if (!split && (cursor==a && selectionEnd==b)) return false;
            if (!split && (cursor<a || selectionEnd>b)
                && !((cursor<a && selectionEnd==b)||(cursor==a && selectionEnd>b))) return false;
            auto* audio=dynamic_cast<DAW::AudioClip*>(item);
            if (id.isNotEmpty() || !audio || !playlistClipUnlocked(item->getID())
                || audio->getAutoCrossfadeState().hasAnyRange()
                || audio->getProcessedTimelineLength()!=audio->getLength()) return false;
            id=item->getID();begin=a;end=b;
        }
        if (id.isEmpty()) return false;
        // Undo must be able to restore the entire original interval without
        // overwriting an existing overlapping clip, even outside a trim.
        for (auto* other:manager->getClipsOnTrack(trackId))
        {
            if (!other || other->getID()==id || other->getPlaylistId()!=lane) continue;
            int64_t a=0,b=0;
            if (!playlistClipSpan(*other,a,b) || (a<end && b>begin)) return false;
        }
        auto originals=captureCopyAudioById({id});
        if (originals.size()!=1) return false;
        std::vector<ClipCheckedCopy::Snapshot> pieces;
        std::vector<ClipCheckedCopy::Destination> dest;
        if (split)
        {
            if (!planPlaylistReplacementTails(originals.front(),begin,cursor,rate,pieces,dest,true)
                || !planPlaylistReplacementTails(originals.front(),cursor,end,rate,pieces,dest,true)
                || pieces.size()!=2 || dest.size()!=2) return false;
        }
        else
        {
            const bool extending=cursor<begin || selectionEnd>end;
            const bool planned=extending
                ? planPlaylistIdentityExtension(originals.front(),cursor,selectionEnd,rate,pieces,dest)
                : planPlaylistReplacementTails(originals.front(),cursor,selectionEnd,rate,pieces,dest,true);
            if(!planned || pieces.size()!=1 || dest.size()!=1) return false;
        }
        auto preflight=playlistReplacementPreflight(*manager,playlistOriginalSpans(originals),
            playlistCopySpans(pieces,dest),guard);
        auto copyGuard=[guard,manager,pieces,dest,safe]()
        {
            if (!guard() || !playlistTailDestinationsClear(*manager,pieces,dest)) return false;
            for (const auto& item:dest)
                if (manager->getClip(item.id) && !safe->playlistClipUnlocked(item.id)) return false;
            return true;
        };
        auto validate=[safe,manager](const DAW::ClipID& clipId)
        {return safe && manager->getClip(clipId) && safe->playlistClipUnlocked(clipId);};
        auto changed=[safe,tracks,manager,trackId,split](bool applied)
        {
            if (!safe) return;
            DAW::TrackPlaylistCompCore::publishPlaybackVisibility(*tracks,*manager);
            safe->refreshAutoCrossfadesForAllTracks();
            safe->notifyPlaylistEditCommitted(trackId,applied);
            if (safe->onClipEditInfoChanged)
                safe->onClipEditInfoChanged(split?(applied?"Split alternate clip":"Alternate clip split undone")
                    :(applied?"Trimmed alternate clip":"Alternate clip trim undone"));
        };
        const CheckedClipFx fx{m_clipRegionPlugins,m_pluginFormatManager,m_automationManager,tuning};
        auto remove=std::make_unique<ClipCheckedDelete>(*manager,*files,std::move(originals),
            split?"Split alternate clip":"Trim alternate clip",guard,validate,ClipCheckedDelete::Changed{},fx,true);
        auto copy=std::make_unique<ClipCheckedCopy>(*manager,*files,pieces,dest,
            "Create retained clip fragments",copyGuard,ClipCheckedCopy::Changed{},fx);
        return DAW::CommandManager::getInstance().executeChecked(
            std::make_unique<ClipCheckedPlaylistReplace>(std::move(remove),std::move(copy),
                split?"Split Alternate Clip":"Trim Alternate Clip",changed,preflight));
    }

    bool ArrangementViewCore::promotePlaylistRangeChecked(const DAW::TrackID& track,
        const juce::String& source,const juce::String& target,int64_t begin,int64_t end)
    { return transferPlaylistRangeChecked(track,source,target,begin,end,false); }

    bool ArrangementViewCore::movePlaylistRangeChecked(const DAW::TrackID& track,
        const juce::String& source,const juce::String& target,int64_t begin,int64_t end)
    { return transferPlaylistRangeChecked(track,source,target,begin,end,true); }

    bool ArrangementViewCore::transferPlaylistRangeChecked(const DAW::TrackID& trackId,
        const juce::String& source,const juce::String& targetInput,int64_t begin,int64_t end,bool moveSource,int createMode)
    {
        auto fail=[this]()
        {
            if (onClipEditInfoChanged) onClipEditInfoChanged("Cannot safely transfer this range. Stop playback and check locks, processing and source audio.");
            return false;
        };
        if (createMode<0 || createMode>2 || begin<0 || end<=begin
            || (createMode==0 && source==targetInput) || source.isEmpty() || targetInput.isEmpty()
            || m_viewOnlyMode || glueRenderBusy || m_voiceCleanerBusy || !m_engineTrackManager
            || !m_engineClipManager || !m_engineAudioFiles || !glueProjectFile
            || !glueTransportStopped || !glueTransportStopped()) return fail();
        auto* tracks=m_engineTrackManager;
        auto* manager=m_engineClipManager;
        auto* files=m_engineAudioFiles;
        const auto project=glueProjectFile();
        const auto rate=m_engineSampleRate;
        auto* originalTrack=tracks->getTrack(trackId);
        if (!originalTrack) return fail();
        if (createMode==2 && std::none_of(originalTrack->getPlaylists().begin(),originalTrack->getPlaylists().end(),
            [&](const auto& lane){return lane.id==targetInput;})) return fail();
        const bool creating=createMode!=0;
        const juce::String target=creating?juce::Uuid().toString():targetInput;
        const auto before=originalTrack->getPlaylistState();
        auto after=before.createCopy();
        const auto audition=originalTrack->getAuditionPlaylistId();
        if (creating)
        {
            juce::StringArray names;
            for (const auto& lane:originalTrack->getPlaylists()) names.add(lane.name);
            juce::String name;
            int number=1;
            do { name=originalTrack->getName()+"."+juce::String(number++).paddedLeft('0',2); }
            while (names.contains(name,true));
            juce::ValueTree lane("Playlist");
            lane.setProperty("id",target,nullptr); lane.setProperty("name",name,nullptr);
            after.addChild(lane,-1,nullptr);
            after.setProperty("main",target,nullptr); after.setProperty("target",target,nullptr);
        }
        const juce::Component::SafePointer<ArrangementViewCore> safe(this);
        auto* tuning=editVocalTuneIntegration?editVocalTuneIntegration():nullptr;
        auto guard=[safe,tracks,manager,files,project,rate,tuning,trackId,source,target,creating,before,after]()
        {
            if (!safe || safe->m_viewOnlyMode || safe->glueRenderBusy || safe->m_voiceCleanerBusy
                || safe->m_engineTrackManager!=tracks || safe->m_engineClipManager!=manager
                || safe->m_engineAudioFiles!=files || safe->m_engineSampleRate!=rate
                || !safe->glueProjectFile || safe->glueProjectFile()!=project
                || !safe->glueTransportStopped || !safe->glueTransportStopped()
                || (tuning && (!safe->editVocalTuneIntegration || safe->editVocalTuneIntegration()!=tuning)))
                return false;
            auto* track=tracks->getTrack(trackId);
            if (!track) return false;
            bool hasSource=false,hasTarget=false;
            for (const auto& p:track->getPlaylists())
            {
                hasSource|=p.id==source;
                hasTarget|=p.id==target;
            }
            return hasSource && (hasTarget || creating)
                && (!creating || playlistMetadataMatches(track->getPlaylistState(),before)
                    || playlistMetadataMatches(track->getPlaylistState(),after));
        };
        if (!guard()) return fail();
        std::vector<DAW::ClipID> sourceIds,targetIds;
        for (auto* clip:manager->getClipsOnTrack(trackId))
        {
            if (!clip) continue;
            const auto lane=clip->getPlaylistId();
            const bool sourceLane=lane==source;
            const bool targetLane=creating ? (createMode==2 && lane==targetInput) : lane==target;
            if (!sourceLane && !targetLane) continue;
            auto* audio=dynamic_cast<DAW::AudioClip*>(clip);
            int64_t first=0,last=0;
            if (!playlistClipSpan(*clip,first,last)) return fail();
            const bool intersects=first<end && last>begin;
            if ((!sourceLane || !intersects) && (!targetLane || (!creating && !intersects))) continue;
            // Whole processed regions may retain their original boundaries.
            // Partial processed regions still fail before any mutation.
            if (!audio || !playlistClipUnlocked(clip->getID())
                || audio->getAutoCrossfadeState().hasAnyRange()) return fail();
            if (intersects && audio->getProcessedTimelineLength()!=audio->getLength()
                && !(begin<=first && end>=last)) return fail();
            if (sourceLane && intersects) sourceIds.push_back(clip->getID());
            if (targetLane && (creating || intersects)) targetIds.push_back(clip->getID());
        }
        if (sourceIds.empty()) return fail();
        auto from=captureCopyAudioById(sourceIds);
        auto targetSnapshots=captureCopyAudioById(targetIds);
        if (from.size()!=sourceIds.size() || targetSnapshots.size()!=targetIds.size()) return fail();
        auto covered=creating?std::vector<ClipCheckedCopy::Snapshot>{}:targetSnapshots;
        std::vector<ClipCheckedCopy::Snapshot> pieces;
        std::vector<ClipCheckedCopy::Destination> dest;
        for (const auto& item:from)
            if (!planPlaylistReplacementTails(item,begin,end,rate,pieces,dest,true)) return fail();
        if (pieces.empty()) return fail();
        for (auto& d:dest) d.playlist=target;
        for (const auto& item:targetSnapshots)
        {
            const auto start=(int64_t)(juce::int64)item.state.getProperty("startPosition");
            const auto length=playlistSnapshotLength(item.state);
            if (length<=0 || start<0 || start>std::numeric_limits<int64_t>::max()-length) return fail();
            const auto offset=dest.size();
            if (creating && (start>=end || start+length<=begin))
            {
                if (!playlistWholeProcessedSnapshotSafe(item)) return fail();
                pieces.push_back(item);
                dest.push_back({juce::Uuid().toString(),trackId,target,start});
            }
            else if (!planPlaylistReplacementTails(item,begin,end,rate,pieces,dest)) return fail();
            if (creating) for(size_t i=offset;i<dest.size();++i) dest[i].playlist=target;
        }
        if (moveSource)
        {
            // Cut the source only in the same checked replacement transaction.
            // Its retained edges keep exact source coordinates and attachments.
            for (const auto& item:from)
                if (!planPlaylistReplacementTails(item,begin,end,rate,pieces,dest)) return fail();
            covered.insert(covered.end(),from.begin(),from.end());
        }
        // Source overlaps need a separate layered-comp policy, never silently
        // pick one region. All emitted intervals must be disjoint.
        std::vector<int64_t> processedLengths;
        processedLengths.reserve(pieces.size());
        for (size_t i=0;i<dest.size();++i)
        {
            const auto length=playlistSnapshotLength(pieces[i].state);
            if (length<=0 || dest[i].start<0
                || dest[i].start>std::numeric_limits<int64_t>::max()-length) return fail();
            processedLengths.push_back(length);
        }
        for (size_t i=0;i<dest.size();++i)
            for (size_t j=i+1;j<dest.size();++j)
            {
                if (dest[i].track==dest[j].track && dest[i].playlist==dest[j].playlist
                    && dest[i].start<dest[j].start+processedLengths[j]
                    && dest[j].start<dest[i].start+processedLengths[i]) return fail();
            }
        const CheckedClipFx fx{m_clipRegionPlugins,m_pluginFormatManager,m_automationManager,tuning};
        auto copyGuard=[guard,manager,pieces,dest,safe]()
        {
            if (!guard() || !playlistTailDestinationsClear(*manager,pieces,dest)) return false;
            for(const auto& d:dest)
                if (manager->getClip(d.id) && !safe->playlistClipUnlocked(d.id)) return false;
            return true;
        };
        auto changed=[safe,tracks,manager,trackId,moveSource](bool applied)
        {
            if (!safe) return;
            DAW::TrackPlaylistCompCore::publishPlaybackVisibility(*tracks,*manager);
            safe->refreshAutoCrossfadesForAllTracks();
            safe->notifyPlaylistEditCommitted(trackId,applied);
            if (safe->onClipEditInfoChanged)
                safe->onClipEditInfoChanged(moveSource ? (applied?"Moved highlight to target":"Playlist move undone")
                    : (applied?"Promoted highlight to target":"Playlist promotion undone"));
        };
        auto validate=[safe,manager](const DAW::ClipID& id)
        {
            return safe && manager->getClip(id) && safe->playlistClipUnlocked(id);
        };
        const juce::String label=creating
            ? (moveSource?"Move Selection to ":"Copy Selection to ")+juce::String(createMode==2?"Duplicate Playlist":"New Playlist")
            : juce::String(moveSource?"Move Playlist Selection":"Promote Playlist Selection");
        std::unique_ptr<DAW::Command> action;
        if (covered.empty())
            action=std::make_unique<ClipCheckedCopy>(*manager,*files,pieces,dest,
                label,copyGuard,creating?ClipCheckedCopy::Changed{}:changed,fx);
        else
        {
            auto preflight=playlistReplacementPreflight(*manager,playlistOriginalSpans(covered),
                playlistCopySpans(pieces,dest),guard);
            auto remove=std::make_unique<ClipCheckedDelete>(*manager,*files,std::move(covered),
                "Replace target range",guard,validate,ClipCheckedDelete::Changed{},fx,true);
            auto copy=std::make_unique<ClipCheckedCopy>(*manager,*files,pieces,dest,
                "Copy selected phrase and retain edges",copyGuard,ClipCheckedCopy::Changed{},fx);
            action=std::make_unique<ClipCheckedPlaylistReplace>(std::move(remove),std::move(copy),
                label,creating?ClipCheckedDelete::Changed{}:changed,preflight);
        }
        if (creating)
        {
            std::set<DAW::ClipID> expected;
            for (const auto& d:dest) if(d.playlist==target) expected.insert(d.id);
            // The child transaction stages audio with no UI publication. The
            // envelope publishes Main/Target only after every fragment exists.
            action=std::make_unique<ClipCheckedCreatePlaylist>(*tracks,*manager,trackId,
                before,after,audition,target,std::move(expected),std::move(action),guard,changed,label);
        }
        return DAW::CommandManager::getInstance().executeChecked(std::move(action)) || fail();
    }

    bool ArrangementViewCore::publishCopiedAudio(
        const std::vector<ClipCheckedCopy::Snapshot>& sources,
        const std::vector<ArrangementClipModel>& destinations, const juce::String& label,
        const juce::String& playlistOverride)
    {
        auto fail = [this]()
        {
            const juce::String message = "Cannot safely copy selected audio. Stop playback and verify clip processing and destination tracks.";
            if (onClipEditInfoChanged) onClipEditInfoChanged(message);
            juce::AlertWindow::showMessageBoxAsync(juce::AlertWindow::WarningIcon,"APEX Edit",message);
            return false;
        };
        if (sources.empty() || sources.size()!=destinations.size() || m_viewOnlyMode
            || glueRenderBusy || m_voiceCleanerBusy || !m_engineTrackManager
            || !m_engineClipManager || !m_engineAudioFiles || !glueTransportStopped
            || !glueTransportStopped() || !glueProjectFile) return fail();
        const int master = m_engineTrackManager->hasMasterTrack()?1:0;
        std::vector<ClipCheckedCopy::Destination> dest;
        std::vector<DAW::ClipID> coveredClips;
        std::set<DAW::ClipID> coveredIds;
        for (const auto& model : destinations)
        {
            const int index=model.trackIndex-master;
            if (index<0 || index>=m_engineTrackManager->getNumTracks()
                || !std::isfinite(model.startTime) || model.startTime<0) return fail();
            auto* track=m_engineTrackManager->getTrack(index);
            if (!track) return fail();
            const auto& source = sources[dest.size()];
            const auto playlist = playlistOverride.isEmpty() ? track->getMainPlaylistId() : playlistOverride;
            auto start = (int64_t)std::llround(model.startTime*m_engineSampleRate);
            if (playlistOverride.isNotEmpty())
            {
                if (source.state.getProperty("trackID").toString()!=track->getID()
                    || source.state.getProperty("playlistId").toString()==playlist
                    || std::none_of(track->getPlaylists().begin(),track->getPlaylists().end(),
                        [&](const auto& p){return p.id==playlist;})) return fail();
                DAW::AudioClip sourceShape(source.id,"Playlist copy span");
                sourceShape.restoreState(source.state);
                if (sourceShape.getProcessedTimelineLength()!=sourceShape.getLength()) return fail();
                start = (int64_t)(juce::int64)source.state.getProperty("startPosition");
                const auto length = (int64_t)(juce::int64)source.state.getProperty("length");
                if (start<0 || length<=0 || start>std::numeric_limits<int64_t>::max()-length) return fail();
                for (auto* other : m_engineClipManager->getClipsOnTrack(track->getID()))
                {
                    if (!other || other->getPlaylistId()!=playlist) continue;
                    int64_t otherFirst=0,otherLast=0;
                    if (!playlistClipSpan(*other,otherFirst,otherLast)) return fail();
                    if (otherFirst>=start+length || otherLast<=start) continue;
                    // A partial intersection must be planned from the full
                    // captured snapshot before any destination audio is removed.
                    if (sources.size()!=1 || !dynamic_cast<DAW::AudioClip*>(other)) return fail();
                    if (!coveredIds.insert(other->getID()).second) continue;
                    if (!playlistClipUnlocked(other->getID())) return fail();
                    coveredClips.push_back(other->getID());
                }
            }
            dest.push_back({juce::Uuid().toString(),track->getID(),playlist,start});
        }
        auto* manager=m_engineClipManager;
        auto* files=m_engineAudioFiles;
        const auto project=glueProjectFile();
        const auto rate=m_engineSampleRate;
        const juce::Component::SafePointer<ArrangementViewCore> safe(this);
        auto* tuning=editVocalTuneIntegration?editVocalTuneIntegration():nullptr;
        std::vector<int64_t> lengths;
        for (const auto& source : sources) lengths.push_back((int64_t)(juce::int64)source.state.getProperty("length"));
        auto baseGuard=[safe,project,rate,manager,files,tuning]()
        {
            return safe && !safe->m_viewOnlyMode && !safe->glueRenderBusy
                && !safe->m_voiceCleanerBusy
                && safe->m_engineClipManager==manager && safe->m_engineAudioFiles==files
                && safe->m_engineSampleRate==rate && safe->glueProjectFile
                && safe->glueProjectFile()==project && safe->glueTransportStopped
                && safe->glueTransportStopped()
                && (!tuning || (safe->editVocalTuneIntegration && safe->editVocalTuneIntegration()==tuning));
        };
        auto guard=[safe,manager,dest,playlistOverride,lengths,baseGuard]()
        {
            if (!baseGuard()) return false;
            if (safe && playlistOverride.isNotEmpty())
            {
                if (!safe->m_engineTrackManager) return false;
                if (safe->m_engineClipManager!=manager) return false;
                for (std::size_t i=0;i<dest.size();++i)
                {
                    const auto& d=dest[i];
                    auto* track=safe->m_engineTrackManager->getTrack(d.track);
                    if (!track) return false;
                    const auto& lanes=track->getPlaylists();
                    if (std::none_of(lanes.begin(),lanes.end(),
                        [&](const auto& p){return p.id==d.playlist;})) return false;
                    if (manager->getClip(d.id) && !safe->playlistClipUnlocked(d.id)) return false;
                    // Undo removes our own clip; initial apply and redo must
                    // not place a duplicate over audio added in the meantime.
                    if (!manager->getClip(d.id))
                        for (auto* other:manager->getClipsOnTrack(d.track))
                        {
                            if (!other || other->getPlaylistId()!=d.playlist) continue;
                            int64_t first=0,last=0;
                            if (!playlistClipSpan(*other,first,last)
                                || (first<d.start+lengths[i] && last>d.start)) return false;
                        }
                }
            }
            return true;
        };
        auto changed=[safe,dest,playlistOverride](bool applied)
        {
            if (!safe) return;
            std::set<juce::Uuid> selected;
            if (applied)
                for (const auto& mapping:safe->m_uuidToEngineId)
                    for (const auto& d:dest)
                        if (mapping.second==d.id) selected.insert(mapping.first);
            if (playlistOverride.isEmpty()) safe->m_selection.setSelection(selected);
            safe->refreshAutoCrossfadesForAllTracks();
            if (playlistOverride.isNotEmpty() && safe->onClipEditInfoChanged)
                safe->onClipEditInfoChanged(applied ? "Copied to playlist" : "Playlist copy undone");
        };
        const CheckedClipFx fx{m_clipRegionPlugins,m_pluginFormatManager,m_automationManager,tuning};
        std::unique_ptr<DAW::Command> action;
        if (coveredClips.empty())
            action=std::make_unique<ClipCheckedCopy>(*manager,*files,sources,dest,label,guard,changed,fx);
        else
        {
            // Capture target attachments before making any modification.
            auto covered=captureCopyAudioById(coveredClips);
            if (covered.size()!=coveredClips.size()) return fail();
            auto validate=[safe,manager](const DAW::ClipID& id)
            {
                return safe && manager->getClip(id) && safe->playlistClipUnlocked(id);
            };
            std::vector<ClipCheckedCopy::Snapshot> tails;
            std::vector<ClipCheckedCopy::Destination> tailDest;
            for (const auto& old:covered)
            {
                const auto* live=dynamic_cast<DAW::AudioClip*>(manager->getClip(old.id));
                const auto first=dest.front().start, last=first+lengths.front();
                if (!live || live->getProcessedTimelineLength()!=live->getLength()
                    || ((live->getStartPosition()<first || live->getEndPosition()>last)
                        && live->getAutoCrossfadeState().hasAnyRange())
                    || !planPlaylistReplacementTails(old,first,last,rate,tails,tailDest)) return fail();
            }
            auto targetGuard=[baseGuard,safe,dest]()
            {
                if (!baseGuard() || !safe->m_engineTrackManager) return false;
                for (const auto& d:dest)
                {
                    auto* t=safe->m_engineTrackManager->getTrack(d.track);
                    if (!t || std::none_of(t->getPlaylists().begin(),t->getPlaylists().end(),
                        [&](const auto& p){return p.id==d.playlist;})) return false;
                }
                return true;
            };
            auto after=playlistCopySpans(sources,dest);
            auto edges=playlistCopySpans(tails,tailDest);
            after.insert(after.end(),edges.begin(),edges.end());
            auto preflight=playlistReplacementPreflight(*manager,playlistOriginalSpans(covered),
                std::move(after),targetGuard);
            auto remove=std::make_unique<ClipCheckedDelete>(*manager,*files,std::move(covered),
                "Replace covered playlist clips",targetGuard,validate,ClipCheckedDelete::Changed{},fx,true);
            std::unique_ptr<DAW::Command> copy=std::make_unique<ClipCheckedCopy>(*manager,*files,
                sources,dest,label,guard,ClipCheckedCopy::Changed{},fx);
            if (!tails.empty())
            {
                auto tailGuard=[targetGuard,manager,tails,tailDest,safe]()
                {
                    if (!targetGuard() || !playlistTailDestinationsClear(*manager,tails,tailDest)) return false;
                    for(const auto& d:tailDest)
                        if (manager->getClip(d.id) && !safe->playlistClipUnlocked(d.id)) return false;
                    return true;
                };
                auto retain=std::make_unique<ClipCheckedCopy>(*manager,*files,tails,tailDest,
                    "Retain playlist edges",tailGuard,ClipCheckedCopy::Changed{},fx);
                copy=std::make_unique<ClipCheckedPlaylistReplace>(std::move(copy),
                    std::move(retain),"Copy and retain edges");
            }
            action=std::make_unique<ClipCheckedPlaylistReplace>(std::move(remove),std::move(copy),label,changed,preflight);
        }
        if (!DAW::CommandManager::getInstance().executeChecked(std::move(action))) return fail();
        return true;
    }

    bool ArrangementViewCore::deleteAudioSnapshotsChecked(
        const std::vector<ArrangementClipModel>& snapshots, const juce::String& label)
    {
        auto fail = [this](const juce::String& why)
        {
            if (onClipEditInfoChanged) onClipEditInfoChanged(why);
            juce::AlertWindow::showMessageBoxAsync(juce::AlertWindow::WarningIcon, "APEX " + juce::String("Edit"), why);
            return false;
        };
        if (snapshots.empty() || !canEditClipsNow()) return false;
        if (!m_engineClipManager || !m_engineAudioFiles || !glueProjectFile || !glueTransportStopped
            || !m_automationManager || !m_clipRegionPlugins || !glueHasVocalTuneState)
            return fail("The complete clip state must be available.");
        // Recreating per-clip processors and Vocal Tune snapshots still needs
        // idle transport. Ordinary clips, including tracks with FX, can roll.
        bool needsStop = false;
        for (const auto& snapshot : snapshots)
        {
            const auto it = m_uuidToEngineId.find(snapshot.id);
            if (it != m_uuidToEngineId.end()
                && (m_clipRegionPlugins->hasPluginsForClip(it->second) || glueHasVocalTuneState(it->second)))
                needsStop = true;
        }
        if (needsStop && !glueTransportStopped())
            return fail("Stop playback to erase clips with clip FX or Vocal Tune.");
        const auto project = glueProjectFile();
        auto* manager = m_engineClipManager;
        auto* files = m_engineAudioFiles;
        const juce::Component::SafePointer<ArrangementViewCore> safe(this);
        auto* tuning=editVocalTuneIntegration?editVocalTuneIntegration():nullptr;
        auto guard = [safe, project, manager, files, tuning, needsStop]
        {
            return safe && safe->canEditClipsNow()
                && safe->m_engineClipManager == manager && safe->m_engineAudioFiles == files
                && safe->glueProjectFile && safe->glueProjectFile() == project
                && safe->glueTransportStopped && (!needsStop || safe->glueTransportStopped())
                && (!tuning || (safe->editVocalTuneIntegration && safe->editVocalTuneIntegration()==tuning));
        };
        auto validate = [safe, manager](const DAW::ClipID& id)
        {
            if (!safe || !safe->m_clipRegionPlugins || !safe->m_automationManager
                || !safe->glueHasVocalTuneState) return false;
            auto* audio = dynamic_cast<DAW::AudioClip*>(manager->getClip(id));
            if (!audio
                 || (audio->isPeakNormalizeActive() && (!safe->m_engineAudioFiles
                    || !safe->m_engineAudioFiles->getCachedAudioSnapshot(id)
                    || !safe->m_engineAudioFiles->getCachedAudioSnapshot(id)->hasReversibleNormalization())))
                return false;
            std::vector<juce::String> pluginIds;
            for (const auto& entry:safe->m_clipRegionPlugins->getEntriesForClip(id))
                pluginIds.push_back(entry.instanceId);
            if (!pluginIds.empty() && !safe->m_pluginFormatManager) return false;
            for (const auto& mapping : safe->m_uuidToEngineId)
                if (mapping.second == id)
                    if (const auto* model = safe->m_clipState.findClip(mapping.first))
                        return !model->locked;
            return false;
        };
        std::vector<DAW::ClipID> ids;
        for (const auto& snapshot : snapshots)
        {
            const auto found = m_uuidToEngineId.find(snapshot.id);
            if (found == m_uuidToEngineId.end())
                return fail("Clip identity is missing. No clips changed.");
            if (!manager->getClip(found->second))
                return fail("Clip is no longer in the project. No clips changed.");
            if (snapshot.locked) return fail("Unlock the selected clip before editing.");
            if (!files->getCachedAudioSnapshot(found->second))
                return fail("The clip audio is not loaded. No clips changed.");
            if (!validate(found->second))
                return fail("Clip processing cannot be restored safely. No clips changed.");
            ids.push_back(found->second);
        }
        auto captured = captureCopyAudio(snapshots);
        if (captured.size() != ids.size())
            return fail("Could not preserve the selected audio. No clips changed.");
        auto changed = [safe, ids](bool deleted)
        {
            if (!safe) return;
            std::set<juce::Uuid> selected;
            if (!deleted)
                for (const auto& mapping : safe->m_uuidToEngineId)
                    if (std::find(ids.begin(),ids.end(),mapping.second) != ids.end())
                        selected.insert(mapping.first);
            safe->m_selection.setSelection(selected);
            safe->refreshAutoCrossfadesForAllTracks();
        };
        if (!DAW::CommandManager::getInstance().executeChecked(std::make_unique<ClipCheckedDelete>(
                *manager,*files,std::move(captured),label,guard,validate,changed,
                CheckedClipFx{m_clipRegionPlugins,m_pluginFormatManager,m_automationManager,tuning})))
            return fail("Edit could not be safely committed.");
        return true;
    }

    void ArrangementViewCore::onClipCut(ArrangementClipModel* clip)
    {
        purgeInvalidSelectedClips();
        if (!clip) return;
        if (m_selection.isSelected(clip->id))
        {
            copySelectedClipsToClipboard(true);
            return;
        }
        DBG("[CRASH TRACE] action=clip_cut file=ArrangementViewCore track=" << clip->trackIndex
            << " clip=" << formatUuidShort(clip->id));
        ArrangementClipModel snapshot = *clip;
        if (m_engineClipManager)
        {
            auto audio = captureCopyAudio({snapshot});
            if (audio.size()==1 && deleteAudioSnapshotsChecked({snapshot}, "Cut Clip"))
            {
                m_clipboardAudio=std::move(audio);
                m_clipboardProject=glueProjectFile();
                m_clipboardRate=m_engineSampleRate;
                m_clipboardClips.assign(1, snapshot);
                m_clipboardWasCut = true;
            }
            return;
        }
        if (snapshot.locked || m_viewOnlyMode) return;
        m_clipboardClips.assign(1, snapshot);
        m_clipboardWasCut = true;

        m_undo.executeCommand(std::make_unique<LambdaArrangementCommand>(
            "Cut Clip",
            [this, snapshot]() { m_clipState.removeClip(snapshot.id); m_selection.deselectAll(); },
            [this, snapshot]() { m_clipState.addClip(snapshot); m_selection.deselectAll(); m_selection.selectClip(snapshot.id); }));
    }

    void ArrangementViewCore::onClipCopy(ArrangementClipModel* clip)
    {
        purgeInvalidSelectedClips();
        if (!clip) return;
        if (m_selection.isSelected(clip->id))
        {
            copySelectedClipsToClipboard(false);
            return;
        }
        DBG("[CRASH TRACE] action=clip_copy file=ArrangementViewCore track=" << clip->trackIndex
            << " clip=" << formatUuidShort(clip->id));
        if (m_engineClipManager)
        {
            auto audio=captureCopyAudio({*clip});
            if (audio.size()!=1) { if(onClipEditInfoChanged) onClipEditInfoChanged("Copy: unsupported clip state."); return; }
            m_clipboardAudio=std::move(audio);
            m_clipboardProject=glueProjectFile();
            m_clipboardRate=m_engineSampleRate;
        }
        m_clipboardClips.assign(1, *clip);
        m_clipboardWasCut = false;
    }

    void ArrangementViewCore::copySelectedClipsToClipboard(bool cut)
    {
        purgeInvalidSelectedClips();
        auto selected = m_selection.getSelectedIds();
        if (selected.empty()) return;

        // Snapshot EVERY selected clip — never drop to the first one.
        std::vector<ArrangementClipModel> snapshots;
        snapshots.reserve(selected.size());
        for (auto& id : selected)
            if (auto* c = m_clipState.findClip(id))
                snapshots.push_back(*c);

        if (snapshots.empty()) return;

        if (m_engineClipManager)
        {
            auto audio=captureCopyAudio(snapshots);
            if (audio.size()!=snapshots.size())
            {
                juce::AlertWindow::showMessageBoxAsync(juce::AlertWindow::WarningIcon,"APEX Edit",
                    "Copy/Cut cannot preserve the selected clip processing. Nothing changed.");
                return;
            }
            if (cut && !deleteAudioSnapshotsChecked(snapshots,snapshots.size()>1?"Cut Clips":"Cut Clip")) return;
            m_clipboardAudio=std::move(audio);
            m_clipboardProject=glueProjectFile();
            m_clipboardRate=m_engineSampleRate;
            m_clipboardClips=snapshots;
            m_clipboardWasCut=cut;
            return;
        }
        if (cut && (m_viewOnlyMode || std::any_of(snapshots.begin(),snapshots.end(),
            [](const auto& clip) { return clip.locked; }))) return;
        m_clipboardClips = snapshots;
        m_clipboardWasCut = cut;

        if (cut)
        {
            m_undo.executeCommand(std::make_unique<LambdaArrangementCommand>(
                snapshots.size() > 1 ? "Cut Clips" : "Cut Clip",
                [this, snapshots]()
                {
                    for (const auto& s : snapshots)
                        m_clipState.removeClip(s.id);
                    m_selection.deselectAll();
                },
                [this, snapshots]()
                {
                    m_selection.deselectAll();
                    for (const auto& s : snapshots)
                    {
                        m_clipState.addClip(s);
                        m_selection.selectClip(s.id);
                    }
                }));
        }
    }

    void ArrangementViewCore::duplicateSelectedClips()
    {
        purgeInvalidSelectedClips();
        auto selected = m_selection.getSelectedIds();
        if (selected.empty()) return;

        // Duplicate the selection as a single arrangement, including gaps.
        double earliest = std::numeric_limits<double>::max(), latest = 0.0;
        for (const auto& id : selected)
            if (auto* clip = m_clipState.findClip(id))
            {
                earliest = std::min(earliest, clip->startTime);
                latest = std::max(latest, clip->startTime + clip->visualLength());
            }
        if (!std::isfinite(earliest) || latest <= earliest) return;
        const auto rate = juce::jmax(1.0, m_engineSampleRate);
        const auto displacement = (int64_t)std::llround(latest * rate)
            - (int64_t)std::llround(earliest * rate);
        std::vector<ArrangementClipModel> dupes;
        dupes.reserve(selected.size());
        for (auto& id : selected)
        {
            if (auto* c = m_clipState.findClip(id))
            {
                ArrangementClipModel dupe = *c;
                dupe.id        = juce::Uuid();          // new unique ID
                dupe.startTime = translatedDragTime(c->startTime, displacement);
                dupes.push_back(dupe);
            }
        }

        if (dupes.empty()) return;
        if (m_engineClipManager)
        {
            std::vector<ArrangementClipModel> originals;
            for(const auto& id:selected) if(auto* clip=m_clipState.findClip(id)) originals.push_back(*clip);
            publishCopiedAudio(captureCopyAudio(originals),dupes,dupes.size()>1?"Duplicate Clips":"Duplicate Clip");
            return;
        }

        m_undo.executeCommand(std::make_unique<LambdaArrangementCommand>(
            dupes.size() > 1 ? "Duplicate Clips" : "Duplicate Clip",
            [this, dupes]()
            {
                m_selection.deselectAll();
                for (const auto& d : dupes)
                {
                    m_clipState.addClip(d);
                    m_selection.selectClip(d.id);
                }
            },
            [this, dupes]()
            {
                m_selection.deselectAll();
                for (const auto& d : dupes)
                    m_clipState.removeClip(d.id);
            }));
    }

    void ArrangementViewCore::onClipDuplicate(ArrangementClipModel* clip)
    {
        purgeInvalidSelectedClips();
        if (!clip) return;
        DBG("[CRASH TRACE] action=clip_duplicate file=ArrangementViewCore track=" << clip->trackIndex
            << " clip=" << formatUuidShort(clip->id));
        ArrangementClipModel dupe = *clip;
        dupe.id        = juce::Uuid();          // new unique ID
        dupe.startTime = clip->startTime + clip->visualLength();
        if (m_engineClipManager)
        {
            publishCopiedAudio(captureCopyAudio({*clip}),{dupe},"Duplicate Clip");
            return;
        }

        m_undo.executeCommand(std::make_unique<LambdaArrangementCommand>(
            "Duplicate Clip",
            [this, dupe]() { m_clipState.addClip(dupe); m_selection.deselectAll(); m_selection.selectClip(dupe.id); },
            [this, dupe]() { m_clipState.removeClip(dupe.id); m_selection.deselectAll(); }));
    }

    void ArrangementViewCore::onClipDelete(ArrangementClipModel* clip)
    {
        purgeInvalidSelectedClips();
        if (!clip) return;
        DBG("[CRASH TRACE] action=clip_delete file=ArrangementViewCore track=" << clip->trackIndex
            << " clip=" << formatUuidShort(clip->id));

        ArrangementClipModel snapshot = *clip;
        if (m_engineClipManager)
        {
            deleteAudioSnapshotsChecked({snapshot}, "Delete Clip");
            return;
        }
        if (snapshot.locked || m_viewOnlyMode) return;
        m_undo.executeCommand(std::make_unique<LambdaArrangementCommand>(
            "Delete Clip",
            [this, snapshot]() { m_selection.deselectClip(snapshot.id); m_clipState.removeClip(snapshot.id); },
            [this, snapshot]() { m_clipState.addClip(snapshot); m_selection.deselectAll(); m_selection.selectClip(snapshot.id); }));
    }

    void ArrangementViewCore::onClipRename(ArrangementClipModel* clip)
    {
        if (clip == nullptr)
            return;
        // Rename is a small focused dialog, NEVER the old Clip Properties
        // window. Keep a stable clip identity across the asynchronous action.
        const auto id = clip->id;
        auto* dialog = new juce::AlertWindow("Rename Audio Clip",
            "Enter the new clip name:", juce::MessageBoxIconType::NoIcon);
        dialog->addTextEditor("clipName", juce::String(clip->clipName), "Name:");
        dialog->addButton("Rename", 1, juce::KeyPress(juce::KeyPress::returnKey));
        dialog->addButton("Cancel", 0, juce::KeyPress(juce::KeyPress::escapeKey));
        const juce::Component::SafePointer<ArrangementViewCore> weakOwner(this);
        dialog->enterModalState(true,
            juce::ModalCallbackFunction::create([weakOwner, id, dialog](int result)
            {
                // JUCE invokes the callback AFTER destroying the modal when
                // deleteWhenDismissed=true. That made dialog a dangling pointer,
                // and could leave Windows touch text input attached to APEX.
                // Read the editor while alive, explicitly release IME focus,
                // then destroy the dialog on the message thread.
                const auto nextName = result == 1
                    ? dialog->getTextEditorContents("clipName").trim()
                    : juce::String();
                if (auto* editor = dialog->getTextEditor("clipName"))
                {
                    editor->setWantsKeyboardFocus(false);
                    editor->giveAwayKeyboardFocus();
                }
                dialog->giveAwayKeyboardFocus();
                juce::Component::SafePointer<juce::AlertWindow> safeDialog(dialog);
                juce::MessageManager::callAsync([safeDialog]() mutable
                {
                    if (safeDialog != nullptr)
                        delete safeDialog.getComponent();
                });
                if (result != 1 || weakOwner == nullptr || nextName.isEmpty())
                    return;
                auto* existing = weakOwner->m_clipState.findClip(id);
                if (existing == nullptr || existing->clipName == nextName.toStdString())
                    return;
                const auto oldName = existing->clipName;
                auto apply = [weakOwner, id](const juce::String& name)
                {
                    if (weakOwner == nullptr)
                        return;
                    if (auto* model = weakOwner->m_clipState.findClip(id))
                    {
                        model->clipName = name.toStdString();
                        model->bumpWaveformVisualVersion();
                        weakOwner->m_clipState.updateClip(*model);
                        weakOwner->syncClipToEngine(*model);
                        if (auto* renderer = weakOwner->findClipRendererFor(id))
                            renderer->repaint();
                        weakOwner->repaint();
                    }
                };
                weakOwner->m_undo.executeCommand(
                    std::make_unique<LambdaArrangementCommand>("Rename Clip",
                        [apply, nextName]() { apply(nextName); },
                        [apply, oldName]() { apply(juce::String(oldName)); }));
            }), false);
    }

    void ArrangementViewCore::onClipMute(ArrangementClipModel* clip)
    {
        if (!clip) return;

        const bool before = clip->muted;
        const bool after  = !before;
        const juce::Uuid id = clip->id;

        auto apply = [this, id](bool m)
        {
            if (auto* cc = m_clipState.findClip(id))
            {
                cc->muted = m;
                cc->bumpWaveformVisualVersion();
                m_clipState.updateClip(*cc);
                syncClipToEngine(*cc);
                if (auto* r = findClipRendererFor(id))
                    r->repaint();
            }
        };

        m_undo.executeCommand(std::make_unique<LambdaArrangementCommand>(
            after ? "Mute Clip" : "Unmute Clip",
            [apply, after]()  { apply(after);  },
            [apply, before]() { apply(before); }));
    }

    void ArrangementViewCore::onClipPaste(double time, int trackIndex)
    {
        if (m_clipboardClips.empty()) return;

        // Anchor the group: the earliest clip lands exactly at (time, trackIndex);
        // every other clip keeps its relative startTime/trackIndex offset.
        double anchorTime  = std::numeric_limits<double>::max();
        int    anchorTrack = std::numeric_limits<int>::max();
        for (const auto& c : m_clipboardClips)
        {
            anchorTime  = juce::jmin(anchorTime, c.startTime);
            anchorTrack = juce::jmin(anchorTrack, c.trackIndex);
        }

        if (!std::isfinite(time)) return;
        const double rate = juce::jmax(1.0, m_engineSampleRate);
        const auto first = (int64_t)std::llround(anchorTime * rate);
        int64_t last = first;
        int lastTrack = anchorTrack;
        for (const auto& clip : m_clipboardClips)
        {
            last = std::max(last, (int64_t)std::llround(clip.startTime * rate));
            lastTrack = std::max(lastTrack, clip.trackIndex);
        }
        const int firstAllowed = m_engineTrackManager && m_engineTrackManager->hasMasterTrack() ? 1 : 0;
        const int lastAllowed = m_engineTrackManager ? firstAllowed + m_engineTrackManager->getNumTracks()-1
            : getArrangementTrackCount()-1;
        if (lastTrack - anchorTrack > lastAllowed - firstAllowed
            || anchorTrack < firstAllowed || lastTrack > lastAllowed) return;
        const auto delta = ClipGroupMoveCore::clamp((int64_t)std::llround(time * rate)-first,
            trackIndex-anchorTrack, first, last, anchorTrack, lastTrack, firstAllowed, lastAllowed);

        std::vector<ArrangementClipModel> pastedClips;
        pastedClips.reserve(m_clipboardClips.size());
        for (const auto& c : m_clipboardClips)
        {
            ArrangementClipModel pasted = c;
            pasted.id         = juce::Uuid();      // fresh ID
            pasted.startTime  = translatedDragTime(c.startTime, delta.samples);
            pasted.trackIndex = c.trackIndex + delta.tracks;
            pastedClips.push_back(pasted);
        }

        if (m_engineClipManager)
        {
            if (!glueProjectFile || glueProjectFile()!=m_clipboardProject || m_engineSampleRate!=m_clipboardRate)
            {
                if(onClipEditInfoChanged) onClipEditInfoChanged("Clipboard belongs to another project or sample rate.");
                return;
            }
            if (publishCopiedAudio(m_clipboardAudio,pastedClips,pastedClips.size()>1?"Paste Clips":"Paste Clip")
                && m_clipboardWasCut)
            {
                m_clipboardClips.clear();
                m_clipboardAudio.clear();
                m_clipboardWasCut=false;
            }
            return;
        }
        m_undo.executeCommand(std::make_unique<LambdaArrangementCommand>(
            pastedClips.size() > 1 ? "Paste Clips" : "Paste Clip",
            [this, pastedClips]()
            {
                m_selection.deselectAll();
                for (const auto& p : pastedClips)
                {
                    m_clipState.addClip(p);
                    m_selection.selectClip(p.id);
                }
            },
            [this, pastedClips]()
            {
                m_selection.deselectAll();
                for (const auto& p : pastedClips)
                    m_clipState.removeClip(p.id);
            }));

        // If it was a cut, clear clipboard after first paste
        if (m_clipboardWasCut)
        {
            m_clipboardClips.clear();
            m_clipboardWasCut = false;
        }
    }

    // =========================================================================
    // Clip drag / ghost
    // =========================================================================

    void ArrangementViewCore::startClipDrag(ArrangementClipModel* clip,
                                             juce::Point<int> localPos,
                                             juce::ModifierKeys mods)
    {
        if (!clip || clip->locked || m_viewOnlyMode) return;
        auto* renderer = findClipRendererFor(clip->id);
        if (!renderer) return;

        const bool shouldDuplicateDrag = mods.isAltDown();

        appendDebugLog("[startClipDrag begin] clickedClip=" + formatUuidShort(clip->id)
            + " duplicate=" + juce::String(shouldDuplicateDrag ? "true" : "false"));

        // Ensure the clicked clip is selected
        if (!m_selection.isSelected(clip->id))
        {
            m_selection.deselectAll();
            m_selection.selectClip(clip->id);
        }

        m_drag.clipId       = clip->id;
        m_drag.duplicate    = shouldDuplicateDrag;
        m_drag.clipIds.clear();
        m_drag.items.clear();
        m_drag.anchorOriginalBounds = renderer->getBounds();

        auto addDragItem = [this](const ArrangementClipModel& sourceClip)
        {
            if (sourceClip.locked) return;
            for (const auto& existing : m_drag.items)
                if (existing.clipId == sourceClip.id)
                    return;

            const auto* selectedRenderer = findClipRendererFor(sourceClip.id);
            juce::Rectangle<int> bounds;
            if (selectedRenderer != nullptr)
            {
                bounds = selectedRenderer->getBounds();
            }
            else
            {
                // Offscreen clips must use the same lane origin and playlist
                // expansion as rendered clips when a group drag starts.
                bounds = projectClipBounds(sourceClip);
            }

            m_drag.clipIds.push_back(sourceClip.id);
            m_drag.items.push_back({ sourceClip.id, sourceClip, bounds });
            appendDebugLog("[dragItem] id=" + formatUuidShort(sourceClip.id)
                + " name=" + juce::String(sourceClip.clipName)
                + " bounds=" + formatRect(bounds)
                + " track=" + juce::String(sourceClip.trackIndex)
                + " start=" + juce::String(sourceClip.startTime, 3));
        };

        addDragItem(*clip);

        for (const auto& selId : m_selection.getSelectedIds())
        {
            if (selId == clip->id)
                continue;

            if (auto* selectedClip = m_clipState.findClip(selId))
                addDragItem(*selectedClip);
        }

        for (const auto& stateClip : m_clipState.allClips())
        {
            if (m_selection.isSelected(stateClip.id))
                addDragItem(stateClip);
        }

        for (const auto& r : m_clipRenderers)
        {
            if (r != nullptr && r->isSelected() && r->getClip() != nullptr
                && !m_selection.isSelected(r->getClipId()))
            {
                addDragItem(*r->getClip());
            }
        }

        if (m_drag.clipIds.empty())
            addDragItem(*clip);

        for (const auto& item : m_drag.items)
            if (item.clipId == clip->id)
                m_drag.anchorOriginalBounds = item.bounds;

        m_drag.mouseOffsetX = localPos.x - renderer->getX();
        m_drag.mouseOffsetY = localPos.y - renderer->getY();
        m_drag.startMouse   = localPos;
        m_drag.currentMouse = localPos;
        m_drag.pending      = true;
        m_drag.active       = false;

        // Taking ownership of a selected clip invalidates fling velocity
        // left over from a previous one-finger scroll.
        stopTouchNavigation();


        appendDebugLog("[startClipDrag end] selectionCount=" + juce::String(m_selection.getSelectionCount())
            + " dragItemCount=" + juce::String((int)m_drag.items.size()));
        if (m_selection.getSelectionCount() > 1 && (int)m_drag.items.size() <= 1)
            appendDebugLog("[WARNING] BUG: multi-selection not captured into drag items");

        setMouseCursor(DAW::CursorThemeCore::getStandard(juce::MouseCursor::DraggingHandCursor));
        m_ghostOverlay.repaint();
    }

    void ArrangementViewCore::updateClipDrag(juce::Point<int> localPos)
    {
        m_drag.currentMouse = localPos;

        // Activate drag only after moving past a small threshold (avoids
        // triggering rebuild on single-click / double-click).
        if (m_drag.pending && !m_drag.active)
        {
            const int dx = localPos.x - m_drag.startMouse.x;
            const int dy = localPos.y - m_drag.startMouse.y;
            constexpr int kThreshold = 4;
            if (dx * dx + dy * dy >= kThreshold * kThreshold)
            {
                m_drag.active  = true;
                m_drag.pending = false;
            }
        }

        // For a regular (non-duplicate) move, live-move the real renderer
        // components so the actual clip follows the mouse instead of a ghost box.
        // Duplicate drags keep their original renderers in place and show a ghost.
        if (m_drag.active && !m_drag.duplicate)
        {
            const auto delta = computeGroupDragDelta();

            for (const auto& item : m_drag.items)
            {
                if (auto* renderer = findClipRendererFor(item.clipId))
                {
                    renderer->setBounds(timeToScreenX(translatedDragTime(item.clip.startTime, delta.first)),
                                        item.bounds.getY() + getLaneTopForIndex(item.clip.trackIndex + delta.second)
                                            - getLaneTopForIndex(item.clip.trackIndex),
                                        item.bounds.getWidth(),
                                        item.bounds.getHeight());
                }
            }
        }

        repaint();
    }

    void ArrangementViewCore::commitClipDrag()
    {
        m_drag.pending = false;
        if (!m_drag.active)
        {
            m_drag.clipIds.clear();
            m_drag.items.clear();
            m_drag.clipId = {};
            return;
        }
        purgeInvalidSelectedClips();
        // Reject the entire move if any captured target became locked, was
        // deleted, or moved while the pointer was held.
        for (const auto& item : m_drag.items)
        {
            const auto* current = m_clipState.findClip(item.clipId);
            if (!current || current->locked || current->trackIndex != item.clip.trackIndex
                || current->startTime != item.clip.startTime || current->length != item.clip.length)
            {
                cancelClipDragForTouchNavigation();
                return;
            }
        }

        const auto delta = computeGroupDragDelta();
        const int trackDelta = delta.second;
        std::vector<juce::Uuid> committedIds;

        const bool shouldDuplicateOnCommit = m_drag.duplicate;
        if (shouldDuplicateOnCommit && m_engineClipManager)
        {
            std::vector<ArrangementClipModel> originals, copies;
            for (const auto& item:m_drag.items)
            {
                originals.push_back(item.clip);
                auto copy=item.clip;
                copy.id=juce::Uuid();
                copy.startTime=translatedDragTime(copy.startTime,delta.first);
                copy.trackIndex+=delta.second;
                copies.push_back(copy);
            }
            cancelClipDragForTouchNavigation();
            publishCopiedAudio(captureCopyAudio(originals),copies,copies.size()>1?"Duplicate Clips":"Duplicate Clip");
            return;
        }

        appendDebugLog("[commitDrag] duplicate=" + juce::String(shouldDuplicateOnCommit ? "true" : "false")
            + " itemCount=" + juce::String((int)m_drag.items.size())
            + " deltaSamples=" + juce::String((juce::int64)delta.first)
            + " trackDelta=" + juce::String(trackDelta));

        // Move or duplicate every captured clip by the same delta.
        // Guard the entire loop: m_clipState.updateClip fires onClipChanged which
        // triggers engine notifyPropertyChanged -> clipPropertyChanged, which would
        // re-mirror the OLD engine TrackID back and teleport the clip to its original
        // track before syncClipToEngine can write the new one.
        std::vector<ArrangementClipModel> moveBefore, moveAfter;   // for undoable move
        std::vector<ArrangementClipModel> createdDupes;            // for undoable duplicate
        {
            juce::ScopedValueSetter<bool> commitGuard(m_syncingArrangementToEngine, true);

            for (const auto& item : m_drag.items)
            {
                auto* c = m_clipState.findClip(item.clipId);
                if (c == nullptr) continue;

                const double newTime = translatedDragTime(item.clip.startTime, delta.first);
                const int newTrack = item.clip.trackIndex + trackDelta;

                if (shouldDuplicateOnCommit)
                {
                    ArrangementClipModel dupe = item.clip;
                    dupe.id         = juce::Uuid();
                    dupe.startTime  = newTime;
                    dupe.trackIndex = newTrack;
                    m_clipState.addClip(dupe);
                    committedIds.push_back(dupe.id);
                    createdDupes.push_back(dupe);
                }
                else
                {
                    moveBefore.push_back(item.clip);   // original captured model
                    c->startTime  = newTime;
                    c->trackIndex = newTrack;
                    m_clipState.updateClip(*c);
                    syncClipToEngine(*c);
                    committedIds.push_back(c->id);
                    moveAfter.push_back(*c);
                }
        }
        } // commitGuard released — engine feedback re-enabled

        // Moving a clip changes both the source track and the overlap
        // geometry.  Rebuild the prepared relationships once at this control-
        // plane commit boundary; never discover them from the callback.
        refreshAutoCrossfadesForAllTracks();

        // Record the drag as a single unified undo step (skip if nothing moved/changed).
        if (shouldDuplicateOnCommit)
        {
            if (!createdDupes.empty())
                m_undo.executeCommand(std::make_unique<LambdaArrangementCommand>(
                    createdDupes.size() > 1 ? "Duplicate Clips" : "Duplicate Clip",
                    [this, createdDupes]()
                     {
                         m_selection.deselectAll();
                         for (const auto& d : createdDupes) { m_clipState.addClip(d); m_selection.selectClip(d.id); }
                         refreshAutoCrossfadesForAllTracks();
                     },
                     [this, createdDupes]()
                     {
                         for (const auto& d : createdDupes) m_clipState.removeClip(d.id);
                         m_selection.deselectAll();
                         refreshAutoCrossfadesForAllTracks();
                     },
                    true));
        }
        else if (!moveAfter.empty())
        {
            const bool changed = (moveBefore.size() != moveAfter.size()) || [&]
            {
                for (size_t i = 0; i < moveAfter.size(); ++i)
                    if (moveBefore[i].startTime != moveAfter[i].startTime
                        || moveBefore[i].trackIndex != moveAfter[i].trackIndex)
                        return true;
                return false;
            }();

            if (changed)
                m_undo.executeCommand(std::make_unique<LambdaArrangementCommand>(
                    moveAfter.size() > 1 ? "Move Clips" : "Move Clip",
                    [this, moveAfter]()
                    {
                        juce::ScopedValueSetter<bool> g(m_syncingArrangementToEngine, true);
                         for (const auto& a : moveAfter)
                             if (auto* c = m_clipState.findClip(a.id))
                             { c->startTime = a.startTime; c->trackIndex = a.trackIndex; m_clipState.updateClip(*c); syncClipToEngine(*c); }
                         refreshAutoCrossfadesForAllTracks();
                     },
                    [this, moveBefore]()
                    {
                        juce::ScopedValueSetter<bool> g(m_syncingArrangementToEngine, true);
                         for (const auto& b : moveBefore)
                             if (auto* c = m_clipState.findClip(b.id))
                             { c->startTime = b.startTime; c->trackIndex = b.trackIndex; m_clipState.updateClip(*c); syncClipToEngine(*c); }
                         refreshAutoCrossfadesForAllTracks();
                     },
                    true));
        }

        for (auto& r : m_clipRenderers)
        {
            r->setVisible(true);
            r->setAlpha(1.0f);
        }

        m_drag.active = false;
        m_drag.duplicate = false;
        m_drag.clipIds.clear();
        m_drag.items.clear();
        m_drag.anchorOriginalBounds = {};
        m_ghostOverlay.setVisible(false);
        if (!committedIds.empty())
        {
            m_selection.deselectAll();
            for (const auto& id : committedIds)
                m_selection.selectClip(id);
        }

        setMouseCursorForActiveTool();
        rebuildClipRenderers();
        repaint();
    }

    void ArrangementViewCore::cancelClipDragForTouchNavigation()
    {
        if (!m_drag.pending && !m_drag.active)
            return;

        // A JUCE touch source can still be captured by ClipRenderCore while
        // a second finger arrives. The old cancelClipDrag() called
        // rebuildClipRenderers() immediately, destroying that source's live
        // component during the touch callback. A cancel before commit needs
        // only to restore its original local bounds; the engine/state was
        // never changed by updateClipDrag().
        if (m_drag.active && !m_drag.duplicate)
            for (const auto& item : m_drag.items)
                if (auto* renderer = findClipRendererFor(item.clipId))
                    renderer->setBounds(item.bounds);

        m_drag.active = false;
        m_drag.pending = false;
        m_drag.duplicate = false;
        m_drag.clipId = {};
        m_drag.clipIds.clear();
        m_drag.items.clear();
        m_drag.anchorOriginalBounds = {};
        m_pendingExclusiveOnRelease.reset();
        m_ghostOverlay.setVisible(false);
        setMouseCursorForActiveTool();
        repaint();
    }

    void ArrangementViewCore::cancelClipDrag()
    {
        // Restore visibility
        for (auto& r : m_clipRenderers)
        {
            r->setVisible(true);
            r->setAlpha(1.0f);
        }

        appendDebugLog("[cancelDrag]");

        m_drag.active = false;
        m_drag.pending = false;
        m_drag.duplicate = false;
        m_drag.clipIds.clear();
        m_drag.items.clear();
        m_drag.anchorOriginalBounds = {};
        m_ghostOverlay.setVisible(false);
        setMouseCursorForActiveTool();
        rebuildClipRenderers();
        repaint();
    }

    void ArrangementViewCore::drawGhost(juce::Graphics& g)
    {
        const auto delta = computeGroupDragDelta();
        const int trackDelta = delta.second;
        const int trackH = juce::jmax(1, (int)m_zoom.getTrackHeightPx());
        const int contentTop = arrangementContentTop();
        const int trackCount = getArrangementTrackCount();
        const auto* anchor = m_clipState.findClip(m_drag.clipId);
        const int newAnchorX = anchor ? timeToScreenX(translatedDragTime(anchor->startTime, delta.first))
                                      : m_drag.anchorOriginalBounds.getX();
        auto translatedY = [&](const auto& item)
        {
            return item.bounds.getY() + getLaneTopForIndex(item.clip.trackIndex + trackDelta)
                - getLaneTopForIndex(item.clip.trackIndex);
        };

        appendDebugLog("[drawGhost] active=" + juce::String(m_drag.active ? "true" : "false")
            + " duplicate=" + juce::String(m_drag.duplicate ? "true" : "false")
            + " itemCount=" + juce::String((int)m_drag.items.size()));

        // One-time draw of the drop-lane highlight for the anchor clip
        {
            const int destTrack = anchor ? anchor->trackIndex + trackDelta : 0;
            const int laneY = getLaneTopForIndex(destTrack);
            const auto* anchorClip = m_clipState.findClip(m_drag.clipId);
            if (anchorClip)
            {
                g.setColour(anchorClip->colour.withAlpha(0.07f));
                g.fillRect(0, laneY, getWidth(), getPhysicalLaneHeight(destTrack));
            }
        }

        // Snap line at new left edge of anchor clip
        const int snapLineX = newAnchorX;
        g.setColour(juce::Colours::white.withAlpha(0.55f));
        g.drawVerticalLine(snapLineX, (float)contentTop,
                           (float)getLaneTopForIndex(trackCount));

        // Draw ghost for every clip captured at drag start.
        juce::String ghostLogSignature;
        for (const auto& item : m_drag.items)
        {
            const auto& clip = item.clip;
            const int clipW  = juce::jmax(4, item.bounds.getWidth());
            const int clipH = juce::jmax(8, item.bounds.getHeight()
                + getPhysicalLaneHeight(clip.trackIndex + trackDelta) - getPhysicalLaneHeight(clip.trackIndex));

            // Use the captured renderer Y so ghosts follow the exact visual rows
            // where the selected clips started, including cross-track selections.
            const int ghostY = translatedY(item);
            const int destTrack = item.clip.trackIndex + trackDelta;
            const int ghostX = timeToScreenX(translatedDragTime(item.clip.startTime, delta.first));

            const juce::Rectangle<float> ghostRect((float)ghostX,
                                                   (float)ghostY + 1.f,
                                                   (float)clipW,
                                                   (float)(clipH - 3));

            if (ghostRect.getWidth() < 4.f || ghostRect.getHeight() < 4.f)
            {
                ghostLogSignature << formatUuidShort(item.clipId) << ":skip;";
                continue;
            }

            ghostLogSignature << formatUuidShort(item.clipId) << ":" << ghostX << "," << ghostY << ";";

            // For a regular move, no ghost box is drawn — the real renderer stays visible.
            // Only duplicate drags get the full ghost treatment.
            if (!m_drag.duplicate)
                continue;

            const auto accent = clip.colour.brighter(m_drag.duplicate ? 1.0f : 0.45f);
            const auto glass  = clip.colour.interpolatedWith(juce::Colours::white, m_drag.duplicate ? 0.34f : 0.20f);

            // ── Drop shadow ──────────────────────────────────────────────
            const bool decorateGhost = !::DAW::graphics::reduced();
            if (::DAW::graphics::isLite())
            {
                g.setColour(glass.withAlpha(m_drag.duplicate ? .79f : .56f));
                g.fillRect(ghostRect);
            }
            else
            {

                if (decorateGhost)
                {
                    g.setColour(juce::Colours::black.withAlpha(m_drag.duplicate ? 0.42f : 0.22f));
                    g.fillRoundedRectangle(ghostRect.translated(0.f, 6.f).expanded(2.0f, 2.0f), 7.f);
                }

                // ── Body gradient ─────────────────────────────────────────────
                const float gradBot = ghostRect.getBottom();
                const float gradTop = ghostRect.getY();
                juce::ColourGradient body(glass.withAlpha(m_drag.duplicate ? 0.88f : 0.64f),
                                          0.f, gradTop,
                                          clip.colour.darker(0.50f).withAlpha(m_drag.duplicate ? 0.68f : 0.36f),
                                          0.f, juce::jmax(gradTop + 1.f, gradBot), false);
                g.setGradientFill(body);
                g.fillRoundedRectangle(ghostRect, 7.f);

                // ── Gloss sheen ───────────────────────────────────────────────
                const float sheenH = juce::jmin(18.f, ghostRect.getHeight() * 0.42f);
                if (decorateGhost && sheenH > 1.f)
                {
                    g.setColour(juce::Colours::white.withAlpha(m_drag.duplicate ? 0.28f : 0.12f));
                    g.fillRoundedRectangle(ghostRect.reduced(2.f).withHeight(sheenH), 5.f);
                }

            }
            // ── Header strip ──────────────────────────────────────────────
            const float headerH = juce::jmin(16.f, ghostRect.getHeight() * 0.45f);
            if (headerH > 2.f)
            {
                const juce::Rectangle<float> header(ghostRect.getX(), ghostRect.getY(),
                                                    ghostRect.getWidth(), headerH);
                if (::DAW::graphics::isLite())
                {
                    g.setColour(accent.withAlpha(m_drag.duplicate ? .96f : .74f));
                    g.fillRect(header);
                }
                else
                {
                    juce::ColourGradient hg(accent.withAlpha(m_drag.duplicate ? 0.98f : 0.74f),
                                            0.f, header.getY(),
                                            clip.colour.withAlpha(m_drag.duplicate ? 0.74f : 0.44f),
                                            0.f, juce::jmax(header.getY() + 1.f, header.getBottom()), false);
                    g.setGradientFill(hg);
                    g.fillRoundedRectangle(header, 7.f);
                    if (headerH > 7.f)
                        g.fillRect(header.withTrimmedTop(7.f));

                }
                // ── Clip name ─────────────────────────────────────────────
                g.setColour(juce::Colours::white.withAlpha(0.94f));
                g.setFont(juce::Font("Segoe UI", 9.5f, juce::Font::bold));
                g.drawText(juce::String(clip.clipName),
                           (int)ghostRect.getX() + 5, (int)ghostRect.getY() + 1,
                           (int)ghostRect.getWidth() - (m_drag.duplicate ? 25 : 10),
                           (int)headerH - 2,
                           juce::Justification::centredLeft, true);
            }

            // ── Duplicate badge (+) ───────────────────────────────────────
            if (m_drag.duplicate && ghostRect.getWidth() >= 22.f)
            {
                const juce::Rectangle<float> badge(ghostRect.getRight() - 19.f,
                                                   ghostRect.getY() + 3.f, 12.f, 12.f);
                g.setColour(juce::Colours::white.withAlpha(0.98f));
                g.drawRoundedRectangle(badge, 3.f, 1.2f);
                g.drawLine(badge.getCentreX(), badge.getY() + 3.f,
                           badge.getCentreX(), badge.getBottom() - 3.f, 1.2f);
                g.drawLine(badge.getX() + 3.f, badge.getCentreY(),
                           badge.getRight() - 3.f, badge.getCentreY(), 1.2f);
            }

            // ── Waveform ghost — real waveform snapshot ───────────────────
            const float waveAreaTop = ghostRect.getY() + juce::jmin(16.f, ghostRect.getHeight() * 0.45f);
            const float waveAreaH   = ghostRect.getBottom() - waveAreaTop;
            if (waveAreaH > 4.f)
            {
                bool drewRealWaveform = false;
                if (auto* renderer = findClipRendererFor(item.clipId))
                {
                    // Capture a snapshot of the real clip renderer and paint it
                    // into the ghost's waveform area, preserving the actual waveform.
                    auto snapshot = renderer->createComponentSnapshot(renderer->getLocalBounds(), true, 1.0f);
                    if (snapshot.isValid())
                    {
                        g.saveState();
                        // Clip to the waveform area of the ghost rectangle
                        g.reduceClipRegion(juce::Rectangle<float>(ghostRect.getX(), waveAreaTop,
                                                                    ghostRect.getWidth(), waveAreaH).toNearestInt());
                        g.setOpacity(m_drag.duplicate ? 0.82f : 0.72f);
                        // Scale the snapshot to fill the ghost bounds so waveform aligns correctly
                        g.drawImage(snapshot,
                                    ghostRect.getX(), ghostRect.getY(),
                                    ghostRect.getWidth(), ghostRect.getHeight(),
                                    0, 0, renderer->getWidth(), renderer->getHeight());
                        g.restoreState();
                        drewRealWaveform = true;
                    }
                }

                if (!drewRealWaveform)
                {
                    // Fallback: simplified mid-line + bar silhouette
                    const float waveY = waveAreaTop + waveAreaH * 0.5f;
                    g.setColour(juce::Colours::white.withAlpha(m_drag.duplicate ? 0.60f : 0.34f));
                    g.drawHorizontalLine((int)waveY, ghostRect.getX() + 4.f, ghostRect.getRight() - 4.f);
                    const int barCount = juce::jmin(24, clipW / 6);
                    if (barCount > 1)
                    {
                        const float step = (ghostRect.getWidth() - 8.f) / (float)barCount;
                        for (int b = 0; b < barCount; ++b)
                        {
                            const float bx = ghostRect.getX() + 4.f + b * step;
                            const float bh = 4.f + 8.f * (float)(b % 3 == 0 ? 1 : (b % 2 == 0 ? 2 : 3)) / 3.f;
                            const float by = waveY - bh * 0.5f;
                            if (bh > 0.f && step * 0.55f > 0.f)
                                g.fillRect(bx, by, step * 0.55f, bh);
                        }
                    }
                }
            }

            // ── Border ────────────────────────────────────────────────────
            g.setColour(accent.withAlpha(m_drag.duplicate ? 1.0f : 0.86f));
            g.drawRoundedRectangle(ghostRect.reduced(0.5f), 7.f, m_drag.duplicate ? 2.2f : 1.4f);
            g.setColour(juce::Colours::white.withAlpha(m_drag.duplicate ? 0.36f : 0.14f));
            g.drawRoundedRectangle(ghostRect.reduced(2.0f), 5.f, m_drag.duplicate ? 1.1f : 0.8f);
        }

        if (ghostLogSignature != m_lastGhostLogSignature)
        {
            m_lastGhostLogSignature = ghostLogSignature;
            for (const auto& item : m_drag.items)
            {
                const int ghostY = translatedY(item);
                const int destTrack = item.clip.trackIndex + trackDelta;
                const int ghostX = timeToScreenX(translatedDragTime(item.clip.startTime, delta.first));
                const juce::Rectangle<int> ghostRect(ghostX, ghostY + 1,
                    juce::jmax(4, item.bounds.getWidth()), juce::jmax(8, item.bounds.getHeight()) - 3);
                const bool visible = ghostRect.getWidth() >= 4 && ghostRect.getHeight() >= 4;
                appendDebugLog("[ghostItem] id=" + formatUuidShort(item.clipId)
                    + " ghostX=" + juce::String(ghostX)
                    + " ghostY=" + juce::String(ghostY)
                    + " destTrack=" + juce::String(destTrack)
                    + " rect=" + formatRect(ghostRect)
                    + " visible=" + juce::String(visible ? "yes" : "no"));
            }
            if (areAllDragItemBoundsIdentical())
                appendDebugLog("[WARNING] BUG: drag item bounds identical, findClipRendererFor likely wrong");
            if (m_drag.items.size() > 1 && areAllGhostPositionsIdentical())
                appendDebugLog("[WARNING] BUG: ghosts overlap perfectly");
            if (trackCount > 3)
            {
                for (const auto& item : m_drag.items)
                {
                    const int rawDestY = translatedY(item);
                    if (((rawDestY - contentTop) / trackH) > 2)
                    {
                        appendDebugLog("[WARNING] BUG: hardcoded 3-track clamp");
                        break;
                    }
                }
            }
        }

        // ── Time tooltip at snap line ─────────────────────────────────────
        const double ghostTime = juce::jmax(0.0, screenXToTime(snapLineX));
        const int    totalSec  = (int)ghostTime;
        const int    mins      = totalSec / 60;
        const int    secs      = totalSec % 60;
        const int    ms        = (int)((ghostTime - totalSec) * 1000.0);
        const juce::String timeLabel =
            juce::String::formatted("%d:%02d.%03d", mins, secs, ms);

        const int labelW = 84, labelH = 17;
        int labelX = snapLineX + 4;
        if (labelX + labelW > getWidth()) labelX = snapLineX - labelW - 4;
        const int labelY = contentTop - labelH - 2;

        g.setColour(juce::Colour(0xEE111111));
        g.fillRoundedRectangle((float)labelX, (float)labelY,
                               (float)labelW, (float)labelH, 3.f);
        const auto* anchorClipForLabel = m_clipState.findClip(m_drag.clipId);
        g.setColour(anchorClipForLabel ? anchorClipForLabel->colour.brighter(0.3f)
                                       : juce::Colours::white);
        g.setFont(juce::Font("Segoe UI", 8.5f, juce::Font::bold));
        g.drawText(timeLabel, labelX + 5, labelY + 1,
                   labelW - 10, labelH - 2, juce::Justification::centredLeft);
    }

    // ========================================================================
    // Waveform Loading Timer for batch imports
    // ========================================================================

    void ArrangementViewCore::WaveformLoadTimer::timerCallback()
    {
        if (m_owner.m_waveformLoadQueue.empty())
        {
            stopTimer();
            return;
        }

        // Process up to kWaveformLoadBatchSize clips per timer tick to avoid blocking UI
        int processed = 0;
        while (!m_owner.m_waveformLoadQueue.empty() && processed < kWaveformLoadBatchSize)
        {
            const juce::Uuid clipId = m_owner.m_waveformLoadQueue.front();
            m_owner.m_waveformLoadQueue.pop();

            if (auto* renderer = m_owner.findClipRendererFor(clipId))
            {
                if (renderer->isVisible()
                    && renderer->shouldRenderWaveform()
                    && renderer->getClip() != nullptr
                    && !renderer->getClip()->sourcePath.empty()
                    && renderer->needsWaveformUpdate())
                {
                    // Request waveform cache to generate peaks asynchronously
                    // This triggers peak calculation in background without blocking
                    auto& cache = renderer->getWaveformCache();
                    cache.requestPeaksUpdate();
                    renderer->markWaveformUpdateComplete();
                    renderer->repaint();
                }
            }
            ++processed;
        }

        // If more clips to process, continue timer
        if (!m_owner.m_waveformLoadQueue.empty())
        {
            startTimer(16);  // Next tick at ~60 FPS
        }
        else
        {
            stopTimer();
        }
    }

} // namespace ArrangementEditor

// ============================================================================
// AUTOMATION SUPPORT (Phase 1) - Simplified implementation
// ============================================================================

namespace ArrangementEditor {

void ArrangementViewCore::setAutomationManager(DAW::AutomationManagerCore* automationManager)
{
    if (m_automationUpdateTimer)
    {
        m_automationUpdateTimer->stopTimer();
        m_automationUpdateTimer = nullptr;
    }

    ++m_groupedAutomationManagerEpoch;
    m_selectedSnapshotA = {};
    m_selectedSnapshotB = {}; // never replay A/B from an old project/manager
    m_vst3MacroTargets.clear(); // never reuse VST3 targets across sessions
    m_automationManager = automationManager;
    laneStack.reset();
    laneControls.clear();
    m_automationContainers.clear();
    m_recordedLanes.clear();

    if (m_automationManager)
    {
        m_automationHelper = std::make_unique<DAW::AutomationUIHelper>(*m_automationManager);
        restoreSelectedSnapshots(); // reopen already-loaded project memories

        // Start update timer for curve invalidation (33ms = ~30 FPS)
        m_automationUpdateTimer = std::make_unique<AutomationUpdateTimer>(*this);
        m_automationUpdateTimer->startTimer(33);
    }
    else
    {
        m_automationHelper = nullptr;
    }
}

std::function<int64_t(int64_t)> ArrangementViewCore::pencilGrid(const DAW::TrackID& trackId)
{
    return [owner = juce::Component::SafePointer<ArrangementViewCore>(this), trackId](int64_t sample) -> int64_t
    {
        if (!owner || owner->m_snapMode == SnapMode::Free) return sample;
        if (owner->m_engineTrackManager)
            if (auto* track = owner->m_engineTrackManager->getTrack(trackId))
                if (!track->isAutomationSnapToGrid()) return sample;
        const auto rate = owner->m_engineSampleRate;
        if (!std::isfinite(rate) || rate <= 0.0) return sample;
        return (int64_t)std::llround(owner->snapTimeToGrid((double)sample / rate) * rate);
    };
}

DAW::AutomationLaneContainerComponent* ArrangementViewCore::getOrCreateAutomationContainer(
    const DAW::TrackID& trackId)
{
    auto it = m_automationContainers.find(trackId);
    if (it != m_automationContainers.end())
        return it->second.get();

    // Lazily create a fallback manager+helper if none was wired externally
    if (!m_automationHelper)
    {
        if (!m_fallbackAutomationManager)
            m_fallbackAutomationManager = std::make_unique<DAW::AutomationManagerCore>();

        if (!m_automationManager)
            m_automationManager = m_fallbackAutomationManager.get();

        m_automationHelper = std::make_unique<DAW::AutomationUIHelper>(*m_automationManager);
    }

    auto container = std::make_unique<DAW::AutomationLaneContainerComponent>(
        *m_automationHelper, trackId
    );
    juce::Component::SafePointer<ArrangementViewCore> safeOwner(this);
    container->addMouseListener(&m_automationNavigation, true);
    container->setPencilSnap(pencilGrid(trackId));
    container->setInterceptsMouseClicks(!m_viewOnlyMode, !m_viewOnlyMode);
    container->setGroupedCurveCallback(
        [safeOwner](const DAW::TrackID& source, const juce::String& parameter,
                    const std::vector<DAW::AutomationPoint>& points) -> bool
        {
            if (auto* owner = safeOwner.getComponent())
                return owner->applyGroupedCurveFromSelectedClips(source, parameter, points);
            return false;
        });
    container->setNativeMacroCallback(
        [safeOwner](const DAW::TrackID& source, const juce::String& parameter,
                    const std::vector<DAW::AutomationPoint>& points) -> bool
        {
            if (auto* owner = safeOwner.getComponent())
                return owner->applyNativeMacroFromSelectedClips(
                    source, parameter, points);
            return false;
        });
    container->setVst3MacroCallback(
        [safeOwner](const DAW::TrackID& source, const juce::String& parameter,
                    const std::vector<DAW::AutomationPoint>& points) -> bool
        {
            if (auto* owner = safeOwner.getComponent())
                return owner->applyVst3MacroFromLastTouched(source, parameter, points);
            return false;
        });
    container->setVst3MacroTargetCallback(
        [safeOwner](DAW::AutomationLaneComponent::Vst3MacroTargetAction action) -> bool
        {
            if (auto* owner = safeOwner.getComponent())
                return owner->applyVst3MacroTargetAction(action);
            return false;
        });
    container->setSelectedSnapshotCallback(
        [safeOwner](const DAW::TrackID& source, const juce::String& parameter,
                    DAW::AutomationLaneComponent::SelectedSnapshotAction action) -> bool
        {
            if (auto* owner = safeOwner.getComponent())
                return owner->applySelectedSnapshotAction(source, parameter, action);
            return false;
        });
    auto* ptr = container.get();

    addAndMakeVisible(container.get());
    container->setEnabled(true);
    m_automationContainers[trackId] = std::move(container);

    resized();
    return ptr;
}



bool ArrangementViewCore::applyNativeMacroFromSelectedClips(
    const DAW::TrackID& sourceTrack, const juce::String& sourceParameter,
    const std::vector<DAW::AutomationPoint>& sourcePoints)
{
    using M = DAW::AutomationMacroMappingCore;
    const juce::String volume(DAW::AutomationLaneCore::trackVolumeParameterId);
    const juce::String pan(DAW::AutomationLaneCore::trackPanParameterId);
    if (m_automationManager == nullptr || m_automationHelper == nullptr
        || m_engineTrackManager == nullptr
        || (sourceParameter != volume && sourceParameter != pan)
        || sourcePoints.empty() || sourcePoints.size() > M::maxMacroPoints)
        return false;

    const auto* origin = m_automationManager->findLane(
        sourceTrack, sourceParameter);
    if (origin == nullptr || !origin->isEnabled()
        || m_automationManager->hasClipRegionsForParameter(
            sourceTrack, sourceParameter)
        || !DAW::AutomationMultiParameterSnapshotCore::validPointsForParameter(
            sourceParameter, sourcePoints))
        return false;

    // Native source values become one 0..1 macro envelope. Intentional
    // destination mapping: every selected track's already EXISTING native
    // volume lane [0,2] and pan lane [-1,1]. All-or-nothing (no phantom
    // lanes), and never guess VST3 parameter instances or stepped ranges.
    std::vector<DAW::AutomationPoint> normalized = sourcePoints;
    for (auto& point : normalized)
    {
        point.value = sourceParameter == volume
            ? point.value * 0.5f
            : (point.value + 1.0f) * 0.5f;
    }

    std::vector<DAW::TrackID> selectedTracks;
    const int masterOffset = m_engineTrackManager->hasMasterTrack() ? 1 : 0;
    for (const auto& selected : m_selection.getSelectedIds())
    {
        const auto* clip = m_clipState.findClip(selected);
        if (clip == nullptr || clip->trackIndex < masterOffset)
            return false;

        auto* track = m_engineTrackManager->getTrack(
            clip->trackIndex - masterOffset);
        if (track == nullptr)
            return false;

        const auto id = track->getID();
        if (std::find(selectedTracks.begin(), selectedTracks.end(), id)
            == selectedTracks.end())
            selectedTracks.push_back(id);
    }
    if (selectedTracks.size() < 2
        || selectedTracks.size() * 2 > M::maxBindings
        || std::find(selectedTracks.begin(), selectedTracks.end(), sourceTrack)
            == selectedTracks.end())
        return false;

    std::vector<M::Binding> bindings;
    bindings.reserve(selectedTracks.size() * 2);
    for (const auto& track : selectedTracks)
    {
        for (const auto& parameter : { volume, pan })
        {
            const auto* lane = m_automationManager->findLane(track, parameter);
            if (lane == nullptr || !lane->isEnabled()
                || m_automationManager->hasClipRegionsForParameter(
                    track, parameter))
                return false;

            M::Binding binding;
            binding.target = { track, parameter };
            binding.minimum = parameter == volume ? 0.0f : -1.0f;
            binding.maximum = parameter == volume ? 2.0f : 1.0f;
            bindings.push_back(std::move(binding));
        }
    }

    M::Plan plan;
    if (!M::compile(*m_automationManager, normalized, bindings, plan))
        return false;

    const double sr = m_engineSampleRate, bpm = m_tempoBpm;
    if (!std::isfinite(sr) || sr <= 0.0
        || !std::isfinite(bpm) || bpm <= 0.0)
        return false;

    // Global history and editor/manager lifetime guards; the transaction
    // rolls back all lanes together on undo and publishes one DSP snapshot.
    juce::Component::SafePointer<ArrangementViewCore> owner(this);
    auto* expectedManager = m_automationManager;
    const auto expectedEpoch = m_groupedAutomationManagerEpoch;
    auto replay = [owner, expectedManager, expectedEpoch, plan, sr, bpm](
        bool useAfter)
    {
        auto* view = owner.getComponent();
        if (view == nullptr || view->m_automationManager != expectedManager
            || view->m_groupedAutomationManagerEpoch != expectedEpoch
            || view->m_automationHelper == nullptr
            || !M::apply(*expectedManager, plan, useAfter))
            return;

        // Mirror ALL native target lanes through exactly one PPQ map swap.
        // If bridge validation fails, restore the manager transaction and
        // leave the preexisting PPQ envelopes unchanged (no partial group).
        std::vector<DAW::AutomationMultiParameterSnapshotCore::Target> targets;
        targets.reserve(plan.changes.size());
        for (const auto& change : plan.changes)
            targets.push_back(change.target);
        const double liveSr = view->m_engineSampleRate;
        const double liveBpm = view->m_tempoBpm;
        if (!DAW::AutomationLaneComponent::syncNativeBatchToApex(
                *view->m_automationHelper, targets, liveSr, liveBpm))
        {
            M::apply(*expectedManager, plan, !useAfter);
            return;
        }

        for (const auto& change : plan.changes)
        {
            if (auto it = view->m_automationContainers.find(
                    change.target.trackId);
                it != view->m_automationContainers.end()
                && it->second != nullptr)
                it->second->invalidateAllCurvePaths();

            view->repaintAutomationLane(
                change.target.trackId, change.target.parameterId);
        }
    };

    struct NativeMacroUndo final : DAW::AutomationAction
    {
        explicit NativeMacroUndo(std::function<void(bool)> action)
            : replay(std::move(action)) {}
        void redo() override { replay(true); }
        void undo() override { replay(false); }
        juce::String getDescription() const override
        {
            return "Macro: Selected Tracks Volume + PAN";
        }
        std::function<void(bool)> replay;
    };

    DAW::UndoManager undo;
    undo.doAction(std::make_unique<NativeMacroUndo>(std::move(replay)));
    return true;
}


bool ArrangementViewCore::applyVst3MacroTargetAction(
    DAW::AutomationLaneComponent::Vst3MacroTargetAction action)
{
    using Guard = DAW::AutomationMacroVst3TargetCore;
    if (action == DAW::AutomationLaneComponent::Vst3MacroTargetAction::Clear)
    {
        m_vst3MacroTargets.clear();
        return true;
    }

    if (m_automationManager == nullptr || m_engineTrackManager == nullptr)
        return false;

    const auto touch = DAW::LastTouchedPluginParameterCore::getInstance().get();
    if (!touch.isValid() || touch.pluginInstanceId.isEmpty())
        return false;
    auto* track = m_engineTrackManager->getTrack(touch.trackId);
    auto* chain = track != nullptr ? track->getPluginChain() : nullptr;
    auto* slot = chain != nullptr ? chain->getSlot(touch.pluginSlotIndex) : nullptr;
    if (slot == nullptr || slot->getPluginInstanceId() != touch.pluginInstanceId)
        return false;
    auto* processor = slot->getProcessor();
    auto* vst3 = dynamic_cast<juce::AudioPluginInstance*>(processor);
    if (vst3 == nullptr
        || vst3->getPluginDescription().pluginFormatName != "VST3")
        return false;

    DAW::AutomationMacroMappingCore::Binding binding;
    if (!Guard::verify(touch, track->getID(), touch.pluginSlotIndex,
                       slot->getPluginInstanceId(), processor->getParameters(),
                       *m_automationManager, binding))
        return false;
    return m_vst3MacroTargets.add(touch);
}


bool ArrangementViewCore::applyVst3MacroFromLastTouched(
    const DAW::TrackID& sourceTrack, const juce::String& sourceParameter,
    const std::vector<DAW::AutomationPoint>& sourcePoints)
{
    using M = DAW::AutomationMacroMappingCore;
    using Guard = DAW::AutomationMacroVst3TargetCore;
    const juce::String volume(DAW::AutomationLaneCore::trackVolumeParameterId);
    const juce::String pan(DAW::AutomationLaneCore::trackPanParameterId);
    if (m_automationManager == nullptr || m_automationHelper == nullptr
        || m_engineTrackManager == nullptr
        || (sourceParameter != volume && sourceParameter != pan)
        || sourcePoints.empty() || sourcePoints.size() > M::maxMacroPoints
        || !DAW::AutomationMultiParameterSnapshotCore::validPointsForParameter(
            sourceParameter, sourcePoints))
        return false;

    const auto* origin = m_automationManager->findLane(sourceTrack, sourceParameter);
    if (origin == nullptr || !origin->isEnabled()
        || m_automationManager->hasClipRegionsForParameter(sourceTrack, sourceParameter))
        return false;

    // The user explicitly fills the target bank by touching a parameter and
    // invoking Add. With an empty bank, retain the original single-target
    // last-touched behavior. Never infer targets from display names.
    std::vector<DAW::LastTouchedPluginParameter> targets;
    if (m_vst3MacroTargets.empty())
        targets.push_back(DAW::LastTouchedPluginParameterCore::getInstance().get());
    else
        targets = m_vst3MacroTargets.targets();

    if (targets.empty() || targets.size() > M::maxBindings)
        return false;

    // BEFORE any mutation, verify ALL live destinations: UUID, slot, track,
    // VST3 format, automatable continuous parameter, enabled core lane.
    // A stale member invalidates the entire edit, not a partial subset.
    std::vector<M::Binding> bindings;
    bindings.reserve(targets.size());
    for (const auto& touched : targets)
    {
        if (!touched.isValid() || touched.pluginInstanceId.isEmpty())
            return false;
        auto* hostTrack = m_engineTrackManager->getTrack(touched.trackId);
        auto* chain = hostTrack != nullptr ? hostTrack->getPluginChain() : nullptr;
        auto* slot = chain != nullptr ? chain->getSlot(touched.pluginSlotIndex) : nullptr;
        if (slot == nullptr || slot->getPluginInstanceId() != touched.pluginInstanceId)
            return false;
        auto* processor = slot->getProcessor();
        auto* vst3 = dynamic_cast<juce::AudioPluginInstance*>(processor);
        if (vst3 == nullptr || vst3->getPluginDescription().pluginFormatName != "VST3")
            return false;

        M::Binding binding;
        if (!Guard::verify(touched, hostTrack->getID(), touched.pluginSlotIndex,
                           slot->getPluginInstanceId(), processor->getParameters(),
                           *m_automationManager, binding))
            return false;
        bindings.push_back(std::move(binding));
    }

    std::vector<DAW::AutomationPoint> normalized = sourcePoints;
    for (auto& point : normalized)
        point.value = sourceParameter == volume
            ? point.value * 0.5f : (point.value + 1.0f) * 0.5f;

    M::Plan plan;
    if (!M::compile(*m_automationManager, normalized, bindings, plan)
        || plan.changes.size() != targets.size())
        return false;

    const double sr = m_engineSampleRate, bpm = m_tempoBpm;
    if (!std::isfinite(sr) || !std::isfinite(bpm) || sr <= 0.0 || bpm <= 0.0)
        return false;

    juce::Component::SafePointer<ArrangementViewCore> safeOwner(this);
    auto* expectedManager = m_automationManager;
    const auto epoch = m_groupedAutomationManagerEpoch;
    auto replay = [safeOwner, expectedManager, epoch, targets, plan](
        bool useAfter)
    {
        auto* view = safeOwner.getComponent();
        if (view == nullptr || view->m_automationManager != expectedManager
            || view->m_groupedAutomationManagerEpoch != epoch
            || view->m_automationHelper == nullptr
            || view->m_engineTrackManager == nullptr
            || targets.size() != plan.changes.size())
            return;

        // The transport might have changed tempo/sample rate after editing:
        // always mirror PPQ using the current transport configuration.
        const double liveSr = view->m_engineSampleRate;
        const double liveBpm = view->m_tempoBpm;
        if (!std::isfinite(liveSr) || !std::isfinite(liveBpm)
            || liveSr <= 0.0 || liveBpm <= 0.0)
            return;

        // Undo/Redo preflights EVERY destination again BEFORE changing even
        // one lane. Never trust the earlier parameter pointer/approval.
        for (size_t i = 0; i < targets.size(); ++i)
        {
            const auto& touched = targets[i];
            auto* hostTrack = view->m_engineTrackManager->getTrack(touched.trackId);
            auto* chain = hostTrack != nullptr ? hostTrack->getPluginChain() : nullptr;
            auto* slot = chain != nullptr ? chain->getSlot(touched.pluginSlotIndex) : nullptr;
            if (slot == nullptr || slot->getPluginInstanceId() != touched.pluginInstanceId)
                return;
            auto* processor = slot->getProcessor();
            auto* vst3 = dynamic_cast<juce::AudioPluginInstance*>(processor);
            if (vst3 == nullptr
                || vst3->getPluginDescription().pluginFormatName != "VST3")
                return;

            M::Binding checked;
            if (!Guard::verify(touched, hostTrack->getID(),
                               touched.pluginSlotIndex, slot->getPluginInstanceId(),
                               processor->getParameters(), *expectedManager, checked)
                || !(checked.target == plan.changes[i].target))
                return;
        }

        // Manager publishes once; the PPQ lane store also publishes the
        // complete destination bank in one immutable map swap, not once per
        // plugin. No partial PPQ mirror is observable by a pinned RT map.
        if (!M::apply(*expectedManager, plan, useAfter))
            return;
        if (!DAW::AutomationLaneComponent::syncHostVerifiedVst3BatchToApex(
                *view->m_automationHelper, plan.changes, liveSr, liveBpm))
        {
            // Restore the manager if PPQ preparation/publication failed.
            // M::apply performs version-state preflights before reversal.
            M::apply(*expectedManager, plan, !useAfter);
            return;
        }

        for (const auto& change : plan.changes)
        {

            if (auto it = view->m_automationContainers.find(change.target.trackId);
                it != view->m_automationContainers.end() && it->second != nullptr)
                it->second->invalidateAllCurvePaths();
            view->repaintAutomationLane(change.target.trackId, change.target.parameterId);
        }
    };

    struct Vst3MacroUndo final : DAW::AutomationAction
    {
        explicit Vst3MacroUndo(std::function<void(bool)> callback)
            : replay(std::move(callback)) {}
        void redo() override { replay(true); }
        void undo() override { replay(false); }
        juce::String getDescription() const override
        {
            return "Macro: Selected Continuous VST3 Parameters";
        }
        std::function<void(bool)> replay;
    };

    DAW::UndoManager undo;
    undo.doAction(std::make_unique<Vst3MacroUndo>(std::move(replay)));
    return true;
}

bool ArrangementViewCore::applyGroupedCurveFromSelectedClips(
    const DAW::TrackID& sourceTrack, const juce::String& parameterId,
    const std::vector<DAW::AutomationPoint>& points)
{
    if (m_automationManager == nullptr || m_automationHelper == nullptr
        || m_engineTrackManager == nullptr
        || !DAW::AutomationGroupedCurveCore::isSupportedParameter(parameterId))
        return false;

    // Explicit selected clips are the *only* selection authority. Never infer
    // a group from visible tracks, folders or a plugin display name.
    std::vector<DAW::TrackID> selectedTracks;
    const int masterOffset = m_engineTrackManager->hasMasterTrack() ? 1 : 0;
    for (const auto& clipId : m_selection.getSelectedIds())
    {
        const auto* clip = m_clipState.findClip(clipId);
        if (clip == nullptr)
            return false; // stale selection; abort all rather than partial edit

        const int engineIndex = clip->trackIndex - masterOffset;
        if (engineIndex < 0)
            return false;

        auto* track = m_engineTrackManager->getTrack(engineIndex);
        if (track == nullptr)
            return false;

        const auto id = track->getID();
        if (std::find(selectedTracks.begin(), selectedTracks.end(), id)
            == selectedTracks.end())
            selectedTracks.push_back(id);
    }

    // Keep the origin in the explicitly selected set; minimum TWO tracks.
    if (selectedTracks.size() < 2
        || std::find(selectedTracks.begin(), selectedTracks.end(), sourceTrack)
           == selectedTracks.end())
        return false;

    DAW::AutomationGroupedCurveCore::Batch edit;
    if (!DAW::AutomationGroupedCurveCore::prepare(
            *m_automationManager, parameterId, selectedTracks, points, edit))
        return false;

    const double sr = m_engineSampleRate;
    const double bpm = m_tempoBpm;
    if (!std::isfinite(sr) || !std::isfinite(bpm) || sr <= 0.0 || bpm <= 0.0)
        return false;

    // Global history may outlive a recreated arrangement editor. Capture
    // JUCE's safe UI pointer, not an unguarded this/helper reference.
    juce::Component::SafePointer<ArrangementViewCore> owner(this);
    auto* expectedManager = m_automationManager;
    const auto expectedEpoch = m_groupedAutomationManagerEpoch;
    auto replay = [owner, expectedManager, expectedEpoch, edit, sr, bpm](bool after)
    {
        auto* view = owner.getComponent();
        if (view == nullptr || view->m_automationManager != expectedManager
            || view->m_groupedAutomationManagerEpoch != expectedEpoch
            || view->m_automationHelper == nullptr)
            return;

        if (!DAW::AutomationGroupedCurveCore::apply(*expectedManager, edit, after))
            return;

        // One immutable PPQ publication covers every grouped native lane.
        std::vector<DAW::AutomationMultiParameterSnapshotCore::Target> targets;
        targets.reserve(edit.lanes.size());
        for (const auto& lane : edit.lanes)
            targets.push_back({ lane.trackId, lane.parameterId });
        if (!DAW::AutomationLaneComponent::syncNativeBatchToApex(
                *view->m_automationHelper, targets,
                view->m_engineSampleRate, view->m_tempoBpm))
        {
            DAW::AutomationGroupedCurveCore::apply(*expectedManager, edit, !after);
            return;
        }

        for (const auto& target : edit.lanes)
        {
            if (auto it = view->m_automationContainers.find(target.trackId);
                it != view->m_automationContainers.end() && it->second != nullptr)
                it->second->invalidateAllCurvePaths();

            view->repaintAutomationLane(target.trackId, target.parameterId);
        }
    };

    struct GroupedUndoAction final : DAW::AutomationAction
    {
        explicit GroupedUndoAction(std::function<void(bool)> fn) : replay(std::move(fn)) {}
        void redo() override { replay(true); }
        void undo() override { replay(false); }
        juce::String getDescription() const override { return "Grouped Automation Curve"; }
        std::function<void(bool)> replay;
    };

    DAW::UndoManager undo;
    undo.doAction(std::make_unique<GroupedUndoAction>(std::move(replay)));
    return true;
}


bool ArrangementViewCore::persistSelectedSnapshots()
{
    if (m_automationManager == nullptr)
        return false;

    using Core = DAW::AutomationMultiParameterSnapshotCore;
    juce::ValueTree memories("AutomationAdvancedMemories");
    const auto save = [&](const Core::Snapshot& snapshot, const char* slot)
    {
        if (!snapshot.isValid())
            return true;

        auto state = Core::serializeSnapshot(snapshot);
        if ((int)state.getProperty("version", 0) != 1
            || state.getNumChildren() != (int)snapshot.lanes.size())
            return false;
        state.setProperty("slot", slot, nullptr);
        memories.addChild(state, -1, nullptr);
        return true;
    };

    // One malformed A/B state must not invalidate a valid state already
    // attached to the project. Stage both before replacing the subtree.
    if (!save(m_selectedSnapshotA, "A")
        || !save(m_selectedSnapshotB, "B"))
        return false;

    m_automationManager->setAdvancedMemories(
        memories.getNumChildren() == 0 ? juce::ValueTree{} : memories);
    return true;
}

void ArrangementViewCore::restoreSelectedSnapshots()
{
    m_selectedSnapshotA = {};
    m_selectedSnapshotB = {};
    if (m_automationManager == nullptr)
        return;

    const auto memories = m_automationManager->getAdvancedMemories();
    if (!memories.isValid())
        return;

    using Core = DAW::AutomationMultiParameterSnapshotCore;
    bool hadA = false, hadB = false;
    for (int i = 0; i < memories.getNumChildren(); ++i)
    {
        const auto state = memories.getChild(i);
        const auto slot = state.getProperty("slot", "").toString();
        const bool isA = slot == "A";
        if ((!isA && slot != "B") || (isA ? hadA : hadB))
        {
            m_selectedSnapshotA = {};
            m_selectedSnapshotB = {};
            return;
        }

        Core::Snapshot loaded;
        if (!Core::deserializeSnapshot(state, loaded))
        {
            m_selectedSnapshotA = {};
            m_selectedSnapshotB = {};
            return;
        }

        if (isA)
        {
            hadA = true;
            m_selectedSnapshotA = std::move(loaded);
        }
        else
        {
            hadB = true;
            m_selectedSnapshotB = std::move(loaded);
        }
    }
}

bool ArrangementViewCore::applySelectedSnapshotAction(
    const DAW::TrackID& sourceTrack, const juce::String& parameterId,
    DAW::AutomationLaneComponent::SelectedSnapshotAction action)
{
    using Core = DAW::AutomationMultiParameterSnapshotCore;
    using Action = DAW::AutomationLaneComponent::SelectedSnapshotAction;

    if (m_automationManager == nullptr || m_automationHelper == nullptr
        || m_engineTrackManager == nullptr
        || (parameterId != DAW::AutomationLaneCore::trackVolumeParameterId
            && parameterId != DAW::AutomationLaneCore::trackPanParameterId))
        return false;

    // Rehydrate from the authoritative manager on each action, including
    // projects whose state was loaded after the editor was constructed.
    restoreSelectedSnapshots();

    // Treat selected arrangement CLIPS as explicit track authority; a
    // visible track alone never authorizes a snapshot/macro mass edit.
    std::vector<DAW::TrackID> tracks;
    const int masterOffset = m_engineTrackManager->hasMasterTrack() ? 1 : 0;
    for (const auto& selected : m_selection.getSelectedIds())
    {
        const auto* clip = m_clipState.findClip(selected);
        if (clip == nullptr || clip->trackIndex < masterOffset)
            return false;
        const auto engineIndex = clip->trackIndex - masterOffset;
        auto* track = m_engineTrackManager->getTrack(engineIndex);
        if (track == nullptr)
            return false;
        const auto id = track->getID();
        if (std::find(tracks.begin(), tracks.end(), id) == tracks.end())
            tracks.push_back(id);
    }
    if (tracks.size() < 2
        || std::find(tracks.begin(), tracks.end(), sourceTrack) == tracks.end())
        return false;

    std::vector<Core::Target> targets;
    targets.reserve(tracks.size() * 2);
    for (const auto& track : tracks)
    {
        size_t found = 0;
        for (const auto& id : {
                 juce::String(DAW::AutomationLaneCore::trackVolumeParameterId),
                 juce::String(DAW::AutomationLaneCore::trackPanParameterId) })
        {
            const auto* lane = m_automationManager->findLane(track, id);
            if (lane != nullptr && lane->isEnabled() && !lane->points.empty())
            {
                targets.push_back({track, id});
                ++found;
            }
        }
        if (found == 0 || targets.size() > Core::maxParameters)
            return false; // each selected track must have actual automation
    }

    if (action == Action::CaptureA || action == Action::CaptureB)
    {
        Core::Snapshot captured;
        if (!Core::capture(*m_automationManager, targets, captured))
            return false;
        if (action == Action::CaptureA)
            m_selectedSnapshotA = std::move(captured);
        else
            m_selectedSnapshotB = std::move(captured);
        return persistSelectedSnapshots();
    }

    if (action != Action::MorphHalf
        || !m_selectedSnapshotA.isValid() || !m_selectedSnapshotB.isValid()
        || targets.size() != m_selectedSnapshotA.lanes.size()
        || targets.size() != m_selectedSnapshotB.lanes.size())
        return false;

    // No accidental mixing of a prior selection with a newly selected set.
    for (const auto& target : targets)
    {
        const auto hasTarget = [&](const Core::Snapshot& snap)
        {
            return std::any_of(snap.lanes.begin(), snap.lanes.end(),
                [&](const Core::LaneCapture& entry)
                {
                    return entry.target == target;
                });
        };
        if (!hasTarget(m_selectedSnapshotA) || !hasTarget(m_selectedSnapshotB))
            return false;
    }

    const double sr = m_engineSampleRate;
    const double bpm = m_tempoBpm;
    if (!std::isfinite(sr) || !std::isfinite(bpm) || sr <= 0.0 || bpm <= 0.0)
        return false;

    Core::Plan plan;
    if (!Core::planMorph(*m_automationManager, m_selectedSnapshotA,
                         m_selectedSnapshotB, 0.5f, plan))
        return false;

    // Same unified Undo stack as normal edit gestures. The replay payload
    // retains a safe component pointer and original manager epoch; a project
    // switch cannot write its previous session's captured automation.
    juce::Component::SafePointer<ArrangementViewCore> owner(this);
    auto* expectedManager = m_automationManager;
    const auto expectedEpoch = m_groupedAutomationManagerEpoch;
    const auto replay = [owner, expectedManager, expectedEpoch,
                         plan, sr, bpm](bool after)
    {
        auto* view = owner.getComponent();
        if (view == nullptr || view->m_automationManager != expectedManager
            || view->m_groupedAutomationManagerEpoch != expectedEpoch
            || view->m_automationHelper == nullptr)
            return;

        if (!Core::apply(*expectedManager, plan, after))
            return; // no partial changes if any lane was edited meanwhile

        // Publish every A/B morph destination to PPQ as ONE transaction.
        // Guard Undo/Redo against stale lanes and failed PPQ conversion.
        std::vector<Core::Target> targets;
        targets.reserve(plan.changes.size());
        for (const auto& change : plan.changes)
            targets.push_back(change.target);
        if (!DAW::AutomationLaneComponent::syncNativeBatchToApex(
                *view->m_automationHelper, targets,
                view->m_engineSampleRate, view->m_tempoBpm))
        {
            Core::apply(*expectedManager, plan, !after);
            return;
        }
        for (const auto& change : plan.changes)
        {
            if (auto it = view->m_automationContainers.find(change.target.trackId);
                it != view->m_automationContainers.end() && it->second != nullptr)
                it->second->invalidateAllCurvePaths();
            view->repaintAutomationLane(
                change.target.trackId, change.target.parameterId);
        }
    };

    struct MorphUndoAction final : DAW::AutomationAction
    {
        explicit MorphUndoAction(std::function<void(bool)> action)
            : replay(std::move(action)) {}
        void redo() override { replay(true); }
        void undo() override { replay(false); }
        juce::String getDescription() const override
        {
            return "Selected Tracks A/B Morph 50%";
        }
        std::function<void(bool)> replay;
    };
    DAW::UndoManager undo;
    undo.doAction(std::make_unique<MorphUndoAction>(replay));
    return true;
}

static juce::String laneTitle(const juce::String& key, const DAW::TrackID& id)
{
    if (key=="track.volume") return "Volume";
    if (key=="track.pan") return "Pan";
    if (key=="track.mute") return "Mute";
    if (key=="track.solo") return "Solo";
    if (key=="track.tape_stop") return "Tape Stop";
    return key.replace("plugin."+id+".","").replace("track."+id+".","").replaceCharacter('_',' ');
}

void ArrangementViewCore::configureLaneControls(const DAW::TrackID& id, const juce::String& key)
{
    auto& ptr=laneControls[id];
    if (!ptr)
    {
        ptr=std::make_unique<LaneControls>();
        addAndMakeVisible(ptr->arrow);
        addAndMakeVisible(ptr->target);
        ptr->arrow.setTooltip("Expand or collapse this track's automation lanes");
        ptr->target.setTooltip("Choose automation parameter");
        ptr->arrow.onClick=[this,id]
        {
            setLaneStack(laneStack && laneStack->track==id ? DAW::TrackID{} : id);
        };
        ptr->target.onClick=[this,id] { if (onLaneTarget) onLaneTarget(id); };
    }
    ptr->parameter=key;
    ptr->target.setButtonText(laneTitle(key,id));
    if (laneStack && laneStack->track==id) setLaneStack(id);
}

void ArrangementViewCore::removeLaneControls(const DAW::TrackID& id)
{
    const auto ctl=laneControls.find(id);
    const auto old=ctl!=laneControls.end() ? ctl->second->parameter : juce::String();
    laneControls.erase(id);
    if (laneStack && laneStack->track==id)
    {
        auto* t=laneStack->current();
        // Target changes hide the previous inline lane before showing the next.
        if (!t || !t->isAutomationVisible() || t->getActiveAutomationParameterId()==old)
            setLaneStack({});
    }
}

void ArrangementViewCore::invalidateLaneStack()
{
    if (!laneStack) return;
    for (const auto& row : laneStack->rows)
        if (row->samples) row->samples->invalidateAllCurvePaths();
    laneStack->body.repaint();
}

void ArrangementViewCore::setLaneStack(const DAW::TrackID& id)
{
    auto previous=std::move(laneStack);
    const auto controls=laneControls.find(id);
    auto* track=m_engineTrackManager ? m_engineTrackManager->getTrack(id) : nullptr;
    if (!track || !m_automationHelper || !m_automationManager || controls==laneControls.end())
    {
        layoutLaneStack(false);
        return;
    }
    auto stack=std::make_unique<LaneStack>(*this);
    stack->track=id;
    if (previous)
    {
        stack->request=previous->request;
        stack->maximised=previous->maximised;
        stack->waves=previous->waves;
        stack->ghost.setToggleState(stack->waves,juce::dontSendNotification);
        if (previous->track==id)
        {
            stack->drafts=previous->drafts;
            stack->minimised=previous->minimised;
        }
    }
    stack->active=controls->second->parameter;
    stack->drafts.addIfNotAlreadyThere(stack->active);
    auto keys=stack->drafts;
    for (const auto& sampleLane : m_automationManager->getLanes())
        if (sampleLane.trackId==id && !sampleLane.points.empty()
            && !sampleLane.getParameterId().startsWith("clip."))
            keys.addIfNotAlreadyThere(sampleLane.getParameterId());

    // A mixer recording may only live in the PPQ store. Read the registry
    // snapshot before looking up lanes so neither lock nests inside the other.
    auto& registry=apex::automation::AutomationParameterKeyRegistry::getInstance();
    for (const auto& prefix : { "track."+id+".", "plugin."+id+"." })
        for (const auto& pair : registry.findAllKeysWithPrefix(prefix))
        {
            if (!hasApexAutomationLane(pair.second)) continue;
            auto key=pair.first;
            const auto mirror="plugin."+id+".core.";
            if (key.startsWith(mirror) && keys.contains(key.substring(mirror.length()))) continue;
            for (auto name : {"volume","pan","mute","solo"})
                if (key=="track."+id+"."+name) key=juce::String("track.")+name;
            keys.addIfNotAlreadyThere(key);
        }
    auto order=track->getAutomationParameterOrder();
    for (const auto& key : keys) order.addIfNotAlreadyThere(key);
    std::set<apex::automation::ParameterID> seen;
    int send=0;
    const bool brush=track->isAutomationBrushEnabled();
    for (const auto& key : order)
    {
        if (!keys.contains(key)) continue;
        const auto ppq=apexIdForVisibleTarget(id,key);
        if (ppq!=apex::automation::kInvalidParameterID && !seen.insert(ppq).second) continue;
        auto row=std::make_unique<LaneStack::Row>(*stack);
        row->title=laneTitle(key,id);
        row->colour=getAutomationLaneColour(key,track->getColor());
        if (key=="track.volume") row->colour=juce::Colour(0xff22e6f4);
        if (key=="track.pan") row->colour=juce::Colour(0xffca95ff);
        if (key.startsWith("track."+id+".send."))
        {
            const auto label=automationSendTitle ? automationSendTitle(id,key) : juce::String();
            if (label.isNotEmpty()) row->title=label;
            row->colour=juce::Colour((send++%2)==0 ? 0xffff59ab : 0xffffbf35);
        }
        row->key=key;
        const auto* sampleLane=m_automationManager->findLane(id,key);
        if ((sampleLane && !sampleLane->points.empty()) || !hasApexAutomationLane(ppq))
        {
            auto& editor=row->samples;
            editor=std::make_unique<DAW::AutomationLaneContainerComponent>(*m_automationHelper,id);
            editor->setPencilSnap(pencilGrid(id));
            auto& lane=editor->addLane(key);
            lane.setTrackBrush(brush);
            lane.setPanelColour(row->colour);
            editor->setLaneVisible(key,true);
            row->plot.addAndMakeVisible(*editor);
        }
        else
        {
            const auto epoch=m_groupedAutomationManagerEpoch;
            juce::Component::SafePointer<ArrangementViewCore> owner(this);
            auto valid=[owner,id,key,ppq,epoch]
            {
                if (!owner || epoch!=owner->m_groupedAutomationManagerEpoch
                    || !owner->m_engineTrackManager || !owner->m_engineTrackManager->getTrack(id)
                    || !owner->m_automationManager || apexIdForVisibleTarget(id,key)!=ppq) return false;
                auto* mgr=owner->m_automationManager;
                auto* lane=mgr->findLane(id,key);
                return (!lane || (lane->isEnabled() && lane->points.empty()))
                    && !mgr->hasClipRegionsForParameter(id,key);
            };
            if (!valid() || !hasApexAutomationLane(ppq)) continue;
            row->beats=std::make_unique<RecordedAutomationLane>(key,ppq,pencilGrid(id),valid,brush);
            row->beats->panelBackground=true;
            row->plot.addAndMakeVisible(*row->beats);
        }
        stack->body.addAndMakeVisible(*row);
        stack->rows.push_back(std::move(row));
    }
    if (stack->rows.empty()) { layoutLaneStack(false); return; }
    laneStack=std::move(stack);
    if (auto* host=automationHost.getComponent()) host->addAndMakeVisible(*laneStack);
    else addAndMakeVisible(*laneStack);
    layoutLaneStack(true);
    laneStack->toFront(false);
    for (auto& row : laneStack->rows)
        if (row->key==laneStack->active)
            laneStack->viewport.setViewPosition(0,juce::jmax(0,row->getBottom()-laneStack->viewport.getHeight()));
}

void ArrangementViewCore::layoutLaneStack(bool configure)
{
    for (auto& entry : laneControls)
    {
        auto& ctl=*entry.second;
        const auto b=getTrackLaneBounds(entry.first);
        const bool show=!b.isEmpty() && !m_viewOnlyMode;
        ctl.arrow.setVisible(show);
        ctl.target.setVisible(show);
        if (!show) continue;
        const bool expanded=laneStack && laneStack->track==entry.first;
        ctl.arrow.setButtonText(juce::String::charToString(expanded ? 0x25b2 : 0x25bc));
        const int h=juce::jmin(24,b.getHeight());
        const int x=m_viewportScrollX+2;
        ctl.arrow.setBounds(x,b.getY(),30,h);
        ctl.target.setBounds(x+31,b.getY(),90,h);
    }
    if (!laneStack) return;
    auto& stack=*laneStack;
    const auto b=getTrackLaneBounds(stack.track);
    auto* track=m_engineTrackManager ? m_engineTrackManager->getTrack(stack.track) : nullptr;
    stack.setVisible(track && !b.isEmpty() && track->isAutomationVisible() && !m_viewOnlyMode);
    if (!stack.isVisible()) return;
    stack.position();
    if (!configure)
    {
        if (stack.lastScroll!=m_viewportScrollX) stack.timeline();
        return;
    }
    const auto tool=m_toolState.getActiveTool();
    for (const auto& row : stack.rows)
    {
        if (auto* editor=row->samples.get())
        {
            editor->setPointTools(tool==EditorTool::Draw,tool==EditorTool::Eraser);
            editor->setSamplesPerPixel(juce::jmax(1.0,m_engineSampleRate/juce::jmax(1.0,m_zoom.getPixelsPerSecond())));
            editor->setZoomLevel(m_zoom.getPixelsPerSecond());
            editor->setSampleRate(m_engineSampleRate);
            editor->setTempoBpm(m_tempoBpm);
        }
        else if (auto* lane=row->beats.get())
        {
            lane->configure(m_engineSampleRate,m_tempoBpm,m_zoom.getPixelsPerSecond(),
                row->colour,tool==EditorTool::Eraser);
        }
    }
    stack.syncPower();
    stack.timeline();
}

void ArrangementViewCore::showAutomationLane(
    const DAW::TrackID& trackId, const juce::String& parameterId)
{
    const auto apexId = apexIdForVisibleTarget(trackId, parameterId);
    const bool hasApexData = hasApexAutomationLane(apexId);
    const auto* track = m_engineTrackManager ? m_engineTrackManager->getTrack(trackId) : nullptr;
    const bool brush = track && track->isAutomationBrushEnabled();
    bool useComponentLane = true;

    if (m_automationManager != nullptr)
    {
        if (const auto* coreLane = m_automationManager->findLane(trackId, parameterId))
            useComponentLane = coreLane->isEnabled() && !coreLane->points.empty();
        else
            useComponentLane = false;
    }

    configureLaneControls(trackId,parameterId);
    m_recordedLanes.erase(trackId);
    if (hasApexData && !useComponentLane)
    {
        if (auto it = m_automationContainers.find(trackId); it != m_automationContainers.end())
            it->second->removeLane(parameterId);

        // Recorded mixer, send and plug-in targets may exist exclusively
        // in the PPQ store. Opening them must not create a sample lane.
        {
            const auto epoch = m_groupedAutomationManagerEpoch;
            juce::Component::SafePointer<ArrangementViewCore> owner(this);
            auto sameTarget = [owner, epoch, trackId, parameterId, apexId]
            {
                if (!owner || owner->m_groupedAutomationManagerEpoch != epoch
                    || !owner->m_engineTrackManager || !owner->m_engineTrackManager->getTrack(trackId)
                    || apexIdForVisibleTarget(trackId, parameterId) != apexId) return false;
                auto* manager = owner->m_automationManager;
                if (!manager) return false;
                const auto* core = manager->findLane(trackId, parameterId);
                return (!core || (core->isEnabled() && core->points.empty()))
                    && !manager->hasClipRegionsForParameter(trackId, parameterId);
            };
            if (sameTarget())
            {
                auto lane = std::make_unique<RecordedAutomationLane>(parameterId, apexId, pencilGrid(trackId), sameTarget, brush);
                lane->addMouseListener(&m_automationNavigation, false);
                addAndMakeVisible(*lane);
                m_recordedLanes[trackId] = std::move(lane);
            }
        }

        updateAutomationLayout();
        updateClipAutomationDim();
        repaint();
        DBG("[TIMELINE-RECOVERY] showAutomationLane track=" << trackId << " target=" << parameterId << " owner=apex");
        return;
    }

    auto* container = getOrCreateAutomationContainer(trackId);
    if (!container)
        return;

    if (!container->hasLane(parameterId))
        container->addLane(parameterId);

    if (auto* lane = container->getLane(parameterId))
        lane->setTrackBrush(brush);
    container->setLaneVisible(parameterId, true);
    updateAutomationLayout();
        rebuildClipRenderers();
    updateClipAutomationDim();
    repaintAutomationLane(trackId, parameterId);
    DBG("[TIMELINE-RECOVERY] showAutomationLane track=" << trackId << " target=" << parameterId);
}

void ArrangementViewCore::hideAutomationLane(
    const DAW::TrackID& trackId, const juce::String& parameterId)
{
    if (auto ctrl=laneControls.find(trackId); ctrl!=laneControls.end() && ctrl->second->parameter==parameterId)
        removeLaneControls(trackId);
    if (auto lane = m_recordedLanes.find(trackId);
        lane != m_recordedLanes.end() && lane->second->parameter == parameterId)
    {
        m_recordedLanes.erase(lane);
        updateClipAutomationDim();
        repaint();
    }
    auto it = m_automationContainers.find(trackId);
    if (it != m_automationContainers.end())
    {
        it->second->removeLane(parameterId);
        updateAutomationLayout();
        rebuildClipRenderers();
        updateClipAutomationDim();
        repaint();
    }
}

void ArrangementViewCore::clearAutomationLanes(const DAW::TrackID& trackId)
{
    removeLaneControls(trackId);
    if (m_recordedLanes.erase(trackId))
    {
        updateClipAutomationDim();
        repaint();
    }
    auto it = m_automationContainers.find(trackId);
    if (it != m_automationContainers.end())
    {
        it->second->clearAllLanes();
        updateAutomationLayout();
        rebuildClipRenderers();
        updateClipAutomationDim();
        repaint();
    }
}

void ArrangementViewCore::updateAutomationLayout(bool restack)
{
    // Time zoom changes dimensions without changing any child ownership.
    if (restack)
        for (auto& renderer : m_clipRenderers)
            renderer->toBack();

    for (auto& [trackId, container] : m_automationContainers)
    {
        if (container == nullptr)
            continue;

        const auto laneBounds = getTrackLaneBounds(trackId);
        if (laneBounds.isEmpty())
        {
            container->setVisible(false);
            continue;
        }

        if (container->getNumLanes() == 0)
        {
            container->setVisible(false);
            continue;
        }

        // Clip headers are reserved for clip interaction. The automation
        // overlay starts BELOW the header strip so the clip stays grabbable
        // (select, drag, header badges, piano-roll button) while automation
        // lanes are visible — the header is not an automation surface.
        constexpr int kClipHeaderStrip = 16;   // ClipRenderCore::kNameH
        const int headerStrip = juce::jlimit(0, juce::jmax(0, laneBounds.getHeight() - 8),
                                             kClipHeaderStrip);
        const int height = laneBounds.getHeight() - headerStrip;
        const int y = laneBounds.getY() + headerStrip;

        container->setVisible(true);
        container->setBounds(laneBounds.getX(), y, laneBounds.getWidth(), height);
        if (restack)
            container->toFront(false);
        const auto tool = m_toolState.getActiveTool();
        container->setPointTools(tool == EditorTool::Draw, tool == EditorTool::Eraser);
        container->setSamplesPerPixel(juce::jmax(1.0, m_engineSampleRate / juce::jmax(1.0, m_zoom.getPixelsPerSecond())));
        container->setZoomLevel(m_zoom.getPixelsPerSecond());
        container->setSampleRate(m_engineSampleRate);
        container->setTempoBpm(m_tempoBpm);
        container->repaint();

        DBG("[TIMELINE-RECOVERY] automation lane bounds track=" << trackId
            << " y=" << y << " h=" << height);
    }

    for (auto& [trackId, lane] : m_recordedLanes)
    {
        auto* track = m_engineTrackManager ? m_engineTrackManager->getTrack(trackId) : nullptr;
        auto bounds = getTrackLaneBounds(trackId);
        if (!track || bounds.isEmpty() || !track->isAutomationVisible() || track->isAutomationMuted())
        {
            lane->setVisible(false);
            continue;
        }
        bounds.removeFromTop(juce::jlimit(0, 16, bounds.getHeight() - 8));
        lane->configure(m_engineSampleRate, m_tempoBpm, m_zoom.getPixelsPerSecond(),
            getAutomationLaneColour(lane->parameter, track->getColor()), m_toolState.getActiveTool() == EditorTool::Eraser);
        lane->setEditable(!m_viewOnlyMode);
        lane->setBounds(bounds);
        lane->setVisible(true);
        lane->repaint();
    }

    layoutLaneStack(true);
    // Re-front the pinned toolbar/ruler AFTER every container toFront so the
    // Quick New Track button always wins hit-testing in the pinned strip.
    if (restack)
        ensureToolbarZOrder();
}

void ArrangementViewCore::changeListenerCallback(juce::ChangeBroadcaster* source)
{
    juce::ignoreUnused(source);
    for (auto& [trackId, container] : m_automationContainers)
    {
        if (container != nullptr)
        {
            container->invalidateAllCurvePaths();
            container->repaint();
        }
    }
    updateAutomationLayout();
    repaint();
}

int ArrangementViewCore::getInlineExpandedLaneIndex() const noexcept
{
    if (m_inlinePlaylistExtraPixels <= 0 || m_inlinePlaylistTrackId.isEmpty()
        || m_engineTrackManager == nullptr)
        return -1;
    const int index = m_engineTrackManager->getTrackIndex(m_inlinePlaylistTrackId);
    if (index < 0) return -1;
    const int lane = index + (m_engineTrackManager->hasMasterTrack() ? 1 : 0);
    return (size_t)(lane + 1) < m_laneOffsets.size() && m_laneOffsets[(size_t)lane + 1] == m_laneOffsets[(size_t)lane]
        ? -1 : lane;
}

int ArrangementViewCore::getInlinePlaylistExtraForLane(int laneIndex) const noexcept
{
    return laneIndex == getInlineExpandedLaneIndex() ? m_inlinePlaylistExtraPixels : 0;
}

void ArrangementViewCore::buildLaneOffsets(int base, std::vector<int>& offsets) const
{
    offsets.clear();
    if (!m_engineTrackManager || (!m_engineTrackManager->hasMasterTrack() && m_trackHeights.empty() && m_collapsedFolderIds.empty()))
        return;
    const int count = m_engineTrackManager->getNumTracks();
    offsets.reserve((size_t)count + 2);
    offsets.push_back(0);
    auto append = [&](const DAW::Track* track)
    {
        const int height = !track ? base : isTrackHiddenByCollapsedFolder(track) ? 0
            : m_trackHeights.pixels(track->getID(), { base, TimelineZoomController::minTrackHeight,
                                                       TimelineZoomController::maxTrackHeight });
        offsets.push_back(offsets.back() + height);
    };
    if (auto* master = m_engineTrackManager->getMasterTrack())
    {
        // Keep slot zero for all model indices, even with no visible master.
        if (master->isAutomationVisible() || m_inlineMasterVisible) append(master);
        else offsets.push_back(0);
    }
    for (int i = 0; i < count; ++i)
        append(m_engineTrackManager->getTrack(i));
}

void ArrangementViewCore::refreshTrackHeights(bool reset)
{
    if (reset) m_trackHeights.clear();
    buildLaneOffsets(m_zoom.getTrackHeightPx(), m_laneOffsets);
}

void ArrangementViewCore::resizeTrackLanes(const DAW::TrackID& pressed,
    const std::vector<DAW::TrackID>& selection, int travel, bool begin)
{
    if (!m_engineTrackManager || m_applyingZoom || m_drag.active || m_drag.pending) return;
    if (begin)
    {
        m_trackHeights.begin(pressed, selection, [this](const auto&)
        {
            return DAW::TrackSizing<DAW::TrackID>::Size{ m_zoom.getTrackHeightPx(),
                TimelineZoomController::minTrackHeight, TimelineZoomController::maxTrackHeight };
        });
        return;
    }
    if (m_trackHeights.drag(pressed, travel)) presentTrackHeights();
}

void ArrangementViewCore::resetTrackLanes(const DAW::TrackID& pressed,
    const std::vector<DAW::TrackID>& selection)
{
    if (!m_engineTrackManager || m_applyingZoom || m_drag.active || m_drag.pending) return;
    if (m_trackHeights.reset(pressed, selection)) presentTrackHeights();
}

void ArrangementViewCore::presentTrackHeights()
{
    refreshTrackHeights();
    {
        const juce::ScopedValueSetter<bool> transaction(m_applyingZoom, true);
        if (onZoomLayout) onZoomLayout(true);
    }
    m_clipVisibilityGuard = {};
    updateClipRendererVisibility(ClipBoundsUpdate::all);
    updateAutomationLayout(true);
    repaint();
    if (onZoomPresented) onZoomPresented();
}

int ArrangementViewCore::getPhysicalLaneHeight(int index) const noexcept
{
    if (m_laneOffsets.empty()) return m_zoom.getTrackHeightPx();
    return zoomLanes().heightAt(index);
}

int ArrangementViewCore::getLaneTopForIndex(int laneIndex) const noexcept
{
    return zoomLanes().laneTop(laneIndex);
}

int ArrangementViewCore::getLaneIndexForY(int y) const noexcept
{
    return zoomLanes().laneAt(y);
}

void ArrangementViewCore::setInlinePlaylistExpansion(
    const DAW::TrackID& trackId, int extraPixels)
{
    const int clamped = juce::jlimit(0, DAW::TrackPlaylistInlineLayoutCore::maxTakeRows
            * DAW::TrackPlaylistInlineLayoutCore::maxTakeHeight, extraPixels);
    if (m_inlinePlaylistTrackId == trackId && m_inlinePlaylistExtraPixels == clamped)
        return;
    m_inlinePlaylistTrackId = trackId;
    m_inlinePlaylistExtraPixels = clamped;
    if (m_applyingZoom)
        return;
    // Structural UI layout only; clips are never recreated and audio stays on
    // the existing track. This updates renderer Y and automation containers.
    rebuildClipRenderers();
    updateAutomationLayout();
    repaint();
}

int ArrangementViewCore::getYForTrackId(const DAW::TrackID& trackId) const
{
    const auto bounds = getTrackLaneBounds(trackId);
    return bounds.isEmpty() ? -1 : bounds.getY();
}

juce::Rectangle<int> ArrangementViewCore::getTrackLaneBounds(const DAW::TrackID& trackId) const
{
    if (trackId.isEmpty())
        return {};

    // Collapsed folder: children get no lane bounds — automation containers
    // (and any consumer of this helper) hide automatically.
    if (m_engineTrackManager != nullptr)
        if (auto* track = m_engineTrackManager->getTrack(trackId))
            if (isTrackHiddenByCollapsedFolder(track))
                return {};

    int laneIndex = -1;

    if (m_engineTrackManager != nullptr)
    {
        if (m_engineTrackManager->hasMasterTrack())
            if (auto* master = m_engineTrackManager->getMasterTrack())
                if (master->getID() == trackId)
                    laneIndex = 0;

        if (laneIndex < 0)
        {
            const int regularIndex = m_engineTrackManager->getTrackIndex(trackId);
            if (regularIndex >= 0)
                laneIndex = regularIndex + (m_engineTrackManager->hasMasterTrack() ? 1 : 0);
        }
    }

    // Fallback: support "track_N" synthetic IDs used when no engine track manager is wired
    if (laneIndex < 0 && trackId.startsWith("track_"))
    {
        laneIndex = trackId.fromFirstOccurrenceOf("track_", false, false).getIntValue();
    }

    if (laneIndex < 0)
        return {};

    return { 0, getLaneTopForIndex(laneIndex), getWidth(), getPhysicalLaneHeight(laneIndex) };
}

juce::Rectangle<int> ArrangementViewCore::getClipBounds(const juce::Uuid& clipId) const
{
    if (auto* renderer = findClipRendererFor(clipId))
        return renderer->getBounds();
    return {};
}

DAW::TrackID ArrangementViewCore::getTrackAtY(int y) const
{
    if (m_engineTrackManager == nullptr)
        return {};

    const int laneIndex = getLaneIndexForY(y);
    if (laneIndex < 0)
        return {};

    if (m_engineTrackManager->hasMasterTrack())
    {
        if (laneIndex == 0)
            if (auto* master = m_engineTrackManager->getMasterTrack())
                return master->getID();

        if (auto* track = m_engineTrackManager->getTrack(laneIndex - 1))
            return track->getID();
    }
    else if (auto* track = m_engineTrackManager->getTrack(laneIndex))
    {
        return track->getID();
    }

    return {};
}

std::vector<DAW::TrackID> ArrangementViewCore::getVisibleTrackIds() const
{
    std::vector<DAW::TrackID> ids;
    if (m_engineTrackManager == nullptr)
        return ids;

    if (m_engineTrackManager->hasMasterTrack())
        if (auto* master = m_engineTrackManager->getMasterTrack())
            ids.push_back(master->getID());

    for (int i = 0; i < m_engineTrackManager->getNumTracks(); ++i)
        if (auto* track = m_engineTrackManager->getTrack(i))
            if (!isTrackHiddenByCollapsedFolder(track))
                ids.push_back(track->getID());

    return ids;
}

void ArrangementViewCore::setCollapsedFolderIds(const std::unordered_set<DAW::TrackID>& ids)
{
    if (m_collapsedFolderIds == ids)
        return;

    m_collapsedFolderIds = ids;
    refreshTrackHeights();
    rebuildClipRenderers();
    updateAutomationLayout();
    repaint();
}

bool ArrangementViewCore::isTrackHiddenByCollapsedFolder(const DAW::Track* track) const
{
    if (track == nullptr || track->isMaster() || m_collapsedFolderIds.empty())
        return false;

    DAW::TrackID parentId = track->getParentTrackID();
    int depth = 0;
    while (parentId.isNotEmpty() && depth < 32)
    {
        if (m_collapsedFolderIds.count(parentId) > 0)
            return true;

        if (m_engineTrackManager == nullptr)
            break;
        auto* parent = m_engineTrackManager->getTrack(parentId);
        if (parent == nullptr)
            break;
        parentId = parent->getParentTrackID();
        ++depth;
    }
    return false;
}

DAW::TrackID ArrangementViewCore::resolveSelectedTrack() const
{
    for (const auto& id : m_selection.getSelectedIds())
        if (auto* clip = m_clipState.findClip(id))
            if (m_engineTrackManager != nullptr)
            {
                const int masterOffset = m_engineTrackManager->hasMasterTrack() ? 1 : 0;
                if (auto* track = m_engineTrackManager->getTrack(clip->trackIndex - masterOffset))
                    return track->getID();
            }

    return resolveArmedTrack();
}

DAW::TrackID ArrangementViewCore::resolveArmedTrack() const
{
    if (m_engineTrackManager == nullptr)
        return {};

    for (int i = 0; i < m_engineTrackManager->getNumTracks(); ++i)
        if (auto* track = m_engineTrackManager->getTrack(i); track != nullptr && track->isArmed())
            return track->getID();

    return {};
}

void ArrangementViewCore::repaintAutomationLane(const DAW::TrackID& trackId, const juce::String& target)
{
    auto it = m_automationContainers.find(trackId);
    if (it != m_automationContainers.end() && it->second != nullptr)
    {
        if (auto* lane = it->second->getLane(target))
        {
            lane->invalidateCurvePath();
            lane->repaint();
        }
        it->second->invalidateAllCurvePaths();
        it->second->repaint();
    }
}

void ArrangementViewCore::repaintClip(const juce::Uuid& clipId)
{
    if (auto* renderer = findClipRendererFor(clipId))
        renderer->repaint();
}

// ===========================================================================
// Diagnostics / benchmark access
// ===========================================================================
ArrangementViewCore::WaveformReadinessSnapshot
ArrangementViewCore::getVisibleWaveformReadinessForDiagnostics() const
{
    WaveformReadinessSnapshot snap;

    // Determine visible viewport rectangle in arrangement coordinates
    int viewW = getWidth();
    int viewH = getHeight();
    if (auto* viewport = findParentComponentOfClass<juce::Viewport>())
    {
        viewW = juce::jmax(1, viewport->getViewWidth());
        viewH = juce::jmax(1, viewport->getViewHeight());
    }
    const juce::Rectangle<int> visibleRect(m_viewportScrollX, m_viewportScrollY, viewW, viewH);
    snap.viewportWidthPx  = viewW;
    snap.viewportHeightPx = viewH;

    for (const auto& renderer : m_clipRenderers)
    {
        if (renderer == nullptr)
        {
            ++snap.missingRenderer;
            continue;
        }

        // Skip renderers outside the visible viewport
        if (!visibleRect.intersects(renderer->getBounds()))
            continue;

        // Count all renderers intersecting viewport (audio, MIDI, pattern)
        ++snap.totalVisibleRenderers;

        // Check if this is an audio clip (identified by non-empty sourcePath)
        const auto* clip = renderer->getClip();
        if (clip == nullptr || clip->sourcePath.empty())
            continue;

        // Audio clip inside viewport
        ++snap.visibleAudioRenderers;

        // Access waveform cache under its existing lock
        auto& cache = renderer->getWaveformCache();
        {
            juce::ScopedLock sl(cache.getPeaksLock());
            if (cache.isReady())
                ++snap.ready;
            else
                ++snap.notReady;
        }
    }

    return snap;
}

} // namespace ArrangementEditor

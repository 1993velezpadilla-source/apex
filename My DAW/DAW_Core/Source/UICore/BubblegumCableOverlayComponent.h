#pragma once
#include <JuceHeader.h>
#include <optional>
#include "MixerSendDial.h"
#include "SendTouchGesture.h"
#include "../Bubblegum/BubblegumV2System.h"
#include "../Bubblegum/BubblegumAppearanceSettings.h"
#include "../Bubblegum/BubblegumAnchorResolver.h"
#include "../Bubblegum/BubblegumRoutingAdapter_SourceSyncExample.h"
#include "../Bubblegum/BubblegumCableSnapshotBuilder.h"
#include "../BubblegumCable/BubblegumCableOsDragFadeCore.h"
#include "../Bubblegum/BubblegumCableRenderCore.h"
#include "ApexPresentationClock.h"
#include "BubblegumOverlayGeometryObserver.h"

namespace DAW {

class MixerPanel;
class MixerStrip;

/**
 * BubblegumCableOverlayComponent
 *
 * Full-screen transparent overlay that renders Bubblegum liquid routing cables
 * in a zone BELOW the mixer, so cables hang naturally outside the mixer bounds.
 *
 * Lives in MainComponent, outside the viewport clip. Float transforms from
 * each strip put both cable types directly on the painted chassis vertices.
 */
class BubblegumCableOverlayComponent : public juce::Component,
                                       public RoutingGraph::Listener,
                                       public ApexPresentationClock::TickReceiver
{
public:
    static constexpr int kCableZoneH = 120;

    BubblegumCableOverlayComponent()
    {
        setOpaque(false);
        setInterceptsMouseClicks(true, false);  // receive mouseMove for tooltips; hitTest=false blocks no clicks
       #if !JUCE_ANDROID && !JUCE_IOS
        auto& presentationClock = ApexPresentationClock::instance();
        presentationClock.addReceiver(this);
        presentationReceiverRegistered_ = true;
        presentationUpdateActive_ = presentationClock.requestContinuousUpdate(this) != 0;
       #endif
    }

    ~BubblegumCableOverlayComponent() override;

    // Only a real, visible destination owns a dial. Edge sockets navigate.
    struct CableAnchorHit
    {
        TrackID            sourceTrack;
        TrackID            destTrack;
        bool               isSidechain = false;
        bool               isDestination = false;
        juce::Point<float> point;
        juce::Point<float> tip;
        float radius = 0.f, gain = 0.f;
        bool active = false;
        juce::Colour tint { 0xffae6aff };
        bool available = false;
        bool dial() const noexcept { return isDestination && !isSidechain && !available; }
        bool contains(juce::Point<float> p) const noexcept
        {
            if (radius > 0.f)
                return std::abs(p.y - point.y) <= MixerSendDial::Lane::touch
                    && std::abs(p.x - point.x) <= MixerSendDial::Lane::touch;
            return point.getDistanceFrom(p) <= (available ? 20.f : 12.f);
        }
        bool sameRoute(const CableAnchorHit& other) const noexcept
        {
            return sourceTrack == other.sourceTrack && destTrack == other.destTrack
                && isSidechain == other.isSidechain && isDestination == other.isDestination
                && available == other.available;
        }
    };

    bool hitTest(int x, int y) override
    {
       #if JUCE_ANDROID || JUCE_IOS
        if (!isShowing() || !mobileRenderBounds_.contains(x, y)) return false;
       #endif
        if (!snapshotCacheValid_ || !shouldRender()) return false;
        return anchorAt({ (float)x, (float)y }) != nullptr;
    }

    void setSideGeometry(juce::Rectangle<float> frame, bool left, bool right)
    {
        if (frame == routingFrame_ && left == groupedLeft_ && right == groupedRight_) return;
        routingFrame_ = frame;
        groupedLeft_ = left;
        groupedRight_ = right;
        notifyMotionFinished();
    }

    void setDialLane(juce::Rectangle<float> lane)
    {
        if (lane == dialLane_) return;
        dialLane_ = lane;
        finishPress();
        lastTap_.reset();
        hoveredDial_.reset();
        snapshotCacheValid_ = false;
        compositeFrameDirty_ = true;
        repaint();
    }

    /** Called by MainComponent on scroll/mixer-move to synchronise cable anchors
     *  with the latest mixer geometry before the next paint. */
    void notifyMotion()
    {
        lastTap_.reset();
        hoveredDial_.reset();
        finishPress();
        requestTopologyRefresh();
    }

    void notifyMotionFinished()
    {
        lastTap_.reset();
        hoveredDial_.reset();
        finishPress();
       #if JUCE_ANDROID || JUCE_IOS
        if (!isShowing()) return;
       #endif
        forceTopologyRefreshFrames_ = 0;
        snapshotCacheValid_ = false;
        compositeFrameDirty_ = true;
        repaint();
    }

    void requestTopologyRefresh()
    {
       #if JUCE_ANDROID || JUCE_IOS
        if (!isShowing()) return;
       #endif
        lastMixerScreenX_ = std::numeric_limits<int>::min();
        lastMixerScreenY_ = std::numeric_limits<int>::min();
        snapshotCacheValid_  = false;
        compositeFrameDirty_ = true;
        cachedSourceId_.clear();
        forceTopologyRefreshFrames_ = juce::jmax(forceTopologyRefreshFrames_, 8);
       #if JUCE_ANDROID || JUCE_IOS
        repaint(mobileRenderBounds_);
       #else
        repaint();
       #endif
    }

    void setRoutingLane(juce::Rectangle<float> bounds)
    {
        if (routingLane_ == bounds) return;
        routingLane_ = bounds;
        finishPress();
        lastTap_.reset();
        hoveredDial_.reset();
        requestTopologyRefresh();
    }

    void setMobileRenderBounds(juce::Rectangle<int> bounds)
    {
        if (mobileRenderBounds_ == bounds) return;
        const auto old = mobileRenderBounds_;
        mobileRenderBounds_ = bounds;
        if (isShowing()) repaint(old.getUnion(bounds));
        requestTopologyRefresh();
    }

    void onPresentationTick(double deltaSeconds) override;

    void resized() override
    {
        // No detached droplet state in the new pipeline — nothing to purge.
    }

    void visibilityChanged() override { handlePresentationVisibilityChange(); }
    void parentHierarchyChanged() override { handlePresentationVisibilityChange(); }

    void bind(BubblegumV2System* bgV2, MixerPanel* mixer, juce::Viewport* viewport = nullptr);

    /** Detach all non-owning UI/model references before their owners shut down. */
    void unbind() noexcept;

    /** Check if cables should be rendered (panel open OR force-visible). */
    bool shouldRender() const;

    void paint(juce::Graphics& g) override;
    void mouseMove(const juce::MouseEvent& e) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    void mouseExit(const juce::MouseEvent&) override;
    void setCableAccentColour(juce::Colour colour);
    juce::Colour getCableAccentColour() const noexcept { return cableAccentColour_; }
    bubblegum::BubblegumCableStyleSettingsCore::Style getRenderStyle() const { return renderCore_.getStyle(); }
    void setRenderStyle(const bubblegum::BubblegumCableStyleSettingsCore::Style& style) { renderCore_.setStyle(style); compositeFrameDirty_ = true; repaint(); }

    /** Event-driven Mixer/offscreen state refresh callback. */
    std::function<void()> onTick;
    std::function<void()> onDialChanged, onSendCreated;

    void setShowSendBadges(bool show) { showSendBadges_ = show; repaint(); }
    void setShowSidechainBadges(bool show) { showSidechainBadges_ = show; repaint(); }
    void setSidechainCableThickness(float thickness) { sidechainCableThickness_ = thickness; compositeFrameDirty_ = true; repaint(); }

private:
    void handlePresentationVisibilityChange();
    void requestPresentationUpdates();
    void updateMixerStacking();
    BubblegumOverlayGeometryObserver geometryObserver_;

    BubblegumV2System* bgV2_       = nullptr;
    MixerPanel*        mixerPanel_ = nullptr;
    juce::Viewport*    viewport_   = nullptr;
    bool               wasRendering_ = false;
    bool               presentationUpdateActive_ = false;
    bool               presentationReceiverRegistered_ = false;
    juce::Rectangle<int> mobileRenderBounds_;
    juce::Rectangle<float> routingLane_, routingFrame_;
    bool groupedLeft_ = false, groupedRight_ = false;
    std::vector<int> destinationSides_;
    double pulseEpochMs_ = 0.0;
    float pulseSeconds_ = 0.f;
    juce::Rectangle<int> pulseDamage_;
    static bool isEnergized(const bubblegum::CableWorldSnapshot& s) noexcept
    {
        return s.visible && !s.bypassed && s.state == bubblegum::SendVisualState::ExistsActive
             && s.sendLevel01 > 0.f;
    }

    // Last known viewport scroll and Mixer screen position.
    mutable int lastViewportScrollX_ = -1;
    mutable int lastViewportScrollY_ = -1;
    mutable int lastMixerScreenX_    = std::numeric_limits<int>::min();
    mutable int lastMixerScreenY_    = std::numeric_limits<int>::min();

   #if JUCE_ANDROID || JUCE_IOS
    double lastMobilePresentationMs_ = 0.0;
    juce::Rectangle<int> lastMobileDamageBounds_;
    // Keep transparent-overlay invalidations confined to cable pixels, not
    // the entire Pixel Fold screen. The previous region must be repainted
    // too, to erase moved or disconnected cables.
    juce::Rectangle<int> mobileCableDamageBounds() const
    {
        juce::Rectangle<int> damage;
        auto includePoint = [&damage](juce::Point<float> p)
        {
            if (!std::isfinite(p.x) || !std::isfinite(p.y))
                return;
            const auto x = juce::roundToInt(p.x), y = juce::roundToInt(p.y);
            auto rect = juce::Rectangle<int>(x - 26, y - 32, 52, 212);
            damage = damage.isEmpty() ? rect : damage.getUnion(rect);
        };
        for (const auto& s : cachedSnapshots_)
            if (s.visible)
            {
                includePoint(s.endpoints.source);
                includePoint(s.endpoints.destination);
            }
        for (const auto& hit : cableAnchors_)
            if (hit.isSidechain || hit.available)
                includePoint(hit.point);
        return damage.getIntersection(getLocalBounds());
    }
   #endif
    double visualTime_      = 0.0;
    double freezeUntilSec_  = 0.0;
    BubblegumCableOsDragFadeCore osDragFade_;

    // Liquid stream pipeline
    bubblegum::BubblegumAnchorResolver anchorResolver_;
    bubblegum::BubblegumRoutingAdapterSourceSyncExample routingAdapter_;
    bubblegum::BubblegumCableSnapshotBuilder snapshotBuilder_;
    bubblegum::BubblegumCableRenderCore renderCore_;
    float presentationDt_ = 1.0f / 60.0f;
    juce::Colour cableAccentColour_ = BubblegumAppearanceSettings::getDefaultCableAccent();

    int presentationTickCount_ = 0;

    // ── Repaint gate debug counters ────────────────────────────────────────
    mutable int gatedTickCount_  = 0;   // ticks where repaint() was skipped
    mutable int paintedTickCount_ = 0;  // ticks where repaint() was called

public:
    int getGatedTickCount()  const noexcept { return gatedTickCount_;  }
    int getPaintedTickCount() const noexcept { return paintedTickCount_; }

private:

    juce::Image cachedFrame_;  // offscreen render target; allocated once, reused each frame

    std::vector<bubblegum::BubblegumSendRecord> cachedSendRecords_;
    std::vector<bubblegum::CableWorldSnapshot>  cachedSnapshots_;
    std::vector<CableAnchorHit>                 availableSockets_;
    std::vector<CableAnchorHit>                 cableAnchors_; // rebuilt each frame bake

    std::size_t cachedLayoutHash_    = 0;
    std::size_t cachedTopologyHash_  = 0;
    bool        snapshotCacheValid_  = false;
    bool        compositeFrameDirty_ = true;  // true = must re-bake cachedFrame_ this paint
    int         forceTopologyRefreshFrames_ = 0;
    TrackID     cachedSourceId_;

    // Reused per-frame map to avoid heap alloc/dealloc on every paint
    std::unordered_map<DAW::TrackID, MixerStrip*, bubblegum::TrackIdHash> stripByTrackCache_;
    std::unordered_map<DAW::TrackID, int, bubblegum::TrackIdHash>          folderSendCountCache_;
    std::unordered_map<DAW::TrackID, int, bubblegum::TrackIdHash>          folderSidechainCountCache_;
    std::unordered_map<DAW::TrackID, juce::StringArray, bubblegum::TrackIdHash> folderSendNamesCache_;
    std::unordered_map<DAW::TrackID, juce::StringArray, bubblegum::TrackIdHash> folderSidechainNamesCache_;

    // Folder-bus badge hover tooltip
    struct FolderBadge
    {
        juce::Point<float> centre;
        juce::String       label;    // e.g. "3 sends"
        juce::String       tooltip;  // full tooltip text
        float              radius = 10.f;
        int                sendCount = 0;
        int                sidechainCount = 0;
    };
    mutable std::vector<FolderBadge> folderBadges_;
    mutable juce::String             hoveredTooltip_;
    mutable juce::Point<int>         tooltipPos_;

    // Badge visibility settings
    bool showSendBadges_ = true;
    bool showSidechainBadges_ = true;
    float sidechainCableThickness_ = 1.5f;

    juce::Rectangle<float> dialLane_;
    std::optional<CableAnchorHit> pressed_, hoveredDial_, lastTap_;
    SendTouchGesture gesture_;
   #if JUCE_WINDOWS
    std::optional<juce::MouseInputSource> unboundedMouse_;
   #endif
    float initialGain_ = 1.f, sidechainLight_ = 0.f, touchY_ = 0.f;
    bool draggingWetDry_ = false, secondary_ = false;
    using PointerType = juce::MouseInputSource::InputSourceType;
    PointerType lastTapType_ = PointerType::mouse, pressType_ = PointerType::mouse;
    double lastTapMs_ = 0.0;
    const CableAnchorHit* anchorAt(juce::Point<float>) const noexcept;
    void finishPress();
    bool routeValid(const CableAnchorHit&) const;
    void paintTerminals(juce::Graphics&);
    void updateChainLight(double deltaSeconds);

    // ── RoutingGraph::Listener ────────────────────────────────────────────
    void connectionAdded(RoutingConnection* conn) override
    {
        // If the new connection is a Send/Direct and sourceSync doesn't already
        // have a source set, sync it from the connection so paint() doesn't bail
        // early at "sourceId.isEmpty()" — covers full-matrix sends from any track.
        if (conn && bgV2_ && bgV2_->routingGraph)
        {
            const bool isSend   = (conn->type == DAW::ConnectionType::Send
                                    || conn->type == DAW::ConnectionType::PreSend);
            const bool isDirect = (conn->type == DAW::ConnectionType::Direct);
            const bool isSC     = (conn->type == DAW::ConnectionType::Sidechain);
            if ((isSend || isDirect || isSC) && bgV2_->sourceSync.getSourceTrackId().isEmpty())
            {
                if (auto* srcNode = bgV2_->routingGraph->getNode(conn->sourceNodeId))
                    if (srcNode->trackId.isNotEmpty())
                        bgV2_->sourceSync.sync(srcNode->trackId);
            }
        }

        requestTopologyRefresh();
    }
    void connectionRemoved(const RouteID&) override
    {
        requestTopologyRefresh();
    }
    void graphChanged() override
    {
        if (!draggingWetDry_) { requestTopologyRefresh(); return; }
        // A gain write already provides the new value synchronously.
        // Do not schedule a burst of eight extra frames per pointer sample.
        snapshotCacheValid_ = false;
        compositeFrameDirty_ = true;
        if (routingLane_.isEmpty()) repaint();
        else repaint(routingLane_.expanded(70.f).getSmallestIntegerContainer());
    }

    RoutingGraph* listenedRoutingGraph_ = nullptr;
    void attachRoutingGraphListener(RoutingGraph* graph)
    {
        if (listenedRoutingGraph_ == graph) return;
        if (listenedRoutingGraph_) listenedRoutingGraph_->removeListener(this);
        listenedRoutingGraph_ = graph;
        if (listenedRoutingGraph_) listenedRoutingGraph_->addListener(this);
    }

    // ── Honest paint-rate counter: counts real paint() calls per wall-clock second ──
    struct PaintRateMeter
    {
        void tick() noexcept
        {
            const auto now = juce::Time::getMillisecondCounterHiRes();
            ++framesSinceLastSample_;

            if (lastSampleTime_ <= 0.0)
            {
                lastSampleTime_ = now;
                return;
            }

            const double elapsedMs = now - lastSampleTime_;
            if (elapsedMs >= 500.0)
            {
                const double instantFps = (framesSinceLastSample_ * 1000.0) / elapsedMs;
                smoothedFps_ = (smoothedFps_ <= 0.0)
                    ? instantFps
                    : (smoothedFps_ * 0.6 + instantFps * 0.4);
                framesSinceLastSample_ = 0;
                lastSampleTime_ = now;
            }
        }

        double getFps() const noexcept { return smoothedFps_; }

    private:
        double lastSampleTime_      = 0.0;
        int    framesSinceLastSample_ = 0;
        double smoothedFps_         = 0.0;
    };
    mutable PaintRateMeter paintRateMeter_;

    // Callback set by whoever can supply MixerPanel's paint FPS (set in bind())
    std::function<double()> mixerFpsFn_;

    // ── Per-frame timing profiler (always-on, displayed on-screen) ────────
    struct PaintTimingHUD
    {
        // Rolling average over kWindow frames
        static constexpr int kWindow = 60;
        double setupMs[kWindow]  = {};
        double renderMs[kWindow] = {};
        double totalMs[kWindow]  = {};
        double afterBakeMs[kWindow] = {};
        double presentationTickMs[kWindow] = {};
        int    snapCount[kWindow]= {};
        int    cacheHits[kWindow] = {};
        int    cacheMisses[kWindow] = {};
        int    head = 0;
        int    filled = 0;

        double lastTimerCall = 0.0; // set each timerCallback

        void record(double setup, double render, double total, int snaps, int hits, int misses,
                    double afterBake)
        {
            setupMs [head] = setup;
            renderMs[head] = render;
            totalMs [head] = total;
            afterBakeMs[head] = afterBake;
            snapCount[head]= snaps;
            cacheHits[head] = hits;
            cacheMisses[head] = misses;
            head = (head + 1) % kWindow;
            if (filled < kWindow) ++filled;
        }

        void recordPresentationTick(double ms) { presentationTickMs[head] = ms; }

        double avg(const double* arr) const
        {
            if (filled == 0) return 0.0;
            double s = 0;
            for (int i = 0; i < filled; ++i) s += arr[i];
            return s / filled;
        }

        void draw(juce::Graphics& g, juce::Rectangle<int> area,
                  double overlayFps = -1.0, double mixerFps = -1.0) const
        {
            if (filled == 0) return;
            double aSetup  = avg(setupMs);
            double aRender = avg(renderMs);
            double aTotal  = avg(totalMs);
            double aTail   = avg(afterBakeMs);
            double aTick  = avg(presentationTickMs);
            int    aSnaps  = (filled > 0) ? snapCount[(head - 1 + kWindow) % kWindow] : 0;
            int totalHits = 0;
            int totalMisses = 0;
            for (int i = 0; i < filled; ++i)
            {
                totalHits += cacheHits[i];
                totalMisses += cacheMisses[i];
            }

            juce::String txt;
            txt << "=== CABLE PAINT PROFILER ===\n";
            if (overlayFps >= 0.0)
                txt << "Overlay FPS:  " << juce::String(overlayFps, 1) << "\n";
            if (mixerFps >= 0.0)
                txt << "Mixer FPS:    " << juce::String(mixerFps, 1) << "\n";
            txt << "Total paint:  " << juce::String(aTotal,  2) << " ms\n"
                << "  Setup/maps: " << juce::String(aSetup,  2) << " ms\n"
                << "  paintAll:   " << juce::String(aRender, 2) << " ms\n"
                << "  After bake: " << juce::String(aTail, 2) << " ms\n"
                << "Cable cache: " << totalHits << " H / " << totalMisses << " M\n"
                << "Presentation: " << juce::String(aTick,  2) << " ms\n"
                << "Snapshots:    " << aSnaps << "\n"
                << "Budget @60Hz: 16ms";

            auto lines = juce::StringArray::fromLines(txt);
            float lineH = 13.f;
            float boxW  = 190.f;
            float boxH  = (float)lines.size() * lineH + 8.f;
            float bx    = (float)area.getRight()  - boxW - 4.f;
            float by    = (float)area.getBottom() - boxH - 4.f;

            g.setColour(juce::Colours::black.withAlpha(0.78f));
            g.fillRoundedRectangle(bx, by, boxW, boxH, 4.f);
            g.setColour(aTotal > 45.0 ? juce::Colours::red.withAlpha(0.9f)
                      : aTotal > 30.0 ? juce::Colours::yellow.withAlpha(0.9f)
                                      : juce::Colours::lime.withAlpha(0.9f));
            g.drawRoundedRectangle(bx, by, boxW, boxH, 4.f, 1.f);
            g.setFont(juce::Font(juce::Font::getDefaultMonospacedFontName(), 10.f, juce::Font::plain));
            g.setColour(juce::Colours::white.withAlpha(0.9f));
            for (int i = 0; i < lines.size(); ++i)
                g.drawText(lines[i], (int)(bx + 4.f), (int)(by + 4.f + i * lineH),
                           (int)(boxW - 8.f), (int)lineH, juce::Justification::centredLeft, false);
        }
    };
    mutable PaintTimingHUD timingHUD_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(BubblegumCableOverlayComponent)
};

} // namespace DAW

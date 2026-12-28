#include "BubblegumCableOverlayComponent.h"
#include "MixerSendTarget.h"
#include "ApexPointerPolicy.h"
#include "MixerPanel.h"
#include "MixerRoutingArt.h"
#include "GraphicsQuality.h"
#include "MixerOverlayStackingCore.h"
#include "../Bubblegum/BubblegumFolderProjectionCore.h"

#include <unordered_map>

namespace
{
    template <typename T>
    static void hashCombine(std::size_t& seed, const T& value) noexcept
    {
        seed ^= std::hash<T>{}(value) + 0x9e3779b9u + (seed << 6) + (seed >> 2);
    }

    bubblegum::SendId routeIdToSendId(const DAW::RouteID& routeId) noexcept
    {
        return static_cast<bubblegum::SendId>(routeId.hashCode64());
    }

    struct RoutingGraphSendStateAdapter
    {
        explicit RoutingGraphSendStateAdapter(const DAW::RoutingGraph& graphIn) : graph(graphIn) {}

        bool exists(bubblegum::SendId sendId) const noexcept
        {
            return findConnection(sendId) != nullptr;
        }

        bool isActive(bubblegum::SendId sendId) const noexcept
        {
            if (auto* connection = findConnection(sendId))
                return connection->active.load(std::memory_order_relaxed);

            return false;
        }

    private:
        const DAW::RoutingGraph& graph;

        const DAW::RoutingConnection* findConnection(bubblegum::SendId sendId) const noexcept
        {
            for (auto* connection : graph.getAllConnections())
            {
                if (connection == nullptr)
                    continue;
                // Match Send connections and Direct→master connections.
                const bool isSend   = (connection->type == DAW::ConnectionType::Send
                                    || connection->type == DAW::ConnectionType::PreSend);
                const bool isDirect = (connection->type == DAW::ConnectionType::Direct);
                if (!isSend && !isDirect)
                    continue;
                if (routeIdToSendId(connection->id) == sendId)
                    return connection;
            }
            return nullptr;
        }
    };

}

namespace DAW {

void BubblegumCableOverlayComponent::setCableAccentColour(juce::Colour colour)
{
    if (cableAccentColour_ == colour)
        return;

    cableAccentColour_ = colour;

    auto style = DAW::BubblegumAppearanceSettings::makeCableStyleForAccent(colour);
    const auto current = renderCore_.getStyle();
    style.qualityMode                 = current.qualityMode;
    style.performanceSteps            = current.performanceSteps;
    style.cinematicSteps              = current.cinematicSteps;
    style.enableMistPass              = current.enableMistPass;
    style.enableSpecularFlares        = current.enableSpecularFlares;
    style.enableInnerFlowDensityLine  = current.enableInnerFlowDensityLine;
    style.enableUndersideShadowLine   = current.enableUndersideShadowLine;
    style.enableDroplets              = current.enableDroplets;
    style.enableSplashDrips           = current.enableSplashDrips;
    style.enableImpactSplash          = current.enableImpactSplash;
    style.enableOutline               = current.enableOutline;
    style.enableCinematicScatterGlow  = current.enableCinematicScatterGlow;
    style.enableCinematicDepthAura    = current.enableCinematicDepthAura;
    style.enableCinematicMicroSheen   = current.enableCinematicMicroSheen;
    renderCore_.setStyle(style);
    compositeFrameDirty_ = true;
    repaint();
}

BubblegumCableOverlayComponent::~BubblegumCableOverlayComponent()
{
    unbind();
    if (presentationReceiverRegistered_)
        ApexPresentationClock::instance().removeReceiver(this);
}

void BubblegumCableOverlayComponent::unbind() noexcept
{
    finishPress();
    hoveredDial_.reset();
    lastTap_.reset();
    cableAnchors_.clear();
    sidechainLight_ = 0.f;
    if (presentationUpdateActive_)
    {
        ApexPresentationClock::instance().releaseContinuousUpdate(this);
        presentationUpdateActive_ = false;
    }

   #if JUCE_ANDROID || JUCE_IOS
    if (presentationReceiverRegistered_)
    {
        ApexPresentationClock::instance().removeReceiver(this);
        presentationReceiverRegistered_ = false;
    }
   #endif
    geometryObserver_.clear();
    onTick = {};
    onDialChanged = {};
    onLevelChanged = {};
    attachRoutingGraphListener(nullptr);
    bgV2_ = nullptr;
    mixerPanel_ = nullptr;
    viewport_ = nullptr;
    wasRendering_ = false;
    cachedSendRecords_.clear();
    cachedSnapshots_.clear();
   #if JUCE_ANDROID || JUCE_IOS
    lastMobileDamageBounds_ = {};
   #endif
}

void BubblegumCableOverlayComponent::bind(BubblegumV2System* bgV2, MixerPanel* mixer, juce::Viewport* viewport)
{
    finishPress();
    bgV2_        = bgV2;
    mixerPanel_  = mixer;
    viewport_    = viewport;
    lastCablePresentationMs_ = 0.0;
    emptySourcePainted_ = false;
    visualTime_ = 0.0;
    presentationDt_ = 1.0f / 60.0f;
    snapshotCacheValid_ = false;
    cachedSendRecords_.clear();
    cachedSnapshots_.clear();

    // React to actual component moves as well as scrollbar callbacks. A
    // floating window can be resized with no change in its top-left corner.
    geometryObserver_.setCallback([this] {
        updateMixerStacking();
        snapshotCacheValid_ = false;
        compositeFrameDirty_ = true;
        if (wasRendering_ || shouldRender()) repaint();
    });
    geometryObserver_.observe(mixerPanel_, viewport_);

    // Push reduced-motion preference to the sidechain cable animator.
    // Default is false (full animation). To honour the Windows "Show animations
    // in Windows" accessibility toggle, wire setReducedMotion() from your
    // application settings once a DAW-level accessibility preference is added.
    if (bgV2_)
        bgV2_->setReducedMotion(false);
    cachedSourceId_.clear();

    // Listen to topology changes so cables appear immediately on send/sidechain creation.
    attachRoutingGraphListener(bgV2_ ? bgV2_->routingGraph : nullptr);

    // Wire mixer FPS callback so the HUD can display it.
    mixerFpsFn_ = mixer ? [mixer]() { return mixer->getMixerPaintFps(); }
                        : std::function<double()>{};
    requestPresentationUpdates();
}

void BubblegumCableOverlayComponent::updateMixerStacking()
{
    auto* parent = getParentComponent();
    if (parent == nullptr || !isShowing() || !shouldRender()) return;
    auto* layer = static_cast<juce::Component*>(mixerPanel_);
    while (layer != nullptr && layer->getParentComponent() != parent)
        layer = layer->getParentComponent();
    if (layer != nullptr)
        MixerOverlayStackingCore::ensureAbove(*parent, *this, *layer);
}

void BubblegumCableOverlayComponent::requestPresentationUpdates()
{
   #if JUCE_ANDROID || JUCE_IOS
    if (!shouldRender()) return; // No continuous work for the disabled workspace.
   #endif
    if (presentationUpdateActive_) return;
    if (!presentationReceiverRegistered_)
    {
        ApexPresentationClock::instance().addReceiver(this);
        presentationReceiverRegistered_ = true;
    }

    presentationUpdateActive_ =
        ApexPresentationClock::instance().requestContinuousUpdate(this) != 0;
}

void BubblegumCableOverlayComponent::handlePresentationVisibilityChange()
{
    if (isShowing())
    {
        updateMixerStacking();
        requestTopologyRefresh();
        requestPresentationUpdates();
    }
    else
    {
       #if JUCE_ANDROID || JUCE_IOS
        if (presentationUpdateActive_)
        {
            ApexPresentationClock::instance().releaseContinuousUpdate(this);
            presentationUpdateActive_ = false;
        }
        if (presentationReceiverRegistered_)
        {
            ApexPresentationClock::instance().removeReceiver(this);
            presentationReceiverRegistered_ = false;
        }
        if (bgV2_) bgV2_->setSidechainCablesVisible(false);
        cachedSnapshots_.clear();
        lastMobileDamageBounds_ = {};
       #endif
        lastCablePresentationMs_ = 0.0;
        emptySourcePainted_ = false;
        finishPress();
        hoveredDial_.reset();
        lastTap_.reset();
        sidechainLight_ = 0.f;
        cableAnchors_.clear();
        wasRendering_ = false;
        snapshotCacheValid_ = false;
        compositeFrameDirty_ = true;
    }
}

bool BubblegumCableOverlayComponent::shouldRender() const
{
   #if JUCE_ANDROID || JUCE_IOS
    if (!isShowing() || mobileRenderBounds_.isEmpty()) return false;
   #endif
    if (!bgV2_ || !bgV2_->routingGraph || !mixerPanel_)
        return false;

    // Bubblegum overlays belong to the mixer. If the mixer is not actually
    // visible (window closed, not showing on screen), the cables must hide.
    if (!mixerPanel_->isShowing())
        return false;

    return mixerPanel_->areCablesVisible();
}

void BubblegumCableOverlayComponent::onPresentationTick(double deltaSeconds)
{
   #if JUCE_ANDROID || JUCE_IOS
    if (!shouldRender()) return;
   #endif
    const double timerStart = juce::Time::getMillisecondCounterHiRes();

    // Cap animation work only. Direct touch and topology notifications still
    // repaint immediately. High retains the existing mobile / desktop cadence.
    const auto quality = graphics::quality();
   #if JUCE_ANDROID || JUCE_IOS
    const int intervalMs = 1000 / graphics::decorationHz(30);
   #else
    const int intervalMs = quality == graphics::Quality::High ? 0 : 1000 / graphics::visualHz(60);
   #endif
    const double elapsedMs = timerStart - lastCablePresentationMs_;
    if (lastCablePresentationMs_ > 0.0 && elapsedMs < intervalMs)
        return;
    if ((graphics::boost() || quality != graphics::Quality::High) && lastCablePresentationMs_ > 0.0)
        deltaSeconds = elapsedMs * 0.001;
    lastCablePresentationMs_ = timerStart;

    // Keep the desktop layout callback alive even when no cables are shown.
    // A hide transition must still run the normal cleanup and last repaint.
    if (quality != graphics::Quality::High && !wasRendering_ && !pressed_ && !lastTap_
        && !shouldRender())
    {
        if (bgV2_) bgV2_->setSidechainCablesVisible(false);
        if (onTick) onTick();
        return;
    }

    if (viewport_ && bgV2_)
    {
        const int scrollX = viewport_->getViewPositionX();
        const int scrollY = viewport_->getViewPositionY();
        if (scrollX != lastViewportScrollX_ || scrollY != lastViewportScrollY_)
        {
            finishPress();
            lastTap_.reset();
            lastViewportScrollX_ = scrollX;
            lastViewportScrollY_ = scrollY;
            snapshotCacheValid_  = false;
            compositeFrameDirty_ = true;
        }
    }

    if (mixerPanel_)
    {
        const auto mixerScreen = mixerPanel_->localPointToGlobal(juce::Point<int>());
        if (mixerScreen.x != lastMixerScreenX_ || mixerScreen.y != lastMixerScreenY_)
        {
            lastMixerScreenX_ = mixerScreen.x;
            lastMixerScreenY_ = mixerScreen.y;
            snapshotCacheValid_ = false;
            compositeFrameDirty_ = true;
        }
    }

    const double dt = juce::jlimit(0.0, 1.0 / 60.0, deltaSeconds);
    presentationDt_ = (float)dt;

    ++presentationTickCount_;

    osDragFade_.tick(dt);
    osDragFade_.triggerFadeIn();  // always allow fade-in; envelope handles timing

    visualTime_ += dt;
    // Use the accepted frame's monotonic timestamp, independent of phone
    // throttling. Never advance a pulse in paint() or in the audio callback.
    if (pulseEpochMs_ == 0.0) pulseEpochMs_ = timerStart;
    pulseSeconds_ = (float)((timerStart - pulseEpochMs_) * 0.001);

    // Keep the sidechain cable animator in sync with cable visibility so it
    // skips tick() when cables are hidden, honoring the offscreen-stop rule.
    if (bgV2_)
        bgV2_->setSidechainCablesVisible(shouldRender());

    timingHUD_.recordPresentationTick(juce::Time::getMillisecondCounterHiRes() - timerStart);

    if (onTick)
        onTick();

    const bool nowRendering = shouldRender();
    // The pulse sits above the static cable. Erase its last frame once when
    // switching to Low, without invalidating the route or its hit targets.
    const bool enablePulse = quality != graphics::Quality::Low;
    if (pulseEnabled_ && !enablePulse && nowRendering && !pulseDamage_.isEmpty())
        repaint(pulseDamage_);
    pulseEnabled_ = enablePulse;

    if (lastTap_ && (timerStart - lastTapMs_ > 950.0 || !routeValid(*lastTap_)))
    {
        lastTap_.reset();
        repaint();
    }
    if (pressed_ && !routeValid(*pressed_)) finishPress();
    if (pressed_ && snapshotCacheValid_
        && std::none_of(cableAnchors_.begin(), cableAnchors_.end(),
                        [this](const auto& a) { return pressed_->sameRoute(a); }))
        finishPress();
    if (nowRendering && snapshotCacheValid_) updateChainLight(deltaSeconds);
    else if (!nowRendering) sidechainLight_ = 0.f;

    // ── Repaint gate ────────────────────────────────────────────────────────
    // Only call repaint() when there is something visible to paint AND at
    // least one reason to believe the frame will be different from the last.
    //
    // Condition A: overlay is visible and has non-zero size
    const bool visibleAndSized = isVisible() && getWidth() > 0 && getHeight() > 0;

    // Condition B: real work to do
    //   B1. snapshot is stale (topology/layout changed) → must re-bake composite
    //   B2. moving highlights use small independent damage regions
    //   B3. one final repaint when transitioning from rendering→hidden to clear the frame
    // Once an empty selection has been cleared, poll just the source IDs.
    // Keep the snapshot invalid so a new selection wakes the overlay.
    if (quality != graphics::Quality::High && nowRendering && emptySourcePainted_
        && bgV2_->sourceSync.getSourceTrackId().isEmpty()
        && mixerPanel_->getSelectedTrackId().isEmpty())
    {
        wasRendering_ = true;
        return;
    }
    const bool snapshotStale         = nowRendering && !snapshotCacheValid_;
    const bool clearFrame            = (!nowRendering && wasRendering_);
    const bool forceRefresh          = nowRendering && forceTopologyRefreshFrames_ > 0;

    // The blue receiver light is drawn after the static composite.
    if (nowRendering && (!wasRendering_ || snapshotStale))
        updateMixerStacking();
    if (snapshotStale || forceRefresh || (nowRendering && !wasRendering_))
    {
        if (forceRefresh)
        {
            snapshotCacheValid_ = false;
            --forceTopologyRefreshFrames_;
        }
        compositeFrameDirty_ = true;
    }

    if (visibleAndSized && ((nowRendering && compositeFrameDirty_) || clearFrame))
    {
        ++paintedTickCount_;
       #if JUCE_ANDROID || JUCE_IOS
        // Redrawing a full-screen transparent overlay on Android is expensive
        // even when drawing a single cable. Invalidate only cable geometry
        // and its previous location. First frame/topology refresh can still
        // request full bounds so new endpoints are discovered correctly.
        const auto damage = mobileCableDamageBounds();
        const auto combined = lastMobileDamageBounds_.isEmpty()
            ? damage : (damage.isEmpty() ? lastMobileDamageBounds_
                                         : damage.getUnion(lastMobileDamageBounds_));
        lastMobileDamageBounds_ = damage;
        if (!combined.isEmpty())
            repaint(combined);
        else if (clearFrame || snapshotStale || forceRefresh)
            repaint(mobileRenderBounds_);
       #else
        repaint();
       #endif
    }
    else if (visibleAndSized && nowRendering && pulseEnabled_ && !pulseDamage_.isEmpty()
             && !draggingWetDry_ && !bgV2_->sidechainCable.reducedMotion)
    {
        // Only the moving light is transient; don't rebuild the desktop
        // ARGB cache or invalidate the whole arrangement on every frame.
        repaint(pulseDamage_);
    }
    else
    {
        ++gatedTickCount_;
    }

    wasRendering_ = nowRendering;
}

void BubblegumCableOverlayComponent::paint(juce::Graphics& g)
{
   #if JUCE_ANDROID || JUCE_IOS
    if (!shouldRender() || !g.reduceClipRegion(mobileRenderBounds_)) return;
   #endif
    paintRateMeter_.tick();
    const double paintStart = juce::Time::getMillisecondCounterHiRes();

    if (osDragFade_.isFullyHidden())
        return;

    if (!shouldRender())
        return;

    // Apply OS-drag fade opacity envelope
    const float dragOpacity = osDragFade_.getOpacity();
    if (dragOpacity < 1.f)
        g.setOpacity(dragOpacity);

    auto sourceId = bgV2_->sourceSync.getSourceTrackId();
    if (sourceId.isEmpty() && mixerPanel_)
        sourceId = mixerPanel_->getSelectedTrackId();

    emptySourcePainted_ = sourceId.isEmpty();
    if (emptySourcePainted_)
    {
        cableAnchors_.clear();
        folderBadges_.clear();
        cachedSnapshots_.clear();
        cachedSourceId_.clear();
        pulseDamage_ = {};
        snapshotCacheValid_ = false;
        return;
    }

    const auto& strips = mixerPanel_->getStrips();
    // The scrollbar defines space for badges and off-screen links only.
    // The actual connection always comes from the chassis' own local point.
    const bool hasViewport = viewport_ != nullptr && viewport_->isShowing();
    auto* view = hasViewport ? static_cast<juce::Component*>(viewport_) : mixerPanel_;
    const float viewWidth = (float) (hasViewport ? viewport_->getMaximumVisibleWidth() : view->getWidth());
    const float vpLeftX = getLocalPoint(view, juce::Point<float>{}).x;
    const float vpRightX = getLocalPoint(view, juce::Point<float>{ viewWidth, 0.f }).x;
    const bool external = !routingLane_.isEmpty();
    const float laneLimit = juce::jmax(0.f,
        external ? routingLane_.getBottom() - 2.f : (float)getHeight() - 8.f);
    const float routingNodeY = external ? routingLane_.getCentreY() : juce::jmin(laneLimit,
        getLocalPoint(view, juce::Point<float>{ 0.f, (float)view->getHeight() }).y + 3.f);
    const float laneBottomY = external ? laneLimit :
        juce::jmin(laneLimit, routingNodeY + (float)kCableZoneH - 20.f);

    const float channelRightX = mixerPanel_->routingRightEdge(*this, vpLeftX, vpRightX);

    auto sideFor = [&](MixerStrip* strip)
    {
        if (strip->getTrack().isMaster()) return 0;
        const float x = getLocalPoint(strip,strip->getCableTip()).x;
        return x < vpLeftX ? -1 : x >= channelRightX ? 1 : 0;
    };
    const bool sideTabs = !routingFrame_.isEmpty();
    const float lip = external ? juce::jmin(routingFrame_.getBottom(),routingLane_.getY())
                               : routingFrame_.getBottom();
    auto toRoutingNode = [&](MixerStrip* strip, bool source = false)
    {
        const auto tip = getLocalPoint(strip, strip->getCableTip());
        const int side = sideFor(strip);
        if (sideTabs && side != 0)
            return MixerCableGeometry::sideTab(routingFrame_.getX(), routingFrame_.getRight(),
                lip, (float)getWidth(), side, source, side < 0 ? groupedLeft_ : groupedRight_).centre();
        return MixerCableGeometry::endpoint({tip.x,tip.y},vpLeftX,
            strip->getTrack().isMaster() ? vpRightX : channelRightX,routingNodeY);
    };

    const auto* folderCore = mixerPanel_->getFolderBusCore();
    const auto& collapsed  = mixerPanel_->getCollapsedFolderBuses();

    auto& stripByTrack = stripByTrackCache_;
    stripByTrack.clear();
    stripByTrack.reserve((size_t) strips.size());
    for (auto* strip : strips)
        if (strip != nullptr)
            stripByTrack[strip->getTrack().getID()] = strip;

    auto resolveStrip = [&](const TrackID& destId) -> MixerStrip*
    {
        const auto visible = BubblegumFolderProjectionCore::resolveVisibleRepresentative(
            destId, folderCore, collapsed, [&](const TrackID& id) {
                auto it = stripByTrack.find(id);
                return it != stripByTrack.end() && it->second->isVisible();
            });
        auto it = stripByTrack.find(visible);
        return it != stripByTrack.end() ? it->second : nullptr;
    };

    auto* activeStrip = resolveStrip(sourceId);
    const int sourceSide = activeStrip ? sideFor(activeStrip) : 0;
    const int originEdge = sideTabs ? sourceSide : 0;
    std::size_t layoutHash = 0;
    hashCombine(layoutHash,sourceSide);
    hashCombine(layoutHash, routingNodeY);
    hashCombine(layoutHash, laneBottomY);
    for (auto* strip : strips)
    {
        if (strip == nullptr || !strip->isVisible()) continue;
        const auto endpoint = toRoutingNode(strip);
        hashCombine(layoutHash, strip->getTrack().getID().hashCode64());
        hashCombine(layoutHash, endpoint.x);
        hashCombine(layoutHash, endpoint.y);
    }
    for (const auto& folderId : collapsed)
        hashCombine(layoutHash, std::hash<std::int64_t>{}(folderId.hashCode64()));

    std::size_t topologyHash = 0;
    if (bgV2_->routingGraph)
    {
        const auto& connections = bgV2_->routingGraph->getAllConnections();
        hashCombine(topologyHash, std::hash<int>{}(connections.size()));
        for (auto* connection : connections)
        {
            if (connection == nullptr)
                continue;

            hashCombine(topologyHash, std::hash<std::int64_t>{}(connection->id.hashCode64()));
            hashCombine(topologyHash, std::hash<int>{}(static_cast<int>(connection->type)));
            hashCombine(topologyHash, std::hash<bool>{}(connection->active.load(std::memory_order_relaxed)));
            hashCombine(topologyHash, connection->bypassed.load(std::memory_order_relaxed));
            // Only crossing silence changes the static cable and pulse geometry.
            hashCombine(topologyHash, connection->gain.load(std::memory_order_relaxed) > 0.f);
        }
    }

    const bool needsSnapshotRebuild = !snapshotCacheValid_
        || cachedSourceId_ != sourceId
        || cachedLayoutHash_ != layoutHash
        || cachedTopologyHash_ != topologyHash;

    if (needsSnapshotRebuild)
    {
        anchorResolver_.clear();
        for (auto* strip : strips)
        {
            if (strip == nullptr)
                continue;

            const auto anchor = toRoutingNode(strip, strip == activeStrip);
            // A point rectangle preserves the exact float tip through both
            // resolver accessors (centre X and bottom Y).
            anchorResolver_.setTrackBounds(strip->getTrack().getID(),
                                           { anchor.x, anchor.y, 0.f, 0.f });
        }

        cachedSendRecords_ = routingAdapter_.getSendRecords(
            *bgV2_->routingGraph,
            bgV2_->sourceSync,
            mixerPanel_->getSelectedTrackId());

        FORENSIC_LOG("[CABLE OVERLAY REBUILD] source=" << sourceId
            << " graphVersion=" << bgV2_->routingGraph->getGraphVersion()
            << " connections=" << bgV2_->routingGraph->getConnectionCount()
            << " sendRecords=" << (int)cachedSendRecords_.size());

        auto& folderSendCount      = folderSendCountCache_;
        auto& folderSidechainCount = folderSidechainCountCache_;
        auto& folderSendNames      = folderSendNamesCache_;
        auto& folderSidechainNames = folderSidechainNamesCache_;
        folderSendCount.clear();
        folderSidechainCount.clear();
        folderSendNames.clear();
        folderSidechainNames.clear();

        for (auto& record : cachedSendRecords_)
        {
            // A folded source uses the same visible parent as a folded
            // destination. Keep the route's original IDs for interaction.
            if (auto* src = resolveStrip(record.sourceTrackId))
            {
                const auto& id = src->getTrack().getID();
                if (id != record.sourceTrackId && anchorResolver_.hasTrack(id))
                {
                    const auto point = anchorResolver_.getBubblegumSendAnchor(id);
                    anchorResolver_.setTrackBounds(record.sourceTrackId, { point.x, point.y, 0.f, 0.f });
                }
            }
            auto* destStrip = resolveStrip(record.destinationTrackId);
            if (destStrip == nullptr) continue;

            const TrackID redirectedId = destStrip->getTrack().getID();
            if (redirectedId != record.destinationTrackId)
            {
                folderSendCount[redirectedId]++;
                if (auto* origTrack = bgV2_->trackManager ? bgV2_->trackManager->getTrack(record.destinationTrackId) : nullptr)
                    folderSendNames[redirectedId].add(origTrack->getName());

                anchorResolver_.setTrackBounds(
                    record.destinationTrackId,
                    anchorResolver_.hasTrack(redirectedId)
                        ? [&]{ auto a = anchorResolver_.getBubblegumReceiveAnchor(redirectedId);
                               return juce::Rectangle<float>(a.x, a.y, 0.f, 0.f); }()
                        : juce::Rectangle<float>(-10000.f, -10000.f, 1.f, 1.f));
            }
        }

        // Count collapsed-folder sidechain targets from the currently selected source.
        if (bgV2_->routingGraph)
        {
            const auto& allConns = bgV2_->routingGraph->getAllConnections();
            for (auto* conn : allConns)
            {
                if (conn == nullptr || conn->type != ConnectionType::Sidechain)
                    continue;

                auto* srcNode  = bgV2_->routingGraph->getNode(conn->sourceNodeId);
                auto* destNode = bgV2_->routingGraph->getNode(conn->destNodeId);
                if (srcNode == nullptr || destNode == nullptr || srcNode->trackId != sourceId)
                    continue;

                auto* destStrip = resolveStrip(destNode->trackId);
                if (destStrip == nullptr)
                    continue;

                const TrackID redirectedId = destStrip->getTrack().getID();
                if (redirectedId != destNode->trackId)
                {
                    folderSidechainCount[redirectedId]++;
                    if (auto* origTrack = bgV2_->trackManager ? bgV2_->trackManager->getTrack(destNode->trackId) : nullptr)
                        folderSidechainNames[redirectedId].add(origTrack->getName());
                }
            }
        }

        const RoutingGraphSendStateAdapter sendState(*bgV2_->routingGraph);
        cachedSnapshots_ = snapshotBuilder_.build(
            cachedSendRecords_,
            sendState,
            anchorResolver_);

        pulseDamage_ = {};
        destinationSides_.assign(cachedSnapshots_.size(), 0);
        for (size_t i=0; i<cachedSnapshots_.size(); ++i)
        {
            auto& snap = cachedSnapshots_[i];
            auto* dst = resolveStrip(snap.key.destinationTrack);
            if (activeStrip == nullptr || dst == nullptr || dst == activeStrip
                || snap.state == bubblegum::SendVisualState::DoesNotExist
                || MixerCableGeometry::Bundle::outsideTogether(sourceSide,sideFor(dst)))
                snap.visible = false;
            if (snap.visible)
            {
                destinationSides_[i] = sideFor(dst);
                const auto a = toRoutingNode(activeStrip,true);
                const auto b = toRoutingNode(dst,false);
                snap.endpoints = {{a.x,a.y},{b.x,b.y}};
            }
        }
        DAW::TrackID masterId;
        for (auto* strip : strips)
            if (strip && strip->getTrack().isMaster())
                { masterId = strip->getTrack().getID(); break; }

        if (masterId.isNotEmpty())
        {
            for (auto& s : cachedSnapshots_)
            {
                s.isMasterTarget = (s.key.destinationTrack == masterId);
                s.cableType = s.isMasterTarget
                    ? bubblegum::CableType::MasterSend
                    : bubblegum::CableType::NormalSend;

                // Bypassed send connections render as a dim ghost.
                if (bgV2_->routingGraph)
                {
                    for (auto* conn : bgV2_->routingGraph->getAllConnections())
                    {
                        if (conn == nullptr
                            || (conn->type != DAW::ConnectionType::Send
                                && conn->type != DAW::ConnectionType::PreSend
                                && conn->type != DAW::ConnectionType::Direct))
                            continue;
                        auto* srcNode = bgV2_->routingGraph->getNode(conn->sourceNodeId);
                        auto* dstNode = bgV2_->routingGraph->getNode(conn->destNodeId);
                        if (srcNode != nullptr && dstNode != nullptr
                            && srcNode->trackId == s.key.sourceTrack
                            && dstNode->trackId == s.key.destinationTrack
                            && conn->bypassed.load(std::memory_order_relaxed))
                        {
                            s.bypassed = true;
                            break;
                        }
                    }
                }
            }
        }

        // Collapse only the *drawing*. The picker still gets every real
        // target in channel order. A silent route cannot mask a live one.
        MixerCableGeometry::Bundle sends;
        for (size_t i=0; i<cachedSnapshots_.size(); ++i)
        {
            auto& snap = cachedSnapshots_[i];
            const auto side = destinationSides_[i];
            if (!snap.visible || side == 0) continue;
            auto& kept = sends.slot(side);
            if (kept < 0) { kept = (int)i; continue; }
            auto& prior = cachedSnapshots_[(size_t)kept];
            if (isEnergized(snap) && !isEnergized(prior))
            {
                prior.visible = false;
                kept = (int)i;
            }
            else snap.visible = false;
        }
        for (const auto& snap : cachedSnapshots_)
        {
            if (!isEnergized(snap)) continue;
            const auto a = snap.endpoints.source, b = snap.endpoints.destination;
            const float y = juce::jmin(a.y,b.y);
            auto r = juce::Rectangle<float>(juce::jmin(a.x,b.x), y,
                std::abs(b.x-a.x), juce::jmax(0.f,laneBottomY-y))
                .expanded(14.f).getSmallestIntegerContainer().getIntersection(getLocalBounds());
            pulseDamage_ = pulseDamage_.isEmpty() ? r : pulseDamage_.getUnion(r);
        }
        // Reuse eligibility across pulse paints. Never offer a collapsed
        // child's proxy, an offscreen stub or a partially obscured terminal.
        destinationSockets_.clear();
        if (activeStrip && activeStrip->getTrack().getID() == sourceId
            && !activeStrip->getTrack().isMaster())
        {
            for (auto* strip : strips)
            {
                if (!strip || strip == activeStrip || !strip->isShowing() || sideFor(strip) != 0) continue;
                const auto id = strip->getTrack().getID();
                const auto point = getLocalPoint(strip, strip->getCableTip());
                const float right = strip->getTrack().isMaster() ? vpRightX : channelRightX;
                if (point.x < vpLeftX + 12.f || point.x > right - 12.f
                    || folderSendCountCache_.count(id) || folderSidechainCountCache_.count(id)) continue;
                const auto sc = MixerCableGeometry::terminals({point.x,point.y},laneBottomY).sc;
                for (const bool sidechain : {false,true})
                {
                    CableAnchorHit offer;
                    offer.sourceTrack = sourceId;
                    offer.destTrack = id;
                    offer.isDestination = offer.socket = true;
                    offer.isSidechain = sidechain;
                    offer.tip = offer.point = point;
                    if (sidechain)
                    {
                        if (sc.x < vpLeftX+11.f || sc.y < point.y+21.f) continue;
                        offer.point = {sc.x,sc.y};
                        if (auto* edge = bgV2_->sidechainState.getConnection(*bgV2_->routingGraph, sourceId, id))
                        {
                            offer.route = edge->id;
                            offer.active = edge->active.load() && !edge->bypassed.load();
                        }
                    }
                    else
                    {
                        offer.route = bgV2_->levelRoute(sourceId, id);
                        offer.active = bgV2_->isSendActiveFromTo(sourceId, id);
                    }
                    if (offer.route.isNotEmpty() || canAddMixerSend(*bgV2_->routingGraph, sourceId, id, sidechain))
                        destinationSockets_.push_back(offer);
                }
            }
        }
        if (cachedSourceId_ != sourceId) sidechainLight_ = 0.f;
        cachedSourceId_ = sourceId;
        cachedLayoutHash_ = layoutHash;
        cachedTopologyHash_ = topologyHash;
        snapshotCacheValid_ = true;
        compositeFrameDirty_ = true;

        // Prune animator states for sidechain connections that no longer exist
        // in the routing graph, so the state vector doesn't grow indefinitely.
        if (bgV2_->routingGraph)
        {
            juce::StringArray liveIds;
            for (auto* conn : bgV2_->routingGraph->getAllConnections())
                if (conn && conn->type == ConnectionType::Sidechain)
                    liveIds.add(conn->id);
            bgV2_->pruneSidechainCableStates(liveIds);
        }
    }

    // ── Apply per-frame quality mode from the mixer's HD toggle ──────────
    {
        using Style = bubblegum::BubblegumCableStyleSettingsCore::Style;
        const auto& currentStyle = renderCore_.getStyle();
        const auto desired = mixerPanel_->getCableQuality();
        if (currentStyle.qualityMode != desired)
        {
            auto next = currentStyle;
            next.qualityMode = desired;
            renderCore_.setStyle(next);
        }

        // Apply sidechain cable settings from the mixer's settings menu.
        bgV2_->setSidechainCableQuality(mixerPanel_->getSidechainCableQuality());
    }

    const float thickness = renderCore_.getStyle().baseThickness / 5.f;
    const auto tint = [&](const bubblegum::CableWorldSnapshot& snap)
    {
        if (snap.isMasterTarget) return cableAccentColour_;
        return cableAccentColour_ == BubblegumAppearanceSettings::getDefaultCableAccent()
            ? juce::Colour(0xffae6aff) : cableAccentColour_;
    };
    const double setupDone = juce::Time::getMillisecondCounterHiRes();
    double renderDoneMs = setupDone;
    bubblegum::BubblegumCableRenderCore::RenderStats cableRenderStats;

    // ── Composite frame cache ──────────────────────────────────────────────
    // Only re-bake cachedFrame_ when topology/layout changed or sidechain is
    // animating. Static cables with all cache hits blit the previous frame.
   #if !JUCE_ANDROID && !JUCE_IOS
    const int w = getWidth(), h = getHeight();
    const bool frameSizeChanged = !cachedFrame_.isValid()
                                  || cachedFrame_.getWidth() != w
                                  || cachedFrame_.getHeight() != h;
    if (frameSizeChanged)
    {
        cachedFrame_ = juce::Image(juce::Image::ARGB, juce::jmax(1, w), juce::jmax(1, h), true);
        compositeFrameDirty_ = true;
    }
   #endif

   #if JUCE_ANDROID || JUCE_IOS
    // Mobile: the expensive part of the user's 130-310ms paint captures was
    // NOT paintAll (often 0.00ms). Full-screen ARGB cache clear/upload/blit
    // remains outside that profiler counter. Avoid an extra 1536x864 buffer
    // and its full-frame software-to-screen composite for every touch update.
    // Drawing paths directly also avoids copying a transparent entire screen.
    // Repaint with existing real routing snapshots and hit targets each time.
    if (true)
    {
        juce::Graphics& offG = g;
   #else
    if (compositeFrameDirty_)
    {
        cachedFrame_.clear(cachedFrame_.getBounds(), juce::Colours::transparentBlack);
        juce::Graphics offG(cachedFrame_);
   #endif

        // Rebuild the clickable anchor set for this frame's geometry.
        cableAnchors_.clear();

        // Static luminous body and sockets. Composite the moving pulse once
        // after the desktop cache blit or mobile direct paint.
        for (size_t i=0; i<cachedSnapshots_.size(); ++i)
        {
            const auto& s = cachedSnapshots_[i];
            if (s.visible)
                MixerRoutingArt::send(offG, s.endpoints.source, s.endpoints.destination,
                    laneBottomY, tint(s), thickness, isEnergized(s), pulseSeconds_, true, 1.f,
                    originEdge, sideTabs ? destinationSides_[i] : 0, lip);
        }

        // The selected output is a directional marker, never a routing button.
        if (activeStrip && sourceSide == 0 && !activeStrip->getTrack().isMaster())
        {
            CableAnchorHit output;
            output.point = getLocalPoint(activeStrip, activeStrip->getCableTip());
            cableAnchors_.push_back(output);
        }
        for (size_t i=0; i<cachedSnapshots_.size(); ++i)
        {
            const auto& s = cachedSnapshots_[i];
            if (!s.visible) continue;
            CableAnchorHit dstHit;
            dstHit.sourceTrack = s.key.sourceTrack;
            dstHit.destTrack = s.key.destinationTrack;
            dstHit.point = s.endpoints.destination;
            dstHit.isDestination = true;
            dstHit.tip = dstHit.point;
            dstHit.route = bgV2_->levelRoute(dstHit.sourceTrack, dstHit.destTrack);
            dstHit.gain = s.sendLevel01 * 2.f;
            dstHit.tint = tint(s);
            dstHit.active = !s.bypassed && s.state == bubblegum::SendVisualState::ExistsActive;
            // Multiple hidden children may share one folder badge. Never
            // present any one of them as the gain of the parent.
            if (destinationSides_[i] == 0 && stripByTrack.count(dstHit.destTrack) != 0)
                cableAnchors_.push_back(dstHit);
        }

        std::sort(cableAnchors_.begin(), cableAnchors_.end(),
            [](const CableAnchorHit& a, const CableAnchorHit& b)
            {
                if (a.dial() != b.dial()) return a.dial();
                return a.point.x > b.point.x;
            });
        const auto freeLane = external ? dialLane_.getIntersection(routingLane_)
            : juce::Rectangle<float>(vpLeftX, routingNodeY, vpRightX - vpLeftX, laneBottomY - routingNodeY);
        float rightLimit = freeLane.getRight();
        for (auto& a : cableAnchors_)
        {
            if (!a.dial() || a.route.isEmpty()) continue;
            const auto terminals = MixerCableGeometry::terminals({a.tip.x,a.tip.y},laneBottomY);
            const auto p = terminals.wet;
            if (p.x < freeLane.getX()+13.f || p.x > rightLimit-13.f || p.y < a.tip.y+21.f) continue;
            a.point = {p.x,p.y};
            a.radius = p.y > terminals.sc.y ? 15.f : 12.f;
            rightLimit = p.x - 14.f;
            // One hardwired stem between the real jack and its local trim.
            offG.setColour(juce::Colour(0xd00a0816));
            offG.drawLine(a.tip.x, a.tip.y + 4.f, a.point.x, a.point.y, 3.6f);
            const auto stem = a.tint == juce::Colour(0xffae6aff) ? juce::Colour(0xffd3abff)
                : a.tint.interpolatedWith(juce::Colours::white,.34f);
            offG.setColour(a.active ? stem : juce::Colour(0xff777089));
            offG.drawLine(a.tip.x, a.tip.y + 4.f, a.point.x, a.point.y, 1.35f);
        }

        // ── Sidechain cables ──────────────────────────────────────────────────
        // The legacy cable path reads the live RoutingGraph on every baked
        // frame. This deliberately keeps Send and Sidechain presentation in
        // the same proven 60 Hz update loop.
        if (bgV2_->routingGraph)
        {
            MixerCableGeometry::Bundle chains;
            for (auto* conn : bgV2_->routingGraph->getAllConnections())
            {
                if (!conn || conn->type != ConnectionType::Sidechain) continue;

                auto* srcNode  = bgV2_->routingGraph->getNode(conn->sourceNodeId);
                auto* destNode = bgV2_->routingGraph->getNode(conn->destNodeId);
                if (!srcNode || !destNode) continue;

                // Only draw this cable when its source track is the active/selected source.
                if (srcNode->trackId != sourceId) continue;

                auto* srcStrip = resolveStrip(srcNode->trackId);
                auto* destStrip = resolveStrip(destNode->trackId);
                if (!srcStrip || !destStrip || srcStrip == destStrip
                    || MixerCableGeometry::Bundle::outsideTogether(sourceSide,sideFor(destStrip))) continue;

                const bool isActive = conn->active.load(std::memory_order_relaxed)
                                   && !conn->bypassed.load(std::memory_order_relaxed);

                // Read the precise same anchors as Send, including folded
                // destinations, pinned Master and the off-screen fallback.
                const auto from = toRoutingNode(srcStrip,true);
                auto to = toRoutingNode(destStrip,false);
                const auto targetSide = sideFor(destStrip);
                if (targetSide == 0 && stripByTrack.count(destNode->trackId))
                {
                    const auto sc = MixerCableGeometry::terminals({to.x,to.y},laneBottomY).sc;
                    if (sc.y >= to.y + 21.f) to = sc;
                }
                if (targetSide != 0)
                {
                    auto& state = chains.slot(targetSide);
                    state = juce::jmax(state, isActive ? 1 : 0);
                }
                else
                {
                    MixerRoutingArt::chain(offG, {from.x,from.y}, {to.x,to.y},
                        laneBottomY, sidechainCableThickness_/1.5f, isActive, 1.f, originEdge, 0, lip);
                }

            }
            // The representative has no gesture target. Navigation belongs
            // entirely to the tab component, even with multiple hidden sends.
            for (int side : {-1,1})
            {
                const int state = chains.slot(side);
                if (state < 0 || !activeStrip) continue;
                const auto from = toRoutingNode(activeStrip,true);
                const auto to = sideTabs ? MixerCableGeometry::sideTab(routingFrame_.getX(),
                    routingFrame_.getRight(),lip,(float)getWidth(),side,false,false).centre()
                    : MixerCableGeometry::endpoint({side < 0 ? vpLeftX-1.f : channelRightX+1.f, routingNodeY},
                        vpLeftX,channelRightX,routingNodeY);
                MixerRoutingArt::chain(offG,{from.x,from.y},{to.x,to.y},laneBottomY,
                    sidechainCableThickness_/1.5f,state > 0,1.f,originEdge,sideTabs ? side : 0,lip);
            }
        }

        cableAnchors_.insert(cableAnchors_.end(), destinationSockets_.begin(), destinationSockets_.end());

        // ── Folder badges ─────────────────────────────────────────────────────
        folderBadges_.clear();
        auto& folderSendCount      = folderSendCountCache_;
        auto& folderSidechainCount = folderSidechainCountCache_;
        auto& folderSendNames      = folderSendNamesCache_;
        auto& folderSidechainNames = folderSidechainNamesCache_;

        std::unordered_set<TrackID, bubblegum::TrackIdHash> folderBadgeIds;
        for (const auto& kv : folderSendCount)      folderBadgeIds.insert(kv.first);
        for (const auto& kv : folderSidechainCount) folderBadgeIds.insert(kv.first);

        for (const auto& folderId : folderBadgeIds)
        {
            const int sendCount  = folderSendCount.count(folderId)      ? folderSendCount[folderId]      : 0;
            const int scCount    = folderSidechainCount.count(folderId) ? folderSidechainCount[folderId] : 0;
            const int badgeCount = sendCount + scCount;
            if (badgeCount <= 0) continue;

            auto stripIt = stripByTrackCache_.find(folderId);
            if (stripIt == stripByTrackCache_.end() || stripIt->second == nullptr) continue;

            if (sideFor(stripIt->second) != 0) continue;
            const auto anchorLocal = anchorResolver_.getBubblegumReceiveAnchor(folderId);

            constexpr float kBadgeR       = 9.f;
            constexpr float kBadgeXOffset = 26.f;
            juce::Point<float> sendBadgeCentre { anchorLocal.x + kBadgeXOffset, routingNodeY };
            juce::Point<float> scBadgeCentre   { anchorLocal.x - kBadgeXOffset, routingNodeY };
            juce::Point<float> badgeCentre = (sendCount > 0 && scCount > 0)
                ? juce::Point<float>(anchorLocal.x, routingNodeY)
                : (sendCount > 0 ? sendBadgeCentre : scBadgeCentre);

            if (sendCount > 0 && showSendBadges_)
            {
                offG.setColour(juce::Colour(0xFFFF4FA3).withAlpha(0.18f));
                offG.fillEllipse(sendBadgeCentre.x - kBadgeR * 1.6f, sendBadgeCentre.y - kBadgeR * 1.6f, kBadgeR * 3.2f, kBadgeR * 3.2f);
                juce::ColourGradient bg2(juce::Colour(0xFFFF4FA3), sendBadgeCentre.x, sendBadgeCentre.y - kBadgeR,
                                         juce::Colour(0xFFC44E88), sendBadgeCentre.x, sendBadgeCentre.y + kBadgeR, false);
                offG.setGradientFill(bg2);
                offG.fillEllipse(sendBadgeCentre.x - kBadgeR, sendBadgeCentre.y - kBadgeR, kBadgeR * 2.f, kBadgeR * 2.f);
                offG.setColour(juce::Colours::white);
                offG.setFont(juce::Font(9.f, juce::Font::bold));
                offG.drawText(juce::String(sendCount),
                    juce::Rectangle<float>(sendBadgeCentre.x - kBadgeR, sendBadgeCentre.y - kBadgeR, kBadgeR * 2.f, kBadgeR * 2.f),
                    juce::Justification::centred, false);
            }

            if (scCount > 0 && showSidechainBadges_)
            {
                juce::Path diamond;
                const float r = kBadgeR;
                diamond.startNewSubPath(scBadgeCentre.x,     scBadgeCentre.y - r);
                diamond.lineTo         (scBadgeCentre.x + r, scBadgeCentre.y);
                diamond.lineTo         (scBadgeCentre.x,     scBadgeCentre.y + r);
                diamond.lineTo         (scBadgeCentre.x - r, scBadgeCentre.y);
                diamond.closeSubPath();
                offG.setColour(juce::Colour(0xFF3A7BD5).withAlpha(0.20f));
                offG.fillPath(diamond);
                offG.setColour(juce::Colour(0xFF3A7BD5));
                offG.fillPath(diamond);
                offG.setColour(juce::Colours::white);
                offG.setFont(juce::Font(9.f, juce::Font::bold));
                offG.drawText(juce::String(scCount),
                    juce::Rectangle<float>(scBadgeCentre.x - kBadgeR, scBadgeCentre.y - kBadgeR, kBadgeR * 2.f, kBadgeR * 2.f),
                    juce::Justification::centred, false);
            }

            juce::String folderName;
            if (bgV2_->trackManager != nullptr)
                if (auto* ft = bgV2_->trackManager->getTrack(folderId))
                    folderName = ft->getName();

            juce::String tip = folderName.isNotEmpty() ? folderName : juce::String("Folder");
            tip += "\n" + juce::String(sendCount) + (sendCount == 1 ? " send" : " sends")
                 + ", " + juce::String(scCount)   + (scCount   == 1 ? " sidechain" : " sidechains");

            auto appendNames = [&](const juce::StringArray& names, const char* header)
            {
                if (names.size() > 0)
                {
                    tip += juce::String("\n\n") + header;
                    for (int i = 0; i < names.size() && i < 5; ++i)
                        tip += "\n  \xE2\x80\xA2 " + names[i];
                    if (names.size() > 5) tip += "\n  ...";
                }
            };
            appendNames(folderSendNames[folderId],      "Sends:");
            appendNames(folderSidechainNames[folderId], "Sidechains:");

            FolderBadge badge;
            badge.centre        = badgeCentre;
            badge.label         = juce::String(badgeCount);
            badge.tooltip       = tip;
            badge.radius        = (sendCount > 0 && scCount > 0) ? (kBadgeR + 10.f) : kBadgeR;
            badge.sendCount     = sendCount;
            badge.sidechainCount = scCount;
            folderBadges_.push_back(badge);
        }

        renderDoneMs = juce::Time::getMillisecondCounterHiRes();
        compositeFrameDirty_ = false;
    } // compositeFrameDirty_ block ends — offG is destroyed here

    const double paintAfterBakeStartMs = juce::Time::getMillisecondCounterHiRes();

    // ── Wet/dry anchor adjustment feedback ─────────────────────────────────
    // While the user drags a destination anchor (the send-level knob), dim
    // the cables so the value being adjusted reads clearly, and draw a
    // bright ring + enlarged live label on the active anchor. The cached
    // frame must be blitted ONCE at reduced opacity — blitting the same
    // frame a second time at 45% over itself re-composites to full opacity
    // and the transparency effect silently disappears.
   #if !JUCE_ANDROID && !JUCE_IOS
    if (draggingWetDry_)
        g.setOpacity(0.45f);
    g.drawImageAt(cachedFrame_, 0, 0);
    g.setOpacity(1.0f);
   #endif

    if (pulseEnabled_ && graphics::quality() != graphics::Quality::Low
        && !draggingWetDry_ && !bgV2_->sidechainCable.reducedMotion)
        for (size_t i=0; i<cachedSnapshots_.size(); ++i)
        {
            const auto& s = cachedSnapshots_[i];
            if (isEnergized(s))
                MixerRoutingArt::sendPulse(g, s.endpoints.source, s.endpoints.destination,
                    laneBottomY, tint(s), thickness, pulseSeconds_, dragOpacity,
                    originEdge,sideTabs ? destinationSides_[i] : 0,lip);
        }

    paintTerminals(g);

    // ── Tooltip overlay ───────────────────────────────────────────────────
    if (hoveredTooltip_.isNotEmpty())
    {
        const int pad = 6;
        juce::Font tipFont(11.f);
        auto lines = juce::StringArray::fromLines(hoveredTooltip_);
        int maxW = 0;
        for (auto& l : lines)
            maxW = juce::jmax(maxW, (int)std::ceil(tipFont.getStringWidthFloat(l)));
        int tipW = maxW + pad * 2;
        int tipH = lines.size() * 14 + pad * 2;

        int tx = juce::jlimit(2, getWidth()  - tipW - 2, tooltipPos_.x + 14);
        int ty = juce::jlimit(2, getHeight() - tipH - 2, tooltipPos_.y - tipH - 6);

        auto tipR = juce::Rectangle<float>((float)tx, (float)ty, (float)tipW, (float)tipH);
        g.setColour(juce::Colour(0xF0101018));
        g.fillRoundedRectangle(tipR, 5.f);
        g.setColour(juce::Colour(0x60FF4FA3));
        g.drawRoundedRectangle(tipR, 5.f, 0.8f);
        g.setColour(juce::Colours::white.withAlpha(0.92f));
        g.setFont(tipFont);
        for (int i = 0; i < lines.size(); ++i)
            g.drawText(lines[i], tx + pad, ty + pad + i * 14, tipW - pad * 2, 14,
                       juce::Justification::centredLeft, false);
    }

   #if JUCE_DEBUG
    // ── Timing profiler HUD (Debug only) ──────────────────────────────────
    {
        const double paintEnd = juce::Time::getMillisecondCounterHiRes();
        timingHUD_.record(
            setupDone  - paintStart,   // setup ms
            renderDoneMs - setupDone,  // paintAll ms
            paintEnd   - paintStart,   // total paint ms
            (int)cachedSnapshots_.size(),
            cableRenderStats.cacheHits,
            cableRenderStats.cacheMisses,
            paintEnd - paintAfterBakeStartMs);
        const double mixerFps = mixerFpsFn_ ? mixerFpsFn_() : -1.0;
        timingHUD_.draw(g, getLocalBounds(), paintRateMeter_.getFps(), mixerFps);
    }
   #endif
}

void BubblegumCableOverlayComponent::mouseMove(const juce::MouseEvent& e)
{
    const auto* a = anchorAt(e.position);
    if (a && (a->dial() || a->socket))
    {
        if (!hoveredDial_ || !hoveredDial_->sameRoute(*a))
        {
            hoveredDial_ = *a;
            repaint();
        }
    }
    else if (hoveredDial_)
    {
        hoveredDial_.reset();
        repaint();
    }
    juce::String newTip;
    if (a && a->socket)
        newTip = juce::String(a->route.isEmpty() ? "Add " : "Remove ") + (a->isSidechain ? "sidechain" : "send");
    juce::Point<int> newPos = e.getPosition();

    for (const auto& badge : folderBadges_)
    {
        if (badge.centre.getDistanceFrom(e.position.toFloat()) <= badge.radius + 4.f)
        {
            newTip = badge.tooltip;
            break;
        }
    }

    if (newTip != hoveredTooltip_)
    {
        hoveredTooltip_ = newTip;
        tooltipPos_     = newPos;
        repaint();
    }
    else if (hoveredTooltip_.isNotEmpty() && newPos != tooltipPos_)
    {
        tooltipPos_ = newPos;
        repaint();
    }
}

void BubblegumCableOverlayComponent::mouseExit(const juce::MouseEvent&)
{
    if (hoveredDial_ || hoveredTooltip_.isNotEmpty())
    {
        hoveredDial_.reset();
        hoveredTooltip_.clear();
        repaint();
    }
}

void BubblegumCableOverlayComponent::updateChainLight(double deltaSeconds)
{
    if (!bgV2_ || !bgV2_->trackManager) return;
    const auto lit = [](const CableAnchorHit& a)
    {
        return a.isSidechain && a.isDestination && a.active;
    };
    if (std::none_of(cableAnchors_.begin(), cableAnchors_.end(), lit))
    {
        sidechainLight_ = 0.f;
        return;
    }

    // Source meter activity is a visual cue, not a measurement of the
    // receiving compressor's gain reduction. Never access the audio buffers.
    float peak = 0.f;
    if (!bgV2_->sidechainCable.reducedMotion)
        if (auto* track = bgV2_->trackManager->getTrack(cachedSourceId_))
            peak = juce::jmax(track->getPeakLevelLeft(), track->getPeakLevelRight());
    const float target = peak > .001f ? std::sqrt(juce::jmin(1.f, peak * 2.f)) : 0.f;
    float next = juce::jmax(target, sidechainLight_ * std::exp(-9.f * (float)deltaSeconds));
    if (next < .01f || bgV2_->sidechainCable.reducedMotion) next = 0.f;
    if (std::abs(next - sidechainLight_) < .005f) return;
    sidechainLight_ = next;
    for (const auto& a : cableAnchors_)
        if (lit(a))
            repaint(juce::roundToInt(a.point.x)-15, juce::roundToInt(a.point.y)-15, 30, 30);
}

void BubblegumCableOverlayComponent::paintTerminals(juce::Graphics& g)
{
    const auto area = routingLane_.isEmpty() ? getLocalBounds().toFloat() : dialLane_;
    const CableAnchorHit* focus = nullptr;
    const auto readout = [&](const CableAnchorHit& a, bool highlight)
    {
        const float gain = a.gain;
        const float db = MixerSendDial::decibels(gain);
        const auto percent = juce::String(100.f * gain, 1) + "%";
        const auto volume = gain <= 0.f ? juce::String::fromUTF8("-\xe2\x88\x9e dB")
            : (db > 0.f ? juce::String("+") : juce::String()) + juce::String(db, 1) + " dB";
        const float w = highlight ? 126.f : 98.f;
        const float h = highlight ? 22.f : 16.f;
        const float y = a.point.y + a.radius + (highlight ? 7.f : 3.f);
        auto rect = juce::Rectangle<float>(a.point.x - .5f*w, y, w, h);
        if (!highlight)
        {
            if (a.radius == 0.f || !area.contains(rect)) return;
            for (const auto& b : cableAnchors_)
                if (&a != &b && b.dial() && std::abs(a.point.x-b.point.x) < w + 2.f)
                    return;
        }
        else
        {
            const auto limits = routingLane_.isEmpty() ? getLocalBounds().toFloat() : routingLane_;
            if (rect.getBottom() > limits.getBottom())
                rect.setY(a.tip.y - h - 10.f);
            rect = rect.constrainedWithin(getLocalBounds().toFloat().reduced(1.f));
        }
        g.setColour(juce::Colour(0xf10f0c20));
        g.fillRoundedRectangle(rect, 5.f);
        const auto violet = a.tint == juce::Colour(0xffae6aff);
        const auto edge = violet ? juce::Colour(highlight ? 0xffc498ff : 0x86624d89)
            : a.tint.interpolatedWith(juce::Colours::white,.22f).withAlpha(highlight ? 1.f : .58f);
        g.setColour(a.active ? edge : juce::Colour(0x86777089));
        g.drawRoundedRectangle(rect, 5.f, .9f);
        g.setFont(juce::Font(highlight ? 12.f : 9.f, juce::Font::bold));
        const auto left = rect.removeFromLeft(w * .49f);
        g.setColour(juce::Colour(a.active ? 0xfff6f3ff : 0xffb1aec3));
        g.drawText(percent, left, juce::Justification::centred, false);
        g.setColour(juce::Colour(0x88665386));
        g.drawVerticalLine(juce::roundToInt(rect.getX()), rect.getY()+4.f, rect.getBottom()-4.f);
        const auto valueTint = violet ? juce::Colour(0xffd7b6ff)
            : a.tint.interpolatedWith(juce::Colours::white,.55f);
        g.setColour(a.active ? valueTint : juce::Colour(0xffb1aec3));
        g.drawText(volume, rect, juce::Justification::centred, false);
    };

    for (const auto& a : cableAnchors_)
    {
        if (!a.isDestination)
        {
            MixerRoutingArt::outputSocket(g, a.point);
            continue;
        }
        if (a.socket)
        {
            const auto& hover = pressed_ ? pressed_ : hoveredDial_;
            const bool pulse = a.isSidechain && a.active && !bgV2_->sidechainCable.reducedMotion;
            MixerRoutingArt::destinationSocket(g, a.point, a.isSidechain, a.route.isNotEmpty(), a.active,
                hover && hover->sameRoute(a), pulse ? sidechainLight_ : 0.f, cableAccentColour_);
            continue;
        }
        if (a.radius <= 0.f) continue;
        const auto& selected = pressed_ ? pressed_ : hoveredDial_;
        const bool highlight = selected ? selected->sameRoute(a)
            : (lastTapType_ != PointerType::mouse && lastTap_ && lastTap_->sameRoute(a));
        if (a.radius > 0.f)
            MixerRoutingArt::sendDial(g, a.point, a.radius + (highlight ? 2.f : 0.f),
                                      a.gain, !a.active, highlight, a.tint);
        if (highlight) focus = &a;
        else if (a.radius > 0.f && area.getHeight() >= 54.f) readout(a, false);
    }
    if (focus) readout(*focus, true);
}

const BubblegumCableOverlayComponent::CableAnchorHit*
BubblegumCableOverlayComponent::anchorAt(juce::Point<float> position) const noexcept
{
    const CableAnchorHit* hit = nullptr;
    for (const auto& a : cableAnchors_)
    {
        if (!a.contains(position)) continue;
        // Nearest centre owns the touch halo. Only destinations participate.
        if (!hit || a.point.getDistanceFrom(position) < hit->point.getDistanceFrom(position))
            hit = &a;
    }
    return hit;
}

bool BubblegumCableOverlayComponent::routeValid(const CableAnchorHit& a) const
{
    if (!shouldRender()) return false;
    auto source = bgV2_->sourceSync.getSourceTrackId();
    if (source.isEmpty()) source = mixerPanel_->getSelectedTrackId();
    if (!a.isDestination || source != a.sourceTrack || source == a.destTrack) return false;
    if (a.route.isEmpty())
        return a.socket && snapshotCacheValid_
            && canAddMixerSend(*bgV2_->routingGraph, source, a.destTrack, a.isSidechain);
    if (!a.isSidechain) return bgV2_->levelRoute(source, a.destTrack) == a.route;
    const auto* edge = bgV2_->sidechainState.getConnection(*bgV2_->routingGraph, source, a.destTrack);
    return edge && edge->id == a.route;
}

void BubblegumCableOverlayComponent::sendGainChanged(const TrackID& source, const TrackID& target,
                                                       const RouteID& route, float gain)
{
    // Update both the current hit list and its source for the next composite
    // bake. Gain must not invalidate the hit map mid-gesture or re-layout rows.
    if (source == cachedSourceId_)
    {
        for (auto& snap : cachedSnapshots_)
            if (snap.key.destinationTrack == target && snap.key.sendId == routeIdToSendId(route))
            {
                // Crossing silence changes the pulse along the whole cable.
                if ((snap.sendLevel01 > 0.f) != (gain > 0.f))
                    repaint();
                snap.sendLevel01 = gain * .5f;
            }
        for (auto& a : cableAnchors_)
            if (a.dial() && a.route == route)
            {
                a.gain = gain;
                repaint(juce::roundToInt(a.point.x) - 76, juce::roundToInt(a.point.y) - 104, 152, 176);
            }
    }
    if (onLevelChanged) onLevelChanged(source, target);
}

void BubblegumCableOverlayComponent::finishPress()
{
    const auto owner = std::exchange(editOwner_, juce::uint64{});
    const bool hadPress = pressed_.has_value();
    pressed_.reset();
    gesture_ = {};
    secondary_ = draggingWetDry_ = false;
    if (hadPress) repaint();
   #if JUCE_WINDOWS
    if (owner && unboundedMouse_)
    {
        unboundedMouse_->enableUnboundedMouseMovement(false);
        unboundedMouse_.reset();
    }
   #endif
    if (owner && bgV2_) bgV2_->endLevelEdit(owner, "Adjust Send Level");
}

void BubblegumCableOverlayComponent::mouseDown(const juce::MouseEvent& e)
{
    if (pressed_)
    {
        finishPress();
        lastTap_.reset();
        return;
    }
    const auto* hit = anchorAt(e.position);
    if (!hit || !routeValid(*hit)) return;
    const auto pos = e.getScreenPosition();
    pressType_ = e.source.getType();
    secondary_ = e.mods.isPopupMenu();
    gesture_.begin(e.source.getIndex(), pos.x, pos.y, hit->dial() && !secondary_, ApexPointerPolicy::isDirect(e));
    pressed_ = *hit;
    touchY_ = e.position.y;
    if (hit->dial())
        initialGain_ = bgV2_->getSendLevelFromTo(hit->sourceTrack, hit->destTrack);
    repaint();
}

void BubblegumCableOverlayComponent::mouseDrag(const juce::MouseEvent& e)
{
    const auto pos = e.getScreenPosition();
    if (!pressed_ || pressType_ != e.source.getType()
        || !gesture_.owns(e.source.getIndex(), ApexPointerPolicy::isDirect(e))
        || !gesture_.move(e.source.getIndex(), pos.x, pos.y)) return;
    if (gesture_.moved()) lastTap_.reset();
    if (!gesture_.adjusting()) return;
    const auto a = *pressed_;
    if (!routeValid(a)) { finishPress(); return; }
    const auto up = -(float)gesture_.deltaY(pos.y);
    const auto gain = ApexPointerPolicy::isDirect(e)
        ? MixerSendDial::touchGain(initialGain_, up, touchY_, (float)getHeight() - touchY_)
        : MixerSendDial::gainAfterDrag(initialGain_, up);
    if (bgV2_->getSendLevelFromTo(a.sourceTrack, a.destTrack) == gain) return;
    if (!draggingWetDry_)
    {
        editOwner_ = bgV2_->beginLevelEdit(a.sourceTrack, a.destTrack, a.route);
        if (!editOwner_) { finishPress(); return; }
        draggingWetDry_ = true;
        repaint();
       #if JUCE_WINDOWS
        if (e.source.isMouse())
        {
            unboundedMouse_.emplace(e.source);
            unboundedMouse_->enableUnboundedMouseMovement(true);
        }
       #endif
    }
    if (!bgV2_->moveLevelEdit(editOwner_, gain)) finishPress();
}

void BubblegumCableOverlayComponent::mouseUp(const juce::MouseEvent& e)
{
    if (!pressed_ || pressType_ != e.source.getType()
        || !gesture_.owns(e.source.getIndex(), ApexPointerPolicy::isDirect(e))) return;
    const auto a = *pressed_;
    const auto pos = e.getScreenPosition();
    const auto release = gesture_.release(e.source.getIndex(), pos.x, pos.y);
    const auto* hit = snapshotCacheValid_ ? anchorAt(e.position) : nullptr;
    const bool tap = gesture_.mayActivate(release, e.mouseWasDraggedSinceMouseDown())
                  && hit && a.sameRoute(*hit) && (!a.socket
                      || (a.point.getDistanceFrom(hit->point) <= 3.f && e.getLengthOfMousePress() < 500));
    const bool secondary = secondary_;
    finishPress();
    if (!tap || !routeValid(a)) { lastTap_.reset(); return; }

    if (a.socket)
    {
        lastTap_.reset();
        if (secondary) return;
        // Revalidated route ID above prevents a stale release from deleting a
        // new connection or acting on the other route type at the same strip.
        if (a.isSidechain)
        {
            if (a.route.isEmpty()) bgV2_->handleSidechainTapFrom(a.sourceTrack, a.destTrack);
            else bgV2_->removeSidechainFrom(a.sourceTrack, a.destTrack);
        }
        else
        {
            if (a.route.isEmpty()) bgV2_->handleTargetTapFrom(a.sourceTrack, a.destTrack);
            else bgV2_->removeSendFrom(a.sourceTrack, a.destTrack);
        }
        hoveredDial_.reset();
        hoveredTooltip_.clear();
        requestTopologyRefresh();
        if (onSendCreated) onSendCreated();
        return;
    }

    if (a.dial() && !secondary)
    {
        // A tap inspects the level. Reset only on a second clean tap on
        // this same route, never on a drag, a scroll or a different dial.
        const double now = juce::Time::getMillisecondCounterHiRes();
        if (!lastTap_ || !a.sameRoute(*lastTap_) || lastTapType_ != e.source.getType()
            || now - lastTapMs_ > 350.0 || a.point.getDistanceFrom(lastTap_->point) > 12.f)
        {
            lastTap_ = a;
            lastTapMs_ = now;
            lastTapType_ = e.source.getType();
            return;
        }
        lastTap_.reset();
        bgV2_->resetLevel(a.sourceTrack, a.destTrack, a.route);
        return;
    }

    lastTap_.reset();
}

} // namespace DAW

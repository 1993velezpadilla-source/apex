#include "BubblegumCableOverlayComponent.h"
#include "MixerPanel.h"
#include "MixerRoutingArt.h"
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
    bgV2_        = bgV2;
    mixerPanel_  = mixer;
    viewport_    = viewport;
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
        pendingTouchAnchor_.reset();
        pendingTouchSource_ = -1;
        draggingWetDry_ = false;
        cableAnchors_.clear();
        cachedSnapshots_.clear();
        lastMobileDamageBounds_ = {};
        lastMobilePresentationMs_ = 0.0;
       #endif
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

   #if JUCE_ANDROID || JUCE_IOS
    // The desktop overlay is registered for continuous presentation; on a
    // phone its heavyweight route/setup work must not starve touch handling.
    // Independent audio callbacks and the rest of APEX keep their own cadence.
    if (lastMobilePresentationMs_ > 0.0
        && timerStart - lastMobilePresentationMs_ < 33.0)
        return;
    lastMobilePresentationMs_ = timerStart;
   #endif

    if (viewport_ && bgV2_)
    {
        const int scrollX = viewport_->getViewPositionX();
        const int scrollY = viewport_->getViewPositionY();
        if (scrollX != lastViewportScrollX_ || scrollY != lastViewportScrollY_)
        {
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

    // ── Repaint gate ────────────────────────────────────────────────────────
    // Only call repaint() when there is something visible to paint AND at
    // least one reason to believe the frame will be different from the last.
    //
    // Condition A: overlay is visible and has non-zero size
    const bool visibleAndSized = isVisible() && getWidth() > 0 && getHeight() > 0;

    // Condition B: real work to do
    //   B1. snapshot is stale (topology/layout changed) → must re-bake composite
    //   B2. sidechain animation is ticking (bgV2 tick advances cable state)
    //   B3. one final repaint when transitioning from rendering→hidden to clear the frame
    const bool snapshotStale         = nowRendering && !snapshotCacheValid_;
    const bool sidechainAnimating    = nowRendering && bgV2_ && bgV2_->hasSidechainCablesActive();
    const bool clearFrame            = (!nowRendering && wasRendering_);
    const bool forceRefresh          = nowRendering && forceTopologyRefreshFrames_ > 0;

    // Mark composite dirty whenever snapshot changes or sidechain is animating
    if (nowRendering && (!wasRendering_ || snapshotStale))
        updateMixerStacking();
    if (snapshotStale || sidechainAnimating || forceRefresh || (nowRendering && !wasRendering_))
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
    else if (visibleAndSized && nowRendering && !pulseDamage_.isEmpty()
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

    if (sourceId.isEmpty())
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
    auto toRoutingNode = [&](MixerStrip* strip, bool source = false)
    {
        const auto tip = getLocalPoint(strip, strip->getCableTip());
        const int side = sideFor(strip);
        if (external && side != 0)
            return MixerCableGeometry::offscreenAnchor(routingLane_.getX(),
                routingLane_.getRight(), routingNodeY, side, source);
        return MixerCableGeometry::endpoint({tip.x,tip.y},vpLeftX,
            strip->getTrack().isMaster() ? vpRightX : channelRightX,routingNodeY);
    };
    // Projected sockets are navigation-only. A tap there must never change
    // the first of several sends that share a collapsed edge.
    const auto projected = [&](juce::Point<float> p) { return p.y == routingNodeY; };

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
            hashCombine(topologyHash, std::hash<int>{}(juce::roundToInt(connection->gain.load(std::memory_order_relaxed) * 10000.0f)));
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
        for (auto& snap : cachedSnapshots_)
        {
            auto* dst = resolveStrip(snap.key.destinationTrack);
            if (activeStrip == nullptr || dst == nullptr || dst == activeStrip
                || snap.state == bubblegum::SendVisualState::DoesNotExist
                || (sourceSide != 0 && sourceSide == sideFor(dst)))
                snap.visible = false;
            if (snap.visible)
            {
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

    // Feed sidechain trigger levels from source track peak meters so the
    // chain-ellipse pulse fires in sync with actual signal activity.
    if (bgV2_->routingGraph && bgV2_->trackManager)
    {
        for (auto* conn : bgV2_->routingGraph->getAllConnections())
        {
            if (!conn || conn->type != ConnectionType::Sidechain)
                continue;
            auto* srcNode = bgV2_->routingGraph->getNode(conn->sourceNodeId);
            if (!srcNode)
                continue;
            auto* srcTrack = bgV2_->trackManager->getTrack(srcNode->trackId);
            if (!srcTrack) continue;
            // Use the peak level as the trigger signal (0..1 linear)
            const float peakLin = juce::jmax(srcTrack->getPeakLevelLeft(),
                                              srcTrack->getPeakLevelRight());
            bgV2_->feedSidechainTriggerLevel(conn->id, peakLin);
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
        for (const auto& s : cachedSnapshots_)
            if (s.visible)
                MixerRoutingArt::send(offG, s.endpoints.source, s.endpoints.destination,
                    laneBottomY, tint(s), thickness, isEnergized(s), pulseSeconds_, true);

        // Send/master cable endpoint anchors (click → toggle Active/Bypassed).
        for (const auto& s : cachedSnapshots_)
        {
            if (!s.visible)
                continue;
            CableAnchorHit srcHit;
            srcHit.sourceTrack = s.key.sourceTrack;
            srcHit.destTrack   = s.key.destinationTrack;
            srcHit.isSidechain = false;
            srcHit.point       = s.endpoints.source;
            if (!projected(srcHit.point)) cableAnchors_.push_back(srcHit);

            CableAnchorHit dstHit = srcHit;
            dstHit.point = s.endpoints.destination;
            dstHit.isDestination = true;
            if (!projected(dstHit.point)) cableAnchors_.push_back(dstHit);
        }

        // ── Sidechain cables ──────────────────────────────────────────────────
        // The legacy cable path reads the live RoutingGraph on every baked
        // frame. This deliberately keeps Send and Sidechain presentation in
        // the same proven 60 Hz update loop.
        if (bgV2_->routingGraph)
        {
            std::vector<BubblegumCableInput> scCables;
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
                    || (sourceSide != 0 && sourceSide == sideFor(destStrip))) continue;

                const bool isActive = conn->active.load(std::memory_order_relaxed)
                                   && !conn->bypassed.load(std::memory_order_relaxed);

                // Read the precise same anchors as Send, including folded
                // destinations, pinned Master and the off-screen fallback.
                const auto from = toRoutingNode(srcStrip,true);
                const auto to = toRoutingNode(destStrip,false);
                BubblegumCableInput scCable;
                scCable.source = { from.x, from.y };
                scCable.target = { to.x, to.y };
                scCable.edgeId    = conn->id;
                scCable.alphaMult = isActive ? 1.0f : 0.45f;
                scCables.push_back(scCable);

                // Sidechain anchor hit targets.
                CableAnchorHit srcScHit;
                srcScHit.sourceTrack = srcNode->trackId;
                srcScHit.destTrack   = destNode->trackId;
                srcScHit.isSidechain = true;
                srcScHit.point       = juce::Point<float>(scCable.source.x, scCable.source.y);
                if (!projected(srcScHit.point)) cableAnchors_.push_back(srcScHit);
                CableAnchorHit dstScHit = srcScHit;
                dstScHit.point = juce::Point<float>(scCable.target.x, scCable.target.y);
                dstScHit.isDestination = true;
                if (!projected(dstScHit.point)) cableAnchors_.push_back(dstScHit);
            }

            for (const auto& sc : scCables)
                MixerRoutingArt::chain(offG, {sc.source.x,sc.source.y}, {sc.target.x,sc.target.y},
                    laneBottomY, sidechainCableThickness_ / 1.5f, sc.alphaMult > 0.5f);
        }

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

    if (!draggingWetDry_ && !bgV2_->sidechainCable.reducedMotion)
        for (const auto& s : cachedSnapshots_)
            if (isEnergized(s))
                MixerRoutingArt::sendPulse(g, s.endpoints.source, s.endpoints.destination,
                    laneBottomY, tint(s), thickness, pulseSeconds_, dragOpacity);

    if (draggingWetDry_)
    {

        // Find the active snapshot for the dragged source→dest pair.
        for (const auto& s : cachedSnapshots_)
        {
            if (!s.visible) continue;
            if (s.key.sourceTrack != wetDrySrc_ || s.key.destinationTrack != wetDryDest_)
                continue;

            const auto dest = s.endpoints.destination;
            const float level = bgV2_ ? bgV2_->getSendLevelFromTo(wetDrySrc_, wetDryDest_)
                                      : s.sendLevel01;

            juce::String label;
            if (level <= 0.005f)
                label = "-inf";
            else if (level <= 0.95f)
                label = juce::String(juce::roundToInt(level * 100.0f)) + "%";
            else
                label = juce::String(level * 100.0f, 1) + "%";

            // Bright selection ring around the active anchor ball.
            g.setColour(juce::Colour(0xFFFF4FA3));
            g.drawEllipse(dest.x - 9.f, dest.y - 9.f, 18.f, 18.f, 2.f);
            g.setColour(juce::Colour(0xFFFF4FA3).withAlpha(0.25f));
            g.fillEllipse(dest.x - 12.f, dest.y - 12.f, 24.f, 24.f);

            // Enlarged live label below the anchor.
            const float lw = 40.f, lh = 14.f;
            const float lx = dest.x - lw * 0.5f;
            const float ly = juce::jmin((float) getHeight() - lh, juce::jmax(dest.y + 16.f, routingNodeY));
            g.setColour(juce::Colour(0xF0101018));
            g.fillRoundedRectangle(lx, ly, lw, lh, 4.f);
            g.setColour(juce::Colour(0xFFFF4FA3));
            g.drawRoundedRectangle(lx, ly, lw, lh, 4.f, 0.9f);
            g.setColour(juce::Colours::white);
            g.setFont(juce::Font(9.0f, juce::Font::bold));
            g.drawText(label, juce::Rectangle<float>(lx, ly, lw, lh),
                       juce::Justification::centred, false);
            break;
        }
    }

    // ── Dry/wet value labels at destination cable anchors ──────────────────
    // Each send cable's destination anchor doubles as the wet/dry knob.
    // The tiny label below the anchor ball shows the current send level
    // (0%–200%) — the UI equivalent of the send panel's knob readout.
    // (Skipped while a drag is active — the enlarged live label above replaces it.)
    // NOTE: sendLevel01 is gain*0.5 (0..1 for the render pipeline), so it is
    // scaled back by 2.0 to display the same gain-based value the drag readout
    // shows — otherwise the label jumps (e.g. 50% → 100%) the moment a drag
    // starts.
    if (!cachedSnapshots_.empty() && !draggingWetDry_)
    {
        auto& a = Theme::getInstance().apex;
        g.setFont(juce::Font(8.0f, juce::Font::bold));
        for (const auto& s : cachedSnapshots_)
        {
            if (!s.visible || s.bypassed || projected(s.endpoints.destination)) continue;
            const float level = s.sendLevel01 * 2.0f;
            juce::String label;
            if (level <= 0.005f)
                label = "-inf";
            else if (level <= 0.95f)
                label = juce::String(juce::roundToInt(level * 100.0f)) + "%";
            else
                label = juce::String(level * 100.0f, 1) + "%";

            const auto dest = s.endpoints.destination;
            const float lx = dest.x - 16.f;
            const float lw = 32.f;
            const float lh = 12.f;
            const float ly = juce::jmin(laneLimit - lh, juce::jmax(dest.y + 14.f,
                external ? routingLane_.getY() + 2.f : routingNodeY));

            g.setColour(juce::Colour(0xF0101018));
            g.fillRoundedRectangle(lx, ly, lw, lh, 4.f);
            g.setColour(juce::Colour(0x60FF4FA3));
            g.drawRoundedRectangle(lx, ly, lw, lh, 4.f, 0.6f);
            g.setColour(juce::Colours::white.withAlpha(0.92f));
            g.drawText(label,
                       juce::Rectangle<float>(lx, ly, lw, lh),
                       juce::Justification::centred, false);
        }
    }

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
    juce::String newTip;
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
    if (hoveredTooltip_.isNotEmpty())
    {
        hoveredTooltip_.clear();
        repaint();
    }
}

static bool isMobileCableTouch(const juce::MouseEvent& event)
{
   #if JUCE_ANDROID || JUCE_IOS
    return event.source.isTouch();
   #else
    juce::ignoreUnused(event);
    return false;
   #endif
}

void BubblegumCableOverlayComponent::mouseDown(const juce::MouseEvent& e)
{
    if (bgV2_ == nullptr)
        return;

    // A finger may be beginning a scroll: do not mutate routing at contact.
    if (isMobileCableTouch(e) && pendingTouchSource_ >= 0)
    {
        pendingTouchAnchor_.reset();
        draggingWetDry_ = false;
        return;
    }
    // Find the cable endpoint anchor under the cursor.
    const juce::Point<float> pos = e.position.toFloat();
    for (const auto& anchor : cableAnchors_)
    {
        if (anchor.point.getDistanceFrom(pos) > 12.f)
            continue;

        if (anchor.sourceTrack.isEmpty() || anchor.destTrack.isEmpty())
            continue;

        if (isMobileCableTouch(e))
        {
            pendingTouchSource_ = e.source.getIndex();
            pendingTouchAnchor_ = anchor;
            wetDryStartY_ = e.getScreenPosition().y;
            wetDryStartLevel_ = bgV2_->getSendLevelFromTo(anchor.sourceTrack, anchor.destTrack);
            return;
        }

        FORENSIC_LOG("[CABLE OVERLAY CLICK] "
            << (anchor.isSidechain ? "sidechain" : "send")
            << " src=" << anchor.sourceTrack << " dst=" << anchor.destTrack);

        // Destination anchor of a send cable doubles as the wet/dry knob:
        //   - right-click toggles Active/Bypassed (moved here from left-click)
        //   - left-click hold + drag adjusts the send level (wet/dry)
        // The source anchor keeps the original left-click toggle behaviour.
        if (anchor.isDestination && !anchor.isSidechain)
        {
            if (e.mods.isRightButtonDown())
            {
                bgV2_->toggleSendActiveFrom(anchor.sourceTrack, anchor.destTrack);
                requestTopologyRefresh();
                repaint();
                return;
            }

            draggingWetDry_ = true;
            wetDrySrc_      = anchor.sourceTrack;
            wetDryDest_     = anchor.destTrack;
            wetDryStartLevel_ = bgV2_->getSendLevelFromTo(anchor.sourceTrack, anchor.destTrack);
            wetDryStartY_     = e.getScreenPosition().y;
            return;
        }

        if (anchor.isSidechain)
            bgV2_->toggleSidechainActiveFrom(anchor.sourceTrack, anchor.destTrack);
        else
            bgV2_->toggleSendActiveFrom(anchor.sourceTrack, anchor.destTrack);

        requestTopologyRefresh();
        repaint();
        return;
    }
}

void BubblegumCableOverlayComponent::mouseDrag(const juce::MouseEvent& e)
{
    if (isMobileCableTouch(e))
    {
        if (pendingTouchSource_ != e.source.getIndex() || !pendingTouchAnchor_) return;
        if (!draggingWetDry_)
        {
            if (e.getDistanceFromDragStart() < 7) return;
            const auto& a = *pendingTouchAnchor_;
            if (!a.isDestination || a.isSidechain || std::abs(e.getDistanceFromDragStartY()) < std::abs(e.getDistanceFromDragStartX()))
            { pendingTouchAnchor_.reset(); return; }
            draggingWetDry_ = true;
            wetDrySrc_ = a.sourceTrack;
            wetDryDest_ = a.destTrack;
        }
    }
    if (!draggingWetDry_ || bgV2_ == nullptr)
        return;

    // Vertical drag: up = more wet, down = more dry. Mirrors the drag
    // convention used by the Bubblegum send panel knobs (BubblegumV2PanelUI)
    // so both controls stay in sync through the same value authority.
    const float dy       = wetDryStartY_ - e.getScreenPosition().y;
    const float newLevel = juce::jlimit(0.0f, 2.0f, wetDryStartLevel_ + dy * 0.005f);
    bgV2_->setSendLevelFrom(wetDrySrc_, wetDryDest_, newLevel);
    requestTopologyRefresh();
    repaint();
}

void BubblegumCableOverlayComponent::mouseUp(const juce::MouseEvent& e)
{
    if (isMobileCableTouch(e))
    {
        if (pendingTouchSource_ != e.source.getIndex()) return;
        const auto anchor = pendingTouchAnchor_;
        pendingTouchAnchor_.reset();
        pendingTouchSource_ = -1;
        if (anchor && !draggingWetDry_ && !e.mouseWasDraggedSinceMouseDown() && bgV2_ && shouldRender()
            && anchor->point.getDistanceFrom(e.position) <= 12.f)
        {
            if (anchor->isSidechain) bgV2_->toggleSidechainActiveFrom(anchor->sourceTrack, anchor->destTrack);
            else bgV2_->toggleSendActiveFrom(anchor->sourceTrack, anchor->destTrack);
            requestTopologyRefresh();
        }
    }
    draggingWetDry_ = false;
}

} // namespace DAW

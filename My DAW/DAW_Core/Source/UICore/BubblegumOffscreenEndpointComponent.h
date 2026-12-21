#pragma once
#include <JuceHeader.h>
#include "../Bubblegum/BubblegumV2System.h"
#include "../Bubblegum/BubblegumOffscreenDetectionCore.h"
#include "BubblegumOffscreenTargetPopup.h"
#include "MixerCableGeometry.h"
#include "../ThemeCore/Theme.h"

namespace DAW {

class MixerPanel;

/**
 * BubblegumOffscreenEndpointComponent
 * 
 * Renders endpoint indicators for offscreen Bubblegum targets (left/right edges).
 * Shows preview on hover, opens multi-target picker popup on click.
 * Supports auto-scroll to selected target.
 */
class BubblegumOffscreenEndpointComponent : public juce::Component, private juce::Timer
{
public:
    enum class ExternalFlyoutSide
    {
        RightOfMixer,
        LeftOfMixer,
        AboveMixer,
        BelowMixer,
        Invalid
    };

    struct ExternalFlyoutPlacement
    {
        juce::Rectangle<float> bounds;
        ExternalFlyoutSide side = ExternalFlyoutSide::Invalid;
        bool valid = false;
    };

    /**
     * Pure placement policy shared by the hover preview and click popup.
     * Coordinates must all be in the same space.  The right side of the
     * endpoint's top-right corner is preferred for a right endpoint, while
     * the endpoint's top-left corner is preferred for a left endpoint.  The
     * opposite horizontal side and above/below are fallbacks.  Every
     * candidate still has to remain on-screen and outside the actual Mixer.
     */
    static ExternalFlyoutPlacement computeExternalFlyoutPlacement(
        juce::Rectangle<float> mixerBounds,
        juce::Rectangle<float> anchorBounds,
        juce::Point<float> flyoutSize,
        juce::Rectangle<float> workArea,
        float gap = 12.0f,
        ExternalFlyoutSide preferredSide = ExternalFlyoutSide::Invalid) noexcept
    {
        ExternalFlyoutPlacement result;
        if (flyoutSize.x <= 0.0f || flyoutSize.y <= 0.0f || workArea.isEmpty())
            return result;

        const float anchorCentreY = anchorBounds.isEmpty()
            ? (mixerBounds.isEmpty() ? workArea.getCentreY() : mixerBounds.getCentreY())
            : anchorBounds.getCentreY();
        const float anchorCentreX = anchorBounds.isEmpty()
            ? (mixerBounds.isEmpty() ? workArea.getCentreX() : mixerBounds.getCentreX())
            : anchorBounds.getCentreX();

        const auto clampX = [&](float x) noexcept
        {
            const float minX = workArea.getX();
            const float maxX = juce::jmax(minX, workArea.getRight() - flyoutSize.x);
            return juce::jlimit(minX, maxX, x);
        };
        const auto clampY = [&](float y) noexcept
        {
            const float minY = workArea.getY();
            const float maxY = juce::jmax(minY, workArea.getBottom() - flyoutSize.y);
            return juce::jlimit(minY, maxY, y);
        };
        const auto fits = [&](const juce::Rectangle<float>& candidate) noexcept
        {
            const bool onScreen = candidate.getX() >= workArea.getX()
                && candidate.getY() >= workArea.getY()
                && candidate.getRight() <= workArea.getRight()
                && candidate.getBottom() <= workArea.getBottom();
            return onScreen && (mixerBounds.isEmpty() || !candidate.intersects(mixerBounds));
        };
        const auto tryCandidate = [&](float x, float y, ExternalFlyoutSide side)
        {
            const juce::Rectangle<float> candidate(
                x, y, flyoutSize.x, flyoutSize.y);
            if (!fits(candidate))
                return false;

            result.bounds = candidate;
            result.side = side;
            result.valid = true;
            return true;
        };

        const auto tryAnchorSide = [&](ExternalFlyoutSide side)
        {
            const bool haveAnchor = !anchorBounds.isEmpty();
            const float y = haveAnchor
                ? anchorBounds.getY() - gap - flyoutSize.y
                : anchorCentreY - flyoutSize.y * 0.5f;

            if (side == ExternalFlyoutSide::RightOfMixer)
            {
                const float x = haveAnchor
                    ? anchorBounds.getRight() + gap
                    : mixerBounds.getRight() + gap;
                return tryCandidate(x, clampY(y), side);
            }

            if (side == ExternalFlyoutSide::LeftOfMixer)
            {
                const float x = haveAnchor
                    ? anchorBounds.getX() - gap - flyoutSize.x
                    : mixerBounds.getX() - gap - flyoutSize.x;
                return tryCandidate(x, clampY(y), side);
            }

            return false;
        };

        if (!mixerBounds.isEmpty())
        {
            // Direction-aware policy: attach the flyout to the outward top
            // corner of the endpoint button.  This prevents a left endpoint
            // from opening a popup beside the unrelated right endpoint.
            if (preferredSide == ExternalFlyoutSide::RightOfMixer
                || preferredSide == ExternalFlyoutSide::LeftOfMixer)
            {
                if (tryAnchorSide(preferredSide))
                    return result;

                const auto opposite = preferredSide == ExternalFlyoutSide::RightOfMixer
                    ? ExternalFlyoutSide::LeftOfMixer
                    : ExternalFlyoutSide::RightOfMixer;
                if (tryAnchorSide(opposite))
                    return result;
            }
            else
            {
                // Defensive/default policy for callers without endpoint
                // direction: right of the real Mixer, then complete left.
                if (tryCandidate(mixerBounds.getRight() + gap,
                                 clampY(anchorCentreY - flyoutSize.y * 0.5f),
                                 ExternalFlyoutSide::RightOfMixer))
                    return result;

                if (tryCandidate(mixerBounds.getX() - gap - flyoutSize.x,
                                 clampY(anchorCentreY - flyoutSize.y * 0.5f),
                                 ExternalFlyoutSide::LeftOfMixer))
                    return result;
            }

            // If a maximized/wide Mixer consumes both horizontal margins,
            // preserve the non-overlap invariant with a vertical placement.
            if (tryCandidate(clampX(anchorCentreX - flyoutSize.x * 0.5f),
                             clampY(mixerBounds.getY() - gap - flyoutSize.y),
                             ExternalFlyoutSide::AboveMixer))
                return result;

            if (tryCandidate(clampX(anchorCentreX - flyoutSize.x * 0.5f),
                             clampY(mixerBounds.getBottom() + gap),
                             ExternalFlyoutSide::BelowMixer))
                return result;
        }
        else
        {
            // Defensive fallback used only before the Mixer geometry has been
            // published.  It still obeys the display work-area boundary.
            const auto firstSide = preferredSide == ExternalFlyoutSide::LeftOfMixer
                ? ExternalFlyoutSide::LeftOfMixer
                : ExternalFlyoutSide::RightOfMixer;
            if (tryAnchorSide(firstSide))
                return result;

            const auto secondSide = firstSide == ExternalFlyoutSide::RightOfMixer
                ? ExternalFlyoutSide::LeftOfMixer
                : ExternalFlyoutSide::RightOfMixer;
            if (tryAnchorSide(secondSide))
                return result;
        }

        return result;
    }

    /**
     * Callback to scroll mixer to a specific track.
     * Receives the trackId to scroll to.
     */
    std::function<void(const TrackID&)> onScrollToTrack;
    std::function<void(const TrackID&)> onToggleSend;
    std::function<void(const TrackID&)> onDeleteSend;

    BubblegumOffscreenEndpointComponent()
    {
        setOpaque(false);
        setInterceptsMouseClicks(true, true);
        // MainComponent stacks navigation with the mixer, below the Sends editor.
       #if !JUCE_ANDROID && !JUCE_IOS
        startTimerHz(60);
       #endif
    }

    ~BubblegumOffscreenEndpointComponent() override
    {
        stopTimer();
    }

    void setSendsPanel(juce::Component* panel) { sendsPanel_ = panel; }

    /** Only capture mouse on real endpoint bubbles or the active popup. */
    bool hitTest (int x, int y) override
    {
        if (!mixerVisible_ || coveredArea().contains(x,y))
            return false;

        // Allow clicks through to active popup child
        if (activePopup_ && activePopup_->isVisible()
            && activePopup_->getBounds().contains(x, y))
            return true;

        // Only capture on actual endpoint bubble bounds
        juce::Point<float> p ((float) x, (float) y);
        if (sourceHitBounds().contains(p)) return true;
        for (const auto& group : offscreenGroups_)
        {
            auto endpointBounds = getEndpointBounds(group.direction);
            if (endpointBounds.contains(p))
                return true;
        }

        return false;
    }

    void bind(BubblegumV2System* bgV2, MixerPanel* mixer)
    {
        bgV2_ = bgV2;
        mixerPanel_ = mixer;
    }

    /**
     * Master visibility gate driven by the mixer.
     * When the mixer is not visible, cables/bubbles belong to nothing, so:
     *   - endpoint bubbles must not render
     *   - endpoint bubbles must not capture mouse
     *   - offscreen popup (if open) must close immediately
     */
    void setMixerVisible(bool visible)
    {
        if (mixerVisible_ == visible)
            return;
        mixerVisible_ = visible;
        DBG("[BubblegumOffscreenEndpoint] setMixerVisible=" << (int)visible);
        if (!visible && activePopup_)
            closePopup();
        cancelPress();
        if (!visible)
        {
            sourceSide_ = 0;
            sourceId_.clear();
            hoveredDirection_.reset();
        }
       #if JUCE_ANDROID || JUCE_IOS
        if (visible) startTimerHz(30); else stopTimer();
       #endif
        repaint();
    }

    bool isMixerVisible() const { return mixerVisible_; }

    void setExternalRoutingLane(juce::Rectangle<float> bounds)
    {
        if (externalLane_ == bounds) return;
        cancelPress();
        externalLane_ = bounds;
        if (activePopup_ && !updatePopupPosition()) closePopup();
        repaint();
    }

    // Both navigation controls live on the vertical bezel. Even when
    // stacked, they leave the whole routing lane available for gain dials.
    juce::Rectangle<float> freeDialLane() const { return externalLane_; }

    bool hasGroupOnSide(int side) const noexcept
    {
        if (!mixerVisible_ || side == 0) return false;
        using Direction = BubblegumOffscreenDetectionCore::Direction;
        const auto direction = side < 0 ? Direction::Left : Direction::Right;
        for (const auto& group : offscreenGroups_)
            if (group.direction == direction && !group.targets.empty()) return true;
        return false;
    }

    // A source is a return address, never a send target or a bypass control.
    void setOffscreenSource(const TrackID& id, int side)
    {
        const int next = id.isEmpty() ? 0 : side;
        if (sourceSide_ == next && (next == 0 || sourceId_ == id)) return;
        cancelPress();
        sourceSide_ = next;
        sourceId_ = next == 0 ? TrackID{} : id;
        repaint();
    }

    /** Wire to settings: if true, popup closes after user clicks a target row to scroll. */
    void setAutoCloseOnTargetSelect(bool shouldClose)
    {
        autoClosePopupOnTargetSelect_ = shouldClose;
        if (activePopup_)
            activePopup_->autoCloseOnTargetSelect = shouldClose;
    }

    /** Wire to settings: if true, clicking a target row auto-scrolls the mixer to the target. */
    void setAutoScrollOnTargetSelect(bool shouldScroll)
    {
        autoScrollOnTargetSelect_ = shouldScroll;
    }

    /** Convenience: set both popup row-click behaviors at once. */
    void setPopupRowClickBehavior(bool autoScroll, bool autoClose)
    {
        setAutoScrollOnTargetSelect(autoScroll);
        // Auto-close is meaningful only when auto-scroll is enabled.
        setAutoCloseOnTargetSelect(autoScroll && autoClose);
    }

    /**
     * Set the mixer bounds in this component's local coordinate space.
     * Navigation bubbles are anchored to the mixer outer corners, not screen edges.
     */
    void setMixerBoundsInLocal(juce::Rectangle<float> bounds)
    {
        if (mixerBoundsLocal_ == bounds) return;
        cancelPress();
        hoveredDirection_.reset();
        mixerBoundsLocal_ = bounds;
        if (activePopup_) updatePopupPosition();
        if (mixerVisible_) repaint();
    }

    /**
     * Update offscreen detection based on current viewport and target positions.
     */
    void updateOffscreenTargets(
        juce::Rectangle<float> viewportBounds,
        const std::map<TrackID, float>& targetPositions,
        const std::map<TrackID, juce::String>& targetNames,
        const std::map<TrackID, int>& targetNumbers,
        const std::map<TrackID, float>& sendLevels,
        const std::map<TrackID, bool>& sendActiveStates = {},
        const std::set<TrackID>& sendIds = {},
        const std::set<TrackID>& sidechainIds = {},
        const std::map<TrackID, bool>& sidechainActiveStates = {})
    {
        auto newGroups = detector_.detectOffscreenTargets(
            viewportBounds, targetPositions, targetNames, targetNumbers,
            sendLevels, sendActiveStates, sendIds, sidechainIds, sidechainActiveStates);

        // Compute a lightweight hash over the new groups to detect real changes.
        std::size_t newHash = 0;
        for (const auto& g : newGroups)
        {
            auto hashCombine = [](std::size_t& h, std::size_t v)
                { h ^= v + 0x9e3779b9u + (h << 6) + (h >> 2); };
            hashCombine(newHash, std::hash<int>{}((int)g.direction));
            hashCombine(newHash, std::hash<std::size_t>{}(g.targets.size()));
            for (const auto& t : g.targets)
            {
                hashCombine(newHash, std::hash<juce::String>{}(t.trackId));
                hashCombine(newHash, std::hash<bool>{}(t.sendActive));
                hashCombine(newHash, std::hash<bool>{}(t.hasSend));
                hashCombine(newHash, std::hash<bool>{}(t.hasSidechain));
                hashCombine(newHash, std::hash<bool>{}(t.sidechainActive));
            }
        }

        const bool groupsChanged = (newHash != lastGroupsHash_);
        if (groupsChanged)
        {
            cancelPress();
            hoveredDirection_.reset();
        }
        lastGroupsHash_ = newHash;
        offscreenGroups_ = std::move(newGroups);

        // Live-update open popup with fresh data
        if (activePopup_ && activePopupDirection_.has_value())
        {
            bool found = false;
            for (const auto& group : offscreenGroups_)
            {
                if (group.direction == *activePopupDirection_)
                {
                    if (groupsChanged)
                    {
                        DBG("[BubblegumOffscreenEndpoint] Popup context still valid");
                        activePopup_->updateGroup(group);
                        DBG("[BubblegumOffscreenEndpoint] Popup updated in place");
                    }
                    found = true;
                    break;
                }
            }

            if (!found)
            {
                DBG("[BubblegumOffscreenEndpoint] Popup context vanished during refresh");

                // Auto-scroll/navigation must not dismiss the popup when auto-close is OFF.
                // Keep the same popup instance alive and simply preserve its last content and
                // anchor side so it can follow the indicator area across viewport movement.
                if (!autoClosePopupOnTargetSelect_)
                {
                    DBG("[BubblegumOffscreenEndpoint] Preserving popup across refresh (autoClose OFF)");
                }
                else
                {
                    closePopup();
                    repaint();
                    return;
                }
            }

            updatePopupPosition();
        }

        // Only repaint when something visible actually changed.
        if (groupsChanged)
            repaint();
    }

    void paint(juce::Graphics& g) override
    {
        if (!mixerVisible_)
            return;

        // Keep dimmed / translucent areas of the moving panel free of tab graphics.
        const auto covered = coveredArea();
        if (!covered.isEmpty()) g.excludeClipRegion(covered);

        if (!sourceHitBounds().isEmpty())
            paintSocket(g, sourceHitBounds(), sourceSide_, true, 0, 0, false);
        if (offscreenGroups_.empty() && !activePopup_) return;

        auto pink = juce::Colour(0xFFFF7DB8);

        // Draw visual tether from endpoint to active popup (if any)
        if (activePopup_ && activePopupDirection_.has_value() && popupOpenAnimation_ > 0.01f)
        {
            auto endpointBounds = getEndpointBounds(*activePopupDirection_);
            auto popupBounds = juce::Rectangle<float>(
                currentPopupPos_.x,
                currentPopupPos_.y,
                (float)activePopup_->getWidth(),
                (float)activePopup_->getHeight());

            juce::Path tether;
            auto startPoint = endpointBounds.getCentre();

            juce::Point<float> endPoint;
            if (startPoint.x < popupBounds.getCentreX())
                endPoint = { popupBounds.getX(), popupBounds.getCentreY() };
            else
                endPoint = { popupBounds.getRight(), popupBounds.getCentreY() };

            float ctrlOffset = (endPoint.x - startPoint.x) * 0.4f;
            auto ctrl1 = startPoint.translated(ctrlOffset, 0);
            auto ctrl2 = endPoint.translated(-ctrlOffset, 0);

            tether.startNewSubPath(startPoint);
            tether.cubicTo(ctrl1, ctrl2, endPoint);

            g.setColour(pink.withAlpha(0.3f * popupOpenAnimation_));
            g.strokePath(tether, juce::PathStrokeType(2.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

            g.setColour(pink.withAlpha(0.15f * popupOpenAnimation_));
            g.strokePath(tether, juce::PathStrokeType(6.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }


        for (const auto& group : offscreenGroups_)
        {
            auto endpointBounds = getEndpointBounds(group.direction);
            bool hovered = hoveredDirection_ == group.direction;
            int sends = 0, chains = 0;
            for (const auto& t : group.targets)
            {
                if (t.hasSend) ++sends;
                if (t.hasSidechain) ++chains;
            }
            paintSocket(g, endpointBounds,
                group.direction == BubblegumOffscreenDetectionCore::Direction::Left ? -1 : 1,
                false, sends, chains, hovered);

            // Hover preview tooltip
            if (hovered)
            {
                auto previewText = BubblegumOffscreenDetectionCore::getPreviewText(group);
                if (previewText.isNotEmpty())
                {
                    g.setFont(juce::Font(11.0f, juce::Font::bold));
                    float textWidth = g.getCurrentFont().getStringWidth(previewText) + 16.0f;
                    
                     const auto placement = computeExternalFlyoutPlacement(
                         mixerBoundsLocal_, endpointBounds,
                         { textWidth, 24.0f }, getFlyoutWorkAreaLocal(), 8.0f,
                         sideForDirection(group.direction));
                    if (!placement.valid)
                        continue;

                    const auto tooltipBounds = placement.bounds;

                    // Tooltip background
                    g.setColour(juce::Colours::black.withAlpha(0.85f));
                    g.fillRoundedRectangle(tooltipBounds, 4.0f);
                    g.setColour(pink.withAlpha(0.6f));
                    g.drawRoundedRectangle(tooltipBounds, 4.0f, 1.5f);

                    // Tooltip text
                    g.setColour(juce::Colours::white.withAlpha(0.95f));
                    g.drawText(previewText, tooltipBounds, juce::Justification::centred);
                }
            }
        }
    }

    void mouseMove(const juce::MouseEvent& e) override
    {
        if (coveredArea().contains(e.getPosition())) { mouseExit(e); return; }
        updateHoverState(e.position);
    }

    void mouseExit(const juce::MouseEvent&) override
    {
        hoveredDirection_ = {};
        repaint();
    }

    void mouseDown(const juce::MouseEvent& e) override
    {
        if (!mixerVisible_ || coveredArea().contains(e.getPosition())) return;
        if (pressedPointer_ >= 0) { cancelPress(); return; }
        if (sourceHitBounds().contains(e.position))
        {
            pressedPointer_ = e.source.getIndex();
            sourcePressed_ = true;
            repaint();
            return;
        }
        for (const auto& group : offscreenGroups_)
            if (getEndpointBounds(group.direction).contains(e.position))
            {
                pressedPointer_ = e.source.getIndex();
                pressedDirection_ = group.direction;
                repaint();
                return;
            }
    }

    void mouseUp(const juce::MouseEvent& e) override
    {
        if (pressedPointer_ != e.source.getIndex()) return;
        const auto direction = pressedDirection_;
        const bool returning = sourcePressed_;
        cancelPress();
        // JUCE delivers mouse-up to the original receiver even when another
        // finger opens or moves Sends over this press.
        if (!mixerVisible_ || e.mouseWasDraggedSinceMouseDown()
            || coveredArea().contains(e.getPosition())) return;
        if (returning && sourceHitBounds().contains(e.position))
        {
            const auto id = sourceId_;
            closePopup();
            if (onScrollToTrack && id.isNotEmpty()) onScrollToTrack(id);
            return;
        }
        if (!direction) return;
        for (const auto& group : offscreenGroups_)
            if (group.direction == *direction)
            {
                auto bounds = getEndpointBounds(group.direction);
                if (bounds.contains(e.position))
                    handleEndpointClick(group, bounds);
                return;
            }
    }

private:
    juce::Component::SafePointer<juce::Component> sendsPanel_;
    juce::Rectangle<int> coveredArea() const
    {
        // getLocalArea includes the panel's scale animation and parent transforms.
        if (auto* panel = sendsPanel_.getComponent())
            if (panel->isShowing()) return getLocalArea(panel, panel->getLocalBounds());
        return {};
    }

    BubblegumV2System* bgV2_ = nullptr;
    MixerPanel* mixerPanel_ = nullptr;
    BubblegumOffscreenDetectionCore detector_;
    std::vector<BubblegumOffscreenDetectionCore::OffscreenGroup> offscreenGroups_;
    std::optional<BubblegumOffscreenDetectionCore::Direction> hoveredDirection_;

    std::unique_ptr<BubblegumOffscreenTargetPopup> activePopup_;
    std::optional<BubblegumOffscreenDetectionCore::Direction> activePopupDirection_;

    // Settings
    bool autoClosePopupOnTargetSelect_ = false;
    bool autoScrollOnTargetSelect_ = true;
   #if JUCE_ANDROID || JUCE_IOS
    bool mixerVisible_ = false;
   #else
    bool mixerVisible_ = true;
   #endif
    juce::Rectangle<float> externalLane_;
    TrackID sourceId_;
    int sourceSide_ = 0, pressedPointer_ = -1;
    bool sourcePressed_ = false;
    std::optional<BubblegumOffscreenDetectionCore::Direction> pressedDirection_;

    void cancelPress()
    {
        if (pressedPointer_ < 0) return;
        pressedPointer_ = -1;
        pressedDirection_.reset();
        sourcePressed_ = false;
        repaint();
    }

    // Animation & Positioning
    juce::Point<float> currentPopupPos_;
    juce::Point<float> targetPopupPos_;
    float popupOpenAnimation_ = 0.0f; // 0.0 (closed) to 1.0 (open)

    juce::Rectangle<float> mixerBoundsLocal_;
    std::size_t lastGroupsHash_ = 0;

    void timerCallback() override
    {
        bool needsRepaint = false;

        // Animate popup opening/closing
        float targetAnim = activePopup_ ? 1.0f : 0.0f;
        if (std::abs(popupOpenAnimation_ - targetAnim) > 0.001f)
        {
            popupOpenAnimation_ += (targetAnim - popupOpenAnimation_) * 0.2f;
            needsRepaint = true;
        }

        if (activePopup_)
        {
            const bool placementValid = updatePopupPosition();
            activePopup_->setVisible(placementValid);

            // Magnetic follow for popup position
            if (placementValid && currentPopupPos_.getDistanceFrom(targetPopupPos_) > 0.5f)
            {
                currentPopupPos_ = currentPopupPos_ + (targetPopupPos_ - currentPopupPos_) * 0.22f;
                activePopup_->setTopLeftPosition(currentPopupPos_.roundToInt());
                needsRepaint = true;
            }
        }

        if (needsRepaint)
            repaint();
    }

    void paintSocket(juce::Graphics& g, juce::Rectangle<float> hit, int side,
                     bool source, int sends, int chains, bool hover) const
    {
        if (hit.getWidth() < 16.f || hit.getHeight() < 26.f) return;
        const juce::Graphics::ScopedSaveState state(g);
        if (!g.reduceClipRegion(hit.getSmallestIntegerContainer())) return;
        using Direction = BubblegumOffscreenDetectionCore::Direction;
        const bool pressed = source ? sourcePressed_
            : pressedDirection_ == (side < 0 ? Direction::Left : Direction::Right);
        const auto pink = juce::Colour(0xffff78c2), ice = juce::Colour(0xff4ad8ff);
        const auto accent = source ? juce::Colour(0xffbd9aff) : (sends ? pink : ice);
        const auto base = juce::Colour(0xff0c0b1b);
        const bool right = side > 0;
        const float direction = right ? 1.f : -1.f;
        const float cx = hit.getCentreX(), cy = hit.getCentreY();
        // Flat against the chassis and rounded only on the outside. Press
        // feedback changes the finish, never the position of the seam.
        const auto body = hit.reduced(.75f);
        juce::Path tab;
        tab.addRoundedRectangle(body.getX(), body.getY(), body.getWidth(), body.getHeight(),
                                9.f, 9.f, !right, right, !right, right);
        juce::ColourGradient face(base.interpolatedWith(accent, pressed ? .58f : hover ? .44f : .25f),
                                  cx,body.getY(), base,cx,body.getBottom(),false);
        face.addColour(.46, base.interpolatedWith(accent, pressed ? .36f : .09f));
        g.setGradientFill(face);
        g.fillPath(tab);
        g.setGradientFill(juce::ColourGradient(accent.brighter(.8f),cx,body.getY(),
                                              accent.darker(.45f),cx,body.getBottom(),false));
        g.strokePath(tab,juce::PathStrokeType(1.4f));
        const float seam = right ? hit.getX() : hit.getRight();
        g.setColour(accent.withAlpha(pressed || hover ? .32f : .17f));
        g.fillRect(right ? seam : seam-3.f, hit.getY()+1.f, 3.f, hit.getHeight()-2.f);
        g.setColour(accent);
        g.fillRect(right ? seam : seam-1.25f, hit.getY(), 1.25f, hit.getHeight());

        // Put the counts on their own lines so 28-unit tabs accommodate
        // both a pink send count and a blue sidechain count at once.
        const bool dual = sends > 0 && chains > 0;
        const float arrowY = cy - (dual || (!source && !sends && !chains) ? 0.f : 6.5f);
        juce::Path arrows;
        for (int i=0; i<(source ? 1 : 2); ++i)
        {
            const float x = cx + (source ? 0.f : (i ? 3.f : -3.f));
            arrows.startNewSubPath(x-2.1f*direction,arrowY-3.7f);
            arrows.lineTo(x+2.1f*direction,arrowY);
            arrows.lineTo(x-2.1f*direction,arrowY+3.7f);
        }
        g.setColour(juce::Colours::white);
        g.strokePath(arrows,juce::PathStrokeType(1.8f,juce::PathStrokeType::curved,juce::PathStrokeType::rounded));
        if (source)
        {
            g.setColour(juce::Colour(0xffeee5ff));
            g.setFont(juce::Font(juce::FontOptions(10.f,juce::Font::bold)));
            g.drawText("SRC", hit.withSizeKeepingCentre(hit.getWidth()-2.f,12.f).translated(0.f,6.f),
                       juce::Justification::centred, false);
            return;
        }
        const auto badge = [&](int count, juce::Colour tint, float offset)
        {
            if (count <= 0) return;
            const float width = juce::jmin(hit.getWidth()-4.f, count < 10 ? 14.f : count < 100 ? 18.f : 22.f);
            const float height = dual ? 10.5f : 12.f;
            const auto b = hit.withSizeKeepingCentre(width,height).translated(0.f,offset);
            g.setColour(tint);
            g.fillRoundedRectangle(b,height*.5f);
            g.setColour(base);
            g.setFont(juce::Font(juce::FontOptions(dual ? 9.5f : 10.5f,juce::Font::bold)));
            g.drawText(count > 99 ? juce::String("99+") : juce::String(count),
                       b, juce::Justification::centred, false);
        };
        badge(sends,pink,dual ? -11.5f : 6.f);
        badge(chains,ice,dual ? 11.5f : 6.f);
    }

    juce::Rectangle<float> laneSocket(int side, bool source) const
    {
        if (mixerBoundsLocal_.isEmpty() || side == 0) return {};
        const float bottom = externalLane_.isEmpty() ? mixerBoundsLocal_.getBottom()
            : juce::jmin(mixerBoundsLocal_.getBottom(), externalLane_.getY());
        const auto tab = MixerCableGeometry::sideTab(mixerBoundsLocal_.getX(),
            mixerBoundsLocal_.getRight(), bottom, (float)getWidth(), side, source, hasGroupOnSide(side));
        return juce::Rectangle<float>(tab.x,tab.y,tab.w,tab.h)
            .getIntersection(getLocalBounds().toFloat());
    }

    juce::Rectangle<float> sourceHitBounds() const { return laneSocket(sourceSide_, true); }

    juce::Rectangle<float> getEndpointBounds(BubblegumOffscreenDetectionCore::Direction dir) const
    {
        return laneSocket(dir == BubblegumOffscreenDetectionCore::Direction::Left ? -1 : 1, false);
    }

    juce::Rectangle<float> getFlyoutWorkAreaLocal() const
    {
        auto screenBounds = getScreenBounds();
        auto* display = juce::Desktop::getInstance().getDisplays().getDisplayForRect(screenBounds, true);
        const auto workAreaScreen = display != nullptr ? display->userArea : screenBounds;

        const auto localTopLeft = getLocalPoint(nullptr, workAreaScreen.getTopLeft());
        const auto localBottomRight = getLocalPoint(nullptr, workAreaScreen.getBottomRight());
        const juce::Rectangle<float> localArea(
            (float)localTopLeft.x,
            (float)localTopLeft.y,
            (float)(localBottomRight.x - localTopLeft.x),
            (float)(localBottomRight.y - localTopLeft.y));

        // This is a child, so no part of its picker can paint outside the host.
        const auto host = getLocalBounds().toFloat();
        return localArea.isEmpty() ? host : host.getIntersection(localArea);
    }

    static ExternalFlyoutSide sideForDirection(
        BubblegumOffscreenDetectionCore::Direction direction) noexcept
    {
        return direction == BubblegumOffscreenDetectionCore::Direction::Left
            ? ExternalFlyoutSide::LeftOfMixer
            : ExternalFlyoutSide::RightOfMixer;
    }

    void updateHoverState(juce::Point<float> mousePos)
    {
        std::optional<BubblegumOffscreenDetectionCore::Direction> newHover;

        for (const auto& group : offscreenGroups_)
        {
            if (getEndpointBounds(group.direction).contains(mousePos))
            {
                newHover = group.direction;
                break;
            }
        }

        if (newHover != hoveredDirection_)
        {
            hoveredDirection_ = newHover;
            repaint();
        }
    }

    void handleEndpointClick(const BubblegumOffscreenDetectionCore::OffscreenGroup& group,
                            juce::Rectangle<float> endpointBounds)
    {
        // Toggle: if popup is already open for this direction, close it
        if (activePopup_ && activePopupDirection_ == group.direction)
        {
            closePopup();
            return;
        }

        closePopup();

        if (group.targets.size() == 1)
        {
            // Single target: auto-scroll directly
            DBG("[BubblegumOffscreenEndpoint] Single target, auto-scrolling to: " + group.targets[0].trackId);
            const auto id = group.targets[0].trackId;
            if (onScrollToTrack)
                onScrollToTrack(id);
        }
        else if (group.targets.size() > 1)
        {
            // Multiple targets: show picker popup
            DBG("[BubblegumOffscreenEndpoint] Multiple targets (" + juce::String((int)group.targets.size()) + "), showing picker");
            showTargetPicker(group, endpointBounds);
        }
    }

    void showTargetPicker(const BubblegumOffscreenDetectionCore::OffscreenGroup& group,
                         juce::Rectangle<float> anchorBounds)
    {
        activePopupDirection_ = group.direction;
        activePopup_ = std::make_unique<BubblegumOffscreenTargetPopup>(group);
        DBG("[BubblegumOffscreenEndpoint] Popup recreated");
        activePopup_->autoCloseOnTargetSelect = autoClosePopupOnTargetSelect_;

        activePopup_->onTargetSelected = [this](const TrackID& targetId)
        {
            DBG("[BubblegumOffscreenEndpoint] RowClick: autoScroll="
                + juce::String((int)autoScrollOnTargetSelect_)
                + " autoClose=" + juce::String((int)autoClosePopupOnTargetSelect_)
                + " target=" + targetId);
           #if JUCE_ANDROID || JUCE_IOS
            // The mobile picker is for navigation. Dismiss before scrolling,
            // since a synchronous refresh may replace all of its rows.
            const auto id = targetId;
            closePopup();
            if (onScrollToTrack) onScrollToTrack(id);
           #else
            if (autoScrollOnTargetSelect_ && onScrollToTrack)
            {
                const auto id = targetId;
                onScrollToTrack(id);
            }
            // Popup close is handled inside the popup based on autoCloseOnTargetSelect.
           #endif
        };

        activePopup_->onToggleSend = [this](const TrackID& targetId)
        {
            DBG("[BubblegumOffscreenEndpoint] Toggle send: " + targetId);
            if (onToggleSend)
                onToggleSend(targetId);
        };

        activePopup_->onDeleteSend = [this](const TrackID& targetId)
        {
            DBG("[BubblegumOffscreenEndpoint] Delete: " + targetId);
            // Check if this is a sidechain target — route to the correct remove API.
            bool isSC = false;
            for (const auto& group : offscreenGroups_)
                for (const auto& t : group.targets)
                    if (t.trackId == targetId) { isSC = t.hasSidechain; break; }

            if (bgV2_)
            {
                if (isSC)
                    bgV2_->removeSidechain(targetId);
                else if (onDeleteSend)
                    onDeleteSend(targetId);
            }
            else if (onDeleteSend)
            {
                onDeleteSend(targetId);
            }
        };

        activePopup_->onSetTapPoint = [this](const TrackID& targetId, TapPoint tap)
        {
            DBG("[BubblegumOffscreenEndpoint] SetTapPoint: " + targetId
                + " tap=" + juce::String((int)tap));
            if (bgV2_)
                bgV2_->setSidechainTapPoint(targetId, tap);
        };

        activePopup_->onClose = [this]()
        {
            closePopup();
        };

        if (!updatePopupPosition())
        {
            activePopup_.reset();
            activePopupDirection_.reset();
            return;
        }
        currentPopupPos_ = targetPopupPos_; // Snap instantly on open

        addAndMakeVisible(activePopup_.get());
        activePopup_->toFront(false);
       #if JUCE_ANDROID || JUCE_IOS
        activePopup_->setTopLeftPosition(targetPopupPos_.roundToInt());
       #else
        activePopup_->setTopLeftPosition(targetPopupPos_.roundToInt());
        activePopup_->setAlpha(0.0f);

        juce::Desktop::getInstance().getAnimator().animateComponent(
            activePopup_.get(),
            juce::Rectangle<int>(
                (int)targetPopupPos_.x,
                (int)targetPopupPos_.y,
                activePopup_->getWidth(),
                activePopup_->getHeight()),
            1.0f, 200, true, 1.0, 1.0);
       #endif

        DBG("[BubblegumOffscreenEndpoint] Popup opened at (" + juce::String(targetPopupPos_.x) + ", " + juce::String(targetPopupPos_.y) + ")");
    }

    bool updatePopupPosition()
    {
        if (!activePopup_ || !activePopupDirection_.has_value())
            return false;

        auto anchorBounds = getEndpointBounds(*activePopupDirection_);
        int popupW = activePopup_->getWidth();
        int popupH = activePopup_->getHeight();

        if (anchorBounds.isEmpty()) return false;
       #if !JUCE_ANDROID && !JUCE_IOS
        const auto placement = computeExternalFlyoutPlacement(
            mixerBoundsLocal_, anchorBounds,
            { (float)popupW, (float)popupH }, getFlyoutWorkAreaLocal(), 12.0f,
            sideForDirection(*activePopupDirection_));
        if (placement.valid)
        {
            targetPopupPos_ = placement.bounds.getPosition();
            return true;
        }
       #endif
        // Maximized mixers can consume every exterior margin. In that case a
        // scrollable list above the socket keeps all destinations reachable.
        auto safe = mixerBoundsLocal_.getIntersection(getLocalBounds().toFloat()).reduced(8.f);
        if (!externalLane_.isEmpty())
            safe = safe.withBottom(juce::jmin(safe.getBottom(), externalLane_.getY() - 4.f));
        // In the borderless fallback the tab is inset. Allow tapping the
        // same tab again to dismiss the picker even on a compact display.
        if (safe.intersects(anchorBounds))
        {
            if (*activePopupDirection_ == BubblegumOffscreenDetectionCore::Direction::Left)
                safe.removeFromLeft(juce::jmax(0.f, anchorBounds.getRight() + 2.f - safe.getX()));
            else
                safe.setRight(juce::jmin(safe.getRight(), anchorBounds.getX() - 2.f));
        }
        if (safe.getWidth() < 150.f || safe.getHeight() < 48.f) return false;
        popupW = juce::jmin(popupW, (int)safe.getWidth());
        popupH = juce::jmin(popupH, (int)safe.getHeight());
        if (activePopup_->getWidth() != popupW || activePopup_->getHeight() != popupH)
            activePopup_->setSize(popupW, popupH);
        targetPopupPos_ = {juce::jlimit(safe.getX(), safe.getRight() - popupW,
                                      anchorBounds.getCentreX() - popupW * .5f),
                           safe.getBottom() - popupH};
        return true;
    }

    void closePopup()
    {
        if (activePopup_)
        {
            DBG("[BubblegumOffscreenEndpoint] Popup closed explicitly");

            auto* popupPtr = activePopup_.get();
           #if JUCE_ANDROID || JUCE_IOS
            popupPtr->setVisible(false);
           #else
            juce::Desktop::getInstance().getAnimator().fadeOut(popupPtr, 150);
           #endif

            // Transfer ownership to a shared_ptr so the lambda is copy-constructible
            // (required by std::function / juce::Timer::callAfterDelay).
            std::shared_ptr<BubblegumOffscreenTargetPopup> sharedPopup(activePopup_.release());
            juce::Timer::callAfterDelay(160, [sharedPopup]() mutable {
                DBG("[BubblegumOffscreenEndpoint] activePopup reset/destroyed");
                sharedPopup.reset();
            });

            activePopupDirection_.reset();
            repaint();
        }
    }

    TrackID getEffectiveSourceId() const
    {
        if (bgV2_)
        {
            auto src = bgV2_->sourceSync.getSourceTrackId();
            if (src.isNotEmpty())
                return src;
        }
        // Fallback to selected track if no explicit Bubblegum source
        // if (mixerPanel_)
        //     return mixerPanel_->getEngine().getUIState().getPrimarySelectedTrack();
        return {};
    }

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(BubblegumOffscreenEndpointComponent)
};

} // namespace DAW

#pragma once
#include <JuceHeader.h>
#include "MobilePanelGeometry.h"
#include "SendTouchGesture.h"
#include "BubblegumGlass.h"
#include "../ThemeCore/Theme.h"
#include "../Bubblegum/BubblegumV2System.h"
#include "CursorThemeCore.h"
#include "ApexPresentationClock.h"

namespace DAW {

// ── BubblegumV2PanelUI ──────────────────────────────────────────────────────
// Floating send-only routing panel for the currently selected source track.
// Premium Bubblegum bubble material: dark translucent, pink glow, large radius.
// Feels like an extension of the Bubblegum orb — not a utility dialog.
class BubblegumV2PanelUI : public juce::Component,
                           public ApexPresentationClock::TickReceiver
{
public:
    static constexpr int kPanelW    = 306;   // wider to give right-side elements room
    static constexpr int kPanelH    = 380;
    static constexpr int kHeaderH   = 52;
    static constexpr int kRowH      = 45;
    static constexpr int kFullRowH  = 48;
    static constexpr float kCloseBtnSize = 30.f;

    /** Callback: panel's X button was clicked — MainComponent closes Bubblegum. */
    std::function<void()> onCloseRequested;
    /** Callback: a send was toggled/changed — MainComponent refreshes feedback. */
    std::function<void()> onSendChanged;
    /** Callback: returns true when the master track is the currently selected
     *  track — the master row then shows the same selection language as a
     *  regular selected track. */
    std::function<bool()> onIsMasterSelected;

    BubblegumV2PanelUI()
    {
        setOpaque(false);
        setInterceptsMouseClicks(true, true);
        viewport_.setScrollBarsShown(true, false);
        viewport_.setScrollBarThickness(10);
        viewport_.getVerticalScrollBar().setLookAndFeel(&scrollSkin_);
        viewport_.setViewedComponent(&content_, false);
        addAndMakeVisible(viewport_);
        ApexPresentationClock::instance().addReceiver(this);
        DBG("[BubblegumV2PanelUI] created (floating bubble style)");
    }

    ~BubblegumV2PanelUI() override
    {
        viewport_.getVerticalScrollBar().setLookAndFeel(nullptr);
        if (presentationUpdateActive_)
            ApexPresentationClock::instance().releaseContinuousUpdate(this);
        ApexPresentationClock::instance().removeReceiver(this);
    }

    // Mobile retains the Bubblegum Sends UI but must never open Matrix.
    void setPhonePresentation(bool isPhone)
    {
        if (phonePresentation_ == isPhone) return;
        phonePresentation_ = isPhone;
        eyeBtnPressed_ = false;
        closeBtnPressed_ = false;
        phoneCloseTap_.invalidate();
        if (phonePresentation_ && fullScreenMode_)
            toggleFullScreenMode();
        updateContentSize();
        repaint();
    }

    // Updated by MainComponent during every phone layout/orientation change.
    // The Sends window may float, but never across the persistent Transport.
    void setPhoneSafeInsets(int headerHeight, int transportHeight) noexcept
    {
        if (phonePresentation_ && (phoneSafeTop_ != headerHeight
                                   || phoneSafeBottom_ != transportHeight))
        {
            phoneCloseTap_.invalidate();
            closeBtnPressed_ = false;
        }
        phoneSafeTop_ = headerHeight;
        phoneSafeBottom_ = transportHeight;
    }

    void bind(BubblegumV2System* sys, TrackManager* tracks)
    {
        cancelSendGesture();
        bgV2_   = sys;
        tracks_ = tracks;
        DBG("[BubblegumV2PanelUI] bound bgV2=" + juce::String(sys != nullptr ? "OK" : "NULL")
            + " tracks=" + juce::String(tracks != nullptr ? "OK" : "NULL"));
    }

    /** Show with open animation near anchor point. */
    void showNear(juce::Point<int> anchorCentre)
    {
        cancelSendGesture();
        fullScreenMode_ = false;
        if (auto* parent = getParentComponent())
        {
            // Bounds are valid even when landscape height is below 380.
            const auto fitted = mobile::fitBubblegumSends(
                parent->getWidth(), parent->getHeight(),
                anchorCentre.x, anchorCentre.y, phonePresentation_,
                phoneSafeTop_, phoneSafeBottom_, kPanelW);
            if (fitted.width <= 0 || fitted.height <= 0)
                return;
            setBounds(fitted.x, fitted.y, fitted.width, fitted.height);
        }
        else
        {
            setBounds(0, 0, phonePresentation_ ? 360 : kPanelW,
                               phonePresentation_ ? 420 : kPanelH);
        }
        setVisible(true);
        toFront(true);
        // Start open animation
        animPhase_ = 0.f;
        animTarget_ = 1.f;
        requestPresentationUpdate();
        refresh();
        repaint();
        DBG("[BubblegumV2PanelUI] showNear anchor=" + anchorCentre.toString()
            + " bounds=" + getBounds().toString());
    }

    // Keep the dragged phone panel reachable after rotation / window resizing.
    void constrainPhonePanelToParent()
    {
        if (!phonePresentation_ || !isVisible()) return;
        if (auto* parent = getParentComponent())
        {
            const auto old = getBounds();
            const auto fitted = mobile::fitBubblegumSends(
                parent->getWidth(), parent->getHeight(),
                old.getRight() + 16, old.getBottom() - 20, true,
                phoneSafeTop_, phoneSafeBottom_);
            if (fitted.width > 0 && fitted.height > 0)
                setBounds(fitted.x, fitted.y, fitted.width, fitted.height);
            else
                setBounds({}); // No safe space: never intercept the Transport.
        }
    }

    /** Hide with close animation. */
    void hideAnimated()
    {
        cancelSendGesture();
        fullScreenMode_ = false;
        animTarget_ = 0.f;
        requestPresentationUpdate();
    }

    /** Refresh panel content from the current bgV2 state. */
    void refresh()
    {
        if (!bgV2_ || !tracks_) return;

        if (fullScreenMode_)
        {
            const int currentTrackCount = getFullTrackSignature();
            bool rebuiltRows = false;
            if (currentTrackCount != fullTrackCount_ || fullRows_.empty())
            {
                fullTrackCount_ = currentTrackCount;
                rebuildFullRows();
                lastSendStateHash_ = 0; // force repaint after rebuild
                rebuiltRows = true;
            }

            const int viewportW = viewport_.getWidth();
            const int viewportH = viewport_.getHeight();
            const bool viewportChanged = viewportW != lastFullViewportW_ || viewportH != lastFullViewportH_;
            if (rebuiltRows || viewportChanged || content_.getWidth() <= 0 || content_.getHeight() <= 0)
            {
                lastFullViewportW_ = viewportW;
                lastFullViewportH_ = viewportH;
                updateContentSize();
                repaint();
            }

            const std::size_t h = computeSendStateHash();
            if (h != lastSendStateHash_) { lastSendStateHash_ = h; content_.repaint(); }
            return;
        }

        auto newSourceId = bgV2_->sourceSync.getSourceTrackId();
        auto& newTargets = bgV2_->targetList.getTargets();

        bool needsRebuild = (newSourceId != sourceId_)
                         || (newTargets != targets_);

        if (needsRebuild)
        {
            cancelSendGesture();
            sourceId_ = newSourceId;
            targets_  = newTargets;

            targetNumbers_.clear();
            targetNames_.clear();
            targetColors_.clear();
            isMasterFlags_.clear();
            for (auto& tid : targets_)
            {
                // Master track lives outside the regular tracks_ array — look it up separately
                auto* t = tracks_->getTrack(tid);
                if (t == nullptr && tracks_->hasMasterTrack() && tracks_->getMasterTrack()->getID() == tid)
                    t = tracks_->getMasterTrack();

                targetNumbers_.push_back(tracks_->getTrackIndex(tid)+1);
                targetNames_.push_back(t ? t->getName() : tid);
                targetColors_.push_back(t ? t->getColor() : juce::Colours::grey);
                isMasterFlags_.push_back(t ? t->isMaster() : false);
            }

            auto* srcTrack = tracks_->getTrack(sourceId_);
            sourceName_ = srcTrack ? srcTrack->getName() : sourceId_;

            updateContentSize();
            lastSendStateHash_ = 0; // force repaint after rebuild
            repaint();
        }

        // Master-selected state: drives the master-row selection highlight.
        const bool masterSel = onIsMasterSelected ? onIsMasterSelected() : false;
        if (masterSel != masterSelected_)
        {
            masterSelected_ = masterSel;
            content_.repaint();
        }

        // Only repaint content when send/SC state actually changed
        const std::size_t h = computeSendStateHash();
        if (h != lastSendStateHash_) { lastSendStateHash_ = h; content_.repaint(); }
    }

    void resized() override
    {
        cancelSendGesture();
        pinPressed_ = false;
        // A phone rotation/resize must cancel any in-flight Sends close tap.
        if (phonePresentation_)
        {
            phoneCloseTap_.invalidate();
            closeBtnPressed_ = false;
        }
        auto b = getLocalBounds().reduced(fullScreenMode_ ? 5 : 11, 0);
        b.removeFromTop(fullScreenMode_ ? kHeaderH : kHeaderH + 28);
        b.removeFromBottom(fullScreenMode_ ? 9 : juce::jlimit(0, 28, b.getHeight()-rowHeight()));
        viewport_.setBounds(b);
        updateContentSize();
    }

    void paint(juce::Graphics& g) override
    {
        using namespace BubblegumGlass;
        lens(g,getLocalBounds().toFloat(),!fullScreenMode_);
        const auto eye=eyeBtnBounds();
        emblem(g,eye.reduced(eyeBtnPressed_?4.f:eyeBtnHovered_?0.f:1.f));
        const auto close=closeBtnBounds();
        const auto x=close.getCentreX(),y=close.getCentreY();
        const float r=closeBtnPressed_?4.7f:6.f;
        if(closeBtnHovered_ || closeBtnPressed_) glow(g,x,y,17.f,Ink(0x75ff249c));
        g.setColour(Ink(0xfffaf2ff));
        g.drawLine(x-r,y-r,x+r,y+r,1.45f); g.drawLine(x+r,y-r,x-r,y+r,1.45f);
        const auto pin=pinBounds();
        const float px=pin.getCentreX(),py=pin.getCentreY();
        if(isAlwaysOnTop()) glow(g,px,py,16.f,Ink(0x9c03dcff));
        juce::Path path;
        path.startNewSubPath(px-4.5f,py-6.f); path.lineTo(px+4.5f,py-6.f);
        path.lineTo(px+3.f,py-4.f); path.lineTo(px+3.f,py); path.lineTo(px+6.f,py+3.f);
        path.lineTo(px-6.f,py+3.f); path.lineTo(px-3.f,py); path.lineTo(px-3.f,py-4.f); path.closeSubPath();
        g.setColour(Ink(isAlwaysOnTop()?0xff76fdff:0xffeadfff));
        if (isAlwaysOnTop()) g.fillPath(path);
        g.strokePath(path,juce::PathStrokeType(1.2f));
        g.drawLine(px,py+3.f,px,py+8.f,1.3f);

        const int titleLeft=juce::roundToInt(eye.getRight()+2.f);
        const int titleRight=juce::roundToInt(pin.getX())-1;
        g.setColour(juce::Colours::white);
        g.setFont(juce::Font(juce::FontOptions(getWidth()>=292?15.f:13.f,juce::Font::bold)));
        g.drawFittedText(fullScreenMode_?"BUBBLEGUM MATRIX":"BUBBLEGUM SENDS",
                         titleLeft,11,juce::jmax(1,titleRight-titleLeft),22,juce::Justification::centredLeft,1,.72f);
        g.setColour(Ink(0xffdfd4ed));
        g.setFont(juce::Font(juce::FontOptions(12.5f)));
        if (fullScreenMode_)
            g.drawText("All tracks",titleLeft,31,juce::jmax(1,titleRight-titleLeft),16,juce::Justification::centredLeft);
        else
        {
            g.drawText("Source",18,35,43,19,juce::Justification::centredLeft);
            g.setColour(Ink(0xffff44be)); g.fillRect(63.f,38.f,1.1f,13.f);
            g.setColour(juce::Colours::white);
            g.setFont(juce::Font(juce::FontOptions(16.f,juce::Font::bold)));
            g.drawText(sourceName_.isEmpty()?juce::String("-"):sourceName_,72,34,
                       juce::jmax(1,titleRight-72-(masterSelected_?23:0)),21,juce::Justification::centredLeft,true);
            if(masterSelected_) drawCrownBadge(g,Box(float(titleRight-21),34.f,19.f,19.f));
            labels(g,Box(float(viewport_.getX()),57.f,float(content_.getWidth()),22.f));
        }
        const float lineY=fullScreenMode_?49.f:56.f;
        juce::ColourGradient line(Ink(0xffff22b6),17.f,lineY,Ink(0x55159aff),float(getWidth()-17),lineY,false);
        line.addColour(.45,Ink(0xffc554ff));
        g.setGradientFill(line);g.fillRect(15.f,lineY,float(getWidth()-30),1.f);
        glow(g,50.f,lineY,6.f,Ink(0xa7ef249a));
    }

    void paintContent(juce::Graphics& g, int width, int /*height*/)
    {
        if(fullScreenMode_) { paintFullScreenContent(g,width); return; }
        if(!bgV2_) return;
        const int h=rowHeight();
        const auto clip=g.getClipBounds();
        const int end=juce::jmin(int(targets_.size()),(clip.getBottom()+h-1)/h);
        for(int i=juce::jmax(0,clip.getY()/h);i<end;++i)
        {
            const auto idx=size_t(i);
            const auto& tid=targets_[idx];
            const bool exists=bgV2_->hasSendTo(tid);
            const bool animate=pulsePhase_<1.f && pulseSource_==sourceId_ && pulseTarget_==tid;
            BubblegumGlass::row(g,{0.f,float(i*h),float(width),float(h)},targetNames_[idx],
                targetNumbers_[idx],targetColors_[idx],
                {exists,exists && bgV2_->isSendActive(tid),bgV2_->isSidechainActive(tid),
                 isLevelDragging(i,false),hoveredRow_==i,masterSelected_ && isMasterFlags_[idx],
                 exists?bgV2_->getSendLevelTo(tid):0.f,animate?pulsePhase_:1.f,pulseCreating_});
        }
    }

    juce::Rectangle<float> pinBounds() const
    {
        return {closeBtnHitBounds().getX()-38.f,12.f,38.f,38.f};
    }

    void mouseDown(const juce::MouseEvent& e) override
    {
        if (phonePresentation_)
            phoneCloseTap_.invalidate();
        if (!phonePresentation_ && eyeBtnBounds().contains(e.position))
        {
            eyeBtnPressed_ = true;
            repaint();
            return;
        }
        // Close button hit test
        if (closeBtnHitBounds().contains(e.position))
        {
            closeBtnPressed_ = true;
            if (phonePresentation_)
                phoneCloseTap_.begin(1);
            repaint();
            return;
        }
        if(pinBounds().contains(e.position))
        {
            pinPressed_=true;
            return;
        }
        if (e.y <= kHeaderH)
        {
            isDragging_ = true;
            dragger_.startDraggingComponent(this, e);
        }
    }
    void mouseDrag(const juce::MouseEvent& e) override
    {
        if (phonePresentation_ && closeBtnPressed_)
            phoneCloseTap_.move(e.getDistanceFromDragStartX(),
                                e.getDistanceFromDragStartY());
        if (isDragging_)
            dragger_.dragComponent(this, e, nullptr);
    }
    void mouseUp(const juce::MouseEvent& e) override
    {
        if (pinPressed_)
        {
            pinPressed_=false;
            if(pinBounds().contains(e.position) && !e.mouseWasDraggedSinceMouseDown())
                setAlwaysOnTop(!isAlwaysOnTop());
            repaint();
            return;
        }
        if (eyeBtnPressed_)
        {
            eyeBtnPressed_ = false;
            if (!phonePresentation_ && eyeBtnBounds().contains(e.position))
                toggleFullScreenMode();
            repaint();
            return;
        }
        if (closeBtnPressed_)
        {
            closeBtnPressed_ = false;
            const bool releasedInside = closeBtnHitBounds().contains(e.position);
            const bool activate = phonePresentation_
                ? phoneCloseTap_.release(releasedInside ? 1 : 0,
                                         e.getDistanceFromDragStartX(),
                                         e.getDistanceFromDragStartY())
                : releasedInside;
            if (activate)
            {
                DBG("[BubblegumV2PanelUI] X close button clicked");
                if (onCloseRequested) onCloseRequested();
            }
            repaint();
            return;
        }
        // The dragger intentionally has no desktop bounds constrainer, but
        // on a phone a released panel must never strand its close button
        // outside the activity (including after a gesture near a screen edge).
        if (isDragging_ && phonePresentation_)
            constrainPhonePanelToParent();
        isDragging_ = false;
    }
    void mouseMove(const juce::MouseEvent& e) override
    {
        // Repaint header for close button hover state
        bool overClose = closeBtnHitBounds().contains(e.position);
        bool overEye = !phonePresentation_ && eyeBtnBounds().contains(e.position);
        if (overClose != closeBtnHovered_ || overEye != eyeBtnHovered_)
        {
            closeBtnHovered_ = overClose;
            eyeBtnHovered_ = overEye;
            repaint(juce::Rectangle<int>(0, 0, getWidth(), kHeaderH));
        }
        setMouseCursor(DAW::CursorThemeCore::getStandard(
            overClose || overEye || (e.y <= kHeaderH)
                ? juce::MouseCursor::PointingHandCursor
                : juce::MouseCursor::NormalCursor));
    }

    // ── Content mouse handling ───────────────────────────────────────────
    // One gesture path handles compact Sends and the desktop matrix. Never
    // change routing on mouseDown: the press may become a drag or a scroll.
    enum class RouteHit { None, Sidechain, Knob, Remove };

    struct RoutePress
    {
        TrackID source, target;
        int row = -1, card = -1, scrollStart = 0;
        bool full = false, master = false, exists = false, secondary = false;
        bool editing = false, secondTap = false;
        float initialLevel = 0.f;
        RouteHit hit = RouteHit::None;
        SendTouchGesture gesture;
        const char* label() const noexcept { return master ? "Adjust Master Route Level" : "Adjust Send Level"; }
    } press_;

    // Keep the first release pending only for an existing knob. A second
    // press claims it before any audio change. Only a clean second release
    // resets the level. A second press dragged instead adjusts normally.
    struct PendingTap
    {
        TrackID source, target;
        bool full = false, touch = false, active = false;
        int row = -1;
        bool justCreated = false;
    } pending_;
    unsigned tapSerial_ = 0;

    void discardPendingTap()
    {
        ++tapSerial_;
        pending_ = {};
    }

    void finishPendingTap()
    {
        const auto tap = pending_;
        discardPendingTap();
        if (tap.justCreated || !routeStillCurrent(tap.source, tap.target, tap.row, tap.full)
            || !bgV2_->hasSendFromTo(tap.source, tap.target)
            || tap.active != bgV2_->isSendActiveFromTo(tap.source, tap.target)) return;
        bgV2_->toggleSendActiveFrom(tap.source, tap.target);
        refresh();
        if (onSendChanged) onSendChanged();
    }

    void rememberTap(const RoutePress& p, bool touch)
    {
        pending_ = { p.source, p.target, p.full, touch,
                     bgV2_->isSendActiveFromTo(p.source, p.target), p.row, !p.exists };
        const auto serial = ++tapSerial_;
        juce::Component::SafePointer<BubblegumV2PanelUI> safe(this);
        juce::Timer::callAfterDelay(juce::MouseEvent::getDoubleClickTimeout(), [safe, serial]()
        {
            if (safe != nullptr && safe->tapSerial_ == serial)
                safe->finishPendingTap();
        });
    }

    bool isLevelDragging(int row, bool full) const noexcept
    {
        return press_.editing && press_.row == row && press_.full == full;
    }

    void cancelSendGesture()
    {
        discardPendingTap();
        const bool editing = press_.editing;
        const auto* label = press_.label();
        press_ = {};
        scrollbarDragCardIndex_ = -1;
        if (editing && bgV2_)
        {
            bgV2_->commitContinuousTopologyGesture(label);
            content_.repaint();
        }
    }

    RouteHit routeHit(juce::Point<int> pt, int row, bool touch) const
    {
        const int width = content_.getWidth();
        if (fullScreenMode_)
        {
            if (row < 0 || row != fullRowAt(pt)) return RouteHit::None;
            if (isFullSCHit(pt, row, width)) return RouteHit::Sidechain;
            if (isFullTrashHit(pt.toFloat(), row, width)) return RouteHit::Remove;
            if (isFullKnobHit(pt, row, width, touch)) return RouteHit::Knob;
        }
        else
        {
            if (pt.y < 0 || row < 0 || row >= (int)targets_.size() || pt.y / rowHeight() != row)
                return RouteHit::None;
            if (isSCBtnHit(pt, row, width)) return RouteHit::Sidechain;
            if (isNearTrash(pt.toFloat(), row, width)) return RouteHit::Remove;
            if (isKnobHit(pt, row, width, touch)) return RouteHit::Knob;
        }
        return RouteHit::None;
    }

    bool routeStillCurrent(const TrackID& src, const TrackID& dst, int index, bool full) const
    {
        if (!bgV2_ || src.isEmpty() || dst.isEmpty() || index < 0 || full != fullScreenMode_)
            return false;
        const auto i = size_t(index);
        if (full)
            return i < fullRows_.size() && src == fullRows_[i].sourceId && dst == fullRows_[i].targetId;
        return src == sourceId_ && src == bgV2_->sourceSync.getSourceTrackId()
            && i < targets_.size() && dst == targets_[i];
    }

    bool sameRoute() const
    {
        return routeStillCurrent(press_.source, press_.target, press_.row, press_.full);
    }

    void contentMouseDown(const juce::MouseEvent& e)
    {
        if (!bgV2_ || e.mods.isMiddleButtonDown()) return;
        if (press_.gesture.active())
        {
            cancelSendGesture();
            return;
        }
        const auto pt = e.getPosition(), screen = e.getScreenPosition();
        auto& p = press_;
        p.full = fullScreenMode_;
        p.secondary = e.mods.isRightButtonDown();
        p.card = p.full ? fullCardAt(pt) : -1;
        if (p.card >= 0 && fullCards_[(size_t)p.card].maxScroll <= 0)
            p.card = -1;
        p.scrollStart = p.card >= 0 ? fullCards_[(size_t)p.card].scrollY : viewport_.getViewPositionY();
        scrollbarDragCardIndex_ = p.full ? fullScrollbarCardAt(pt) : -1;
        p.row = p.full ? fullRowAt(pt) : pt.y / rowHeight();
        if (scrollbarDragCardIndex_ < 0)
            p.hit = routeHit(pt, p.row, e.source.isTouch());
        if (p.hit != RouteHit::None)
        {
            const auto i = (size_t)p.row;
            p.source = p.full ? fullRows_[i].sourceId : sourceId_;
            p.target = p.full ? fullRows_[i].targetId : targets_[i];
            p.master = p.full ? fullRows_[i].targetIsMaster : isMasterFlags_[i];
            p.exists = bgV2_->hasSendFromTo(p.source, p.target);
            if (p.exists && p.hit == RouteHit::Knob)
                p.initialLevel = bgV2_->getSendLevelFromTo(p.source, p.target);
        }
        if (!pending_.target.isEmpty())
        {
            const bool same = pending_.full == p.full && pending_.source == p.source
                && pending_.target == p.target;
            p.secondTap = same && p.exists && !p.secondary && p.hit == RouteHit::Knob
                && pending_.row == p.row && pending_.touch == e.source.isTouch()
                && pending_.active == bgV2_->isSendActiveFromTo(p.source, p.target);
            if (p.secondTap || (same && p.hit == RouteHit::Remove))
                discardPendingTap();
            else
                finishPendingTap();
        }
        p.gesture.begin(e.source.getIndex(), screen.x, screen.y,
                        p.hit == RouteHit::Knob && p.exists && !p.secondary, e.source.isTouch());
    }

    void contentMouseDrag(const juce::MouseEvent& e)
    {
        auto& p = press_;
        const auto screen = e.getScreenPosition();
        if (!p.gesture.move(e.source.getIndex(), screen.x, screen.y) || p.secondary) return;
        const int dy = p.gesture.deltaY(screen.y);
        if (p.gesture.level())
        {
            if (!p.gesture.adjusting()) return;
            if (!sameRoute() || !bgV2_->hasSendFromTo(p.source, p.target))
            {
                cancelSendGesture();
                return;
            }
            if (!p.editing)
            {
                p.editing = true;
                bgV2_->beginContinuousTopologyGesture(p.label());
            }
            // Gain and bypass are independent, including on a paused send.
            const auto level = juce::jlimit(0.f, 2.f, p.initialLevel - (float)dy * 0.005f);
            if (bgV2_->getSendLevelFromTo(p.source, p.target) != level)
                bgV2_->setSendLevelFrom(p.source, p.target, level);
            content_.repaint();
            return;
        }
        if (!p.gesture.moved()) return;
        if (p.card >= 0 && p.card < (int)fullCards_.size())
        {
            auto& card = fullCards_[(size_t)p.card];
            int delta = -dy;
            if (scrollbarDragCardIndex_ >= 0)
            {
                const float height = (float)card.rowsBounds.getHeight() - 8.f;
                const float thumb = juce::jmax(18.f, height * (float)card.visibleRows / (float)juce::jmax(1, card.rowCount));
                if (height <= thumb) return;
                delta = juce::roundToInt((float)dy * (float)card.maxScroll / (height - thumb));
            }
            else if (!e.source.isTouch()) return;
            card.scrollY = juce::jlimit(0, card.maxScroll, p.scrollStart + delta);
            layoutFullCardRows(p.card);
            content_.repaint(card.bounds.expanded(2));
        }
        else if (e.source.isTouch())
            viewport_.setViewPosition(viewport_.getViewPositionX(), p.scrollStart - dy);
    }

    void contentMouseUp(const juce::MouseEvent& e)
    {
        const auto screen = e.getScreenPosition();
        auto& g = press_.gesture;
        const auto release = g.release(e.source.getIndex(), screen.x, screen.y);
        if (release == SendTouchGesture::Release::Ignore) return;
        const bool activate = g.mayActivate(release, e.mouseWasDraggedSinceMouseDown())
            && press_.hit != RouteHit::None && sameRoute()
            && routeHit(e.getPosition(), press_.row, e.source.isTouch()) == press_.hit;
        const auto p = press_; // topology notifications may synchronously rebuild the rows
        cancelSendGesture();
        if (!activate) return;

        if (p.hit == RouteHit::Sidechain)
        {
            // Off removes the active edge. A legacy inactive edge reads as Off
            // and its first tap restores its existing plugin and bus settings.
            if (p.secondary || bgV2_->isSidechainActiveFromTo(p.source, p.target))
            {
                if (!bgV2_->hasSidechainFromTo(p.source, p.target)) return;
                bgV2_->removeSidechainFrom(p.source, p.target);
            }
            else
                bgV2_->handleSidechainTapFrom(p.source, p.target);
        }
        else
        {
            if (p.secondary || p.exists != bgV2_->hasSendFromTo(p.source, p.target)) return;
            if (p.hit == RouteHit::Remove)
            {
                if (!p.exists) return;
                bgV2_->removeSendFrom(p.source, p.target);
            }
            else if (p.exists)
            {
                if (!p.secondTap)
                {
                    rememberTap(p, e.source.isTouch());
                    return;
                }
                constexpr float unity = 1.f; // routing gain, 0.0 dB
                if (bgV2_->getSendLevelFromTo(p.source, p.target) != unity)
                {
                    bgV2_->beginContinuousTopologyGesture("Reset Send Level");
                    bgV2_->setSendLevelFrom(p.source, p.target, unity);
                    bgV2_->commitContinuousTopologyGesture("Reset Send Level");
                }
            }
            else
                bgV2_->handleTargetTapFrom(p.source, p.target);
            if (p.exists != bgV2_->hasSendFromTo(p.source, p.target))
            {
                triggerSendPulse(p.source, p.target, !p.exists);
                // Double-tapping a hollow ring must leave the new route on.
                if (!p.exists) rememberTap(p, e.source.isTouch());
            }
        }
        refresh();
        if (onSendChanged) onSendChanged();
    }

    void contentMouseMove(const juce::MouseEvent& e)
    {
        if (fullScreenMode_)
        {
            fullMousePos_ = e.getPosition().toFloat();
            fullHoveredRow_ = fullRowAt(e.getPosition());
            content_.repaint();
            return;
        }

        mousePos_ = e.getPosition().toFloat();
        int row = e.getPosition().y / rowHeight();
        if (row != hoveredRow_)
        {
            hoveredRow_ = (row >= 0 && row < (int)targets_.size()) ? row : -1;
        }
        content_.repaint();
    }

    void contentMouseExit()
    {
        if (fullScreenMode_)
        {
            fullMousePos_ = { -1000.f, -1000.f };
            fullHoveredRow_ = -1;
            content_.repaint();
            return;
        }

        mousePos_   = { -1000.f, -1000.f };
        hoveredRow_ = -1;
        content_.repaint();
    }

    void contentMouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
    {
        if (press_.gesture.active()) return;
        const int cardIndex = fullScreenMode_ ? fullCardAt(e.getPosition()) : -1;
        if (cardIndex < 0 || fullCards_[(size_t)cardIndex].maxScroll <= 0 || wheel.deltaY == 0.f)
        {
            viewport_.mouseWheelMove(e.getEventRelativeTo(&viewport_), wheel);
            return;
        }

        auto& card = fullCards_[(size_t)cardIndex];

        const int delta = juce::roundToInt(-wheel.deltaY * 120.0f);
        const int fallbackDelta = wheel.deltaY < 0.0f ? 36 : -36;
        card.scrollY = juce::jlimit(0, card.maxScroll, card.scrollY + (delta != 0 ? delta : fallbackDelta));
        layoutFullCardRows(cardIndex);
        fullHoveredRow_ = fullRowAt(e.getPosition());
        content_.repaint(card.bounds.expanded(2));
    }

private:
    BubblegumV2System* bgV2_   = nullptr;
    TrackManager*      tracks_ = nullptr;

    struct FullRow
    {
        TrackID sourceId;
        TrackID targetId;
        juce::String sourceName;
        juce::String targetName;
        bool targetIsMaster = false;
        int number = 0;
        juce::Colour tint { 0xfffb329a };
        juce::Rectangle<int> bounds;
        juce::Rectangle<int> rawBounds;
        int cardIndex = -1;
        bool visible = true;
    };

    struct FullCard
    {
        TrackID sourceId;
        juce::String sourceName;
        juce::Rectangle<int> bounds;
        int firstRow = 0;
        int rowCount = 0;
        int scrollY = 0;
        int maxScroll = 0;
        int visibleRows = 0;
        juce::Rectangle<int> rowsBounds;
    };

    TrackID                   sourceId_;
    juce::String              sourceName_;
    std::vector<TrackID>      targets_;
    std::vector<int> targetNumbers_;
    std::vector<juce::String> targetNames_;
    std::vector<juce::Colour> targetColors_;
    std::vector<bool>         isMasterFlags_;
    bool                      masterSelected_ = false;

    int   hoveredRow_     = -1;
    juce::Point<float> mousePos_ { -1000.f, -1000.f };

    bool phonePresentation_ = false;
    int phoneSafeTop_ = 0;
    int phoneSafeBottom_ = 0;
    bool fullScreenMode_ = false;
    juce::Rectangle<int> compactBoundsBeforeFull_;
    TrackID compactSourceBeforeFull_;
    std::vector<FullRow> fullRows_;
    std::vector<FullCard> fullCards_;
    std::vector<std::pair<TrackID, int>> pendingFullCardScroll_;
    int fullContentH_ = 0;
    int fullTrackCount_ = -1;
    int fullHoveredRow_ = -1;
    juce::Point<float> fullMousePos_ { -1000.f, -1000.f };

    // Scrollbar drag state
    int scrollbarDragCardIndex_ = -1;
    // Drag-to-move
    bool isDragging_ = false;
    juce::ComponentDragger dragger_;

    // Close button state
    bool pinPressed_ = false;
    bool closeBtnPressed_ = false;
    mobile::PhoneChromeTapState phoneCloseTap_;
    bool closeBtnHovered_ = false;
    bool eyeBtnPressed_ = false;
    bool eyeBtnHovered_ = false;

    // ── Send-state hash for repaint gating ───────────────────────────────
    // Covers all values paintContent reads per-row. Only repaint when changed.
    std::size_t lastSendStateHash_ = 0;
    int lastFullViewportW_ = -1;
    int lastFullViewportH_ = -1;

    std::size_t computeSendStateHash() const noexcept
    {
        if (!bgV2_) return 0;
        if (fullScreenMode_)
        {
            std::size_t h = std::hash<int>{}((int)fullRows_.size());
            for (const auto& rowInfo : fullRows_)
            {
                if (!rowInfo.visible)
                    continue;

                const bool hasSend  = bgV2_->hasSendFromTo(rowInfo.sourceId, rowInfo.targetId);
                const bool active   = hasSend && bgV2_->isSendActiveFromTo(rowInfo.sourceId, rowInfo.targetId);
                const float level   = hasSend ? bgV2_->getSendLevelFromTo(rowInfo.sourceId, rowInfo.targetId) : 0.f;
                const bool hasSC    = bgV2_->hasSidechainFromTo(rowInfo.sourceId, rowInfo.targetId);
                const bool scActive = hasSC && bgV2_->isSidechainActiveFromTo(rowInfo.sourceId, rowInfo.targetId);
                const int levelQ    = (int)(level * 1000.f);

                std::size_t row = std::hash<std::string>{}(rowInfo.sourceId.toStdString());
                row ^= std::hash<std::string>{}(rowInfo.targetId.toStdString()) + 0x9e3779b9 + (row << 6) + (row >> 2);
                row ^= std::hash<int>{}((int)hasSend | ((int)active << 1) | ((int)hasSC << 2) | ((int)scActive << 3));
                row ^= std::hash<int>{}(levelQ);
                h ^= row + 0x9e3779b9 + (h << 6) + (h >> 2);
            }
            return h;
        }

        std::size_t h = std::hash<std::string>{}(sourceId_.toStdString());
        h ^= std::hash<size_t>{}(targets_.size()) + 0x9e3779b9 + (h << 6) + (h >> 2);
        for (const auto& tid : targets_)
        {
            bool hasSend  = bgV2_->hasSendTo(tid);
            bool active   = hasSend && bgV2_->isSendActive(tid);
            float level   = hasSend ? bgV2_->getSendLevelTo(tid) : 0.f;
            bool hasSC    = bgV2_->hasSidechainTo(tid);
            bool scActive = hasSC && bgV2_->isSidechainActive(tid);
            int levelQ    = (int)(level * 1000.f);
            std::size_t row = std::hash<std::string>{}(tid.toStdString());
            row ^= std::hash<int>{}((int)hasSend | ((int)active << 1) | ((int)hasSC << 2) | ((int)scActive << 3));
            row ^= std::hash<int>{}(levelQ);
            h ^= row + 0x9e3779b9 + (h << 6) + (h >> 2);
        }
        return h;
    }

    int rowHeight() const noexcept { return phonePresentation_ ? 52 : kRowH; }

    // ── Layout helpers (must match paintContent) ─────────────────────────
    static bool controlHit(juce::Point<float> pt, juce::Rectangle<float> b, RouteHit what) noexcept
    {
        if(!b.contains(pt)) return false;
        const auto c=BubblegumGlass::columns(b.getWidth());
        const float cx=what==RouteHit::Knob ? c.knob : what==RouteHit::Sidechain ? c.sc : c.erase;
        return std::abs(pt.x-b.getX()-cx)<c.hitHalf;
    }

    juce::Rectangle<float> smallRow(int row,int width) const noexcept
    {
        return {0.f,float(row*rowHeight()),float(width),float(rowHeight())};
    }

    bool isKnobHit(juce::Point<int> pt,int row,int w,bool = false) const noexcept
    { return controlHit(pt.toFloat(),smallRow(row,w),RouteHit::Knob); }

    bool isSCBtnHit(juce::Point<int> pt,int row,int w) const noexcept
    { return controlHit(pt.toFloat(),smallRow(row,w),RouteHit::Sidechain); }

    bool isNearTrash(juce::Point<float> pt,int row,int w) const noexcept
    { return controlHit(pt,smallRow(row,w),RouteHit::Remove); }

    void toggleFullScreenMode()
    {
        cancelSendGesture();
        if (phonePresentation_ && !fullScreenMode_)
            return; // protect even future programmatic entry points
        if (!fullScreenMode_)
        {
            compactBoundsBeforeFull_ = getBounds();
            compactSourceBeforeFull_ = bgV2_ ? bgV2_->sourceSync.getSourceTrackId() : TrackID();
            fullScreenMode_ = true;
            fullTrackCount_ = getFullTrackSignature();
            rebuildFullRows();
            if (auto* parent = getParentComponent())
                setBounds(parent->getLocalBounds().reduced(18));
            resized();
            toFront(true);
        }
        else
        {
            fullScreenMode_ = false;
            fullRows_.clear();
            fullCards_.clear();
            if (bgV2_ && compactSourceBeforeFull_.isNotEmpty())
                bgV2_->onTrackSelected(compactSourceBeforeFull_);
            if (!compactBoundsBeforeFull_.isEmpty())
                setBounds(compactBoundsBeforeFull_);
            refresh();
        }
        repaint();
    }

    void rebuildFullRows()
    {
        cancelSendGesture();
        std::vector<std::pair<TrackID, int>> previousScroll;
        for (const auto& card : fullCards_)
            previousScroll.push_back({ card.sourceId, card.scrollY });

        fullRows_.clear();
        fullCards_.clear();
        fullContentH_ = 0;
        if (!tracks_) return;

        std::vector<Track*> sources;
        sources.reserve((size_t)tracks_->getNumTracks());
        for (int i = 0; i < tracks_->getNumTracks(); ++i)
            if (auto* source = tracks_->getTrack(i))
                sources.push_back(source);

        auto addTargetRows = [this](Track& source)
        {
            if (auto* master = tracks_->getMasterTrack())
            {
                if (master->getID() != source.getID())
                    fullRows_.push_back({ source.getID(), master->getID(), source.getName(), master->getName(), true, 0, master->getColor() });
            }

            for (int targetIndex = 0; targetIndex < tracks_->getNumTracks(); ++targetIndex)
            {
                auto* target = tracks_->getTrack(targetIndex);
                if (target && target->getID() != source.getID())
                    fullRows_.push_back({ source.getID(), target->getID(), source.getName(), target->getName(), false, targetIndex+1, target->getColor() });
            }
        };

        for (auto* source : sources)
            if (source)
                addTargetRows(*source);

        fullTrackCount_ = getFullTrackSignature();
        pendingFullCardScroll_ = std::move(previousScroll);
    }

    void rebuildFullLayout(int width)
    {
        const int currentTrackCount = getFullTrackSignature();
        if (fullRows_.empty() || currentTrackCount != fullTrackCount_)
        {
            fullTrackCount_ = currentTrackCount;
            rebuildFullRows(); // saves scrollY into pendingFullCardScroll_
        }
        else
        {
            // Track count unchanged — preserve current scroll before clearing
            pendingFullCardScroll_.clear();
            for (const auto& card : fullCards_)
                pendingFullCardScroll_.push_back({ card.sourceId, card.scrollY });
        }

        fullCards_.clear();
        if (fullRows_.empty())
        {
            fullContentH_ = 0;
            return;
        }

        const int visibleRows = getVisibleRowsPerFullCard();
        const int cardW = juce::jlimit(184, 286, width-32);
        const int gapX = 16;
        const int gapY = 16;
        const int headerH = 40;
        const int rowH = kFullRowH;
        const int inX = 16;
        int currentX = inX;
        int currentY = 16;
        int maxH = 0;

        int i = 0;
        while (i < (int)fullRows_.size())
        {
            TrackID currentSource = fullRows_[(size_t)i].sourceId;
            int startRow = i;
            while (i < (int)fullRows_.size() && fullRows_[(size_t)i].sourceId == currentSource)
                i++;
            int rowCount = i - startRow;
            int shownRows = juce::jmin(rowCount, visibleRows);
            int cardH = headerH + shownRows * rowH + 12;

            if (currentX + cardW > width - 16 && currentX > inX)
            {
                currentX = inX;
                currentY += maxH + gapY;
                maxH = 0;
            }

            FullCard card;
            card.sourceId = currentSource;
            card.sourceName = fullRows_[(size_t)startRow].sourceName;
            card.bounds = { currentX, currentY, cardW, cardH };
            card.firstRow = startRow;
            card.rowCount = rowCount;
            card.visibleRows = shownRows;
            card.rowsBounds = { currentX, currentY + headerH, cardW, shownRows * rowH };
            card.maxScroll = juce::jmax(0, rowCount * rowH - shownRows * rowH);
            int preservedScroll = 0;
            for (const auto& storedScroll : pendingFullCardScroll_)
            {
                if (storedScroll.first == currentSource)
                {
                    preservedScroll = storedScroll.second;
                    break;
                }
            }
            card.scrollY = juce::jlimit(0, card.maxScroll, preservedScroll);
            fullCards_.push_back(card);

            layoutFullCardRows((int)fullCards_.size() - 1);

            currentX += cardW + gapX;
            maxH = juce::jmax(maxH, cardH);
        }

        pendingFullCardScroll_.clear();
        fullContentH_ = currentY + maxH + gapY + 16;
    }

    int fullRowAt(juce::Point<int> pt) const noexcept
    {
        for (int i = 0; i < (int)fullRows_.size(); ++i)
            if (fullRows_[(size_t)i].visible && fullRows_[(size_t)i].bounds.contains(pt))
                return i;
        return -1;
    }

    int fullCardAt(juce::Point<int> pt) const noexcept
    {
        for (int i = 0; i < (int)fullCards_.size(); ++i)
            if (fullCards_[(size_t)i].bounds.contains(pt))
                return i;
        return -1;
    }

    int getVisibleRowsPerFullCard() const noexcept
    {
        const int totalTracks = tracks_ ? tracks_->getNumTracks() : 0;
        if (totalTracks <= 9)  return 9;
        if (totalTracks <= 12) return 8;
        if (totalTracks <= 16) return 7;
        return 6;
    }

    int getFullTrackSignature() const noexcept
    {
        if (!tracks_)
            return 0;

        int signature = tracks_->getNumTracks() * 31;
        if (tracks_->hasMasterTrack())
            signature += 1;
        return signature;
    }

    void layoutFullCardRows(int cardIndex)
    {
        if (cardIndex < 0 || cardIndex >= (int)fullCards_.size())
            return;

        auto& card = fullCards_[(size_t)cardIndex];
        const int rowH = kFullRowH;
        const int visibleTop = card.rowsBounds.getY();
        const int visibleBottom = card.rowsBounds.getBottom();

        for (int r = card.firstRow; r < card.firstRow + card.rowCount && r < (int)fullRows_.size(); ++r)
        {
            const int localRow = r - card.firstRow;
            const int y = visibleTop + localRow * rowH - card.scrollY;
            auto& row = fullRows_[(size_t)r];
            row.cardIndex = cardIndex;
            row.rawBounds = { card.bounds.getX(), y, card.bounds.getWidth(), rowH };
            row.bounds = row.rawBounds.getIntersection(card.rowsBounds);
            row.visible = row.bounds.getHeight() >= rowH / 2 && y >= visibleTop - rowH && y < visibleBottom;
        }
    }

    void updateContentSize()
    {
        auto contentW = juce::jmax(1, viewport_.getWidth()
            - (viewport_.isVerticalScrollBarShown() ? viewport_.getScrollBarThickness() : 0));
        if (fullScreenMode_)
            rebuildFullLayout(contentW);

        int contentH = fullScreenMode_
            ? juce::jmax(fullContentH_, viewport_.getHeight())
            : juce::jmax((int)targets_.size() * rowHeight(), viewport_.getHeight());
        content_.setSize(contentW, contentH);
    }


    void paintFullScreenContent(juce::Graphics& g, int width)
    {
        if (!bgV2_ || !tracks_) return;
        if (fullRows_.empty() || fullCards_.empty())
            rebuildFullLayout(width);

        for (const auto& card : fullCards_)
        {
            if(!g.getClipBounds().intersects(card.bounds)) continue;
            const auto box=card.bounds.toFloat();
            g.setColour(juce::Colour(0xf9111023)); g.fillRoundedRectangle(box,10.f);
            g.setGradientFill(juce::ColourGradient(juce::Colour(0xcaee42ca),box.getTopLeft(),
                                                  juce::Colour(0xc32ce7ff),box.getBottomRight(),false));
            g.drawRoundedRectangle(box,10.f,1.f);
            g.setColour(juce::Colours::white); g.setFont(juce::Font(juce::FontOptions(13.f,juce::Font::bold)));
            g.drawText("SOURCE   "+card.sourceName,box.reduced(10.f,0.f).withHeight(23.f),juce::Justification::centredLeft);
            BubblegumGlass::labels(g,box.withTrimmedRight(12.f).withTrimmedTop(22.f).withHeight(17.f));
            if(card.maxScroll>0)
            {
                auto track=card.rowsBounds.toFloat().reduced(0.f,4.f).withLeft(box.getRight()-8.f).withWidth(4.f);
                const float thumbH=juce::jmax(18.f,track.getHeight()*float(card.visibleRows)/float(card.rowCount));
                auto thumb=track.withHeight(thumbH).translated(0.f,(track.getHeight()-thumbH)*float(card.scrollY)/float(card.maxScroll));
                BubblegumGlass::scrollbar(g,track,thumb);
            }
        }
        for(int i=0;i<int(fullRows_.size());++i)
        {
            const auto& entry=fullRows_[size_t(i)];
            if (!entry.visible || !g.getClipBounds().intersects(entry.bounds)) continue;
            juce::Graphics::ScopedSaveState saved(g);
            g.reduceClipRegion(entry.bounds);
            const auto& src=entry.sourceId;
            const auto& dst=entry.targetId;
            const bool exists=bgV2_->hasSendFromTo(src,dst);
            const bool animate=pulsePhase_<1.f && pulseSource_==src && pulseTarget_==dst;
            BubblegumGlass::row(g,entry.rawBounds.toFloat().withTrimmedRight(12.f),entry.targetName,entry.number,entry.tint,
                {exists,exists && bgV2_->isSendActiveFromTo(src,dst),bgV2_->isSidechainActiveFromTo(src,dst),
                 isLevelDragging(i,true),fullHoveredRow_==i,entry.targetIsMaster && masterSelected_,
                 exists?bgV2_->getSendLevelFromTo(src,dst):0.f,animate?pulsePhase_:1.f,pulseCreating_});
        }
    }

    bool isFullSCHit(juce::Point<int> pt,int row,int) const noexcept
    { return controlHit(pt.toFloat(),fullRows_[size_t(row)].bounds.toFloat().withTrimmedRight(12.f),RouteHit::Sidechain); }

    bool isFullKnobHit(juce::Point<int> pt,int row,int,bool = false) const noexcept
    { return controlHit(pt.toFloat(),fullRows_[size_t(row)].bounds.toFloat().withTrimmedRight(12.f),RouteHit::Knob); }

    int fullScrollbarCardAt(juce::Point<int> pt) const noexcept
    {
        for (int ci = 0; ci < (int)fullCards_.size(); ++ci)
        {
            const auto& card = fullCards_[(size_t)ci];
            if (card.maxScroll <= 0) continue;
            auto track = card.rowsBounds.toFloat().withTrimmedTop(4.f).withTrimmedBottom(4.f)
                             .withLeft((float)card.bounds.getRight() - 8.f).withWidth(10.f); // wider hit zone
            if (track.contains((float)pt.x, (float)pt.y))
                return ci;
        }
        return -1;
    }

    bool isFullTrashHit(juce::Point<float> pt,int row,int) const noexcept
    { return controlHit(pt,fullRows_[size_t(row)].bounds.toFloat().withTrimmedRight(12.f),RouteHit::Remove); }

    juce::Rectangle<float> closeBtnHitBounds() const
    {
        if (!phonePresentation_)
            return closeBtnBounds();
        const auto hit = mobile::phoneCloseTouchBounds(getWidth(), getHeight());
        return { (float)hit.x, (float)hit.y, (float)hit.width, (float)hit.height };
    }

    juce::Rectangle<float> closeBtnBounds() const
    {
        // Top-right of panel, inset for the rounded corners
        float pad = 12.f;
        return { (float)getWidth() - kCloseBtnSize - pad, 16.f,
                 kCloseBtnSize, kCloseBtnSize };
    }

    // ── Master crown badge ─────────────────────────────────────────────────
    // Gold vector crown (the bubblegum "👑") drawn with a Path — JUCE's
    // default font cannot render emoji glyphs reliably on every machine, so a
    // vector crown guarantees the identical look everywhere.
    static void drawCrownBadge(juce::Graphics& g, juce::Rectangle<float> r)
    {
        const float cx = r.getCentreX();
        const float cy = r.getCentreY();
        const float s  = r.getWidth() / 20.0f; // design space is 20 units wide

        // Soft dark backing disc so the badge reads against the pink header.
        g.setColour(juce::Colours::black.withAlpha(0.32f));
        g.fillEllipse(r.expanded(2.5f, 1.5f));

        // Crown silhouette (three tips with two dips between).
        juce::Path crown;
        crown.startNewSubPath(cx - 8.f * s, cy + 6.f * s);
        crown.lineTo(cx - 8.f * s, cy - 1.f * s);
        crown.lineTo(cx - 4.f * s, cy + 2.f * s);
        crown.lineTo(cx,            cy - 6.f * s);
        crown.lineTo(cx + 4.f * s,  cy + 2.f * s);
        crown.lineTo(cx + 8.f * s,  cy - 1.f * s);
        crown.lineTo(cx + 8.f * s,  cy + 6.f * s);
        crown.closeSubPath();

        // Gold body gradient (matches the premium warm-gold APEX accents).
        juce::ColourGradient gold(juce::Colour(0xFFFFE08A), cx, r.getY(),
                                  juce::Colour(0xFFE08F2E), cx, r.getBottom(), false);
        g.setGradientFill(gold);
        g.fillPath(crown);

        // Warm rim + inner sheen
        g.setColour(juce::Colour(0xFFFFF6D8).withAlpha(0.92f));
        g.strokePath(crown, juce::PathStrokeType(juce::jmax(0.8f, 1.1f * s),
                                                 juce::PathStrokeType::curved,
                                                 juce::PathStrokeType::rounded));

        // Jewels on the three tips (pink — the APEX creative accent).
        const float jewel = 3.2f * s;
        const float hl    = 1.7f * s;
        g.setColour(juce::Colour(0xFFFF5FA8).withAlpha(0.95f));
        g.fillEllipse(cx - 8.f * s - jewel * 0.5f, cy - 1.f * s - jewel * 0.5f, jewel, jewel);
        g.fillEllipse(cx - jewel * 0.5f,           cy - 6.f * s - jewel * 0.5f, jewel, jewel);
        g.fillEllipse(cx + 8.f * s - jewel * 0.5f, cy - 1.f * s - jewel * 0.5f, jewel, jewel);
        g.setColour(juce::Colours::white.withAlpha(0.9f));
        g.fillEllipse(cx - 8.f * s - hl * 0.5f, cy - 1.f * s - hl * 0.5f, hl, hl);
        g.fillEllipse(cx - hl * 0.5f,           cy - 6.f * s - hl * 0.5f, hl, hl);
        g.fillEllipse(cx + 8.f * s - hl * 0.5f, cy - 1.f * s - hl * 0.5f, hl, hl);
    }

    juce::Rectangle<float> eyeBtnBounds() const
    {
        return { 10.f, 7.f, 39.f, 29.f };
    }

    TrackID pulseSource_,pulseTarget_;
    float pulsePhase_ = 1.f;
    bool pulseCreating_ = false;

    void triggerSendPulse(const TrackID& src,const TrackID& dst,bool creating)
    {
        pulseSource_=src; pulseTarget_=dst; pulseCreating_=creating;
        pulsePhase_=0.f;
        requestPresentationUpdate();
        content_.repaint();
    }

    void advanceSendPulse(float elapsed)
    {
        if (pulsePhase_>=1.f) return;
        pulsePhase_=juce::jmin(1.f,pulsePhase_+elapsed/(pulseCreating_?.32f:.28f));
        if (fullScreenMode_)
        {
            for(const auto& r:fullRows_)
                if(r.visible && r.sourceId==pulseSource_ && r.targetId==pulseTarget_)
                {
                    content_.repaint(r.bounds);
                    break;
                }
        }
        else if (pulseSource_==sourceId_)
        {
            const auto it=std::find(targets_.begin(),targets_.end(),pulseTarget_);
            if(it!=targets_.end())
                content_.repaint(smallRow(int(it-targets_.begin()),content_.getWidth()).toNearestInt());
        }
    }

    // Open/close animation
    float animPhase_   = 0.f;  // 0 = closed, 1 = open
    float animTarget_  = 0.f;
    bool  animSettled_ = false;
    bool  presentationUpdateActive_ = false;

    void requestPresentationUpdate()
    {
        if (!presentationUpdateActive_)
        {
            ApexPresentationClock::instance().requestContinuousUpdate(this);
            presentationUpdateActive_ = true;
        }
    }

    void releasePresentationUpdate()
    {
        if (presentationUpdateActive_)
        {
            ApexPresentationClock::instance().releaseContinuousUpdate(this);
            presentationUpdateActive_ = false;
        }
    }

    void visibilityChanged() override
    {
        if (!isShowing())
        {
            pulsePhase_=1.f;
            cancelSendGesture();
            releasePresentationUpdate();
        }
        else if (std::abs(animPhase_ - animTarget_) >= 0.01f)
            requestPresentationUpdate();
    }

    void onPresentationTick(double deltaSeconds) override
    {
        if (!isShowing())
        {
            releasePresentationUpdate();
            return;
        }

        // Animation interpolation
        advanceSendPulse(float(juce::jlimit(.001,.1,deltaSeconds)));
        constexpr float speed = 0.14f;
        const float frameScale = (float) juce::jlimit(0.0, 4.0, deltaSeconds * 60.0);
        const float blend = 1.0f - std::pow(1.0f - speed, frameScale);
        animPhase_ += (animTarget_ - animPhase_) * blend;

        bool animDone = std::abs(animPhase_ - animTarget_) < 0.01f;
        if (animDone)
        {
            animPhase_ = animTarget_;
            if (animTarget_ < 0.5f)
            {
                setVisible(false);
                setTransform({});
                setAlpha(1.f);
                animSettled_ = false;
                releasePresentationUpdate();
                return;
            }
            // Animation complete, open state. Content refresh is event-driven;
            // no settled presentation polling is needed.
            if (!animSettled_)
            {
                setTransform({});
                setAlpha(1.f);
                animSettled_ = true;
            }
            if(pulsePhase_>=1.f) releasePresentationUpdate();
        }
        else
        {
            animSettled_ = false;
            // Still animating — apply scale + opacity
            setAlpha(animPhase_);
            auto s = 0.92f + 0.08f * animPhase_;
            setTransform(juce::AffineTransform::scale(s, s,
                (float)getWidth() * 0.5f, (float)getHeight()));
            repaint();
        }
    }

    // Scrollable content area
    struct ContentArea : public juce::Component
    {
        BubblegumV2PanelUI* owner = nullptr;
        explicit ContentArea(BubblegumV2PanelUI* o) : owner(o)
        {
            setViewportIgnoreDragFlag(true);
            setInterceptsMouseClicks(true, true);
        }
        void paint(juce::Graphics& g) override { if (owner) owner->paintContent(g, getWidth(), getHeight()); }
        void mouseDown(const juce::MouseEvent& e) override { owner->contentMouseDown(e); }
        void mouseDrag(const juce::MouseEvent& e) override { owner->contentMouseDrag(e); }
        void mouseUp(const juce::MouseEvent& e) override { owner->contentMouseUp(e); }
        void mouseMove(const juce::MouseEvent& e) override { if (owner) owner->contentMouseMove(e); }
        void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override { if (owner) owner->contentMouseWheelMove(e, wheel); }
        void mouseExit(const juce::MouseEvent&) override { if (owner) owner->contentMouseExit(); }
    };

    BubblegumGlass::ScrollSkin scrollSkin_;
    ContentArea    content_{ this };
    juce::Viewport viewport_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(BubblegumV2PanelUI)
};

} // namespace DAW

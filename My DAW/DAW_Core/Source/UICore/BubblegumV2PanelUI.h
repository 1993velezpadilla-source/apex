#pragma once
#include <JuceHeader.h>
#include "MobilePanelGeometry.h"
#include "ApexPointerPolicy.h"
#include "SendTouchGesture.h"
#include "MixerSendDial.h"
#include "KineticScroll.h"
#include "BubblegumMatrixGlass.h"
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
   #if JUCE_ANDROID || JUCE_IOS
    static constexpr bool kDesktop = false;
   #else
    static constexpr bool kDesktop = true;
   #endif
    static constexpr int kPanelW    = kDesktop ? 352 : 306;
    static constexpr int kPanelH    = 380;
    static constexpr int kHeaderH   = 52;
    static constexpr int kRowH      = 45;
    static constexpr int kFullRowH  = BubblegumMatrix::rowHeight;
    static constexpr float kCloseBtnSize = 30.f;

    /** Callback: panel's X button was clicked — MainComponent closes Bubblegum. */
    std::function<void()> onCloseRequested;
    /** Callback: a send was toggled/changed — MainComponent refreshes feedback. */
    std::function<void()> onSendChanged;
    /** Callback: returns true when the master track is the currently selected
     *  track — the master row then shows the same selection language as a
     *  regular selected track. */
    std::function<bool()> onIsMasterSelected;

    std::function<void()> onMatrixVisibilityChanged;

    bool isDesktopMatrixOpen() const noexcept
    {
        return matrixAllowed() && fullScreenMode_ && isVisible();
    }

    juce::Rectangle<float> matrixButtonBounds() const noexcept
    {
        const auto r = BubblegumMatrix::button(getWidth(), matrixAllowed(), fullScreenMode_, phonePresentation_);
        return { float(r.x), float(r.y), float(r.w), float(r.h) };
    }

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

    bool matrixAllowed() const noexcept
    {
        return phonePresentation_ ? BubblegumMatrix::mobileEnabled(iPad_, mobileMatrixEnabled_) : kDesktop;
    }
    void setMobileMatrixEnabled(bool enabled)
    {
        if (mobileMatrixEnabled_ == enabled) return;
        if (!BubblegumMatrix::mobileEnabled(iPad_, enabled) && phonePresentation_ && fullScreenMode_) leaveMatrix();
        mobileMatrixEnabled_ = enabled;
        matrixPressed_ = eyeBtnPressed_ = false;
        repaint();
    }

    // Always start compact. The user chooses when to expand into Matrix.
    void setPhonePresentation(bool isPhone, bool iPad = false)
    {
        if (phonePresentation_ == isPhone && iPad_ == iPad) return;
        phonePresentation_ = isPhone;
        iPad_ = iPad;
        resetHeaderPress();
        if (!matrixAllowed() && fullScreenMode_)
            leaveMatrix();
        updateContentSize();
        repaint();
    }

    // Updated by MainComponent during every phone layout/orientation change.
    // The Sends window may float, but never across the persistent Transport.
    void setPhoneSafeInsets(int headerHeight, int transportHeight, int leading = 0) noexcept
    {
        if (phonePresentation_ && (phoneSafeLeft_ != leading || phoneSafeTop_ != headerHeight
                                   || phoneSafeBottom_ != transportHeight))
        {
            phoneCloseTap_.invalidate();
            closeBtnPressed_ = false;
        }
        phoneSafeLeft_ = leading;
        phoneSafeTop_ = headerHeight;
        phoneSafeBottom_ = transportHeight;
    }

    void bind(BubblegumV2System* sys, TrackManager* tracks)
    {
        cancelSendGesture();
        fullCacheReady_ = false;
        bgV2_   = sys;
        tracks_ = tracks;
        DBG("[BubblegumV2PanelUI] bound bgV2=" + juce::String(sys != nullptr ? "OK" : "NULL")
            + " tracks=" + juce::String(tracks != nullptr ? "OK" : "NULL"));
    }

    /** Show with open animation near anchor point. */
    void showNear(juce::Point<int> anchorCentre)
    {
        cancelSendGesture();
        if (fullScreenMode_) leaveMatrix();
        if (auto* parent = getParentComponent())
        {
            // Bounds are valid even when landscape height is below 380.
            const auto fitted = mobile::fitBubblegumSends(
                parent->getWidth() - phoneSafeLeft_, parent->getHeight(),
                anchorCentre.x - phoneSafeLeft_, anchorCentre.y, phonePresentation_,
                phoneSafeTop_, phoneSafeBottom_, kPanelW);
            if (fitted.width <= 0 || fitted.height <= 0)
                return;
            setBounds(phoneSafeLeft_ + fitted.x, fitted.y, fitted.width, fitted.height);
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
        if (fullScreenMode_) { fitMatrixToParent(); return; }
        if (auto* parent = getParentComponent())
        {
            const auto old = getBounds();
            const auto fitted = mobile::fitBubblegumSends(
                parent->getWidth() - phoneSafeLeft_, parent->getHeight(),
                old.getRight() - phoneSafeLeft_ + 16, old.getBottom() - 20, true,
                phoneSafeTop_, phoneSafeBottom_);
            if (fitted.width > 0 && fitted.height > 0)
                setBounds(phoneSafeLeft_ + fitted.x, fitted.y, fitted.width, fitted.height);
            else
                setBounds({}); // No safe space: never intercept the Transport.
        }
    }

    /** Hide with close animation. */
    void hideAnimated()
    {
        cancelSendGesture();
        animTarget_ = 0.f;
        requestPresentationUpdate();
    }

    // A gain-only publication should never tear down the pressed row.
    // Paint from the graph so undo, automation and cable edits agree.
    void sendLevelChanged(const TrackID& source, const TrackID& target)
    {
        if (pending_.source == source && pending_.target == target)
            discardPendingTap();
        if (!isShowing()) return;
        if (fullScreenMode_)
        {
            for (const auto& row : fullRows_)
                if (row.visible && row.sourceId == source && row.targetId == target)
                {
                    content_.repaint(row.bounds);
                    break;
                }
        }
        else if (source == sourceId_)
        {
            const auto it = std::find(targets_.begin(), targets_.end(), target);
            if (it != targets_.end())
                content_.repaint(smallRow(int(it - targets_.begin()), content_.getWidth()).toNearestInt());
        }
    }

    /** Refresh panel content from the current bgV2 state. */
    void refresh()
    {
        if (!bgV2_ || !tracks_) return;

        if (fullScreenMode_)
        {
            const auto currentSignature = getFullTrackSignature();
            masterSelected_ = onIsMasterSelected && onIsMasterSelected();
            bool rebuiltRows = false;
            if (!fullCacheReady_ || currentSignature != fullTrackSignature_)
            {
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
        resetHeaderPress();
        matrixHovered_ = false;
        auto b = getLocalBounds().reduced(fullScreenMode_ ? 10 : 11, 0);
        b.removeFromTop(fullScreenMode_ ? 59 : kHeaderH + 28);
        b.removeFromBottom(fullScreenMode_ ? 9 : juce::jlimit(0, 28, b.getHeight()-rowHeight()));
        viewport_.setBounds(b);
        updateContentSize();
    }

    void paint(juce::Graphics& g) override
    {
        using namespace BubblegumGlass;
        lens(g,getLocalBounds().toFloat(),!fullScreenMode_);
        if constexpr (hardware::liteHardware)
            if (!g.clipRegionIntersects(getLocalBounds().withHeight(kHeaderH + 28))) return;
        const auto eye=eyeBtnBounds();
        emblem(g,eye.reduced(eyeBtnPressed_?4.f:eyeBtnHovered_?0.f:1.f));
        const auto close=closeBtnBounds();
        const auto x=close.getCentreX(),y=close.getCentreY();
        const float r=closeBtnPressed_?4.7f:6.f;
        if(closeBtnHovered_ || closeBtnPressed_) glow(g,x,y,17.f,Ink(0x75ff249c));
        g.setColour(Ink(hardware::liteHardware && (closeBtnHovered_ || closeBtnPressed_) ? 0xffff4788 : 0xfffaf2ff));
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
        const auto changeView = matrixButtonBounds();
        matrixSwitch(g, changeView, fullScreenMode_, matrixHovered_, matrixPressed_);
        const int titleRight=juce::roundToInt(changeView.isEmpty() ? pin.getX() : changeView.getX()-5.f)-1;
        g.setColour(juce::Colours::white);
        g.setFont(juce::Font(juce::FontOptions(fullScreenMode_ && getWidth()>480?18.f:getWidth()>=292?15.f:13.f,juce::Font::bold)));
        g.drawFittedText(fullScreenMode_ ? (titleRight-titleLeft<145 ? "MATRIX" : "BUBBLEGUM MATRIX")
                                         : (titleRight-titleLeft<94 ? "SENDS" : "BUBBLEGUM SENDS"),
                         titleLeft,11,juce::jmax(1,titleRight-titleLeft),22,juce::Justification::centredLeft,1,.72f);
        g.setColour(Ink(0xffdfd4ed));
        g.setFont(juce::Font(juce::FontOptions(12.5f)));
        if (fullScreenMode_)
            g.drawText(juce::String(int(fullCards_.size())) + (fullCards_.size()==1 ? " track" : " tracks"),
                       titleLeft,32,juce::jmax(1,titleRight-titleLeft),17,juce::Justification::centredLeft);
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
        const float lineY=fullScreenMode_?55.f:56.f;
        if constexpr (hardware::liteHardware)
        {
            g.setColour(Ink(0xffff4788));
        }
        else
        {
            juce::ColourGradient line(Ink(0xffff22b6),17.f,lineY,Ink(0x55159aff),float(getWidth()-17),lineY,false);
            line.addColour(.45,Ink(0xffc554ff));
            g.setGradientFill(line);
        }
        g.fillRect(15.f,lineY,float(getWidth()-30),1.f);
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
        if (phonePresentation_) return {closeBtnHitBounds().getX()-44.f,7.f,44.f,44.f};
        return {closeBtnHitBounds().getX()-38.f,12.f,38.f,38.f};
    }

    void resetHeaderPress()
    {
        headerGesture_ = {};
        isDragging_ = pinPressed_ = matrixPressed_ = eyeBtnPressed_ = closeBtnPressed_ = false;
        phoneCloseTap_.invalidate();
    }

    void mouseDown(const juce::MouseEvent& e) override
    {
        if (press_.gesture.active() || headerGesture_.active()) return;
        const auto pt = e.getScreenPosition();
        headerGesture_.begin(e.source.getIndex(), pt.x, pt.y, false, ApexPointerPolicy::isDirect(e));
        scroll_.stop();
        if (phonePresentation_)
            phoneCloseTap_.invalidate();
        if (matrixButtonBounds().contains(e.position))
        {
            matrixPressed_ = true;
            repaint(matrixButtonBounds().getSmallestIntegerContainer());
            return;
        }
        if (matrixAllowed() && eyeBtnBounds().contains(e.position))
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
        if (!fullScreenMode_ && e.y <= kHeaderH)
        {
            isDragging_ = true;
            dragger_.startDraggingComponent(this, e);
        }
    }
    void mouseDrag(const juce::MouseEvent& e) override
    {
        const auto pt = e.getScreenPosition();
        if (!headerGesture_.owns(e.source.getIndex(), ApexPointerPolicy::isDirect(e))
            || !headerGesture_.move(e.source.getIndex(), pt.x, pt.y)) return;
        if (phonePresentation_ && closeBtnPressed_)
            phoneCloseTap_.move(e.getDistanceFromDragStartX(),
                                e.getDistanceFromDragStartY());
        if (isDragging_ && (!ApexPointerPolicy::isDirect(e) || headerGesture_.moved()))
            dragger_.dragComponent(this, e, nullptr);
    }
    void mouseUp(const juce::MouseEvent& e) override
    {
        if (!headerGesture_.owns(e.source.getIndex(), ApexPointerPolicy::isDirect(e))) return;
        const auto pt = e.getScreenPosition();
        const auto result = headerGesture_.release(e.source.getIndex(), pt.x, pt.y);
        const bool tap = ApexPointerPolicy::isDirect(e)
            ? headerGesture_.mayActivate(result, e.mouseWasDraggedSinceMouseDown())
            : !e.mouseWasDraggedSinceMouseDown();
        if (matrixPressed_)
        {
            matrixPressed_ = false;
            if (matrixButtonBounds().contains(e.position) && tap)
                toggleFullScreenMode();
            repaint();
            return;
        }
        if (pinPressed_)
        {
            pinPressed_=false;
            if(pinBounds().contains(e.position) && tap)
                setAlwaysOnTop(!isAlwaysOnTop());
            repaint();
            return;
        }
        if (eyeBtnPressed_)
        {
            eyeBtnPressed_ = false;
            if (matrixAllowed() && eyeBtnBounds().contains(e.position) && tap)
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
                : releasedInside && (!ApexPointerPolicy::isDirect(e) || tap);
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
    void mouseEnter(const juce::MouseEvent& e) override { mouseMove(e); }
    void mouseMove(const juce::MouseEvent& e) override
    {
        // Repaint header for close button hover state
        bool overClose = closeBtnHitBounds().contains(e.position);
        bool overEye = matrixAllowed() && eyeBtnBounds().contains(e.position);
        const bool overMatrix = matrixButtonBounds().contains(e.position);
        if (overClose != closeBtnHovered_ || overEye != eyeBtnHovered_ || overMatrix != matrixHovered_)
        {
            matrixHovered_ = overMatrix;
            closeBtnHovered_ = overClose;
            eyeBtnHovered_ = overEye;
            repaint(juce::Rectangle<int>(0, 0, getWidth(), kHeaderH));
        }
        setMouseCursor(!overClose && !overEye && !overMatrix && !pinBounds().contains(e.position)
            && !fullScreenMode_ && e.y <= kHeaderH
            ? DAW::CursorThemeCore::getHand() : DAW::CursorThemeCore::getDefaultArrow());
    }

    void mouseExit(const juce::MouseEvent&) override
    {
        if (matrixHovered_ || eyeBtnHovered_ || closeBtnHovered_)
        {
            matrixHovered_ = eyeBtnHovered_ = closeBtnHovered_ = false;
            repaint(0,0,getWidth(),kHeaderH);
        }
    }

    void parentSizeChanged() override
    {
        if (fullScreenMode_) fitMatrixToParent();
    }

    // ── Content mouse handling ───────────────────────────────────────────
    // One gesture path handles compact Sends and the Matrix. Never
    // change routing on mouseDown: the press may become a drag or a scroll.
    enum class RouteHit { None, Sidechain, Knob, Remove };

    struct RoutePress
    {
        TrackID source, target;
        int row = -1, card = -1, scrollStart = 0, outerStart = 0;
        bool full = false, master = false, exists = false, secondary = false;
        bool secondTap = false;
        juce::uint64 editing = 0;
        RouteID route;
        juce::MouseInputSource::InputSourceType type = juce::MouseInputSource::mouse;
        float initialLevel = 0.f, above = 0.f, below = 0.f;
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
        RouteID route;
        juce::MouseInputSource::InputSourceType type = juce::MouseInputSource::mouse;
        bool full = false, active = false;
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
            || tap.route.isEmpty() || tap.route != bgV2_->levelRoute(tap.source, tap.target)
            || tap.active != bgV2_->isSendActiveFromTo(tap.source, tap.target)) return;
        bgV2_->toggleSendActiveFrom(tap.source, tap.target);
        refresh();
        if (onSendChanged) onSendChanged();
    }

    void rememberTap(const RoutePress& p)
    {
        pending_ = { p.source, p.target, bgV2_->levelRoute(p.source, p.target), p.type, p.full,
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
        scroll_.stop();
        clearRoutePress();
    }

    void clearRoutePress()
    {
        discardPendingTap();
        const auto editing = press_.editing;
        const auto* label = press_.label();
        press_ = {};
        scrollbarDragCardIndex_ = -1;
        if (editing && bgV2_)
        {
            bgV2_->endLevelEdit(editing, label);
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
        if (headerGesture_.active()) return;
        const bool brake = ApexPointerPolicy::isDirect(e) && scroll_.active();
        scroll_.stop();
        if (!bgV2_ || e.mods.isMiddleButtonDown()) return;
        if (press_.gesture.active())
        {
            cancelSendGesture();
            return;
        }
        const auto pt = e.getPosition(), screen = e.getScreenPosition();
        auto& p = press_;
        p.full = fullScreenMode_;
        p.type = e.source.getType();
        p.secondary = e.mods.isPopupMenu();
        p.card = p.full ? fullCardAt(pt) : -1;
        scrollbarDragCardIndex_ = p.full ? fullScrollbarCardAt(pt) : -1;
        if (p.card >= 0)
        {
            auto& card = fullCards_[size_t(p.card)];
            if (card.maxScroll <= 0 || (!card.rowsBounds.contains(pt) && scrollbarDragCardIndex_<0))
                p.card = -1;
            else if (scrollbarDragCardIndex_>=0 && !p.secondary)
            {
                const auto rail=cardScrollTrack(card);
                const auto thumb=cardScrollThumb(card);
                const float travel=rail.getHeight()-thumb.getHeight();
                if (travel>0.f && (pt.y<thumb.getY() || pt.y>=thumb.getBottom()))
                {
                    const auto ratio=(float(pt.y)-rail.getY()-thumb.getHeight()*.5f)/travel;
                    card.scrollY=juce::jlimit(0,card.maxScroll,juce::roundToInt(ratio*float(card.maxScroll)));
                    layoutFullCardRows(p.card);
                    content_.repaint(card.bounds);
                }
            }
        }
        p.outerStart = viewport_.getViewPositionY();
        p.scrollStart = p.card >= 0 ? fullCards_[(size_t)p.card].scrollY : p.outerStart;
        p.row = p.full ? fullRowAt(pt) : pt.y / rowHeight();
        // A touch on a moving row brakes the list. It can start a new swipe,
        // but must never mute, change gain or delete the route under the finger.
        if (scrollbarDragCardIndex_ < 0 && !brake)
            p.hit = routeHit(pt, p.row, ApexPointerPolicy::isDirect(e));
        if (p.hit != RouteHit::None)
        {
            const auto i = (size_t)p.row;
            p.source = p.full ? fullRows_[i].sourceId : sourceId_;
            p.target = p.full ? fullRows_[i].targetId : targets_[i];
            p.master = p.full ? fullRows_[i].targetIsMaster : isMasterFlags_[i];
            p.exists = bgV2_->hasSendFromTo(p.source, p.target);
            if (p.exists && p.hit == RouteHit::Knob)
            {
                p.route = bgV2_->levelRoute(p.source, p.target);
                p.initialLevel = bgV2_->getSendLevelFromTo(p.source, p.target);
                auto* root = getTopLevelComponent();
                p.above = e.getEventRelativeTo(root).position.y;
                p.below = float(root->getHeight()) - p.above;
            }
        }
        if (!pending_.target.isEmpty())
        {
            const bool same = pending_.full == p.full && pending_.source == p.source
                && pending_.target == p.target;
            p.secondTap = same && p.exists && !p.secondary && p.hit == RouteHit::Knob
                && pending_.row == p.row && pending_.route == p.route && pending_.type == p.type
                && pending_.active == bgV2_->isSendActiveFromTo(p.source, p.target);
            if (p.secondTap || (same && p.hit == RouteHit::Remove))
                discardPendingTap();
            else
                finishPendingTap();
        }
        p.gesture.begin(e.source.getIndex(), screen.x, screen.y,
                        p.hit == RouteHit::Knob && p.exists && !p.secondary, ApexPointerPolicy::isDirect(e));
        if (ApexPointerPolicy::isDirect(e) && !p.secondary && !p.gesture.level() && scrollbarDragCardIndex_ < 0)
        {
            scrollCard_ = p.card;
            scroll_.begin(scrollOffset(), juce::Time::getMillisecondCounterHiRes());
        }
    }

    void contentMouseDrag(const juce::MouseEvent& e)
    {
        auto& p = press_;
        const auto screen = e.getScreenPosition();
        if (p.type != e.source.getType() || !p.gesture.owns(e.source.getIndex(), ApexPointerPolicy::isDirect(e))
            || !p.gesture.move(e.source.getIndex(), screen.x, screen.y) || p.secondary) return;
        const int dy = p.gesture.deltaY(screen.y);
        if (p.gesture.level())
        {
            if (!p.gesture.adjusting()) return;
            if (!sameRoute() || !bgV2_->hasSendFromTo(p.source, p.target))
            {
                cancelSendGesture();
                return;
            }
            const auto level = ApexPointerPolicy::isDirect(e)
                ? MixerSendDial::touchGain(p.initialLevel, -float(dy), p.above, p.below)
                : MixerSendDial::gainAfterDrag(p.initialLevel, -float(dy));
            if (bgV2_->getSendLevelFromTo(p.source, p.target) == level) return;
            if (!p.editing)
                p.editing = bgV2_->beginLevelEdit(p.source, p.target, p.route);
            // Gain and bypass are independent, including on a paused send.
            if (!p.editing || !bgV2_->moveLevelEdit(p.editing, level))
                cancelSendGesture();
            return;
        }
        if (!p.gesture.moved()) return;
        if (p.card >= 0 && p.card < (int)fullCards_.size())
        {
            auto& card = fullCards_[(size_t)p.card];
            int delta = -dy;
            if (scrollbarDragCardIndex_ >= 0)
            {
                const float travel=cardScrollTrack(card).getHeight()-cardScrollThumb(card).getHeight();
                if (travel<=0.f) return;
                delta=juce::roundToInt(float(dy)*float(card.maxScroll)/travel);
            }
            else if (!ApexPointerPolicy::isDirect(e)) return;
            const int proposed=p.scrollStart+delta;
            card.scrollY=juce::jlimit(0,card.maxScroll,proposed);
            if (scrollbarDragCardIndex_<0)
                viewport_.setViewPosition(0,p.outerStart+proposed-card.scrollY);
            fullHoveredRow_=-1;
            layoutFullCardRows(p.card);
            content_.repaint(card.bounds.expanded(2));
        }
        else if (ApexPointerPolicy::isDirect(e))
            viewport_.setViewPosition(viewport_.getViewPositionX(), p.scrollStart - dy);
        if (ApexPointerPolicy::isDirect(e) && scrollbarDragCardIndex_ < 0)
            scroll_.sample(scrollOffset(), juce::Time::getMillisecondCounterHiRes());
    }

    void contentMouseUp(const juce::MouseEvent& e)
    {
        const auto screen = e.getScreenPosition();
        auto& g = press_.gesture;
        if (press_.type != e.source.getType() || !g.owns(e.source.getIndex(), ApexPointerPolicy::isDirect(e))) return;
        const auto release = g.release(e.source.getIndex(), screen.x, screen.y);
        if (release == SendTouchGesture::Release::Ignore) return;
        if (release == SendTouchGesture::Release::None)
        {
            if (ApexPointerPolicy::shouldKineticPan(e)) scroll_.release(juce::Time::getMillisecondCounterHiRes());
            else scroll_.stop();
            clearRoutePress();
            if (scroll_.active()) requestPresentationUpdate();
            return;
        }
        const bool activate = g.mayActivate(release, e.mouseWasDraggedSinceMouseDown())
            && press_.hit != RouteHit::None && sameRoute()
            && routeHit(e.getPosition(), press_.row, ApexPointerPolicy::isDirect(e)) == press_.hit;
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
                if (p.route.isEmpty() || p.route != bgV2_->levelRoute(p.source, p.target)) return;
                if (!p.secondTap)
                {
                    rememberTap(p);
                    return;
                }
                bgV2_->resetLevel(p.source, p.target, p.route);
                return;
            }
            else
                bgV2_->handleTargetTapFrom(p.source, p.target);
            if (p.exists != bgV2_->hasSendFromTo(p.source, p.target))
            {
                triggerSendPulse(p.source, p.target, !p.exists);
                // Double-tapping a hollow ring must leave the new route on.
                if (!p.exists) rememberTap(p);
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
            const auto over=fullRowAt(e.getPosition());
            if (over != fullHoveredRow_)
            {
                if (fullHoveredRow_>=0 && fullHoveredRow_<int(fullRows_.size()))
                    content_.repaint(fullRows_[size_t(fullHoveredRow_)].bounds);
                fullHoveredRow_=over;
                if (over>=0) content_.repaint(fullRows_[size_t(over)].bounds);
            }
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
        scroll_.stop();
        const int cardIndex = fullScreenMode_ ? fullCardAt(e.getPosition()) : -1;
        if (cardIndex < 0 || wheel.deltaY == 0.f)
        {
            viewport_.mouseWheelMove(e.getEventRelativeTo(&viewport_), wheel);
            return;
        }

        auto& card = fullCards_[size_t(cardIndex)];
        const int delta = juce::roundToInt(-wheel.deltaY * 120.0f);
        const int step = delta != 0 ? delta : (wheel.deltaY < 0.f ? 1 : -1);
        const auto next = juce::jlimit(0, card.maxScroll, card.scrollY + step);
        if (next == card.scrollY || (!card.rowsBounds.contains(e.getPosition())
                                      && fullScrollbarCardAt(e.getPosition()) < 0))
        {
            fullHoveredRow_=-1;
            viewport_.mouseWheelMove(e.getEventRelativeTo(&viewport_), wheel);
            content_.repaint(card.bounds);
            return;
        }
        card.scrollY = next;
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
        juce::Colour accent;
        int number = 0;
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
    bool mobileMatrixEnabled_ = false;
    bool iPad_ = false;
    int phoneSafeLeft_ = 0;
    int phoneSafeTop_ = 0;
    int phoneSafeBottom_ = 0;
    bool fullScreenMode_ = false;
    juce::Rectangle<int> compactBoundsBeforeFull_;
    int compactScrollBeforeFull_ = 0;
    std::vector<FullRow> fullRows_;
    std::vector<FullCard> fullCards_;
    int fullContentH_ = 0;
    std::uint64_t fullTrackSignature_ = 0;
    bool fullCacheReady_ = false;
    int fullHoveredRow_ = -1;
    juce::Point<float> fullMousePos_ { -1000.f, -1000.f };

    // One continuous distance for a Matrix swipe. The card consumes motion
    // first, then the outer viewport gets only the distance beyond its edge.
    KineticScroll scroll_;
    int scrollCard_ = -1;

    FullCard* scrollingCard()
    {
        return scrollCard_ >= 0 && scrollCard_ < int(fullCards_.size())
            ? &fullCards_[size_t(scrollCard_)] : nullptr;
    }

    int scrollOffset()
    {
        const auto* card = scrollingCard();
        return viewport_.getViewPositionY() + (card ? card->scrollY : 0);
    }

    void advanceScroll()
    {
        if (!scroll_.active()) return;
        if (viewport_.getVerticalScrollBar().isMouseButtonDown()) return scroll_.stop();
        auto* card = scrollingCard();
        const int outer = viewport_.getViewPositionY();
        const int maxOuter = juce::jmax(0, content_.getHeight() - viewport_.getViewHeight());
        const auto next = scroll_.advance(scrollOffset(), 0, maxOuter + (card ? card->maxScroll : 0),
                                          juce::Time::getMillisecondCounterHiRes());
        const int y = juce::roundToInt(next);
        if (card)
        {
            const int inner = juce::jlimit(0, card->maxScroll, y - outer);
            if (inner != card->scrollY)
            {
                card->scrollY = inner;
                layoutFullCardRows(scrollCard_);
                content_.repaint(card->bounds.expanded(2));
            }
        }
        viewport_.setViewPosition(0, y - (card ? card->scrollY : 0));
    }

    // Scrollbar drag state
    int scrollbarDragCardIndex_ = -1;
    // Drag-to-move
    SendTouchGesture headerGesture_;
    bool isDragging_ = false;
    juce::ComponentDragger dragger_;

    // Close button state
    bool matrixPressed_ = false, matrixHovered_ = false;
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
            std::size_t h = std::hash<int>{}((int)fullRows_.size()) ^ std::size_t(masterSelected_);
            const auto visible = viewport_.getViewArea();
            for (const auto& rowInfo : fullRows_)
            {
                if (!rowInfo.visible || !visible.intersects(rowInfo.bounds))
                    continue;

                const bool hasSend  = bgV2_->hasSendFromTo(rowInfo.sourceId, rowInfo.targetId);
                const bool active   = hasSend && bgV2_->isSendActiveFromTo(rowInfo.sourceId, rowInfo.targetId);
                const float level   = hasSend ? bgV2_->getSendLevelFromTo(rowInfo.sourceId, rowInfo.targetId) : 0.f;
                const bool hasSC    = bgV2_->hasSidechainFromTo(rowInfo.sourceId, rowInfo.targetId);
                const bool scActive = hasSC && bgV2_->isSidechainActiveFromTo(rowInfo.sourceId, rowInfo.targetId);
                const int levelQ    = (int)(level * 1000.f);

                std::size_t row = size_t(rowInfo.sourceId.hashCode64());
                row ^= size_t(rowInfo.targetId.hashCode64()) + 0x9e3779b9 + (row << 6) + (row >> 2);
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

    void fitMatrixToParent()
    {
        if (auto* parent = getParentComponent())
        {
            auto area = parent->getLocalBounds();
            if (phonePresentation_)
            {
                area.removeFromLeft(juce::jlimit(0, area.getWidth(), phoneSafeLeft_));
                area.removeFromTop(juce::jlimit(0, area.getHeight(), phoneSafeTop_));
                area.removeFromBottom(juce::jlimit(0, area.getHeight(), phoneSafeBottom_));
            }
            const int inset = juce::jlimit(0, 14, juce::jmin(area.getWidth(), area.getHeight()) / 50);
            setBounds(area.reduced(inset));
        }
    }

    void leaveMatrix()
    {
        cancelSendGesture();
        fullScreenMode_ = false;
        fullRows_.clear();
        fullCards_.clear();
        fullCacheReady_ = false;
        fullHoveredRow_ = -1;
        lastSendStateHash_ = 0;
        // The Matrix never changes the selected track. Use the current live
        // selection even when the project was edited while the grid was open.
        if (bgV2_) bgV2_->refreshTargets();
        auto restore = compactBoundsBeforeFull_;
        if (auto* parent = getParentComponent())
        {
            auto area = parent->getLocalBounds();
            restore = restore.constrainedWithin(area);
        }
        if (!restore.isEmpty()) setBounds(restore);
        // The screen may have rotated or entered Split View while expanded.
        if (phonePresentation_) constrainPhonePanelToParent();
        resized();
        sourceId_ = {};
        sourceName_ = {};
        targets_.clear();
        refresh();
        viewport_.setViewPosition(0,compactScrollBeforeFull_);
        if (onMatrixVisibilityChanged) onMatrixVisibilityChanged();
        repaint();
    }

    void toggleFullScreenMode()
    {
        if (fullScreenMode_) { leaveMatrix(); return; }
        if (!matrixAllowed()) return;
        cancelSendGesture();
        compactBoundsBeforeFull_ = getBounds();
        compactScrollBeforeFull_ = viewport_.getViewPositionY();
        fullScreenMode_ = true;
        masterSelected_ = onIsMasterSelected && onIsMasterSelected();
        fullCacheReady_ = false;
        fullHoveredRow_ = -1;
        lastSendStateHash_ = 0;
        fitMatrixToParent();
        resized();
        viewport_.setViewPosition(0,0);
        toFront(true);
        if (onMatrixVisibilityChanged) onMatrixVisibilityChanged();
        repaint();
    }

    void rebuildFullRows()
    {
        cancelSendGesture();
        fullHoveredRow_ = -1;
        auto preceding = std::move(fullCards_);
        fullCards_.clear();
        fullRows_.clear();
        fullContentH_ = 0;
        fullCacheReady_ = tracks_ != nullptr;
        if (!tracks_) return;
        fullTrackSignature_ = getFullTrackSignature();
        const int count = tracks_->getNumTracks();
        fullCards_.reserve(size_t(count));
        auto* master = tracks_->getMasterTrack();
        for (int i = 0; i < count; ++i)
        {
            auto* source = tracks_->getTrack(i);
            if (!source) continue;
            FullCard card;
            card.sourceId = source->getID();
            card.sourceName = source->getName();
            card.number = i + 1;
            card.accent = source->getColor();
            for (const auto& old : preceding)
                if (old.sourceId == card.sourceId) { card.scrollY = old.scrollY; break; }

            card.firstRow = int(fullRows_.size());
            const auto append = [&](Track* target, int number)
            {
                if (!target || target->getID() == card.sourceId) return;
                fullRows_.push_back({card.sourceId, target->getID(), target->getName(),
                                     number == 0, number, target->getColor()});
            };
            append(master,0);
            for (int target = 0; target < count; ++target)
                append(tracks_->getTrack(target), target + 1);
            card.rowCount = int(fullRows_.size()) - card.firstRow;
            fullCards_.push_back(std::move(card));
        }
    }

    void rebuildFullLayout(int width)
    {
        if (!fullCacheReady_ || getFullTrackSignature() != fullTrackSignature_)
            rebuildFullRows();
        fullContentH_ = 0;
        if (fullCards_.empty()) return;
        const auto grid = BubblegumMatrix::layout(width,viewport_.getHeight(),
                                                 int(fullCards_.size()),fullCards_.front().rowCount);
        if (grid.columns < 1) return;
        for (int i=0; i<int(fullCards_.size()); ++i)
        {
            auto& card=fullCards_[size_t(i)];
            const int x=grid.left+(i%grid.columns)*(grid.width+grid.gap);
            const int y=grid.top+(i/grid.columns)*(grid.height+grid.gap);
            card.bounds={x,y,grid.width,grid.height};
            card.visibleRows=juce::jmin(card.rowCount,grid.rows);
            card.rowsBounds={x+BubblegumMatrix::inset, y+BubblegumMatrix::heading,
                             juce::jmax(1,grid.width-BubblegumMatrix::inset-BubblegumMatrix::rail-5),
                             card.visibleRows*kFullRowH};
            card.maxScroll=(card.rowCount-card.visibleRows)*kFullRowH;
            card.scrollY=juce::jlimit(0,card.maxScroll,card.scrollY);
            layoutFullCardRows(i);
            fullContentH_=card.bounds.getBottom()+grid.top;
        }
    }

    int fullRowAt(juce::Point<int> pt) const noexcept
    {
        const auto ci = fullCardAt(pt);
        if (ci < 0) return -1;
        const auto& card = fullCards_[size_t(ci)];
        if (!card.rowsBounds.contains(pt)) return -1;
        const int row = (pt.y - card.rowsBounds.getY() + card.scrollY) / kFullRowH;
        return row >= 0 && row < card.rowCount ? card.firstRow + row : -1;
    }

    int fullCardAt(juce::Point<int> pt) const noexcept
    {
        for (int i = 0; i < (int)fullCards_.size(); ++i)
            if (fullCards_[(size_t)i].bounds.contains(pt))
                return i;
        return -1;
    }

    std::uint64_t getFullTrackSignature() const noexcept
    {
        if (!tracks_) return 0;
        // Order, identity and display metadata matter even at a fixed count.
        std::uint64_t signature = std::uint64_t(tracks_->getNumTracks()) + 1;
        const auto combine = [&](std::uint64_t value)
        {
            signature ^= value + 0x9e3779b97f4a7c15ULL + (signature << 6) + (signature >> 2);
        };
        const auto add = [&](Track* t)
        {
            if (!t) { combine(0); return; }
            combine(std::uint64_t(t->getID().hashCode64()));
            combine(std::uint64_t(t->getName().hashCode64()));
            combine(t->getColor().getARGB());
        };
        add(tracks_->getMasterTrack());
        for (int i=0; i<tracks_->getNumTracks(); ++i) add(tracks_->getTrack(i));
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
            row.rawBounds = { card.rowsBounds.getX(), y, card.rowsBounds.getWidth(), rowH };
            row.bounds = row.rawBounds.getIntersection(card.rowsBounds);
            row.visible = !row.bounds.isEmpty() && y < visibleBottom;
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


    static juce::Rectangle<float> cardScrollTrack(const FullCard& card)
    {
        return card.rowsBounds.toFloat().reduced(0.f,4.f)
                   .withX(float(card.rowsBounds.getRight()+4)).withWidth(4.f);
    }

    static juce::Rectangle<float> cardScrollThumb(const FullCard& card)
    {
        const auto rail=cardScrollTrack(card);
        if (card.maxScroll<=0) return rail;
        const float h=juce::jmax(18.f,rail.getHeight()*float(card.visibleRows)/float(card.rowCount));
        return rail.withHeight(h).translated(0.f,(rail.getHeight()-h)*float(card.scrollY)/float(card.maxScroll));
    }

    void paintFullScreenContent(juce::Graphics& g, int width)
    {
        if (!bgV2_ || !tracks_) return;
        const auto clip = g.getClipBounds();
        if (fullCards_.empty())
        {
            g.setColour(juce::Colour(0xffe8dfff));
            g.setFont(juce::Font(juce::FontOptions(17.f)));
            g.drawText("Add a track to start routing",0,0,width,viewport_.getHeight(),juce::Justification::centred);
            return;
        }
        for (const auto& card : fullCards_)
        {
            if (!clip.intersects(card.bounds)) continue;
            BubblegumGlass::matrixSource(g,card.bounds.toFloat(),card.rowsBounds.toFloat(),
                                          card.number,card.sourceName,card.accent);
            if (card.maxScroll>0)
                BubblegumGlass::scrollbar(g,cardScrollTrack(card),cardScrollThumb(card));
            if (!card.rowCount)
            {
                g.setColour(juce::Colour(0xffdfd4ed));
                g.drawText("No destinations",card.rowsBounds.withHeight(kFullRowH),juce::Justification::centred);
                continue;
            }
            const int first=card.firstRow+card.scrollY/kFullRowH;
            const int end=juce::jmin(card.firstRow+card.rowCount,first+card.visibleRows+1);
            for(int i=first;i<end;++i)
            {
                const auto& entry=fullRows_[size_t(i)];
                if (!entry.visible || !clip.intersects(entry.bounds)) continue;
                juce::Graphics::ScopedSaveState saved(g);
                g.reduceClipRegion(entry.bounds);
                const auto& src=entry.sourceId;
                const auto& dst=entry.targetId;
                const bool exists=bgV2_->hasSendFromTo(src,dst);
                const bool animate=pulsePhase_<1.f && pulseSource_==src && pulseTarget_==dst;
                BubblegumGlass::row(g,entry.rawBounds.toFloat(),entry.targetName,entry.number,entry.tint,
                    {exists,exists && bgV2_->isSendActiveFromTo(src,dst),bgV2_->isSidechainActiveFromTo(src,dst),
                     isLevelDragging(i,true),fullHoveredRow_==i,entry.targetIsMaster && masterSelected_,
                     exists?bgV2_->getSendLevelFromTo(src,dst):0.f,animate?pulsePhase_:1.f,pulseCreating_});
            }
        }
    }

    bool isFullSCHit(juce::Point<int> pt,int row,int) const noexcept
    { return controlHit(pt.toFloat(),fullRows_[size_t(row)].bounds.toFloat(),RouteHit::Sidechain); }

    bool isFullKnobHit(juce::Point<int> pt,int row,int,bool = false) const noexcept
    { return controlHit(pt.toFloat(),fullRows_[size_t(row)].bounds.toFloat(),RouteHit::Knob); }

    int fullScrollbarCardAt(juce::Point<int> pt) const noexcept
    {
        for (int ci = 0; ci < (int)fullCards_.size(); ++ci)
        {
            const auto& card = fullCards_[(size_t)ci];
            if (card.maxScroll <= 0) continue;
            const auto track = cardScrollTrack(card).expanded(4.f,4.f);
            if (track.contains(pt.toFloat()))
                return ci;
        }
        return -1;
    }

    bool isFullTrashHit(juce::Point<float> pt,int row,int) const noexcept
    { return controlHit(pt,fullRows_[size_t(row)].bounds.toFloat(),RouteHit::Remove); }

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
            if (!isVisible() && fullScreenMode_) leaveMatrix();
            pulsePhase_=1.f;
            resetHeaderPress();
            cancelSendGesture();
            releasePresentationUpdate();
        }
        else if (std::abs(animPhase_ - animTarget_) >= 0.01f)
            requestPresentationUpdate();
    }

    // The capped mobile shell interleaves these with regular ticks. Only
    // advance the inertial viewport, not all bubble animations or routing.
    bool wantsMeterFrames() const noexcept override { return scroll_.active(); }
    void onMeterFrame() override
    {
        if (isShowing()) advanceScroll();
    }

    void onPresentationTick(double deltaSeconds) override
    {
        if (!isShowing())
        {
            releasePresentationUpdate();
            return;
        }

        advanceScroll();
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
            if (pulsePhase_ >= 1.f && !scroll_.active()) releasePresentationUpdate();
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
        void mouseEnter(const juce::MouseEvent& e) override { mouseMove(e); }
        void mouseMove(const juce::MouseEvent& e) override
        {
            if (!owner) return;
            setMouseCursor(owner->fullScreenMode_ && owner->fullScrollbarCardAt(e.getPosition()) >= 0
                ? CursorThemeCore::getHand() : CursorThemeCore::getDefaultArrow());
            owner->contentMouseMove(e);
        }
        void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override { if (owner) owner->contentMouseWheelMove(e, wheel); }
        void mouseExit(const juce::MouseEvent&) override { if (owner) owner->contentMouseExit(); }
    };

    BubblegumGlass::ScrollSkin scrollSkin_;
    ContentArea    content_{ this };
    juce::Viewport viewport_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(BubblegumV2PanelUI)
};

} // namespace DAW

#pragma once
#include "GraphicsQuality.h"
#include "ApexLitePaint.h"

#include <JuceHeader.h>
#include "FxHologram.h"
#include "FxPanelInteractionCore.h"

namespace DAW {

class MixerPanel;

class SlimeSidePanel : public juce::Component, private juce::Timer
{
public:
    enum class VisualState { ClosedDrip, Opening, OpenPuddle, Closing };
    enum class AttachmentMode { AttachedToMixer, Detached };

    explicit SlimeSidePanel(juce::Component* fxContent);
    ~SlimeSidePanel() override = default;

    void toggle();
    void closePanel();
    void openPanel();
    bool isOpen() const noexcept { return state_ == VisualState::OpenPuddle || state_ == VisualState::Opening; }
    VisualState getState() const noexcept { return state_; }
    AttachmentMode getAttachmentMode() const noexcept { return attachmentMode_; }
    bool isAttached() const noexcept { return attachmentMode_ == AttachmentMode::AttachedToMixer; }

    void setAttachmentMode(AttachmentMode m);
    void toggleAttachment();
    void setPhonePresentation(bool phone);
    bool isPinned() const noexcept { return pinned_; }
    void togglePin() { pinned_ = !pinned_; repaint(); }
    void setPlacementArea(juce::Rectangle<int> area);
    void constrainToPlacementArea();
    void nudgeDetached();

    void setMixerPanel(MixerPanel* mp) { mixerPanel_ = mp; }
    void setAnimationState(float t);

    juce::Rectangle<int> getContentArea() const noexcept { return contentArea_; }
    juce::ComponentDragger& getDragger() { return dragger_; }

    std::function<void(bool open)> onStateChanged;
    std::function<void()> onCloseClicked;
    std::function<void(bool attached)> onAttachmentChanged;

    void paint(juce::Graphics& g) override;
    void resized() override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    bool hitTest(int x, int y) override;

    static constexpr int kClosedW = 52;
    static constexpr int kClosedH = 54;
    static constexpr int kOpenW = 334;
    static constexpr int kOpenH = 408;

private:
    void timerCallback() override;

    static constexpr int kNumPts = 20;
    static constexpr int kAttachPtIndex = 0;

    struct PtArray { juce::Point<float> pts[kNumPts]; };

    PtArray closedPts_;
    PtArray openPts_;
    PtArray currentPts_;
    juce::Path currentPath_;
    juce::ComponentDragger dragger_;

    void defineClosedPoints(PtArray& p);
    void defineOpenPoints(PtArray& p);
    void interpolatePoints(float t);
    void rebuildPath();
    void syncBoundsAndContent();

    VisualState state_ = VisualState::ClosedDrip;
    AttachmentMode attachmentMode_ = AttachmentMode::AttachedToMixer;
    float animationT_ = 0.0f;
    juce::Rectangle<int> contentArea_;
    juce::Component* fxContent_ = nullptr;
    MixerPanel* mixerPanel_ = nullptr;
    juce::Point<int> lastMousePos_;
    bool wasDrag_ = false;
    bool phonePresentation_ = false;
    bool pinned_ = false;
    bool hasBubblePosition_ = false;
    juce::Point<int> bubblePosition_;
    juce::Rectangle<int> placementArea_;
    juce::Rectangle<int> fitBounds(juce::Rectangle<int> bounds, bool bubble = false) const;
    void prepareOpenBounds();
    void finishClose();

    static constexpr float kAnimDurationSec = 0.3f;
    static constexpr int kTimerIntervalMs = 16;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(SlimeSidePanel)
};

inline SlimeSidePanel::SlimeSidePanel(juce::Component* fxContent)
    : fxContent_(fxContent)
{
    jassert(fxContent_ != nullptr);
    setOpaque(false);
    fxContent_->setVisible(false);
    addChildComponent(fxContent_);
    defineClosedPoints(closedPts_);
    defineOpenPoints(openPts_);
    interpolatePoints(0.0f);
    rebuildPath();
    setSize(kClosedW, kClosedH);
}

inline juce::Rectangle<int> SlimeSidePanel::fitBounds(juce::Rectangle<int> b, bool bubble) const
{
    auto area = placementArea_;
    if (bubble && phonePresentation_ && getParentComponent())
        area = getParentComponent()->getLocalBounds().reduced(4);
    if (area.isEmpty()) return b;
    const auto r = fxpanel::fit({b.getX(), b.getY(), b.getWidth(), b.getHeight()},
        {area.getX(), area.getY(), area.getWidth(), area.getHeight()});
    return {r.x, r.y, r.width, r.height};
}

inline void SlimeSidePanel::setPhonePresentation(bool phone)
{
    if (phonePresentation_ == phone) return;
    phonePresentation_ = phone;
    if (phone)
    {
        setAttachmentMode(AttachmentMode::Detached);
        if (!isOpen() && !pinned_) setVisible(false);
    }
}

inline void SlimeSidePanel::setPlacementArea(juce::Rectangle<int> area)
{
    if (placementArea_ == area) return;
    placementArea_ = area;
    if (phonePresentation_ && !hasBubblePosition_ && !area.isEmpty())
    {
        bubblePosition_ = {area.getRight() - kClosedW, area.getY()};
        hasBubblePosition_ = true;
        if (!isOpen()) setTopLeftPosition(bubblePosition_);
    }
    if (isOpen()) setBounds(fitBounds({getX(), getY(), kOpenW, kOpenH}));
    else if (state_ == VisualState::ClosedDrip)
        setBounds(fitBounds({getX(), getY(), kClosedW, kClosedH}, true));
    constrainToPlacementArea();
    resized();
}

inline void SlimeSidePanel::constrainToPlacementArea()
{
    setBounds(fitBounds(getBounds(), state_ == VisualState::ClosedDrip));
    if (phonePresentation_ && state_ == VisualState::ClosedDrip)
        bubblePosition_ = getPosition();
}

inline void SlimeSidePanel::prepareOpenBounds()
{
    auto pos = getPosition();
    if (phonePresentation_ && state_ == VisualState::ClosedDrip && hasBubblePosition_)
        pos = bubblePosition_.translated(kClosedW - kOpenW, 0);
    setBounds(fitBounds({pos.x, pos.y, kOpenW, kOpenH}));
    setAlwaysOnTop(false);
    setVisible(true);
    toFront(false);
}

inline void SlimeSidePanel::finishClose()
{
    state_ = VisualState::ClosedDrip;
    auto pos = phonePresentation_ && hasBubblePosition_ ? bubblePosition_ : getPosition();
    setBounds(fitBounds({pos.x, pos.y, kClosedW, kClosedH}, true));
    if (phonePresentation_)
    {
        bubblePosition_ = getPosition();
        setAlwaysOnTop(pinned_);
        setVisible(pinned_);
    }
}

inline void SlimeSidePanel::nudgeDetached()
{
    const int dx = !placementArea_.isEmpty() && getRight() + 32 > placementArea_.getRight() ? -48 : 32;
    setBounds(fitBounds(getBounds().translated(dx, 20)));
    toFront(false);
}

inline void SlimeSidePanel::toggle()
{
    if (isOpen()) closePanel();
    else openPanel();
}

inline void SlimeSidePanel::closePanel()
{
    if (isOpen())
    {
        if (::DAW::graphics::isLite())
        {
            setAnimationState(0.f);
        }
        else
        {
            state_ = VisualState::Closing;
            startTimer(kTimerIntervalMs);
        }
    }
}

inline void SlimeSidePanel::openPanel()
{
    if (isOpen()) return;
    if (::DAW::graphics::isLite())
    {
        // Place the real rack and its hit targets immediately. On slow Canvas
        // devices the intermediate droplet can hide controls for many ticks.
        setAnimationState(1.f);
    }
    else
    {
        prepareOpenBounds();
        state_ = VisualState::Opening;
        syncBoundsAndContent();
        startTimer(kTimerIntervalMs);
    }
}

inline void SlimeSidePanel::setAttachmentMode(AttachmentMode m)
{
    if (attachmentMode_ != m)
    {
        attachmentMode_ = m;
        if (onAttachmentChanged) onAttachmentChanged(m == AttachmentMode::AttachedToMixer);
    }
}

inline void SlimeSidePanel::toggleAttachment()
{
    if (attachmentMode_ == AttachmentMode::AttachedToMixer)
    {
        attachmentMode_ = AttachmentMode::Detached;
        if (onAttachmentChanged) onAttachmentChanged(false);
    }
    else
    {
        attachmentMode_ = AttachmentMode::AttachedToMixer;
        if (onAttachmentChanged) onAttachmentChanged(true);
    }
}

inline void SlimeSidePanel::setAnimationState(float t)
{
    stopTimer();
    if (t >= 1.0f)
    {
        prepareOpenBounds();
        animationT_ = 1.0f;
        state_ = VisualState::OpenPuddle;
    }
    else
    {
        animationT_ = 0.0f;
        finishClose();
    }
    interpolatePoints(animationT_);
    rebuildPath();
    syncBoundsAndContent();
    repaint();
    if (onStateChanged) onStateChanged(isOpen());
}

inline void SlimeSidePanel::defineClosedPoints(PtArray& p)
{
    const float pts[kNumPts][2] = {
        {4, 13}, {6, 7}, {10, 4}, {15, 4},
        {22, 5}, {30, 7}, {37, 10}, {43, 15},
        {47, 21}, {48, 28}, {47, 35}, {44, 41},
        {39, 46}, {32, 49}, {25, 50}, {18, 49},
        {11, 45}, {7, 39}, {5, 31}, {4, 22}
    };
    for (int i = 0; i < kNumPts; ++i)
        p.pts[i] = { pts[i][0], pts[i][1] };
}

inline void SlimeSidePanel::defineOpenPoints(PtArray& p)
{
    const float pts[kNumPts][2] = {
        {4, 16}, {7, 6}, {18, 5}, {60, 8},
        {122, 14}, {196, 23}, {254, 31}, {298, 43},
        {324, 69}, {330, 121}, {326, 216}, {319, 284},
        {299, 340}, {267, 375}, {218, 398}, {162, 404},
        {101, 394}, {44, 356}, {15, 296}, {6, 207}
    };
    for (int i = 0; i < kNumPts; ++i)
        p.pts[i] = { pts[i][0], pts[i][1] };
}

inline void SlimeSidePanel::interpolatePoints(float t)
{
    const float tt = juce::jlimit(0.0f, 1.0f, t);
    for (int i = 0; i < kNumPts; ++i)
    {
        const float sx = placementArea_.isEmpty() ? 1.0f : juce::jmin(1.0f, (float)placementArea_.getWidth() / kOpenW);
        const float sy = placementArea_.isEmpty() ? 1.0f : juce::jmin(1.0f, (float)placementArea_.getHeight() / kOpenH);
        currentPts_.pts[i].x = closedPts_.pts[i].x + (openPts_.pts[i].x * sx - closedPts_.pts[i].x) * tt;
        currentPts_.pts[i].y = closedPts_.pts[i].y + (openPts_.pts[i].y * sy - closedPts_.pts[i].y) * tt;
    }
}

inline void SlimeSidePanel::rebuildPath()
{
    currentPath_.clear();
    auto& p = currentPath_;
    p.startNewSubPath(currentPts_.pts[0]);

    const float tension = 0.16f;
    for (int i = 0; i < kNumPts; ++i)
    {
        const auto& curr = currentPts_.pts[i];
        const auto& next = currentPts_.pts[(i + 1) % kNumPts];
        const auto& prev = currentPts_.pts[(i - 1 + kNumPts) % kNumPts];
        const auto& afterNext = currentPts_.pts[(i + 2) % kNumPts];

        // A long straight side meets a short upper corner. Limit each
        // tangent to the segment length so the corner cannot form a loop.
        const float distance = curr.getDistanceFrom(next) * 0.44f;
        const float k1 = juce::jmin(tension, distance / juce::jmax(1.f, prev.getDistanceFrom(next)));
        const float k2 = juce::jmin(tension, distance / juce::jmax(1.f, curr.getDistanceFrom(afterNext)));
        const float cpx1 = curr.x + (next.x - prev.x) * k1;
        const float cpy1 = curr.y + (next.y - prev.y) * k1;
        const float cpx2 = next.x - (afterNext.x - curr.x) * k2;
        const float cpy2 = next.y - (afterNext.y - curr.y) * k2;

        p.cubicTo(cpx1, cpy1, cpx2, cpy2, next.x, next.y);
    }
    p.closeSubPath();
}

inline void SlimeSidePanel::syncBoundsAndContent()
{
    if (fxContent_)
    {
        const int w = placementArea_.isEmpty() ? kOpenW : juce::jmin(kOpenW, placementArea_.getWidth());
        const int h = placementArea_.isEmpty() ? kOpenH : juce::jmin(kOpenH, placementArea_.getHeight());
        const int inset = juce::jmin(16, w / 18);
        const int top = juce::jmin(16, h / 16);
        const int foot = juce::jmin(54, h * 13 / 100);
        contentArea_ = { inset, top, juce::jmax(0, w - inset * 2), juce::jmax(0, h - top - foot) };
        fxContent_->setBounds(contentArea_);
        // The controls should not float outside the glass mid-morph.
        const bool reveal = isOpen() && animationT_ > 0.88f;
        if (reveal) fxContent_->setAlpha(juce::jlimit(0.f, 1.f, (animationT_ - .88f) / .12f));
        fxContent_->setVisible(reveal);
    }
}

inline void SlimeSidePanel::paint(juce::Graphics& g)
{
    const auto b = currentPath_.getBounds();
    if (b.isEmpty()) return;
    const float x = b.getX(), y = b.getY(), w = b.getWidth(), h = b.getHeight();
    if (::DAW::graphics::isLite())
    {
        g.setColour(lite::panel);
        g.fillPath(currentPath_);
        g.setColour(lite::rose);
        g.strokePath(currentPath_, juce::PathStrokeType(1.25f));
        if (animationT_ < .14f)
            fxglass::eye(g, b.withSizeKeepingCentre(w*.78f, w*.306f));
    }
    else
    {
        const auto rose = juce::Colour(0xffff24ab), ice = juce::Colour(0xff0aeaff);
        const auto violet = juce::Colour(0xff944aff);
        const bool tiny = animationT_ < .14f;
        const auto edge = [&](float width, float alpha)
        {
            juce::ColourGradient rim(rose, x, y + h*.24f, ice, x + w, y + h*.68f, false);
            rim.addColour(.18, juce::Colour(0xffff53d8));
            rim.addColour(.42, violet);
            rim.addColour(.68, juce::Colour(0xff656bff));
            rim.addColour(.91, juce::Colour(0xff58faff));
            rim.multiplyOpacity(alpha);
            g.setGradientFill(rim);
            g.strokePath(currentPath_, juce::PathStrokeType(width));
        };
        const auto light = [&](juce::Colour c, float u, float v, float radius, float alpha)
        {
            const float cx = x + u*w, cy = y + v*h, r = radius*w;
            g.setGradientFill(juce::ColourGradient(c.withAlpha(alpha),cx,cy,
                              c.withAlpha(0.f),cx+r,cy,true));
            g.fillEllipse(cx-r,cy-r,r*2.f,r*2.f);
        };
        edge(7.f, .10f);
        edge(4.f, .13f);
        juce::ColourGradient body(juce::Colour(0xfc211027), x,y,
                                  juce::Colour(0xfd060a19), x+w*.38f,y+h, false);
        body.addColour(.28, juce::Colour(0xfd0b0a19));
        body.addColour(.70, juce::Colour(0xfd0c091c));
        g.setGradientFill(body);
        g.fillPath(currentPath_);
        {
            juce::Graphics::ScopedSaveState clip(g);
            g.reduceClipRegion(currentPath_);
            light(rose, .06f,.01f,.39f,.18f);
            light(rose, .08f,.87f,.27f,.13f);
            light(violet, .86f,.05f,.33f,.17f);
            light(ice, .96f,.83f,.31f,.15f);
            light(violet, .53f,1.08f,.27f,.18f);
            edge(tiny ? 10.f : 32.f,.018f);
            edge(tiny ? 6.f : 20.f,.026f);
            edge(tiny ? 3.f : 12.f,.050f);
            edge(tiny ? 3.f : 8.f,.061f);
            edge(5.f,.13f);
            light(rose,.01f,.22f,.09f,.26f);
            light(ice,.97f,.53f,.095f,.20f);
        }
        edge(1.25f, .98f);
        g.setColour(juce::Colours::white.withAlpha(.51f));
        g.strokePath(currentPath_, juce::PathStrokeType(.45f));
        // Small specular catches follow the rim as the drop expands.
        for (int index : {1, 5, 8, 13, 17})
        {
            const auto point = currentPts_.pts[index];
            const float u = (point.x-x)/w, v = (point.y-y)/h;
            light(index < 6 || index == 17 ? rose : ice,u,v,tiny ? .10f : .047f,.26f);
            light(juce::Colours::white,u,v,tiny ? .035f : .012f,.84f);
        }
        if (tiny)
        {
            const auto c = b.getCentre();
            light(violet,.5f,.55f,.51f,.36f);
            fxglass::eye(g, {c.x-w*.39f, c.y-h*.116f, w*.78f, w*.306f});
        }
    }
}

inline void SlimeSidePanel::resized()
{
    interpolatePoints(animationT_);
    rebuildPath();
    syncBoundsAndContent();
}

inline void SlimeSidePanel::mouseDown(const juce::MouseEvent& e)
{
    wasDrag_ = false;
    if (!isAttached())
        dragger_.startDraggingComponent(this, e);
}

inline void SlimeSidePanel::mouseDrag(const juce::MouseEvent& e)
{
    if (!isAttached() && e.getDistanceFromDragStart() >= 8)
    {
        wasDrag_ = true;
        dragger_.dragComponent(this, e, nullptr);
        constrainToPlacementArea();
    }
}

inline void SlimeSidePanel::mouseUp(const juce::MouseEvent& e)
{
    if (state_ == VisualState::ClosedDrip && !wasDrag_
        && e.getDistanceFromDragStart() < 8 && hitTest((int)e.position.x, (int)e.position.y))
        openPanel();
}

inline bool SlimeSidePanel::hitTest(int x, int y)
{
    if (state_ == VisualState::ClosedDrip) return getLocalBounds().contains(x, y);
    // Keep the entire compact header reachable under the sloping shoulder.
    if (isOpen() && contentArea_.withHeight(56).contains(x,y)) return true;
    return currentPath_.contains((float)x, (float)y);
}

inline void SlimeSidePanel::timerCallback()
{
    const float step = (float)kTimerIntervalMs / 1000.0f / kAnimDurationSec;

    if (state_ == VisualState::Opening)
    {
        animationT_ = juce::jmin(1.0f, animationT_ + step);
        if (animationT_ >= 1.0f)
        {
            animationT_ = 1.0f;
            state_ = VisualState::OpenPuddle;
            stopTimer();
            if (onStateChanged) onStateChanged(true);
        }
    }
    else if (state_ == VisualState::Closing)
    {
        animationT_ = juce::jmax(0.0f, animationT_ - step);
        if (animationT_ <= 0.0f)
        {
            animationT_ = 0.0f;
            finishClose();
            stopTimer();
            if (onStateChanged) onStateChanged(false);
        }
    }
    else
    {
        stopTimer();
        return;
    }

    interpolatePoints(animationT_);
    rebuildPath();
    syncBoundsAndContent();
    repaint();
}

} // namespace DAW
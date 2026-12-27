#pragma once
#include "ApexSelectionSheet.h"
#include "ApexPhoneToolsVisuals.h"
#include <JuceHeader.h>
#include "../ThemeCore/Theme.h"
#include "../FloatingWindowCore/FloatingWindowBase.h"
#include "GlassMixerLookAndFeel.h"
#include "FloatingGlass.h"
#include "ButtonTapFeedback.h"
#include "MixerMetalFrame.h"
#include "MobilePanelGeometry.h"

namespace DAW {

/**
 * MixerWindow — Floating mixer chrome.
 * Toolbar buttons are embedded in the title bar right zone,
 * reclaiming the entire content area for track strips.
 */
class MixerWindow : public FloatingWindowBase
{
public:
    static constexpr int kMinTopY   = 28;
    static constexpr int kMixerMinH = 260;

    // Button state — kept in sync by whoever owns the MixerPanel.
    bool bgActive        = false;
    bool sidePanelOpen  = false;
    bool browserOpen    = false;
    bool cableVisible   = true;
    bool offscreenVisible = true;

    std::function<void()> onBubblegumClicked;
    std::function<void()> onSidePanelClicked;
    std::function<void()> onBrowserClicked;
    std::function<void()> onCableToggleClicked;
    std::function<void()> onOffscreenToggleClicked;
    std::function<void()> onSettingsClicked;
    std::function<void()> onDockRequested;
    std::function<void()> onResetSizeClicked;

    // Toolbar IDs are public so the responsive layout can be tested without
    // constructing a native window.  The order is also the priority order:
    // earlier actions remain visible longer; hidden actions move to overflow.
    enum ToolbarButtonId
    {
        kSettings = 0,
        kSidePanel,
        kBrowser,
        kCable,
        kOffscreen,
        kBG,
        kReset,
        kOverflow
    };

    struct ToolbarButtonLayout
    {
        juce::Rectangle<float> bounds;
        int id = kSettings;
    };

    /**
     * Computes the protected title-bar right zone.  At narrow widths the
     * toolbar starts after a title guard instead of crossing the centered
     * MIXER label; the responsive button layout then uses overflow.
     */
    static juce::Rectangle<float> computeResponsiveToolbarZone(int windowWidth) noexcept
    {
        const float width = (float) juce::jmax(0, windowWidth);
        const float right = juce::jmax(0.0f, width - 10.0f);
        const float requestedLeft = width - 220.0f - 10.0f;
        const float titleGuardLeft = width * 0.5f + 42.0f;
        const float left = juce::jlimit(0.0f, right,
                                        juce::jmax(requestedLeft, titleGuardLeft));
        return { left, 0.0f, right - left,
                 (float) FloatingWindowBase::kTitleH };
    }

    juce::Rectangle<float> getTitleBarRightZone() const override
    {
        const int inset = frameInset();
        if (!phonePresentation_)
        {
            // On larger desktop and tablet windows widen the icon targets.
            const auto zone = computeResponsiveToolbarZone(getWidth()).translated(0.f, (float) inset);
            return zone.withLeft(juce::jmin(zone.getX(), juce::jmax(zone.getRight()-290.f,
                                                                     getWidth()*.5f+42.f)));
        }

        // Align actions to the right edge. At narrow widths the title yields
        // first, preserving the two window controls, drag space and overflow.
        const int right = getWidth() - inset;
        const int left = juce::jmax(right - 190, getWidth() < 304
            ? inset + 92 : getWidth() / 2 + 35);
        return { (float) left, (float) inset, (float) juce::jmax(0, right - left), (float) kTitleH };
    }

    // Keep the eye, title and grab mark centred between the actual controls.
    // A narrow toolbar can give up decoration without losing its drag area.
    static float centeredTitleWidth(int width, int leftEnd, int rightStart) noexcept
    {
        if (width < 304) return 0.f;
        const float centre = width * .5f;
        const float space = 2.f * (juce::jmin(centre-leftEnd, rightStart-centre) - 3.f);
        return space >= 54.f ? juce::jmin(space, 164.f) : 0.f;
    }

    /** Pure responsive one-row layout used by paint, hit-testing, and tests. */
    static std::vector<ToolbarButtonLayout> computeToolbarLayout(
        juce::Rectangle<float> zone)
    {
        struct Spec { int id; float width; };
        constexpr Spec specs[] = {
            { kSettings, 22.0f }, { kSidePanel, 22.0f },
            { kBrowser, 22.0f },  { kCable, 22.0f },
            { kOffscreen, 22.0f }, { kBG, 30.0f }, { kReset, 30.0f }
        };
        constexpr float leftPad = 4.0f;
        constexpr float rightPad = 4.0f;
        constexpr float overflowW = 22.0f;
        constexpr float overflowGap = 3.0f;

        const auto gapBefore = [](int index) -> float
        {
            if (index == 0) return 0.0f;
            if (index == 1 || index == 5 || index == 6) return 10.0f;
            return 3.0f;
        };

        const auto requiredWidth = [&](int count, bool withOverflow) -> float
        {
            float result = leftPad + rightPad;
            for (int i = 0; i < count; ++i)
                result += specs[i].width + gapBefore(i);
            if (withOverflow)
                result += (count > 0 ? overflowGap : 0.0f) + overflowW;
            return result;
        };

        if (zone.getWidth() <= 0.0f)
            return {};

        constexpr int numSpecs = (int) (sizeof (specs) / sizeof (specs[0]));
        int visibleCount = numSpecs;
        if (requiredWidth(visibleCount, false) > zone.getWidth())
        {
            visibleCount = 0;
            for (int count = 1; count <= numSpecs; ++count)
                if (requiredWidth(count, true) <= zone.getWidth())
                    visibleCount = count;
                else
                    break;
        }

        const bool hasOverflow = visibleCount < numSpecs;
        if (hasOverflow && requiredWidth(visibleCount, true) > zone.getWidth())
            return {};

        std::vector<ToolbarButtonLayout> result;
        result.reserve((size_t) visibleCount + (hasOverflow ? 1u : 0u));
        float x = zone.getX() + leftPad;
        const float y = zone.getY() + (zone.getHeight() - 20.0f) * 0.5f;
        for (int i = 0; i < visibleCount; ++i)
        {
            x += gapBefore(i);
            result.push_back({ { x, y, specs[i].width, 20.0f }, specs[i].id });
            x += specs[i].width;
        }

        if (hasOverflow)
        {
            if (visibleCount > 0)
                x += overflowGap;
            result.push_back({ { x, y, overflowW, 20.0f }, kOverflow });
        }
        return result;
    }

    void bindMultipleSelect(juce::Value& enabled, std::function<void()> toggle)
    {
        multiSelect_.getToggleStateValue().referTo(enabled);
        multiSelect_.onClick = [this, toggle = std::move(toggle)] {
            if (multiSelect_.allowCommand() && toggle) toggle();
        };
    }

    MixerWindow() : FloatingWindowBase("MIXER")
    {
        addMouseListener(&frameResize_, true);
        setUseOpaqueBackdrop(true);
        setBufferedToImage(false);
        setLookAndFeel(&glassStyle_);
        setMinimumSize(kMinW, kMixerMinH);
        setHideTrafficLights(true);
        multiSelect_.floatingMixerGlass = true;
        addAndMakeVisible(multiSelect_);
        setSize(800, 340);

        setPhonePresentation(false);

        titleBarRightPainter = [this](juce::Graphics& g, juce::Rectangle<float> zone)
        { paintToolbar(g, zone); };

        titleBarRightHitTest = [this](juce::Point<float> p) -> bool
        { return toolbarHitTest(p); };

        titleBarRightMouseDown = [this](juce::Point<float> p)
        { handleToolbarClick(p); };

        titleBarRightMouseMove = [this](juce::Point<float> p)
        {
            if (getTitleBarRightZone().contains(p))
                repaint(getTitleBarRightZone().toNearestInt());
        };
    }

    /** Phone toolbar actions are deferred until a stationary finger release. */
    void setPhonePresentation(bool phone) noexcept
    {
        phonePresentation_ = phone;
        dragHeaderHeight_ = kTitleH + frameInset();
        snapOnDrag_ = !phone;
        setResizeGripWidth(frameInset());
        pendingPhoneToolbarTap_.invalidate();
        toolbarFeedback_.clear();
    }

    void setMobileRoutingVisualsEnabled(bool enabled)
    {
        if (mobileRoutingVisualsEnabled_ == enabled) return;
        mobileRoutingVisualsEnabled_ = enabled;
        resized();
        repaint();
    }

    int floatingChromeWidth() const noexcept { return 2 * frameInset(); }
    int fittedWidth(int contentWidth, int available) const noexcept
    {
        return juce::jmin(available, juce::jmax(kMinW, contentWidth + floatingChromeWidth()));
    }
    void resetWidthFit() noexcept { frameResize_.manual = false; }
    bool followsContentWidth() const noexcept
    {
        return !frameResize_.manual && !isEmbedded() && !isMinimized() && !isMaximized()
            && getSnapMode() == SnapMode::None;
    }
    void fitToChannels(int contentWidth, int left, int available)
    {
        if (!followsContentWidth() || available <= 0 || contentWidth <= 0) return;
        const int width = fittedWidth(contentWidth, available);
        setBounds(juce::jlimit(left, left + available - width, getX()), getY(), width, getHeight());
    }

    int floatingChromeHeight() const noexcept { return 2 * frameInset() + kTitleH; }

    juce::Rectangle<int> getMobileRoutingLane() const noexcept
    {
        if (!isEmbedded() || !mobileRoutingVisualsEnabled_ || isMinimized()) return {};
        // In immersive mode the viewport fills the entire shell.
        const auto area = getLocalBounds();
        const int h = mobile::phoneMixerRoutingLaneHeight(area.getHeight());
        return h > 0 ? area.withTrimmedTop(area.getHeight() - h) : juce::Rectangle<int>{};
    }

    void setContent(juce::Component* content)
    {
        content_ = content;
        // MixerStrip handles single-finger channel swipes and owns each
        // thumb drag. A second, inertial JUCE drag listener can otherwise
        // scroll the same channels during a vertical fader or pinch gesture.
        // This viewport never hosts the portrait arranger.
        if (auto* vp = dynamic_cast<juce::Viewport*>(content_))
            vp->setScrollOnDragMode(juce::Viewport::ScrollOnDragMode::never);
        if (content_) addAndMakeVisible(content_);
        layoutContent();
    }

    void refreshToolbar() { repaint(getTitleBarRightZone().toNearestInt()); }

    ~MixerWindow() override
    {
        removeMouseListener(&frameResize_);
        setLookAndFeel(nullptr);
    }

protected:
    void paint(juce::Graphics& g) override
    {
        g.fillAll(juce::Colour(hardware::liteHardware ? 0xff15171e : 0xff090a10));
        if (isEmbedded()) return;
        const auto bounds = getLocalBounds().toFloat();
        const auto header = bounds.reduced((float)frameInset()).withHeight((float)kTitleH);
        floatingglass::frame(g,bounds,(float)frameInset());
        if (!g.clipRegionIntersects(header.getSmallestIntegerContainer())) return;
        floatingglass::header(g,header);
        const auto zone = getTitleBarRightZone();
        const int leftEnd = multiSelect_.isVisible() ? multiSelect_.getRight()
                                                     : juce::roundToInt(windowButton(2).getRight());
        const float width = centeredTitleWidth(getWidth(),leftEnd,(int)zone.getX());
        if (width > 0.f)
        {
            const auto cell = header.withSizeKeepingCentre(width,header.getHeight());
            floatingglass::title(g,cell.withTrimmedBottom(4.f),"MIXER",14.f);
            auto grab = cell.withSizeKeepingCentre(38.f,1.75f).withY(cell.getBottom()-5.f);
            if constexpr (hardware::liteHardware)
            {
                g.setColour(juce::Colour(0xffff4788));
                g.fillRect(grab);
            }
            else
            {
                g.setGradientFill(floatingglass::spectrum(grab));
                g.fillRoundedRectangle(grab,.88f);
            }
        }
        const auto mouse = getMouseXYRelative().toFloat();
        for (int id : { 1, 2 })
        {
            const auto box = windowButton(id);
            const bool hover = box.contains(mouse);
            const auto face = box.reduced(2.f, 2.f);
            floatingglass::button(g,face,id == 2 && isMaximized(),hover);
            g.setColour(juce::Colour(hover ? 0xffffffff : 0xffeeeafa));
            const auto c = box.getCentre();
            if (id == 1)
            {
                g.drawLine(c.x - 6.f, c.y, c.x + 6.f, c.y, 2.f);
                continue;
            }
            for (int dx : {-1, 1})
                for (int dy : {-1, 1})
                {
                    const float x = c.x + 7.f * dx, y = c.y + 5.5f * dy;
                    g.drawLine(x, y, x - dx * 5.f, y, 1.8f);
                    g.drawLine(x, y, x, y - dy * 4.f, 1.8f);
                }
        }
        paintToolbar(g, zone);
        toolbarFeedback_.paint(g);
    }

    void paintOverChildren(juce::Graphics& g) override
    {
        if (isEmbedded()) return;
        const auto bounds = getLocalBounds().toFloat();
        if (bounds.reduced((float)frameInset()).contains(g.getClipBounds().toFloat())) return;
        juce::Graphics::ScopedSaveState save(g);
        g.excludeClipRegion(getLocalBounds().reduced(frameInset()).withTrimmedTop(kTitleH));
        floatingglass::rim(g,bounds,(float)frameInset());
        const auto edge = bounds.reduced(1.f);
        if (getSnapMode() == SnapMode::None && !isMinimized())
        {
            g.setColour(juce::Colour(0xffb4efff));
            for (float length : { 6.f, 10.f })
                g.drawLine(edge.getRight() - length, edge.getBottom() - 2.f,
                           edge.getRight() - 2.f, edge.getBottom() - length, 1.3f);
        }
    }

    void layoutContent() override
    {
        const int left = (int) windowButton(2).getRight() + 4;
        const int width = juce::jmin(48, getWidth() / 2 - 32 - left);
        multiSelect_.setVisible(!isEmbedded() && width >= 38);
        if (multiSelect_.isVisible())
            multiSelect_.setBounds(left, frameInset(), width, kTitleH);
        if (content_) content_->setVisible(!isMinimized());
        if (content_ && !isMinimized())
        {
            auto ca = isEmbedded() ? getLocalBounds()
                : getLocalBounds().reduced(frameInset()).withTrimmedTop(kTitleH);
            const auto footer = getMobileRoutingLane();
            if (!footer.isEmpty())
            {
                ca.removeFromBottom(footer.getHeight());
                // Fullscreen retains its background. Only the actual strip
                // viewport needs space for the two lateral routing tabs.
                const int inset = juce::jlimit(0, 40, (ca.getWidth()-200)/2);
                ca = ca.reduced(inset,0);
            }
            content_->setBounds(ca);
            if (auto* vp = dynamic_cast<juce::Viewport*>(content_))
            {
                if (auto* panel = vp->getViewedComponent())
                {
                    // A horizontal-only resize can change the pinned Master
                    // width even if the panel bounds have not changed.
                    panel->resized();
                    const int sbH = panel->getWidth() > ca.getWidth() ? vp->getScrollBarThickness() : 0;
                    panel->setSize(panel->getWidth(), juce::jmax(1, ca.getHeight() - sbH));
                }
            }
        }
    }

public:
    // MainComponent explicitly relayouts the floating Mixer after opening it.
    // Keep this override public, matching FloatingWindowBase::resized().
    void resized() override
    {
        pendingPhoneToolbarTap_.invalidate();
        toolbarFeedback_.clear();
        FloatingWindowBase::resized();
    }

    void visibilityChanged() override
    {
        pendingPhoneToolbarTap_.invalidate();
        toolbarFeedback_.clear();
        headerDragSource_ = -1;
        FloatingWindowBase::visibilityChanged();
    }

protected:
    void mouseDown(const juce::MouseEvent& e) override
    {
        if (isEmbedded() || headerDragSource_ >= 0) return;
        const auto [bounds, id] = chromeButtonAt(e.position);
        if (id != 0 || pendingPhoneToolbarTap_.activeCount != 0)
        {
            toFront(true);
            pendingPhoneToolbarTap_.begin(id, e.source.getIndex());
            if (pendingPhoneToolbarTap_.eligible) toolbarFeedback_.press(bounds);
            else toolbarFeedback_.clear();
            return;
        }
        headerDragSource_ = e.source.getIndex();
        FloatingWindowBase::mouseDown(e);
    }

    void mouseDrag(const juce::MouseEvent& e) override
    {
        if (pendingPhoneToolbarTap_.activeCount != 0)
        {
            pendingPhoneToolbarTap_.move(e.source.getIndex(),
                                         e.getDistanceFromDragStartX(),
                                         e.getDistanceFromDragStartY());
            if (!pendingPhoneToolbarTap_.eligible) toolbarFeedback_.clear();
            return;
        }
        if (headerDragSource_ != e.source.getIndex()) return;
        FloatingWindowBase::mouseDrag(e);
        clampTop();
    }

    void mouseUp(const juce::MouseEvent& e) override
    {
        if (pendingPhoneToolbarTap_.activeCount != 0)
        {
            const int pressed = pendingPhoneToolbarTap_.pressed;
            const bool accepted = pendingPhoneToolbarTap_.release(e.source.getIndex(), chromeButtonAt(e.position).id,
                    e.getDistanceFromDragStartX(), e.getDistanceFromDragStartY());
            toolbarFeedback_.release(accepted);
            if (accepted)
            {
                if (pressed >= 100)
                {
                    // Keep the native snap menu and minimize/restore callbacks.
                    const float centreX = (float) kBtnPadL + (float) kBtnSize * 0.5f
                                        + (pressed == 102 ? (float)(kBtnSize + kBtnGap) : 0.0f);
                    FloatingWindowBase::mouseDown(e.withNewPosition(
                        juce::Point<float>(centreX, (float) kTitleH * 0.5f)));
                }
                else
                    invokeToolbarAction(pressed - 1);
            }
            return;
        }
        if (headerDragSource_ != e.source.getIndex()) return;
        headerDragSource_ = -1;
        FloatingWindowBase::mouseUp(e);
        clampTop();
    }

    void mouseDoubleClick(const juce::MouseEvent& e) override
    {
        if (!phonePresentation_ && !e.source.isTouch() && !isEmbedded()
            && e.y < dragHeaderHeight_ && chromeButtonAt(e.position).id == 0)
            FloatingWindowBase::mouseDoubleClick(e.withNewPosition(
                juce::Point<float>(e.position.x, (float) kTitleH * .5f)));
    }

    void mouseMove(const juce::MouseEvent& e) override
    {
        const bool grip = !isEmbedded() && e.y <= dragHeaderHeight_ && chromeButtonAt(e.position).id == 0;
        setMouseCursor(grip ? CursorThemeCore::getHand() : CursorThemeCore::getDefaultArrow());
        repaintHeader();
    }
    void mouseExit(const juce::MouseEvent&) override { repaintHeader(); }

private:
    GlassMixerLookAndFeel glassStyle_;
    phoneui::MultipleSelectButton multiSelect_;
    bool phonePresentation_ = false;
    // Only an actual change made through our own outer resize border opts
    // out. Programmatic placement, title drags and strip grips keep the fit.
    struct FrameResize final : juce::MouseListener
    {
        explicit FrameResize(juce::Component& owner) : window(owner) {}
        juce::Component& window;
        bool manual = false;
        int startWidth = 0;
        void mouseDown(const juce::MouseEvent& e) override
        {
            if (isFrame(e)) startWidth = window.getWidth();
        }
        void mouseDrag(const juce::MouseEvent& e) override
        {
            if (isFrame(e) && startWidth != window.getWidth()) manual = true;
        }
        bool isFrame(const juce::MouseEvent& e) const
        {
            return dynamic_cast<juce::ResizableBorderComponent*>(e.originalComponent)
                && e.originalComponent->getParentComponent() == &window;
        }
    } frameResize_{*this};
    bool mobileRoutingVisualsEnabled_ = false;
    mobile::PhoneTransportTapState pendingPhoneToolbarTap_;
    ButtonTapFeedback toolbarFeedback_{*this};
    int headerDragSource_ = -1;
    int frameInset() const noexcept { return phonePresentation_ ? 14 : kFrameInset; }
    void repaintHeader() { if (!isEmbedded()) repaint(0, frameInset(), getWidth(), kTitleH); }
    juce::Rectangle<float> windowButton(int id) const noexcept
    {
        const float w = phonePresentation_ ? 42.f : 32.f;
        return { (float)frameInset() + (id - 1) * w, (float)frameInset(), w, (float) kTitleH };
    }
    ToolbarButtonLayout chromeButtonAt(juce::Point<float> p) const
    {
        if (isEmbedded()) return {};
        for (int id : {1, 2})
            if (windowButton(id).contains(p)) return {windowButton(id), 100 + id};
        // +1 reserves zero for no button. kSettings itself has ID zero.
        for (const auto& btn : buildBtns(getTitleBarRightZone()))
            if (btn.bounds.contains(p)) return {btn.bounds, btn.id + 1};
        return {};
    }
    juce::Component* content_ = nullptr;
    void clampTop() { if (!isEmbedded() && getBounds().getY() < kMinTopY) setTopLeftPosition(getBounds().getX(), kMinTopY); }


    using Btn = ToolbarButtonLayout;

    std::vector<Btn> buildBtns(juce::Rectangle<float> zone) const
    {
        if (!phonePresentation_)
        {
            auto buttons = computeToolbarLayout(zone);
            const float step = buttons.empty() ? 0.f : (zone.getWidth()-4.f)/(float) buttons.size();
            float x = zone.getX() + 2.f;
            for (auto& button : buttons)
            {
                button.bounds = { x, zone.getY(), step - 2.f, zone.getHeight() };
                x += step;
            }
            return buttons;
        }

        const auto phone = mobile::phoneMixerRoutingToolbarLayout(
            juce::roundToInt(zone.getWidth()), juce::roundToInt(zone.getHeight()));
        std::vector<Btn> buttons;
        buttons.reserve((size_t) phone.count);
        for (int i = 0; i < phone.count; ++i)
        {
            const auto& item = phone.buttons[i];
            const int id = item.action == mobile::phoneMixerBrowser ? kBrowser
                         : item.action == mobile::phoneMixerFXChain ? kSidePanel
                         : item.action == mobile::phoneMixerReset ? kReset
                         : item.action == mobile::phoneMixerCables ? kCable : kOverflow;
            const auto& b = item.bounds;
            buttons.push_back({ { zone.getX() + (float) b.x,
                                  zone.getY() + (float) b.y,
                                  (float) b.width, (float) b.height }, id });
        }
        return buttons;
    }

    bool isOn(int id) const
    {
        if (id == kBG)        return bgActive;
        if (id == kSidePanel) return sidePanelOpen;
        if (id == kBrowser)   return browserOpen;
        if (id == kCable)     return cableVisible;
        if (id == kOffscreen) return offscreenVisible;
        return false;
    }

    // ── Paint ─────────────────────────────────────────────────────────────
    void paintToolbar(juce::Graphics& g, juce::Rectangle<float> zone)
    {
        juce::Graphics::ScopedSaveState paintState(g);
        g.reduceClipRegion(zone.toNearestInt());
        const auto mouse = getMouseXYRelative().toFloat();
        for (const auto& btn : buildBtns(zone))
        {
            const bool on = isOn(btn.id);
            const bool hot = btn.bounds.contains(mouse);
            const auto face = btn.bounds.reduced(.75f, 2.f);
            floatingglass::button(g,face,on,hot);
            const auto ink = juce::Colour(on ? 0xffff9bda : hot ? 0xffffffff : 0xffe0daf5);
            const auto centre = btn.bounds.getCentre();
            juce::Graphics::ScopedSaveState iconState(g);
            g.addTransform(juce::AffineTransform::scale(phonePresentation_ ? 1.28f : 1.12f,
                                                       phonePresentation_ ? 1.28f : 1.12f,
                                                       centre.x, centre.y));
            drawIcon(g, btn.id, centre, ink);
        }
    }

    void drawIcon(juce::Graphics& g, int id, juce::Point<float> c, juce::Colour col)
    {
        g.setColour(col);
        switch (id)
        {
            case kSettings:
            {
                // Gear: centre circle + 6 teeth
                const float ri = 2.2f, ro = 4.8f;
                g.drawEllipse(c.x - ri, c.y - ri, ri * 2.f, ri * 2.f, 1.1f);
                for (int i = 0; i < 6; ++i)
                {
                    float a = juce::MathConstants<float>::twoPi * i / 6.f;
                    float ca_ = std::cos(a), sa_ = std::sin(a);
                    float halfW = 1.0f;
                    float ax = c.x + ca_ * (ri + 0.5f);
                    float ay = c.y + sa_ * (ri + 0.5f);
                    float bx = c.x + ca_ * ro;
                    float by = c.y + sa_ * ro;
                    g.drawLine(ax, ay, bx, by, 1.6f);
                    (void)halfW;
                }
                break;
            }
            case kSidePanel:
            {
                // Outer rect + left divider (FX panel layout icon)
                g.drawRoundedRectangle(c.x - 6.f, c.y - 5.f, 12.f, 10.f, 1.5f, 1.2f);
                g.drawLine(c.x - 1.5f, c.y - 5.f, c.x - 1.5f, c.y + 5.f, 1.2f);
                // Three small horizontal lines on right section (suggests plugin list)
                for (int i = 0; i < 3; ++i)
                {
                    float ly = c.y - 2.5f + i * 2.5f;
                    g.drawLine(c.x + 0.f, ly, c.x + 4.5f, ly, 0.9f);
                }
                break;
            }
            case kBrowser:
            {
                // Magnifying glass
                g.drawEllipse(c.x - 4.5f, c.y - 5.f, 7.5f, 7.5f, 1.3f);
                g.drawLine(c.x + 1.8f, c.y + 1.8f, c.x + 4.8f, c.y + 4.8f, 1.6f);
                break;
            }
            case kCable:
            {
                // Two anchor nodes connected by a sagging arc
                const float nr = 1.8f;
                g.fillEllipse(c.x - 6.5f, c.y - 1.5f - nr, nr * 2.f, nr * 2.f);
                g.fillEllipse(c.x + 6.5f - nr * 2.f, c.y - 1.5f - nr, nr * 2.f, nr * 2.f);
                juce::Path cable;
                cable.startNewSubPath(c.x - 4.5f, c.y - 1.5f);
                cable.cubicTo(c.x - 2.f, c.y + 4.f, c.x + 2.f, c.y + 4.f, c.x + 4.5f, c.y - 1.5f);
                g.strokePath(cable, juce::PathStrokeType(1.4f,
                    juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                break;
            }
            case kOffscreen:
            {
                // Offscreen bubble indicator: circle with left/right arrows
                g.drawEllipse(c.x - 4.5f, c.y - 4.5f, 9.f, 9.f, 1.3f);
                // Left arrow
                juce::Path la;
                la.startNewSubPath(c.x - 1.5f, c.y - 2.f);
                la.lineTo(c.x - 4.f, c.y);
                la.lineTo(c.x - 1.5f, c.y + 2.f);
                g.strokePath(la, juce::PathStrokeType(1.2f, juce::PathStrokeType::mitered, juce::PathStrokeType::butt));
                // Right arrow
                juce::Path ra;
                ra.startNewSubPath(c.x + 1.5f, c.y - 2.f);
                ra.lineTo(c.x + 4.f, c.y);
                ra.lineTo(c.x + 1.5f, c.y + 2.f);
                g.strokePath(ra, juce::PathStrokeType(1.2f, juce::PathStrokeType::mitered, juce::PathStrokeType::butt));
                break;
            }
case kBG:
            {
                // Send-wave arc above "BG" text — looks like a broadcast/routing icon
                juce::Path arc;
                arc.startNewSubPath(c.x - 5.f, c.y - 1.5f);
                arc.quadraticTo(c.x, c.y - 6.5f, c.x + 5.f, c.y - 1.5f);
                g.strokePath(arc, juce::PathStrokeType(1.3f,
                    juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                g.setFont(juce::Font(7.5f, juce::Font::bold));
                g.drawText("BG", juce::Rectangle<float>(c.x - 8.f, c.y + 0.5f, 16.f, 9.f),
                           juce::Justification::centred);
                break;
            }
            case kReset:
            {
                // Reset icon: circular arrow (arc + arrowhead) — restores the
                // default mixer size/position.
                const float r = 4.6f;
                juce::Path circ;
                circ.addArc(c.x - r, c.y - r, r * 2.f, r * 2.f, 0.f, juce::MathConstants<float>::pi * 1.5f, true);
                g.strokePath(circ, juce::PathStrokeType(1.3f,
                    juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                // Arrowhead at the arc start (top of the circle)
                juce::Path head;
                head.startNewSubPath(c.x + 2.2f, c.y - r - 2.1f);
                head.lineTo(c.x, c.y - r);
                head.lineTo(c.x + 2.2f, c.y - r + 2.1f);
                g.strokePath(head, juce::PathStrokeType(1.2f,
                    juce::PathStrokeType::mitered, juce::PathStrokeType::butt));
                break;
            }
            case kOverflow:
            {
                g.setFont(juce::Font(13.0f, juce::Font::bold));
                g.drawText("...", juce::Rectangle<float>(c.x - 9.0f, c.y - 8.0f,
                                                           18.0f, 16.0f),
                           juce::Justification::centred);
                break;
            }
        }
    }

    bool toolbarHitTest(juce::Point<float> p) const
    {
        for (auto& btn : buildBtns(getTitleBarRightZone()))
            if (btn.bounds.contains(p)) return true;
        return false;
    }

    static juce::String toolbarActionName(int id)
    {
        switch (id)
        {
            case kSettings:  return "Mixer Settings";
            case kSidePanel: return "FX Chain";
            case kBrowser:   return "Plugin Browser";
            case kCable:     return "Bubblegum Cables";
            case kOffscreen: return "Offscreen Endpoints";
            case kBG:        return "Bubblegum Mode";
            case kReset:     return "Reset Mixer Size";
            default:         return {};
        }
    }

    void showToolbarOverflowMenu()
    {
        const auto visible = buildBtns(getTitleBarRightZone());
        const auto isVisible = [&visible](int id)
        {
            for (const auto& btn : visible)
                if (btn.id == id)
                    return true;
            return false;
        };

        juce::PopupMenu menu;
        constexpr int menuBase = 100;
        bool addedAny = false;
        for (int id = kSettings; id <= kReset; ++id)
        {
            // On mobile the cable switch controls the optional routing workspace.
            // Offscreen navigation follows that same switch.
            if (phonePresentation_ && id != kBrowser
                                   && id != kSidePanel && id != kReset && id != kCable)
                continue;
            if (isVisible(id))
                continue;

            menu.addItem(menuBase + id, toolbarActionName(id), true, isOn(id));
            addedAny = true;
        }

        if (!addedAny)
            return;

        juce::Component::SafePointer<MixerWindow> safeThis(this);
        ::DAW::UI::showApexMenu(menu, juce::PopupMenu::Options().withTargetComponent(this),
                           [safeThis, menuBase](int result)
                           {
                               if (auto* self = safeThis.getComponent())
                                   if (result >= menuBase && result <= menuBase + kReset)
                                       self->invokeToolbarAction(result - menuBase);
                           });
    }

    void invokeToolbarAction(int id)
    {
        switch (id)
        {
            case kSettings:  if (onSettingsClicked) onSettingsClicked(); break;
            case kSidePanel: if (onSidePanelClicked) onSidePanelClicked(); break;
            case kBrowser:   if (onBrowserClicked) onBrowserClicked(); break;
            case kCable:     if (onCableToggleClicked) onCableToggleClicked(); break;
            case kOffscreen: if (onOffscreenToggleClicked) onOffscreenToggleClicked(); break;
            case kBG:        if (onBubblegumClicked) onBubblegumClicked(); break;
            case kReset:     if (onResetSizeClicked) onResetSizeClicked(); break;
            case kOverflow:  showToolbarOverflowMenu(); break;
            default:         break;
        }
        repaint(getTitleBarRightZone().toNearestInt());
    }

    void handleToolbarClick(juce::Point<float> p)
    {
        for (auto& btn : buildBtns(getTitleBarRightZone()))
        {
            if (!btn.bounds.contains(p)) continue;
            invokeToolbarAction(btn.id);
            return;
        }
    }

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(MixerWindow)
};

} // namespace DAW

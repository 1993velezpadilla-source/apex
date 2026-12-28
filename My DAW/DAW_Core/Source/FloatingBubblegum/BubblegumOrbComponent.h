#pragma once
#include <JuceHeader.h>
#include "BubblegumOrbMotionCore.h"
#include "BubblegumOrbGlass.h"
#include "BubblegumOrbDripCore.h"
#include "BubblegumOrbAudioEnvelopeCore.h"
#include "BubblegumOrbAudioReactiveCore.h"
#include "BubblegumOrbReactiveDripCore.h"
#include "../Bubblegum/BubblegumV2System.h"
#include "../TrackCore/Track.h"
#include "../UICore/CursorThemeCore.h"
#include "../UICore/GraphicsQuality.h"

namespace DAW {

/**
 * BubblegumOrbComponent — the floating Bubblegum launcher orb.
 *
 * Always visible on screen. Acts as the primary Bubblegum control.
 * Tap: if mixer closed → open mixer + activate; if mixer open → toggle panel.
 * Renders with elastic motion, liquid drip edge, and subtle audio reactivity.
 *
 * Single source of truth: BubblegumV2System::panel.toggle()
 */
class BubblegumOrbComponent : public juce::Component,
                              private juce::Timer
{
public:
    static constexpr int kOrbSize = 48;

    // ── Callbacks (wired by MainComponent) ───────────────────────────────
    std::function<void()> onClicked;           // toggle Bubblegum via single state
    std::function<float()> getSourceTrackLevel; // returns source track peak [0..1]

    BubblegumOrbComponent()
    {
        setSize(kOrbSize + 16, kOrbSize + 16); // extra space for glow
        setAlwaysOnTop(true);
        setName("Bubblegum Sends");
    }

    void setBubblegumSystem(BubblegumV2System* sys) { bgV2_ = sys; }

    // ── Component overrides ──────────────────────────────────────────────

    void visibilityChanged() override
    {
        if (isVisible()) startTimerHz(graphics::decorationHz(60));
        else             stopTimer();
    }

    void paint(juce::Graphics& g) override
    {
        const auto bounds = getLocalBounds().toFloat();
        // Reserve space for the edge and hover overshoot in the desktop's
        // 54-pixel slot as well as in the original 64-pixel component.
        const float r = juce::jmin(kOrbSize * .5f, .41f * juce::jmin(bounds.getWidth(), bounds.getHeight()));
        if (r <= 0.f) return;
        if (graphics::quality() == graphics::Quality::Low)
        {
            // Keep the native open eye and active rim without running idle motion.
            orbGlass::drawOrbGlass(g, bounds.getCentre(), r, {}, 0.f, 0.f,
                                   bgV2_ && bgV2_->isActive(), 0.0);
            return;
        }
        orbGlass::drawOrbGlass(g, bounds.getCentre(), r * (motion_.getScale() + reactiveScale_),
                                drip_.compute(), motion_.getGlowAlpha() + reactiveOuterGlow_,
                                reactiveInnerLight_, bgV2_ && bgV2_->isActive(),
                                juce::Time::getMillisecondCounterHiRes() * .001);
    }

    void mouseEnter(const juce::MouseEvent&) override
    {
        if (motion_.getState() != BubblegumOrbMotionCore::State::Active)
            motion_.setHover();
        setMouseCursor(DAW::CursorThemeCore::getHand());
    }

    void mouseExit(const juce::MouseEvent&) override
    {
        bool active = bgV2_ && bgV2_->isActive();
        if (active)
            motion_.setActive(true);
        else
            motion_.setIdle();
    }

    void mouseDown(const juce::MouseEvent& e) override
    {
        motion_.triggerTap();
        dragStartPos_ = e.getScreenPosition();
        dragging_ = false;
    }

    void mouseDrag(const juce::MouseEvent& e) override
    {
        auto delta = e.getScreenPosition() - dragStartPos_;
        if (!dragging_ && delta.getDistanceFromOrigin() > 6)
        {
            dragging_ = true;
            motion_.beginDrag();
        }

        if (dragging_)
        {
            auto parent = getParentComponent();
            if (!parent) return;

            auto newPos = getBounds().getCentre() + juce::Point<int>(delta.x, delta.y);
            dragStartPos_ = e.getScreenPosition();

            // Magnetic edge snap
            auto pb = parent->getLocalBounds();
            int threshold = (int)BubblegumOrbMotionCore::kDragSnapThreshold;
            if (newPos.x < threshold) newPos.x = 8;
            if (newPos.x > pb.getWidth() - threshold) newPos.x = pb.getWidth() - 8;
            if (newPos.y < threshold) newPos.y = 8;
            if (newPos.y > pb.getHeight() - threshold) newPos.y = pb.getHeight() - 8;

            setCentrePosition(newPos);
        }
    }

    void mouseUp(const juce::MouseEvent&) override
    {
        if (dragging_)
        {
            motion_.endDrag();
            dragging_ = false;
            DBG("[BubblegumOrb::mouseUp] drag ended (not a tap)");
        }
        else
        {
            // Tap — toggle via single source of truth
            DBG("[BubblegumOrb::mouseUp] STEP 1: orb click received"
                " bgV2_=" + juce::String(bgV2_ != nullptr ? "OK" : "NULL")
                + " wasActive=" + juce::String(bgV2_ && bgV2_->isActive() ? 1 : 0)
                + " onClicked=" + juce::String(onClicked ? "YES" : "NULL"));
            if (onClicked)
            {
                DBG("[BubblegumOrb::mouseUp] STEP 2: calling onClicked()");
                onClicked();
                DBG("[BubblegumOrb::mouseUp] STEP 9: onClicked() returned"
                    " isActive now=" + juce::String(bgV2_ && bgV2_->isActive() ? 1 : 0));
            }
            else
            {
                DBG("[BubblegumOrb::mouseUp] ERROR: onClicked callback is NULL!");
            }
        }

        bool active = bgV2_ && bgV2_->isActive();
        motion_.setActive(active);
        if (graphics::quality() == graphics::Quality::Low)
        {
            lastActive_ = active;
            repaint();
        }
    }

private:
    BubblegumV2System* bgV2_ = nullptr;
    BubblegumOrbMotionCore motion_;
    BubblegumOrbDripCore drip_;
    BubblegumOrbAudioEnvelopeCore audioEnvelope_;
    BubblegumOrbAudioReactiveCore audioReactive_;
    BubblegumOrbReactiveDripCore reactiveDrip_;

    float reactiveOuterGlow_  = 0.f;
    float reactiveInnerLight_ = 0.f;
    float reactiveScale_      = 0.f;

    juce::Point<int> dragStartPos_;
    bool dragging_ = false;
    bool staticOrb_ = false, lastActive_ = false;

    void timerCallback() override
    {
        if (!isShowing()) return;
        const auto hz = graphics::decorationHz(60);
        if (getTimerInterval() != 1000 / hz) startTimerHz(hz);
        const bool active = bgV2_ && bgV2_->isActive();
        if (graphics::quality() == graphics::Quality::Low)
        {
            if (!staticOrb_ || active != lastActive_) repaint();
            staticOrb_ = true;
            lastActive_ = active;
            return;
        }
        staticOrb_ = false;
        const float dt = 1000.f / hz;

        // Motion physics
        motion_.tick(dt);
        drip_.tick(dt);

        // Audio reactivity (only when Bubblegum active + source exists)
        bool hasSource = bgV2_ && bgV2_->sourceSync.getSourceTrackId().isNotEmpty();

        if (active && hasSource && audioReactive_.isEnabled())
        {
            float rawLevel = 0.f;
            if (getSourceTrackLevel)
                rawLevel = getSourceTrackLevel();

            audioEnvelope_.tick(dt);
            audioEnvelope_.feedLevel(rawLevel);

            float energy = audioEnvelope_.getEnergy();
            auto rv = audioReactive_.compute(energy);

            reactiveOuterGlow_  = rv.outerGlowDelta;
            reactiveInnerLight_ = rv.innerLightDelta;
            reactiveScale_      = rv.scaleDelta;
            drip_.setIntensity(reactiveDrip_.computeDripIntensity(energy, rv.dripDelta));
        }
        else
        {
            reactiveOuterGlow_  = 0.f;
            reactiveInnerLight_ = 0.f;
            reactiveScale_      = 0.f;
            drip_.setIntensity(BubblegumOrbReactiveDripCore::kBaseDripIntensity);
            audioEnvelope_.reset();
        }

        // Sync motion state with active
        if (active && motion_.getState() == BubblegumOrbMotionCore::State::Idle)
            motion_.setActive(true);
        else if (!active && motion_.getState() == BubblegumOrbMotionCore::State::Active)
            motion_.setIdle();

        repaint();
    }

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(BubblegumOrbComponent)
};

} // namespace DAW

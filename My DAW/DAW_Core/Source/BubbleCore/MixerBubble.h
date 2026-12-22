#pragma once
#include <JuceHeader.h>
#include "../UICore/FloatingGlass.h"
#include "BubbleOrchestrator.h"

namespace DAW {

/**
 * MixerBubble
 * Messenger-style draggable floating bubble dedicated to the mixer.
 * Appears when the mixer floating window is minimized or closed.
 * Click to restore the mixer; drag to reposition anywhere on screen.
 * Visually distinct from BubbleTaskbar with an accent-coloured fader icon.
 */
class MixerBubble : public juce::Component
{
public:
    static constexpr int kBubbleSize    = 56;
    static constexpr int kDragThreshold = 2;

    std::function<void()> onClicked;
    std::function<void(const juce::String& targetId)> onMergeTriggered;
    std::function<void(const juce::String& targetId)> onMergePreviewStart;
    std::function<void()>                              onMergePreviewEnd;

    void setOrchestrator(BubbleOrchestrator* o, const juce::String& id)
    { orchestrator_ = o; bubbleId_ = id; }

    juce::Point<float> getBubbleCenterInParent() const noexcept
    { return { bubbleX_ + kBubbleSize / 2.f, bubbleY_ + kBubbleSize / 2.f }; }

    bool wasDraggedByUser() const noexcept { return wasDraggedByUser_; }

    MixerBubble() {}

    void resized() override
    {
        if (bubbleX_ < 0.f)
        {
            bubbleX_ = (float)(getWidth() - kBubbleSize) - 10.f;
            bubbleY_ = (float)getHeight() - kBubbleSize - 10.f;
        }
        clampBubble();
    }

    void paint(juce::Graphics& g) override
    {
        const auto face = bubbleRect();
        g.setColour(juce::Colours::black.withAlpha(.42f));
        g.fillEllipse(face.translated(0.f,2.f).expanded(1.f));
        juce::ColourGradient body(juce::Colour(0xff411846),face.getTopLeft(),
                                  juce::Colour(0xff073042),face.getBottomRight(),false);
        body.addColour(.46,juce::Colour(0xff130c23));
        g.setGradientFill(body);
        g.fillEllipse(face);
        if (dragStart_.x >= 0.f && !isDragging_)
        {
            g.setColour(juce::Colour(0xffb987ff).withAlpha(.24f));
            g.fillEllipse(face);
            g.setColour(juce::Colours::white.withAlpha(.88f));
            g.drawEllipse(face.reduced(2.f),1.6f);
        }
        auto halo = floatingglass::spectrum(face);
        halo.multiplyOpacity(inMergeZone_ ? .42f : .16f);
        g.setGradientFill(halo);
        g.drawEllipse(face,6.f);
        g.setGradientFill(floatingglass::spectrum(face));
        g.drawEllipse(face,inMergeZone_ ? 2.3f : 1.45f);
        g.setColour(juce::Colour(0x83fff0ff));
        g.drawEllipse(face.reduced(1.f),.6f);
        if (inMergeZone_)
        {
            g.setColour(juce::Colour(0xcc6ceeff));
            g.drawEllipse(face.expanded(5.f),1.7f);
        }
        // The mixer has its own fader glyph, distinct from the collapsed FX eye.
        drawMixerIcon(g,face.withSizeKeepingCentre(29.f,23.f));
    }

    // ── mouse (drag + click) ──────────────────────────────────────────────────
    void mouseDown(const juce::MouseEvent& e) override
    {
        if (bubbleRect().expanded(4.f).contains(e.position))
        {
            isDragging_ = false;
            dragStart_  = e.position;
            repaint(bubbleRect().getSmallestIntegerContainer());
        }
    }

    void mouseDrag(const juce::MouseEvent& e) override
    {
        if (dragStart_.x < 0.f) return;

        auto delta = e.position - dragStart_;
        if (!isDragging_ && delta.getDistanceFromOrigin() > (float)kDragThreshold)
            isDragging_ = true;

        if (isDragging_)
        {
            wasDraggedByUser_ = true;
            bubbleX_ += delta.x;
            bubbleY_ += delta.y;
            clampBubble();
            dragStart_ = e.position;

            // Magnetic repulsion — equal poles can't overlap
            if (orchestrator_)
            {
                auto desired   = getBubbleCenterInParent();
                auto corrected = orchestrator_->resolveRepulsion(bubbleId_, desired, kBubbleSize / 2.f);
                bubbleX_ = corrected.x - kBubbleSize / 2.f;
                bubbleY_ = corrected.y - kBubbleSize / 2.f;
                clampBubble();

                bool          wasIn  = inMergeZone_;
                juce::String  target = orchestrator_->findDeepOverlapTarget(
                                           bubbleId_, getBubbleCenterInParent(), kBubbleSize / 2.f);
                inMergeZone_   = target.isNotEmpty();
                mergeTargetId_ = target;

                if (inMergeZone_ != wasIn)
                {
                    if (inMergeZone_  && onMergePreviewStart) onMergePreviewStart(mergeTargetId_);
                    if (!inMergeZone_ && onMergePreviewEnd)   onMergePreviewEnd();
                }
            }
            repaint();
        }
    }

    void mouseUp(const juce::MouseEvent& e) override
    {
        if (dragStart_.x >= 0.f && !isDragging_)
        {
            if (bubbleRect().expanded(4.f).contains(e.position) && onClicked)
                onClicked();
        }
        // Release while in deep overlap zone → merge both into MasterBubble
        if (isDragging_ && inMergeZone_ && onMergeTriggered)
            onMergeTriggered(mergeTargetId_);
        if (onMergePreviewEnd) onMergePreviewEnd();

        dragStart_    = { -1.f, -1.f };
        isDragging_   = false;
        inMergeZone_  = false;
        repaint();
    }

    bool hitTest(int x, int y) override
    {
        return bubbleRect().expanded(4.f).contains(juce::Point<float>((float)x, (float)y));
    }

private:
    float bubbleX_        = -1.f;
    float bubbleY_        = -1.f;
    bool  isDragging_     = false;
    bool  inMergeZone_    = false;
    bool  wasDraggedByUser_ = false;
    juce::String        mergeTargetId_;
    juce::Point<float> dragStart_ { -1.f, -1.f };
    BubbleOrchestrator* orchestrator_ = nullptr;
    juce::String        bubbleId_;

    void clampBubble()
    {
        bubbleX_ = juce::jlimit(0.f, (float)juce::jmax(0, getWidth()  - kBubbleSize), bubbleX_);
        bubbleY_ = juce::jlimit(0.f, (float)juce::jmax(0, getHeight() - kBubbleSize), bubbleY_);
    }

    juce::Rectangle<float> bubbleRect() const
    {
        return juce::Rectangle<float>(bubbleX_, bubbleY_, (float)kBubbleSize, (float)kBubbleSize).reduced(4.f);
    }

    // Three vertical fader tracks at different levels
    void drawMixerIcon(juce::Graphics& g, juce::Rectangle<float> b)
    {
        constexpr float levels[] = {.36f,.70f,.22f};
        for (int i = 0; i < 3; ++i)
        {
            const float x = b.getX() + b.getWidth() * (i+.5f)/3.f;
            const float y = b.getY() + b.getHeight()*levels[i];
            g.setColour(juce::Colour(0xff78658f));
            g.fillRoundedRectangle(x-.9f,b.getY(),1.8f,b.getHeight(),.9f);
            g.setColour(juce::Colour(i == 0 ? 0xffff3da7 : i == 1 ? 0xffbc7dff : 0xff48eeff));
            g.fillRoundedRectangle(x-.9f,y,1.8f,b.getBottom()-y,.9f);
            g.setColour(juce::Colour(0xfffcf5ff));
            g.fillRoundedRectangle(x-3.5f,y-2.2f,7.f,4.4f,1.6f);
        }
    }

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(MixerBubble)
};

} // namespace DAW

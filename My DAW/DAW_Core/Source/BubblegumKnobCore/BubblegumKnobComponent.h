#pragma once
#include <JuceHeader.h>
#include "BubblegumKnobCore.h"
#include "TouchParameterMotion.h"
#include <optional>

namespace DAW {

/**
 * BubblegumKnobComponent
 *
 * JUCE Component that assembles the Bubblegum knob from the seven Batch 2
 * nucleos. The knob is intentionally value-source agnostic: callers supply
 * a BubblegumKnobValueBinding whose lambdas read/write the actual parameter
 * (per-track input trim, pan, send level, plugin parameter, anything).
 *
 * Per-track uniqueness: the binding's get/set lambdas close over a specific
 * track's parameter. Each panel constructs a fresh binding pointing at its
 * own track. Two panels for two tracks have independent bindings — the knob
 * never sees or caches a shared value.
 *
 * Interaction:
 *   - vertical drag         : change value (sensitivity from interaction config)
 *   - Shift + drag          : fine mode (10x slower)
 *   - Ctrl + drag           : snap to integers / unity
 *   - double-click          : reset to binding.defaultValue
 *
 * Painting order: halo -> track (incl. active arc) -> body -> indicator.
 * Body never rotates; only the indicator. Highlight directions stay
 * consistent regardless of value.
 */
class BubblegumKnobComponent : public juce::Component
{
public:
    BubblegumKnobComponent() = default;

    explicit BubblegumKnobComponent(BubblegumKnobValueBinding binding)
    {
        setBinding(std::move(binding));
    }

    ~BubblegumKnobComponent() override
    {
        // Closing/rebuilding a plug-in panel mid-touch MUST end its automation
        // gesture. Otherwise the parameter can remain latched in Write/Touch
        // after the JUCE component is destroyed.
        finishDrag();
    }

    /** Replace the value binding. Reconfigures the scale's unity value. */
    void setBinding(BubblegumKnobValueBinding b)
    {
        // Changing the target mid-touch cannot leave the old automation
        // parameter stuck in a writing gesture.
        finishDrag();
        binding_ = std::move(b);

        BubblegumKnobScaleCore::Config sc;
        sc.mode        = BubblegumKnobScaleCore::Mode::BipolarUnity;
        sc.unityValue  = binding_.defaultValue;
        sc.minAngleDeg = -135.0f;
        sc.maxAngleDeg =  135.0f;
        scale_.setConfig(sc);

        repaint();
    }

    BubblegumKnobValueBinding&       getBinding()       { return binding_; }
    const BubblegumKnobValueBinding& getBinding() const { return binding_; }

    /** Optional callback fired whenever the user changes the value. */
    std::function<void()> onValueChanged;

    void paint(juce::Graphics& g) override
    {
        if (! binding_.isValid()) return;

        const auto centre = getLocalBounds().toFloat().getCentre();
        const float bodyR = juce::jmin(getWidth(), getHeight()) * 0.5f - 12.0f;
        if (bodyR <= 0.0f) return;

        const float currentValue = binding_.read();
        const float currentAngle = scale_.valueToAngleDeg(currentValue,
                                                          binding_.minValue,
                                                          binding_.maxValue);
        const float unityAngle   = scale_.unityAngleDeg();

        halo_.paint(g, centre, bodyR);
        track_.paint(g, centre, bodyR,
                     scale_.minAngleDeg(), scale_.maxAngleDeg(),
                     currentAngle, unityAngle);
        body_.paint(g, centre, bodyR);
        indicator_.paint(g, centre, currentAngle);
    }

    void mouseDown(const juce::MouseEvent& e) override
    {
        if (! binding_.isValid() || e.mods.isRightButtonDown()) return;
        // Every knob owns a single source; simultaneous fingers may edit
        // different knobs, but a second finger must never steal THIS value.
        if (owner_ || !isEnabled()) return;
        owner_ = e.source;
        if (e.source.isTouch())
        {
            const auto at = e.getScreenPosition().toFloat();
            motion_.start(at.x, at.y, TouchParameterMotion::Axis::vertical);
            return;
        }
        interaction_.beginDrag(binding_.read(), e.getScreenY());
        if (binding_.beginGesture) binding_.beginGesture();
    }

    void mouseDrag(const juce::MouseEvent& e) override
    {
        if (!binding_.isValid() || !owner_ || *owner_ != e.source) return;
        juce::Component::SafePointer<BubblegumKnobComponent> safeThis(this);
        float value;
        if (e.source.isTouch())
        {
            const auto at = e.getScreenPosition().toFloat();
            const float step = motion_.move(at.x, at.y);
            if (step == 0.f) return;
            if (!interaction_.isDragging())
            {
                interaction_.beginDrag(binding_.read(),e.getScreenY());
                if (binding_.beginGesture) binding_.beginGesture();
                if (!safeThis || !owner_ || *owner_ != e.source) return;
            }
            value = binding_.read() + step * (binding_.maxValue - binding_.minValue)
                                                     / interaction_.getConfig().pixelsPerFullRange;
        }
        else
        {
            value = interaction_.computeDragValue(
                e.getScreenY(), binding_.minValue, binding_.maxValue, binding_.defaultValue,
                e.mods.isShiftDown(), e.mods.isCtrlDown());
        }
        binding_.write(value);
        if (safeThis && onValueChanged) onValueChanged();
        if (safeThis != nullptr) repaint();
    }

    void mouseUp(const juce::MouseEvent& e) override
    {
        if (owner_ && *owner_ == e.source) finishDrag();
    }

    void visibilityChanged() override { if (!isShowing()) finishDrag(); }
    void enablementChanged() override { if (!isEnabled()) finishDrag(); }

    void mouseDoubleClick(const juce::MouseEvent& e) override
    {
        if (! binding_.isValid() || e.mods.isRightButtonDown()) return;
        if (!isEnabled() || (owner_ && *owner_ != e.source)) return;
        if (e.source.isTouch() && motion_.active()) return;
        // Reset is one complete automation/Undo gesture even on touch.
        finishDrag();
        juce::Component::SafePointer<BubblegumKnobComponent> safeThis(this);
        if (binding_.beginGesture) binding_.beginGesture();
        if (safeThis == nullptr) return;
        binding_.write(binding_.defaultValue);
        if (onValueChanged) onValueChanged();
        if (safeThis == nullptr) return;
        if (binding_.endGesture) binding_.endGesture();
        if (safeThis != nullptr) repaint();
    }

private:
    BubblegumKnobValueBinding       binding_;
    BubblegumKnobInteractionCore    interaction_;
    std::optional<juce::MouseInputSource> owner_;
    TouchParameterMotion motion_;
    void finishDrag()
    {
        owner_.reset();
        if (!interaction_.isDragging()) return;
        interaction_.endDrag();
        if (binding_.endGesture) binding_.endGesture();
    }
    BubblegumKnobScaleCore          scale_;
    BubblegumKnobHaloRenderer       halo_;
    BubblegumKnobTrackRenderer      track_;
    BubblegumKnobBodyRenderer       body_;
    BubblegumKnobIndicatorRenderer  indicator_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(BubblegumKnobComponent)
};

} // namespace DAW

#pragma once
#include "AutomationFreehandStrokeCore.h"
#include "AutomationPencilPath.h"

namespace DAW
{
class AutomationPencilGesture : public AutomationPencilPath<AutomationPoint, AutomationFreehandStrokeCore::maxStrokePoints>
{
public:
    static constexpr int toggleEraser = 0x41505831, togglePrevious = 0x41505832, toggleCurve = 0x41505833;
    static bool isPencil(const juce::MouseEvent& e) noexcept
    {
       #if JUCE_IOS || JUCE_ANDROID
        return e.source.isPen();
       #elif defined(APEX_TEST_CONFIGURATION)
        return e.originalComponent && bool(e.originalComponent->getProperties()["apexTestPencil"]);
       #else
        juce::ignoreUnused(e);
        return false;
       #endif
    }

    // The ripple and drag must agree. Pencil location can drift a few points
    // while pressure changes, even when the tip remains on the same dot.
    static constexpr int holdMs = 500, holdRadius = 5;
    static bool supportsHold(const juce::MouseEvent& e) noexcept
    {
        return e.source.isTouch() || isPencil(e);
    }
    static bool withinHoldRadius(const juce::MouseEvent& e) noexcept
    {
        return e.position.getDistanceFrom(e.mouseDownPosition) < holdRadius;
    }
    static bool held(const juce::MouseEvent& e) noexcept
    {
        return supportsHold(e) && withinHoldRadius(e) && e.getLengthOfMousePress() >= holdMs;
    }
    static bool startsPointDrag(const juce::MouseEvent& e) noexcept
    {
        return supportsHold(e) ? !withinHoldRadius(e)
                               : e.position.getDistanceFrom(e.mouseDownPosition) >= 1.f;
    }

    // The track's explicit Brush applies to every input. Keep the Pencil
    // tool underneath it, so turning Brush off restores the prior tool.
    void setTrackBrush(bool enabled) noexcept { trackBrush_ = enabled; }
    bool trackBrush() const noexcept { return trackBrush_; }
    bool accepts(const juce::MouseEvent& e) const noexcept
    {
        return !e.mods.isPopupMenu() && (isPencil(e) || brushMode());
    }

    static bool cancelled(juce::Component& editor)
    {
        return bool(editor.getProperties()["apexPencilCancelled"]);
    }
    void focus(juce::Component& editor) const
    {
        // Do not steal keyboard focus from text entry on hover.
        if (!editor.getProperties().contains("apexPencilAutomation"))
            editor.getProperties().set("apexPencilAutomation", true);
    }
    void begin(const juce::MouseEvent& e, AutomationPoint point, bool drawSinglePoint = false)
    {
       #if JUCE_IOS
        // Ask the peer for intermediate samples only during a drawing gesture.
        // A knob, window or already-selected point still gets one move per event.
        if (isPencil(e))
        {
            drawing_ = e.eventComponent;
            if (drawing_) drawing_->getProperties().set("apexPencilSamples", true);
        }
       #endif
        start(e.position.x, e.position.y, point, pointMode() || (drawSinglePoint && !brushMode()), brushMode());
    }
    void update(const juce::MouseEvent& e, AutomationPoint point)
    {
        feed(e.position.x, e.position.y, e.getLengthOfMousePress(), point);
    }
    void reset()
    {
       #if JUCE_IOS
        if (drawing_) drawing_->getProperties().remove("apexPencilSamples");
        drawing_ = nullptr;
       #endif
        clear();
    }
    bool handleCommand(int command)
    {
        if (active() || trackBrush_) return false;
        const auto old = mode_;
        if (command == toggleEraser)
            mode_ = eraseMode() ? previous_ : Mode::erase;
        else if (command == togglePrevious)
            mode_ = previous_;
        else if (command == toggleCurve)
            mode_ = curveMode() ? previous_ : Mode::curve;
        else if (command == chooseAuto) mode_ = Mode::automatic;
        else if (command == choosePoint) mode_ = Mode::point;
        else if (command == chooseBrush) mode_ = Mode::brush;
        else return false;
        if (old != mode_) previous_ = old;
        return true;
    }
    bool eraseMode() const noexcept { return !trackBrush_ && mode_ == Mode::erase; }
    bool curveMode() const noexcept { return !trackBrush_ && mode_ == Mode::curve; }
    bool pointMode() const noexcept { return !trackBrush_ && mode_ == Mode::point; }
    bool brushMode() const noexcept { return trackBrush_ || mode_ == Mode::brush; }
    juce::String modeLabel() const
    {
        if (eraseMode()) return "Erase";
        if (curveMode()) return "Curve";
        if (pointMode()) return "Point";
        if (brushMode()) return "Brush";
        return {};
    }
    static constexpr int chooseAuto = 0x41505834, choosePoint = 0x41505835, chooseBrush = 0x41505836;

private:
   #if JUCE_IOS
    juce::Component::SafePointer<juce::Component> drawing_;
   #endif
    bool trackBrush_ = false;
    enum class Mode { automatic, point, brush, curve, erase };
    Mode mode_ = Mode::automatic, previous_ = Mode::point;
};
}

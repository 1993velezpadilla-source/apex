#pragma once
#include "../../../Source/UICore/CursorThemeCore.h"

#include "AutomationUndoRedoCore.h"
#include "../../../Source/Automation/AutomationLaneStoreCore.h"
#include "../../../Source/AutomationCore/AutomationPencilGesture.h"
#include "../../../Source/AutomationCore/AutomationPointHit.h"
#include "../../../Source/AutomationCore/AutomationTensionHandleCore.h"
#include "../../../Source/AutomationCore/RecordedAutomationEdit.h"
#include "../../../Source/UICore/AutomationPointVisual.h"
#include "../../../Source/UICore/ApexSelectionSheet.h"

namespace ArrangementEditor
{
// This is the PPQ-only counterpart of AutomationLaneComponent. A recording
// remains owned solely by AutomationLaneStore, even after Pencil edits.
class RecordedAutomationLane final : public juce::Component
{
    using Edit = DAW::RecordedAutomationEdit;
    using Store = apex::automation::AutomationLaneStore;
    using Lane = apex::automation::AutomationLane;
    using Point = Edit::Point;
    using Points = Edit::Points;
    using Vec = juce::Point<float>;
    using Curve = DAW::AutomationCurveType;
    using Type = apex::automation::CurveType;
    using Id = apex::automation::ParameterID;

    static Lane::Snapshot read(Id id)
    {
        auto lane = Store::getInstance().findLane(id);
        return lane ? lane->getSnapshot() : nullptr;
    }

    struct Change final : DAW::AutomationAction
    {
        Id id{};
        std::function<bool()> sameTarget;
        Lane::Snapshot before, after;
        void apply(const Points& from, const Points& to) const
        {
            // Prior history commands may have published equivalent snapshots.
            // Never overwrite a newer recording or resurrect a deleted lane.
            const auto current = read(id);
            if (sameTarget() && current && Edit::same(*current, from))
                Store::getInstance().replaceOrCreateLanePoints(id, to);
        }
        void undo() override { apply(*after, *before); }
        void redo() override { apply(*before, *after); }
        juce::String getDescription() const override { return "Edit Recorded Automation"; }
    };

public:
    juce::MouseCursor getMouseCursor() override
    {
        using C = DAW::CursorThemeCore;
        using K = C::CursorKind;
        if (pen_.brushMode()) return C::getToolCursor(K::BrushTool);
        if (eraser_ || pen_.eraseMode()) return C::getToolCursor(K::EraseTool);
        if (pen_.curveMode()) return C::getToolCursor(K::CurveTool);
        return C::getDefaultArrow();
    }

    RecordedAutomationLane(juce::String target, Id id, std::function<int64_t(int64_t)> grid,
                           std::function<bool()> sameTarget, bool brush = false)
        : parameter(std::move(target)), id_(id), grid_(std::move(grid)), sameTarget_(std::move(sameTarget)),
          stepped_(parameter.endsWith(".bypass") || parameter.endsWith(".mute") || parameter.endsWith(".solo"))
    {
        setViewportIgnoreDragFlag(true);
        setWantsKeyboardFocus(true);
        pen_.focus(*this);
        pen_.setTrackBrush(brush);
    }

    const juce::String parameter;
    bool panelBackground=false;

    bool ownsPencilEdit() const noexcept { return before_ != nullptr; }

    void setEditable(bool enabled)
    {
        if (!enabled && before_) discard();
        setInterceptsMouseClicks(enabled, false);
    }

    void configure(double rate, double bpm, double pxPerSecond, juce::Colour colour, bool eraser)
    {
        if (rate_ != rate || bpm_ != bpm || pixels_ != pxPerSecond || eraser_ != eraser) discard();
        rate_ = rate;
        bpm_ = bpm;
        pixels_ = pxPerSecond;
        colour_ = colour;
        eraser_ = eraser;
    }

    void resized() override { if (before_) discard(); }
    bool keyPressed(const juce::KeyPress& key) override
    {
        if (before_ && key == juce::KeyPress::escapeKey) { discard(); return true; }
        return false;
    }
    void visibilityChanged() override { if (!isShowing() && before_) discard(); }

    void handleCommandMessage(int command) override
    {
        if (!before_ && !(stepped_ && command == DAW::AutomationPencilGesture::toggleCurve)
            && pen_.handleCommand(command)) repaint();
    }

    void mouseMove(const juce::MouseEvent& e) override
    {
        if (!before_ && pen_.accepts(e))
        {
            hover_ = e.position;
            repaint();
        }
    }

    void mouseExit(const juce::MouseEvent&) override
    {
        if (hover_) { hover_.reset(); repaint(); }
    }

    void mouseDown(const juce::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu() || before_ || !sameTarget_()
            || (e.source.isTouch() && juce::Desktop::getInstance().getNumDraggingMouseSources() > 1)
            || !std::isfinite(rate_) || !std::isfinite(pixels_) || !std::isfinite(bpm_)
            || rate_ <= 0. || pixels_ <= 0. || bpm_ <= 0.) return;
        hover_.reset();
        grabKeyboardFocus();
        pointMoved_ = false;
        before_ = read(id_);
        if (!before_) return;
        pointer_ = e.source;
        preview_ = *before_;
        const bool erase = (eraser_ && !pen_.brushMode()) || pen_.eraseMode();
        DAW::AutomationPointHit hit(e.position.x, e.position.y, false);
        for (size_t i=0; !pen_.brushMode() && i<preview_.size(); ++i)
        {
            const auto p = at(preview_[i]);
            if (!pen_.curveMode() || erase) hit.consider((int)i*2, p.x, p.y);
            if (erase) continue;
            if (const auto grip = handle(preview_, i))
                hit.consider((int)i*2+1, grip->x, grip->y);
        }
        // Curve mode also picks the exact line at the pointer, even when
        // its midpoint is outside a deeply zoomed viewport.
        if (pen_.curveMode() && !stepped_ && !erase && hit.nearest < 0)
        {
            const auto time = beats(e.position.x);
            const auto next = std::upper_bound(preview_.begin(), preview_.end(), Point{time});
            if (next != preview_.begin() && next != preview_.end() && shape(next[-1]) != Curve::Hold
                && std::abs(yFor(Lane::evaluateAt(preview_, time)) - e.position.y) <= 10.f)
                hit.nearest = (int)(next - preview_.begin() - 1)*2 + 1;
        }
        index_ = hit.nearest < 0 ? -1 : hit.nearest / 2;
        if (erase)
        {
            if (index_ < 0) { mode_ = Mode::tools; return; }
            mode_ = Mode::erase;
            preview_.erase(preview_.begin() + index_);
        }
        else if (index_ >= 0 && (hit.nearest & 1))
        {
            mode_ = Mode::shape;
            const auto& a = preview_[(size_t)index_];
            grip_ = {e.position, at(preview_[(size_t)index_+1]) - at(a), a.curveTension, shape(a)};
        }
        else if (index_ >= 0 && !pen_.brushMode())
            mode_ = Mode::move;
        else if (pen_.curveMode()) mode_ = Mode::tools;
        else
        {
            mode_ = Mode::paint;
            pen_.begin(e, mapped(e.position, pen_.brushMode()));
        }
        repaint();
    }

    void mouseDrag(const juce::MouseEvent& e) override
    {
        if (!before_ || !pointer_ || e.source != *pointer_) return;
        const auto delta = e.position - e.mouseDownPosition;
        if (mode_ == Mode::paint)
            pen_.update(e, mapped(e.position, pen_.brushMode() || std::abs(delta.x) >= 1.5f || pen_.isStroke()));
        else if (mode_ == Mode::erase)
        {
            if (delta.getDistanceFromOrigin() > 5.f) discard();
        }
        else if (mode_ == Mode::move && (pointMoved_ || delta.getDistanceFromOrigin() >= 1.f))
        {
            pointMoved_ = true;
            const auto& dot = (*before_)[(size_t)index_];
            const auto target = mapped(at(dot) + delta);
            const auto time = std::abs(delta.x) < 1.5f ? dot.timePPQ : target.timeSamples * beatsPerSample();
            Edit::move(preview_, (size_t)index_, time, target.value, beatsPerSample(), stepped_);
        }
        else if (mode_ == Mode::shape)
        {
            auto value = grip_.update(e.position, false, e.mods.isShiftDown());
            if (pen_.curveMode() && grip_.active)
            {
                grip_.curve = grip_.horizontal ? Curve::DoubleCurve : Curve::Linear;
                value = grip_.update(e.position, false, e.mods.isShiftDown());
            }
            auto& point = preview_[(size_t)index_];
            point = (*before_)[(size_t)index_];
            if (value != grip_.start || (grip_.active && pen_.curveMode()))
            {
                // Native Linear ignores tension. Use the same persisted
                // arranger shape used by hand-authored automation.
                point.arrangerCurve = (int)grip_.curve;
                point.curveTension = value;
            }
        }
        repaint();
    }

    void mouseUp(const juce::MouseEvent& e) override
    {
        if (!before_ || !pointer_ || e.source != *pointer_) return;
        if (pen_.cancelled(*this)) { discard(); return; }
        mouseDrag(e);
        if (!before_) return;
        if (!pen_.trackBrush() && DAW::AutomationPencilGesture::isPencil(e)
            && (mode_ == Mode::tools || (mode_ == Mode::paint && !pen_.moved()))
            && e.getDistanceFromDragStart() < 3 && e.getLengthOfMousePress() >= 600)
        {
            discard();
            showPencilTools();
            return;
        }
        if (mode_ == Mode::move && pen_.pointMode() && !pointMoved_ && e.getLengthOfMousePress() < 320)
            preview_.erase(preview_.begin() + index_);
        if (mode_ == Mode::paint) Edit::paint(preview_, pen_.points(), beatsPerSample(), stepped_);
        if (!sameTarget_() || read(id_) != before_ || Edit::same(preview_, *before_))
        {
            discard();
            return;
        }
        auto change = std::make_unique<Change>();
        change->id = id_;
        change->sameTarget = sameTarget_;
        change->before = before_;
        change->after = std::make_shared<const Points>(std::move(preview_));
        discard();
        DAW::UndoManager{}.doAction(std::move(change));
    }

    void paint(juce::Graphics& g) override
    {
        const auto current = read(id_);
        if (!current || pixels_ <= 0. || bpm_ <= 0.) return;
        const auto& lane = before_ ? preview_ : *current;
        if (!panelBackground)
        {
            g.fillAll(juce::Colour(0xe00e111b));
            g.fillAll(colour_.withAlpha(.16f));
        }
        const auto clip = g.getClipBounds().expanded(12);
        auto first = std::lower_bound(lane.begin(), lane.end(), (float)clip.getX(),
            [this](const Point& p, float x) { return at(p).x < x; });
        if (first != lane.begin()) --first;
        juce::Path curve;
        for (auto it=first; it!=lane.end(); ++it)
        {
            const auto p = at(*it);
            if (it == first) curve.startNewSubPath(p);
            else
            {
                const auto& a = *(it - 1);
                const auto left = at(a);
                if (stepped_ || shape(a) == Curve::Hold)
                    curve.lineTo(p.x, left.y);
                else if (shape(a) != Curve::Linear || a.curveTension != 0.f)
                {
                    // Match the real PPQ reader, including old native smooth curves.
                    const auto lo = std::max(left.x, (float)clip.getX());
                    const auto hi = std::min(p.x, (float)clip.getRight());
                    for (auto x=lo; x<hi && x+2.f>x; x+=2.f)
                        curve.lineTo(x, yFor(Lane::evaluateAt(lane, beats(x))));
                    if (hi < p.x) curve.lineTo(hi, yFor(Lane::evaluateAt(lane, beats(hi))));
                }
                curve.lineTo(p);
            }
            if (p.x > clip.getRight()) break;
        }
        g.setColour(colour_.brighter(.25f));
        g.strokePath(curve, juce::PathStrokeType(2.f));
        for (auto it=first; it!=lane.end(); ++it)
        {
            const auto p = at(*it);
            if (p.x > clip.getRight()) break;
            const auto i = (size_t)(it - lane.begin());
            if (auto grip = handle(lane, i))
            {
                g.setColour(juce::Colour(0xffb4fcff));
                g.fillRoundedRectangle(juce::Rectangle<float>(8,8).withCentre(*grip), 1.5f);
            }
            DAW::drawAutomationPoint(g, p.x, p.y, colour_, before_ && mode_ == Mode::move && (int)i == index_);
        }
        if (pen_.active())
        {
            juce::Path stroke;
            Vec last;
            bool firstSample = true;
            for (const auto& v : pen_.points())
            {
                const Vec next{(float)(v.timeSamples * pixels_ / rate_), yFor(v.value)};
                if (firstSample) { stroke.startNewSubPath(next); firstSample = false; }
                else
                {
                    if (stepped_) stroke.lineTo(next.x, last.y);
                    stroke.lineTo(next);
                }
                last = next;
            }
            g.setColour(juce::Colours::white);
            g.strokePath(stroke, juce::PathStrokeType(2.f));
            DAW::drawAutomationPoint(g, last.x, last.y, colour_, true);
        }
        auto area = getLocalBounds();
        if (auto* viewport = findParentComponentOfClass<juce::Viewport>())
            area = area.getIntersection(getLocalArea(viewport, viewport->getLocalBounds()));
        auto cursor = hover_;
        if (pen_.active())
        {
            const auto& p = pen_.points().back();
            cursor = Vec{(float)(p.timeSamples * pixels_ / rate_), yFor(p.value)};
        }
        else if (before_ && mode_ == Mode::move) cursor = at(lane[(size_t)index_]);
        else if (before_ && mode_ == Mode::shape) cursor = handle(lane, (size_t)index_);
        auto label = pen_.modeLabel();
        if (cursor)
        {
            g.setColour(juce::Colour(0xffffdc56));
            g.drawEllipse(juce::Rectangle<float>(14,14).withCentre(*cursor), 1.5f);
            const auto value = mapped(*cursor, false).value;
            label += stepped_ ? (value >= .5f ? "  On" : "  Off") : "  " + juce::String(value * 100.f, 1) + "%";
        }
        g.setColour(juce::Colours::white.withAlpha(.90f));
        g.setFont(11.f);
        g.drawText(parameter + "  " + label, area.reduced(6,2), juce::Justification::topRight);
    }

private:
    enum class Mode { paint, move, shape, erase, tools };
    std::optional<Vec> hover_;
    std::optional<juce::MouseInputSource> pointer_;
    const Id id_;
    const std::function<int64_t(int64_t)> grid_;
    const std::function<bool()> sameTarget_;
    const bool stepped_;
    bool eraser_ = false, pointMoved_ = false;
    double rate_ = 0., pixels_ = 0., bpm_ = 0.;
    juce::Colour colour_;
    DAW::AutomationPencilGesture pen_;
    DAW::AutomationTensionHandleCore::Drag grip_;
    Mode mode_ = Mode::paint;
    int index_ = -1;
    Lane::Snapshot before_;
    Points preview_;

    void showPencilTools()
    {
        using P = DAW::AutomationPencilGesture;
        juce::PopupMenu menu;
        menu.addSectionHeader("Apple Pencil");
        menu.addItem(P::chooseAuto, "Auto", true, pen_.modeLabel().isEmpty());
        menu.addItem(P::choosePoint, "Point", true, pen_.pointMode());
        menu.addItem(P::chooseBrush, "Brush", true, pen_.brushMode());
        menu.addItem(P::toggleCurve, "Curve", !stepped_, pen_.curveMode());
        menu.addItem(P::toggleEraser, "Erase", true, pen_.eraseMode());
        const juce::Component::SafePointer<RecordedAutomationLane> safe(this);
        DAW::UI::showApexMenu(menu, juce::PopupMenu::Options().withTargetComponent(this),
            [safe](int result) { if (safe && result) safe->handleCommandMessage(result); });
    }

    void discard()
    {
        pointer_.reset();
        before_.reset();
        preview_.clear();
        pen_.reset();
        repaint();
    }

    double beatsPerSample() const { return bpm_ / (60. * rate_); }
    double beats(float x) const { return x * bpm_ / (60. * pixels_); }
    float inset() const { return std::min(7.f, getHeight() * .25f); }
    float span() const { return std::max(1.f, getHeight() - 2.f * inset()); }
    float yFor(float v) const { return inset() + (1.f - v) * span(); }

    Vec at(const Point& p) const
    {
        return {(float)(p.timePPQ * pixels_ * 60. / bpm_), yFor(p.normalizedValue)};
    }

    DAW::AutomationPoint mapped(Vec p, bool snap = true) const
    {
        const auto x = juce::jlimit(0.f, (float)getWidth(), p.x);
        const auto sample = (int64_t)std::llround(x * rate_ / pixels_);
        return {snap ? grid_(sample) : sample,
                Edit::level(1.f - (p.y - inset()) / span(), stepped_)};
    }

    static Curve shape(const Point& p)
    {
        if (p.arrangerCurve >= 0) return DAW::automationCurveTypeFromStoredInt(p.arrangerCurve);
        if (p.curveType == Type::Hold) return Curve::Hold;
        return p.curveType == Type::Smooth ? Curve::Smooth : Curve::Linear;
    }

    std::optional<Vec> handle(const Points& lane, size_t i) const
    {
        if (stepped_ || i+1 >= lane.size() || shape(lane[i]) == Curve::Hold) return {};
        const auto a = at(lane[i]), b = at(lane[i+1]);
        const auto t = DAW::AutomationTensionHandleCore::anchor(shape(lane[i]), lane[i].curveTension);
        const auto x = a.x + (b.x-a.x) * t;
        const Vec grip{x, yFor(Lane::evaluateAt(lane, beats(x)))};
        if (std::min(grip.getDistanceFrom(a), grip.getDistanceFrom(b)) < 9.f) return {};
        return grip;
    }
};
}

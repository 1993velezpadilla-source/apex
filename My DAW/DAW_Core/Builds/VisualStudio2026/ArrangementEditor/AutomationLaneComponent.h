#pragma once
#include "../../../Source/UICore/CursorThemeCore.h"
#include "../../../Source/ApexHoldRipple.h"

#include "../../../Source/UICore/ApexSelectionSheet.h"
#include <JuceHeader.h>
#include "../../../Source/AutomationCore/AutomationUIHelper.h"
#include "../../../Source/AutomationCore/AutomationCurveEvalCore.h"
#include "../../../Source/Automation/AutomationLaneStoreCore.h"
#include "../../../Source/Automation/AutomationTransportStateCore.h"
#include "AutomationUndoRedoCore.h"
#include "../../../Source/UICore/ApexPointerPolicy.h"
#include "../../../Source/UICore/AutomationPointVisual.h"
#include "../../../Source/AutomationCore/AutomationPointHit.h"
#include "../../../Source/AutomationCore/AutomationTensionHandleCore.h"
#include "../../../Source/AutomationCore/AutomationLaneCurveClipboardCore.h"
#include "../../../Source/AutomationCore/AutomationMusicalLfoCore.h"
#include "../../../Source/AutomationCore/AutomationFreehandStrokeCore.h"
#include "../../../Source/AutomationCore/AutomationPencilGesture.h"
#include "../../../Source/AutomationCore/AutomationCurveTransformCore.h"
#include "../../../Source/AutomationCore/AutomationCurveMorphCore.h"
#include "../../../Source/AutomationCore/AutomationMultiParameterSnapshotCore.h"

namespace DAW {

/**
 * PHASE 1: BASIC RENDERING
 * 
 * AutomationLaneComponent — Displays automation curve with curve types and tension values.
 * 
 * Features (Phase 1):
 * ✓ Render automation curve from lane data
 * ✓ Display all 14 curve types correctly
 * ✓ Show tension value visually
 * ✓ Real-time updates as data changes
 * ✓ Zoom-aware rendering
 * ✓ Performance optimized (cached curve path)
 */
class AutomationLaneComponent : public juce::Component, public juce::ChangeListener
{
public:
    juce::MouseCursor getMouseCursor() override
    {
        using C = DAW::CursorThemeCore;
        using K = C::CursorKind;
        if (pen_.brushMode() || freehandArmed_ || freehandDrawing_) return C::getToolCursor(K::BrushTool);
        if (eraseTool_ || pen_.eraseMode()) return C::getToolCursor(K::EraseTool);
        if (pen_.curveMode()) return C::getToolCursor(K::CurveTool);
        if (drawTool_) return C::getToolCursor(K::DrawTool);
        return C::getDefaultArrow();
    }

    AutomationLaneComponent(AutomationUIHelper& helper,
                           const TrackID& trackId,
                           const juce::String& parameterId)
        : helper_(helper), trackId_(trackId), parameterId_(parameterId),
          curvePath_(nullptr), curvePathValid_(false),
          samplesPerPixel_(100.0), zoomLevel_(1.0),
          sampleRate_(44100.0), tempoBpm_(120.0)
    {
       #if JUCE_IOS
        pen_.focus(*this);
       #endif
        setViewportIgnoreDragFlag(true);
        setWantsKeyboardFocus(true);
        setInterceptsMouseClicks(true, true);
        // Listen to automation lane changes
        // (Will be wired up when we have automation manager observer)
    }

    ~AutomationLaneComponent() override = default;

    void setPencilSnap(std::function<int64_t(int64_t)> snap) { pencilSnap_ = std::move(snap); }
    bool ownsPencilEdit() const noexcept { return pointer_ && pencilOwner_; }

    void setTrackBrush(bool enabled)
    {
        if (pen_.trackBrush() == enabled) return;
        if (pointer_) cancelPointerEdit();
        freehandArmed_ = false;
        pen_.setTrackBrush(enabled);
        repaint();
    }

    void handleCommandMessage(int command) override
    {
        if (!pointer_ && !(isSwitch() && command == AutomationPencilGesture::toggleCurve)
            && pen_.handleCommand(command)) repaint();
    }

    void mouseMove(const juce::MouseEvent& e) override
    {
        if (pointer_ || !pen_.accepts(e)) return;
        const auto* lane = helper_.findLane(trackId_, parameterId_);
        if (!lane || !lane->isEnabled()) return;
        pencilHover_ = e.position;
        const auto hit = pen_.brushMode() ? -1 : nearestEditTarget(e, *lane);
        if (hit >= 0)
        {
            const auto* a = &lane->points[(size_t)(hit / 2)];
            pencilHover_ = (hit & 1) ? AutomationTensionHandleCore::position(*a, screenPoint(*a), screenPoint(a[1]))
                                     : screenPoint(*a);
        }
        repaint();
    }

    void mouseExit(const juce::MouseEvent&) override
    {
        if (pencilHover_) { pencilHover_.reset(); repaint(); }
    }

    void setPanelColour(juce::Colour value) { panelColour_=value; }
    void setPointTools(bool draw, bool erase)
    {
        if (drawTool_ != draw || eraseTool_ != erase)
        {
            insertOnTap_ = false;
            eraseOnTap_ = false;
        }
        drawTool_ = draw;
        eraseTool_ = erase;
    }

    using GroupedCurveCallback = std::function<bool(
        const TrackID&, const juce::String&, const std::vector<AutomationPoint>&)>;
    void setGroupedCurveCallback(GroupedCurveCallback callback)
    {
        groupedCurveCallback_ = std::move(callback);
    }

    using NativeMacroCallback = std::function<bool(
        const TrackID&, const juce::String&, const std::vector<AutomationPoint>&)>;
    void setNativeMacroCallback(NativeMacroCallback callback)
    {
        nativeMacroCallback_ = std::move(callback);
    }

    using Vst3MacroCallback = NativeMacroCallback;
    void setVst3MacroCallback(Vst3MacroCallback callback)
    {
        vst3MacroCallback_ = std::move(callback);
    }

    enum class Vst3MacroTargetAction { AddLastTouched, Clear };
    using Vst3MacroTargetCallback = std::function<bool(Vst3MacroTargetAction)>;
    void setVst3MacroTargetCallback(Vst3MacroTargetCallback callback)
    {
        vst3MacroTargetCallback_ = std::move(callback);
    }

    // Session-local multi-track A/B memories. These are deliberately limited
    // to native volume/pan until the VST3 host can verify exact plugin IDs
    // and publish PPQ updates for multiple plugin parameters coherently.
    enum class SelectedSnapshotAction { CaptureA, CaptureB, MorphHalf };
    using SelectedSnapshotCallback = std::function<bool(
        const TrackID&, const juce::String&, SelectedSnapshotAction)>;
    void setSelectedSnapshotCallback(SelectedSnapshotCallback callback)
    {
        selectedSnapshotCallback_ = std::move(callback);
    }

    // Same exact PPQ bridge as ordinary point, pencil and curve edits.
    // Callable after multi-track Undo/Redo without constructing UI lanes.
    static void syncModelLaneToApex(const AutomationUIHelper& helper,
                                    const TrackID& trackId,
                                    const juce::String& parameterId,
                                    double sampleRate, double tempoBpm)
    {
        if (!std::isfinite(sampleRate) || !std::isfinite(tempoBpm)
            || sampleRate <= 0.0 || tempoBpm <= 0.0)
            return;

        juce::String key;
        using KR = apex::automation::AutomationParameterKeyRegistry;
        if (parameterId == AutomationLaneCore::trackVolumeParameterId)
            key = KR::trackVolumeKey(trackId);
        else if (parameterId == AutomationLaneCore::trackPanParameterId)
            key = KR::trackPanKey(trackId);
        else
            return; // explicit native volume/pan only: no VST3 guessing

        const auto* lane = helper.findLane(trackId, parameterId);
        if (lane == nullptr)
            return;

        auto& registry = KR::getInstance();
        const auto id = registry.getOrCreateID(key);
        auto& apexStore = apex::automation::AutomationLaneStore::getInstance();
        apex::automation::AutomationLane::PointVector ppqPoints;
        ppqPoints.reserve(lane->points.size());
        const double ppqPerSample = tempoBpm / (60.0 * sampleRate);
        for (const auto& point : lane->points)
        {
            ppqPoints.push_back({
                juce::jmax(0.0, static_cast<double>(point.timeSamples) * ppqPerSample),
                normaliseForApex(parameterId, point.value),
                toApexCurveType(point.curveToNext),
                juce::jlimit(-1.0f, 1.0f, point.tensionToNext), (int)point.curveToNext
            });
        }
        (void) apexStore.replaceOrCreateLanePoints(id, std::move(ppqPoints));
    }

    // Only call after the arrangement host has re-verified exact VST3
    // track + slot + instance UUID + parameter and continuous metadata.
    // The bridge key matches PluginInstanceCore::rebuildRtAutomationBindings.
    static void syncHostVerifiedVst3LaneToApex(
        const AutomationUIHelper& helper, const TrackID& trackId,
        const juce::String& coreParameterId, double sampleRate, double tempoBpm)
    {
        if (!coreParameterId.startsWith("plugin.")
            || !std::isfinite(sampleRate) || sampleRate <= 0.0
            || !std::isfinite(tempoBpm) || tempoBpm <= 0.0)
            return;

        const auto* lane = helper.findLane(trackId, coreParameterId);
        if (lane == nullptr)
            return;

        auto& registry = apex::automation::AutomationParameterKeyRegistry::getInstance();
        const auto key = "plugin." + trackId + ".core." + coreParameterId;
        const auto id = registry.getOrCreateID(key);
        auto& apexStore = apex::automation::AutomationLaneStore::getInstance();
        apex::automation::AutomationLane::PointVector converted;
        converted.reserve(lane->points.size());
        const double ppqPerSample = tempoBpm / (60.0 * sampleRate);
        for (const auto& point : lane->points)
            converted.push_back({
                juce::jmax(0.0, (double)point.timeSamples * ppqPerSample),
                point.value, // hosted VST3 uses native JUCE normalized [0,1]
                toApexCurveType(point.curveToNext),
                juce::jlimit(-1.0f, 1.0f, point.tensionToNext), (int)point.curveToNext
            });
        (void) apexStore.replaceOrCreateLanePoints(id, std::move(converted));
    }

    /**
     * All-or-nothing native volume/pan PPQ mirror used by selected-track
     * macros, grouped curves and snapshot morphs. Caller must have committed
     * a fully validated manager transaction; Undo uses exactly this route.
     * No plugin targets may be introduced through native key guessing.
     */
    static bool syncNativeBatchToApex(
        const AutomationUIHelper& helper,
        const std::vector<AutomationMultiParameterSnapshotCore::Target>& targets,
        double sampleRate, double tempoBpm)
    {
        using Store = apex::automation::AutomationLaneStore;
        using KR = apex::automation::AutomationParameterKeyRegistry;
        if (targets.empty() || targets.size() > 128
            || !std::isfinite(sampleRate) || sampleRate <= 0.0
            || !std::isfinite(tempoBpm) || tempoBpm <= 0.0)
            return false;

        auto& registry = KR::getInstance();
        auto& store = Store::getInstance();
        const double ppqPerSample = tempoBpm / (60.0 * sampleRate);
        if (!std::isfinite(ppqPerSample) || ppqPerSample <= 0.0)
            return false;

        std::vector<Store::BatchReplacement> prepared;
        prepared.reserve(targets.size());
        for (const auto& target : targets)
        {
            if (target.trackId.isEmpty())
                return false;
            juce::String key;
            if (target.parameterId == AutomationLaneCore::trackVolumeParameterId)
                key = KR::trackVolumeKey(target.trackId);
            else if (target.parameterId == AutomationLaneCore::trackPanParameterId)
                key = KR::trackPanKey(target.trackId);
            else
                return false; // never guess plugin destinations

            const auto* lane = helper.findLane(target.trackId, target.parameterId);
            if (lane == nullptr || !lane->isEnabled())
                return false;

            Store::BatchReplacement replacement;
            replacement.id = registry.getOrCreateID(key);
            replacement.points.reserve(lane->points.size());
            for (const auto& point : lane->points)
            {
                if (point.timeSamples < 0 || !std::isfinite(point.value)
                    || !std::isfinite(point.tensionToNext)
                    || point.tensionToNext < -1.0f || point.tensionToNext > 1.0f
                    || !std::isfinite((double)point.timeSamples * ppqPerSample))
                    return false;
                const auto normalized = normaliseForApex(target.parameterId, point.value);
                if (!std::isfinite(normalized)
                    || normalized < 0.0f || normalized > 1.0f)
                    return false;
                replacement.points.push_back({
                    (double)point.timeSamples * ppqPerSample,
                    normalized, toApexCurveType(point.curveToNext),
                    point.tensionToNext, (int)point.curveToNext
                });
            }
            // A duplicated native destination rejects the entire group.
            for (const auto& existing : prepared)
                if (existing.id == replacement.id)
                    return false;
            prepared.push_back(std::move(replacement));
        }

        // No getOrCreateLane here: that would publish each new empty lane
        // before the group commit, and even leak phantom lanes on failure.
        // The store creates missing mirrors inside ONE atomic map swap.
        return store.replaceOrCreatePointsBatch(std::move(prepared));
    }

    /**
     * Control-thread PPQ bridge for an already committed VST3 macro plan.
     * Converts all host-verified core lanes first, and atomically replaces
     * their PPQ snapshots with one lane-map publication. No audio-thread
     * mutation/lock is introduced. Caller handles legacy manager rollback
     * if this returns false.
     */
    static bool syncHostVerifiedVst3BatchToApex(
        const AutomationUIHelper& helper,
        const std::vector<AutomationMultiParameterSnapshotCore::LaneChange>& changes,
        double sampleRate, double tempoBpm)
    {
        using Store = apex::automation::AutomationLaneStore;
        using Registry = apex::automation::AutomationParameterKeyRegistry;
        if (changes.empty() || changes.size() > 64
            || !std::isfinite(sampleRate) || sampleRate <= 0.0
            || !std::isfinite(tempoBpm) || tempoBpm <= 0.0)
            return false;

        auto& registry = Registry::getInstance();
        auto& store = Store::getInstance();
        const double ppqPerSample = tempoBpm / (60.0 * sampleRate);
        std::vector<Store::BatchReplacement> prepared;
        prepared.reserve(changes.size());
        for (const auto& change : changes)
        {
            const auto& target = change.target;
            if (target.trackId.isEmpty()
                || !target.parameterId.startsWith("plugin."))
                return false;
            const auto* lane = helper.findLane(target.trackId, target.parameterId);
            if (lane == nullptr || !lane->isEnabled())
                return false;

            Store::BatchReplacement replacement;
            const auto key = "plugin." + target.trackId + ".core."
                           + target.parameterId;
            replacement.id = registry.getOrCreateID(key);
            replacement.points.reserve(lane->points.size());
            for (const auto& point : lane->points)
            {
                if (point.timeSamples < 0 || !std::isfinite(point.value)
                    || point.value < 0.0f || point.value > 1.0f
                    || !std::isfinite(point.tensionToNext))
                    return false;
                replacement.points.push_back({
                    (double)point.timeSamples * ppqPerSample,
                    point.value, toApexCurveType(point.curveToNext),
                    juce::jlimit(-1.0f, 1.0f, point.tensionToNext), (int)point.curveToNext
                });
            }
            prepared.push_back(std::move(replacement));
        }

        // Create absent hosted PPQ bridges in the SAME atomic publication:
        // no transient empty-lane generations and no failed partial upserts.
        return store.replaceOrCreatePointsBatch(std::move(prepared));
    }

    bool canBulkEditCurve() const noexcept
    {
        return !helper_.hasClipRegionsForParameter(trackId_, parameterId_);
    }

    void paint(juce::Graphics& g) override
    {
        g.fillAll(juce::Colours::transparentBlack);

        const auto b = getLocalBounds().toFloat();
        juce::ColourGradient fill(juce::Colour(0x70132A3C), b.getX(), b.getY(),
                                  juce::Colour(0x520B1521), b.getX(), b.getBottom(), false);
        if (panelColour_.isTransparent()) { g.setGradientFill(fill); g.fillRect(b); }

        g.setColour(juce::Colour(0x627CD7EB));
        g.drawHorizontalLine(0, 0.f, b.getWidth());
        const auto* visibleLane = helper_.findLane(trackId_, parameterId_);
        if ((!visibleLane || visibleLane->points.empty()) && b.getHeight() >= 32.f)
        {
            auto visible = getLocalBounds();
            if (auto* vp = findParentComponentOfClass<juce::Viewport>())
                visible = visible.getIntersection(getLocalArea(vp, vp->getLocalBounds()));
            if (visible.getWidth() > 175)
            {
                g.setColour(juce::Colour(0xA6B3ECFF));
                g.setFont(11.f);
               #if JUCE_IOS
                const auto hint = drawTool_ ? "Tap to add a point" : "Double tap or draw with Pencil";
               #else
                const auto hint = drawTool_ ? "Tap to add a point" : "Double tap to add a point";
               #endif
                g.drawText(pen_.brushMode() ? "Drag to draw automation" : hint, visible.reduced(10, 2),
                           juce::Justification::centredLeft, true);
            }
        }

        // Draw automation curve
        if (shouldRenderCurve())
        {
            if (!curvePathValid_)
                regenerateCurvePath();

            g.setColour(juce::Colours::black.withAlpha(0.45f));
            g.strokePath(*curvePath_, juce::PathStrokeType(5.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            g.setColour(panelColour_.isTransparent() ? juce::Colours::cyan.brighter(0.25f) : panelColour_);
            g.strokePath(*curvePath_, juce::PathStrokeType(2.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }

        // Keep the editable circular endpoints distinct at dense zoom.
        drawTensionIndicators(g);
        drawPoints(g);
        if (tensionDragActive_) drawTensionReadout(g);
        drawPencilOverlay(g, visibleLane);

        // Transient pencil preview; live DSP is untouched until mouseUp.
        if (freehandDrawing_ && !freehandStroke_.empty())
        {
            juce::Path preview;
            bool first = true;
            for (const auto& pt : freehandStroke_)
            {
                const float x = timeSamplesToX(pt.timeSamples, b);
                const float y = valueToY(pt.value, b);
                if (first) { preview.startNewSubPath(x, y); first = false; }
                else preview.lineTo(x, y);
            }
            g.setColour(juce::Colours::yellow.withAlpha(0.85f));
            g.strokePath(preview, juce::PathStrokeType(2.0f));
        }


    }

    void resized() override
    {
        if (ownsPencilEdit()) cancelPointerEdit();
        invalidateCurvePath();
    }

    void visibilityChanged() override
    {
        if (!isShowing() && ownsPencilEdit()) cancelPointerEdit();
    }

    void changeListenerCallback(juce::ChangeBroadcaster* source) override
    {
        // Called when automation data changes
        invalidateCurvePath();
        repaint();
    }

    // ========================================================================
    // MOUSE EVENT HANDLING (Phase 2)
    // ========================================================================

    void mouseDown(const juce::MouseEvent& e) override
    {
        if (cancelMultiTouchEdit(e) || pointer_) return;
        if (!e.mods.isPopupMenu()) pointer_ = e.source;
        pencilHover_.reset();
        pencilOwner_ = pen_.accepts(e);
        pencilToolHold_ = false;
        pointMoved_ = false;
        insertOnTap_ = false;
        eraseOnTap_ = false;
        grabKeyboardFocus();

        auto& laneRef = helper_.getOrCreateLane(trackId_, parameterId_);
        const auto* lane = &laneRef;

        DBG("[AUTO-RECOVERY] lane mouseDown track=" << trackId_
            << " target=" << parameterId_
            << " x=" << e.x
            << " y=" << e.y);

        pointDragActive_ = false;
        tensionDragActive_ = false;

        const bool canEdit = isDrawingEnabled();
        if (pencilOwner_ && (!canEdit || (pen_.brushMode() && !canBulkEditCurve())))
        {
            pointer_.reset();
            return;
        }
        if (pencilOwner_ && !eraseTool_ && pen_.eraseMode() && nearestPoint(e, *lane) < 0)
        {
            pencilToolHold_ = true;
            return;
        }
        if (((eraseTool_ && !pen_.brushMode()) || (pencilOwner_ && pen_.eraseMode())) && !e.mods.isPopupMenu())
        {
            selectedPointIndex_ = nearestPoint(e, *lane);
            eraseOnTap_ = canEdit && selectedPointIndex_ >= 0;
            if (eraseOnTap_) eraseTime_ = lane->points[(size_t)selectedPointIndex_].timeSamples;
            repaint();
            return;
        }
        if (freehandArmed_ && !e.mods.isPopupMenu() && canEdit
            && canBulkEditCurve())
        {
            freehandArmed_ = false;
            freehandDrawing_ = true;
            freehandStroke_.clear();
            freehandBeforeState_ = laneRef.getState();
            appendFreehandPoint(e);
            setMouseCursor(juce::MouseCursor::NormalCursor);
            return;  // pencil owns this gesture; no point/segment drag
        }

        // Resolve both targets BEFORE finger navigation / tap insertion.
        // Even indices are nodes, odd indices are curve handles. A large
        // touch radius must not give an adjacent dot automatic priority.
        const auto target = pencilOwner_ && pen_.brushMode() ? -1 : nearestEditTarget(e, *lane);
        if (pencilOwner_ && pen_.curveMode() && !isSwitch() && target < 0)
        {
            // In Curve mode let the user grab the line anywhere. Evaluate at
            // the exact pointer time so a long high-zoom segment has no gaps.
            const auto time = xToTimeSamples(e.position.x);
            const auto it = std::upper_bound(lane->points.begin(), lane->points.end(), time,
                [](int64_t t, const AutomationPoint& pt) { return t < pt.timeSamples; });
            if (it != lane->points.begin() && it != lane->points.end())
            {
                const auto& a = it[-1];
                const auto span = it->timeSamples - a.timeSamples;
                const float t = float(time - a.timeSamples) / float(juce::jmax<int64_t>(1, span));
                const float value = AutomationCurveEvalCore::evaluate(a.value, it->value, t, a.curveToNext, a.tensionToNext);
                if (a.curveToNext != AutomationCurveType::Hold
                    && std::abs(valueToY(value, getLocalBounds().toFloat()) - e.position.y) <= 10.f)
                {
                    startTensionDrag((size_t)(it - lane->points.begin() - 1), e);
                    return;
                }
            }
            pencilToolHold_ = true;
            return;
        }
        if (target >= 0 && (target & 1) != 0)
        {
            const auto segment = (size_t)(target / 2);
            if (e.mods.isPopupMenu()) showSegmentContextMenu(e, segment);
            else if (canEdit) startTensionDrag(segment, e);
            return;
        }
        if (target >= 0)
        {
            const int nearest = target / 2;
            selectedPointIndex_ = nearest;
            if (e.mods.isPopupMenu())
                showPointContextMenu(e, (size_t)nearest);
            else if (canEdit)
                startPointDrag((size_t)nearest, e);
            repaint();
            return;
        }

        if (pencilOwner_)
        {
            selectedPointIndex_ = -1;
            auto point = pencilPoint(e.position);
            if (pen_.brushMode()) point.timeSamples = snapPencil(point.timeSamples);
            pen_.begin(e, point, drawTool_);
            repaint();
            return;
        }

        // Check for Shift+RightClick point insertion
        if (e.mods.isShiftDown() && e.mods.isPopupMenu())
        {
            insertPointAtClickLocation(e);
            return;
        }

        if ((drawTool_ || ApexPointerPolicy::shouldKineticPan(e)) && canEdit && !e.mods.isPopupMenu())
        {
            insertOnTap_ = drawTool_ || e.getNumberOfClicks() == 2;
            return;
        }

        if (!e.mods.isPopupMenu()) return;

        // Check for segment click
        for (size_t i = 0; i + 1 < lane->points.size(); ++i)
        {
            if (isClickOnSegment(e, lane->points[i], lane->points[i + 1]))
            {
                if (e.mods.isPopupMenu())  // Right-click
                {
                    DBG("[AUTO-RECOVERY] lane rightClick hit=segment");
                    showSegmentContextMenu(e, i);
                }
                return;
            }
        }

        if (e.mods.isPopupMenu())
        {
            DBG("[AUTO-RECOVERY] lane rightClick hit=empty");
            showEmptyContextMenu(e);
        }
    }

    bool hitTest(int x, int y) override
    {
        return getLocalBounds().contains(x, y);
    }

    void mouseDoubleClick(const juce::MouseEvent& e) override
    {
        if (pen_.accepts(e) || ownsPencilEdit()) return;
        grabKeyboardFocus();
        DBG("[AUTO-RECOVERY] lane mouseDoubleClick track=" << trackId_
            << " target=" << parameterId_
            << " x=" << e.x
            << " y=" << e.y);
        if (drawTool_ || eraseTool_ || ApexPointerPolicy::shouldKineticPan(e) || e.mods.isPopupMenu()) return;
        const auto* lane = helper_.findLane(trackId_, parameterId_);
        if (lane && nearestEditTarget(e, *lane) >= 0) return;
        insertPointAtClickLocation(e);
    }

    void mouseDrag(const juce::MouseEvent& e) override
    {
        if (cancelMultiTouchEdit(e) || !pointer_ || *pointer_ != e.source) return;
        if (!pen_.withinHoldRadius(e))
        {
            editHold_.cancel();
            insertOnTap_ = false;
            eraseOnTap_ = false;
        }
        if (pen_.active())
        {
            updatePencil(e);
            repaint();
            return;
        }
        if (freehandDrawing_)
        {
            appendFreehandPoint(e);
            repaint();
            return;
        }

        if (pointDragActive_)
        {
            dragSelectedPoint(e);
            return;
        }

        if (tensionDragActive_) dragTension(e);
    }

    void mouseUp(const juce::MouseEvent& e) override
    {
        if (cancelMultiTouchEdit(e) || !pointer_ || *pointer_ != e.source) return;
        if (pencilOwner_ && pen_.cancelled(*this)) { cancelPointerEdit(); return; }
        editHold_.cancel();
        pointer_.reset();
        if (pencilOwner_)
        {
            if (pen_.active()) updatePencil(e);
            if (!pen_.trackBrush() && AutomationPencilGesture::isPencil(e)
                && (pencilToolHold_ || (pen_.active() && !pen_.moved()))
                && e.getDistanceFromDragStart() < 3 && e.getLengthOfMousePress() >= 600)
            {
                pen_.reset();
                repaint();
                showPencilTools();
                return;
            }
            if (pen_.active())
            {
                commitPencil();
                pen_.reset();
                repaint();
                return;
            }
            repaint();
        }
        if (eraseOnTap_)
        {
            eraseOnTap_ = false;
            const auto* lane = helper_.findLane(trackId_, parameterId_);
            if (isDrawingEnabled() && e.getDistanceFromDragStart() < 5 && lane
                && selectedPointIndex_ >= 0 && selectedPointIndex_ < (int)lane->points.size()
                && lane->points[(size_t)selectedPointIndex_].timeSamples == eraseTime_)
                deleteSelectedPoint();
            return;
        }
        if (insertOnTap_)
        {
            insertOnTap_ = false;
            if (e.getDistanceFromDragStart() < 5) insertPointAtClickLocation(e);
            return;
        }
        if (freehandDrawing_)
        {
            appendFreehandPoint(e);
            freehandDrawing_ = false;
            auto& lane = helper_.getOrCreateLane(trackId_, parameterId_);
            if (canBulkEditCurve()
                && AutomationFreehandStrokeCore::commit(lane, freehandStroke_))
            {
                undoManager_.doAction(std::make_unique<MovePointAction>(
                    helper_, trackId_, parameterId_,
                    freehandBeforeState_, lane.getState()));
                syncApexLaneFromCoreLane();
                helper_.publishSnapshot();
            }
            freehandBeforeState_ = {};
            freehandStroke_.clear();
            invalidateCurvePath();
            repaint();
            return;
        }

        if (tensionDragActive_)
        {
            dragTension(e); // coalesced events can arrive only on release
            tensionDragActive_ = false;
            const auto* point = editedSegment();
            if (point && !tensionDrag_.active && pen_.held(e))
            {
                pencilCurveBefore_ = {};
                showSegmentContextMenu(e, tensionDragSegmentIndex_);
            }
            else if (pencilCurveBefore_.isValid())
            {
                if (point) finishPencilEdit(pencilCurveBefore_, "Bend Automation");
                pencilCurveBefore_ = {};
            }
            else if (point && point->tensionToNext != tensionDrag_.start)
            {
                // Toolbar undo/redo does not pass through this lane's keyPressed.
                auto refresh = [safe = juce::Component::SafePointer<AutomationLaneComponent>(this)]
                {
                    if (!safe) return;
                    safe->syncApexLaneFromCoreLane();
                    safe->invalidateCurvePath();
                    safe->repaint();
                };
                undoManager_.doAction(std::make_unique<SetTensionAction>(
                    helper_, trackId_, parameterId_, (int)tensionDragSegmentIndex_,
                    point->tensionToNext, tensionDrag_.start, std::move(refresh)));
            }
            repaint();
            return;
        }

        if (pointDragActive_)
        {
            dragSelectedPoint(e);
            pointDragActive_ = false;

            if (!pointMoved_)
            {
                pointDragBeforeState_ = {};
                if (pencilOwner_ && pen_.pointMode() && e.getLengthOfMousePress() < 320 && isDrawingEnabled())
                {
                    deleteSelectedPoint();
                    return;
                }
                if (pen_.held(e))
                    showPointContextMenu(e, (size_t)selectedPointIndex_);
                return;
            }

            // Record undo for the point move if it actually changed
            if (selectedPointIndex_ >= 0)
            {
                auto* lane = helper_.findLane(trackId_, parameterId_);
                if (lane && selectedPointIndex_ < (int)lane->points.size())
                {
                    const int64_t newTime = lane->points[(size_t)selectedPointIndex_].timeSamples;
                    const float newValue = lane->points[(size_t)selectedPointIndex_].value;

                    if (newTime != pointDragOldTime_ || newValue != pointDragOldValue_)
                    {
                        // ONE logical undo entry for the whole drag gesture,
                        // restoring the exact before/after lane state.
                        finishPencilEdit(pointDragBeforeState_, "Move Point");
                    }
                }
            }

            pointDragBeforeState_ = {};
            helper_.publishSnapshot();
            invalidateCurvePath();
            repaint();
        }
    }

    bool ownsTouchEdit() const noexcept
    {
        return pointer_ && pointer_->isTouch()
            && (pen_.active() || pointDragActive_ || tensionDragActive_ || freehandDrawing_ || eraseOnTap_);
    }

    void cancelForPinch()
    {
        if (pointer_ && pointer_->isTouch()) cancelPointerEdit();
    }

    bool keyPressed(const juce::KeyPress& key) override
    {
        if (ownsPencilEdit())
        {
            if (key == juce::KeyPress::escapeKey) cancelPointerEdit();
            return true;
        }
        // Ctrl+Shift+Z = Redo  (check BEFORE plain Ctrl+Z so Shift variant is reachable)
        if (key.getKeyCode() == 'z' && key.getModifiers().isCtrlDown() && key.getModifiers().isShiftDown())
        {
            if (undoManager_.canRedo())
            {
                undoManager_.redo();
                syncApexLaneFromCoreLane();
                invalidateCurvePath();
                repaint();
            }
            return true;
        }

        // Ctrl+Y = Redo (Windows-style)
        if (key.getKeyCode() == 'y' && key.getModifiers().isCtrlDown())
        {
            if (undoManager_.canRedo())
            {
                undoManager_.redo();
                syncApexLaneFromCoreLane();
                invalidateCurvePath();
                repaint();
            }
            return true;
        }

        // Ctrl+Z = Undo
        if (key.getKeyCode() == 'z' && key.getModifiers().isCtrlDown())
        {
            if (undoManager_.canUndo())
            {
                undoManager_.undo();
                syncApexLaneFromCoreLane();
                invalidateCurvePath();
                repaint();
            }
            return true;
        }

        if (key == juce::KeyPress::deleteKey || key == juce::KeyPress::backspaceKey)
        {
            deleteSelectedPoint();
            return true;
        }

        return false;
    }

    // ========================================================================
    // CURVE RENDERING
    // ========================================================================

    void setSamplesPerPixel(double samples)
    {
        if (std::abs(samplesPerPixel_ - samples) > 0.1)
        {
            if (ownsPencilEdit()) cancelPointerEdit();
            samplesPerPixel_ = samples;
            invalidateCurvePath();
        }
    }

    void setZoomLevel(double zoom)
    {
        if (std::abs(zoomLevel_ - zoom) > 0.01)
        {
            zoomLevel_ = zoom;
            invalidateCurvePath();
        }
    }

    /** Engine sample rate used to convert point timeSamples to seconds when
     *  mirroring the core lane into the APEX lane store. Pushed by the
     *  arrangement view alongside setSamplesPerPixel/setZoomLevel. */
    void setSampleRate(double sampleRate)
    {
        sampleRate_ = juce::jmax(1.0, sampleRate);
    }

    /** Project tempo (BPM) used to convert seconds to PPQ beats when
     *  mirroring the core lane into the APEX lane store. Pushed by the
     *  arrangement view alongside setSamplesPerPixel/setZoomLevel. */
    void setTempoBpm(double bpm)
    {
        tempoBpm_ = juce::jmax(1.0, bpm);
    }

    /**
     * Invalidate curve path cache (call after data changes).
     */
    void invalidateCurvePath()
    {
        curvePathValid_ = false;
    }

private:
    // ========================================================================
    // PRIVATE RENDERING
    // ========================================================================

    // Drawing/editing automation points is permitted when the lane is enabled.
    // The record-arm gate is only for live automation recording (moving faders,
    // knobs, plugin parameters during playback) — not for manual point editing.
    bool isDrawingEnabled() const
    {
        auto* lane = helper_.findLane(trackId_, parameterId_);
        return (lane != nullptr) && lane->isEnabled();
    }

    bool shouldRenderCurve() const
    {
        auto* lane = helper_.findLane(trackId_, parameterId_);
        return lane != nullptr && lane->points.size() >= 2;
    }

    void regenerateCurvePath()
    {
        auto* lane = helper_.findLane(trackId_, parameterId_);
        if (!lane || lane->points.empty())
        {
            curvePath_ = std::make_unique<juce::Path>();
            curvePathValid_ = true;
            return;
        }

        auto newPath = std::make_unique<juce::Path>();
        const auto& points = lane->points;

        auto bounds = getLocalBounds().toFloat();
        newPath->startNewSubPath(timeSamplesToX(points.front().timeSamples, bounds),
                                 valueToY(points.front().value, bounds));
        for (size_t i = 1; i < points.size(); ++i)
        {
            const auto& previous = points[i - 1];
            drawCurveSegment(*newPath, previous, points[i], previous.curveToNext,
                             previous.tensionToNext, bounds);
        }

        curvePath_ = std::move(newPath);
        curvePathValid_ = true;
    }

    void drawCurveSegment(juce::Path& path,
                         const AutomationPoint& pointA,
                         const AutomationPoint& pointB,
                         AutomationCurveType curveType,
                         float tension,
                         juce::Rectangle<float> bounds)
    {
        // Number of segments to subdivide the curve (higher = smoother but slower)
        const int numSegments = 50;

        float x1 = timeSamplesToX(pointA.timeSamples, bounds);
        float y1 = valueToY(pointA.value, bounds);

        float x2 = timeSamplesToX(pointB.timeSamples, bounds);
        float y2 = valueToY(pointB.value, bounds);

        if (curveType == AutomationCurveType::Hold)
        {
            path.lineTo(x2, y1);
            path.lineTo(x2, y2);
            return;
        }
        if (y1 == y2 || (curveType == AutomationCurveType::Linear && tension == 0.f))
        {
            path.lineTo(x2, y2);
            return;
        }

        // Include the handle itself in the sampled path. Even on a step
        // or pulse the line then runs through the actual hit target.
        const float handle = AutomationTensionHandleCore::anchor(curveType, tension);
        auto addVertex = [&](float t)
        {
            const float shape = AutomationCurveEvalCore::shapePosition(t, curveType, tension);
            path.lineTo(x1 + (x2 - x1) * t, y1 + (y2 - y1) * shape);
        };
        for (int seg = 1; seg <= numSegments; ++seg)
        {
            const float t = (float)seg / (float)numSegments;
            if (handle < t && handle > (float)(seg - 1) / (float)numSegments)
                addVertex(handle);
            addVertex(t);
        }
    }

    void drawPoints(juce::Graphics& g)
    {
        auto* lane = helper_.findLane(trackId_, parameterId_);
        if (!lane)
            return;

        const auto& points = lane->points;
        auto bounds = getLocalBounds().toFloat();

        for (size_t i = 0; i < points.size(); ++i)
        {
            const auto& point = points[i];
            float x = timeSamplesToX(point.timeSamples, bounds);
            float y = valueToY(point.value, bounds);

            // Clamp to bounds
            if (x >= bounds.getX() && x <= bounds.getRight())
            {
                const bool selected = (int)i == selectedPointIndex_;
                drawAutomationPoint(g, x, y, selected ? juce::Colours::yellow : (panelColour_.isTransparent() ? juce::Colours::cyan : panelColour_), selected);
            }
        }
    }

    juce::Point<float> screenPoint(const AutomationPoint& point) const noexcept
    {
        const auto b = getLocalBounds().toFloat();
        return { timeSamplesToX(point.timeSamples, b), valueToY(point.value, b) };
    }

    // Drawing and input share the exact same location, including non-linear
    // curves and almost vertical segments. Hold has no adjustable tension.
    template <class Visitor>
    void visitHandles(const AutomationLaneCore& lane, float firstX, float lastX, Visitor visit) const
    {
        const auto& points = lane.points;
        if (points.size() < 2 || isSwitch()) return;
        auto it = std::lower_bound(points.begin(), points.end(), firstX,
            [this](const AutomationPoint& p, float x) { return screenPoint(p).x < x; });
        if (it != points.begin()) --it;
        for (auto i = (size_t)(it - points.begin()); i + 1 < points.size(); ++i)
        {
            const auto left = screenPoint(points[i]);
            if (left.x > lastX) break;
            if (points[i].curveToNext == AutomationCurveType::Hold) continue;
            const auto right = screenPoint(points[i + 1]);
            const auto pos = AutomationTensionHandleCore::position(points[i], left, right);
            if (pos.x >= firstX && pos.x <= lastX)
                visit(i, pos, juce::jmin(pos.getDistanceFrom(left), pos.getDistanceFrom(right)));
        }
    }

    void drawTensionIndicators(juce::Graphics& g)
    {
        const auto* lane = helper_.findLane(trackId_, parameterId_);
        if (!lane) return;
        const auto clip = g.getClipBounds().expanded(tensionDragActive_ ? 90 : 9);
        visitHandles(*lane, (float)clip.getX(), (float)clip.getRight(),
            [&](size_t i, juce::Point<float> pos, float room)
        {
            const bool active = tensionDragActive_ && i == tensionDragSegmentIndex_;
            const float side = active ? 12.f : juce::jlimit(5.f, 10.f, room - 3.f);
            const auto box = juce::Rectangle<float>(side, side).withCentre(pos);
            const auto ink = active ? juce::Colour(0xffffdc56) : juce::Colour(0xffb4fcff);
            if (active)
            {
                g.setColour(ink.withAlpha(0.19f));
                g.fillRoundedRectangle(box.expanded(5.f), 5.f);
            }
            g.setColour(juce::Colour(0xff020a12));
            g.fillRoundedRectangle(box.expanded(1.25f), 2.5f);
            g.setColour(ink);
            g.fillRoundedRectangle(box, 1.6f);
            if (side >= 8.f)
            {
                g.setColour(juce::Colour(0xff053241));
                g.fillRoundedRectangle(box.reduced(2.1f), 0.8f);
            }
        });
    }

    void drawTensionReadout(juce::Graphics& g) const
    {
        const auto* a = editedSegment();
        if (!a || getHeight() < 40) return;
        auto area = getLocalBounds();
        if (auto* vp = findParentComponentOfClass<juce::Viewport>())
            area = area.getIntersection(getLocalArea(vp, vp->getLocalBounds()));
        if (area.getWidth() < 84 || area.getHeight() < 32) return;
        const auto pos = AutomationTensionHandleCore::position(*a, screenPoint(*a), screenPoint(a[1]));
        const auto value = AutomationTensionHandleCore::effectiveTension(a->curveToNext, a->tensionToNext);
        auto label = juce::Rectangle<int>(80, 21).withCentre(pos.toInt().translated(0,
            pos.y - area.getY() >= 49 ? -38 : 38)).constrainedWithin(area.reduced(2));
        g.setColour(juce::Colour(0xf3091221));
        g.fillRoundedRectangle(label.toFloat(), 5.f);
        g.setColour(juce::Colour(0xffffdc56));
        g.setFont(12.f);
        g.drawText(juce::String("Curve ") + (value > 0.f ? "+" : "") + juce::String(value, 2),
                   label, juce::Justification::centred);
    }

    // ========================================================================
    // MEMBERS
    // ========================================================================

    AutomationUIHelper& helper_;
    TrackID trackId_;
    juce::String parameterId_;

    std::unique_ptr<juce::Path> curvePath_;
    bool curvePathValid_;

    double samplesPerPixel_;
    double zoomLevel_;
    double sampleRate_;
    double tempoBpm_;

    // ========================================================================
    // UNDO/REDO SYSTEM (Phase 3)
    // ========================================================================

    UndoManager undoManager_;
    GroupedCurveCallback groupedCurveCallback_;
    NativeMacroCallback nativeMacroCallback_;
    Vst3MacroCallback vst3MacroCallback_;
    Vst3MacroTargetCallback vst3MacroTargetCallback_;
    SelectedSnapshotCallback selectedSnapshotCallback_;

    // ========================================================================
    // INTERACTION STATE & HELPERS (Phase 2)
    // ========================================================================

    bool tensionDragActive_ = false;
    size_t tensionDragSegmentIndex_ = 0;
    ::apex::HoldRipple editHold_;
    AutomationTensionHandleCore::Drag tensionDrag_;
    int64_t tensionLeftTime_ = 0, tensionRightTime_ = 0;
    bool cancelMultiTouchEdit(const juce::MouseEvent& e)
    {
        if (ownsPencilEdit()) return e.source != *pointer_;
        if (!ApexPointerPolicy::isMultiTouchEdit(e, pointer_)) return false;
        if (pointer_) cancelPointerEdit();
        return true;
    }

    void cancelPointerEdit()
    {
        editHold_.cancel();
        if (pointMoved_ && pointDragBeforeState_.isValid())
        {
            helper_.restoreLaneState(trackId_, parameterId_, pointDragBeforeState_);
            syncApexLaneFromCoreLane();
        }
        if (pencilCurveBefore_.isValid() && editedSegment())
        {
            helper_.restoreLaneState(trackId_, parameterId_, pencilCurveBefore_);
            syncApexLaneFromCoreLane();
        }
        else if (tensionDragActive_ && tensionDrag_.active && editedSegment())
        {
            helper_.setSegmentTension(trackId_, parameterId_, (int)tensionDragSegmentIndex_, tensionDrag_.start);
            syncApexLaneFromCoreLane();
        }
        pointer_.reset();
        pen_.reset();
        pencilCurveBefore_ = {};
        pencilHover_.reset();
        pointDragBeforeState_ = freehandBeforeState_ = {};
        freehandStroke_.clear();
        pointMoved_ = pointDragActive_ = tensionDragActive_ = freehandDrawing_ = false;
        insertOnTap_ = eraseOnTap_ = false;
        invalidateCurvePath();
        repaint();
    }
    std::optional<juce::MouseInputSource> pointer_;
    juce::Colour panelColour_ { juce::Colours::transparentBlack };
    bool drawTool_ = false, eraseTool_ = false;
    bool eraseOnTap_ = false;
    int64_t eraseTime_ = -1;
    bool insertOnTap_ = false;
    bool pointMoved_ = false;
    bool pointDragActive_ = false;
    int selectedPointIndex_ = -1;
    int64_t pointDragMinTime_ = 0;
    int64_t pointDragMaxTime_ = std::numeric_limits<int64_t>::max();
    int64_t pointDragOldTime_ = 0;
    float pointDragOldValue_ = 0.0f;
    // Complete lane state captured at drag start — the MovePointAction undo
    // payload.  One action per drag gesture, not one per mouse-motion sample.
    juce::ValueTree pointDragBeforeState_;

    // A one-shot touch/mouse pencil gesture. Buffers only UI samples and
    // commits once, so large gestures do not publish thousands of DSP lanes.
    bool freehandArmed_ = false;
    bool freehandDrawing_ = false;
    std::vector<AutomationPoint> freehandStroke_;
    juce::ValueTree freehandBeforeState_;

    AutomationPencilGesture pen_;
    std::function<int64_t(int64_t)> pencilSnap_;
    std::optional<juce::Point<float>> pencilHover_;
    juce::ValueTree pencilCurveBefore_;
    bool pencilOwner_ = false, pencilToolHold_ = false;

    bool isSwitch() const noexcept { return parameterId_ == "track.mute" || parameterId_ == "track.solo"; }

    int64_t snapPencil(int64_t time) const
    {
        time = juce::jmax<int64_t>(0, time);
        return pencilSnap_ ? juce::jmax<int64_t>(0, pencilSnap_(time)) : time;
    }

    AutomationPoint pencilPoint(juce::Point<float> pos) const
    {
        return { xToTimeSamples(juce::jlimit(0.f, float(getWidth()), pos.x)), yToValue(pos.y),
                 isSwitch() ? AutomationCurveType::Hold : AutomationCurveType::Linear, 0.f };
    }

    void updatePencil(const juce::MouseEvent& e)
    {
        auto next = pencilPoint(e.position);
        if (pen_.brushMode() || std::abs(e.position.x - e.mouseDownPosition.x) >= 1.5f || pen_.isStroke())
            next.timeSamples = snapPencil(next.timeSamples);
        if (!canBulkEditCurve())
        {
            // A region owns the curve. Never replace unrelated region data.
            pen_.feed(e.position.x, e.position.y, 320, next);
            return;
        }
        pen_.update(e, next);
    }

    // Toolbar history also needs to refresh the PPQ mirror after undo/redo.
    void finishPencilEdit(const juce::ValueTree& before, const juce::String& description)
    {
        const auto* lane = helper_.findLane(trackId_, parameterId_);
        if (!lane || !before.isValid()) return;
        const auto after = lane->getState();
        if (before.isEquivalentTo(after)) return;
        struct LaneEdit final : MovePointAction
        {
            using MovePointAction::MovePointAction;
            juce::Component::SafePointer<AutomationLaneComponent> editor;
            void refresh()
            {
                if (!editor) return;
                editor->syncApexLaneFromCoreLane();
                editor->invalidateCurvePath();
                editor->repaint();
            }
            void undo() override { MovePointAction::undo(); refresh(); }
            void redo() override { MovePointAction::redo(); refresh(); }
        };
        auto action = std::make_unique<LaneEdit>(helper_, trackId_, parameterId_, before, after, description);
        action->editor = this;
        undoManager_.doAction(std::move(action));
    }

    void commitPencil()
    {
        if (!isDrawingEnabled() || pen_.points().empty()) return;
        auto* lane = &helper_.getOrCreateLane(trackId_, parameterId_);
        const auto before = lane->getState();
        if (pen_.isStroke())
        {
            if (!canBulkEditCurve()) return;
            if (pencilSnap_)
            {
                auto snapped = pen_.points();
                for (auto& dot : snapped) dot.timeSamples = snapPencil(dot.timeSamples);
                if (!AutomationFreehandStrokeCore::commit(*lane, snapped)) return;
            }
            else if (!AutomationFreehandStrokeCore::commit(*lane, pen_.points())) return;
        }
        else
        {
            const auto& p = pen_.points().back();
            helper_.addOrReplacePoint(trackId_, parameterId_, p.timeSamples, p.value);
            if (isSwitch())
                for (auto& dot : lane->points)
                    if (dot.timeSamples == p.timeSamples) dot.curveToNext = AutomationCurveType::Hold;
        }
        finishPencilEdit(before, pen_.isStroke() ? "Draw Automation" : "Add Point");
        invalidateCurvePath();
    }

    void showPencilTools()
    {
        using P = AutomationPencilGesture;
        juce::PopupMenu menu;
        menu.addSectionHeader("Apple Pencil");
        menu.addItem(P::chooseAuto, "Auto", true, pen_.modeLabel().isEmpty());
        menu.addItem(P::choosePoint, "Point", true, pen_.pointMode());
        menu.addItem(P::chooseBrush, "Brush", canBulkEditCurve(), pen_.brushMode());
        menu.addItem(P::toggleCurve, "Curve", !isSwitch(), pen_.curveMode());
        menu.addItem(P::toggleEraser, "Erase", true, pen_.eraseMode());
        const juce::Component::SafePointer<AutomationLaneComponent> safe(this);
        UI::showApexMenu(menu, juce::PopupMenu::Options().withTargetComponent(this),
            [safe](int result) { if (safe && result) safe->handleCommandMessage(result); });
    }

    juce::String pencilReadout(float v) const
    {
        if (isSwitch()) return v >= .5f ? "On" : "Off";
        if (parameterId_ == AutomationLaneCore::trackVolumeParameterId)
            return juce::Decibels::toString(juce::Decibels::gainToDecibels(v), 1);
        if (parameterId_ == AutomationLaneCore::trackPanParameterId)
            return std::abs(v) < .005f ? "C" : juce::String(juce::roundToInt(100.f * std::abs(v))) + (v < 0 ? "% L" : "% R");
        if (parameterId_.startsWith("plugin.") || parameterId_.startsWith("instrument."))
            return juce::String(v * 100.f, 1) + "%";
        return juce::String(v, 3);
    }

    void drawPencilOverlay(juce::Graphics& g, const AutomationLaneCore* lane) const
    {
        if (tensionDragActive_ || !lane || !lane->isEnabled()) return;
        std::optional<AutomationPoint> active;
        if (pen_.active())
        {
            active = pen_.points().back();
            juce::Path path;
            auto last = screenPoint(pen_.points().front());
            path.startNewSubPath(last);
            for (size_t i = 1; i < pen_.points().size(); ++i)
            {
                const auto pt = screenPoint(pen_.points()[i]);
                if (isSwitch()) path.lineTo(pt.x, last.y);
                path.lineTo(pt);
                last = pt;
            }
            g.setColour(juce::Colour(0xffffdc56));
            g.strokePath(path, juce::PathStrokeType(2.f));
        }
        else if (ownsPencilEdit() && pointDragActive_ && selectedPointIndex_ >= 0
                 && size_t(selectedPointIndex_) < lane->points.size())
            active = lane->points[size_t(selectedPointIndex_)];
        else if (pencilHover_) active = pencilPoint(*pencilHover_);
        const auto mode = pen_.modeLabel();
        if (!active && mode.isEmpty()) return;
        auto area = getLocalBounds();
        if (auto* vp = findParentComponentOfClass<juce::Viewport>())
            area = area.getIntersection(getLocalArea(vp, vp->getLocalBounds()));
        const auto ink = pen_.eraseMode() ? juce::Colour(0xffff7794) : juce::Colour(0xffffdc56);
        if (!active)
        {
            g.setColour(ink);
            g.setFont(11.f);
            g.drawText(mode, area.reduced(5, 1), juce::Justification::topRight);
            return;
        }
        const auto pos = screenPoint(*active);
        g.setColour(ink.withAlpha(.55f));
        g.drawVerticalLine(juce::roundToInt(pos.x), 0.f, float(getHeight()));
        g.setColour(ink);
        g.drawEllipse(pos.x - 7.f, pos.y - 7.f, 14.f, 14.f, 1.5f);
        if (area.getWidth() < 100 || area.getHeight() < 24) return;
        const auto text = (mode.isEmpty() ? juce::String() : mode + "  ") + pencilReadout(active->value);
        auto label = juce::Rectangle<int>(mode.isEmpty() ? 78 : 108, 20)
            .withCentre(pos.toInt().translated(0, pos.y - area.getY() > 30 ? -22 : 22))
            .constrainedWithin(area.reduced(2));
        g.setColour(juce::Colour(0xf3091221));
        g.fillRoundedRectangle(label.toFloat(), 4.f);
        g.setColour(ink);
        g.setFont(12.f);
        g.drawFittedText(text, label, juce::Justification::centred, 1);
    }

    void appendFreehandPoint(const juce::MouseEvent& e)
    {
        AutomationPoint point;
        point.timeSamples = xToTimeSamples((float)e.x);
        point.value = yToValue((float)e.y);
        point.curveToNext = AutomationCurveType::Linear;
        point.tensionToNext = 0.0f;

        if (!freehandStroke_.empty()
            && freehandStroke_.back().timeSamples == point.timeSamples)
            freehandStroke_.back() = point;
        else if (freehandStroke_.size() < AutomationFreehandStrokeCore::maxStrokePoints)
            freehandStroke_.push_back(point);
        else
            freehandStroke_.back() = point; // always retain newest endpoint
    }

    int nearestPoint(const juce::MouseEvent& e, const AutomationLaneCore& lane) const
    {
        const auto bounds = getLocalBounds().toFloat();
        AutomationPointHit hit(e.position.x, e.position.y, ApexPointerPolicy::shouldKineticPan(e));
        for (size_t i = 0; i < lane.points.size(); ++i)
        {
            const auto& p = lane.points[i];
            hit.consider((int)i, timeSamplesToX(p.timeSamples, bounds), valueToY(p.value, bounds));
        }
        return hit.nearest;
    }

    int nearestEditTarget(const juce::MouseEvent& e, const AutomationLaneCore& lane) const
    {
        const bool finger = e.source.isTouch();
        AutomationPointHit hit(e.position.x, e.position.y, finger);
        const int node = nearestPoint(e, lane);
        if (node >= 0)
        {
            const auto p = screenPoint(lane.points[(size_t)node]);
            hit.consider(node * 2, p.x, p.y);
        }
        const float radius = finger ? 20.f : 8.f;
        visitHandles(lane, e.position.x - radius, e.position.x + radius,
            [&](size_t i, juce::Point<float> p, float)
            {
                hit.consider((int)i * 2 + 1, p.x, p.y);
            });
        return hit.nearest;
    }

    bool isClickOnSegment(const juce::MouseEvent& e,
                         const AutomationPoint& a,
                         const AutomationPoint& b)
    {
        return isSegmentAt((float)e.x, (float)e.y, a, b);
    }

    bool isSegmentAt(float clickX, float clickY,
                     const AutomationPoint& a,
                     const AutomationPoint& b)
    {
        auto bounds = getLocalBounds().toFloat();

        // Sample curve at regular intervals
        const int samples = 50;
        float clickRadius = 3.0f;

        for (int i = 0; i <= samples; ++i)
        {
            float t = (float)i / (float)samples;

            // Evaluate curve position
            float shapedT = AutomationCurveEvalCore::shapePosition(
                t, a.curveToNext, a.tensionToNext);

            float curveTime = a.timeSamples + (b.timeSamples - a.timeSamples) * t;
            float curveValue = a.value + (b.value - a.value) * shapedT;

            float x = bounds.getX() + (float)curveTime / samplesPerPixel_;
            float y = valueToY(curveValue, bounds);

            if (std::abs(clickX - x) < clickRadius && std::abs(clickY - y) < clickRadius)
                return true;
        }
        return false;
    }

    const AutomationPoint* editedSegment() const
    {
        const auto* lane = helper_.findLane(trackId_, parameterId_);
        if (!lane || tensionDragSegmentIndex_ + 1 >= lane->points.size()) return nullptr;
        const auto* point = &lane->points[tensionDragSegmentIndex_];
        return point->timeSamples == tensionLeftTime_ && point[1].timeSamples == tensionRightTime_
            && point->curveToNext == tensionDrag_.curve ? point : nullptr;
    }

    void startTensionDrag(size_t i, const juce::MouseEvent& e)
    {
        const auto* lane = helper_.findLane(trackId_, parameterId_);
        if (!lane || i + 1 >= lane->points.size()) return;
        const auto& a = lane->points[i];
        const auto& b = lane->points[i + 1];
        selectedPointIndex_ = -1;
        if (pen_.supportsHold(e)) editHold_.begin(e, pen_.holdMs, pen_.holdRadius);
        if (pencilOwner_ && pen_.curveMode()) pencilCurveBefore_ = lane->getState();
        tensionDragActive_ = true;
        tensionDragSegmentIndex_ = i;
        tensionLeftTime_ = a.timeSamples;
        tensionRightTime_ = b.timeSamples;
        tensionDrag_ = { e.position, screenPoint(b) - screenPoint(a), a.tensionToNext, a.curveToNext };
        repaint();
    }

    void dragTension(const juce::MouseEvent& e)
    {
        const auto* point = editedSegment();
        if (!point || !isDrawingEnabled()) return;
        const auto value = tensionDrag_.update(e.position, pen_.supportsHold(e), e.mods.isShiftDown());
        if (pencilCurveBefore_.isValid() && tensionDrag_.active)
        {
            const auto shape = tensionDrag_.horizontal ? AutomationCurveType::DoubleCurve : AutomationCurveType::Linear;
            if (point->curveToNext != shape)
            {
                helper_.setSegmentCurveType(trackId_, parameterId_, (int)tensionDragSegmentIndex_, shape);
                tensionDrag_.curve = shape;
            }
        }
        else if (value == point->tensionToNext) return;
        helper_.setSegmentTension(trackId_, parameterId_, (int)tensionDragSegmentIndex_, value);
        syncApexLaneFromCoreLane();
        invalidateCurvePath();
        repaint();
    }

    void startPointDrag(size_t pointIndex, const juce::MouseEvent& e)
    {
        auto* lane = helper_.findLane(trackId_, parameterId_);
        if (lane == nullptr || pointIndex >= lane->points.size())
            return;

        if (pen_.supportsHold(e)) editHold_.begin(e, pen_.holdMs, pen_.holdRadius);
        pointDragActive_ = true;
        selectedPointIndex_ = (int)pointIndex;
        pointDragMinTime_ = pointIndex > 0 ? lane->points[pointIndex - 1].timeSamples + 1 : 0;
        pointDragMaxTime_ = pointIndex + 1 < lane->points.size()
            ? lane->points[pointIndex + 1].timeSamples - 1
            : std::numeric_limits<int64_t>::max();

        // Save original position for undo
        pointDragOldTime_ = lane->points[pointIndex].timeSamples;
        pointDragOldValue_ = lane->points[pointIndex].value;

        // Capture the complete lane state — the MovePointAction undo payload.
        pointDragBeforeState_ = lane->getState();

        DBG("[AUTO-RECOVERY] lane mouseDrag mode=point begin x=" << e.x << " y=" << e.y);
    }

    void dragSelectedPoint(const juce::MouseEvent& e)
    {
        if (selectedPointIndex_ < 0)
            return;

        const auto delta = e.position - e.mouseDownPosition;
        if (!pointMoved_ && !pen_.startsPointDrag(e))
            return;
        const auto* lane = helper_.findLane(trackId_, parameterId_);
        if (!lane || selectedPointIndex_ >= (int)lane->points.size()) return;
        const auto& p = lane->points[(size_t)selectedPointIndex_];
        const auto bounds = getLocalBounds().toFloat();
        auto requested = pointDragOldTime_ + (int64_t)std::llround(delta.x * samplesPerPixel_);
        if (pencilOwner_)
            requested = std::abs(delta.x) < 1.5f ? pointDragOldTime_ : snapPencil(requested);
        const auto time = juce::jlimit(pointDragMinTime_, pointDragMaxTime_, requested);
        const auto value = yToValue(valueToY(pointDragOldValue_, bounds) + delta.y);
        if (time == p.timeSamples && value == p.value) return;
        pointMoved_ = true;

        helper_.movePoint(trackId_, parameterId_, selectedPointIndex_, time, value);
        syncApexLaneFromCoreLane();
        DBG("[AUTO-RECOVERY] lane mouseDrag mode=point");
        DBG("[AUTO-RECOVERY] dragPoint target=" << parameterId_
            << " point=" << selectedPointIndex_
            << " time=" << (juce::int64)time
            << " value=" << value);

        invalidateCurvePath();
        repaint();
    }

    void deleteSelectedPoint()
    {
        if (selectedPointIndex_ < 0)
            return;

        auto* lane = helper_.findLane(trackId_, parameterId_);
        if (lane && selectedPointIndex_ < (int)lane->points.size())
        {
            // Push undo action before deleting
            auto action = std::make_unique<DeletePointAction>(
                helper_, trackId_, parameterId_, selectedPointIndex_,
                lane->points[(size_t)selectedPointIndex_]);

            undoManager_.doAction(std::move(action));
        }

        syncApexLaneFromCoreLane();
        selectedPointIndex_ = -1;
        invalidateCurvePath();
        repaint();
    }

    void showPointContextMenu(const juce::MouseEvent& e, size_t pointIndex)
    {
        juce::PopupMenu menu;

        // Delete
        menu.addItem("Delete Point", [this, pointIndex]() {
            auto* lane = helper_.findLane(trackId_, parameterId_);
            if (lane && pointIndex < lane->points.size())
            {
                // Create undo action with saved point
                auto action = std::make_unique<DeletePointAction>(
                    helper_, trackId_, parameterId_, (int)pointIndex,
                    lane->points[pointIndex]);

                undoManager_.doAction(std::move(action));
                syncApexLaneFromCoreLane();
                selectedPointIndex_ = -1;
                invalidateCurvePath();
                repaint();
            }
        });

        menu.addSeparator();

        // Copy/Paste values
        menu.addItem("Copy Value", [this, pointIndex]() {
            helper_.copyPointValue(trackId_, parameterId_, (int)pointIndex);
        });

        if (helper_.canPastePointValue())
        {
            menu.addItem("Paste Value", [this, pointIndex]() {
                auto* lane = helper_.findLane(trackId_, parameterId_);
                if (lane && pointIndex < lane->points.size())
                {
                    float oldValue = lane->points[pointIndex].value;
                    float newValue = 0.0f;

                    // Get the copied value
                    helper_.pastePointValue(trackId_, parameterId_, (int)pointIndex);

                    // Get new value
                    if (auto* updatedLane = helper_.findLane(trackId_, parameterId_))
                    {
                        if (pointIndex < updatedLane->points.size())
                            newValue = updatedLane->points[pointIndex].value;
                    }

                    // Create undo action (need to reverse the paste first)
                    helper_.setPointExactValue(trackId_, parameterId_, (int)pointIndex, oldValue);

                    auto action = std::make_unique<PastePointValueAction>(
                        helper_, trackId_, parameterId_, (int)pointIndex,
                        newValue, oldValue);

                    undoManager_.doAction(std::move(action));
                    syncApexLaneFromCoreLane();
                    invalidateCurvePath();
                    repaint();
                }
            });
        }

        menu.addItem("Reset Value", [this, pointIndex]() {
            if (helper_.resetPointValue(trackId_, parameterId_, (int)pointIndex))
            {
                syncApexLaneFromCoreLane();
                invalidateCurvePath();
                repaint();
            }
        });

        auto addSegmentActions = [this, &menu](int segmentIndex, const juce::String& label)
        {
            auto* lane = helper_.findLane(trackId_, parameterId_);
            if (lane == nullptr || segmentIndex < 0 || segmentIndex + 1 >= (int)lane->points.size())
                return;

            menu.addSeparator();

            juce::PopupMenu curveMenu;
            auto allCurveTypes = getAllCurveTypes();
            for (auto type : allCurveTypes)
            {
                curveMenu.addItem(getCurveTypeName(type), [this, segmentIndex, type]() {
                    auto* editableLane = helper_.findLane(trackId_, parameterId_);
                    if (editableLane && segmentIndex < (int)editableLane->points.size())
                    {
                        AutomationCurveType oldType = editableLane->points[(size_t)segmentIndex].curveToNext;
                        auto action = std::make_unique<SetCurveTypeAction>(
                            helper_, trackId_, parameterId_, segmentIndex,
                            type, oldType);

                        undoManager_.doAction(std::move(action));
                    syncApexLaneFromCoreLane();
                        invalidateCurvePath();
                        repaint();
                    }
                });
            }

            menu.addSubMenu(label + " Curve Type", curveMenu);

            menu.addItem("Copy " + label + " Shape", [this, segmentIndex]() {
                helper_.copySegmentShape(trackId_, parameterId_, segmentIndex);
            });

            if (helper_.canPasteSegmentShape())
            {
                menu.addItem("Paste " + label + " Shape", [this, segmentIndex]() {
                    if (helper_.pasteSegmentShape(trackId_, parameterId_, segmentIndex, false))
                    {
                        invalidateCurvePath();
                        repaint();
                    }
                });

                menu.addItem("Paste " + label + " Shape + Values", [this, segmentIndex]() {
                    if (helper_.pasteSegmentShape(trackId_, parameterId_, segmentIndex, true))
                    {
                        invalidateCurvePath();
                        repaint();
                    }
                });
            }

            menu.addItem("Reset " + label + " Tension", [this, segmentIndex]() {
                auto* editableLane = helper_.findLane(trackId_, parameterId_);
                if (editableLane && segmentIndex < (int)editableLane->points.size())
                {
                    float oldTension = editableLane->points[(size_t)segmentIndex].tensionToNext;
                    auto action = std::make_unique<ResetTensionAction>(
                        helper_, trackId_, parameterId_, segmentIndex, oldTension);

                    undoManager_.doAction(std::move(action));
                syncApexLaneFromCoreLane();
                    invalidateCurvePath();
                    repaint();
                }
            });
        };

        addSegmentActions((int)pointIndex - 1, "Previous Segment");
        addSegmentActions((int)pointIndex, "Next Segment");

        // Show menu
        ::DAW::UI::showApexMenu(menu,
            juce::PopupMenu::Options()
                .withDeletionCheck(*this)
                .withTargetComponent(this)
                .withTargetScreenArea(juce::Rectangle<int>::leftTopRightBottom(
                    e.getScreenX(), e.getScreenY(), e.getScreenX() + 1, e.getScreenY() + 1)),
            nullptr);
    }

    void showSegmentContextMenu(const juce::MouseEvent& e, size_t segmentIndex)
    {
        juce::PopupMenu menu;

        // Add Point
        menu.addItem("Add Point Here", [this, e, segmentIndex]() {
            insertPointAtClickLocation(e);
        });

        menu.addSeparator();

        menu.addItem("Add Point Keeping Level", [this, e]() {
            const auto timeSamples = xToTimeSamples((float)e.x);
            const auto index = helper_.insertPointPreservingLevel(trackId_, parameterId_, timeSamples);
            syncApexLaneFromCoreLane();
            selectedPointIndex_ = index;
            DBG("[AUTO-RECOVERY] insertPoint target=" << parameterId_
                << " time=" << (juce::int64)timeSamples
                << " value=preserve");
            invalidateCurvePath();
            repaint();
        });

        menu.addSeparator();

        // Curve type submenu
        juce::PopupMenu curveMenu;
        auto allCurveTypes = getAllCurveTypes();

        for (size_t i = 0; i < allCurveTypes.size(); ++i)
        {
            auto type = allCurveTypes[i];
            juce::String typeName = getCurveTypeName(type);

            curveMenu.addItem(typeName, [this, segmentIndex, type]() {
                auto* lane = helper_.findLane(trackId_, parameterId_);
                if (lane && segmentIndex < lane->points.size())
                {
                    // Get old type
                    AutomationCurveType oldType = lane->points[segmentIndex].curveToNext;

                    // Create undo action
                    auto action = std::make_unique<SetCurveTypeAction>(
                        helper_, trackId_, parameterId_, (int)segmentIndex,
                        type, oldType);

                    undoManager_.doAction(std::move(action));
                    syncApexLaneFromCoreLane();
                    invalidateCurvePath();
                    repaint();
                }
            });
        }
        menu.addSubMenu("Set Curve Type", curveMenu);

        menu.addSeparator();

        // Tension reset
        menu.addItem("Reset Tension", [this, segmentIndex]() {
            auto* lane = helper_.findLane(trackId_, parameterId_);
            if (lane && segmentIndex < lane->points.size())
            {
                float oldTension = lane->points[segmentIndex].tensionToNext;

                // Create undo action
                auto action = std::make_unique<ResetTensionAction>(
                    helper_, trackId_, parameterId_, (int)segmentIndex, oldTension);

                undoManager_.doAction(std::move(action));
                syncApexLaneFromCoreLane();
                invalidateCurvePath();
                repaint();
            }
        });

        // Show menu
        ::DAW::UI::showApexMenu(menu,
            juce::PopupMenu::Options()
                .withTargetComponent(this)
                .withTargetScreenArea(juce::Rectangle<int>::leftTopRightBottom(
                    e.getScreenX(), e.getScreenY(), e.getScreenX() + 1, e.getScreenY() + 1)),
            nullptr);
    }

    void showEmptyContextMenu(const juce::MouseEvent& e)
    {
        juce::PopupMenu menu;
        menu.addItem("Add Point", [this, e]() { insertPointAtClickLocation(e); });
        if (isDrawingEnabled() && canBulkEditCurve())
            menu.addItem("Freehand Pencil - Next Drag", [this]()
            {
                freehandArmed_ = true;
                setMouseCursor(juce::MouseCursor::CrosshairCursor);
            });
        menu.addItem("Add Point Keeping Level", [this, e]() {
            const auto timeSamples = xToTimeSamples((float)e.x);
            selectedPointIndex_ = helper_.insertPointPreservingLevel(trackId_, parameterId_, timeSamples);
            syncApexLaneFromCoreLane();

            // Push undo action for the inserted point
            if (selectedPointIndex_ >= 0)
            {
                if (auto* lane = helper_.findLane(trackId_, parameterId_))
                {
                    if (selectedPointIndex_ < (int)lane->points.size())
                    {
                        const auto& pt = lane->points[(size_t)selectedPointIndex_];
                        auto action = std::make_unique<InsertPointAction>(
                            helper_, trackId_, parameterId_, pt);
                        undoManager_.doAction(std::move(action));
                    }
                }
            }

            DBG("[AUTO-RECOVERY] insertPoint target=" << parameterId_
                << " time=" << (juce::int64)timeSamples
                << " value=preserve");
            invalidateCurvePath();
            repaint();
        });

        // Explicit full-lane edit, distinct from point/segment clipboards.
        // A snapshot publish reapplies clip-owned regions; never offer a bulk
        // edit that would be silently reverted or partially masked in DSP.
        if (!canBulkEditCurve())
            menu.addSectionHeader("Bulk edits unavailable: Automation Clip owns this lane");

        // Only an exact parameter match can paste: pan/volume/foreign VST3
        // ranges must never be silently reinterpreted.
        menu.addSeparator();
        if (auto* sourceLane = helper_.findLane(trackId_, parameterId_);
            sourceLane != nullptr && !sourceLane->points.empty())
        {
            menu.addItem("Copy Entire Curve", [this]()
            {
                if (auto* lane = helper_.findLane(trackId_, parameterId_))
                    AutomationLaneCurveClipboardCore::shared().copyFrom(*lane, sampleRate_, tempoBpm_);
            });
        }

        if (isDrawingEnabled() && canBulkEditCurve()
            && AutomationLaneCurveClipboardCore::shared().hasCurveFor(parameterId_))
        {
            menu.addItem("Replace Entire Curve (Undoable)", [this]()
            {
                // findLane() intentionally exposes a const view. Edits must
                // use the message-thread mutable getOrCreateLane() API.
                auto& lane = helper_.getOrCreateLane(trackId_, parameterId_);
                if (!lane.isEnabled() || !canBulkEditCurve())
                    return;

                std::vector<AutomationPoint> pasted;
                if (!AutomationLaneCurveClipboardCore::shared()
                         .makePastedPoints(parameterId_, sampleRate_, tempoBpm_, pasted))
                    return;

                const auto before = lane.getState();
                lane.points = std::move(pasted);
                lane.sortAndResolveDuplicates();
                const auto after = lane.getState();

                // A single atomic history entry (rather than one per point).
                undoManager_.doAction(std::make_unique<MovePointAction>(
                    helper_, trackId_, parameterId_, before, after));
                syncApexLaneFromCoreLane();
                helper_.publishSnapshot();
                selectedPointIndex_ = -1;
                invalidateCurvePath();
                repaint();
            });
        }

        // Producer-friendly one-click musical modulation patterns. Generate
        // OFFLINE points once; playback consumes normal APEX lane snapshots.
        if (isDrawingEnabled() && canBulkEditCurve()
            && AutomationMusicalLfoCore::supports(parameterId_))
        {
            juce::PopupMenu lfoMenu;
            const auto addLfoItem = [this, &lfoMenu](const juce::String& name,
                                                    AutomationMusicalLfoCore::Shape shape)
            {
                lfoMenu.addItem(name, [this, shape]()
                {
                    std::vector<AutomationPoint> generated;
                    if (!AutomationMusicalLfoCore::generate(parameterId_, shape,
                            sampleRate_, tempoBpm_, generated))
                        return;

                    auto& lane = helper_.getOrCreateLane(trackId_, parameterId_);
                    if (!lane.isEnabled() || !canBulkEditCurve())
                        return;

                    const auto before = lane.getState();
                    lane.points = std::move(generated);
                    lane.sortAndResolveDuplicates();
                    const auto after = lane.getState();

                    undoManager_.doAction(std::make_unique<MovePointAction>(
                        helper_, trackId_, parameterId_, before, after));
                    syncApexLaneFromCoreLane();
                    helper_.publishSnapshot();
                    selectedPointIndex_ = -1;
                    invalidateCurvePath();
                    repaint();
                });
            };

            addLfoItem("Sine · 1 bar", AutomationMusicalLfoCore::Shape::Sine);
            addLfoItem("Triangle · 1 bar", AutomationMusicalLfoCore::Shape::Triangle);
            addLfoItem("Square · 1 bar", AutomationMusicalLfoCore::Shape::Square);
            addLfoItem("Saw · 1 bar", AutomationMusicalLfoCore::Shape::Saw);
            menu.addSubMenu("Generate 1-Bar LFO Curve (Undoable)", lfoMenu);
        }

        if (isDrawingEnabled() && canBulkEditCurve()
            && AutomationCurveTransformCore::supports(parameterId_))
        {
            juce::PopupMenu transformations;
            const auto addTransform = [this, &transformations](
                const juce::String& label, AutomationCurveTransformCore::Operation op)
            {
                transformations.addItem(label, [this, op]()
                {
                    auto& lane = helper_.getOrCreateLane(trackId_, parameterId_);
                    if (!lane.isEnabled() || lane.points.empty() || !canBulkEditCurve())
                        return;

                    std::vector<AutomationPoint> transformed;
                    if (!AutomationCurveTransformCore::transform(parameterId_, op, lane.points,
                            sampleRate_, tempoBpm_, transformed))
                        return;

                    const auto before = lane.getState();
                    lane.points = std::move(transformed);
                    lane.sortAndResolveDuplicates();
                    undoManager_.doAction(std::make_unique<MovePointAction>(
                        helper_, trackId_, parameterId_, before, lane.getState(), "Add Point"));
                    syncApexLaneFromCoreLane();
                    helper_.publishSnapshot();
                    selectedPointIndex_ = -1;
                    invalidateCurvePath();
                    repaint();
                });
            };
            addTransform("Invert Values", AutomationCurveTransformCore::Operation::InvertValues);
            addTransform("Compress Levels 50%", AutomationCurveTransformCore::Operation::CompressHalf);
            addTransform("Expand Levels 200%", AutomationCurveTransformCore::Operation::ExpandDouble);
            addTransform("Shift Right 1 Beat", AutomationCurveTransformCore::Operation::ShiftRightBeat);
            menu.addSubMenu("Transform Entire Curve (Undoable)", transformations);
        }

        // Creative A/B blend against the copied whole-curve snapshot. This
        // is OFFLINE point generation, not signal-rate or VST3 parameter DSP.
        if (isDrawingEnabled() && canBulkEditCurve()
            && AutomationLaneCurveClipboardCore::shared().hasCurveFor(parameterId_))
        {
            menu.addItem("Morph 50% Toward Copied Curve (Undoable)", [this]()
            {
                std::vector<AutomationPoint> target;
                if (!AutomationLaneCurveClipboardCore::shared()
                         .makePastedPoints(parameterId_, sampleRate_, tempoBpm_, target))
                    return;

                auto& lane = helper_.getOrCreateLane(trackId_, parameterId_);
                if (!lane.isEnabled() || lane.points.empty() || !canBulkEditCurve())
                    return;

                std::vector<AutomationPoint> blended;
                if (!AutomationCurveMorphCore::blend(
                        parameterId_, lane.points, target, 0.5f, blended))
                    return;

                const auto before = lane.getState();
                lane.points = std::move(blended);
                lane.sortAndResolveDuplicates();
                undoManager_.doAction(std::make_unique<MovePointAction>(
                    helper_, trackId_, parameterId_, before, lane.getState(), "Add Point"));
                syncApexLaneFromCoreLane();
                helper_.publishSnapshot();
                selectedPointIndex_ = -1;
                invalidateCurvePath();
                repaint();
            });
        }

        // Deliberate grouped edit: only pre-selected, existing native lanes.
        // The Arrangement owner decides the exact set of selected tracks.
        if (isDrawingEnabled() && groupedCurveCallback_
            && (parameterId_ == AutomationLaneCore::trackVolumeParameterId
                || parameterId_ == AutomationLaneCore::trackPanParameterId))
        {
            juce::Component::SafePointer<AutomationLaneComponent> safeLane(this);
            menu.addItem("Copy This Curve to Selected Clip Tracks (Undoable)", [safeLane]()
            {
                auto* lane = safeLane.getComponent();
                if (lane == nullptr || !lane->groupedCurveCallback_
                    || !lane->isDrawingEnabled())
                    return;

                const auto* source = lane->helper_.findLane(
                    lane->trackId_, lane->parameterId_);
                if (source != nullptr && source->isEnabled()
                    && !source->points.empty()
                    && lane->groupedCurveCallback_(
                        lane->trackId_, lane->parameterId_, source->points))
                {
                    lane->invalidateCurvePath();
                    lane->repaint();
                }
            });
        }

        // Deliberately explicit destructive macro operation: map the shape
        // of THIS native curve to the existing Volume + PAN lanes of every
        // selected track. Never silently create plugin instances or lanes.
        if (isDrawingEnabled() && nativeMacroCallback_
            && (parameterId_ == AutomationLaneCore::trackVolumeParameterId
                || parameterId_ == AutomationLaneCore::trackPanParameterId))
        {
            juce::Component::SafePointer<AutomationLaneComponent> safeLane(this);
            menu.addItem(
                "Macro: Replace Selected Tracks' Volume + PAN Curves (Undoable)",
                [safeLane]()
                {
                    auto* lane = safeLane.getComponent();
                    if (lane == nullptr || !lane->nativeMacroCallback_
                        || !lane->isDrawingEnabled()
                        || !lane->canBulkEditCurve())
                        return;

                    const auto* source = lane->helper_.findLane(
                        lane->trackId_, lane->parameterId_);
                    if (source != nullptr && source->isEnabled()
                        && !source->points.empty()
                        && lane->nativeMacroCallback_(
                            lane->trackId_, lane->parameterId_, source->points))
                    {
                        lane->invalidateCurvePath();
                        lane->repaint();
                    }
                });
        }

        if (isDrawingEnabled() && canBulkEditCurve() && vst3MacroCallback_
            && (parameterId_ == AutomationLaneCore::trackVolumeParameterId
                || parameterId_ == AutomationLaneCore::trackPanParameterId))
        {
            juce::Component::SafePointer<AutomationLaneComponent> safeLane(this);
            if (vst3MacroTargetCallback_)
            {
                menu.addItem("Macro: Add Last-Touched VST3 to Target Bank",
                    [safeLane]()
                    {
                        if (auto* lane = safeLane.getComponent())
                            if (lane->vst3MacroTargetCallback_)
                                lane->vst3MacroTargetCallback_(
                                    Vst3MacroTargetAction::AddLastTouched);
                    });
                menu.addItem("Macro: Clear VST3 Target Bank",
                    [safeLane]()
                    {
                        if (auto* lane = safeLane.getComponent())
                            if (lane->vst3MacroTargetCallback_)
                                lane->vst3MacroTargetCallback_(
                                    Vst3MacroTargetAction::Clear);
                    });
            }
            menu.addItem("Macro: Replace VST3 Target Bank / Last-Touched (Undoable)",
                [safeLane]()
                {
                    auto* lane = safeLane.getComponent();
                    if (lane == nullptr || !lane->vst3MacroCallback_
                        || !lane->isDrawingEnabled() || !lane->canBulkEditCurve())
                        return;
                    const auto* source = lane->helper_.findLane(
                        lane->trackId_, lane->parameterId_);
                    if (source != nullptr && source->isEnabled()
                        && !source->points.empty()
                        && lane->vst3MacroCallback_(
                            lane->trackId_, lane->parameterId_, source->points))
                    {
                        lane->invalidateCurvePath();
                        lane->repaint();
                    }
                });
        }

        // Visible, producer-facing multi-track A/B: only explicitly selected
        // audio clips are permitted to define participating track IDs.
        // The owner rejects stale selections and mismatched A/B target sets.
        if (isDrawingEnabled() && selectedSnapshotCallback_
            && (parameterId_ == AutomationLaneCore::trackVolumeParameterId
                || parameterId_ == AutomationLaneCore::trackPanParameterId))
        {
            juce::PopupMenu snapshots;
            juce::Component::SafePointer<AutomationLaneComponent> safeLane(this);
            const auto action = [safeLane](SelectedSnapshotAction what)
            {
                if (auto* lane = safeLane.getComponent())
                    if (lane->selectedSnapshotCallback_)
                        lane->selectedSnapshotCallback_(
                            lane->trackId_, lane->parameterId_, what);
            };
            snapshots.addItem("Capture A (selected tracks)", [action]()
            {
                action(SelectedSnapshotAction::CaptureA);
            });
            snapshots.addItem("Capture B (selected tracks)", [action]()
            {
                action(SelectedSnapshotAction::CaptureB);
            });
            snapshots.addSeparator();
            snapshots.addItem("Morph A/B 50% (Undoable)", [action]()
            {
                action(SelectedSnapshotAction::MorphHalf);
            });
            menu.addSubMenu("Multi-Track A/B · Session Memory", snapshots);
        }

        ::DAW::UI::showApexMenu(menu,
            juce::PopupMenu::Options()
                .withTargetComponent(this)
                .withTargetScreenArea(juce::Rectangle<int>::leftTopRightBottom(
                    e.getScreenX(), e.getScreenY(), e.getScreenX() + 1, e.getScreenY() + 1)),
            nullptr);
    }

    void insertPointAtClickLocation(const juce::MouseEvent& e)
    {
        if (!isDrawingEnabled())
        {
            DBG("[AUTO-RECOVERY] insertPoint blocked: lane disabled or record not armed");
            return;
        }

        const auto timeSamples = xToTimeSamples((float)e.x);
        const auto value = yToValue((float)e.y);

        auto& lane = helper_.getOrCreateLane(trackId_, parameterId_);
        const auto before = lane.getState();
        helper_.addOrReplacePoint(trackId_, parameterId_, timeSamples, value);
        const auto it = std::lower_bound(lane.points.begin(), lane.points.end(), timeSamples,
            [](const AutomationPoint& p, int64_t sample) { return p.timeSamples < sample; });
        selectedPointIndex_ = (int)(it - lane.points.begin());
        undoManager_.doAction(std::make_unique<MovePointAction>(
            helper_, trackId_, parameterId_, before, lane.getState(), "Add Point"));
        syncApexLaneFromCoreLane();

        DBG("[AUTO-RECOVERY] insertPoint target=" << parameterId_
            << " time=" << (juce::int64)timeSamples
            << " value=" << value);

        invalidateCurvePath();
        repaint();
    }

    void syncApexLaneFromCoreLane()
    {
        const auto key = apexKeyForParameter();
        if (key.isEmpty())
            return;

        auto* lane = helper_.findLane(trackId_, parameterId_);
        if (lane == nullptr)
            return;

        auto& registry = apex::automation::AutomationParameterKeyRegistry::getInstance();
        const auto id = registry.getOrCreateID(key);
        auto& apexStore = apex::automation::AutomationLaneStore::getInstance();

        apex::automation::AutomationLane::PointVector points;
        points.reserve(lane->points.size());
        // Convert core-lane sample positions to APEX PPQ beats using the real
        // engine sample rate and project tempo. The previous implementation
        // divided by (samplesPerPixel_ * zoomLevel_) — a zoom-dependent pixel
        // quantity, not seconds — and then hardcoded 2.0 beats/second (120 BPM).
        // At any other tempo the mirrored points landed at wrong PPQ positions,
        // so the APEX evaluator (default mode Read) wrote wrong values into the
        // mixer parameters (volume/mute/pan/solo), muting or silencing tracks
        // during playback after any lane edit.
        const double ppqPerSecond = tempoBpm_ / 60.0;
        for (const auto& point : lane->points)
        {
            const double timeSeconds = (double)point.timeSamples / juce::jmax(1.0, sampleRate_);
            points.push_back({
                juce::jmax(0.0, timeSeconds) * ppqPerSecond,
                normaliseForApex(parameterId_, point.value),
                toApexCurveType(point.curveToNext),
                juce::jlimit(-1.0f, 1.0f, point.tensionToNext), (int)point.curveToNext
            });
        }

        // Publish a new lane/map generation so a pinned DSP callback cannot
        // observe an in-place GUI edit halfway through its plugin chain.
        (void) apexStore.replaceOrCreateLanePoints(id, std::move(points));
    }

    juce::String apexKeyForParameter() const
    {
        using KR = apex::automation::AutomationParameterKeyRegistry;

        if (parameterId_.startsWith("track." + trackId_ + ".") || parameterId_.startsWith("plugin." + trackId_ + "."))
            return parameterId_;

        // Manual plugin automation lanes use the core/legacy parameter format:
        // plugin.<slot>.<pluginInstanceId>.<parameterId>.  Playback already
        // consumes this from AutomationManagerCore, and we mirror it to APEX
        // with a stable track-scoped bridge key so sequencer/APEX readers can
        // resolve it without needing the plugin display name.
        if (parameterId_.startsWith("plugin."))
            return "plugin." + trackId_ + ".core." + parameterId_;

        if (parameterId_ == AutomationLaneCore::trackVolumeParameterId)
            return KR::trackVolumeKey(trackId_);

        if (parameterId_ == AutomationLaneCore::trackPanParameterId)
            return KR::trackPanKey(trackId_);

        if (parameterId_ == "track.mute")
            return KR::trackMuteKey(trackId_);

        if (parameterId_ == "track.solo")
            return KR::trackSoloKey(trackId_);

        return {};
    }

    static float normaliseForApex(const juce::String& parameterId, float value) noexcept
    {
        if (parameterId == AutomationLaneCore::trackPanParameterId)
            return juce::jlimit(0.0f, 1.0f, (value + 1.0f) * 0.5f);

        if (parameterId == "track.mute" || parameterId == "track.solo")
            return value >= 0.5f ? 1.0f : 0.0f;

        return juce::jlimit(0.0f, 1.0f, value);
    }

    static apex::automation::CurveType toApexCurveType(AutomationCurveType type) noexcept
    {
        switch (type)
        {
            case AutomationCurveType::Hold:
            case AutomationCurveType::Stairs:
            case AutomationCurveType::Pulse:
                return apex::automation::CurveType::Hold;
            case AutomationCurveType::Smooth:
            case AutomationCurveType::Exponential:
            case AutomationCurveType::Logarithmic:
            case AutomationCurveType::SCurve:
            case AutomationCurveType::HalfSine:
            case AutomationCurveType::SmoothStairs:
            case AutomationCurveType::Wave:
            case AutomationCurveType::TapeBrake:
                return apex::automation::CurveType::Smooth;
            case AutomationCurveType::Linear:
            default:
                return apex::automation::CurveType::Linear;
        }
    }

    int64_t xToTimeSamples(float x) const noexcept
    {
        return juce::jmax<int64_t>(0, (int64_t)std::llround((double)juce::jmax(0.0f, x) * samplesPerPixel_));
    }

    float timeSamplesToX(int64_t timeSamples, juce::Rectangle<float> bounds) const noexcept
    {
        return bounds.getX() + (float)((double)timeSamples / juce::jmax(1.0, samplesPerPixel_));
    }

    float yToValue(float y) const noexcept
    {
        const auto bounds = pointValueBounds(getLocalBounds().toFloat());
        const auto normalised = juce::jlimit(0.0f, 1.0f, 1.0f - ((y - bounds.getY()) / juce::jmax(1.0f, bounds.getHeight())));

        if (isSwitch()) return normalised >= 0.5f ? 1.f : 0.f;
        if (parameterId_ == AutomationLaneCore::trackPanParameterId
            || (parameterId_.startsWith("clip.") && parameterId_.endsWith(AutomationLaneCore::clipPanSuffix)))
            return normalised * 2.0f - 1.0f;
        if (parameterId_.startsWith("clip.") && parameterId_.endsWith(AutomationLaneCore::clipGainSuffix))
            return normalised * 4.f;

        if (parameterId_.startsWith("clip.") && parameterId_.endsWith(AutomationLaneCore::clipPitchSuffix))
            return normalised * 72.0f - 36.0f;

        if (parameterId_.startsWith("clip.") && parameterId_.endsWith(AutomationLaneCore::clipStretchSuffix))
            return 0.1f + normalised * 3.9f;

        if (parameterId_ == AutomationLaneCore::trackTapeStopParameterId
            || (parameterId_.startsWith("clip.") && parameterId_.endsWith(AutomationLaneCore::clipTapeStopSuffix)))
            return 1.0f - normalised;

        if (parameterId_.startsWith("plugin.") || parameterId_.startsWith("instrument."))
            return normalised;

        return normalised * 2.0f;
    }

    float valueToNormalised(float value) const noexcept
    {
        if (isSwitch()) return value >= 0.5f ? 1.f : 0.f;
        if (parameterId_ == AutomationLaneCore::trackPanParameterId
            || (parameterId_.startsWith("clip.") && parameterId_.endsWith(AutomationLaneCore::clipPanSuffix)))
            return juce::jlimit(0.0f, 1.0f, (value + 1.0f) * 0.5f);
        if (parameterId_.startsWith("clip.") && parameterId_.endsWith(AutomationLaneCore::clipGainSuffix))
            return juce::jlimit(0.f, 1.f, value * 0.25f);

        if (parameterId_.startsWith("clip.") && parameterId_.endsWith(AutomationLaneCore::clipPitchSuffix))
            return juce::jlimit(0.0f, 1.0f, (value + 36.0f) / 72.0f);

        if (parameterId_.startsWith("clip.") && parameterId_.endsWith(AutomationLaneCore::clipStretchSuffix))
            return juce::jlimit(0.0f, 1.0f, (value - 0.1f) / 3.9f);

        if (parameterId_ == AutomationLaneCore::trackTapeStopParameterId
            || (parameterId_.startsWith("clip.") && parameterId_.endsWith(AutomationLaneCore::clipTapeStopSuffix)))
            return juce::jlimit(0.0f, 1.0f, 1.0f - value);

        if (parameterId_.startsWith("plugin.") || parameterId_.startsWith("instrument."))
            return juce::jlimit(0.0f, 1.0f, value);

        return juce::jlimit(0.0f, 1.0f, value * 0.5f);
    }

    float valueToY(float value, juce::Rectangle<float> bounds) const noexcept
    {
        bounds = pointValueBounds(bounds);
        return bounds.getBottom() - valueToNormalised(value) * bounds.getHeight();
    }

    static juce::Rectangle<float> pointValueBounds(juce::Rectangle<float> bounds)
    {
        return bounds.reduced(0.f, juce::jmin(7.f, bounds.getHeight() * 0.18f));
    }

    static std::vector<AutomationCurveType> getAllCurveTypes()
    {
        return {
            AutomationCurveType::Linear,
            AutomationCurveType::Smooth,
            AutomationCurveType::Hold,
            AutomationCurveType::SingleCurve,
            AutomationCurveType::SingleCurve2,
            AutomationCurveType::SingleCurve3,
            AutomationCurveType::DoubleCurve,
            AutomationCurveType::DoubleCurve2,
            AutomationCurveType::DoubleCurve3,
            AutomationCurveType::HalfSine,
            AutomationCurveType::Stairs,
            AutomationCurveType::SmoothStairs,
            AutomationCurveType::Wave,
            AutomationCurveType::Pulse
        };
    }

    static juce::String getCurveTypeName(AutomationCurveType type)
    {
        switch (type)
        {
            case AutomationCurveType::Linear: return "Linear";
            case AutomationCurveType::Smooth: return "Smooth";
            case AutomationCurveType::Hold: return "Hold";
            case AutomationCurveType::SingleCurve: return "Single Curve";
            case AutomationCurveType::SingleCurve2: return "Single Curve 2";
            case AutomationCurveType::SingleCurve3: return "Single Curve 3";
            case AutomationCurveType::DoubleCurve: return "Double Curve";
            case AutomationCurveType::DoubleCurve2: return "Double Curve 2";
            case AutomationCurveType::DoubleCurve3: return "Double Curve 3";
            case AutomationCurveType::HalfSine: return "Half Sine";
            case AutomationCurveType::Stairs: return "Stairs";
            case AutomationCurveType::SmoothStairs: return "Smooth Stairs";
            case AutomationCurveType::Wave: return "Wave";
            case AutomationCurveType::Pulse: return "Pulse";
            default: return "Unknown";
        }
    }
};

} // namespace DAW
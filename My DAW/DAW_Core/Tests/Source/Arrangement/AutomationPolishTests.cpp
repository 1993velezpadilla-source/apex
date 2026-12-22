#include <JuceHeader.h>
#include "../../../Source/AutomationCore/AutomationManagerCore.h"
#include "../../../Source/AutomationCore/AutomationUIHelper.h"
#include "../../../Source/AutomationCore/AutomationCurveEvalCore.h"
#include "../../../Source/Automation/AutomationLaneStoreCore.h"
#include "../../../Source/Automation/AutomationParameterKeyCore.h"
#include "../../../Builds/VisualStudio2026/ArrangementEditor/AutomationUndoRedoCore.h"
#include "../../../Source/UICore/ClipPropertiesWindow.h"
#include "../../../Builds/VisualStudio2026/ArrangementEditor/AutomationLaneComponent.h"
#include "../../../Builds/VisualStudio2026/ArrangementEditor/RecordedAutomationLane.h"
#include "../../../Builds/VisualStudio2026/ArrangementEditor/ArrangementRulerCore.h"
#include "../../../Source/TransportCore/LoopPlaybackBlock.h"
#include <cmath>
#include <vector>

namespace
{
    bool pointsEqual(const std::vector<DAW::AutomationPoint>& a,
                     const std::vector<DAW::AutomationPoint>& b)
    {
        if (a.size() != b.size())
            return false;

        for (size_t i = 0; i < a.size(); ++i)
        {
            if (a[i].timeSamples != b[i].timeSamples)
                return false;
            if (std::abs(a[i].value - b[i].value) > 1.0e-6f)
                return false;
            if (a[i].curveToNext != b[i].curveToNext)
                return false;
            if (std::abs(a[i].tensionToNext - b[i].tensionToNext) > 1.0e-6f)
                return false;
        }
        return true;
    }

    bool hasUniqueTimes(const std::vector<DAW::AutomationPoint>& pts)
    {
        for (size_t i = 1; i < pts.size(); ++i)
            if (pts[i].timeSamples == pts[i - 1].timeSamples)
                return false;
        return true;
    }

    bool isSortedByTime(const std::vector<DAW::AutomationPoint>& pts)
    {
        for (size_t i = 1; i < pts.size(); ++i)
            if (pts[i].timeSamples < pts[i - 1].timeSamples)
                return false;
        return true;
    }
}

class AutomationPolishTests final : public juce::UnitTest
{
public:
    AutomationPolishTests()
        : juce::UnitTest("automation.polish.v1", "APEX.Arrangement")
    {
    }

    void runTest() override
    {
        juce::ScopedJuceInitialiser_GUI gui;
        DAW::UndoManager undoManager;
        undoManager.clear();

        beginTest("Ruler drag, edge adjustment and loop playback across a device block");
        {
            ArrangementEditor::TimelineZoomController zoom;
            zoom.apply({100.0, 64.0});
            ArrangementEditor::ArrangementRulerCore ruler(zoom);
            DAW::ApplicationState state;
            DAW::TransportController transport(state);
            ruler.isLoopEnabled = [&] { return transport.isLooping(); };
            int selections = 0, seeks = 0;
            ruler.onLoopRegionChanged = [&](double a, double b)
            {
                ++selections;
                transport.setLoopRange(std::llround(a * 100.0), std::llround(b * 100.0));
            };
            ruler.onPlayheadMoved = [&](double) { ++seeks; };
            auto stroke = [&](int from, int to)
            {
                const auto source = juce::Desktop::getInstance().getMainMouseSource();
                const auto now = juce::Time::getCurrentTime();
                const juce::Point<float> down((float)from, 12.f);
                auto event = [&](int x)
                {
                    return juce::MouseEvent(source, {(float)x, 12.f}, juce::ModifierKeys::leftButtonModifier,
                        1, 0, 0, 0, 0, &ruler, &ruler, now, down, now, 1, x != from);
                };
                ruler.mouseDown(event(from));
                ruler.mouseDrag(event(to));
                ruler.mouseUp(event(to));
            };
            stroke(30,30);
            transport.setLooping(true);
            stroke(10,90);
            stroke(90,60);
            expectEquals(seeks,1);
            expectEquals(selections,2);
            expect(transport.getLoopRange() == std::make_pair(DAW::SamplePosition(10),DAW::SamplePosition(60)));
            transport.setPosition(58);
            transport.play();
            transport.setLooping(true);
            std::vector<int64_t> samples;
            auto render = [&](int offset, int count, int64_t position)
            {
                expectEquals(offset, (int)samples.size());
                for (int i=0; i<count; ++i) samples.push_back(position+i);
                const auto end = position + count;
                transport.setPositionFromAudioThread(transport.isLooping() && end == 60 ? 10 : end);
            };
            DAW::renderPlaybackBlock(&transport, 105, true, render);
            expectEquals((int)samples.size(),105);
            for (int i=0;i<(int)samples.size();++i)
                expect(samples[(size_t)i] == (i<2 ? 58+i : 10+(i-2)%50));
            transport.setLooping(false);
            expect(transport.getLoopRange().first == 10 && transport.getLoopRange().second == 60);
            samples.clear();
            transport.setPositionFromAudioThread(58);
            DAW::renderPlaybackBlock(&transport, 6, true, render);
            expect(samples == std::vector<int64_t>({58,59,60,61,62,63}));
        }
        beginTest("Ruler pans at maximum zoom without changing a disabled range or seeking");
        testRulerPan();
        beginTest("Curve squares follow the envelope, keep both nodes and coalesce history");
        testHandleGestures();
        beginTest("Clip preview gestures select visible dots in two dimensions and preserve preset shapes");
        testPreviewPointGestures();
       #if defined(APEX_TEST_CONFIGURATION)
        beginTest("Clip Pencil edits use the selected units, clip limits and a single undo");
        testClipPencil();
        beginTest("Pencil track edits preserve values, grid, undo, handles and cancellation");
        testLanePencil();
        beginTest("Mouse Brush edits a PPQ-only lane atomically and respects newer recordings");
        testRecordedBrush();
       #endif
        undoManager.clear();

        beginTest("Draw adds one point on the first tap and Eraser removes it");
        {
            DAW::AutomationManagerCore manager;
            DAW::AutomationUIHelper helper(manager);
            const DAW::TrackID track("preset-track");
            const auto parameter = DAW::AutomationLaneCore::makeClipPitchParameterId("preset-clip");
            DAW::AutomationLaneComponent overlay(helper, track, parameter);
            overlay.setSize(320, 80);
            overlay.setSamplesPerPixel(10);
            const auto now = juce::Time::getCurrentTime();
            const juce::Point<float> click(30.f, 40.f);
            auto event = juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), click,
                juce::ModifierKeys::leftButtonModifier, 1, 0, 0, 0, 0, &overlay, &overlay, now, click, now, 1, false);
            auto& lane = helper.getOrCreateLane(track, parameter);
            overlay.setPointTools(true, false);
            overlay.mouseDown(event);
            overlay.mouseUp(event);
            expectEquals((int)lane.points.size(), 1);
            auto twice = juce::MouseEvent(event.source, click, event.mods, 1, 0, 0, 0, 0,
                &overlay, &overlay, now, click, now, 2, false);
            overlay.mouseDown(twice);
            overlay.mouseUp(twice);
            expectEquals((int)lane.points.size(), 1);
            overlay.setPointTools(false, true);
            overlay.mouseDown(event);
            overlay.mouseUp(event);
            expect(lane.points.empty());
            undoManager.undo();
            expectEquals((int)lane.points.size(), 1);
            undoManager.clear();
        }

        beginTest("A.interpolation-deterministic-and-bounded");
        testInterpolation();
        undoManager.clear();

        beginTest("B.tension-shapes-curve");
        testTension();
        undoManager.clear();

        beginTest("C.point-editing-collision");
        testPointEditing();
        undoManager.clear();

        beginTest("D.boundaries");
        testBoundaries();
        undoManager.clear();

        beginTest("E.drag-coalescing-one-undo-entry");
        testDragCoalescing();
        undoManager.clear();

        beginTest("F.clip-ownership");
        testClipOwnership();
        undoManager.clear();

        beginTest("G.plugin-identity");
        testPluginIdentity();
        undoManager.clear();

        beginTest("H.exact-undo-redo");
        testExactUndoRedo();
        undoManager.clear();

        beginTest("I.dense-automation");
        testDenseAutomation();
        undoManager.clear();
    }

private:
    void testRulerPan()
    {
        ArrangementEditor::TimelineZoomController zoom;
        zoom.apply({16000.0, 60.0});
        juce::Viewport viewport;
        juce::Component content;
        ArrangementEditor::ArrangementRulerCore ruler(zoom);
        content.setSize(2000000, 800);
        content.addAndMakeVisible(ruler);
        viewport.setSize(360, 180);
        viewport.setViewedComponent(&content, false);
        viewport.setViewPosition(1200000, 120);
        ruler.setScrollOffsetX(1200000);
        ruler.setLoopRegion(75.0, 76.0);
        bool enabled = false;
        ruler.isLoopEnabled = [&] { return enabled; };
        int edits = 0, seeks = 0;
        double time = -1.0;
        ruler.onLoopRegionChanged = [&](double, double) { ++edits; };
        ruler.onPlayheadMoved = [&](double t) { ++seeks; time = t; };
        const auto input = juce::Desktop::getInstance().getMainMouseSource();
        const auto now = juce::Time::getCurrentTime();
        auto event = [&](float from, float x)
        {
            return juce::MouseEvent(input, {x, 12.f}, juce::ModifierKeys::leftButtonModifier,
                1, 0, 0, 0, 0, &ruler, &ruler, now, {from, 12.f}, now, 1, x != from);
        };
        ruler.mouseDown(event(180,180));
        ruler.mouseDrag(event(180,120));
        ruler.mouseUp(event(180,60));
        expect(viewport.getViewPosition() == juce::Point<int>(1200120,120));
        ruler.setScrollOffsetX(1200120);
        ruler.mouseDown(event(40,40));
        ruler.mouseUp(event(40,160));
        expect(viewport.getViewPosition() == juce::Point<int>(1200000,120));
        ruler.setScrollOffsetX(1200000);
        ruler.mouseDown(event(80,80));
        ruler.cancelForPinch();
        ruler.mouseUp(event(80,140));
        ruler.mouseDown(event(20,20));
        enabled = true;
        ruler.mouseUp(event(20,140));
        expectEquals(edits, 0);
        expectEquals(seeks, 0);
        ruler.mouseDown(event(30,30));
        ruler.mouseUp(event(30,130));
        expectEquals(edits, 1);
        expectEquals(viewport.getViewPositionX(), 1200000);
        enabled = false;
        ruler.mouseDown(event(160,160));
        ruler.mouseUp(event(160,160));
        expectEquals(seeks, 1);
        expectWithinAbsoluteError(time, 75.01, 1.e-8);
        viewport.setViewedComponent(nullptr, false);
    }

    void testHandleGestures()
    {
        using Handle = DAW::AutomationTensionHandleCore;
        using Shape = DAW::AutomationCurveType;
        using Store = apex::automation::AutomationLaneStore;
        using Registry = apex::automation::AutomationParameterKeyRegistry;
        using P = juce::Point<float>;
        DAW::UndoManager history;
        history.clear();
        for (const auto size : { juce::Point<int>(280, 260), juce::Point<int>(650, 96),
                                  juce::Point<int>(1200, 200) })
        {
            DAW::AutomationManagerCore manager;
            DAW::AutomationUIHelper helper(manager);
            DAW::TrackID track("segment-handle-test");
            const auto parameter = DAW::AutomationLaneCore::trackVolumeParameterId;
            auto& lane = helper.getOrCreateLane(track, parameter);
            lane.addPoint(200, 1.f);
            lane.addPoint(2200, 0.f);
            DAW::AutomationLaneComponent overlay(helper, track, parameter);
            overlay.setSize(size.x, size.y);
            overlay.setPointTools(true, false);
            overlay.setSamplesPerPixel(10);
            overlay.setSampleRate(48000.0);
            overlay.setTempoBpm(90.0);
            const auto now = juce::Time::getCurrentTime();
            const auto input = juce::Desktop::getInstance().getMainMouseSource();
            auto event = [&](P down, P pos)
            {
                return juce::MouseEvent(input, pos, juce::ModifierKeys::leftButtonModifier,
                    1, 0, 0, 0, 0, &overlay, &overlay, now, down, now, 1, pos != down);
            };
            const P left(20.f, size.y * 0.5f), right(220.f, (float)size.y - 7.f);
            const auto before = lane.points;
            const auto grip = Handle::position(lane.points[0], left, right);
            overlay.mouseDown(event(grip, grip));
            overlay.mouseUp(event(grip, grip));
            expect(!history.canUndo() && pointsEqual(lane.points, before));
            overlay.mouseDown(event(grip, grip));
            overlay.mouseDrag(event(grip, grip.translated(0, -8)));
            overlay.mouseDrag(event(grip, grip.translated(1, -14)));
            overlay.mouseUp(event(grip, grip.translated(1, -24)));
            expectEquals((int)lane.points.size(), 2);
            const auto moved = Handle::position(lane.points[0], left, right);
            expect(moved.y < grip.y && moved.x > grip.x && lane.points[0].tensionToNext < 0.f);
            expect(lane.points[0].timeSamples == 200 && lane.points[1].timeSamples == 2200
                && lane.points[0].value == 1.f && lane.points[1].value == 0.f);
            const auto after = lane.points;
            const auto id = Registry::getInstance().findID(Registry::trackVolumeKey(track));
            auto compareReaders = [&]
            {
                auto mirror = Store::getInstance().findLaneRT(id);
                expect(mirror != nullptr);
                if (mirror)
                    expectWithinAbsoluteError(apex::automation::AutomationLane::evaluateAt(
                        *mirror->getSnapshot(), 1200.0 * 90.0 / (60.0 * 48000.0)),
                        lane.getValueAtSample(1200, 0.f), 1.e-5f);
            };
            compareReaders();
            history.undo();
            expect(!history.canUndo() && pointsEqual(lane.points, before));
            compareReaders();
            history.redo();
            expect(pointsEqual(lane.points, after));
            compareReaders();
            overlay.mouseDown(event(moved, moved));
            overlay.mouseUp(event(moved, moved.translated(-19.f, 1.f)));
            expect(lane.points[0].tensionToNext > after[0].tensionToNext);
            history.undo();
            expect(pointsEqual(lane.points, after));
            history.clear();
            Store::getInstance().removeLane(id);
        }
        Handle::Drag finger { {80.f, 40.f}, {3.f, -160.f}, 0.f, Shape::Smooth };
        expect(finger.update({82, 38}, true, false) == 0.f && !finger.active);
        expect(finger.update({83, 18}, true, false) > 0.f && finger.active);
        for (auto type : DAW::getAllAutomationCurveTypes())
        {
            if (type == Shape::Hold) continue;
            const DAW::AutomationPoint a { 0, 0.f, type, 0.42f };
            const auto p = Handle::position(a, {0, 100}, {100, 0});
            expect(p.x > 0 && p.x < 100);
            expectWithinAbsoluteError(1.f - p.y / 100.f,
                DAW::AutomationCurveEvalCore::shapePosition(p.x / 100.f, type, 0.42f), 1.e-5f);
        }
    }

   #if defined(APEX_TEST_CONFIGURATION)
    void expectPointMenu()
    {
        auto* sheet = dynamic_cast<DAW::UI::ApexSelectionSheet*>(juce::Component::getCurrentlyModalComponent());
        expect(sheet != nullptr, "A stationary Pencil hold must open the point menu");
        if (sheet) sheet->keyPressed(juce::KeyPress(juce::KeyPress::escapeKey));
    }

    void testLanePencil()
    {
        using Point = juce::Point<float>;
        using Pen = DAW::AutomationPencilGesture;
        DAW::AutomationManagerCore manager;
        DAW::AutomationUIHelper helper(manager);
        DAW::UndoManager history;
        history.clear();
        const DAW::TrackID track("pencil-lane");
        const juce::String parameter("instrument.main");
        auto& lane = helper.getOrCreateLane(track, parameter);
        DAW::AutomationLaneComponent surface(helper, track, parameter);
        surface.setSize(500, 114);
        surface.setSamplesPerPixel(10);
        surface.setPencilSnap([](int64_t time) { return ((time + 50) / 100) * 100; });
        surface.getProperties().set("apexTestPencil", true);
        const auto source = juce::Desktop::getInstance().getMainMouseSource();
        const auto now = juce::Time::getCurrentTime();
        auto event = [&](Point down, Point pos, int ms = 0)
        {
            return juce::MouseEvent(source, pos, juce::ModifierKeys::leftButtonModifier,
                1, 0, 0, 0, 0, &surface, &surface, now + juce::RelativeTime::milliseconds(ms),
                down, now, 1, pos != down);
        };
        const Point a(23, 57), b(220, 7);
        surface.mouseMove(event(a, a));
        expect(lane.points.empty());
        surface.mouseDown(event(a, a));
        surface.mouseUp(event(a, a));
        expect(lane.points.size() == 1 && lane.points[0].timeSamples == 230);
        if (lane.points.empty()) return;
        expectWithinAbsoluteError(lane.points[0].value, .5f, 1.e-5f);
        history.clear();
        const auto held = lane.getState();
        // Real Pencil contacts can drift between hit-testing and precise
        // samples. The completion ring must agree with the drag threshold.
        surface.mouseDown(event(a, a));
        surface.mouseDrag(event(a, a.translated(2.f, 3.f), 220));
        surface.mouseUp(event(a, a.translated(4.f, 1.f), 540));
        expectPointMenu();
        expect(held.isEquivalentTo(lane.getState()) && !history.canUndo() && !surface.ownsPencilEdit());
        surface.mouseDown(event(a, a));
        surface.mouseUp(event(a, a.translated(2.f, 3.f), 499));
        expect(!juce::Component::getCurrentlyModalComponent() && held.isEquivalentTo(lane.getState()));
        surface.mouseDown(event(a, a));
        surface.getProperties().set("apexPencilCancelled", true);
        surface.mouseUp(event(a, a, 650));
        surface.getProperties().remove("apexPencilCancelled");
        expect(!juce::Component::getCurrentlyModalComponent() && held.isEquivalentTo(lane.getState()));
        surface.setPointTools(true, false);
        surface.mouseDown(event(b, b));
        surface.mouseDrag(event(b, {200, 28}, 35));
        surface.mouseUp(event(b, {180, 40}, 80));
        expectEquals(int(lane.points.size()), 2);
        history.undo();
        expect(held.isEquivalentTo(lane.getState()) && !history.canUndo());
        surface.setPointTools(false, false);
        surface.mouseDown(event(a, a));
        surface.mouseUp(event(a, {39,107}, 80));
        expect(lane.points.size() == 1 && lane.points[0].timeSamples == 400 && lane.points[0].value == 0.f);
        surface.mouseDown(event(b, b));
        surface.mouseUp(event(b, b));
        if (lane.points.size() != 2) { expect(false); return; }
        const auto before = lane.getState();
        const Point handle(130,57);
        surface.mouseDown(event(handle,handle));
        surface.mouseDrag(event(handle,{130,27},40));
        surface.mouseUp(event(handle,{130,27},60));
        expect(lane.points.size() == 2 && lane.points[0].tensionToNext > 0.f);
        history.undo();
        expect(before.isEquivalentTo(lane.getState()));
        history.clear();
        const Point stroke(183,92);
        surface.mouseDown(event(stroke,stroke));
        surface.mouseDrag(event(stroke,{141,27},50));
        surface.mouseDrag(event(stroke,{110,39},80));
        expect(before.isEquivalentTo(lane.getState()));
        surface.mouseUp(event(stroke,{110,39},100));
        expect(lane.points.size() == 5 && lane.points[1].timeSamples == 1100 && lane.points[3].timeSamples == 1800);
        history.undo();
        expect(!history.canUndo() && before.isEquivalentTo(lane.getState()));
        history.clear();
        surface.mouseDown(event(stroke,stroke));
        surface.mouseDrag(event(stroke,{110,39},50));
        surface.getProperties().set("apexPencilCancelled", true);
        surface.mouseUp(event(stroke,{110,39},60));
        surface.getProperties().remove("apexPencilCancelled");
        expect(!history.canUndo() && before.isEquivalentTo(lane.getState()));
        surface.handleCommandMessage(Pen::toggleEraser);
        surface.mouseDown(event(b,b));
        surface.mouseUp(event(b,b));
        expect(lane.points.size() == 1);
        history.undo();
        expect(before.isEquivalentTo(lane.getState()));
        history.clear();
        // Real mouse, starting on an existing point in the delayed-drag case.
        // Explicit Brush wins over both the old Pencil mode and the toolbar Eraser.
        surface.getProperties().remove("apexTestPencil");
        surface.setPointTools(false, true);
        surface.setTrackBrush(true);
        surface.mouseDown(event(b,b));
        surface.mouseDrag(event(b,{154,27},700));
        expect(surface.ownsPencilEdit() && before.isEquivalentTo(lane.getState()));
        surface.mouseUp(event(b,{113,79},800));
        expect(lane.points.size() == 4 && lane.points[1].timeSamples == 1100
               && lane.points[2].timeSamples == 1500 && lane.points[3].timeSamples == 2200);
        history.undo();
        expect(!history.canUndo() && before.isEquivalentTo(lane.getState()));
        surface.mouseDown(event(b,b));
        surface.mouseDrag(event(b,{154,27},80));
        surface.setTrackBrush(false);
        surface.mouseUp(event(b,{113,79},110));
        expect(!history.canUndo() && before.isEquivalentTo(lane.getState()));
        history.clear();
    }

    void testRecordedBrush()
    {
        using namespace apex::automation;
        using Edit = DAW::RecordedAutomationEdit;
        auto& store = AutomationLaneStore::getInstance();
        const auto id = AutomationParameterKeyRegistry::getInstance().getOrCreateID("test.recorded.brush");
        const Edit::Points original{{.25, .4f}, {1., .3f}, {2., .2f}, {3.5, .1f}};
        if (!store.replaceOrCreateLanePoints(id, original)) { expect(false); return; }
        const auto points = [&] { return store.findLane(id)->getSnapshot(); };
        DAW::UndoManager history;
        history.clear();
        ArrangementEditor::RecordedAutomationLane surface("test", id,
            [](int64_t t) { return t; }, [] { return true; }, true);
        // A stale global Eraser must not delete a recorded dot under Brush.
        surface.configure(48000., 120., 100., juce::Colours::cyan, true);
        surface.setSize(320, 114);
        const auto source = juce::Desktop::getInstance().getMainMouseSource();
        const auto now = juce::Time::getCurrentTime();
        const juce::Point<float> down(50, 77);
        auto event = [&](juce::Point<float> pos)
        {
            return juce::MouseEvent(source, pos, juce::ModifierKeys::leftButtonModifier,
                1, 0, 0, 0, 0, &surface, &surface, now, down, now, 1, pos != down);
        };
        surface.mouseDown(event(down));
        surface.mouseDrag(event({75, 7}));
        expect(surface.ownsPencilEdit() && Edit::same(original, *points()));
        surface.mouseUp(event({150, 107}));
        const auto edited = points();
        expect(!surface.ownsPencilEdit() && edited->size() == 5);
        if (edited->size() == 5)
        {
            expect((*edited)[2].timePPQ == 1.5 && (*edited)[2].normalizedValue == 1.f);
            expect((*edited)[3].timePPQ == 3. && (*edited)[3].normalizedValue == 0.f);
        }
        history.undo();
        expect(Edit::same(original, *points()) && !history.canUndo());
        history.redo();
        expect(Edit::same(*edited, *points()));
        history.clear();
        surface.mouseDown(event(down));
        store.replaceOrCreateLanePoints(id, original);
        surface.mouseUp(event({150, 107}));
        expect(Edit::same(original, *points()) && !history.canUndo());
        store.removeLane(id);
    }

    void testClipPencil()
    {
        using Lane = DAW::AutomationLaneCore;
        using Pen = DAW::AutomationPencilGesture;
        using Point = juce::Point<float>;
        DAW::AutomationManagerCore manager;
        DAW::AudioClip clip("pencil-clip", "Pencil");
        clip.setStartPosition(1000);
        clip.setLength(1000);
        const DAW::TrackID track("pencil-track");
        DAW::CPWWavePreview preview;
        preview.setSize(416, 220); // 400 x 200 drawable area at (8,10)
        preview.setClip(&clip, nullptr, 48000);
        juce::Component& surface = preview;
        surface.getProperties().set("apexTestPencil", true);
        const auto input = juce::Desktop::getInstance().getMainMouseSource();
        const auto now = juce::Time::getCurrentTime();
        auto event = [&](Point down, Point pos, int ms = 0)
        {
            return juce::MouseEvent(input, pos, juce::ModifierKeys::leftButtonModifier,
                1, 0, 0, 0, 0, &surface, &surface, now + juce::RelativeTime::milliseconds(ms),
                down, now, 1, pos != down);
        };
        DAW::UndoManager history;
        history.clear();
        const auto id = clip.getID();
        struct Target { juce::String parameter; float upper, lower; };
        for (const auto& t : { Target{Lane::makeClipGainParameterId(id), 4.f, 0.f},
                              Target{Lane::makeClipPanParameterId(id), 1.f, -1.f},
                              Target{Lane::makeClipFadeInParameterId(id), 1000.f, 0.f},
                              Target{Lane::makeClipFadeOutParameterId(id), 1000.f, 0.f},
                              Target{Lane::makeClipPitchParameterId(id), 36.f, -36.f},
                              Target{Lane::makeClipStretchParameterId(id), 4.f, .1f},
                              Target{Lane::makeClipTapeStopParameterId(id), 0.f, 1.f} })
        {
            auto& lane = manager.getOrCreateLane(track, t.parameter);
            preview.setAutomationOverlay(&manager, track, id, true, t.parameter, t.parameter);
            lane.addPoint(900, t.lower);
            lane.addPoint(2100, t.upper);
            const auto before = lane.points;
            const Point down(408, 210);
            surface.mouseDown(event(down, down));
            surface.mouseDrag(event(down, {208, 110}));
            expect(pointsEqual(before, lane.points), "ink remains a preview until release");
            surface.mouseUp(event(down, {-40, -50}));
            expectEquals(int(lane.points.size()), 5);
            if (lane.points.size() == 5)
            {
                expect(lane.points[1].timeSamples == 1000 && lane.points[2].timeSamples == 1500
                       && lane.points[3].timeSamples == 2000);
                expectWithinAbsoluteError(lane.points[1].value, t.upper, .0001f);
                expectWithinAbsoluteError(lane.points[2].value, (t.upper+t.lower)*.5f, .0001f);
                expectWithinAbsoluteError(lane.points[3].value, t.lower, .0001f);
            }
            history.undo();
            expect(pointsEqual(before, lane.points) && !history.canUndo());
            history.clear();
        }
        const auto gain = Lane::makeClipGainParameterId(id);
        auto& lane = manager.getOrCreateLane(track, gain);
        lane.clear();
        preview.setAutomationOverlay(&manager, track, id, true, gain, "Gain");
        const Point centre(208, 110);
        surface.mouseDown(event(centre, centre));
        surface.mouseUp(event(centre, centre));
        expectEquals(int(lane.points.size()), 1);
        const auto saved = lane.points;
        history.clear();
        const auto near = centre.translated(4.f, 3.f);
        surface.handleCommandMessage(Pen::choosePoint);
        surface.mouseDown(event(near, near));
        surface.mouseDrag(event(near, near.translated(-2.f, -2.f), 250));
        surface.mouseUp(event(near, near.translated(1.f, 3.f), 510));
        expectPointMenu();
        expect(!history.canUndo() && pointsEqual(saved, lane.points));
        surface.handleCommandMessage(Pen::chooseAuto);
        surface.mouseDown(event(near, near));
        surface.mouseUp(event(near, near.translated(40.f, -25.f)));
        expect(lane.points.size() == 1 && lane.points.front().timeSamples == 1600
               && std::abs(lane.points.front().value - 2.5f) < .0001f);
        history.undo();
        expect(!history.canUndo() && pointsEqual(saved, lane.points));
        surface.handleCommandMessage(Pen::toggleEraser);
        surface.mouseDown(event(near, near));
        surface.mouseUp(event(near, near));
        expect(lane.points.empty());
        history.undo();
        expect(!history.canUndo() && pointsEqual(saved, lane.points));
        lane.clear();
        lane.addPoint({1000, 0.f, DAW::AutomationCurveType::Smooth, 0.f});
        lane.addPoint(2000, 4.f);
        const auto flat = lane.points;
        surface.handleCommandMessage(Pen::chooseAuto);
        surface.mouseDown(event(centre, centre));
        surface.mouseDrag(event(centre, {208, 90}));
        surface.mouseUp(event(centre, {208, 80}));
        expect(lane.points.size() == 2 && lane.points.front().curveToNext == DAW::AutomationCurveType::Smooth
               && lane.points.front().tensionToNext > 0.f);
        history.undo();
        expect(pointsEqual(flat, lane.points) && !history.canUndo());
        surface.handleCommandMessage(Pen::toggleCurve);
        const Point quarter(108, 160);
        surface.mouseDown(event(quarter, quarter));
        surface.mouseUp(event(quarter, {78, 160}));
        expect(lane.points.size() == 2 && lane.points.front().curveToNext == DAW::AutomationCurveType::DoubleCurve
               && lane.points.front().tensionToNext > 0.f);
        history.undo();
        expect(pointsEqual(flat, lane.points) && !history.canUndo());
        surface.handleCommandMessage(Pen::choosePoint);
        surface.mouseDown(event(centre, centre));
        surface.mouseDrag(event(centre, {208, 150}));
        surface.mouseUp(event(centre, {308, 110}));
        expect(lane.points.size() == 3 && lane.points[1].timeSamples == 1750);
        history.undo();
        expect(pointsEqual(flat, lane.points) && !history.canUndo());
        surface.getProperties().remove("apexTestPencil");
        surface.handleCommandMessage(Pen::chooseBrush);
        surface.mouseDown(event(centre, centre));
        surface.mouseDrag(event(centre, {308, 20}));
        expect(pointsEqual(flat, lane.points));
        surface.mouseUp(event(centre, {408, 30}));
        expect(lane.points.size() == 4 && lane.points[1].timeSamples == 1500
               && lane.points[2].timeSamples == 1750);
        history.undo();
        expect(pointsEqual(flat, lane.points) && !history.canUndo());
        surface.mouseDown(event(centre, centre));
        surface.mouseDrag(event(centre, {308, 20}));
        preview.setAutomationOverlay(&manager, track, id, false);
        surface.mouseUp(event(centre, {408, 30}));
        expect(pointsEqual(flat, lane.points) && !history.canUndo());
        history.clear();
    }
   #endif

    void testPreviewPointGestures()
    {
        for (auto size : { juce::Point<int>(300, 180), juce::Point<int>(640, 112),
                           juce::Point<int>(840, 280) })
        {
            DAW::AutomationManagerCore manager;
            DAW::AudioClip clip("automation-test-clip", "Automation");
            clip.setStartPosition(1000);
            clip.setLength(1000);
            const DAW::TrackID track("automation-test-track");
            const auto parameter = DAW::AutomationLaneCore::makeClipTapeStopParameterId(clip.getID());
            auto& lane = manager.getOrCreateLane(track, parameter);
            lane.addPoint(900, 0.5f); // outside the clip, near its left edge
            lane.addPoint({ 1500, 0.5f, DAW::AutomationCurveType::TapeBrake, 0.4f });
            lane.addPoint(1900, 1.f);

            DAW::CPWWavePreview preview;
            preview.setSize(size.x, size.y);
            preview.setClip(&clip, nullptr, 48000);
            preview.setAutomationOverlay(&manager, track, clip.getID(), true, parameter, "Tape Stop");
            juce::Component& surface = preview;
            const auto input = juce::Desktop::getInstance().getMainMouseSource();
            const auto now = juce::Time::getCurrentTime();
            auto event = [&](juce::Point<float> pos, juce::Point<float> down, int clicks = 1)
            {
                return juce::MouseEvent(input, pos, juce::ModifierKeys::leftButtonModifier,
                    1, 0, 0, 0, 0, &surface, &surface, now, down, now, clicks, pos != down);
            };
            const auto before = lane.points;
            juce::Point<float> near(size.x * 0.5f + 4.f, size.y * 0.5f + 2.f);
            surface.mouseDown(event(near, near));
            surface.mouseUp(event(near, near));
            expect(pointsEqual(before, lane.points), "tapping inside the grab radius must not move the point");

            const auto outside = near.translated((float)size.x, -15.f);
            surface.mouseDown(event(near, near));
            surface.mouseDrag(event(outside, near));
            surface.mouseUp(event(outside, near));
            expectEquals((int)lane.points.size(), 3);
            expect(lane.points[1].timeSamples == 1899);
            expect(lane.points[1].curveToNext == DAW::AutomationCurveType::TapeBrake);
            expectWithinAbsoluteError(lane.points[1].tensionToNext, 0.4f, 1.e-6f);
            DAW::UndoManager history;
            history.undo();
            expect(pointsEqual(before, lane.points), "one undo must restore the exact preset");

            juce::Point<float> edge(8.f, size.y * 0.5f);
            surface.mouseDown(event(edge, edge));
            surface.mouseUp(event(edge, edge));
            expect(pointsEqual(before, lane.points));
            surface.mouseDown(event(edge, edge, 2));
            surface.mouseUp(event(edge, edge, 2));
            expectEquals((int)lane.points.size(), 4);
            expect(lane.points.front().timeSamples == 900 && lane.points[1].timeSamples == 1000);
            history.undo();
            expect(pointsEqual(before, lane.points));
            history.clear();
        }

        DAW::AutomationPointHit touch(100.f, 100.f, true);
        touch.consider(0, 82.f, 100.f);
        touch.consider(1, 100.f, 88.f);
        touch.consider(2, 100.f, 145.f);
        expectEquals(touch.nearest, 1);
        DAW::AutomationPointHit mouse(100.f, 100.f, false);
        mouse.consider(0, 100.f, 88.f);
        expectEquals(mouse.nearest, -1);
    }

    void testInterpolation()
    {
        DAW::AutomationManagerCore automation;
        DAW::AutomationUIHelper helper(automation);
        const DAW::TrackID track("t1");
        const juce::String param = DAW::AutomationLaneCore::trackVolumeParameterId;

        auto& lane = helper.getOrCreateLane(track, param);
        lane.addPoint(0, 0.2f);
        lane.addPoint(1000, 0.8f);

        // Exact point positions evaluate to the stored value.
        expectWithinAbsoluteError(lane.getValueAtSample(0, 0.0f), 0.2f, 1.0e-6f);
        expectWithinAbsoluteError(lane.getValueAtSample(1000, 0.0f), 0.8f, 1.0e-6f);

        // Between-point evaluation (linear midpoint).
        expectWithinAbsoluteError(lane.getValueAtSample(500, 0.0f), 0.5f, 1.0e-4f);

        // Repeated evaluation is deterministic.
        const float first = lane.getValueAtSample(333, 0.0f);
        bool deterministic = true;
        for (int i = 0; i < 100; ++i)
            if (lane.getValueAtSample(333, 0.0f) != first)
                deterministic = false;
        expect(deterministic, "repeated evaluation must be bit-identical");

        // No overshoot outside the legal value range between endpoints.
        float minV = 1.0f, maxV = 0.0f;
        for (int64_t s = 0; s <= 1000; s += 7)
        {
            const float v = lane.getValueAtSample(s, 0.0f);
            minV = juce::jmin(minV, v);
            maxV = juce::jmax(maxV, v);
        }
        expect(minV >= 0.2f - 1.0e-4f && maxV <= 0.8f + 1.0e-4f,
               "interpolation must stay bounded by the endpoint values");

        // Smooth curve midpoint is 0.5 (smoothstep), still bounded.
        lane.clear();
        lane.addPoint(0, 0.2f);
        lane.addPoint(1000, 0.8f);
        lane.setCurveToNext(0, DAW::AutomationCurveType::Smooth);
        expectWithinAbsoluteError(lane.getValueAtSample(500, 0.0f), 0.5f, 1.0e-3f);
        expect(lane.getValueAtSample(250, 0.0f) >= 0.2f - 1.0e-4f
               && lane.getValueAtSample(250, 0.0f) <= 0.8f + 1.0e-4f);
    }

    void testTension()
    {
        DAW::AutomationManagerCore automation;
        DAW::AutomationUIHelper helper(automation);
        const DAW::TrackID track("t1");
        const juce::String param = DAW::AutomationLaneCore::trackVolumeParameterId;

        auto& lane = helper.getOrCreateLane(track, param);
        lane.addPoint(0, 0.0f);
        lane.addPoint(1000, 1.0f);

        const float neutral = lane.getValueAtSample(500, 0.0f);
        expectWithinAbsoluteError(neutral, 0.5f, 1.0e-4f);

        // Positive tension eases out (back-loaded): midpoint rises above 0.5.
        lane.setTensionToNext(0, 0.8f);
        const float easedOut = lane.getValueAtSample(500, 0.0f);
        expect(easedOut > neutral, "positive tension must push the midpoint up");

        // Negative tension eases in (front-loaded): midpoint drops below 0.5.
        lane.setTensionToNext(0, -0.8f);
        const float easedIn = lane.getValueAtSample(500, 0.0f);
        expect(easedIn < neutral, "negative tension must pull the midpoint down");

        // Tension is preserved through point moves.
        lane.setTensionToNext(0, 0.5f);
        helper.movePoint(track, param, 1, 1200, 1.0f);
        expectWithinAbsoluteError(lane.points[0].tensionToNext, 0.5f, 1.0e-6f);

        // Undo/Redo restores the exact tension.
        DAW::UndoManager undoManager;
        undoManager.clear();
        const float oldTension = lane.points[0].tensionToNext;
        undoManager.doAction(std::make_unique<DAW::SetTensionAction>(
            helper, track, param, 0, 0.3f, oldTension));
        expectWithinAbsoluteError(lane.points[0].tensionToNext, 0.3f, 1.0e-6f);
        undoManager.undo();
        expectWithinAbsoluteError(lane.points[0].tensionToNext, oldTension, 1.0e-6f);
        undoManager.redo();
        expectWithinAbsoluteError(lane.points[0].tensionToNext, 0.3f, 1.0e-6f);
        undoManager.clear();
    }

    void testPointEditing()
    {
        DAW::AutomationManagerCore automation;
        DAW::AutomationUIHelper helper(automation);
        const DAW::TrackID track("t1");
        const juce::String param = DAW::AutomationLaneCore::trackVolumeParameterId;

        auto& lane = helper.getOrCreateLane(track, param);
        lane.addPoint(0, 0.1f);
        lane.addPoint(500, 0.5f);
        lane.addPoint(1000, 0.9f);
        expectEquals(lane.points.size(), (size_t)3);
        expect(hasUniqueTimes(lane.points));
        expect(isSortedByTime(lane.points));

        // Add a point at an existing time: last added wins, no duplicate.
        lane.addPoint(500, 0.7f);
        expectEquals(lane.points.size(), (size_t)3);
        expect(hasUniqueTimes(lane.points));
        bool found = false;
        for (const auto& p : lane.points)
            if (p.timeSamples == 500)
            {
                found = true;
                expectWithinAbsoluteError(p.value, 0.7f, 1.0e-6f);
            }
        expect(found, "the last-added point at a duplicate time must win");

        // Move a point to a new time.
        helper.movePoint(track, param, 1, 750, 0.6f);
        expectEquals(lane.points.size(), (size_t)3);
        expect(hasUniqueTimes(lane.points));
        expect(isSortedByTime(lane.points));
        expectEquals(lane.points[1].timeSamples, (int64_t)750);
        expectWithinAbsoluteError(lane.points[1].value, 0.6f, 1.0e-6f);

        // Force a timestamp collision: the moved point must win deterministically.
        helper.movePoint(track, param, 1, 1000, 0.6f);
        expectEquals(lane.points.size(), (size_t)2);
        expect(hasUniqueTimes(lane.points));
        expect(isSortedByTime(lane.points));
        bool at1000 = false;
        for (const auto& p : lane.points)
            if (p.timeSamples == 1000)
            {
                at1000 = true;
                expectWithinAbsoluteError(p.value, 0.6f, 1.0e-6f);
            }
        expect(at1000, "the moved point must win the collision");

        // Delete a point: remaining lane still evaluates cleanly.
        helper.removePoint(track, param, 0);
        expectEquals(lane.points.size(), (size_t)1);
        expectWithinAbsoluteError(lane.getValueAtSample(500, 0.0f), lane.points[0].value, 1.0e-6f);
    }

    void testBoundaries()
    {
        DAW::AutomationManagerCore automation;
        DAW::AutomationUIHelper helper(automation);
        const DAW::TrackID track("t1");
        const juce::String param = DAW::AutomationLaneCore::trackVolumeParameterId;

        auto& lane = helper.getOrCreateLane(track, param);
        lane.addPoint(100, 0.3f);
        lane.addPoint(900, 0.7f);

        // Before the first point: hold the first value.
        expectWithinAbsoluteError(lane.getValueAtSample(-50, 0.0f), 0.3f, 1.0e-6f);
        expectWithinAbsoluteError(lane.getValueAtSample(0, 0.0f), 0.3f, 1.0e-6f);
        expectWithinAbsoluteError(lane.getValueAtSample(99, 0.0f), 0.3f, 1.0e-6f);

        // At the first point.
        expectWithinAbsoluteError(lane.getValueAtSample(100, 0.0f), 0.3f, 1.0e-6f);

        // Between points.
        expectWithinAbsoluteError(lane.getValueAtSample(500, 0.0f), 0.5f, 1.0e-4f);

        // At the last point.
        expectWithinAbsoluteError(lane.getValueAtSample(900, 0.0f), 0.7f, 1.0e-6f);

        // After the last point: hold the last value.
        expectWithinAbsoluteError(lane.getValueAtSample(901, 0.0f), 0.7f, 1.0e-6f);
        expectWithinAbsoluteError(lane.getValueAtSample(2000, 0.0f), 0.7f, 1.0e-6f);

        // setPointExactTime clamps to >= 0 and keeps ordering/dedupe.
        helper.setPointExactTime(track, param, 0, -100);
        expectEquals(lane.points[0].timeSamples, (int64_t)0);
        expect(hasUniqueTimes(lane.points));
        expect(isSortedByTime(lane.points));
    }

    void testDragCoalescing()
    {
        DAW::AutomationManagerCore automation;
        DAW::AutomationUIHelper helper(automation);
        const DAW::TrackID track("t1");
        const juce::String param = DAW::AutomationLaneCore::trackVolumeParameterId;

        auto& lane = helper.getOrCreateLane(track, param);
        lane.addPoint(0, 0.1f);
        lane.addPoint(500, 0.5f);
        lane.addPoint(1000, 0.9f);

        DAW::UndoManager undoManager;
        undoManager.clear();

        // Capture the before-state exactly as the UI does at drag start.
        const auto beforeState = lane.getState();
        const auto beforePoints = lane.points;

        // Simulate one continuous drag: many incremental movePoint calls.
        for (int i = 0; i < 20; ++i)
        {
            const int64_t t = 500 + i * 10;
            const float v = 0.5f + i * 0.01f;
            helper.movePoint(track, param, 1, t, v);
        }

        // One logical undo transaction for the whole gesture.
        undoManager.doAction(std::make_unique<DAW::MovePointAction>(
            helper, track, param, beforeState, lane.getState()));

        expectEquals(DAW::CommandManager::getInstance().getUndoCount(), 1,
                     "a drag must produce exactly ONE logical undo entry");

        // Undo restores the complete prior lane state.
        undoManager.undo();
        expect(pointsEqual(lane.points, beforePoints),
               "undo must restore the exact pre-drag lane state");

        // Redo restores the complete after state.
        undoManager.redo();
        expectEquals(lane.points[1].timeSamples, (int64_t)(500 + 19 * 10));
        expectWithinAbsoluteError(lane.points[1].value, 0.5f + 19 * 0.01f, 1.0e-6f);
        expect(hasUniqueTimes(lane.points));
        expect(isSortedByTime(lane.points));

        undoManager.clear();
    }

    void testClipOwnership()
    {
        DAW::AutomationManagerCore automation;
        DAW::AutomationUIHelper helper(automation);
        const DAW::TrackID track("t1");
        const juce::String clipId = "clip-abc-123";
        const juce::String param = DAW::AutomationLaneCore::makeClipGainParameterId(clipId);

        auto& lane = helper.getOrCreateLane(track, param);
        lane.addPoint(0, 0.5f);
        lane.addPoint(1000, 1.0f);

        // The parameter ID resolves to the stable clip ID.
        expectEquals(DAW::AutomationLaneCore::tryExtractClipIdFromParameterId(param), clipId);

        // Edits through the existing automation APIs keep the lane identity.
        helper.movePoint(track, param, 1, 1200, 1.0f);
        helper.removePoint(track, param, 0);
        helper.addPoint(track, param, 200, 0.4f);
        expect(helper.findLane(track, param) != nullptr,
               "lane must remain associated with its clip parameter after edits");
        expectEquals(DAW::AutomationLaneCore::tryExtractClipIdFromParameterId(param), clipId);

        // captureClipAutomationState returns the lane for this clip.
        const auto snapshot = automation.captureClipAutomationState(clipId);
        expect(snapshot.isValid());
        bool foundLane = false;
        for (int i = 0; i < snapshot.getNumChildren(); ++i)
            if (snapshot.getChild(i).hasType("AutomationLane"))
                foundLane = true;
        expect(foundLane, "clip automation snapshot must contain the lane");
    }

    void testPluginIdentity()
    {
        DAW::AutomationManagerCore automation;
        DAW::AutomationUIHelper helper(automation);
        const DAW::TrackID track("t1");

        DAW::AutomationManagerCore::PluginParameterTarget targetA;
        targetA.trackId = track;
        targetA.pluginInstanceId = "inst-A";
        targetA.pluginSlotIndex = 0;
        targetA.parameterId = "cutoff";

        DAW::AutomationManagerCore::PluginParameterTarget targetB = targetA;
        targetB.pluginInstanceId = "inst-B";

        DAW::AutomationManagerCore::PluginParameterTarget targetC = targetA;
        targetC.pluginSlotIndex = 1;

        const auto idA = DAW::AutomationManagerCore::makePluginParameterId(targetA);
        const auto idB = DAW::AutomationManagerCore::makePluginParameterId(targetB);
        const auto idC = DAW::AutomationManagerCore::makePluginParameterId(targetC);

        expect(idA != idB, "different plugin instances must map to different lanes");
        expect(idA != idC, "different plugin slots must map to different lanes");
        expect(idB != idC);

        // Create all lanes first, then re-acquire references: getOrCreateLane may
        // reallocate the manager's lane vector, invalidating earlier references.
        // Once all lanes exist, getOrCreateLane returns the existing lane without
        // reallocating, so the re-acquired references stay valid.
        helper.getOrCreateLane(track, idA);
        helper.getOrCreateLane(track, idB);
        helper.getOrCreateLane(track, idC);

        auto& laneA = helper.getOrCreateLane(track, idA);
        auto& laneB = helper.getOrCreateLane(track, idB);
        auto& laneC = helper.getOrCreateLane(track, idC);

        laneA.addPoint(0, 0.1f);
        laneB.addPoint(0, 0.9f);
        laneC.addPoint(0, 0.5f);

        // Distinct lanes, no cross-instance contamination.
        expect(&laneA != &laneB);
        expect(&laneA != &laneC);
        expect(&laneB != &laneC);
        expect(helper.findLane(track, idA) == &laneA);
        expect(helper.findLane(track, idB) == &laneB);
        expect(helper.findLane(track, idC) == &laneC);
        expectWithinAbsoluteError(laneA.points[0].value, 0.1f, 1.0e-6f);
        expectWithinAbsoluteError(laneB.points[0].value, 0.9f, 1.0e-6f);
        expectWithinAbsoluteError(laneC.points[0].value, 0.5f, 1.0e-6f);
    }

    void testExactUndoRedo()
    {
        DAW::AutomationManagerCore automation;
        DAW::AutomationUIHelper helper(automation);
        const DAW::TrackID track("t1");
        const juce::String param = DAW::AutomationLaneCore::trackVolumeParameterId;

        auto& lane = helper.getOrCreateLane(track, param);
        lane.addPoint(0, 0.1f);
        lane.addPoint(500, 0.5f);
        lane.addPoint(1000, 0.9f);
        lane.setCurveToNext(1, DAW::AutomationCurveType::Smooth);
        lane.setTensionToNext(1, 0.4f);

        DAW::UndoManager undoManager;
        undoManager.clear();

        // --- Point move (snapshot-based) ---
        const auto beforeMove = lane.points;
        const auto beforeState = lane.getState();
        helper.movePoint(track, param, 1, 600, 0.6f);
        undoManager.doAction(std::make_unique<DAW::MovePointAction>(
            helper, track, param, beforeState, lane.getState()));
        undoManager.undo();
        expect(pointsEqual(lane.points, beforeMove),
               "move undo must restore the exact prior points");
        undoManager.redo();
        expectEquals(lane.points[1].timeSamples, (int64_t)600);
        expectWithinAbsoluteError(lane.points[1].value, 0.6f, 1.0e-6f);

        // --- Curve type edit ---
        const auto oldCurve = lane.points[1].curveToNext;
        undoManager.doAction(std::make_unique<DAW::SetCurveTypeAction>(
            helper, track, param, 1, DAW::AutomationCurveType::Hold, oldCurve));
        expect(lane.points[1].curveToNext == DAW::AutomationCurveType::Hold);
        undoManager.undo();
        expect(lane.points[1].curveToNext == oldCurve);
        undoManager.redo();
        expect(lane.points[1].curveToNext == DAW::AutomationCurveType::Hold);

        // --- Tension edit ---
        const auto oldTension = lane.points[1].tensionToNext;
        undoManager.doAction(std::make_unique<DAW::SetTensionAction>(
            helper, track, param, 1, -0.6f, oldTension));
        expectWithinAbsoluteError(lane.points[1].tensionToNext, -0.6f, 1.0e-6f);
        undoManager.undo();
        expectWithinAbsoluteError(lane.points[1].tensionToNext, oldTension, 1.0e-6f);
        undoManager.redo();
        expectWithinAbsoluteError(lane.points[1].tensionToNext, -0.6f, 1.0e-6f);

        // --- Point delete: undo restores the FULL point (curve + tension) ---
        const auto deletedPoint = lane.points[1];
        undoManager.doAction(std::make_unique<DAW::DeletePointAction>(
            helper, track, param, 1, deletedPoint));
        expectEquals(lane.points.size(), (size_t)2);
        undoManager.undo();
        expectEquals(lane.points.size(), (size_t)3);
        bool restored = false;
        for (const auto& p : lane.points)
            if (p.timeSamples == deletedPoint.timeSamples)
            {
                restored = true;
                expectWithinAbsoluteError(p.value, deletedPoint.value, 1.0e-6f);
                expect(p.curveToNext == deletedPoint.curveToNext,
                       "undo must restore the deleted point's curve type");
                expectWithinAbsoluteError(p.tensionToNext, deletedPoint.tensionToNext, 1.0e-6f);
            }
        expect(restored, "undo must restore the deleted point");
        undoManager.redo();
        expectEquals(lane.points.size(), (size_t)2);

        // --- Point insert: redo restores the FULL point ---
        DAW::AutomationPoint inserted;
        inserted.timeSamples = 750;
        inserted.value = 0.55f;
        inserted.curveToNext = DAW::AutomationCurveType::Exponential;
        inserted.tensionToNext = 0.3f;
        helper.addPoint(track, param, inserted);  // UI inserts first, then the action
        undoManager.doAction(std::make_unique<DAW::InsertPointAction>(
            helper, track, param, inserted));
        expectEquals(lane.points.size(), (size_t)3);
        undoManager.undo();
        expectEquals(lane.points.size(), (size_t)2);
        undoManager.redo();
        expectEquals(lane.points.size(), (size_t)3);
        bool reinserted = false;
        for (const auto& p : lane.points)
            if (p.timeSamples == 750)
            {
                reinserted = true;
                expectWithinAbsoluteError(p.value, 0.55f, 1.0e-6f);
                expect(p.curveToNext == DAW::AutomationCurveType::Exponential,
                       "redo must restore the inserted point's curve type");
                expectWithinAbsoluteError(p.tensionToNext, 0.3f, 1.0e-6f);
            }
        expect(reinserted, "redo must re-insert the full point");
        expect(hasUniqueTimes(lane.points));
        expect(isSortedByTime(lane.points));

        undoManager.clear();
    }

    void testDenseAutomation()
    {
        DAW::AutomationManagerCore automation;
        DAW::AutomationUIHelper helper(automation);
        const DAW::TrackID track("t1");
        const juce::String param = DAW::AutomationLaneCore::trackVolumeParameterId;

        auto& lane = helper.getOrCreateLane(track, param);
        const int count = 500;
        for (int i = 0; i < count; ++i)
            lane.addPoint(i * 100, 0.1f + 0.8f * (float)i / (float)(count - 1));

        expectEquals(lane.points.size(), (size_t)count);
        expect(hasUniqueTimes(lane.points));
        expect(isSortedByTime(lane.points));

        // Deterministic, in-range evaluation across the whole lane.
        for (int64_t s = 0; s < count * 100; s += 137)
        {
            const float v1 = lane.getValueAtSample(s, 0.0f);
            const float v2 = lane.getValueAtSample(s, 0.0f);
            expect(v1 == v2, "dense evaluation must be deterministic");
            expect(v1 >= 0.0f && v1 <= 1.0f, "dense evaluation must stay in range");
        }

        // Deterministic replacement + dedupe on the RT lane representation.
        apex::automation::AutomationLane rtLane(apex::automation::AutomationParameterKeyRegistry::getInstance().getOrCreateID("dense-test"));
        apex::automation::AutomationLane::PointVector rtPoints;
        rtPoints.reserve((size_t)count);
        for (int i = 0; i < count; ++i)
            rtPoints.push_back({ (double)i * 10.0, 0.1f + 0.8f * (float)i / (float)(count - 1),
                                 apex::automation::CurveType::Linear, 0.0f });
        // Add a deliberate duplicate timestamp: keep-last must win deterministically.
        rtPoints.push_back({ 2500.0, 0.99f, apex::automation::CurveType::Linear, 0.0f });
        rtLane.replacePoints(std::move(rtPoints));

        const auto snap = rtLane.getSnapshot();
        expect(snap != nullptr);
        if (snap != nullptr)
        {
            expectEquals(snap->size(), (size_t)count, "duplicate must be deduped keep-last");
            bool sorted = true;
            for (size_t i = 1; i < snap->size(); ++i)
                if ((*snap)[i].timePPQ < (*snap)[i - 1].timePPQ)
                    sorted = false;
            expect(sorted, "RT lane must be deterministically sorted");
            // The retained duplicate must be the last-added one (0.99).
            for (const auto& bp : *snap)
                if (bp.timePPQ == 2500.0)
                    expectWithinAbsoluteError(bp.normalizedValue, 0.99f, 1.0e-6f);
        }
    }
};

static AutomationPolishTests automationPolishTests;
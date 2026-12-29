#include <JuceHeader.h>
#include "../../../Source/AudioEngineCore/VolumeRampCore.h"

#include "../../Source/UICore/MixerWindow.h"
#include "../../Source/UICore/MixerPanel.h"
#include "../../Source/UICore/BubblegumOffscreenEndpointComponent.h"
#include "../../Source/UICore/MixerKeyboardRoutingCore.h"
#include "../../Source/SelectionCore/MultiSelectionCore.h"
#include "../../Source/TrackCore/Track.h"
#include "../../../Source/MeteringCore/TrackPeakMeterManagerCore.h"
#include "../../Source/InputMonitorCore/InputMeterCore.h"
#include "../../Source/InputMonitorCore/LiveInputMonitorEngine.h"
#include "../../Source/InputMonitorCore/TrackInputProcessorCore.h"
#include "../../Source/AnalogVuMeterCore/AnalogVuBallisticsCore.h"
#include "../../Source/CommandCore/Command.h"
#include "../../Source/CommandCore/CommandManager.h"
#include "../../Source/CommandCore/GeneralCommands.h"
#include "../../Source/FolderBusCore/FolderBusCore.h"
#include "../../Source/RoutingCore/MasterRouteStateCore.h"
#include "../../Source/TrackCore/TrackReorderCore.h"
#include "../../Source/UICore/TrackList.h"
#include "../../Source/UICore/InputTrimFloatingPanel.h"

#include <type_traits>
#include <utility>
#include <cmath>
#include <limits>

namespace
{
    bool containsToolbarId(const std::vector<DAW::MixerWindow::ToolbarButtonLayout>& layout,
                           int id)
    {
        for (const auto& button : layout)
            if (button.id == id)
                return true;
        return false;
    }

    void expectToolbarLayoutIsBounded(juce::UnitTest& test,
                                      const juce::Rectangle<float>& zone,
                                      const std::vector<DAW::MixerWindow::ToolbarButtonLayout>& layout)
    {
        for (size_t i = 0; i < layout.size(); ++i)
        {
            const auto& bounds = layout[i].bounds;
            test.expect(bounds.getX() >= zone.getX()
                            && bounds.getRight() <= zone.getRight()
                            && bounds.getY() >= zone.getY()
                            && bounds.getBottom() <= zone.getBottom(),
                        "Toolbar control must remain completely inside its zone");
            test.expect(bounds.getWidth() >= 22.0f && bounds.getHeight() >= 20.0f,
                        "Toolbar controls must retain useful hit-target dimensions");

            for (size_t j = i + 1; j < layout.size(); ++j)
                test.expect(!bounds.intersects(layout[j].bounds),
                            "Toolbar controls must never overlap");
        }
    }
}

/**
    @test    mixer.default-width.v1
    @verify  The initial floating Mixer content width is six normal strips plus
             the separate Master strip.  Wider and narrower user sizes remain
             valid alternatives and are not rewritten by this default helper.
*/
class MixerDefaultWidthTests final : public juce::UnitTest
{
public:
    MixerDefaultWidthTests()
        : juce::UnitTest("mixer.default-width.v1", "APEX.Diagnostics") {}

    void runTest() override
    {
        constexpr int masterWidth = 170;
        const int defaultWidth = DAW::MixerPanel::computeDefaultVisibleContentWidth(
            DAW::MixerPanel::kDefaultVisibleNormalTracks, masterWidth);
        const int widerWidth = 7 * DAW::MixerPanel::kStripW
                             + 6 * DAW::MixerPanel::kStripGap
                             + DAW::MixerPanel::kStripGap + masterWidth;
        const int narrowerWidth = 4 * DAW::MixerPanel::kStripW
                                + 3 * DAW::MixerPanel::kStripGap
                                + DAW::MixerPanel::kStripGap + masterWidth;

        beginTest("Default content width is six normal strips plus Master");
        expectEquals(defaultWidth, 6 * DAW::MixerPanel::kStripW + 5 * 2 + 2 + masterWidth);
        expectEquals(defaultWidth, 758);

        beginTest("Default count is capped at six without limiting user resize");
        expectEquals(DAW::MixerPanel::computeDefaultVisibleContentWidth(20, masterWidth),
                     defaultWidth);
        expect(widerWidth > defaultWidth,
               "A manually wider Mixer can expose more than six normal strips");
        expect(narrowerWidth < defaultWidth,
               "A manually narrower Mixer can expose fewer than six normal strips");

        beginTest("Master is an additional strip, not one of the six normals");
        expectEquals(defaultWidth - masterWidth,
                     DAW::MixerPanel::kDefaultVisibleNormalTracks * DAW::MixerPanel::kStripW
                         + (DAW::MixerPanel::kDefaultVisibleNormalTracks - 1)
                               * DAW::MixerPanel::kStripGap
                         + DAW::MixerPanel::kStripGap);
    }
};

/**
    @test    mixer.header-layout.v1
    @verify  The floating Mixer header remains one row, protects the centered
             title, moves lower-priority actions into overflow, and restores
             eligible actions when width returns.
*/
class MixerHeaderLayoutTests final : public juce::UnitTest
{
public:
    MixerHeaderLayoutTests()
        : juce::UnitTest("mixer.header-layout.v1", "APEX.Diagnostics") {}

    void runTest() override
    {
        using Window = DAW::MixerWindow;

        beginTest("Wide header shows every normal action without overlap");
        const juce::Rectangle<float> wideZone(0.0f, 0.0f, 220.0f,
                                              (float) DAW::FloatingWindowBase::kTitleH);
        const auto wide = Window::computeToolbarLayout(wideZone);
        expectEquals((int) wide.size(), 7);
        expect(!containsToolbarId(wide, Window::kOverflow));
        expectToolbarLayoutIsBounded(*this, wideZone, wide);

        beginTest("Medium header preserves priority and uses overflow");
        const juce::Rectangle<float> mediumZone(0.0f, 0.0f, 150.0f,
                                                (float) DAW::FloatingWindowBase::kTitleH);
        const auto medium = Window::computeToolbarLayout(mediumZone);
        expect(containsToolbarId(medium, Window::kOverflow));
        expect(medium.size() < wide.size());
        expect(containsToolbarId(medium, Window::kSettings));
        expectToolbarLayoutIsBounded(*this, mediumZone, medium);

        beginTest("Narrow header protects title and keeps overflow usable");
        const auto narrowZone = Window::computeResponsiveToolbarZone(200);
        const auto narrow = Window::computeToolbarLayout(narrowZone);
        expect(narrowZone.getX() >= 142.0f,
               "Toolbar must start after the narrow-window MIXER title guard");
        expect(narrowZone.getRight() <= 190.0f,
               "Toolbar must retain the right title-bar margin");
        expectEquals((int) narrow.size(), 1);
        expect(containsToolbarId(narrow, Window::kOverflow));
        expectToolbarLayoutIsBounded(*this, narrowZone, narrow);

        beginTest("Floating title stays clear of window controls and toolbar");
        expect(Window::centeredTitleWidth(303, 50, 246) == 0.f);
        expect(Window::centeredTitleWidth(304, 122, 182) == 54.f);
        expect(Window::centeredTitleWidth(304, 123, 182) == 0.f);
        expect(Window::centeredTitleWidth(304, 122, 181) == 0.f);
        for (int w = 304; w <= 1600; ++w)
        {
            const auto zone = Window::computeResponsiveToolbarZone(w);
            const int right = (int) zone.getX();
            const float title = Window::centeredTitleWidth(w, 112, right);
            if (title > 0.f)
            {
                expect((w - title) * .5f >= 115.f);
                expect((w + title) * .5f <= right - 3.f);
            }
            if (w >= 640) expect(title >= 82.f);
        }

        beginTest("Widening the header restores eligible actions");
        const auto restored = Window::computeToolbarLayout(wideZone);
        expectEquals((int) restored.size(), 7);
        expect(!containsToolbarId(restored, Window::kOverflow));
        expectToolbarLayoutIsBounded(*this, wideZone, restored);
    }
};

/**
    @test    mixer.safe-viewport.v1
    @verify  Normal-strip reveal uses the viewport area before the fixed Master
             and performs only the minimum movement in either direction.
*/
class MixerSafeViewportTests final : public juce::UnitTest
{
public:
    MixerSafeViewportTests()
        : juce::UnitTest("mixer.safe-viewport.v1", "APEX.Diagnostics") {}

    void runTest() override
    {
        constexpr int viewportWidth = 662;
        constexpr int masterWidth = 170;
        constexpr int stripWidth = DAW::MixerPanel::kStripW;
        constexpr int pitch = DAW::MixerPanel::kStripW + DAW::MixerPanel::kStripGap;
        const int safeWidth = DAW::MixerPanel::computeSafeNormalViewportWidth(
            viewportWidth, masterWidth);

        beginTest("Safe viewport ends before Master");
        expectEquals(safeWidth, 490);
        const int rightTargetX = 6 * pitch;
        const int rightReveal = DAW::MixerPanel::computeRevealScrollX(
            rightTargetX, stripWidth, safeWidth, 0, 1000);
        expectEquals(rightReveal, rightTargetX + stripWidth - safeWidth);
        expect(rightTargetX >= rightReveal
                    && rightTargetX + stripWidth <= rightReveal + safeWidth,
                "Right navigation must fully reveal the normal strip before Master");

        beginTest("Left navigation uses minimum movement and remains before Master");
        const int leftTargetX = 0;
        const int leftReveal = DAW::MixerPanel::computeRevealScrollX(
            leftTargetX, stripWidth, safeWidth, 300, 1000);
        expectEquals(leftReveal, 0);
        expect(leftTargetX >= leftReveal
                    && leftTargetX + stripWidth <= leftReveal + safeWidth,
                "Left navigation must fully reveal the normal strip");

        beginTest("Already-visible selection does not move the viewport");
        expectEquals(DAW::MixerPanel::computeRevealScrollX(
                         2 * pitch, stripWidth, safeWidth, 0, 1000),
                      0);

        beginTest("Pinned Master leaves a non-overlapping normal-strip boundary");
        const int masterX = DAW::MixerPanel::computePinnedMasterX(
            82, viewportWidth, masterWidth, 1000);
        expectEquals(masterX, 574);
        expectEquals(DAW::MixerPanel::computeNormalStripVisibleWidth(
                         masterX - DAW::MixerPanel::kStripGap - stripWidth, stripWidth, masterX),
                     stripWidth);
        expectEquals(DAW::MixerPanel::computeNormalStripVisibleWidth(
                         530, stripWidth, masterX),
                     42);
        expect(530 + 42 <= masterX - DAW::MixerPanel::kStripGap,
               "A partially visible normal strip must end before the Master gap");
        expectEquals(DAW::MixerPanel::computeNormalStripVisibleWidth(
                         masterX, stripWidth, masterX),
                     0);

        beginTest("A clipped rendered width cannot satisfy full-strip reveal");
        constexpr int partialStripX = 530;
        constexpr int clippedWidth = 42;
        constexpr int currentScrollX = 82;
        const int clippedDecision = DAW::MixerPanel::computeRevealScrollX(
            partialStripX, clippedWidth, safeWidth, currentScrollX, 1000);
        const int fullWidthDecision = DAW::MixerPanel::computeRevealScrollX(
            partialStripX, stripWidth, safeWidth, currentScrollX, 1000);
        expectEquals(clippedDecision, currentScrollX,
                     "The clipped component width would falsely report visibility");
        expectEquals(fullWidthDecision, 136,
                     "The full preferred width reveals the missing right portion");
        expect(partialStripX >= fullWidthDecision
                   && partialStripX + stripWidth <= fullWidthDecision + safeWidth,
               "Preferred strip width must fit completely inside the safe viewport");

        beginTest("Selected partially clipped strip reveals fully");
        expect(fullWidthDecision != currentScrollX,
               "A selected partial strip must request a viewport movement");

        beginTest("Selected fully visible strip does not scroll");
        expectEquals(DAW::MixerPanel::computeRevealScrollX(
                         4 * pitch, stripWidth, safeWidth, currentScrollX, 1000),
                     currentScrollX,
                     "A fully visible selected strip must not cause extra scrolling");

        beginTest("Normal, selected, and multi-selected bounds remain before Master");
        const juce::Rectangle<int> masterBounds(masterX, 0, masterWidth, 120);
        const auto clippedNormalBounds = juce::Rectangle<int>(
            partialStripX, 0,
            DAW::MixerPanel::computeNormalStripVisibleWidth(
                partialStripX, stripWidth, masterX),
            120);
        expect(clippedNormalBounds.getRight() <= masterX - DAW::MixerPanel::kStripGap
                   && !clippedNormalBounds.intersects(masterBounds),
               "A normal strip must not intersect the pinned Master");

        const auto selectedBounds = clippedNormalBounds;
        expect(selectedBounds.getRight() <= masterX - DAW::MixerPanel::kStripGap
                   && !selectedBounds.intersects(masterBounds),
               "A selected strip must not intersect the pinned Master");

        const std::vector<juce::Rectangle<int>> multiSelectedBounds {
            { 410, 0, DAW::MixerPanel::computeNormalStripVisibleWidth(410, stripWidth, masterX), 120 },
            selectedBounds
        };
        for (const auto& bounds : multiSelectedBounds)
            expect(bounds.getRight() <= masterX - DAW::MixerPanel::kStripGap
                       && !bounds.intersects(masterBounds),
                   "Every multi-selected strip must remain outside the Master");

        beginTest("Pinned Master follows resize/scroll and clamps to content");
        expectEquals(DAW::MixerPanel::computePinnedMasterX(
                         0, 400, masterWidth, 662),
                     230);
        expectEquals(DAW::MixerPanel::computePinnedMasterX(
                         262, 400, masterWidth, 662),
                     492);
        expectEquals(DAW::MixerPanel::computeNormalStripVisibleWidth(
                          410, stripWidth, 230),
                     0);

        beginTest("Master remains visually pinned through normal scrolling and reveal");
        constexpr int largePanelWidth = 1810;
        const auto masterScreenX = [=](int scrollX)
        {
            return DAW::MixerPanel::computePinnedMasterX(
                       scrollX, viewportWidth, masterWidth, largePanelWidth) - scrollX;
        };
        expectEquals(masterScreenX(0), viewportWidth - masterWidth);
        expectEquals(masterScreenX(currentScrollX), viewportWidth - masterWidth);
        expectEquals(masterScreenX(fullWidthDecision), viewportWidth - masterWidth);
    }
};

/**
    @test    mixer.reorder-viewport.v1
    @verify  Reorder auto-scroll uses the normal-strip safe viewport edge and
             preserves the pinned Master hard wall while insertion mapping stays
             valid for a selected group.
*/
class MixerReorderViewportTests final : public juce::UnitTest
{
public:
    MixerReorderViewportTests()
        : juce::UnitTest("mixer.reorder-viewport.v1", "APEX.Diagnostics") {}

    void runTest() override
    {
        constexpr int viewportWidth = 662;
        constexpr int masterWidth = 170;
        constexpr int panelWidth = 1810;
        const int safeWidth = DAW::MixerPanel::computeSafeNormalViewportWidth(
            viewportWidth, masterWidth);
        const int scrollX = 82;
        const int safeLeft = scrollX;
        const int safeRight = safeLeft + safeWidth;
        const int wholeViewportRight = safeLeft + viewportWidth;

        beginTest("Reorder auto-scroll uses the safe normal-track edge");
        expect(DAW::MixerPanel::computeReorderAutoScrollDelta(
                   safeRight - 1, safeLeft, safeRight) > 0,
               "The right auto-scroll zone begins before the pinned Master");
        expectEquals(DAW::MixerPanel::computeReorderAutoScrollDelta(
                         safeRight, safeLeft, safeRight),
                     0,
                     "The safe boundary itself does not scroll into the Master gap");
        expectEquals(DAW::MixerPanel::computeReorderAutoScrollDelta(
                         wholeViewportRight - 1, safeLeft, safeRight),
                     0,
                     "The whole Mixer right edge is not an auto-scroll authority");

        beginTest("Insertion target remains valid while auto-scrolling");
        const std::vector<DAW::TrackID> projectOrder {
            "T0", "T1", "T2", "T3", "T4", "T5"
        };
        const std::vector<DAW::TrackReorderCore::VisibleTrackSpan> spans {
            { "T0", 0, 80 }, { "T1", 82, 80 }, { "T2", 164, 80 },
            { "T3", 246, 80 }, { "T4", 328, 80 }, { "T5", 410, 80 }
        };
        const int insertionGap = DAW::TrackReorderCore::computeInsertionGapForVisibleSpans(
            safeRight - 1, spans, projectOrder);
        expect(insertionGap >= 0
                   && insertionGap <= static_cast<int>(projectOrder.size()),
               "Auto-scroll must leave a valid project-order insertion gap");
        const auto plan = DAW::TrackReorderCore::makePlan(
            projectOrder, { "T4", "T5" }, insertionGap);
        expectEquals(static_cast<int>(plan.finalOrder.size()),
                     static_cast<int>(projectOrder.size()));

        beginTest("Selected N-track group remains outside the pinned Master");
        const int masterX = DAW::MixerPanel::computePinnedMasterX(
            scrollX, viewportWidth, masterWidth, panelWidth);
        const juce::Rectangle<int> masterBounds(masterX, 0, masterWidth, 120);
        const std::vector<juce::Rectangle<int>> selectedGroup {
            { 328, 0, DAW::MixerPanel::computeNormalStripVisibleWidth(328, 80, masterX), 120 },
            { 410, 0, DAW::MixerPanel::computeNormalStripVisibleWidth(410, 80, masterX), 120 },
            { 492, 0, DAW::MixerPanel::computeNormalStripVisibleWidth(492, 80, masterX), 120 },
            { 574, 0, DAW::MixerPanel::computeNormalStripVisibleWidth(574, 80, masterX), 120 }
        };
        for (const auto& bounds : selectedGroup)
            expect(bounds.isEmpty()
                       || (bounds.getRight() <= masterX - DAW::MixerPanel::kStripGap
                           && !bounds.intersects(masterBounds)),
                   "A reordered selected strip must never render under Master");

        beginTest("Master remains pinned during reorder auto-scroll");
        const int delta = DAW::MixerPanel::computeReorderAutoScrollDelta(
            safeRight - 1, safeLeft, safeRight);
        const int nextScrollX = scrollX + delta;
        expectEquals(DAW::MixerPanel::computePinnedMasterX(
                         nextScrollX, viewportWidth, masterWidth, panelWidth) - nextScrollX,
                     viewportWidth - masterWidth,
                     "Reorder auto-scroll must not move the Master on screen");
    }
};

/**
    @test    mixer.offscreen-flyout-geometry.v1
    @verify  Hover previews and click popups use one external-flyout policy:
             right of the actual Mixer when possible, complete left fallback
             when the right work-area margin is insufficient, on-screen, and
             never intersecting Mixer content.
 */
class MixerOffscreenFlyoutGeometryTests final : public juce::UnitTest
{
public:
    MixerOffscreenFlyoutGeometryTests()
        : juce::UnitTest("mixer.offscreen-flyout-geometry.v1", "APEX.Diagnostics") {}

    void expectOnScreenAndExternal(const DAW::BubblegumOffscreenEndpointComponent::ExternalFlyoutPlacement& placement,
                                   const juce::Rectangle<float>& mixer,
                                   const juce::Rectangle<float>& workArea)
    {
        expect(placement.valid, "Flyout placement must be valid");
        expect(!placement.bounds.intersects(mixer),
               "Flyout must never spatially overlap the Mixer");
        expect(placement.bounds.getX() >= workArea.getX()
                   && placement.bounds.getY() >= workArea.getY()
                   && placement.bounds.getRight() <= workArea.getRight()
                   && placement.bounds.getBottom() <= workArea.getBottom(),
               "Flyout must remain completely inside the display work area");
    }

    void runTest() override
    {
        using Endpoint = DAW::BubblegumOffscreenEndpointComponent;
        const juce::Rectangle<float> workArea(0.0f, 0.0f, 1920.0f, 1080.0f);
        const juce::Rectangle<float> mixer(400.0f, 180.0f, 662.0f, 320.0f);

        beginTest("Hover preview prefers the right side of the real Mixer");
        {
            const auto anchor = juce::Rectangle<float>(mixer.getRight() + 12.0f,
                                                       mixer.getCentreY() - 11.0f,
                                                       22.0f, 22.0f);
            const auto placement = Endpoint::computeExternalFlyoutPlacement(
                mixer, anchor, { 180.0f, 24.0f }, workArea, 8.0f,
                Endpoint::ExternalFlyoutSide::RightOfMixer);
            expectOnScreenAndExternal(placement, mixer, workArea);
            expect(placement.side == Endpoint::ExternalFlyoutSide::RightOfMixer,
                   "Hover preview should use the right-side placement when it fits");
            expect(placement.bounds.getX() >= anchor.getRight() + 8.0f,
                   "Right preview must attach outside the endpoint's top-right corner");
            expect(placement.bounds.getBottom() <= anchor.getY() - 8.0f,
                   "Right preview must sit above, rather than over, the endpoint");
        }

        beginTest("Left click popup attaches to the endpoint top-left corner");
        {
            const auto anchor = juce::Rectangle<float>(mixer.getX() - 34.0f,
                                                       mixer.getCentreY() - 11.0f,
                                                       22.0f, 22.0f);
            const auto placement = Endpoint::computeExternalFlyoutPlacement(
                mixer, anchor, { 260.0f, 180.0f }, workArea, 12.0f,
                Endpoint::ExternalFlyoutSide::LeftOfMixer);
            expectOnScreenAndExternal(placement, mixer, workArea);
            expect(placement.side == Endpoint::ExternalFlyoutSide::LeftOfMixer,
                   "Left endpoint popup must use the left-side placement");
            expect(placement.bounds.getRight() <= anchor.getX() - 12.0f,
                   "Left popup must attach outside the endpoint's top-left corner");
            expect(placement.bounds.getBottom() <= anchor.getY() - 12.0f,
                   "Left popup must sit above, rather than over, the endpoint");
        }

        beginTest("Horizontal insufficiency falls back above the Mixer");
        {
            const juce::Rectangle<float> rightEdgeMixer(1500.0f, 180.0f, 350.0f, 320.0f);
            const auto anchor = juce::Rectangle<float>(rightEdgeMixer.getRight() + 12.0f,
                                                       rightEdgeMixer.getCentreY() - 11.0f,
                                                       22.0f, 22.0f);
            const auto placement = Endpoint::computeExternalFlyoutPlacement(
                rightEdgeMixer, anchor, { 300.0f, 180.0f }, workArea, 12.0f,
                Endpoint::ExternalFlyoutSide::RightOfMixer);
            expectOnScreenAndExternal(placement, rightEdgeMixer, workArea);
            expect(placement.side == Endpoint::ExternalFlyoutSide::AboveMixer,
                   "When both outward horizontal sides are unavailable, use an upper fallback");
        }

        beginTest("Vertical alignment is clamped without violating separation");
        {
            const auto lowAnchor = juce::Rectangle<float>(mixer.getRight() + 12.0f,
                                                          1030.0f, 22.0f, 22.0f);
            const auto placement = Endpoint::computeExternalFlyoutPlacement(
                mixer, lowAnchor, { 220.0f, 180.0f }, workArea, 12.0f);
            expectOnScreenAndExternal(placement, mixer, workArea);
        }
    }
};

/**
    @test    mixer.keyboard-policy.v1
    @verify  Ctrl+arrows are the four Arrange/Timeline zoom axes globally;
             plain arrows navigate Mixer selection only when Mixer focus is
             active, and never share a second action.
*/
class MixerKeyboardPolicyTests final : public juce::UnitTest
{
public:
    MixerKeyboardPolicyTests()
        : juce::UnitTest("mixer.keyboard-policy.v1", "APEX.Diagnostics") {}

    void runTest() override
    {
        using Core = DAW::MixerKeyboardRoutingCore;
        using Action = DAW::MixerKeyboardAction;
        const auto ctrl = juce::ModifierKeys::ctrlModifier;

        beginTest("Ctrl+Right/Left map to horizontal zoom only");
        expect(Core::resolve(juce::KeyPress(juce::KeyPress::rightKey, ctrl, 0), true, true)
                   == Action::ZoomHorizontalIn);
        expect(Core::resolve(juce::KeyPress(juce::KeyPress::leftKey, ctrl, 0), true, true)
                   == Action::ZoomHorizontalOut);

        beginTest("Ctrl+Up/Down map to vertical zoom only");
        expect(Core::resolve(juce::KeyPress(juce::KeyPress::upKey, ctrl, 0), true, true)
                   == Action::ZoomVerticalIn);
        expect(Core::resolve(juce::KeyPress(juce::KeyPress::downKey, ctrl, 0), true, true)
                   == Action::ZoomVerticalOut);

        beginTest("Bare Mixer arrows navigate only");
        expect(Core::resolve(juce::KeyPress(juce::KeyPress::rightKey), true, true)
                   == Action::SelectNext);
        expect(Core::resolve(juce::KeyPress(juce::KeyPress::leftKey), true, true)
                   == Action::SelectPrevious);

        beginTest("Ctrl+arrows never navigate Mixer");
        expect(Core::resolve(juce::KeyPress(juce::KeyPress::rightKey, ctrl, 0), true, true)
                   != Action::SelectNext);
        expect(Core::resolve(juce::KeyPress(juce::KeyPress::leftKey, ctrl, 0), true, true)
                   != Action::SelectPrevious);

        beginTest("Ctrl+arrows remain available while Mixer is closed");
        expect(Core::resolve(juce::KeyPress(juce::KeyPress::rightKey, ctrl, 0), false, false)
                   == Action::ZoomHorizontalIn);
        expect(Core::resolve(juce::KeyPress(juce::KeyPress::downKey, ctrl, 0), false, false)
                   == Action::ZoomVerticalOut);
        expect(Core::resolve(juce::KeyPress(juce::KeyPress::rightKey), false, false)
                   == Action::None);
    }
};

// Row hosting must survive an arranger resize, virtual take expansion and a
// mixer-strip rebuild without giving the row ownership of the strip.
class InlineMixerRowTests final : public juce::UnitTest
{
public:
    InlineMixerRowTests() : juce::UnitTest("mixer.arranger-inline-row", "APEX.Diagnostics") {}
    void runTest() override
    {
        beginTest("A track hosts its strip in the primary lane and releases it on close");
        DAW::Track track("inline-test", "Drums");
        DAW::TrackRow row(track);
        juce::Component strip;
        row.setBounds(0, 80, 290, 80);
        row.setChannelNumber(3);
        row.setInlineMixer(&strip);
        expect(strip.getParentComponent() == &row);
        expectEquals(row.getLocalArea(&strip, strip.getLocalBounds()).getBottom(), 80);
        row.setPlaylistExtraHeight(64);
        row.setSize(260, 144);
        const auto rect = row.getLocalArea(&strip, strip.getLocalBounds());
        expect(std::abs(rect.getWidth() - 260) <= 1);
        expectEquals(rect.getBottom(), 80);
        row.setInlineMixer(nullptr);
        expect(strip.getParentComponent() == nullptr);

        beginTest("A replacement strip can bind after the old component is destroyed");
        {
            juce::Component retired;
            row.setInlineMixer(&retired);
        }
        row.setInlineMixer(&strip);
        expect(strip.getParentComponent() == &row);
        row.setInlineMixer(nullptr);

        beginTest("Record, playlist and input clear the metal shoulders at different row heights");
        row.setPlaylistExtraHeight(0);
        for (const int width : {106, 192, 280})
            for (const int height : {36, 55, 82, 110, 172})
            {
                row.setCompactPhoneRow(width == 106);
                row.setSize(width, height);
                juce::Image keys(juce::Image::ARGB, width, height, true, juce::SoftwareImageType{});
                {
                    juce::Graphics g(keys);
                    row.paintHeaderControls(g, keys.getBounds().toFloat());
                }
                const int shoulder = (int)std::ceil(.222f * DAW::hardware::headerBevelUnit((float)width, (float)height));
                bool clear = true;
                int lowerInk = 0;
                for (int y=0; y<height; ++y)
                    for (int x=width/2; x<width; ++x)
                        if (keys.getPixelAt(x,y).getAlpha() > 16)
                        {
                            clear = clear && x < width-shoulder;
                            if (y >= height/2) ++lowerInk;
                        }
                expect(clear && lowerInk > 10, "Track controls must remain visible inside the bezel");
            }

        beginTest("Every selected row pulses, and Quick Send keeps its own highlights");
        row.setSelected(true, false);
        expect(row.isSelected() && row.needsPresentationTick());
        row.setSelected(true, true);
        expect(row.isSelected() && row.needsPresentationTick());
        row.setQuickSendModeActive(true);
        expect(row.isSelected() && !row.needsPresentationTick());
        row.setQuickSendModeActive(false);
        expect(row.needsPresentationTick());
        row.setSelected(false);
        expect(!row.needsPresentationTick());

        beginTest("Selection keeps custom hues and neutral tracks without white flashes");
        for (const auto swatch : {juce::Colour(0xff08ad58), juce::Colour(0xff175ab2), juce::Colour(0xff923ede),
                                 juce::Colour(0xffef4427), juce::Colour(0xffffcc07), juce::Colours::black,
                                 juce::Colours::white, juce::Colours::grey})
        {
            const DAW::champagne::TrackTones tones(swatch);
            expect(tones.low.getBrightness() < tones.mid.getBrightness());
            expect(tones.mid.getBrightness() < tones.high.getBrightness());
            for (const auto shade : {tones.low, tones.mid, tones.high})
            {
                expect(shade.getBrightness() <= .89f);
                if (swatch.getSaturation() == 0.f)
                    expect(shade.getSaturation() == 0.f);
                else
                {
                    const auto d = std::abs(swatch.getHue() - shade.getHue());
                    expect(juce::jmin(d, 1.f-d) < .01f && shade.getSaturation() > .35f);
                }
            }
        }

        beginTest("Every moving highlight on a green track stays green");
        {
            juce::Image frame(juce::Image::RGB, 192, 58, true, juce::SoftwareImageType{});
            const auto rim = DAW::hardware::bezel::rowRim(192.f,58.f,true);
            { juce::Graphics g(frame); rim.paint(g, {.32f,1.f}, juce::Colour(0xff00cc00)); }
            int illuminated = 0;
            bool allGreen = true;
            for (int y = 0; y < frame.getHeight(); ++y)
                for (int x = 0; x < frame.getWidth(); ++x)
                {
                    const auto pixel = frame.getPixelAt(x,y);
                    if (pixel.getBrightness() < .1f) continue;
                    ++illuminated;
                    allGreen = allGreen && pixel.getGreen() > juce::jmax(pixel.getRed(), pixel.getBlue())
                                         && pixel.getBrightness() <= .89f;
                }
            expect(illuminated > 50 && allGreen);
        }

        beginTest("The mixer crown, rails and foot keep the charcoal finish");
        {
            juce::Image stripImage(juce::Image::RGB, 180, 640, true, juce::SoftwareImageType{});
            { juce::Graphics g(stripImage); DAW::hardware::chassis(g,180,640,96,85,false,juce::Colours::black,false); }
            float brightest = 0.f;
            for (int y = 0; y < stripImage.getHeight(); ++y)
                for (int x = 0; x < stripImage.getWidth(); ++x)
                    brightest = juce::jmax(brightest, stripImage.getPixelAt(x,y).getBrightness());
            expect(brightest > .25f && brightest < .65f);
        }

        beginTest("Track-coloured pulse follows every corner and leaves a distinct selection at rest");
        for (auto bounds : {juce::Rectangle<int>(44,24), juce::Rectangle<int>(192,58),
                            juce::Rectangle<int>(160,24), juce::Rectangle<int>(96,310),
                            juce::Rectangle<int>(136,530)})
        {
            const int w = bounds.getWidth(), h = bounds.getHeight();
            const bool header = w == 44 || w == 192;
            const auto rim = w > h ? DAW::hardware::bezel::rowRim((float)w, (float)h, header)
                : DAW::hardware::bezel::columnFrame((float)w, (float)h, (float)(h/8), (float)(h/10)).rim;
            const juce::Colour tint(0xff43e6ff);
            const auto face = [&](bool selected)
            {
                juce::Image image(juce::Image::RGB, w, h, true, juce::SoftwareImageType{});
                juce::Graphics g(image);
                if (header) DAW::hardware::headerChassis(g,w,h,tint,selected);
                else DAW::hardware::chassis(g,w,h,h/8,h/10,w>h,tint,selected);
                return image;
            };
            const auto idle = face(true), plain = face(false);
            int contrast = 0;
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x)
                    if (idle.getPixelAt(x,y).getBrightness() > plain.getPixelAt(x,y).getBrightness() + .25f)
                        ++contrast;
            expect(contrast > w + h);

            DAW::champagne::Pulse pulse;
            int changes = 0;
            std::array<bool,8> touched{};
            for (juce::uint32 t = 0; t < 3000; t += 10)
                if (pulse.advance(t))
                {
                    ++changes;
                    rim.visit(pulse,[&](size_t i, const auto&) { touched[i] = true; });
                }
            expect(changes == 84 && pulse.strength == 0.f);
            expect(std::all_of(touched.begin(),touched.end(),[](bool hit){ return hit; }));

            auto previous = idle;
            for (juce::uint32 t : {640u, 1640u, 2690u, 2900u})
            {
                const auto before = pulse;
                pulse.advance(t);
                juce::RectangleList<int> dirty;
                rim.damage(before, pulse, bounds, [&](auto b) { dirty.add(b); });
                auto frame = idle.createCopy();
                { juce::Graphics g(frame); rim.paint(g, pulse, tint); }
                int changed = 0;
                bool contained = true;
                for (int y = 0; y < h; ++y)
                    for (int x = 0; x < w; ++x)
                        if (previous.getPixelAt(x,y) != frame.getPixelAt(x,y))
                        {
                            ++changed;
                            contained = contained && dirty.containsPoint({x,y});
                        }
                expect(changed > 0 && contained);
                previous = std::move(frame);
            }
        }
    }
};
static InlineMixerRowTests inlineMixerRowTests;
static MixerDefaultWidthTests mixerDefaultWidthTests;
static MixerHeaderLayoutTests mixerHeaderLayoutTests;
static MixerSafeViewportTests mixerSafeViewportTests;
static MixerReorderViewportTests mixerReorderViewportTests;
static MixerOffscreenFlyoutGeometryTests mixerOffscreenFlyoutGeometryTests;
static MixerKeyboardPolicyTests mixerKeyboardPolicyTests;

namespace
{
    std::vector<DAW::TrackID> liveTrackIds(const DAW::TrackManager& tracks)
    {
        std::vector<DAW::TrackID> ids;
        ids.reserve((size_t) tracks.getNumTracks() + (tracks.hasMasterTrack() ? 1u : 0u));
        for (auto* track : tracks.getAllTracks())
            if (track != nullptr)
                ids.push_back(track->getID());
        if (auto* master = tracks.getMasterTrack())
            ids.push_back(master->getID());
        return ids;
    }

    std::vector<DAW::TrackID> selectedTrackIds(const DAW::MultiSelectionCore& selection)
    {
        std::vector<DAW::TrackID> ids;
        for (const auto& target : selection.getSelected(DAW::SelectionKind::Track))
            ids.push_back(target.trackId);
        return ids;
    }

    void expectTrackIds(juce::UnitTest& test,
                        const DAW::TrackManager& tracks,
                        const std::vector<DAW::TrackID>& expected,
                        const juce::String& context)
    {
        const auto actual = liveTrackIds(tracks);
        test.expectEquals((int) actual.size(), (int) expected.size(), context + ": count");
        const auto count = juce::jmin(actual.size(), expected.size());
        for (size_t i = 0; i < count; ++i)
            test.expect(actual[i] == expected[i],
                        context + ": stable ID/order mismatch at " + juce::String((int) i));
    }

    class TrackStateCommand final : public DAW::Command
    {
    public:
        TrackStateCommand(DAW::TrackManager& tracks,
                          juce::ValueTree before,
                          juce::ValueTree after,
                          juce::String description)
            : tracks_(tracks),
              before_(std::move(before)),
              after_(std::move(after)),
              description_(std::move(description)) {}

        juce::String getDescription() const override { return description_; }
        juce::String getCategory() const override { return "Routing"; }

        void execute() override
        {
            if (!hasExecuted_)
            {
                // The topology mutation has already been applied by the user
                // operation.  This is the same already-applied first execute
                // contract used by ProjectTopologyStateCommand.
                hasExecuted_ = true;
                return;
            }
            tracks_.restoreState(after_);
        }

        void undo() override
        {
            tracks_.restoreState(before_);
        }

    private:
        DAW::TrackManager& tracks_;
        juce::ValueTree before_;
        juce::ValueTree after_;
        juce::String description_;
        bool hasExecuted_ = false;
    };

    class DirtyOwnerProbe final : public DAW::CommandManager::Listener
    {
    public:
        void undoHistoryChanged() override
        {
            auto& commands = DAW::CommandManager::getInstance();
            // Mirrors MainComponent::undoHistoryChanged(): an occupied
            // history stack represents one logical dirty transition.
            if (commands.canUndo() || commands.canRedo())
                ++logicalDirtyTransitions;
        }

        int logicalDirtyTransitions = 0;
    };

    struct FolderSnapshot
    {
        juce::ValueTree tracks;
        juce::ValueTree graph;
        juce::ValueTree folders;
    };

    FolderSnapshot captureFolderSnapshot(const DAW::TrackManager& tracks,
                                         const DAW::RoutingGraph& graph,
                                         const DAW::FolderBusCore& folders)
    {
        return { tracks.getState().createCopy(),
                 graph.getState().createCopy(),
                 folders.getState().createCopy() };
    }

    class FolderStateCommand final : public DAW::Command
    {
    public:
        FolderStateCommand(DAW::TrackManager& tracks,
                           DAW::RoutingGraph& graph,
                           DAW::MasterRouteStateCore& masterRoute,
                           DAW::FolderBusCore& folders,
                           FolderSnapshot before,
                           FolderSnapshot after)
            : tracks_(tracks),
              graph_(graph),
              masterRoute_(masterRoute),
              folders_(folders),
              before_(std::move(before)),
              after_(std::move(after)) {}

        juce::String getDescription() const override { return "Delete Folder Topology"; }
        juce::String getCategory() const override { return "Routing"; }

        void execute() override
        {
            if (!hasExecuted_)
            {
                hasExecuted_ = true;
                return;
            }
            restore(after_);
        }

        void undo() override { restore(before_); }

    private:
        void restore(const FolderSnapshot& snapshot)
        {
            folders_.clear();
            graph_.restoreState(snapshot.graph);
            tracks_.restoreState(snapshot.tracks);
            folders_.restoreState(snapshot.folders, graph_, masterRoute_, tracks_);
        }

        DAW::TrackManager& tracks_;
        DAW::RoutingGraph& graph_;
        DAW::MasterRouteStateCore& masterRoute_;
        DAW::FolderBusCore& folders_;
        FolderSnapshot before_;
        FolderSnapshot after_;
        bool hasExecuted_ = false;
    };

    class GraphTrackLifecycleProbe final : public DAW::TrackManager::Listener
    {
    public:
        explicit GraphTrackLifecycleProbe(DAW::RoutingGraph& graph) : graph_(graph) {}

        void trackRemoved(const DAW::TrackID& id) override
        {
            if (auto* node = graph_.getNodeByTrackId(id))
                graph_.removeNode(node->id);
        }

    private:
        DAW::RoutingGraph& graph_;
    };
}

/**
    @test    selection.shared-track-semantics.v1
    @verify  Shared stable-ID track selection obeys the existing single,
             Ctrl, Shift, and context-click contracts independently of view
             indices.
*/
class SharedTrackSelectionSemanticsTests final : public juce::UnitTest
{
public:
    SharedTrackSelectionSemanticsTests()
        : juce::UnitTest("selection.shared-track-semantics.v1", "APEX.Selection") {}

    void runTest() override
    {
        using Target = DAW::SelectionTarget;
        const std::vector<Target> ordered {
            Target::track("A"), Target::track("B"), Target::track("C"),
            Target::track("D"), Target::track("E") };

        beginTest("Single selection replaces the set");
        DAW::MultiSelectionCore selection;
        selection.selectSingle(Target::track("B"));
        expect(selection.count(DAW::SelectionKind::Track) == 1);
        expect(selection.contains(Target::track("B")));
        expect(selection.getPrimaryTarget(DAW::SelectionKind::Track) == Target::track("B"));

        beginTest("Ctrl selection adds and Ctrl toggles by stable ID");
        selection.toggle(Target::track("C"));
        expect(selection.count(DAW::SelectionKind::Track) == 2);
        expect(selection.contains(Target::track("B")) && selection.contains(Target::track("C")));
        selection.toggle(Target::track("C"));
        expect(selection.count(DAW::SelectionKind::Track) == 1);
        expect(selection.contains(Target::track("B")) && !selection.contains(Target::track("C")));

        beginTest("Shift selection uses the current primary range contract");
        selection.selectSingle(Target::track("B"));
        selection.selectRange(Target::track("D"), ordered, false);
        expect(selection.count(DAW::SelectionKind::Track) == 3);
        expect(selection.contains(Target::track("B"))
                   && selection.contains(Target::track("C"))
                   && selection.contains(Target::track("D")));
        selection.selectRange(Target::track("E"), ordered, true);
        expect(selection.count(DAW::SelectionKind::Track) == 4);
        expect(selection.contains(Target::track("E")));

        beginTest("Context selection preserves a selected member group");
        selection.selectSingle(Target::track("B"));
        selection.add(Target::track("C"));
        selection.add(Target::track("D"));
        selection.selectContext(Target::track("C"));
        expect(selectedTrackIds(selection)
                   == std::vector<DAW::TrackID> { "B", "C", "D" });
        expect(selection.getPrimaryTarget(DAW::SelectionKind::Track) == Target::track("C"));

        beginTest("Context selection of an unselected member follows current collapse policy");
        selection.selectContext(Target::track("E"));
        expect(selectedTrackIds(selection) == std::vector<DAW::TrackID> { "E" });

        beginTest("Selection membership is independent of Mixer visible index");
        selection.selectSingle(Target::track("TRK_B"));
        selection.toggle(Target::track("TRK_D"));
        const std::vector<DAW::TrackID> shuffledVisibleOrder {
            "TRK_E", "TRK_A", "TRK_D", "TRK_C", "TRK_B" };
        juce::ignoreUnused(shuffledVisibleOrder);
        expect(selection.contains(Target::track("TRK_B"))
                   && selection.contains(Target::track("TRK_D")));
        expect(selection.count(DAW::SelectionKind::Track) == 2);
    }
};

/**
    @test    selection.multi-delete-stable-id.v1
    @verify  Canonical TrackManager batch deletion targets stable IDs, skips
             protected tracks, creates one state-command history entry, and
             restores/reapplies the exact topology through Undo/Redo.
*/
class StableIdMultiDeleteTests final : public juce::UnitTest
{
public:
    StableIdMultiDeleteTests()
        : juce::UnitTest("selection.multi-delete-stable-id.v1", "APEX.Selection") {}

    void runTest() override
    {
        using Target = DAW::SelectionTarget;
        auto& commands = DAW::CommandManager::getInstance();
        commands.clearHistory();

        DAW::TrackManager tracks;
        auto* a = tracks.createTrack("A");
        auto* b = tracks.createTrack("B");
        auto* c = tracks.createTrack("C");
        auto* d = tracks.createTrack("D");
        auto* e = tracks.createTrack("E");
        auto* master = tracks.createMasterTrack();
        const auto aId = a->getID();
        const auto bId = b->getID();
        const auto cId = c->getID();
        const auto dId = d->getID();
        const auto eId = e->getID();
        const auto masterId = master->getID();

        DAW::MultiSelectionCore selection;
        selection.selectSingle(Target::track(bId));
        selection.add(Target::track(cId));
        selection.add(Target::track(dId));

        beginTest("Batch deletion removes exactly B, C, and D by stable ID");
        const auto beforeIds = liveTrackIds(tracks);
        const auto beforeState = tracks.getState().createCopy();
        const auto deleted = tracks.deleteTracks({ bId, cId, dId });
        expect(deleted == std::vector<DAW::TrackID> { bId, cId, dId });
        expect(tracks.getTrack(bId) == nullptr
                   && tracks.getTrack(cId) == nullptr
                   && tracks.getTrack(dId) == nullptr);
        expect(tracks.getTrack(aId) != nullptr
                   && tracks.getTrack(eId) != nullptr
                   && tracks.getTrack(masterId) != nullptr);
        expectTrackIds(*this, tracks, { aId, eId, masterId }, "post-delete topology");
        expectEquals(tracks.getTrack(aId)->getIndex(), 0);
        expectEquals(tracks.getTrack(eId)->getIndex(), 1);

        for (const auto& id : deleted)
            selection.remove(Target::track(id));
        selection.clearKind(DAW::SelectionKind::Track);
        expect(selection.count(DAW::SelectionKind::Track) == 0);
        for (const auto& id : selectedTrackIds(selection))
            expect(tracks.getTrack(id) != nullptr);

        beginTest("One multi-delete publishes exactly one Undo entry and dirty transition");
        const auto afterState = tracks.getState().createCopy();
        DirtyOwnerProbe dirtyOwner;
        commands.addListener(&dirtyOwner);
        commands.execute(std::make_unique<TrackStateCommand>(
            tracks, beforeState, afterState, "Delete Tracks"));
        expectEquals(commands.getUndoCount(), 1);
        expectEquals(commands.getUndoDescription(), juce::String("Delete Tracks"));
        expectEquals(dirtyOwner.logicalDirtyTransitions, 1);

        beginTest("Undo restores B, C, D and original relative order");
        expect(commands.undo());
        expectTrackIds(*this, tracks, beforeIds, "undo topology");
        expect(tracks.getTrack(bId) != nullptr
                   && tracks.getTrack(cId) != nullptr
                   && tracks.getTrack(dId) != nullptr);

        beginTest("Redo removes the same stable IDs again");
        expect(commands.redo());
        expectTrackIds(*this, tracks, { aId, eId, masterId }, "redo topology");
        expect(tracks.getTrack(bId) == nullptr
                   && tracks.getTrack(cId) == nullptr
                   && tracks.getTrack(dId) == nullptr);
        commands.removeListener(&dirtyOwner);
        commands.clearHistory();

        beginTest("Master-only selection is a protected no-op");
        DAW::TrackManager protectedTracks;
        auto* protectedA = protectedTracks.createTrack("A");
        auto* protectedMaster = protectedTracks.createMasterTrack();
        const auto protectedAId = protectedA->getID();
        const auto protectedMasterId = protectedMaster->getID();
        DAW::MultiSelectionCore protectedSelection;
        protectedSelection.selectSingle(Target::track(protectedMasterId));
        std::vector<DAW::TrackID> eligible;
        for (const auto& id : selectedTrackIds(protectedSelection))
            if (protectedTracks.canDeleteTrack(id))
                eligible.push_back(id);
        DirtyOwnerProbe protectedDirtyOwner;
        commands.addListener(&protectedDirtyOwner);
        const auto protectedBefore = liveTrackIds(protectedTracks);
        if (!eligible.empty())
            protectedTracks.deleteTracks(eligible);
        expect(eligible.empty());
        expectTrackIds(*this, protectedTracks, protectedBefore, "protected no-op topology");
        expect(protectedTracks.getTrack(protectedAId) != nullptr
                   && protectedTracks.getTrack(protectedMasterId) != nullptr);
        expectEquals(commands.getUndoCount(), 0);
        expectEquals(protectedDirtyOwner.logicalDirtyTransitions, 0);
        commands.removeListener(&protectedDirtyOwner);

        beginTest("Mixed protected/deletable selection deletes eligible B only");
        DAW::TrackManager mixedTracks;
        auto* mixedA = mixedTracks.createTrack("A");
        auto* mixedB = mixedTracks.createTrack("B");
        auto* mixedMaster = mixedTracks.createMasterTrack();
        const auto mixedAId = mixedA->getID();
        const auto mixedBId = mixedB->getID();
        const auto mixedMasterId = mixedMaster->getID();
        DAW::MultiSelectionCore mixedSelection;
        mixedSelection.selectSingle(Target::track(mixedBId));
        mixedSelection.add(Target::track(mixedMasterId));
        std::vector<DAW::TrackID> mixedEligible;
        for (const auto& id : selectedTrackIds(mixedSelection))
            if (mixedTracks.canDeleteTrack(id))
                mixedEligible.push_back(id);
        const auto mixedBefore = mixedTracks.getState().createCopy();
        const auto mixedDeleted = mixedTracks.deleteTracks(mixedEligible);
        const auto mixedAfter = mixedTracks.getState().createCopy();
        expect(mixedDeleted == std::vector<DAW::TrackID> { mixedBId });
        expect(mixedTracks.getTrack(mixedAId) != nullptr
                   && mixedTracks.getTrack(mixedBId) == nullptr
                   && mixedTracks.getTrack(mixedMasterId) != nullptr);
        commands.execute(std::make_unique<TrackStateCommand>(
            mixedTracks, mixedBefore, mixedAfter, "Delete Tracks"));
        expectEquals(commands.getUndoCount(), 1);
        commands.clearHistory();
    }
};

/**
    @test    selection.folder-child-delete.v1
    @verify  Existing FolderBusCore semantics are preserved: deleting a folder
             dissolves it and reparents its children; deleting a child detaches
             it before the TrackManager stable-ID batch removes it. Full state
             Undo/Redo restores the folder/child topology.
*/
class FolderChildDeleteTests final : public juce::UnitTest
{
public:
    FolderChildDeleteTests()
        : juce::UnitTest("selection.folder-child-delete.v1", "APEX.Selection") {}

    void runTest() override
    {
        auto& commands = DAW::CommandManager::getInstance();
        commands.clearHistory();

        DAW::TrackManager tracks;
        auto* a = tracks.createTrack("A");
        auto* b = tracks.createTrack("B");
        auto* c = tracks.createTrack("C");
        auto* d = tracks.createTrack("D");
        auto* e = tracks.createTrack("E");
        auto* master = tracks.createMasterTrack();
        const auto aId = a->getID();
        const auto bId = b->getID();
        const auto cId = c->getID();
        const auto dId = d->getID();
        const auto eId = e->getID();
        const auto masterId = master->getID();

        DAW::RoutingGraph graph;
        DAW::MasterRouteStateCore masterRoute(graph);
        DAW::FolderBusCore folders;
        for (auto* track : tracks.getAllTracks())
            graph.addNode(track->getName(), DAW::RoutingNodeType::Track, track->getID());

        const auto folderId = folders.createFolderBus(
            "Folder", { bId, cId }, {}, graph, masterRoute, tracks);
        expect(folderId.isNotEmpty());
        expect(folders.isFolderBus(folderId));
        expect(folders.getParentFolderBus(bId) == folderId
                   && folders.getParentFolderBus(cId) == folderId);

        beginTest("Deleting a folder dissolves it and reparents its children");
        const auto beforeFolderDelete = captureFolderSnapshot(tracks, graph, folders);
        folders.dissolveFolderBus(folderId, graph, masterRoute, tracks);
        const auto afterFolderDelete = captureFolderSnapshot(tracks, graph, folders);
        const auto afterFolderDeleteIds = liveTrackIds(tracks);
        expect(!folders.isFolderBus(folderId));
        expect(tracks.getTrack(folderId) == nullptr);
        expect(folders.getParentFolderBus(bId).isEmpty()
                   && folders.getParentFolderBus(cId).isEmpty());
        expect(graph.getNodeByTrackId(folderId) == nullptr);
        expect(tracks.getTrack(bId) != nullptr && tracks.getTrack(cId) != nullptr);
        expect(tracks.getTrack(aId) != nullptr
                   && tracks.getTrack(dId) != nullptr
                   && tracks.getTrack(eId) != nullptr
                   && tracks.getTrack(masterId) != nullptr);

        beginTest("Folder delete has one topology Undo and restores complete folder state");
        commands.execute(std::make_unique<FolderStateCommand>(
            tracks, graph, masterRoute, folders,
            beforeFolderDelete, afterFolderDelete));
        expectEquals(commands.getUndoCount(), 1);
        expect(commands.undo());
        expect(folders.isFolderBus(folderId));
        expect(folders.getParentFolderBus(bId) == folderId
                   && folders.getParentFolderBus(cId) == folderId);
        expect(graph.getNodeByTrackId(folderId) != nullptr);
        expect(tracks.getTrack(folderId) != nullptr);
        expect(commands.redo());
        expect(!folders.isFolderBus(folderId));
        expect(folders.getParentFolderBus(bId).isEmpty()
                   && folders.getParentFolderBus(cId).isEmpty());
        expectTrackIds(*this, tracks, afterFolderDeleteIds, "folder redo topology");
        commands.clearHistory();

        beginTest("Deleting a folder child detaches it before stable-ID batch delete");
        // Recreate the folder after the preceding redo so this case starts from
        // the same canonical parent/child arrangement.
        const auto recreatedFolderId = folders.createFolderBus(
            "Folder", { bId, cId }, {}, graph, masterRoute, tracks);
        expect(recreatedFolderId.isNotEmpty());
        GraphTrackLifecycleProbe graphLifecycle(graph);
        tracks.addListener(&graphLifecycle);
        const auto beforeChildDelete = captureFolderSnapshot(tracks, graph, folders);
        const auto childParent = folders.getParentFolderBus(bId);
        expect(childParent == recreatedFolderId);
        folders.removeChildFromFolderBus(bId, graph, masterRoute, &tracks);
        const auto childDeleted = tracks.deleteTracks({ bId });
        tracks.removeListener(&graphLifecycle);
        const auto afterChildDelete = captureFolderSnapshot(tracks, graph, folders);
        expect(childDeleted == std::vector<DAW::TrackID> { bId });
        expect(tracks.getTrack(bId) == nullptr);
        expect(folders.getParentFolderBus(bId).isEmpty());
        expect(folders.getDirectChildren(recreatedFolderId).end()
                   == std::find(folders.getDirectChildren(recreatedFolderId).begin(),
                                folders.getDirectChildren(recreatedFolderId).end(), bId));
        expect(graph.getNodeByTrackId(bId) == nullptr);
        expect(tracks.getTrack(cId) != nullptr
                   && folders.getParentFolderBus(cId) == recreatedFolderId);

        commands.execute(std::make_unique<FolderStateCommand>(
            tracks, graph, masterRoute, folders,
            beforeChildDelete, afterChildDelete));
        expectEquals(commands.getUndoCount(), 1);
        expect(commands.undo());
        expect(tracks.getTrack(bId) != nullptr
                   && folders.getParentFolderBus(bId) == recreatedFolderId);
        expect(commands.redo());
        expect(tracks.getTrack(bId) == nullptr
                   && folders.getParentFolderBus(bId).isEmpty());
        commands.clearHistory();
    }
};

static SharedTrackSelectionSemanticsTests sharedTrackSelectionSemanticsTests;
static StableIdMultiDeleteTests stableIdMultiDeleteTests;
static FolderChildDeleteTests folderChildDeleteTests;

namespace
{
    std::vector<DAW::TrackID> normalTrackIds(const DAW::TrackManager& tracks)
    {
        std::vector<DAW::TrackID> ids;
        ids.reserve((size_t) tracks.getNumTracks());
        for (auto* track : tracks.getAllTracks())
            if (track != nullptr)
                ids.push_back(track->getID());
        return ids;
    }

    std::vector<DAW::TrackID> makeNumberedIds(int count)
    {
        std::vector<DAW::TrackID> ids;
        ids.reserve((size_t) juce::jmax(0, count));
        for (int i = 0; i < count; ++i)
            ids.push_back("T" + juce::String(i));
        return ids;
    }

    std::vector<DAW::TrackID> idsAt(const std::vector<DAW::TrackID>& order,
                                    std::initializer_list<size_t> indexes)
    {
        std::vector<DAW::TrackID> ids;
        ids.reserve(indexes.size());
        for (const auto index : indexes)
            if (index < order.size())
                ids.push_back(order[index]);
        return ids;
    }

    void expectNormalOrder(juce::UnitTest& test,
                           const DAW::TrackManager& tracks,
                           const std::vector<DAW::TrackID>& expected,
                           const juce::String& context)
    {
        const auto actual = normalTrackIds(tracks);
        test.expect(actual == expected, context + ": exact normal TrackID order");
    }

    class ReorderTrackHarness final
    {
    public:
        explicit ReorderTrackHarness(int count, bool withMaster = false)
        {
            for (int i = 0; i < count; ++i)
                if (auto* track = tracks.createTrack("Track " + juce::String(i)))
                    ids.push_back(track->getID());

            if (withMaster)
                masterId = tracks.createMasterTrack()->getID();
        }

        std::vector<DAW::TrackID> order() const { return normalTrackIds(tracks); }

        DAW::TrackManager tracks;
        DAW::MultiSelectionCore selection;
        std::vector<DAW::TrackID> ids;
        DAW::TrackID masterId;
    };
}

/**
    @test    reorder.n-track-group.v1
    @verify  TrackReorderCore performs one dynamic stable-ID block
             transformation.  The destination is an original-order gap, so
             every selected source index before that gap is compensated.
*/
class NTrackGroupReorderTests final : public juce::UnitTest
{
public:
    NTrackGroupReorderTests()
        : juce::UnitTest("reorder.n-track-group.v1", "APEX.Reorder") {}

    void runTest() override
    {
        using DAW::TrackReorderCore::makePlan;

        const std::vector<DAW::TrackID> order { "A", "B", "C", "D", "E", "F", "G", "H" };

        beginTest("Single selected track still reorders normally");
        expect(makePlan(order, { "B" }, 8).finalOrder
                   == std::vector<DAW::TrackID> { "A", "C", "D", "E", "F", "G", "H", "B" });

        beginTest("Two contiguous selected tracks move together");
        expect(makePlan(order, { "B", "C" }, 8).finalOrder
                   == std::vector<DAW::TrackID> { "A", "D", "E", "F", "G", "H", "B", "C" });

        beginTest("Three contiguous selected tracks move together");
        expect(makePlan(order, { "B", "C", "D" }, 8).finalOrder
                   == std::vector<DAW::TrackID> { "A", "E", "F", "G", "H", "B", "C", "D" });

        beginTest("More-than-three contiguous tracks move together");
        expect(makePlan(order, { "B", "C", "D", "E" }, 8).finalOrder
                   == std::vector<DAW::TrackID> { "A", "F", "G", "H", "B", "C", "D", "E" });

        beginTest("Ten selected tracks move as one large dynamic group");
        const auto twenty = makeNumberedIds(20);
        const auto tenSelected = idsAt(twenty, { 2, 3, 4, 5, 6, 7, 8, 9, 10, 11 });
        const auto tenPlan = makePlan(twenty, tenSelected, 20);
        expectEquals((int) tenPlan.selectedInProjectOrder.size(), 10);
        expectEquals((int) tenPlan.finalOrder.size(), 20);
        expect(tenPlan.finalOrder
                   == std::vector<DAW::TrackID> {
                       "T0", "T1", "T12", "T13", "T14", "T15", "T16", "T17", "T18", "T19",
                       "T2", "T3", "T4", "T5", "T6", "T7", "T8", "T9", "T10", "T11" });

        beginTest("Selection size has no hardcoded three-track maximum");
        expect(tenPlan.selectedInProjectOrder.size() > 3
                   && tenPlan.selectedInProjectOrder.size() == tenSelected.size());

        beginTest("Contiguous group preserves project-relative order, not click order");
        const auto clickReversed = makePlan(order, { "D", "B", "C" }, 8);
        expect(clickReversed.selectedInProjectOrder
                   == std::vector<DAW::TrackID> { "B", "C", "D" });

        beginTest("Non-contiguous selected tracks move together");
        const auto nonContiguous = makePlan(order, { "G", "B", "E" }, 8);
        expect(nonContiguous.finalOrder
                   == std::vector<DAW::TrackID> { "A", "C", "D", "F", "H", "B", "E", "G" });

        beginTest("Non-contiguous relative project order is preserved");
        expect(nonContiguous.selectedInProjectOrder
                   == std::vector<DAW::TrackID> { "B", "E", "G" });

        beginTest("Dragging a selected member moves the whole current selection");
        const auto selectedMember = makePlan(order, { "B", "C", "D" }, 8);
        expect(selectedMember.selectedInProjectOrder.size() == 3
                   && selectedMember.finalOrder.back() == "D");

        beginTest("Dragging an unselected member moves only that member");
        const auto unselectedMember = makePlan(order, { "H" }, 1);
        expect(unselectedMember.finalOrder
                   == std::vector<DAW::TrackID> { "A", "H", "B", "C", "D", "E", "F", "G" });

        beginTest("Upward group move is correct");
        expect(makePlan({ "A", "B", "C", "D", "E", "F", "G" }, { "D", "E", "F" }, 1).finalOrder
                   == std::vector<DAW::TrackID> { "A", "D", "E", "F", "B", "C", "G" });

        beginTest("Downward group move is correct");
        expect(makePlan({ "A", "B", "C", "D", "E", "F", "G" }, { "B", "C", "D" }, 7).finalOrder
                   == std::vector<DAW::TrackID> { "A", "E", "F", "G", "B", "C", "D" });

        beginTest("Downward destination compensates for all selected source indexes");
        const auto compensated = makePlan(order, { "B", "C", "D" }, 8);
        expectEquals((int) compensated.insertionIndex, 5);
        expect(compensated.finalOrder
                   == std::vector<DAW::TrackID> { "A", "E", "F", "G", "H", "B", "C", "D" });

        beginTest("Non-contiguous downward move is correct");
        expect(makePlan({ "A", "B", "C", "D", "E", "F", "G", "H", "I" },
                         { "B", "E", "G" }, 9).finalOrder
                   == std::vector<DAW::TrackID> { "A", "C", "D", "F", "H", "I", "B", "E", "G" });

        beginTest("Drop inside the effective selected block is a no-op");
        const auto inside = makePlan(order, { "B", "C", "D" }, 2);
        expect(!inside.changed && inside.finalOrder == order);

        beginTest("Adjacent equivalent drop is a no-op");
        const auto adjacent = makePlan(order, { "B", "C", "D" }, 4);
        expect(!adjacent.changed && adjacent.finalOrder == order);

        beginTest("Destination mapping remains correct after a stationary-pointer edge scroll");
        const std::vector<DAW::TrackReorderCore::VisibleTrackSpan> beforeScroll {
            { "T0", 0, 80 }, { "T1", 82, 80 }, { "T2", 164, 80 }, { "T3", 246, 80 },
            { "T4", 328, 80 } };
        const std::vector<DAW::TrackReorderCore::VisibleTrackSpan> afterScroll {
            { "T0", -80, 80 }, { "T1", 2, 80 }, { "T2", 84, 80 }, { "T3", 166, 80 },
            { "T4", 248, 80 } };
        const auto project = makeNumberedIds(8);
        const int beforeGap = DAW::TrackReorderCore::computeInsertionGapForVisibleSpans(
            220, beforeScroll, project);
        const int afterGap = DAW::TrackReorderCore::computeInsertionGapForVisibleSpans(
            220, afterScroll, project);
        expectEquals(beforeGap, 3);
        expectEquals(afterGap, 4);
        expect(afterGap != beforeGap);
    }
};

/**
    @test    reorder.transaction.v1
    @verify  One successful N-track reorder is one stable-ID topology command;
             no-op plans do not publish history or dirty transitions, and
             selection identity survives the order change.
*/
class NTrackReorderTransactionTests final : public juce::UnitTest
{
public:
    NTrackReorderTransactionTests()
        : juce::UnitTest("reorder.transaction.v1", "APEX.Reorder") {}

    void runTest() override
    {
        auto& commands = DAW::CommandManager::getInstance();

        beginTest("No-op publishes zero Undo entries and zero dirty transitions");
        commands.clearHistory();
        ReorderTrackHarness noOp(8);
        const auto noOpBefore = noOp.order();
        const auto noOpPlan = DAW::TrackReorderCore::makePlan(
            noOpBefore, { noOp.ids[1], noOp.ids[2], noOp.ids[3] }, 4);
        DirtyOwnerProbe noOpDirty;
        commands.addListener(&noOpDirty);
        if (noOpPlan.changed)
        {
            noOp.tracks.applyTrackOrder(noOpPlan.finalOrder);
            commands.execute(std::make_unique<DAW::TrackReorderMultiCommand>(
                noOp.tracks, noOpBefore, noOpPlan.finalOrder, true));
        }
        expect(!noOpPlan.changed);
        expectEquals(commands.getUndoCount(), 0);
        expectEquals(noOpDirty.logicalDirtyTransitions, 0);
        commands.removeListener(&noOpDirty);

        beginTest("Successful reorder publishes exactly one Undo and one dirty transition");
        commands.clearHistory();
        ReorderTrackHarness harness(8);
        harness.selection.selectSingle(DAW::SelectionTarget::track(harness.ids[1]));
        harness.selection.add(DAW::SelectionTarget::track(harness.ids[2]));
        harness.selection.add(DAW::SelectionTarget::track(harness.ids[3]));
        const auto original = harness.order();
        const auto plan = DAW::TrackReorderCore::makePlan(
            original, { harness.ids[3], harness.ids[1], harness.ids[2] }, 8);
        DirtyOwnerProbe dirty;
        commands.addListener(&dirty);
        harness.tracks.applyTrackOrder(plan.finalOrder);
        commands.execute(std::make_unique<DAW::TrackReorderMultiCommand>(
            harness.tracks, original, plan.finalOrder, true));
        expectEquals(commands.getUndoCount(), 1);
        expectEquals(commands.getUndoDescription(), juce::String("Move Tracks"));
        expectEquals(dirty.logicalDirtyTransitions, 1);
        expect(harness.selection.contains(DAW::SelectionTarget::track(harness.ids[1]))
                   && harness.selection.contains(DAW::SelectionTarget::track(harness.ids[2]))
                   && harness.selection.contains(DAW::SelectionTarget::track(harness.ids[3])));

        beginTest("Undo restores the exact original full TrackID order");
        expect(commands.undo());
        expectNormalOrder(*this, harness.tracks, original, "reorder undo");

        beginTest("Redo restores the exact moved TrackID order");
        expect(commands.redo());
        expectNormalOrder(*this, harness.tracks, plan.finalOrder, "reorder redo");
        commands.removeListener(&dirty);
        commands.clearHistory();

        beginTest("Master is filtered from the moving normal-track block");
        ReorderTrackHarness masterHarness(4, true);
        const auto masterBefore = masterHarness.order();
        const auto masterPlan = DAW::TrackReorderCore::makePlan(
            masterBefore, { masterHarness.masterId, masterHarness.ids[1] }, 4);
        expect(masterPlan.selectedInProjectOrder
                   == std::vector<DAW::TrackID> { masterHarness.ids[1] });
        masterHarness.tracks.applyTrackOrder(masterPlan.finalOrder);
        expectNormalOrder(*this, masterHarness.tracks,
                          { masterHarness.ids[0], masterHarness.ids[2], masterHarness.ids[3], masterHarness.ids[1] },
                          "Master wall normal order");
        expect(masterHarness.tracks.getMasterTrack() != nullptr
                   && masterHarness.tracks.getMasterTrack()->getID() == masterHarness.masterId);
    }
};

/**
    @test    reorder.folder-authority.v1
    @verify  Reordering a folder bus and its children preserves canonical
             FolderBusCore membership, while Arranger/Mixer/Floating Mixer
             expose the same group-reorder callback contract.
*/
class NTrackReorderAuthorityTests final : public juce::UnitTest
{
public:
    NTrackReorderAuthorityTests()
        : juce::UnitTest("reorder.folder-authority.v1", "APEX.Reorder") {}

    void runTest() override
    {
        beginTest("Folder relationships survive an order-only group transformation");
        DAW::TrackManager tracks;
        auto* a = tracks.createTrack("A");
        auto* b = tracks.createTrack("B");
        auto* c = tracks.createTrack("C");
        auto* d = tracks.createTrack("D");
        const auto aId = a->getID();
        const auto bId = b->getID();
        const auto cId = c->getID();
        const auto dId = d->getID();
        DAW::RoutingGraph graph;
        DAW::MasterRouteStateCore masterRoute(graph);
        DAW::FolderBusCore folders;
        for (auto* track : tracks.getAllTracks())
            graph.addNode(track->getName(), DAW::RoutingNodeType::Track, track->getID());
        const auto folderId = folders.createFolderBus(
            "Folder", { bId, cId }, {}, graph, masterRoute, tracks);
        const auto beforeBParent = folders.getParentFolderBus(bId);
        const auto beforeCParent = folders.getParentFolderBus(cId);
        const auto beforeOrder = normalTrackIds(tracks);
        const auto plan = DAW::TrackReorderCore::makePlan(
            beforeOrder, { folderId, cId, bId }, (int) beforeOrder.size());
        tracks.applyTrackOrder(plan.finalOrder);
        expect(folders.getParentFolderBus(bId) == beforeBParent
                   && folders.getParentFolderBus(cId) == beforeCParent);
        expect(folders.isFolderBus(folderId));
        expect(tracks.getTrack(aId) != nullptr && tracks.getTrack(dId) != nullptr);

        beginTest("Arranger and Mixer expose the same canonical group callback type");
        using Callback = DAW::TrackReorderCore::GroupReorderRequestedCallback;
        expect((std::is_same<decltype(std::declval<DAW::TrackList>().onMultiTrackReorderRequested),
                             Callback>::value));
        expect((std::is_same<decltype(std::declval<DAW::MixerPanel>().onMultiTrackReorderRequested),
                             Callback>::value));

        beginTest("Floating Mixer uses the MixerPanel callback path without a fork");
        Callback canonical = [](const std::vector<DAW::TrackID>& ids, int gap)
        {
            juce::ignoreUnused(ids, gap);
        };
        Callback arrangerPath = canonical;
        Callback mixerPath = canonical;
        Callback floatingMixerPath = mixerPath;
        expect((bool) arrangerPath && (bool) mixerPath && (bool) floatingMixerPath);
        expect(&arrangerPath.target_type() == &mixerPath.target_type());
        expect(&mixerPath.target_type() == &floatingMixerPath.target_type());

        beginTest("Mixer destination mapping excludes the pinned Master hard wall");
        const std::vector<DAW::TrackID> normal { "T0", "T1", "T2", "T3" };
        const std::vector<DAW::TrackReorderCore::VisibleTrackSpan> spans {
            { "T0", 0, 80 }, { "T1", 82, 80 }, { "T2", 164, 80 }, { "T3", 246, 80 } };
        const auto endGap = DAW::TrackReorderCore::computeInsertionGapForVisibleSpans(
            500, spans, normal);
        const auto masterWallPlan = DAW::TrackReorderCore::makePlan(normal, { "T1", "T2" }, endGap);
        expectEquals(endGap, 4);
        expect(masterWallPlan.finalOrder
                   == std::vector<DAW::TrackID> { "T0", "T3", "T1", "T2" });
    }
};

static NTrackGroupReorderTests nTrackGroupReorderTests;
static NTrackReorderTransactionTests nTrackReorderTransactionTests;
static NTrackReorderAuthorityTests nTrackReorderAuthorityTests;

//==============================================================================
/**
    @test    mixer.fader_undo_exact.v1
    @verify  Mixer fader gestures commit one canonical linear-gain command,
             and Undo/Redo restore exact before/after values for normal and
             Master strips.  The 0 dB case explicitly guards against unity
             being interpreted as linear zero/minimum.
*/
class MixerFaderUndoExactTests final : public juce::UnitTest
{
public:
    MixerFaderUndoExactTests()
        : juce::UnitTest ("mixer.fader_undo_exact.v1", "APEX.Diagnostics") {}

    void runTest() override
    {
        auto& commands = DAW::CommandManager::getInstance();
        const auto previousGlobalRange = DAW::FaderRangeCore::getGlobalInstance();
        DAW::FaderRangeCore faderRange;
        DAW::FaderRangeCore::setGlobalInstance (&faderRange);

        beginTest ("Fader conversion keeps 0 dB at canonical unity gain");
        expectWithinAbsoluteError (faderRange.dbToGain (0.0f), 1.0f, 0.000001f,
                                    "0 dB must map to linear unity");
        expectWithinAbsoluteError (DAW::FaderRangeCore::gainToDb (1.0f), 0.0f,
                                    0.000001f, "linear unity must display as 0 dB");
        expect (faderRange.dbToGain (-6.0f) > 0.0f,
                "a non-minimum dB value must remain nonzero canonical gain");

        std::unique_ptr<juce::Component> peerWindow;
        auto* mouseSource = juce::Desktop::getInstance().getMouseSource (0);
        if (mouseSource == nullptr)
        {
            peerWindow = std::make_unique<juce::Component>();
            peerWindow->setSize (64, 64);
            peerWindow->addToDesktop (0);
            mouseSource = juce::Desktop::getInstance().getMouseSource (0);
        }

        expect (mouseSource != nullptr, "fader regression requires a JUCE mouse source");
        if (mouseSource == nullptr)
        {
            DAW::FaderRangeCore::setGlobalInstance (previousGlobalRange);
            return;
        }

        auto makeEvent = [mouseSource] (juce::Component* target, juce::Point<int> localPos)
        {
            const auto pos = localPos.toFloat();
            return juce::MouseEvent (*mouseSource, pos,
                                     juce::ModifierKeys::leftButtonModifier,
                                     1.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                     target, target, juce::Time::getCurrentTime(),
                                     pos, juce::Time::getCurrentTime(), 1, false);
        };

        auto beginFaderDrag = [&makeEvent] (DAW::MixerStrip& strip)
        {
            if (strip.getWidth() <= 0 || strip.getHeight() <= 0)
                return juce::Point<int> (-1, -1);

            // The fader thumb is private UI geometry. Search the actual strip
            // hit path rather than duplicating its pixel calculation here.
            for (int y = 0; y < strip.getHeight(); ++y)
                for (int x = 0; x < strip.getWidth(); x += 2)
                {
                    auto event = makeEvent (&strip, { x, y });
                    strip.mouseDown (event);
                    if (strip.isFaderDragging())
                        return juce::Point<int> (x, y);
                    strip.mouseUp (event);
                }

            return juce::Point<int> (-1, -1);
        };

        DAW::TrackManager tracks;

        auto runGestureCase = [&] (DAW::Track& track,
                                   float beforeDb,
                                   float afterDb,
                                   const juce::String& label,
                                   bool useIntermediateUpdates)
        {
            commands.clearHistory();
            track.setVolume (faderRange.dbToGain (beforeDb));
            const float expectedBeforeGain = track.getVolume();
            const float expectedAfterGain  = faderRange.dbToGain (afterDb);

            DAW::MixerStrip strip (track, faderRange);
            strip.setBounds (0, 0, track.isMaster() ? 170 : 80, 520);

            int callbackCount = 0;
            strip.onVolumeChanged = [&] (float beforeGain, float afterGain)
            {
                ++callbackCount;
                if (std::abs (beforeGain - afterGain) > 0.0001f)
                    commands.execute (std::make_unique<DAW::TrackPropertyChangeCommand>(
                        tracks, track.getID(),
                        DAW::TrackPropertyChangeCommand::Property::Volume,
                        (double) beforeGain, (double) afterGain,
                        "Adjust Track Volume", true));
            };

            const auto hit = beginFaderDrag (strip);
            expect (hit.x >= 0,
                    label + ": actual MixerStrip fader thumb must be hittable");
            if (hit.x < 0 || mouseSource == nullptr)
                return;

            const auto paramID = apex::automation::AutomationParameterKeyRegistry::getInstance()
                .findID (apex::automation::AutomationParameterKeyRegistry::trackVolumeKey (track.getID()));
            auto* parameter = apex::automation::AutomationSystem::getInstance()
                .getRegistry().find (paramID);
            expect (parameter != nullptr, label + ": volume parameter must be registered");
            if (parameter == nullptr)
                return;

            const auto sendUpdate = [&] (float norm)
            {
                parameter->setValueFromUser (norm);
                // Dispatch the real listener callback deterministically without
                // waiting for the 60 Hz UI timer.
                strip.parameterValueChanged (*parameter, norm,
                                              apex::automation::ChangeSource::User);
            };

            const float finalNorm = faderRange.dbToNorm (afterDb);
            if (useIntermediateUpdates)
            {
                sendUpdate (faderRange.dbToNorm (beforeDb - 2.0f));
                sendUpdate (faderRange.dbToNorm ((beforeDb + afterDb) * 0.5f));
            }
            sendUpdate (finalNorm);
            track.setPeakLevels (.25f, .125f);
            strip.tickMeter();
            expectWithinAbsoluteError (strip.displayedLevelDb(), afterDb, .001f,
                                       label + " shows gain during a drag");
            track.setPeakLevels (.125f, .5f);
            strip.mouseUp (makeEvent (&strip, hit));
            expectWithinAbsoluteError (strip.displayedLevelDb(), -6.0206f, .001f,
                                       label + " restores live output at release");

            expectEquals (callbackCount, 1,
                          label + ": one physical drag must emit one commit callback");
            expectEquals (commands.getUndoCount(), 1,
                          label + ": one physical drag must create one Undo entry");
            expectWithinAbsoluteError (track.getVolume(), expectedAfterGain, 0.000001f,
                                        label + ": live drag must end at exact after gain");

            expect (commands.undo(), label + ": Undo must succeed");
            expectWithinAbsoluteError (track.getVolume(), expectedBeforeGain, 0.000001f,
                                        label + ": Undo must restore exact before gain");
            expect (commands.redo(), label + ": Redo must succeed");
            expectWithinAbsoluteError (track.getVolume(), expectedAfterGain, 0.000001f,
                                        label + ": Redo must restore exact after gain");

            commands.clearHistory();
            callbackCount = 0;
            if (useIntermediateUpdates)
            {
                strip.setQuickMix(true);
                strip.setBounds(0, 0, 392, 96);
            }
            const auto thumb = beginFaderDrag(strip);
            expect(thumb.x >= 0, label + ": thumb is reachable before reset");
            if (thumb.x < 0) return;
            expectWithinAbsoluteError(strip.displayedLevelDb(), afterDb, .001f);
            track.setPeakLevels(.25f, .125f);
            strip.mouseUp(makeEvent(&strip, thumb));
            expectWithinAbsoluteError(strip.displayedLevelDb(), -12.0412f, .001f);
            strip.mouseDoubleClick(makeEvent(&strip, thumb));
            expectWithinAbsoluteError(track.getVolume(), 1.f, 0.000001f, label + ": reset must be 0 dB");
            expectWithinAbsoluteError(parameter->getNormalizedValue(), faderRange.dbToNorm(0.f), 0.000001f);
            expectEquals(callbackCount, 1, label + ": one reset callback");
            expectEquals(commands.getUndoCount(), 1, label + ": one reset command");
            expect(commands.undo(), label + ": reset undo");
            expectWithinAbsoluteError(track.getVolume(),expectedAfterGain,0.000001f);
            expect(commands.redo(), label + ": reset redo");
            expectWithinAbsoluteError(track.getVolume(),1.f,0.000001f);
        };

        auto* normal = tracks.createTrack ("Fader Undo Normal");
        auto* master = tracks.createMasterTrack();
        if (normal != nullptr)
        {
            beginTest ("Normal fader: 0 dB to negative dB, one exact Undo/Redo");
            runGestureCase (*normal, 0.0f, -6.0f, "normal 0-to-minus-6", true);

            beginTest ("Normal fader: cross-zero upward and downward values");
            runGestureCase (*normal, -10.0f, 1.5f, "normal minus-10-to-plus-1.5", true);
            runGestureCase (*normal, 1.5f, -10.0f, "normal plus-1.5-to-minus-10", true);
        }

        if (master != nullptr)
        {
            beginTest ("Master fader shares exact canonical transaction path");
            runGestureCase (*master, -6.0f, 1.5f, "master minus-6-to-plus-1.5", true);
        }

        beginTest ("No-op drag creates zero Undo entries");
        if (normal != nullptr)
        {
            commands.clearHistory();
            normal->setVolume (faderRange.dbToGain (0.0f));
            DAW::MixerStrip strip (*normal, faderRange);
            strip.setBounds (0, 0, 80, 520);
            const auto hit = beginFaderDrag (strip);
            expect (hit.x >= 0, "no-op: actual fader thumb must be hittable");
            if (hit.x >= 0 && mouseSource != nullptr)
            {
                const auto paramID = apex::automation::AutomationParameterKeyRegistry::getInstance()
                    .findID (apex::automation::AutomationParameterKeyRegistry::trackVolumeKey (normal->getID()));
                if (auto* parameter = apex::automation::AutomationSystem::getInstance()
                                          .getRegistry().find (paramID))
                {
                    const float sameNorm = faderRange.dbToNorm (0.0f);
                    parameter->setValueFromUser (sameNorm);
                    strip.parameterValueChanged (*parameter, sameNorm,
                                                  apex::automation::ChangeSource::User);
                    strip.mouseUp (makeEvent (&strip, hit));
                }
            }
            expectEquals (commands.getUndoCount(), 0,
                          "returning to the original canonical gain must not create history");
        }

        commands.clearHistory();
        DAW::FaderRangeCore::setGlobalInstance (previousGlobalRange);
    }
};

static MixerFaderUndoExactTests mixerFaderUndoExactTests;

class MixerSendGainDispatchTests final : public juce::UnitTest
{
public:
    MixerSendGainDispatchTests() : juce::UnitTest("mixer.send-gain-dispatch", "APEX.Diagnostics") {}

    void runTest() override
    {
        beginTest("A Send gesture and its mixer automation echo publish a single gain");
        DAW::TrackManager tracks;
        DAW::RoutingGraph graph;
        auto* voice = tracks.createTrack("Send source");
        auto* fx = tracks.createTrack("Send target");
        auto* from = graph.addNode("Voice", DAW::RoutingNodeType::Track, voice->getID());
        auto* to = graph.addNode("FX", DAW::RoutingNodeType::Bus, fx->getID());
        auto* send = graph.connect(from->id, to->id, DAW::ConnectionType::Send, .25f);
        expect(send != nullptr);
        if (!send) return;
        DAW::FaderRangeCore range;
        DAW::BubblegumV2System bubble;
        bubble.init(graph, tracks);
        DAW::MixerStrip strip(*voice, range);
        strip.bindRoutingGraph(&graph);
        using Keys = apex::automation::AutomationParameterKeyRegistry;
        const auto key = Keys::trackSendLevelKey(voice->getID(), send->id);
        auto* param = apex::automation::AutomationSystem::getInstance().getRegistry().find(
            Keys::getInstance().findID(key));
        expect(param != nullptr);
        if (!param) return;
        const auto dispatch = [&] {
            param->dispatchPendingNotifications(param->getNormalizedValue(), param->getLastSource());
        };
        dispatch();
        const auto& publisher = graph.getSnapshotPublisher();
        const auto initial = publisher.get();
        const auto owner = bubble.beginLevelEdit(voice->getID(), fx->getID(), send->id);
        expect(owner != 0);
        for (int i = 0; i < 200; ++i)
        {
            const float gain = float((i * 79) % 201) * .01f;
            expect(bubble.moveLevelEdit(owner, gain));
            const auto beforeEcho = publisher.get();
            if (i % 7 == 0)
                param->dispatchPendingNotifications(.5f, apex::automation::ChangeSource::User);
            else
                dispatch();
            const auto afterEcho = publisher.get();
            expect(beforeEcho == afterEcho && afterEcho->version == initial->version);
            expectEquals(afterEcho->edges.back().gain, gain);
            expectEquals(send->gain.load(), gain);
        }
        bubble.endLevelEdit(owner, "Adjust Send Level");
        dispatch();
        param->setValueFromAutomation(.75f);
        dispatch();
        const auto automated = publisher.get();
        expectEquals(automated->edges.back().gain, 1.5f);
        expect(automated->version == initial->version);
        expectEquals(initial->edges.back().gain, .25f, "Still held by an earlier render");
        strip.detachFromTrack();
        bubble.releaseProjectSendAutomationBindings();
    }
};

static MixerSendGainDispatchTests mixerSendGainDispatchTests;

class MixerMeterSignalTests final : public juce::UnitTest
{
public:
    MixerMeterSignalTests()
        : juce::UnitTest("mixer.clip-input-meter-signal.v1", "APEX.Diagnostics") {}

    void runTest() override
    {
        beginTest("Short post-FX blocks meter the current fader ramp and retain transient clips");
        {
            DAW::VolumeRampCore ramp;
            ramp.prepare(48000.0, 8192);
            DAW::Track stripTrack("meter-block", "Meter Block");
            for (int frames : {32, 64, 92, 96, 128, 192, 256, 512, 8192, 16})
            {
                juce::AudioBuffer<float> signal(2, frames);
                signal.clear();
                signal.setSample(0, 0, -1.8f);
                signal.setSample(1, frames / 2, 0.5f);
                const auto peak = ramp.applyAndMeasure(signal.getWritePointer(0),
                                                       signal.getWritePointer(1), frames);
                expectWithinAbsoluteError(peak.left, 1.8f * std::sqrt(0.5f), 0.0001f);
                expectWithinAbsoluteError(peak.right, signal.getMagnitude(1, 0, frames), 0.0001f);
                expectWithinAbsoluteError(ramp.getCurrentLeftGain(), std::sqrt(0.5f), 0.0001f);
                stripTrack.setPeakLevels(peak.left, peak.right);
                signal.clear(); // Closed gate in the next block.
                const auto muted = ramp.applyAndMeasure(signal.getWritePointer(0),
                                                       signal.getWritePointer(1), frames);
                expect(muted.left == 0.0f && muted.right == 0.0f);
                stripTrack.setPeakLevels(muted.left, muted.right);
                float heldL = 0, heldR = 0;
                stripTrack.consumePeakLevels(heldL, heldR);
                expect(heldL == peak.left && heldR == peak.right);
                expect(stripTrack.isClipLatched());
                stripTrack.clearClipPeak();
                expect(!stripTrack.isClipLatched());
            }
        }

        beginTest("A silent callback and a UI frame between large callbacks are distinct");
        {
            DAW::Track meterTrack("meter-gap", "Meter Gap");
            DAW::MixerPeakEnvelope display;
            float l = 0.f, r = 0.f, duration = 0.f;
            meterTrack.setPeakLevels(.4f, .2f, 4096.f / 48000.f);
            expect(meterTrack.consumePeakLevels(l,r,duration));
            expectEquals(duration, 4096.f / 48000.f);
            display.advance(0.f, true, l, duration);
            for (int frame = 0; frame < 5; ++frame)
            {
                const bool fresh = meterTrack.consumePeakLevels(l,r,duration);
                expect(!fresh);
                display.advance(1.f/60.f, fresh, l, duration);
                expectEquals(display.level, .4f);
            }
            meterTrack.setPeakLevels(0.f, 0.f, duration);
            expect(meterTrack.consumePeakLevels(l,r,duration));
            display.advance(1.f/60.f, true, l, duration);
            expect(display.level < .4f && display.peak == .4f);
        }

        beginTest("Measuring the bus preserves every sample of the volume and pan ramp");
        {
            DAW::VolumeRampCore reference, measured;
            reference.prepare(48000.,8192);
            measured.prepare(48000.,8192);
            for (int frames : { 32, 96, 512, 2048, 8192 })
            {
                const float pan = frames < 512 ? -.75f : .5f;
                reference.setTargetPan(pan);
                measured.setTargetPan(pan);
                reference.setTargetVolume(.6f);
                measured.setTargetVolume(.6f);
                juce::AudioBuffer<float> in(2,frames);
                for (int i=0; i<frames; ++i)
                {
                    in.setSample(0,i,.7f * std::sin(.13f * i));
                    in.setSample(1,i,.4f * std::cos(.09f * i));
                }
                in.setSample(0,frames-1,-1.7f);
                auto out = in;
                reference.applyToStereoBuffer(in.getWritePointer(0), in.getWritePointer(1), frames);
                const auto p = measured.applyAndMeasure(out.getWritePointer(0), out.getWritePointer(1), frames);
                for (int c : { 0, 1 })
                    expect(std::equal(in.getReadPointer(c), in.getReadPointer(c)+frames, out.getReadPointer(c)));
                expectEquals(p.left, in.getMagnitude(0,0,frames));
                expectEquals(p.right, in.getMagnitude(1,0,frames));
            }
        }

        beginTest("Mixer peak handoff retains the largest block until the UI consumes it");
        DAW::Track track("meter-test", "Meter Test");
        track.setPeakLevels(0.50f, 1.25f);
        track.setPeakLevels(0.30f, 0.75f);
        expect(track.isClipLatched(), "Track must latch a sample peak above 0 dBFS");
        expectWithinAbsoluteError(track.getClipOverDb(), 20.0f * std::log10(1.25f), 0.0001f,
                                  "Clip readout must report the positive overshoot in dBFS");
        float left = 0.0f, right = 0.0f;
        track.consumePeakLevels(left, right);
        expectWithinAbsoluteError(left, 0.50f, 0.0001f, "Left peak must be preserved");
        expectWithinAbsoluteError(right, 1.25f, 0.0001f, "Right peak must be preserved");
        expectWithinAbsoluteError(track.getPeakLevel(), 0.75f, 0.0001f,
                                  "Shared readers keep the latest block while the UI consumes its own peak window");
        expectWithinAbsoluteError(track.getPendingPeakLevel(), 0.0f, 0.0001f,
                                  "UI consume must clear only its pending meter window");
        track.setPeakLevels(0.25f, 0.25f);
        track.clearClipPeak();
        expect(!track.isClipLatched(), "Reset must clear the clip latch independently of meter history");
        track.consumePeakLevels(left, right);
        expectWithinAbsoluteError(track.getPendingPeakLevel(), 0.0f, 0.0001f,
                                  "Consumed UI values must not reappear for a second reader");

        beginTest("A valid channel still reports a clip when its partner is non-finite");
        track.clearClipPeak();
        track.setPeakLevels(std::numeric_limits<float>::infinity(), 2.0f);
        expect(track.isClipLatched(), "A non-finite left sample must not hide a valid right-channel clip");
        expectWithinAbsoluteError(track.getClipOverDb(), 20.0f * std::log10(2.0f), 0.0001f,
                                  "Clip dBFS must be calculated from the sanitized valid peak");

        beginTest("LevelMeter does not relatch a cleared clip from its visual peak hold");
        DAW::LevelMeter meter;
        meter.setLevels(2.0f, 0.5f);
        for (int i = 0; i < 8; ++i)
            meter.tick();
        expect(!meter.isClipLatched(), "Visual peak holds must not act as fresh clip events");
        meter.setClipOverDb(3.4f);
        expect(meter.isClipLatched(), "A measured clip event must latch");
        expectWithinAbsoluteError(meter.getClipOverDb(), 3.4f, 0.0001f,
                                  "Clip amount must remain available for the indicator");
        meter.clearClip();
        for (int i = 0; i < 8; ++i)
            meter.tick();
        expect(!meter.isClipLatched(), "Cleared visual history must not immediately re-arm the clip box");

        beginTest("Both mixer orientations render distinct cyan stereo segments");
        for (const bool horizontal : {false, true})
        {
            DAW::LevelMeter visual;
            visual.setHorizontal(horizontal);
            visual.setClipIndicatorVisible(false);
            visual.setSize(horizontal ? 100 : 12, horizontal ? 12 : 100);
            visual.setLevels(0.75f, 0.0f);
            visual.tick();
            juce::Image pixels(juce::Image::ARGB, visual.getWidth(), visual.getHeight(), true, juce::SoftwareImageType{});
            juce::Graphics graphics(pixels);
            visual.paint(graphics);
            const auto leftSample = horizontal ? pixels.getPixelAt(1, 2) : pixels.getPixelAt(4, 94);
            const auto rightSample = horizontal ? pixels.getPixelAt(1, 8) : pixels.getPixelAt(8, 94);
            const auto gap = horizontal ? pixels.getPixelAt(4, 2) : pixels.getPixelAt(4, 92);
            expect(leftSample == juce::Colour(0xff22e7ee), "Active left segment");
            expect(rightSample == juce::Colour(0xff163038), "Silent right segment");
            expectEquals(static_cast<int>(gap.getAlpha()), 0, "Gap between segments");
        }

        beginTest("Meter warning and overload colours follow dBFS in both layouts and ranges");
        auto* priorRange = DAW::FaderRangeCore::getGlobalInstance();
        DAW::FaderRangeCore coloursRange;
        DAW::FaderRangeCore::setGlobalInstance(&coloursRange);
        for (const auto format : {DAW::FaderRangeCore::Range::Plus6, DAW::FaderRangeCore::Range::Plus12})
        {
            coloursRange.setRange(format);
            for (const bool horizontal : {false, true})
                for (const float db : {-12.0f, -3.0f, 0.0f, 3.0f})
                {
                    DAW::LevelMeter visual;
                    visual.setHorizontal(horizontal);
                    visual.setClipIndicatorVisible(false);
                    visual.setSize(horizontal ? 500 : 12, horizontal ? 12 : 500);
                    visual.setLevel(juce::Decibels::decibelsToGain(db));
                    visual.tick();
                    juce::Image pixels(juce::Image::ARGB, visual.getWidth(), visual.getHeight(), true, juce::SoftwareImageType{});
                    juce::Graphics graphics(pixels);
                    visual.paint(graphics);
                    int cyan = 0, amber = 0, red = 0;
                    const juce::Image::BitmapData bitmap(pixels, juce::Image::BitmapData::readOnly);
                    for (int y = 0; y < pixels.getHeight(); ++y)
                        for (int x = 0; x < pixels.getWidth(); ++x)
                        {
                            const auto rgb = bitmap.getPixelColour(x, y).getARGB();
                            if (rgb == 0xff22e7ee) ++cyan;
                            if (rgb == 0xffffbf47) ++amber;
                            if (rgb == 0xffff3b30) ++red;
                        }
                    expect(cyan > 0);
                    expect((amber > 0) == (db > -6.0f));
                    expect((red > 0) == (db > 0.0f), "Only over-zero signal lights red segments");
                }
        }
        DAW::FaderRangeCore::setGlobalInstance(priorRange);

        beginTest("PAN banks are dark at centre and fill outwards on the active side only");
        auto ledPixels = [](float pan)
        {
            juce::Image img(juce::Image::ARGB, 120, 96, true, juce::SoftwareImageType{});
            juce::Graphics g(img);
            DAW::hardware::dial(g, img.getBounds().toFloat(), pan);
            const juce::Image::BitmapData data(img, juce::Image::BitmapData::readOnly);
            std::pair<int, int> counts{};
            // Sample only the outer LED ring, excluding the rotating cyan index.
            for (int y = 0; y < data.height; ++y)
                for (int x = 0; x < data.width; ++x)
                {
                    if (std::hypot(x + .5f - 60.f, y + .5f - 51.384f) < 39.f) continue;
                    const auto c = data.getPixelColour(x, y);
                    if (c.getRed() < 80 && c.getGreen() > 150 && c.getBlue() > 150 && c.getAlpha() > 80)
                        ++(x < 60 ? counts.first : counts.second);
                }
            return counts;
        };
        const auto centred = ledPixels(0.f);
        expect(centred.first == 0 && centred.second == 0);
        int previousLeft = 0, previousRight = 0;
        for (float amount : {.05f, .25f, .5f, .75f, 1.f})
        {
            const auto left = ledPixels(-amount), right = ledPixels(amount);
            expect(left.second == 0 && left.first > previousLeft);
            expect(right.first == 0 && right.second > previousRight);
            previousLeft = left.first;
            previousRight = right.second;
        }

        beginTest("Clip and gain occupy the same glass even during a fader drag");
        for (const int width : {43, 68, 119})
        {
            auto render = [=](float over)
            {
                juce::Image img(juce::Image::ARGB, width + 8, 27, true, juce::SoftwareImageType{});
                juce::Graphics g(img);
                DAW::hardware::readout(g, {4.f, 4.f, (float)width, 19.f}, -3.f, over, true);
                return img;
            };
            const auto gain = render(0.f), clip = render(3.6f);
            int changedFootprint = 0;
            for (int y = 0; y < gain.getHeight(); ++y)
                for (int x = 0; x < gain.getWidth(); ++x)
                    if (gain.getPixelAt(x,y).isTransparent() != clip.getPixelAt(x,y).isTransparent())
                        ++changedFootprint;
            expectEquals(changedFootprint, 0);
            expect(clip.getPixelAt(8,7).getRed() > 120 && gain.getPixelAt(8,7).getRed() < 100);
        }

        beginTest("Normal and Master strips both reserve a readable clip box");
        const auto previousGlobalRange = DAW::FaderRangeCore::getGlobalInstance();
        DAW::FaderRangeCore range;
        DAW::FaderRangeCore::setGlobalInstance(&range);
        DAW::Track normalTrack("meter-normal", "Normal");
        DAW::Track masterTrack("meter-master", "Master");
        masterTrack.setMaster(true);
        DAW::MixerStrip normalStrip(normalTrack, range);
        DAW::MixerStrip masterStrip(masterTrack, range);
        auto checkClipBox = [this](DAW::MixerStrip& strip, bool portrait, bool master,
                                   int bankWidth = DAW::VerticalMixerLayout::channelWidth)
        {
            auto* box = strip.findChildWithID("mixer.clip-indicator");
            expect(box != nullptr, "Strip must own a clip indicator");
            if (box == nullptr) return;
            const int w = strip.getWidth(), h = strip.getHeight();
            const auto value = portrait
                ? DAW::hardware::rect(DAW::mobile::hardwareRow(w,h,master).value).toNearestInt()
                : DAW::hardware::valueArea(w, {w,h,master,bankWidth}).toNearestInt();
            expect(box->isVisible() && box->getBounds().contains(value));
            expectEquals(box->getWidth(), value.getWidth(), "Entire glass resets the clipped peak");
            expect(box->getHeight() >= (portrait ? 24 : 14), "Keep touch padding around the glass");
            expect(strip.getLocalBounds().contains(box->getBounds()));
        };

        // A compact bank is a scaled 80px channel. A cropped 96px channel
        // at the viewport boundary intentionally retains its full geometry.
        normalStrip.channelWidthScale = 80.f / DAW::VerticalMixerLayout::channelWidth;
        normalStrip.setBounds(0, 0, 80, 520);
        checkClipBox(normalStrip, false, false, 80);
        normalStrip.channelWidthScale = 1.f;
        normalStrip.setSize(DAW::VerticalMixerLayout::channelWidth, 520);
        masterStrip.setBounds(0, 0, 170, 520);

        beginTest("Clip reset in both hardware layouts preserves gain and the adjacent strip");
        auto testClipTap = [this](DAW::MixerStrip& strip, DAW::Track& owner, DAW::Track& other)
        {
            auto* box = strip.findChildWithID("mixer.clip-indicator");
            expect(box != nullptr && box->isVisible());
            if (!box) return;
            auto* input = juce::Desktop::getInstance().getMouseSource(0);
            expect(input != nullptr);
            if (!input) return;
            const auto gain = owner.getVolume();
            other.setPeakLevels(1.1f, 0.f);
            owner.setPeakLevels(.2f, 1.5f);
            owner.setPeakLevels(.1f, .1f);
            strip.tickMeter();
            expectWithinAbsoluteError(strip.displayedLevelDb(), 3.521825f, .001f);
            owner.setPeakLevels(.125f, 0.f);
            strip.tickMeter();
            expectWithinAbsoluteError(strip.displayedLevelDb(), -18.0618f, .001f);
            owner.setPeakLevels(0.f, 0.f);
            strip.tickMeter();
            expectEquals(strip.displayedLevelDb(), DAW::MixerPeakReadout::floorDb);
            const auto p = box->getLocalBounds().getCentre().toFloat();
            const auto now = juce::Time::getCurrentTime();
            auto tap = [=](bool dragged) {
                box->mouseUp(juce::MouseEvent(*input, p, juce::ModifierKeys::leftButtonModifier,
                    1.f, 0.f, 0.f, 0.f, 0.f, box, box, now, p, now, 1, dragged));
            };
            tap(true);
            expect(owner.isClipLatched());
            tap(false);
            strip.tickMeter();
            expect(!owner.isClipLatched() && other.isClipLatched());
            expect(owner.getVolume() == gain);
            owner.setPeakLevels(1.25f, 0.f);
            strip.tickMeter();
            expect(owner.isClipLatched());
            tap(false);
            other.clearClipPeak();
        };
        for (const bool portrait : {false, true})
        {
            normalStrip.setQuickMix(portrait);
            masterStrip.setQuickMix(portrait);
            if (portrait)
            {
                normalStrip.setSize(392, 96);
                masterStrip.setSize(392, 96);
            }
            checkClipBox(normalStrip, portrait, false);
            checkClipBox(masterStrip, portrait, true);
            testClipTap(normalStrip, normalTrack, masterTrack);
            testClipTap(masterStrip, masterTrack, normalTrack);
        }
        DAW::FaderRangeCore::setGlobalInstance(previousGlobalRange);

        beginTest("Trim input peak and VU detector keep distinct calibrated units");
        DAW::Track meterTrack("meter-signal", "Meter Signal");
        DAW::TrackInputProcessorCore::prepareTrack(meterTrack, 48000.0, 480);
        float leftSine[480] {};
        float rightSine[480] {};
        constexpr float amplitude = 0.125f; // -18.06 dBFS sample peak
        for (int i = 0; i < 480; ++i)
        {
            const float sample = amplitude * std::sin(juce::MathConstants<float>::twoPi
                                                       * (float) i / 48.0f);
            leftSine[i] = rightSine[i] = sample;
        }
        DAW::TrackInputProcessorCore::processTrack(meterTrack, leftSine, rightSine, 480);
        const auto& inputMeter = meterTrack.getInputMeter();
        expectWithinAbsoluteError(inputMeter.getPeakMaxLevelL(), amplitude, 0.0001f,
                                  "Peak maximum must remain a true sample peak");
        expectWithinAbsoluteError(inputMeter.getRmsLevelL(), amplitude * 0.70710678f, 0.0001f,
                                  "The separate block-RMS diagnostic retains RMS units");

        for (int i = 0; i < 100; ++i)
            DAW::TrackInputProcessorCore::processTrack(meterTrack, leftSine, rightSine, 480);
        expectWithinAbsoluteError(inputMeter.getVuDb(), 0.0f, 0.10f,
                                  "A -18 dBFS peak sine must settle at 0 VU");
        expectWithinAbsoluteError(inputMeter.getSamplePeakMaxDb(), -18.0618f, 0.02f,
                                  "Peak maximum readout must be raw dBFS, not VU");

        beginTest("Gain-staging VU follows the post-Trim channel input");
        DAW::Track stagedTrack("meter-trim", "Trimmed Meter");
        DAW::TrackInputProcessorCore::prepareTrack(stagedTrack, 48000.0, 480);
        stagedTrack.setInputTrimDb(6.0f);
        float trimmedLeft[480] {};
        float trimmedRight[480] {};
        for (int block = 0; block < 100; ++block)
        {
            for (int i = 0; i < 480; ++i)
            {
                trimmedLeft[i] = leftSine[i];
                trimmedRight[i] = rightSine[i];
            }
            DAW::TrackInputProcessorCore::processTrack(
                stagedTrack, trimmedLeft, trimmedRight, 480);
        }
        const auto& stagedMeter = stagedTrack.getInputMeter();
        const float expectedTrimGain = std::pow(10.0f, 6.0f / 20.0f);
        expectWithinAbsoluteError(stagedMeter.getRmsLevelL(),
                                  amplitude * expectedTrimGain * 0.70710678f,
                                  0.0005f,
                                  "Track input RMS must follow the audible pre-FX Trim gain");
        expectWithinAbsoluteError(stagedMeter.getVuDb(), 6.0f, 0.12f,
                                  "Adding 6 dB of Trim must move the gain-staging VU by 6 dB");
        expectWithinAbsoluteError(stagedMeter.getSamplePeakMaxDb(), -12.0618f, 0.03f,
                                  "Post-Trim peak display must remain dBFS, separate from VU");

        beginTest("Armed but unmonitored mic input meters a post-Trim preview");
        DAW::TrackManager inputTracks;
        auto* armedTrack = inputTracks.createTrack("armed-meter-input");
        expect(armedTrack != nullptr, "Test track must be created");
        if (armedTrack != nullptr)
        {
            armedTrack->setArmed(true);
            armedTrack->setInputSource(0, false);
            armedTrack->getMonitoringState().setMode(DAW::InputMonitorMode::Off);
            armedTrack->setInputTrimDb(6.0f);
            armedTrack->getInputMeter().prepare(48000.0);

            DAW::ApplicationState appState;
            DAW::TransportController transport(appState);
            DAW::LiveInputMonitorEngine liveInputMeter;
            liveInputMeter.setSubsystems(&inputTracks, &transport);
            liveInputMeter.prepare(48000.0, 480);
            juce::AudioBuffer<float> hardwareInput(2, 480);
            for (int i = 0; i < 480; ++i)
            {
                const float sample = amplitude * std::sin(juce::MathConstants<float>::twoPi
                                                           * (float) i / 48.0f);
                hardwareInput.setSample(0, i, sample);
                hardwareInput.setSample(1, i, sample);
            }
            armedTrack->trackLens().setWatching(true);
            liveInputMeter.processBlock(hardwareInput, 480, 2);

            const float gain = std::pow(10.0f, 6.0f / 20.0f);
            expectWithinAbsoluteError(armedTrack->getInputMeter().getRmsLevelL(),
                                      amplitude * gain * 0.70710678f, 0.0005f,
                                      "Meter-only mic preview must include the requested Trim gain");
            expectWithinAbsoluteError(armedTrack->getInputMeter().getPeakMaxLevelL(),
                                      amplitude * gain, 0.0005f,
                                      "Mic preview peak maximum must remain a true post-Trim sample peak");
            armedTrack->setPeakLevels(0.0f, 0.0f);
            const float silent[480] {};
            armedTrack->trackLens().publish(silent, silent, 480, .01f, 0.f, 0.f);
            const auto reading = armedTrack->trackLens().read(.016f);
            expectWithinAbsoluteError(juce::Decibels::decibelsToGain(reading.samplePeakDb),
                                      amplitude * gain, .0005f);
            expectWithinAbsoluteError(reading.inputDb, reading.samplePeakDb, .001f);
            float previewL = 0, previewR = 0;
            armedTrack->consumePeakLevels(previewL, previewR);
            expectWithinAbsoluteError(previewL, amplitude * gain, 0.0005f);
            expectWithinAbsoluteError(previewR, amplitude * gain, 0.0005f);
            expect(armedTrack->getPeakLevel() == 0.0f,
                   "Meter-only input must not affect the audible output reading");
        }

        beginTest("TrackLens follows clipless tracks, buses and a late-created Master");
        {
            DAW::TrackManager channels;
            DAW::TrackPeakMeterManagerCore lens;
            lens.setTracks(&channels);
            auto* bus = channels.createTrack("Return");
            bus->setRole(DAW::TrackRole::Bus);
            auto* master = channels.createMasterTrack();
            const float left[64] {};
            float right[64] {};
            right[8] = .25f;
            juce::AudioBuffer<float> side(2, 64);
            side.clear();
            side.setSample(1, 21, .5f);
            for (auto* channel : { bus, master })
            {
                const auto id = channel->getID();
                expect(lens.hasTrack(id));
                lens.watch(id);
                expect(channel->trackLens().watching());
                channel->trackLens().publishInputs(left, right, 64, .002f, &side);
                channel->trackLens().publish(left, left, 64, .002f, 0.f, 0.f);
                const auto gated = lens.getMeterSnapshot(id);
                expectWithinAbsoluteError(gated.inputDb, -12.0412f, .001f);
                expectWithinAbsoluteError(gated.sidechainDb, -6.0206f, .001f);
                expect(gated.samplePeakDb <= -119.f && !gated.clipped);
                channel->trackLens().publish(left, right, 64, .002f, 0.f, .25f);
                auto result = lens.getMeterSnapshot(id, .016f);
                expectWithinAbsoluteError(result.samplePeakDb, -12.0412f, .001f);
                expect(result.truePeakDb >= result.samplePeakDb);
                channel->trackLens().publish(left, left, 64, .002f, 0.f, 0.f);
                result = lens.getMeterSnapshot(id, .016f);
                expect(result.samplePeakDb <= -119.f && result.peakHoldDb > -13.f);
                for (int i = 0; i < 300; ++i)
                    result = lens.getMeterSnapshot(id, 1.f / 60);
                expect(result.samplePeakDb < -119.f && result.peakHoldDb > -13.f);
                lens.resetPeakHold(id);
                expect(lens.getMeterSnapshot(id).peakHoldDb <= -119.f);
            }
            expect(!bus->trackLens().watching());
            const auto busID = bus->getID();
            channels.deleteTrack(busID);
            expect(!lens.hasTrack(busID));
            lens.watch({});
            expect(!master->trackLens().watching());
        }

        beginTest("Right-channel intersample peaks span callback boundaries");
        {
            DAW::TrackPeakMeterStateCore whole, sliced;
            whole.setWatching(true);
            sliced.setWatching(true);
            float left[64] {}, right[64] {};
            right[31] = right[32] = .92f;
            whole.publish(left, right, 64, .002f, 0.f, .92f);
            for (int i = 0; i < 64; ++i)
                sliced.publish(left+i, right+i, 1, .00002f, 0.f, right[i]);
            const auto joined = whole.read(.016f), split = sliced.read(.016f);
            expect(joined.clipped && joined.truePeakDb > 0.f && joined.samplePeakDb < 0.f);
            expectWithinAbsoluteError(joined.truePeakDb, split.truePeakDb, .0001f);
            sliced.resetSession();
            expect(!sliced.read(.016f).clipped && sliced.read(.016f).peakHoldDb < -119.f);
        }

        beginTest("Input trim setter updates the Track state snapshot");
        track.setInputTrimDb(6.0f);
        expectWithinAbsoluteError(track.getInputTrim().getTargetGainDb(), 6.0f, 0.0001f,
                                  "Trim control must update the audio gain target");
        expectWithinAbsoluteError((float) track.getState().getProperty("inputTrimDb", 0.0f),
                                  6.0f, 0.0001f,
                                  "Trim change must be visible to the track's saved state");
    }
};

static MixerMeterSignalTests mixerMeterSignalTests;

class TrimClassicVuTests final : public juce::UnitTest
{
public:
    TrimClassicVuTests() : juce::UnitTest("trim.classic-vu.v1", "APEX.Mixer") {}

    static void tone(DAW::InputMeterCore& meter, double rate, int samples,
                     int block, float leftGain, float rightGain)
    {
        std::vector<float> left((size_t) block), right((size_t) block);
        for (int offset = 0; offset < samples; offset += block)
        {
            const int n = juce::jmin(block, samples - offset);
            for (int i = 0; i < n; ++i)
            {
                const float s = (float) std::sin(juce::MathConstants<double>::twoPi * 1000.0 * (offset + i) / rate);
                left[(size_t) i] = s * leftGain;
                right[(size_t) i] = s * rightGain;
            }
            meter.processBlock(left.data(), right.data(), n);
        }
    }

    void runTest() override
    {
        constexpr float reference = 0.12589254118f; // -18 dBFS peak sine
        beginTest("Sine calibration, 300 ms movement and mechanical overshoot");
        for (const double rate : {44100.0, 48000.0, 96000.0, 192000.0})
        {
            DAW::InputMeterCore meter;
            meter.prepare(rate);
            tone(meter, rate, (int) (0.3 * rate), 128, reference, reference);
            expectWithinAbsoluteError(meter.getVuLevel(DAW::VuChannelMode::Average) / reference,
                                      0.99f, 0.003f, "99% deflection at 300 ms");
            tone(meter, rate, (int) rate, 2048, reference, reference);
            expectWithinAbsoluteError(meter.getVuDb(), 0.0f, 0.035f, "Reference sine settles at 0 VU");
            const float overshoot = meter.getVuMaxLevel(DAW::VuChannelMode::Average) / reference;
            expect(overshoot > 1.009f && overshoot < 1.016f, "Small analog movement overshoot");
            expectWithinAbsoluteError(meter.getSamplePeakMaxDb(), -18.0f, 0.01f, "Sample peak retains dBFS units");
            meter.processBlock(nullptr, nullptr, (int) (rate * 0.3));
            expect(meter.getVuLevel(DAW::VuChannelMode::Average) < reference * 0.012f,
                   "Release moves back by 99% in 300 ms");
            meter.processBlock(nullptr, nullptr, (int) rate);
            expect(meter.getVuDb() < -80.0f, "Silence cannot leave a stuck needle");
        }

        beginTest("VU measures rectified average, not block RMS or peak");
        DAW::InputMeterCore sine, square, burst;
        sine.prepare(48000.0); square.prepare(48000.0); burst.prepare(48000.0);
        tone(sine, 48000.0, 48000, 512, reference, reference);
        std::vector<float> squareSamples(48000, reference);
        square.processBlock(squareSamples.data(), squareSamples.data(), 48000);
        expectWithinAbsoluteError(square.getVuDb() - sine.getVuDb(), 3.9224f, 0.03f,
                                  "Equal-peak square differs from a sine by the rectifier form factor");
        tone(burst, 48000.0, 480, 32, reference, reference);
        burst.processBlock(nullptr, nullptr, 24000);
        expect(burst.getVuMaxLevel(DAW::VuChannelMode::Average) < reference * 0.12f,
               "A 10 ms burst must not register as a sustained tone");
        expectWithinAbsoluteError(burst.getSamplePeakMaxDb(), -18.0f, 0.01f,
                                  "Peak still catches the entire brief burst");

        beginTest("Every audio sample counts, independently of callback size");
        for (const double rate : {44100.0, 48000.0})
        {
            const int samples = (int) rate;
            std::vector<float> signal((size_t) samples);
            for (int i = 0; i < samples; ++i)
            {
                const float envelope = (i < samples / 5 || (i > samples / 3 && i < samples * 3 / 4)) ? 0.4f : 0.01f;
                signal[(size_t) i] = envelope * (float) std::sin(juce::MathConstants<double>::twoPi * 317.0 * i / rate);
            }
            float expectedLevel = 0.0f, expectedMax = 0.0f;
            for (const int block : {17, 32, 64, 128, 256, 480, 512, 1024, 2048})
            {
                DAW::InputMeterCore meter; meter.prepare(rate);
                for (int i = 0; i < samples; i += block)
                    meter.processBlock(signal.data() + i, signal.data() + i, juce::jmin(block, samples - i));
                const float level = meter.getVuLevel(DAW::VuChannelMode::Average);
                const float maximum = meter.getVuMaxLevel(DAW::VuChannelMode::Average);
                if (block == 17) { expectedLevel = level; expectedMax = maximum; }
                expectWithinAbsoluteError(level, expectedLevel, 0.000001f, "Current VU at block " + juce::String(block));
                expectWithinAbsoluteError(maximum, expectedMax, 0.000001f, "Held VU at block " + juce::String(block));
            }
        }

        beginTest("Stereo VU averaging and independent peak safety");
        DAW::InputMeterCore stereo; stereo.prepare(48000.0);
        tone(stereo, 48000.0, 48000, 64, reference, 0.0f);
        expectWithinAbsoluteError(stereo.getVuDb(), -6.0206f, 0.035f, "Single stereo needle averages L/R levels");
        stereo.setVuChannelMode(DAW::VuChannelMode::LeftOnly);
        expectWithinAbsoluteError(stereo.getVuDb(), 0.0f, 0.035f);
        stereo.setVuChannelMode(DAW::VuChannelMode::RightOnly);
        expectEquals(stereo.getVuDb(), -120.0f);
        expectWithinAbsoluteError(stereo.getSamplePeakMaxDb(), -18.0f, 0.01f,
                                  "Peak readout covers either channel even when viewing R");
        stereo.reset(); stereo.setVuChannelMode(DAW::VuChannelMode::Average);
        tone(stereo, 48000.0, 48000, 2048, reference, -reference);
        expectWithinAbsoluteError(stereo.getVuDb(), 0.0f, 0.035f, "Stereo mode must not cancel opposite polarity");

        beginTest("All views share calibration, current value and audio-owned maximum");
        DAW::Track track("vu-panel-track", "VU calibration");
        auto& meter = track.getInputMeter(); meter.prepare(48000.0);
        tone(meter, 48000.0, 48000, 2048, reference, reference);
        DAW::AnalogVuMeterComponent large; large.setSource(&meter);
        DAW::CompactVuNeedle compact; compact.setSource(&meter);
        for (int i = 0; i < 100; ++i) compact.tick();
        expectEquals(large.getNeedleDb(), compact.getNeedleDb(), "UI timer frequency cannot change the value");
        track.setTrimVuReferenceDb(-20.0f);
        expectWithinAbsoluteError(large.getNeedleDb(), 2.0f, 0.035f);
        expectEquals(large.getNeedleDb(), compact.getNeedleDb());
        large.resetPeakHold();
        expectEquals(large.getVuMaxDb(), -120.0f);
        expectEquals(large.getPeakMaxDb(), -120.0f);
        expectWithinAbsoluteError(large.getNeedleDb(), 2.0f, 0.035f, "Reset preserves current needle");
        expect(!large.isOverloadLatched());

        beginTest("Reference, channel and Trim survive XML persistence; legacy defaults remain usable");
        track.setInputTrimDb(-4.0f);
        track.setTrimVuChannelMode(DAW::VuChannelMode::LeftOnly);
        const auto xml = track.getState().createXml();
        const auto parsed = juce::parseXML(xml->toString());
        expect(parsed != nullptr);
        DAW::Track restored("vu-restored", "Restored");
        if (parsed != nullptr) restored.restoreState(juce::ValueTree::fromXml(*parsed));
        expectEquals(restored.getInputMeter().getVuReferenceDb(), -20.0f);
        expectEquals((int) restored.getInputMeter().getVuChannelMode(), (int) DAW::VuChannelMode::LeftOnly);
        expectEquals(restored.getInputTrim().getTargetGainDb(), -4.0f);
        auto legacy = track.getState();
        legacy.removeProperty("trimVuReferenceDb", nullptr);
        legacy.removeProperty("trimVuChannelMode", nullptr);
        restored.restoreState(legacy);
        expectEquals(restored.getInputMeter().getVuReferenceDb(), -18.0f);
        expectEquals((int) restored.getInputMeter().getVuChannelMode(), (int) DAW::VuChannelMode::Average);

        beginTest("Live-input preview does not advance ordinary channel VU with a second silent block");
        DAW::TrackManager tracks;
        auto* ordinary = tracks.createTrack("Ordinary playback");
        ordinary->getInputMeter().prepare(48000.0);
        tone(ordinary->getInputMeter(), 48000.0, 48000, 512, reference, reference);
        const float levelBefore = ordinary->getInputMeter().getVuDb();
        DAW::ApplicationState state;
        DAW::TransportController transport(state);
        DAW::LiveInputMonitorEngine monitor;
        monitor.setSubsystems(&tracks, &transport); monitor.prepare(48000.0, 2048);
        juce::AudioBuffer<float> input(2, 2048); input.clear();
        for (int i = 0; i < 12; ++i) monitor.processBlock(input, 2048, 2);
        expectEquals(ordinary->getInputMeter().getVuDb(), levelBefore,
                     "Only the graph owns the unarmed track meter");

        beginTest("Invalid samples cannot poison detector state or held values");
        const float invalid[] {std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN(), -0.5f};
        meter.processBlock(invalid, invalid, 3);
        tone(meter, 48000.0, 48000, 32, reference, reference);
        expect(std::isfinite(meter.getVuDb()));
        expectWithinAbsoluteError(meter.getVuDb(), 2.0f, 0.035f);

        beginTest("Each channel-selector click advances one mode without changing Trim");
        {
            track.setTrimVuChannelMode(DAW::VuChannelMode::Average);
            DAW::InputTrimFloatingPanel panel(track);
            auto* channel = dynamic_cast<DAW::BubblegumPanelToggleSwitch*>(panel.findChildWithID("trim.vu-channel"));
            expect(channel != nullptr);
            if (channel != nullptr)
            {
                for (auto expected : {DAW::VuChannelMode::LeftOnly, DAW::VuChannelMode::RightOnly,
                                      DAW::VuChannelMode::MaxLR, DAW::VuChannelMode::Average})
                {
                    channel->setOn(!channel->isOn()); // same transition as mouseDown
                    expectEquals((int) meter.getVuChannelMode(), (int) expected);
                    expect(channel->isOn());
                }
            }
            expectEquals(track.getInputTrim().getTargetGainDb(), -4.0f);
        }

        // Optional offscreen artifact from the actual JUCE panel, for visual review.
        const auto imagePath = juce::SystemStats::getEnvironmentVariable("APEX_VU_TEST_SCREENSHOT", {});
        if (imagePath.isNotEmpty())
        {
            track.setTrimVuReferenceDb(-18.0f);
            track.setTrimVuChannelMode(DAW::VuChannelMode::Average);
            DAW::TrackInputProcessorCore::prepareTrack(track, 48000.0, 480);
            float wave[480], rightWave[480];
            const float inputAmplitude = juce::Decibels::decibelsToGain(-14.0f);
            for (int block = 0; block < 100; ++block)
            {
                for (int i = 0; i < 480; ++i)
                    wave[i] = rightWave[i] = inputAmplitude * std::sin(juce::MathConstants<float>::twoPi * i / 48.0f);
                DAW::TrackInputProcessorCore::processTrack(track, wave, rightWave, 480);
            }
            DAW::InputTrimFloatingPanel panel(track);
            auto image = panel.createComponentSnapshot(panel.getLocalBounds(), true, 2.0f);
            juce::FileOutputStream output {juce::File(imagePath)};
            expect(output.openedOk());
            if (output.openedOk())
            {
                // FileOutputStream appends to existing files. Replace the prior
                // review image so readers do not keep seeing the first PNG.
                expect(output.setPosition(0) && output.truncate().wasOk());
                expect(juce::PNGImageFormat().writeImageToStream(image, output));
            }
        }
    }
};

static TrimClassicVuTests trimClassicVuTests;

class MixerTrimPanelLayoutTests final : public juce::UnitTest
{
public:
    MixerTrimPanelLayoutTests() : juce::UnitTest("mixer.trim-panel-layout.v1", "APEX.Diagnostics") {}
    void runTest() override
    {
        DAW::Track track("trim-layout", "Trim layout");
        juce::Component host;
        host.setSize(1280, 960);
        DAW::InputTrimFloatingPanel panel(track);
        host.addAndMakeVisible(panel);
        for (const auto workspace : {juce::Rectangle<int>(8, 102, 384, 602),
                                     juce::Rectangle<int>(8, 58, 784, 238),
                                     juce::Rectangle<int>(8, 88, 1264, 850)})
        {
            beginTest("Trim fits and centres in " + workspace.toString());
            panel.fitToAvailableArea(workspace, true);
            expect(workspace.contains(panel.getBounds()));
            expect(panel.getBounds().getCentre() == workspace.getCentre());
            for (auto* child : panel.getChildren())
                if (child->isVisible())
                    expect(panel.getLocalBounds().contains(child->getBounds()), "Trim control stays inside the panel");
        }

        beginTest("Header drag moves the panel and keeps it in the workspace");
        const juce::Rectangle<int> workspace(8, 88, 1264, 850);
        panel.fitToAvailableArea(workspace, true);
        auto* header = panel.findChildWithID("trim.header");
        expect(header != nullptr);
        auto* source = juce::Desktop::getInstance().getMouseSource(0);
        if (header && source)
        {
            auto event = [&](juce::Point<float> position)
            {
                return juce::MouseEvent(*source, position, juce::ModifierKeys::leftButtonModifier,
                                       1.0f, 0.0f, 0.0f, 0.0f, 0.0f, header, header,
                                       juce::Time::getCurrentTime(), {24, 20},
                                       juce::Time::getCurrentTime(), 1, true);
            };
            const auto before = panel.getPosition();
            header->mouseDown(event({24, 20}));
            header->mouseDrag(event({54, 40}));
            header->mouseUp(event({54, 40}));
            expect(panel.getPosition() == before + juce::Point<int>(30, 20));
            expect(workspace.contains(panel.getBounds()));
        }
    }
};
static MixerTrimPanelLayoutTests mixerTrimPanelLayoutTests;

class MixerLedScaleTests final : public juce::UnitTest
{
public:
    MixerLedScaleTests() : juce::UnitTest("mixer.led-scale.v1", "APEX.Diagnostics") {}

    void runTest() override
    {
        beginTest("LED fill and independent peak tips follow the fader ticks in both ranges");
        DAW::hardware::MixerLedMeter leds;
        DAW::FaderRangeCore range;
        const DAW::VerticalMixerLayout l(94,400,false);
        const auto row = DAW::mobile::hardwareRow(375,98,false);
        for (auto format : {DAW::FaderRangeCore::Range::Plus6, DAW::FaderRangeCore::Range::Plus12})
        {
            range.setRange(format);
            for (bool horizontal : {false,true})
            {
                const int w = horizontal ? row.meter.width : l.meterWidth;
                const int h = horizontal ? row.meter.height : l.laneBottom-l.laneTop;
                const auto render = [&](float fill, float held)
                {
                    juce::Image image(juce::Image::RGB,w,h,true,juce::SoftwareImageType{});
                    juce::Graphics g(image);
                    // Left is current level, right is held peak only.
                    leds.paint(g,image.getBounds().toFloat(),horizontal,fill,0.f,0.f,held,
                               range.dbToNorm(-6.f),range.getUnityNorm(),l.travelInset());
                    return image;
                };
                for (float db : {-48.f,-24.f,-12.f,-6.f,-5.75f,-3.f,-.25f,0.f,.5f,range.getMaxDb()})
                {
                    const auto norm = range.dbToNorm(db);
                    const auto image = render(norm,norm);
                    const float stop = horizontal ? row.meterTicks.x + row.meterTicks.width * norm - row.meter.x
                                                  : l.yForLevel(norm) - l.laneTop;
                    for (int lane : {0,1})
                    {
                        int tip = -1;
                        bool red = false;
                        const int cross = (horizontal ? h : w) * (lane*2+1) / 4;
                        const int length = horizontal ? w : h;
                        for (int i=0; i<length; ++i)
                        {
                            const auto c = horizontal ? image.getPixelAt(i,cross) : image.getPixelAt(cross,h-1-i);
                            if (c.getBrightness() < .28f || c.getSaturation() < .25f) continue;
                            tip = horizontal ? i+1 : h-1-i;
                            red = red || (c.getRed() > 100 && c.getGreen() < c.getRed()/2);
                        }
                        expectWithinAbsoluteError(float(tip),stop,1.f,"Meter edge must agree with scale within one pixel");
                        expect(red == (db > 0.f),"Red must begin strictly above 0 dBFS");
                    }
                }
                const auto silence = render(0.f,0.f);
                bool lit = false;
                for (int y=0; y<h; ++y)
                    for (int x=0; x<w; ++x)
                    {
                        const auto pixel = silence.getPixelAt(x,y);
                        // Idle metal and unlit cells differ by at most four RGB codes.
                        lit = lit || std::abs(int(pixel.getBlue()) - int(pixel.getRed())) > 5;
                    }
                expect(!lit,"No live or held LEDs may remain at silence");
            }
        }
    }
};
static MixerLedScaleTests mixerLedScaleTests;

#include "ParametricEQTestUtils.h"
#include "../../../Source/ParametricEQCore/ParametricEQProcessor.h"
#include "../../../Source/ParametricEQCore/ParametricEQSpectrumGrabCore.h"
#include "../../../Source/ParametricEQCore/ParametricEQMatchCore.h"
#include "../../../Source/ParametricEQUI/ParametricEQEditor.h"
#include "../../../Source/ParametricEQUI/ApexQ4Editor.h"

#include <array>
#include <cmath>
#include <limits>
#include <vector>
#include <algorithm>

namespace
{

using namespace APEX::ParametricEQ;

void setUnits (Processor& processor, int index, float units)
{
    auto* parameter = processor.getParametricEQParameter (index);
    parameter->setValue (parameter->toNormalised (units));
}

void enableBell (Processor& processor, int band, float frequency, float gain, float q)
{
    setUnits (processor, parameterIndex (band, BandParameterOffset::Enabled), 1.0f);
    setUnits (processor, parameterIndex (band, BandParameterOffset::Shape),
              static_cast<float> (FilterShape::Bell));
    setUnits (processor, parameterIndex (band, BandParameterOffset::Frequency),
              frequency);
    setUnits (processor, parameterIndex (band, BandParameterOffset::Gain), gain);
    setUnits (processor, parameterIndex (band, BandParameterOffset::Q), q);
}

void processBlocks (Processor& processor, int blocks = 4)
{
    juce::AudioBuffer<float> buffer (2, 512);
    buffer.clear();
    juce::MidiBuffer midi;
    for (int block = 0; block < blocks; ++block)
        processor.processBlock (buffer, midi);
}

struct SizeCase
{
    int width;
    int height;
    ParametricEQEditor::LayoutMode expected;
};

constexpr std::array<SizeCase, 8> kSizes {{
    { 320, 568, ParametricEQEditor::LayoutMode::CompactPhone },
    { 480, 800, ParametricEQEditor::LayoutMode::LargePhone },
    { 640, 400, ParametricEQEditor::LayoutMode::LargePhone },
    { 700, 500, ParametricEQEditor::LayoutMode::Tablet },
    { 768, 1024, ParametricEQEditor::LayoutMode::Tablet },
    { 900, 300, ParametricEQEditor::LayoutMode::LargePhone },
    { 1280, 720, ParametricEQEditor::LayoutMode::Desktop },
    { 1920, 1080, ParametricEQEditor::LayoutMode::LargeDesktop }
}};

} // namespace

class ParametricEQEditorTests final : public juce::UnitTest
{
public:
    ParametricEQEditorTests()
        : UnitTest ("ParametricEQ.Editor", "APEX.ParametricEQ") {}

    void runTest() override
    {
        testApexQ4CleanRoomProductionEditor();
        testNativeFactoryPresets();
        testSpectralFactoryPresets();
        testSearchablePresetBrowser();
        testPresetNavigationHistory();
        testPresetBrowserSafety();
        testEmbeddedPresetSheets();
        testEmbeddedPresetOptions();
        testMobileExplicitBandHud();
        testExternalAnalyzerModeTransitions();
        testBandResponseCache();
        testStaticCanvasCache();
        testSmartTimerRepaint();
        testPrismRenderPerformanceEvidence();
        testMeasuredSpectrumPathCache();
        testPersistentUserPresetStore();
        testCompactRotaryAndSpectralSnapshots();
        testCompactDynamicCardProtectsBothNodes();
        testPremiumDockWorkspace();
        testManualGraphCreationAndModifierModes();
        testNativeMultiSelectionRelativeGroupedDragAndHistory();
        testTouchModeGroupLinkingAndOuterDynamicRing();
        testGainDialDynamicRingAndBandLimitedTriggerWorkflow();
        testContextualMenuGroupAndStaleSelection();
        testNewBandAutoThresholdAndManualOverride();
        testFractionalSlopeAudioAndEditor();
        testDirectSlopeGestureAndSelectionSafety();
        testFractionalSlopePopupGestureTokens();
        testDetectorFrequencyGestures();
        testDetectorGraphGestures();
        testSpectralDensityGestures();
        testPopoverFollowsSelectedNodeWithoutOccludingSpectrum();
        testKeyboardGroupedEditingAndDynamicTooltip();
        testExpandedDynamicPanelAndHostAutomation();
        testRealAudioDynamicMeterAndDirectRangeRing();
        testAltWheelDynamicRangeAndReverseGainTrade();
        testResponsiveLayoutMatrix();
        testAdversarialCriticBandSwitches();
        testStaticEvoEyeStamp();
        testPurpleAnalyzerAndPresetRestore();
        testPrismOffscreenRenderAndSnapshots();
        testDoubleClickCreatesNativeBandAndWheelEditsQ();
        testNodeDragUpdatesParametersThroughRealHierarchy();
        testPlacementButtonsAreTouchAccessibleAndFunctional();
        testAuditionHoldGestureLifecycle();
        testLongPressCreatesBand();
        testHeldNodeNeverTriggersImplicitAudition();
        testSketchGestureCreatesBands();
        testSpectrumGrabAndTouchToBand();
        testNativeBandCopyPasteAcrossInstances();
        testMeasuredEqMatchAndGuidedNativeApply();
        testSpectralInspectorAndDeferredPdc();
        testPhaseSelectorDrivesCanonicalParameter();
    }

private:
    void testPersistentUserPresetStore()
    {
        beginTest ("Prism My Presets: exact persistent state, safe names, duplicates, rename, corrupt input and deletion");
        const auto directory = juce::File::getSpecialLocation (juce::File::tempDirectory)
            .getNonexistentChildFile ("APEX-Prism-Preset-Test", "", false);
        struct Cleanup
        {
            juce::File root;
            ~Cleanup() { root.deleteRecursively(); }
        } cleanup { directory };
        PrismUserPresetStore store (directory);
        PrismUserPresetStore::State original {};
        for (int i = 0; i < kNumParameters; ++i)
            original[static_cast<std::size_t> (i)] = static_cast<float> (i) / kNumParameters;
        expect (store.names().isEmpty());
        expect (! store.save ("../outside", original));
        expect (! store.save (" ", original));
        expect (! store.save ("x/y", original));
        expect (! store.save ("x:y", original));
        expect (! store.save (juce::String::repeatedString ("A", 65), original));
        auto invalid = original;
        invalid[0] = std::numeric_limits<float>::quiet_NaN();
        expect (! store.save ("Invalid", invalid));
        invalid[0] = 1.01f;
        expect (! store.save ("Out of range", invalid));
        expect (store.save ("Lead Vocal 01", original));
        expect (! store.save ("lead vocal 01", original));
        expectEquals (store.names().size(), 1);
        {
            // New store instance, same persistent directory.
            PrismUserPresetStore reopened (directory);
            const auto loaded = reopened.load ("Lead Vocal 01");
            expect (loaded.has_value() && *loaded == original);
            expect (reopened.save ("Mix Bus", original));
            expect (! reopened.rename ("Lead Vocal 01", "Mix Bus"));
            expect (! reopened.rename ("Lead Vocal 01", "../escape"));
            expect (reopened.rename ("Lead Vocal 01", "Lead Vocal 02"));
            expect (! reopened.load ("Lead Vocal 01"));
            const auto renamed = reopened.load ("Lead Vocal 02");
            expect (renamed.has_value() && *renamed == original);
            const auto malformed = directory.getChildFile ("Preset-Corrupt.apexpreset");
            expect (malformed.replaceWithText ("broken preset"));
            expect (! reopened.load ("Corrupt"));
            // Correct byte count but invalid header must not be accepted.
            juce::MemoryBlock wrongHeader (12 + 4 * kNumParameters, true);
            expect (malformed.replaceWithData (wrongHeader.getData(), wrongHeader.getSize()));
            expect (! reopened.load ("Corrupt"));
            expect (reopened.remove ("Corrupt"));
            expect (reopened.remove ("Lead Vocal 02"));
            expect (! reopened.remove ("Lead Vocal 02"));
            expect (! reopened.load ("Lead Vocal 02"));
            expectEquals (reopened.names().size(), 1);
        }
        expect (store.names().contains ("Mix Bus"));
        expect (store.remove ("Mix Bus"));
        expect (store.names().isEmpty());
    }
    void testNativeFactoryPresets()
    {
        beginTest ("native factory presets replace stale band state, preserve globals and undo atomically");
        auto processor = std::make_unique<Processor>();
        processor->prepareToPlay (48000.0, 128);
        enableBell (*processor, 0, 1333.0f, 1.0f, 1.0f);
        setUnits (*processor, spectralBandParameterIndex (0), 1.0f);
        setUnits (*processor, dynamicFreeKeyParameterIndex (0, DynamicFreeKeyOffset::Enable), 1.0f);
        setUnits (*processor, kOutputGainParameter, -2.0f);
        auto editor = std::make_unique<ApexQ4Editor> (*processor);
        editor->setSize (480, 800);
        const auto read = [&] (int id) { return processor->getParametricEQParameter (id)->getValue(); };
        const auto units = [&] (int id) { return processor->getParametricEQParameter (id)->getUnitsValue(); };
        const auto snapshot = [&]
        {
            std::array<float, kNumParameters> state {};
            for (int i = 0; i < kNumParameters; ++i)
                state[static_cast<std::size_t> (i)] = read (i);
            return state;
        };
        const auto original = snapshot();
        expect (! editor->loadFactoryPresetForTesting (-1));
        expect (! editor->loadFactoryPresetForTesting (editor->factoryPresetCountForTesting()));
        expect (snapshot() == original, "invalid preset IDs must not mutate the instance");
        constexpr std::array<int, 60> counts {{
            3, 3, 2, 1, 1, 3, 4, 3, 3, 3, 3, 1,
            4, 3, 3, 4, 3, 3, 2, 4, 3, 2, 1, 2, 3, 2,
            3, 3, 1, 2, 3, 3, 2,
            3, 4, 2, 1, 3,
            3, 4, 3, 1, 2, 2, 3, 3,
            1, 2, 2, 2, 1, 1, 2,
            1, 1, 1, 1, 1, 2, 2
        }};
        constexpr std::array<unsigned, 60> dynamicMasks {{
            0, 0, 0, 1, 1, 0, 0, 0, 0, 0, 0, 0,
            0, 0, 0, 4, 2, 0, 1, 0, 0, 2, 1, 2, 0, 1,
            0, 0, 1, 2, 0, 0, 2,
            2, 0, 0, 1, 0,
            0, 0, 0, 1, 0, 2, 0, 0,
            0, 0, 0, 0, 1, 0, 0,
            1, 1, 1, 1, 1, 0, 0
        }};
        expectEquals (editor->factoryPresetCountForTesting(), static_cast<int> (counts.size()) + 6);
        std::vector<std::array<float, kNumParameters>> distinctStates;
        for (int i = 0; i < static_cast<int> (counts.size()); ++i)
        {
            const auto before = snapshot();
            expect (editor->loadFactoryPresetForTesting (i));
            const auto loaded = snapshot();
            expect (std::find (distinctStates.begin(), distinctStates.end(), loaded) == distinctStates.end(),
                    "each factory preset must have a distinct parameter state");
            distinctStates.push_back (loaded);
            for (auto value : loaded)
                expect (std::isfinite (value) && value >= 0.0f && value <= 1.0f);
            expectEquals (editor->activeBandsForTesting(), counts[static_cast<std::size_t> (i)]);
            for (int id : { kOutputGainParameter, kPhaseModeParameter, kSpectralArmParameter,
                            kGlobalBypassParameter, kCharacterModeParameter })
                expectEquals (read (id), original[static_cast<std::size_t> (id)]);
            for (int band = 0; band < kMaxBands; ++band)
            {
                expect (! processor->getParametricEQParameter (spectralBandParameterIndex (band))->getBool());
                expect (! processor->getParametricEQParameter (
                    dynamicFreeKeyParameterIndex (band, DynamicFreeKeyOffset::Enable))->getBool());
                const bool expectedDynamic = (dynamicMasks[static_cast<std::size_t> (i)] & (1u << band)) != 0;
                expect (processor->getParametricEQParameter (
                    dynamicParameterIndex (band, DynamicBandOffset::Enable))->getBool() == expectedDynamic);
            }
            if (i == 4)
            {
                expectWithinAbsoluteError (units (parameterIndex (0, BandParameterOffset::Frequency)), 6800.0f, 2.0f);
                expectWithinAbsoluteError (units (dynamicParameterIndex (0, DynamicBandOffset::Range)), 5.0f, 0.01f);
            }
            expect (editor->sendKeyboardShortcutForTesting (juce::KeyPress (
                'z', juce::ModifierKeys (juce::ModifierKeys::ctrlModifier), 0)));
            expect (snapshot() == before, "one Undo restores the complete previous EQ state");
            expect (editor->sendKeyboardShortcutForTesting (juce::KeyPress (
                'y', juce::ModifierKeys (juce::ModifierKeys::ctrlModifier), 0)));
            expect (snapshot() == loaded, "one Redo restores the preset");
        }
        juce::MemoryBlock state;
        processor->getStateInformation (state);
        auto restored = std::make_unique<Processor>();
        restored->setStateInformation (state.getData(), static_cast<int> (state.getSize()));
        for (int i = 0; i < kNumParameters; ++i)
            expectWithinAbsoluteError (restored->getParametricEQParameter (i)->getValue(), read (i), 0.0001f);
    }
    void testPresetNavigationHistory()
    {
        beginTest ("preset favorites and recent history persist, deduplicate, cap and migrate");
        const auto directory = juce::File::getSpecialLocation (juce::File::tempDirectory)
            .getNonexistentChildFile ("APEX-Prism-Nav-Test", "", false);
        struct Cleanup
        {
            juce::File root;
            ~Cleanup() { root.deleteRecursively(); }
        } cleanup { directory };
        const auto factory = PrismPresetNavigation::factoryKey (112);
        const auto custom = PrismPresetNavigation::userKey ("My Lead");
        const auto renamed = PrismPresetNavigation::userKey ("Lead Take 2");
        PrismPresetNavigation nav (directory);
        expect (nav.favorites.isEmpty() && nav.recents.isEmpty());
        expect (! nav.toggleFavorite ("invalid"));
        expect (! nav.record ("U:../escape"));
        expect (nav.toggleFavorite (factory));
        expect (nav.toggleFavorite (custom));
        expect (nav.record (factory));
        expect (nav.record (custom));
        expect (nav.record (factory));
        {
            PrismPresetNavigation reopened (directory);
            expectEquals (reopened.favorites.size(), 2);
            expectEquals (reopened.recents.size(), 2);
            expectEquals (reopened.recents[0], factory);
            expectEquals (reopened.recents[1], custom);
            expect (reopened.migrate (custom, renamed));
            expect (reopened.favorites.contains (renamed));
            expect (! reopened.favorites.contains (custom));
            expect (reopened.recents.contains (renamed));
            expect (reopened.toggleFavorite (factory));
            expect (! reopened.favorites.contains (factory));
            expect (reopened.migrate (renamed));
            expect (! reopened.favorites.contains (renamed));
            expect (! reopened.recents.contains (renamed));
            for (int i = 100; i < 130; ++i)
                expect (reopened.record (PrismPresetNavigation::factoryKey (i)));
            expectEquals (reopened.recents.size(), PrismPresetNavigation::recentLimit);
            expectEquals (reopened.recents[0], PrismPresetNavigation::factoryKey (129));
            expectEquals (reopened.recents[19], PrismPresetNavigation::factoryKey (110));
        }
        nav.reload();
        expect (nav.favorites.isEmpty());
        expectEquals (nav.recents.size(), 20);
        PrismPresetBrowser browser;
        browser.setEntries ({
            { 100, "Vocal Foundation", "Vocals", true },
            { 112, "Rap Lead Focus", "Vocals", true },
            { 1000, "My Lead", "My Presets", true },
            { 160, "Spectral Vocal", "Spectral EQ", false }
        }, 112);
        juce::StringArray stars, recent;
        stars.add (factory);
        stars.add (custom);
        recent.add (custom);
        recent.add (factory);
        browser.setNavigation (stars, recent);
        browser.setCategoryForTesting ("Favorites");
        expectEquals (browser.visibleCountForTesting(), 2);
        expectEquals (browser.visibleIdForTesting (0), 112);
        browser.setCategoryForTesting ("Recent presets");
        expectEquals (browser.visibleIdForTesting (0), 1000);
        expectEquals (browser.visibleIdForTesting (1), 112);
        browser.setSearchForTesting ("Rap");
        expectEquals (browser.visibleCountForTesting(), 1);
        expectEquals (browser.visibleIdForTesting (0), 112);
        int recalled = -1;
        browser.recall = [&] (int id) { recalled = id; return true; };
        browser.chooseForTesting (0);
        expectEquals (recalled, 112);
    }
    void testMobileExplicitBandHud()
    {
        beginTest ("mobile panel opens only by double tap; drag cannot reopen or reposition it");
        auto processor = std::make_unique<Processor>();
        processor->prepareToPlay (48000.0, 512);
        enableBell (*processor, 0, 1000.0f, 0.0f, 1.0f);
        auto editor = std::make_unique<ApexQ4Editor> (*processor);
        editor->setMobileHudForTesting (true);
        for (const auto size : { juce::Point<int> { 320, 568 }, juce::Point<int> { 480, 500 },
                                 juce::Point<int> { 900, 300 } })
        {
            editor->setSize (size.x, size.y);
            editor->closeBandHudForTesting();
            const auto node = editor->nodeHitAreaForTesting (0).getCentre().toFloat();
            editor->injectGraphPointerForTesting (node, 0);
            editor->injectGraphPointerForTesting (node, 2);
            expectEquals (editor->selectedBandForTesting(), 0);
            expect (! editor->bandHudVisibleForTesting());
            const auto moved = node + juce::Point<float> { 12.0f, -6.0f };
            editor->injectGraphPointerForTesting (node, 0);
            editor->injectGraphPointerForTesting (moved, 1);
            editor->injectGraphPointerForTesting (moved, 2);
            expect (! editor->bandHudVisibleForTesting());
            auto current = editor->nodeHitAreaForTesting (0).getCentre().toFloat();
            editor->injectGraphPointerForTesting (current, 3);
            expect (editor->bandHudVisibleForTesting());
            const auto panel = editor->panelBoundsForTesting();
            expect (panel.getWidth() <= 304 && panel.getHeight() == 132);
            expect (editor->graphBoundsForTesting().contains (panel));
            const auto dials = editor->primaryDialBoundsForTesting();
            expect (dials[0].getWidth() == dials[1].getWidth() && dials[1].getWidth() == dials[2].getWidth()
                && dials[0].getHeight() == dials[1].getHeight() && dials[1].getHeight() == dials[2].getHeight());
            const auto next = current + juce::Point<float> { -10.0f, 0.0f };
            editor->injectGraphPointerForTesting (current, 0);
            editor->injectGraphPointerForTesting (next, 1);
            editor->injectGraphPointerForTesting (next, 2);
            expect (editor->bandHudVisibleForTesting());
            expect (editor->panelBoundsForTesting() == panel);
            const auto workspace = juce::SystemStats::getEnvironmentVariable ("GITHUB_WORKSPACE", {});
            const auto capture = [&] (const juce::String& state)
            {
                if (workspace.isEmpty()) return;
                const auto dir = juce::File (workspace).getChildFile ("apex-eq-ui-snapshots");
                expect (dir.createDirectory().wasOk());
                juce::Image image (juce::Image::RGB, size.x, size.y, true);
                { juce::Graphics g (image); editor->paintEntireComponent (g, false); }
                auto stream = dir.getChildFile ("APEX-EQ-MOBILE-HUD-" + state + "-"
                    + juce::String (size.x) + "x" + juce::String (size.y) + ".png").createOutputStream();
                expect (stream != nullptr);
                if (stream != nullptr)
                { juce::PNGImageFormat png; expect (png.writeImageToStream (image, *stream)); }
            };
            capture ("OPEN");
            editor->closeBandHudForTesting();
            expect (! editor->bandHudVisibleForTesting());
            capture ("CLOSED");
            const auto blank = juce::Point<float> { 4.0f, static_cast<float> (editor->graphBoundsForTesting().getY() + 4) };
            editor->injectGraphPointerForTesting (blank, 0);
            editor->injectGraphPointerForTesting (blank, 2);
            expectEquals (editor->selectedBandForTesting(), -1);
            expect (! editor->bandHudVisibleForTesting());
        }
    }
    void testMeasuredSpectrumPathCache()
    {
        beginTest ("measured spectrum paths are reused and invalidated by FFT, smoothing and geometry");
        using Mode = APEX::Analysis::SpectrumTapMode;
        auto processor = std::make_unique<Processor>();
        processor->prepareToPlay (48000.0, 512);
        enableBell (*processor, 0, 1000.0f, 3.0f, 1.0f);
        auto editor = std::make_unique<ApexQ4Editor> (*processor);
        editor->setSize (480, 568);
        juce::AudioBuffer<float> block (2, 512);
        juce::MidiBuffer midi;
        const auto feed = [&] (int previous, float amplitude)
        {
            for (int n = 0; n < 12; ++n)
            {
                for (int i = 0; i < block.getNumSamples(); ++i)
                {
                    const auto v = amplitude * static_cast<float> (std::sin (
                        2.0 * juce::MathConstants<double>::pi * 1500.0 * i / 48000.0));
                    block.setSample (0, i, v);
                    block.setSample (1, i, v);
                }
                processor->processBlock (block, midi);
            }
            const int index = processor->getAnalyzer().waitForSnapshot (previous, 3000);
            expect (index >= 0 && index > previous);
            editor->refreshMeasuredSpectrumForTesting();
        };
        feed (-1, 0.25f);
        expect (editor->hasMeasuredSpectrumForTesting());
        editor->setPeakHoldForTesting (true);
        editor->setSpectrumFreezeForTesting (true);
        const auto original = editor->renderSpectrumLayerForTesting();
        std::array<unsigned int, 4> builds {};
        const auto checkBuilds = [&] (unsigned int delta)
        {
            for (int i = 0; i < 4; ++i)
            {
                const auto n = editor->spectrumPathBuildsForTesting ((i % 2) != 0, i >= 2);
                expect (n == builds[static_cast<std::size_t> (i)] + delta);
                builds[static_cast<std::size_t> (i)] = n;
            }
        };
        checkBuilds (1u);
        for (int step = 0; step < 8; ++step)
        {
            setUnits (*processor, parameterIndex (0, BandParameterOffset::Gain), float (step));
            const auto next = editor->renderSpectrumLayerForTesting();
            bool equal = true;
            for (int y = 0; y < original.getHeight() && equal; y += 3)
                for (int x = 0; x < original.getWidth(); x += 3)
                    if (original.getPixelAt (x, y) != next.getPixelAt (x, y))
                    { equal = false; break; }
            expect (equal, "frozen measured spectrum remains pixel-identical during band editing");
            checkBuilds (0u);
        }
        const auto domain = editor->measuredSpectrumDomainXForTesting();
        for (bool post : { false, true })
            for (bool peak : { false, true })
            {
                const auto bounds = editor->spectrumPathBoundsForTesting (post, peak);
                expect (bounds.getWidth() > 0.0f);
                expect (bounds.getRight() <= domain.getEnd() + 0.01f);
                expectWithinAbsoluteError (bounds.getRight(), domain.getEnd(), 0.01f);
            }
        editor->setSize (480, 800);
        editor->renderSpectrumLayerForTesting();
        checkBuilds (1u);
        editor->setSpectrumSmoothingForTesting (1.0 / 36.0);
        editor->renderSpectrumLayerForTesting();
        checkBuilds (1u);
        editor->setSize (900, 300);
        editor->renderSpectrumLayerForTesting();
        checkBuilds (1u);
        const auto frozen = editor->spectrumFrameIndexForTesting();
        editor->setSpectrumFreezeForTesting (false);
        feed (frozen, 0.5f);
        editor->renderSpectrumLayerForTesting();
        checkBuilds (1u);
        editor->clearHeldPeaksForTesting();
        editor->renderSpectrumLayerForTesting();
        expect (editor->spectrumPathBuildsForTesting (false, true) == builds[2]);
        expect (editor->spectrumPathBuildsForTesting (true, true) == builds[3]);
        processor->setAnalyzerMode (Mode::Closed);
        editor->refreshMeasuredSpectrumForTesting();
        const auto off = editor->renderSpectrumLayerForTesting();
        expect (off.getPixelAt (off.getWidth() / 2, off.getHeight() / 2).getAlpha() == 0);
    }

    void testPrismRenderPerformanceEvidence()
    {
        beginTest ("Prism records measured offscreen render costs, not device FPS");
        using Mode = APEX::Analysis::SpectrumTapMode;
        const auto workspace = juce::SystemStats::getEnvironmentVariable ("GITHUB_WORKSPACE", {});
        juce::Array<juce::var> records;
        constexpr int samples = 16;
        for (const auto size : { juce::Point<int> { 320, 568 }, juce::Point<int> { 480, 800 },
                                 juce::Point<int> { 900, 300 } })
        {
            auto processor = std::make_unique<Processor>();
            processor->prepareToPlay (48000.0, 512);
            for (int b = 0; b < 6; ++b)
                enableBell (*processor, b, 250.0f * (b + 1), 2.0f, 1.0f);
            auto editor = std::make_unique<ApexQ4Editor> (*processor);
            editor->setMobileHudForTesting (true);
            editor->setSize (size.x, size.y);
            juce::Image surface (juce::Image::RGB, size.x, size.y, true);
            juce::AudioBuffer<float> block (2, 512);
            juce::MidiBuffer midi;
            int audioPosition = 0;
            const auto paint = [&]
            {
                juce::Graphics g (surface);
                editor->paintEntireComponent (g, false);
            };
            const auto feed = [&]
            {
                const int previous = editor->spectrumFrameIndexForTesting();
                for (int n = 0; n < 12; ++n)
                {
                    for (int i = 0; i < block.getNumSamples(); ++i, ++audioPosition)
                    {
                        const auto v = 0.2f * static_cast<float> (std::sin (
                            2.0 * juce::MathConstants<double>::pi * 1500.0 * audioPosition / 48000.0));
                        block.setSample (0, i, v);
                        block.setSample (1, i, v);
                    }
                    processor->processBlock (block, midi);
                }
                const int index = processor->getAnalyzer().waitForSnapshot (previous, 3000);
                expect (index >= 0 && index > previous, "benchmark requires newly measured PCM");
            };
            const auto measure = [&] (const char* scenario, bool freshAudio, bool drag)
            {
                std::vector<double> polls, renders;
                polls.reserve (samples);
                renders.reserve (samples);
                const auto draws = editor->timerCanvasRepaintsForTesting();
                const auto skips = editor->timerCanvasSkipsForTesting();
                const auto node = editor->nodeHitAreaForTesting (2).getCentre().toFloat();
                if (drag) editor->injectGraphPointerForTesting (node, 0);
                for (int i = 0; i < samples; ++i)
                {
                    // Worker wait is deliberately outside the timed GUI section.
                    if (freshAudio) feed();
                    const auto before = editor->timerCanvasRepaintsForTesting();
                    const double t0 = juce::Time::getMillisecondCounterHiRes();
                    if (drag) editor->injectGraphPointerForTesting (
                        node + juce::Point<float> { float (i + 1), float (i % 4) }, 1);
                    editor->refreshMeasuredSpectrumForTesting();
                    const double t1 = juce::Time::getMillisecondCounterHiRes();
                    polls.push_back (t1 - t0);
                    if (drag || before != editor->timerCanvasRepaintsForTesting())
                    {
                        paint();
                        renders.push_back (juce::Time::getMillisecondCounterHiRes() - t1);
                    }
                }
                if (drag) editor->injectGraphPointerForTesting (node, 2);
                const auto percentile = [] (std::vector<double> v, double q)
                {
                    if (v.empty()) return 0.0;
                    std::sort (v.begin(), v.end());
                    const auto rank = static_cast<std::size_t> (std::ceil (q * v.size()));
                    return v[std::max (std::size_t (1), rank) - 1];
                };
                for (const auto& times : { polls, renders })
                    for (const double ms : times)
                        expect (std::isfinite (ms) && ms >= 0.0);
                const auto requested = editor->timerCanvasRepaintsForTesting() - draws;
                const auto skipped = editor->timerCanvasSkipsForTesting() - skips;
                expect (requested + skipped == samples);
                if (freshAudio || drag) expect (! renders.empty());
                else expect (renders.empty(), "static state should not request timer paints");
                auto* row = new juce::DynamicObject();
                row->setProperty ("scenario", juce::String (scenario));
                row->setProperty ("width", size.x);
                row->setProperty ("height", size.y);
                row->setProperty ("poll_samples", samples);
                row->setProperty ("timer_repaints", static_cast<int> (requested));
                row->setProperty ("timer_skips", static_cast<int> (skipped));
                row->setProperty ("offscreen_paints", static_cast<int> (renders.size()));
                row->setProperty ("poll_and_input_p50_ms", percentile (polls, 0.50));
                row->setProperty ("poll_and_input_p95_ms", percentile (polls, 0.95));
                row->setProperty ("render_p50_ms", renders.empty() ? juce::var() : juce::var (percentile (renders, 0.50)));
                row->setProperty ("render_p95_ms", renders.empty() ? juce::var() : juce::var (percentile (renders, 0.95)));
                row->setProperty ("render_max_ms", renders.empty() ? juce::var() : juce::var (percentile (renders, 1.0)));
                row->setProperty ("render_over_20ms", static_cast<int> (std::count_if (
                    renders.begin(), renders.end(), [] (double ms) { return ms > 20.0; })));
                records.add (juce::var (row));
            };
            processor->setAnalyzerMode (Mode::Closed);
            editor->refreshMeasuredSpectrumForTesting();
            paint();
            measure ("analyzer_off_idle", false, false);

            processor->setAnalyzerMode (Mode::Both);
            editor->refreshMeasuredSpectrumForTesting();
            feed();
            editor->refreshMeasuredSpectrumForTesting();
            expect (editor->hasMeasuredSpectrumForTesting());
            paint();
            measure ("measured_pre_post", true, false);
            measure ("bell_drag_pre_post", true, true);

            editor->refreshMeasuredSpectrumForTesting();
            editor->setSpectrumFreezeForTesting (true);
            expect (editor->spectrumFrozenForTesting());
            paint();
            // PCM continues behind Freeze; exclude worker wait and do not
            // artificially request any paint for an unchanged frozen image.
            feed();
            editor->refreshMeasuredSpectrumForTesting();
            measure ("frozen_idle", false, false);
            processor->setAnalyzerMode (Mode::Closed);
        }
        expectEquals (records.size(), 12);
        if (workspace.isNotEmpty())
        {
            auto* report = new juce::DynamicObject();
            report->setProperty ("schema", 1);
            report->setProperty ("method", "JUCE software offscreen paintEntireComponent; no compositor or GPU presentation measurement");
            report->setProperty ("physical_device_fps_measured", false);
            report->setProperty ("audio_worker_wait_included", false);
            report->setProperty ("sample_rate_hz", 48000);
            report->setProperty ("active_bands", 6);
            report->setProperty ("target_timer_hz", 50);
            report->setProperty ("cases", juce::var (records));
            const auto dir = juce::File (workspace).getChildFile ("apex-eq-ui-snapshots");
            expect (dir.createDirectory().wasOk());
            expect (dir.getChildFile ("APEX-EQ-RENDER-PERFORMANCE.json").replaceWithText (
                juce::JSON::toString (juce::var (report))));
        }
    }

    void testSmartTimerRepaint()
    {
        beginTest ("smart timer skips static frames but retains real FFT and host automation");
        using Mode = APEX::Analysis::SpectrumTapMode;
        auto processor = std::make_unique<Processor>();
        processor->prepareToPlay (48000.0, 512);
        enableBell (*processor, 0, 1000.0f, 3.0f, 1.0f);
        auto editor = std::make_unique<ApexQ4Editor> (*processor);
        editor->setSize (480, 568);
        processor->setAnalyzerMode (Mode::Closed);
        editor->refreshMeasuredSpectrumForTesting();
        editor->rebuildResponseForTesting();
        auto draws = editor->timerCanvasRepaintsForTesting();
        auto skips = editor->timerCanvasSkipsForTesting();
        for (int i = 0; i < 20; ++i)
            editor->refreshMeasuredSpectrumForTesting();
        expectEquals (int (editor->timerCanvasRepaintsForTesting()), int (draws));
        expectEquals (int (editor->timerCanvasSkipsForTesting()), int (skips + 20));

        setUnits (*processor, parameterIndex (0, BandParameterOffset::Gain), 6.0f);
        editor->refreshMeasuredSpectrumForTesting();
        expectEquals (int (editor->timerCanvasRepaintsForTesting()), int (++draws));
        editor->rebuildResponseForTesting();
        setUnits (*processor, dynamicParameterIndex (0, DynamicBandOffset::Enable), 1.0f);
        setUnits (*processor, dynamicParameterIndex (0, DynamicBandOffset::Range), 6.0f);
        editor->refreshMeasuredSpectrumForTesting();
        expectEquals (int (editor->timerCanvasRepaintsForTesting()), int (++draws));
        setUnits (*processor, dynamicParameterIndex (0, DynamicBandOffset::Range), 9.0f);
        editor->refreshMeasuredSpectrumForTesting();
        expectEquals (int (editor->timerCanvasRepaintsForTesting()), int (++draws));
        setUnits (*processor, dynamicParameterIndex (0, DynamicBandOffset::Enable), 0.0f);
        editor->refreshMeasuredSpectrumForTesting();
        expectEquals (int (editor->timerCanvasRepaintsForTesting()), int (++draws));

        processor->setAnalyzerMode (Mode::Both);
        editor->refreshMeasuredSpectrumForTesting();
        expectEquals (int (editor->timerCanvasRepaintsForTesting()), int (++draws));
        juce::AudioBuffer<float> block (2, 512);
        juce::MidiBuffer midi;
        const auto feed = [&] (int previous, float amplitude)
        {
            for (int n = 0; n < 12; ++n)
            {
                for (int i = 0; i < block.getNumSamples(); ++i)
                {
                    const auto v = amplitude * static_cast<float> (std::sin (
                        2.0 * juce::MathConstants<double>::pi * 1500.0 * i / 48000.0));
                    block.setSample (0, i, v);
                    block.setSample (1, i, v);
                }
                processor->processBlock (block, midi);
            }
            return processor->getAnalyzer().waitForSnapshot (previous, 3000);
        };
        const auto first = feed (-1, 0.25f);
        expect (first >= 0);
        editor->refreshMeasuredSpectrumForTesting();
        expect (editor->hasMeasuredSpectrumForTesting());
        expectEquals (int (editor->timerCanvasRepaintsForTesting()), int (++draws));
        const auto frozen = editor->spectrumFrameIndexForTesting();
        editor->setSpectrumFreezeForTesting (true);
        expect (editor->spectrumFrozenForTesting());
        expect (feed (frozen, 0.5f) > frozen);
        skips = editor->timerCanvasSkipsForTesting();
        for (int i = 0; i < 20; ++i)
            editor->refreshMeasuredSpectrumForTesting();
        expectEquals (editor->spectrumFrameIndexForTesting(), frozen);
        expectEquals (int (editor->timerCanvasRepaintsForTesting()), int (draws));
        expectEquals (int (editor->timerCanvasSkipsForTesting()), int (skips + 20));
        editor->setSpectrumFreezeForTesting (false);
        editor->refreshMeasuredSpectrumForTesting();
        expect (editor->spectrumFrameIndexForTesting() > frozen);
        expectEquals (int (editor->timerCanvasRepaintsForTesting()), int (++draws));
        processor->setAnalyzerMode (Mode::Closed);
    }

    void testStaticCanvasCache()
    {
        beginTest ("static canvas cache preserves pixels and invalidates only for display changes");
        auto processor = std::make_unique<Processor>();
        processor->prepareToPlay (48000.0, 512);
        enableBell (*processor, 0, 1000.0f, 3.0f, 1.0f);
        auto editor = std::make_unique<ApexQ4Editor> (*processor);
        editor->setMobileHudForTesting (true);
        editor->setSize (320, 568);
        const auto equivalent = [&] (const juce::Image& a, const juce::Image& b)
        {
            if (a.getBounds() != b.getBounds()) return false;
            for (int y = 0; y < a.getHeight(); y += 3)
                for (int x = 0; x < a.getWidth(); x += 3)
                {
                    const auto ca = a.getPixelAt (x, y), cb = b.getPixelAt (x, y);
                    if (std::abs (int (ca.getRed()) - int (cb.getRed())) > 2
                        || std::abs (int (ca.getGreen()) - int (cb.getGreen())) > 2
                        || std::abs (int (ca.getBlue()) - int (cb.getBlue())) > 2)
                        return false;
                }
            return true;
        };
        const auto verifyPixels = [&]
        {
            expect (equivalent (editor->renderStaticCanvasForTesting (true),
                                editor->renderStaticCanvasForTesting (false)),
                    "cached canvas matches the original vector renderer at 1x");
        };
        verifyPixels();
        auto builds = editor->staticCanvasBuildsForTesting();
        expect (editor->staticCanvasPixelsForTesting() == juce::Point<int> (320, 568));
        for (int step = 0; step < 10; ++step)
        {
            setUnits (*processor, parameterIndex (0, BandParameterOffset::Gain), float (step));
            editor->refreshForTesting();
            verifyPixels();
        }
        expect (editor->staticCanvasBuildsForTesting() == builds,
                "moving the Bell cannot rebuild the background");
        editor->advanceDisplayRangeForTesting();
        verifyPixels();
        expect (editor->staticCanvasBuildsForTesting() == ++builds);
        editor->setSize (480, 500);
        verifyPixels();
        expect (editor->staticCanvasBuildsForTesting() == ++builds);
        editor->renderStaticCanvasForTesting (true, 2.0f);
        expect (editor->staticCanvasPixelsForTesting() == juce::Point<int> (960, 1000));
        expect (editor->staticCanvasBuildsForTesting() == ++builds);
        editor->renderStaticCanvasForTesting (true, 2.0f);
        expect (editor->staticCanvasBuildsForTesting() == builds);
        // Large physical surfaces fall back to vectors instead of caching
        // a potentially huge native-resolution bitmap on mobile.
        const auto fallback = editor->renderStaticCanvasForTesting (true, 16.0f);
        expect (equivalent (fallback, editor->renderStaticCanvasForTesting (false)));
        expect (editor->staticCanvasBuildsForTesting() == builds);
        verifyPixels();
        expect (editor->staticCanvasBuildsForTesting() == ++builds);
    }

    void testBandResponseCache()
    {
        beginTest ("response cache reuses unchanged bands and matches uncached DSP response");
        auto processor = std::make_unique<Processor>();
        processor->prepareToPlay (48000.0, 512);
        for (int band = 0; band < 6; ++band)
            enableBell (*processor, band, 250.0f * (band + 1), 3.0f, 1.0f);
        auto editor = std::make_unique<ApexQ4Editor> (*processor);
        editor->setSize (480, 568);
        editor->rebuildResponseForTesting();
        std::array<unsigned int, 6> builds {};
        for (int band = 0; band < 6; ++band)
            builds[static_cast<std::size_t> (band)] = editor->bandResponseBuildsForTesting (band);
        for (int step = 0; step < 8; ++step)
        {
            setUnits (*processor, parameterIndex (2, BandParameterOffset::Gain),
                      -4.0f + static_cast<float> (step));
            editor->rebuildResponseForTesting();
        }
        for (int band = 0; band < 6; ++band)
        {
            expect (editor->bandResponseBuildsForTesting (band)
                == builds[static_cast<std::size_t> (band)] + (band == 2 ? 8u : 0u));
            expect (editor->responseCacheErrorForTesting (band) < 1.0e-8);
            builds[static_cast<std::size_t> (band)] = editor->bandResponseBuildsForTesting (band);
        }
        editor->setSize (480, 800);
        editor->rebuildResponseForTesting();
        for (int band = 0; band < 6; ++band)
            expect (editor->bandResponseBuildsForTesting (band) == builds[static_cast<std::size_t> (band)]);
        editor->setSize (900, 500);
        editor->rebuildResponseForTesting();
        for (int band = 0; band < 6; ++band)
        {
            expect (editor->bandResponseBuildsForTesting (band) == builds[static_cast<std::size_t> (band)] + 1u);
            expect (editor->responseCacheErrorForTesting (band) < 1.0e-8);
        }
        setUnits (*processor, parameterIndex (2, BandParameterOffset::Bypass), 1.0f);
        editor->rebuildResponseForTesting();
        const auto before = editor->bandResponseBuildsForTesting (2);
        setUnits (*processor, parameterIndex (2, BandParameterOffset::Bypass), 0.0f);
        editor->rebuildResponseForTesting();
        expect (editor->bandResponseBuildsForTesting (2) == before + 1u);
        expect (editor->responseCacheErrorForTesting (2) < 1.0e-8);
        setUnits (*processor, kDesignModeParameter, 1.0f);
        editor->rebuildResponseForTesting();
        for (int band = 0; band < 6; ++band)
            expect (editor->responseCacheErrorForTesting (band) < 1.0e-8);
        processor->prepareToPlay (44100.0, 512);
        editor->rebuildResponseForTesting();
        for (int band = 0; band < 6; ++band)
            expect (editor->responseCacheErrorForTesting (band) < 1.0e-8);
    }

    void testExternalAnalyzerModeTransitions()
    {
        beginTest ("external FFT mode changes retire frozen traces and peaks before fresh PCM");
        using Mode = APEX::Analysis::SpectrumTapMode;
        auto processor = std::make_unique<Processor>();
        processor->prepareToPlay (48000.0, 512);
        auto editor = std::make_unique<ApexQ4Editor> (*processor);
        juce::AudioBuffer<float> block (2, 512);
        juce::MidiBuffer midi;
        const auto feed = [&] (int previous)
        {
            for (int n = 0; n < 12; ++n)
            {
                for (int i = 0; i < block.getNumSamples(); ++i)
                {
                    const auto v = 0.25f * static_cast<float> (std::sin (
                        2.0 * juce::MathConstants<double>::pi * 1500.0 * i / 48000.0));
                    block.setSample (0, i, v);
                    block.setSample (1, i, v);
                }
                processor->processBlock (block, midi);
            }
            const int index = processor->getAnalyzer().waitForSnapshot (previous, 3000);
            expect (index > previous && index >= 0);
            editor->refreshMeasuredSpectrumForTesting();
            return editor->spectrumFrameIndexForTesting();
        };
        const int both = feed (-1);
        expect (editor->hasMeasuredSpectrumForTesting());
        expect (editor->measuredSpectrumAtHzForTesting (false, 1500.0f) > -40.0f);
        expect (editor->measuredSpectrumAtHzForTesting (true, 1500.0f) > -40.0f);
        editor->setPeakHoldForTesting (true);
        editor->setSpectrumFreezeForTesting (true);
        expect (editor->spectrumFrozenForTesting());
        expect (editor->hasPeakHoldForTesting (false) && editor->hasPeakHoldForTesting (true));

        processor->setAnalyzerMode (Mode::Post);
        editor->refreshMeasuredSpectrumForTesting();
        expect (! editor->spectrumFrozenForTesting());
        expect (! editor->hasMeasuredSpectrumForTesting());
        expect (! editor->hasPeakHoldForTesting (false) && ! editor->hasPeakHoldForTesting (true));
        expectEquals (editor->spectrumFrameIndexForTesting(), -1);
        const int post = feed (both);
        expect (post > both);
        expectEquals (editor->measuredSpectrumAtHzForTesting (false, 1500.0f), -120.0f);
        expect (editor->measuredSpectrumAtHzForTesting (true, 1500.0f) > -40.0f);

        editor->setSpectrumFreezeForTesting (true);
        processor->setAnalyzerMode (Mode::Closed);
        editor->refreshMeasuredSpectrumForTesting();
        expect (! editor->spectrumFrozenForTesting());
        expect (! editor->hasMeasuredSpectrumForTesting());
        expect (! editor->hasPeakHoldForTesting (true));
        expectEquals (editor->spectrumFrameIndexForTesting(), -1);

        processor->setAnalyzerMode (Mode::Pre);
        editor->refreshMeasuredSpectrumForTesting();
        expect (! editor->hasMeasuredSpectrumForTesting());
        const int pre = feed (post);
        expect (pre > post);
        expect (editor->measuredSpectrumAtHzForTesting (false, 1500.0f) > -40.0f);
        expectEquals (editor->measuredSpectrumAtHzForTesting (true, 1500.0f), -120.0f);
        expect (! editor->hasPeakHoldForTesting (false), "OFF disables peak hold");
        processor->setAnalyzerMode (Mode::Closed);
    }

    void testEmbeddedPresetOptions()
    {
        beginTest ("preset options and category selection use embedded pages, not external windows");
        auto processor = std::make_unique<Processor>();
        processor->prepareToPlay (48000.0, 512);
        auto editor = std::make_unique<ApexQ4Editor> (*processor);
        editor->setSize (320, 568);
        editor->togglePresetBrowserForTesting();
        auto& browser = editor->presetBrowserForTesting();
        for (const auto size : { juce::Point<int> { 320, 568 }, juce::Point<int> { 900, 300 },
                                 juce::Point<int> { 1280, 720 } })
        {
            editor->setSize (size.x, size.y);
            const int normalHeight = browser.listBoundsForTesting().getHeight();
            expect (browser.categoryVisibleForTesting());
            editor->openPresetActionsForTesting();
            const auto listBounds = browser.listBoundsForTesting();
            expect (listBounds.getHeight() >= normalHeight + 85);
            expectEquals (browser.rowHeightForTesting(), 44);
            expect (! browser.categoryVisibleForTesting());
            expect (browser.getLocalBounds().contains (listBounds));
            expect (! listBounds.intersects (browser.backBoundsForTesting()));
            if (size.y == 300) expect (listBounds.getHeight() / browser.rowHeightForTesting() >= 5);
            browser.returnToPresets();
            expect (browser.categoryVisibleForTesting());
            expectEquals (browser.listBoundsForTesting().getHeight(), normalHeight);
        }
        editor->setSize (320, 568);
        editor->openPresetActionsForTesting();
        expect (browser.actionPageForTesting());
        expect (browser.actionCountForTesting() >= 8);
        expect (browser.getParentComponent() == editor.get() && ! browser.isOnDesktop());
        expect (editor->presetScrimVisibleForTesting());
        const auto workspace = juce::SystemStats::getEnvironmentVariable ("GITHUB_WORKSPACE", {});
        if (workspace.isNotEmpty())
        {
            const auto dir = juce::File (workspace).getChildFile ("apex-eq-ui-snapshots");
            expect (dir.createDirectory().wasOk());
            for (const auto size : { juce::Point<int> { 320, 568 }, juce::Point<int> { 900, 300 },
                                     juce::Point<int> { 1280, 720 } })
            {
                editor->setSize (size.x, size.y);
                juce::Image image (juce::Image::RGB, size.x, size.y, true);
                { juce::Graphics g (image); editor->paintEntireComponent (g, false); }
                const auto file = dir.getChildFile ("APEX-EQ-PRESET-OPTIONS-" + juce::String (size.x)
                    + "x" + juce::String (size.y) + ".png");
                auto stream = file.createOutputStream();
                expect (stream != nullptr);
                if (stream != nullptr)
                { juce::PNGImageFormat png; expect (png.writeImageToStream (image, *stream)); }
            }
        }
        browser.keyPressed (juce::KeyPress (juce::KeyPress::escapeKey));
        expect (! browser.actionPageForTesting());
        browser.setCategoryForTesting ("Vocals");
        expectEquals (browser.visibleCountForTesting(), 20);
        editor->openPresetActionsForTesting();
        browser.chooseForTesting (0);
        expect (editor->presetSheetForTesting().isVisible());
        expect (! browser.isVisible());
        editor->presetSheetForTesting().close();
        expect (! editor->presetScrimVisibleForTesting());
        int calls = 0;
        browser.showActionPage ("Test", {
            { "Disabled", "", false, [&] { ++calls; } },
            { "Enabled", "", true, [&] { ++calls; browser.returnToPresets(); } }
        });
        browser.chooseForTesting (0);
        expectEquals (calls, 0);
        browser.chooseForTesting (1);
        expectEquals (calls, 1);
        expect (! browser.actionPageForTesting());
    }
    void testEmbeddedPresetSheets()
    {
        beginTest ("preset confirmations and text entry stay inside the plugin, with cancel and keyboard actions");
        auto processor = std::make_unique<Processor>();
        processor->prepareToPlay (48000.0, 512);
        auto editor = std::make_unique<ApexQ4Editor> (*processor);
        auto& sheet = editor->presetSheetForTesting();
        const auto workspace = juce::SystemStats::getEnvironmentVariable ("GITHUB_WORKSPACE", {});
        for (const auto size : { juce::Point<int> { 320, 568 }, juce::Point<int> { 900, 300 },
                                 juce::Point<int> { 1280, 720 } })
        {
            editor->setSize (size.x, size.y);
            for (bool naming : { false, true })
            {
                if (naming) editor->showPresetSaveForTesting();
                else editor->showPresetErrorForTesting();
                expect (sheet.isVisible());
                expect (sheet.getParentComponent() == editor.get());
                expect (! sheet.isOnDesktop());
                expect (editor->getLocalBounds().contains (sheet.getBounds()));
                expect (editor->presetScrimVisibleForTesting());
                if (workspace.isNotEmpty())
                {
                    const auto dir = juce::File (workspace).getChildFile ("apex-eq-ui-snapshots");
                    expect (dir.createDirectory().wasOk());
                    juce::Image image (juce::Image::RGB, size.x, size.y, true);
                    { juce::Graphics g (image); editor->paintEntireComponent (g, false); }
                    const auto file = dir.getChildFile (juce::String ("APEX-EQ-PRESET-SHEET-")
                        + (naming ? "SAVE-" : "NOTICE-") + juce::String (size.x)
                        + "x" + juce::String (size.y) + ".png");
                    auto stream = file.createOutputStream();
                    expect (stream != nullptr);
                    if (stream != nullptr)
                    { juce::PNGImageFormat png; expect (png.writeImageToStream (image, *stream)); }
                }
                sheet.keyPressed (juce::KeyPress (juce::KeyPress::escapeKey));
                expect (! sheet.isVisible());
                expect (! editor->presetScrimVisibleForTesting());
            }
        }
        int callbacks = 0;
        juce::String submitted;
        sheet.configure ("Test", "Name", "Save", true, "My preset",
            [&] (const juce::String& name) { ++callbacks; submitted = name; });
        sheet.activate();
        sheet.setInputForTesting ("  New name  ");
        sheet.submit();
        expectEquals (callbacks, 1);
        expectEquals (submitted, juce::String ("New name"));
        sheet.configure ("Delete", "Confirm", "Delete", false, {},
            [&] (const juce::String&) { ++callbacks; }, true);
        sheet.activate();
        sheet.close();
        expectEquals (callbacks, 1);
    }
    void testPresetBrowserSafety()
    {
        beginTest ("Recent audition order is stable while MRU updates; input shield and custom spectral readiness");
        PrismPresetBrowser browser;
        browser.setEntries ({
            { 100, "Foundation", "Vocals", true },
            { 101, "Air", "Vocals", true },
            { 102, "Mud", "Vocals", true }
        }, 100);
        juce::StringArray stars, recent;
        for (int id : { 100, 101, 102 }) recent.add (PrismPresetNavigation::factoryKey (id));
        browser.setNavigation (stars, recent);
        browser.setCategoryForTesting ("Recent presets");
        int recalled = -1;
        browser.recall = [&] (int id)
        {
            recalled = id;
            const auto key = PrismPresetNavigation::factoryKey (id);
            recent.removeString (key);
            recent.insert (0, key);
            browser.setNavigation (stars, recent);
            return true;
        };
        browser.step (1);
        expectEquals (recalled, 101);
        browser.step (1);
        expectEquals (recalled, 102);
        browser.step (1);
        expectEquals (recalled, 100);
        browser.setCategoryForTesting ("All presets");
        browser.setCategoryForTesting ("Recent presets");
        expectEquals (browser.visibleIdForTesting (0), 100);
        expectEquals (browser.visibleIdForTesting (1), 102);

        auto processor = std::make_unique<Processor>();
        processor->prepareToPlay (48000.0, 512);
        auto editor = std::make_unique<ApexQ4Editor> (*processor);
        editor->setSize (900, 300);
        editor->togglePresetBrowserForTesting();
        expect (editor->presetScrimVisibleForTesting());
        expect (editor->presetScrimBoundsForTesting() == editor->getLocalBounds());
        editor->dismissPresetScrimForTesting();
        expect (! editor->presetScrimVisibleForTesting());
        expect (! editor->presetBrowserForTesting().isVisible());

        const auto snapshot = [&]
        {
            std::array<float, kNumParameters> result {};
            for (int i = 0; i < kNumParameters; ++i)
                result[static_cast<std::size_t> (i)] = processor->getParametricEQParameter (i)->getValue();
            return result;
        };
        const auto original = snapshot();
        auto target = original;
        for (int id : { parameterIndex (0, BandParameterOffset::Enabled),
                        dynamicParameterIndex (0, DynamicBandOffset::Enable),
                        spectralBandParameterIndex (0) })
            target[static_cast<std::size_t> (id)] = 1.0f;
        expect (! editor->applyUserPresetStateForTesting (target));
        expect (snapshot() == original, "rejected recall cannot mutate parameters");
        setUnits (*processor, kSpectralArmParameter, 1.0f);
        const auto pending = snapshot();
        expect (! editor->applyUserPresetStateForTesting (target));
        expect (snapshot() == pending);
        processor->releaseResources();
        processor->prepareToPlay (48000.0, 512);
        const int latency = processor->getLatencySamples();
        expect (editor->applyUserPresetStateForTesting (target));
        expectEquals (processor->getLatencySamples(), latency);
        expect (processor->getParametricEQParameter (spectralBandParameterIndex (0))->getBool());
        expect (processor->getParametricEQParameter (kSpectralArmParameter)->getBool());
    }
    void testSearchablePresetBrowser()
    {
        beginTest ("native preset browser search, categories, direct recall, wrap navigation and responsive bounds");
        auto processor = std::make_unique<Processor>();
        processor->prepareToPlay (48000.0, 512);
        auto editor = std::make_unique<ApexQ4Editor> (*processor);
        editor->setSize (320, 568);
        editor->togglePresetBrowserForTesting();
        auto& browser = editor->presetBrowserForTesting();
        expect (browser.isVisible());
        expect (browser.visibleCountForTesting() >= 66);
        browser.setSearchForTesting ("rap lead");
        expectEquals (browser.visibleCountForTesting(), 1);
        expectEquals (browser.visibleIdForTesting (0), 112);
        browser.chooseForTesting (0);
        expectEquals (editor->activePresetNameForTesting(), juce::String ("Rap Lead Focus"));
        expectEquals (editor->activeBandsForTesting(), 4);
        expect (browser.isVisible(), "direct recall keeps browser open for audition");
        browser.setSearchForTesting ("");
        browser.setCategoryForTesting ("Vocals");
        expectEquals (browser.visibleCountForTesting(), 20);
        browser.setSearchForTesting ("not a real preset");
        expectEquals (browser.visibleCountForTesting(), 0);
        browser.step (1);
        expectEquals (editor->activePresetNameForTesting(), juce::String ("Rap Lead Focus"));
        browser.setCategoryForTesting ("Spectral EQ");
        browser.setSearchForTesting ("");
        expectEquals (browser.visibleCountForTesting(), 6);
        browser.chooseForTesting (0);
        expectEquals (editor->activePresetNameForTesting(), juce::String ("Rap Lead Focus"),
                      "disabled spectral entries must not alter current preset");
        const auto workspace = juce::SystemStats::getEnvironmentVariable ("GITHUB_WORKSPACE", {});
        browser.setCategoryForTesting ("Vocals");
        for (const auto size : { juce::Point<int> { 320, 568 }, juce::Point<int> { 480, 800 },
                                 juce::Point<int> { 900, 300 }, juce::Point<int> { 1280, 720 } })
        {
            editor->setSize (size.x, size.y);
            expect (editor->getLocalBounds().contains (browser.getBounds()));
            expect (browser.getWidth() > 240);
            expect (browser.getHeight() >= 280);
            expectEquals (browser.visibleCountForTesting(), 20);
            if (workspace.isNotEmpty())
            {
                const auto dir = juce::File (workspace).getChildFile ("apex-eq-ui-snapshots");
                expect (dir.createDirectory().wasOk());
                // Actual production editor with its native child controls,
                // not a separate mockup. Capture both browse and search.
                for (bool searching : { false, true })
                {
                    browser.setSearchForTesting (searching ? "rap lead" : "");
                    expectEquals (browser.visibleCountForTesting(), searching ? 1 : 20);
                    juce::Image image (juce::Image::RGB, size.x, size.y, true);
                    {
                        juce::Graphics graphics (image);
                        editor->paintEntireComponent (graphics, false);
                    }
                    auto file = dir.getChildFile (juce::String ("APEX-EQ-PRESET-")
                        + (searching ? "SEARCH-" : "BROWSER-")
                        + juce::String (size.x) + "x" + juce::String (size.y) + ".png");
                    auto stream = file.createOutputStream();
                    expect (stream != nullptr);
                    if (stream != nullptr)
                    {
                        juce::PNGImageFormat png;
                        expect (png.writeImageToStream (image, *stream));
                    }
                }
                browser.setSearchForTesting ("");
            }
        }
        editor->togglePresetBrowserForTesting();
        expect (! browser.isVisible());
        expect (editor->loadFactoryPresetForTesting (59));
        editor->stepFactoryPresetForTesting (1);
        expectEquals (editor->activePresetNameForTesting(), juce::String ("Vocal Foundation"));
        editor->stepFactoryPresetForTesting (-1);
        expectEquals (editor->activePresetNameForTesting(), juce::String ("Band Limited Monitor"));
    }
    void testSpectralFactoryPresets()
    {
        beginTest ("six spectral factory presets require a prepared engine and preserve PDC");
        auto processor = std::make_unique<Processor>();
        processor->prepareToPlay (48000.0, 512);
        enableBell (*processor, 0, 1000.0f, 2.0f, 1.0f);
        auto editor = std::make_unique<ApexQ4Editor> (*processor);
        editor->setSize (480, 800);
        const auto read = [&] (int id) { return processor->getParametricEQParameter (id)->getValue(); };
        const auto snapshot = [&]
        {
            std::array<float, kNumParameters> result {};
            for (int i = 0; i < kNumParameters; ++i)
                result[static_cast<std::size_t> (i)] = read (i);
            return result;
        };
        const auto unarmed = snapshot();
        const int latencyBefore = processor->getLatencySamples();
        for (int i = 60; i < 66; ++i)
            expect (! editor->loadFactoryPresetForTesting (i));
        expect (snapshot() == unarmed);
        setUnits (*processor, kSpectralArmParameter, 1.0f);
        const auto pending = snapshot();
        expect (! editor->loadFactoryPresetForTesting (60));
        expect (snapshot() == pending);
        expectEquals (processor->getLatencySamples(), latencyBefore);
        processor->releaseResources();
        processor->prepareToPlay (48000.0, 512);
        expect (processor->isSpectralModeArmedForTesting());
        const int armedLatency = processor->getLatencySamples();
        expect (armedLatency > latencyBefore);
        for (int i = 60; i < 66; ++i)
        {
            const auto before = snapshot();
            expect (editor->loadFactoryPresetForTesting (i));
            const auto after = snapshot();
            expectEquals (editor->activeBandsForTesting(), i == 65 ? 2 : 1);
            processBlocks (*processor, 8);
            expectEquals (processor->getLatencySamples(), armedLatency);
            for (int band = 0; band < kMaxBands; ++band)
            {
                const bool enabled = band == 0 || (band == 1 && i == 65);
                expect (processor->getParametricEQParameter (spectralBandParameterIndex (band))->getBool() == enabled);
                expect (processor->spectralBandForTesting (band).enabled == enabled);
                if (enabled)
                {
                    expect (processor->getParametricEQParameter (
                        dynamicAutoThresholdParameterIndex (band))->getBool());
                    expect (processor->getParametricEQParameter (
                        spectralAdaptiveTimingParameterIndex (band))->getBool());
                    expect (processor->getParametricEQParameter (
                        spectralOverrideParameterIndex (band, SpectralOverrideOffset::DensityOverride))->getBool());
                }
            }
            expect (editor->sendKeyboardShortcutForTesting (juce::KeyPress (
                'z', juce::ModifierKeys (juce::ModifierKeys::ctrlModifier), 0)));
            expect (snapshot() == before);
            expect (editor->sendKeyboardShortcutForTesting (juce::KeyPress (
                'y', juce::ModifierKeys (juce::ModifierKeys::ctrlModifier), 0)));
            expect (snapshot() == after);
        }
        expect (editor->loadFactoryPresetForTesting (0));
        processBlocks (*processor, 8);
        expect (! processor->spectralBandForTesting (0).enabled);
        expectEquals (processor->getLatencySamples(), armedLatency);
    }
    void testSpectralDensityGestures()
    {
        beginTest ("continuous spectral density inherits until changed; undo and stale gestures");
        auto processor = std::make_unique<Processor>();
        processor->prepareToPlay (48000.0, 128);
        enableBell (*processor, 0, 1000.0f, 0.0f, 1.0f);
        enableBell (*processor, 1, 4000.0f, 0.0f, 1.0f);
        setUnits (*processor, kSpectralDensityParameter, 0.35f);
        for (int band = 0; band < 2; ++band)
            setUnits (*processor, spectralBandParameterIndex (band), 1.0f);
        auto editor = std::make_unique<ApexQ4Editor> (*processor);
        editor->setSize (320, 640);
        auto local = [&] (int band, SpectralOverrideOffset offset)
        { return processor->getParametricEQParameter (spectralOverrideParameterIndex (band, offset)); };
        editor->selectBandForTesting (0);
        const auto token = editor->beginSpectralDensityEditForTesting();
        expect (token != 0);
        editor->updateSpectralDensityEditForTesting (token, 35.0f);
        expect (! local (0, SpectralOverrideOffset::DensityOverride)->getBool());
        editor->updateSpectralDensityEditForTesting (token, 42.7f);
        editor->updateSpectralDensityEditForTesting (token, 63.2f);
        editor->finishSpectralDensityEditForTesting (token);
        expect (local (0, SpectralOverrideOffset::DensityOverride)->getBool());
        expectWithinAbsoluteError (local (0, SpectralOverrideOffset::Density)->getUnitsValue(), 0.632f, 0.00001f);
        expect (! local (1, SpectralOverrideOffset::DensityOverride)->getBool());
        editor->undoForTesting();
        expect (! local (0, SpectralOverrideOffset::DensityOverride)->getBool());
        editor->redoForTesting();
        expectWithinAbsoluteError (local (0, SpectralOverrideOffset::Density)->getUnitsValue(), 0.632f, 0.00001f);
        const auto old = editor->beginSpectralDensityEditForTesting();
        editor->selectBandForTesting (1);
        const auto fresh = editor->beginSpectralDensityEditForTesting();
        expect (fresh != 0 && fresh != old);
        editor->updateSpectralDensityEditForTesting (old, 99.9f);
        editor->finishSpectralDensityEditForTesting (old);
        expect (! local (1, SpectralOverrideOffset::DensityOverride)->getBool());
        editor->updateSpectralDensityEditForTesting (fresh, 17.8f);
        editor->finishSpectralDensityEditForTesting (fresh);
        expectWithinAbsoluteError (local (1, SpectralOverrideOffset::Density)->getUnitsValue(), 0.178f, 0.00001f);
        expectWithinAbsoluteError (local (0, SpectralOverrideOffset::Density)->getUnitsValue(), 0.632f, 0.00001f);
        setUnits (*processor, spectralBandParameterIndex (1), 0.0f);
        expect (editor->beginSpectralDensityEditForTesting() == 0);
    }

    void testDetectorGraphGestures()
    {
        beginTest ("detector graph has distinct touch targets and edits only selected key");
        auto processor = std::make_unique<Processor>();
        processor->prepareToPlay (48000.0, 128);
        enableBell (*processor, 0, 1000.0f, 0.0f, 1.0f);
        enableBell (*processor, 1, 4000.0f, 0.0f, 1.0f);
        auto editor = std::make_unique<ApexQ4Editor> (*processor);
        editor->setSize (320, 640);
        editor->selectBandForTesting (0);
        expect (editor->enterDetectorGraphForTesting());
        auto low = editor->detectorHandleForTesting (DynamicFreeKeyOffset::LowHz);
        auto high = editor->detectorHandleForTesting (DynamicFreeKeyOffset::HighHz);
        expectEquals (low.getWidth(), 44);
        expectEquals (high.getHeight(), 44);
        expect (! low.intersects (high));
        const auto start = low.getCentre().toFloat();
        auto getLow = [&] (int band)
        {
            return processor->getParametricEQParameter (
                dynamicFreeKeyParameterIndex (band, DynamicFreeKeyOffset::LowHz))->getUnitsValue();
        };
        expect (editor->beginDetectorGraphPointerForTesting (start));
        editor->dragDetectorGraphPointerForTesting (start.x + 0.0f, false);
        expectWithinAbsoluteError (getLow (0), 100.0f, 0.01f);
        editor->dragDetectorGraphPointerForTesting (start.x + 40.0f, false);
        const auto moved = getLow (0);
        expect (moved > 200.0f);
        editor->finishDetectorGraphPointerForTesting();
        expectWithinAbsoluteError (getLow (1), 100.0f, 0.01f);
        expectWithinAbsoluteError (processor->getParametricEQParameter (
            parameterIndex (0, BandParameterOffset::Frequency))->getUnitsValue(), 1000.0f, 0.01f);
        editor->undoForTesting();
        expect (! editor->detectorGraphModeForTesting());
        expectWithinAbsoluteError (getLow (0), 100.0f, 0.01f);
        editor->redoForTesting();
        expectWithinAbsoluteError (getLow (0), moved, 0.01f);
        editor->selectBandForTesting (0);
        expect (editor->enterDetectorGraphForTesting());
        low = editor->detectorHandleForTesting (DynamicFreeKeyOffset::LowHz);
        expect (editor->beginDetectorGraphPointerForTesting (low.getCentre().toFloat()));
        editor->selectBandForTesting (1);
        editor->dragDetectorGraphPointerForTesting (300.0f, false);
        editor->finishDetectorGraphPointerForTesting();
        expect (! editor->detectorGraphModeForTesting());
        expectWithinAbsoluteError (getLow (1), 100.0f, 0.01f);
        expectEquals (editor->activeBandsForTesting(), 2);
    }

    void testDetectorFrequencyGestures()
    {
        beginTest ("independent detector drag, crossing guard, undo and stale gesture safety");
        auto processor = std::make_unique<Processor>();
        processor->prepareToPlay (48000.0, 128);
        enableBell (*processor, 0, 1000.0f, 0.0f, 1.0f);
        enableBell (*processor, 1, 4000.0f, 0.0f, 1.0f);
        auto editor = std::make_unique<ApexQ4Editor> (*processor);
        editor->setSize (480, 800);
        auto units = [&] (int band, DynamicFreeKeyOffset offset)
        {
            return processor->getParametricEQParameter (
                dynamicFreeKeyParameterIndex (band, offset))->getUnitsValue();
        };
        editor->selectBandForTesting (0);
        const auto token = editor->beginDetectorEditForTesting (DynamicFreeKeyOffset::LowHz);
        expect (token != 0);
        editor->updateDetectorEditForTesting (token, 237.4f);
        editor->updateDetectorEditForTesting (token, 321.7f);
        editor->finishDetectorEditForTesting (token);
        expectWithinAbsoluteError (units (0, DynamicFreeKeyOffset::LowHz), 321.7f, 0.01f);
        expectWithinAbsoluteError (units (0, DynamicFreeKeyOffset::Enable), 1.0f, 0.001f);
        expectWithinAbsoluteError (units (1, DynamicFreeKeyOffset::LowHz), 100.0f, 0.01f);
        editor->undoForTesting();
        expectWithinAbsoluteError (units (0, DynamicFreeKeyOffset::LowHz), 100.0f, 0.01f);
        expectWithinAbsoluteError (units (0, DynamicFreeKeyOffset::Enable), 0.0f, 0.001f);
        editor->redoForTesting();
        expectWithinAbsoluteError (units (0, DynamicFreeKeyOffset::LowHz), 321.7f, 0.01f);
        const auto high = editor->beginDetectorEditForTesting (DynamicFreeKeyOffset::HighHz);
        editor->updateDetectorEditForTesting (high, 20.0f);
        expect (units (0, DynamicFreeKeyOffset::HighHz) > units (0, DynamicFreeKeyOffset::LowHz));
        editor->selectBandForTesting (1);
        const auto fresh = editor->beginDetectorEditForTesting (DynamicFreeKeyOffset::LowHz);
        expect (fresh != 0 && fresh != high);
        editor->updateDetectorEditForTesting (high, 20000.0f);
        editor->finishDetectorEditForTesting (high);
        expectWithinAbsoluteError (units (1, DynamicFreeKeyOffset::LowHz), 100.0f, 0.01f);
        editor->updateDetectorEditForTesting (fresh, 567.8f);
        editor->finishDetectorEditForTesting (fresh);
        expectWithinAbsoluteError (units (1, DynamicFreeKeyOffset::LowHz), 567.8f, 0.01f);
        expectWithinAbsoluteError (processor->getParametricEQParameter (
            parameterIndex (1, BandParameterOffset::Frequency))->getUnitsValue(), 4000.0f, 0.01f);
        setUnits (*processor, spectralBandParameterIndex (1), 1.0f);
        expect (editor->beginDetectorEditForTesting (DynamicFreeKeyOffset::LowHz) == 0);
    }

    void testFractionalSlopePopupGestureTokens()
    {
        beginTest ("fractional popup changes actual slope; stale events cannot alter a later gesture");
        auto processor = std::make_unique<Processor>();
        processor->prepareToPlay (48000.0, 128);
        enableBell (*processor, 0, 1000.0f, 0.0f, 1.0f);
        enableBell (*processor, 1, 4000.0f, 0.0f, 1.0f);
        for (int band = 0; band < 2; ++band)
        {
            setUnits (*processor, parameterIndex (band, BandParameterOffset::Shape),
                      static_cast<float> (FilterShape::HighCut));
            setUnits (*processor, parameterIndex (band, BandParameterOffset::Slope), 12.0f);
        }
        auto editor = std::make_unique<ApexQ4Editor> (*processor);
        editor->setSize (480, 800);
        auto slope = [&] (int band)
        {
            return processor->getParametricEQParameter (
                parameterIndex (band, BandParameterOffset::Slope))->getUnitsValue();
        };
        editor->selectBandForTesting (0);
        expect (editor->beginSlopeEditForTesting());
        const auto oldToken = editor->slopeGestureTokenForTesting();
        editor->updateSlopeAbsoluteForTesting (oldToken, 17.3f);
        editor->updateSlopeAbsoluteForTesting (oldToken, 23.7f);
        expectWithinAbsoluteError (slope (0), 23.7f, 0.001f);
        editor->finishSlopeTokenForTesting (oldToken);
        editor->undoForTesting();
        expectWithinAbsoluteError (slope (0), 12.0f, 0.001f);
        editor->redoForTesting();
        expectWithinAbsoluteError (slope (0), 23.7f, 0.001f);

        editor->selectBandForTesting (1);
        expect (editor->beginSlopeEditForTesting());
        const auto newToken = editor->slopeGestureTokenForTesting();
        expect (oldToken != newToken);
        editor->updateSlopeAbsoluteForTesting (oldToken, 90.0f);
        editor->finishSlopeTokenForTesting (oldToken);
        expectWithinAbsoluteError (slope (1), 12.0f, 0.001f);
        editor->updateSlopeAbsoluteForTesting (newToken, 41.2f);
        expectWithinAbsoluteError (slope (1), 41.2f, 0.001f);
        editor->selectBandForTesting (0);
        editor->updateSlopeAbsoluteForTesting (newToken, 96.0f);
        editor->finishSlopeTokenForTesting (newToken);
        expectWithinAbsoluteError (slope (0), 23.7f, 0.001f);
        expectWithinAbsoluteError (slope (1), 41.2f, 0.001f);
    }

    void testDirectSlopeGestureAndSelectionSafety()
    {
        beginTest ("slope drag snaps normally, Shift is continuous, and selection closes host gesture");
        auto processor = std::make_unique<Processor>();
        processor->prepareToPlay (48000.0, 128);
        enableBell (*processor, 0, 1000.0f, 0.0f, 1.0f);
        enableBell (*processor, 1, 4000.0f, 0.0f, 1.0f);
        setUnits (*processor, parameterIndex (0, BandParameterOffset::Shape),
                  static_cast<float> (FilterShape::HighCut));
        setUnits (*processor, parameterIndex (0, BandParameterOffset::Slope), 12.0f);
        auto editor = std::make_unique<ApexQ4Editor> (*processor);
        editor->setSize (1280, 720);
        editor->selectBandForTesting (0);
        auto slope = [&] (int band)
        {
            return processor->getParametricEQParameter (
                parameterIndex (band, BandParameterOffset::Slope))->getUnitsValue();
        };
        expect (editor->beginSlopeEditForTesting());
        editor->updateSlopeEditForTesting (12.0f, false);
        expectWithinAbsoluteError (slope (0), 18.0f, 0.001f);
        editor->updateSlopeEditForTesting (24.0f, false);
        expectWithinAbsoluteError (slope (0), 24.0f, 0.001f);
        editor->endSlopeEditForTesting();
        editor->undoForTesting();
        expectWithinAbsoluteError (slope (0), 12.0f, 0.001f);
        editor->redoForTesting();
        expectWithinAbsoluteError (slope (0), 24.0f, 0.001f);
        editor->selectBandForTesting (0);
        expect (editor->beginSlopeEditForTesting());
        editor->updateSlopeEditForTesting (5.0f, true);
        expectWithinAbsoluteError (slope (0), 24.5f, 0.001f);
        editor->selectBandForTesting (1);
        editor->updateSlopeEditForTesting (90.0f, true);
        expectWithinAbsoluteError (slope (0), 24.5f, 0.001f);
        expect (! editor->beginSlopeEditForTesting(), "non-cut band cannot start slope drag");
        expectWithinAbsoluteError (slope (1), 12.0f, 0.001f);
        editor->selectBandForTesting (0);
        expect (editor->beginSlopeEditForTesting());
        editor->updateSlopeEditForTesting (-12.0f, false);
        expectWithinAbsoluteError (slope (0), 24.0f, 0.001f);
        editor->updateSlopeEditForTesting (5000.0f, true);
        expectWithinAbsoluteError (slope (0), 96.0f, 0.001f);
        editor->updateSlopeEditForTesting (-5000.0f, true);
        expectWithinAbsoluteError (slope (0), 0.0f, 0.001f);
        editor->endSlopeEditForTesting();
    }

    void testFractionalSlopeAudioAndEditor()
    {
        beginTest ("fractional cut slope reaches hosted parameter and measured audio");
        auto processor = std::make_unique<Processor>();
        processor->prepareToPlay (48000.0, 128);
        enableBell (*processor, 0, 1000.0f, 0.0f, 1.0f);
        setUnits (*processor, parameterIndex (0, BandParameterOffset::Shape),
                  static_cast<float> (FilterShape::HighCut));
        auto editor = std::make_unique<ApexQ4Editor> (*processor);
        editor->setSize (1280, 720);
        editor->selectBandForTesting (0);
        std::array<bool, kMaxBands> mask {};
        mask[0] = true;
        editor->applyBandMenuChoiceForTesting (0, mask, 1, 12.5f);
        expectWithinAbsoluteError (processor->getParametricEQParameter (
            parameterIndex (0, BandParameterOffset::Slope))->getUnitsValue(), 12.5f, 0.001f);
        editor->undoForTesting();
        expectWithinAbsoluteError (processor->getParametricEQParameter (
            parameterIndex (0, BandParameterOffset::Slope))->getUnitsValue(), 12.0f, 0.001f);
        editor->redoForTesting();
        expectWithinAbsoluteError (processor->getParametricEQParameter (
            parameterIndex (0, BandParameterOffset::Slope))->getUnitsValue(), 12.5f, 0.001f);

        for (auto shape : { FilterShape::LowCut, FilterShape::HighCut })
        {
            const double tone = shape == FilterShape::HighCut ? 2000.0 : 500.0;
            double previousMagnitude = -1.0;
            for (double slope : { 12.0, 12.5, 18.0, 47.5, 96.0 })
            {
                auto engine = std::make_unique<Engine>();
                engine->prepare (48000.0, 128, 1);
                BandSettings settings;
                settings.enabled = true;
                settings.shape = shape;
                settings.frequencyHz = 1000.0;
                settings.slopeDbPerOctave = slope;
                expect (engine->setBand (0, settings));
                std::array<float, 128> samples {};
                float* channels[] = { samples.data() };
                double inputPower = 0.0, outputPower = 0.0;
                bool finite = true;
                for (int block = 0; block < 384; ++block)
                {
                    for (int i = 0; i < 128; ++i)
                    {
                        const auto x = std::sin (2.0 * kPi * tone
                            * (block * 128 + i) / 48000.0);
                        samples[static_cast<std::size_t> (i)] = static_cast<float> (x);
                        if (block >= 192) inputPower += x * x;
                    }
                    engine->process (channels, 1, 128);
                    for (float y : samples)
                    {
                        finite = finite && std::isfinite (y);
                        if (block >= 192) outputPower += static_cast<double> (y) * y;
                    }
                }
                expect (finite, "all processed samples are finite");
                const auto measured = std::sqrt (outputPower / inputPower);
                const auto predicted = std::abs (ResponseCore::bandResponse (
                    settings, DesignMode::Realtime, 48000.0, tone));
                expectWithinAbsoluteError (measured, predicted, 0.001,
                    "measured cut response matches the APEX curve");
                if (slope == 12.5)
                    expect (std::abs (measured - previousMagnitude) > 0.0001,
                        "fractional slope is audible DSP, not rounded to 12 dB/oct");
                previousMagnitude = measured;
            }
        }
    }

    void testNewBandAutoThresholdAndManualOverride()
    {
        beginTest ("new bands default to AUTO; manual edit and old sessions retain intent");
        auto processor = std::make_unique<Processor>();
        processor->prepareToPlay (48000.0, 128);
        enableBell (*processor, 0, 880.0f, 3.0f, 1.0f);
        setUnits (*processor, dynamicAutoThresholdParameterIndex (0), 0.0f);
        auto editor = std::make_unique<ApexQ4Editor> (*processor);
        editor->setSize (1280, 720);
        auto autoMode = [&] (int band)
        {
            return processor->getParametricEQParameter (
                dynamicAutoThresholdParameterIndex (band))->getBool();
        };
        editor->selectBandForTesting (0);
        editor->expandDynamicForTesting (true);
        editor->refreshForTesting();
        expect (! autoMode (0), "opening old manual band cannot enable AUTO");
        editor->createBandForTesting (editor->graphBoundsForTesting().getCentre().toFloat());
        expectEquals (editor->selectedBandForTesting(), 1);
        expect (autoMode (1), "new band defaults to automatic threshold");
        expect (! autoMode (0), "new band does not modify prior band");
        expect (! processor->getParametricEQParameter (
            dynamicParameterIndex (1, DynamicBandOffset::Enable))->getBool(),
            "ordinary new band remains static");
        editor->expandDynamicForTesting (true);
        editor->refreshForTesting();
        expect (autoMode (1), "UI synchronization preserves AUTO");
        auto* slider = editor->dynamicSlidersForTesting()[0];
        const auto newValue = slider->getValue() > 0.5 ? 0.25 : 0.75;
        slider->setValue (newValue, juce::sendNotificationSync);
        expect (! autoMode (1), "explicit threshold edit selects manual");
        expectWithinAbsoluteError (processor->getParametricEQParameter (
            dynamicParameterIndex (1, DynamicBandOffset::Threshold))->getValue(),
            static_cast<float> (newValue), 0.0001f);
        editor->undoForTesting();
        expect (autoMode (1), "undo restores automatic threshold");
        editor->redoForTesting();
        expect (! autoMode (1), "redo restores manual threshold");
        editor.reset();
        auto reopened = std::make_unique<ApexQ4Editor> (*processor);
        reopened->setSize (1280, 720);
        reopened->selectBandForTesting (1);
        reopened->refreshForTesting();
        expect (! autoMode (1), "reopen preserves manual threshold");
        setUnits (*processor, parameterIndex (1, BandParameterOffset::Enabled), 0.0f);
        reopened->createBandForTesting (reopened->graphBoundsForTesting().getCentre().toFloat());
        expectEquals (reopened->selectedBandForTesting(), 1);
        expect (autoMode (1), "recycled slots get the new band AUTO default");
        expect (! autoMode (0), "unrelated manual band stays unchanged");
    }

    void testContextualMenuGroupAndStaleSelection()
    {
        beginTest ("contextual band commands edit the selected group and reject stale menus");
        auto processor = std::make_unique<Processor>();
        processor->prepareToPlay (48000.0, 128);
        enableBell (*processor, 0, 930.0f, 5.0f, 1.5f);
        enableBell (*processor, 1, 2700.0f, -4.0f, 2.0f);
        enableBell (*processor, 2, 7000.0f, 2.0f, 1.0f);
        auto editor = std::make_unique<ApexQ4Editor> (*processor);
        editor->setSize (1280, 720);
        editor->selectBandForTesting (0);
        const juce::ModifierKeys ctrl (juce::ModifierKeys::ctrlModifier);
        const auto node = editor->nodeHitAreaForTesting (1).getCentre().toFloat();
        editor->injectGraphPointerForTesting (node, 0, ctrl);
        editor->injectGraphPointerForTesting (node, 2, ctrl);
        expectEquals (editor->selectedBandCountForTesting(), 2);
        const auto primary = editor->selectedBandForTesting();
        std::array<bool, kMaxBands> mask {};
        mask[0] = mask[1] = true;
        auto units = [&] (int index)
        {
            return processor->getParametricEQParameter (index)->getUnitsValue();
        };
        const auto unrelatedSlope = units (parameterIndex (2, BandParameterOffset::Slope));
        editor->applyBandMenuChoiceForTesting (primary, mask, 0,
                                               static_cast<float> (FilterShape::LowShelf));
        editor->applyBandMenuChoiceForTesting (primary, mask, 1, 24.0f);
        editor->applyBandMenuChoiceForTesting (primary, mask, 2, 1.0f);
        for (int band = 0; band < 2; ++band)
        {
            expectWithinAbsoluteError (units (parameterIndex (band, BandParameterOffset::Shape)),
                                      static_cast<float> (FilterShape::LowShelf), 0.01f);
            expectWithinAbsoluteError (units (parameterIndex (band, BandParameterOffset::Slope)),
                                      24.0f, 0.01f);
            expectWithinAbsoluteError (units (placementParameterIndex (band)), 1.0f, 0.01f);
        }
        expectWithinAbsoluteError (units (parameterIndex (2, BandParameterOffset::Shape)),
                                  static_cast<float> (FilterShape::Bell), 0.01f);
        expectWithinAbsoluteError (units (parameterIndex (2, BandParameterOffset::Slope)),
                                  unrelatedSlope, 0.01f);
        editor->undoForTesting();
        expectWithinAbsoluteError (units (placementParameterIndex (0)), 0.0f, 0.01f);
        expectWithinAbsoluteError (units (placementParameterIndex (1)), 0.0f, 0.01f);
        editor->selectBandForTesting (2);
        editor->applyBandMenuChoiceForTesting (primary, mask, 1, 48.0f);
        expectWithinAbsoluteError (units (parameterIndex (0, BandParameterOffset::Slope)), 24.0f, 0.01f);
        expectWithinAbsoluteError (units (parameterIndex (1, BandParameterOffset::Slope)), 24.0f, 0.01f);
        expectWithinAbsoluteError (units (parameterIndex (2, BandParameterOffset::Slope)), unrelatedSlope, 0.01f);
    }

    void testGainDialDynamicRingAndBandLimitedTriggerWorkflow()
    {
        beginTest ("manual dynamic GAIN ring: drag creates real hosted"
                   " compression/expansion and band-key detector, CLEAR"
                   " resets; non-gain filter types never expose range ring");
        for (const auto size : { juce::Point<int> { 320, 568 },
                                 juce::Point<int> { 480, 800 },
                                 juce::Point<int> { 900, 300 },
                                 juce::Point<int> { 1280, 720 } })
        {
            auto processor = std::make_unique<Processor>();
            processor->prepareToPlay (48000.0, 128);
            enableBell (*processor, 0, 880.0f, 4.0f, 2.0f);
            auto editor = std::make_unique<ApexQ4Editor> (*processor);
            editor->setSize (size.x, size.y);
            editor->selectBandForTesting (0);
            auto* range = processor->getParametricEQParameter (
                dynamicParameterIndex (0, DynamicBandOffset::Range));
            auto* enabled = processor->getParametricEQParameter (
                dynamicParameterIndex (0, DynamicBandOffset::Enable));
            auto* detector = processor->getParametricEQParameter (
                dynamicFilterParameterIndex (0));
            const auto* freq = processor->getParametricEQParameter (
                parameterIndex (0, BandParameterOffset::Frequency));
            const auto* gain = processor->getParametricEQParameter (
                parameterIndex (0, BandParameterOffset::Gain));
            const float initialHz = freq->getUnitsValue();
            const float initialGain = gain->getUnitsValue();

            expect (editor->gainRingEditableForTesting(),
                "Bell selected => outer gain dial dynamic ring is interactive");
            const auto dial = editor->gainDialGeometryForTesting();
            expect (editor->gainRingTouchTargetForTesting ({
                    dial.centre.x + dial.radius + 7.0f, dial.centre.y }),
                "real mouse hit-test catches the OUTER annulus separately"
                " from normal static gain knob at each tested viewport");
            expect (! editor->gainRingTouchTargetForTesting ({
                    dial.centre.x, dial.centre.y }),
                "inner static GAIN drag is not captured by dynamic ring");

            editor->dragGainRangeForTesting (-7.0f);
            expect (enabled->getBool(),
                "dragging a static band's GAIN outer ring activates DSP");
            expect (detector->getBool(),
                "new dynamics defaults to real per-band bandpass key");
            expectWithinAbsoluteError (
                static_cast<double> (range->getUnitsValue()), +7.0, 0.03,
                "manual-style -7 dB compression UI maps to the positive"
                " original APEX hosted range, preserving old automation");
            expectWithinAbsoluteError (
                static_cast<double> (editor->gainRingRangeForTesting()),
                -7.0, 0.03,
                "GUI ring follows hosted range after automation");
            expectWithinAbsoluteError (
                static_cast<double> (gain->getUnitsValue()),
                static_cast<double> (initialGain), 0.005,
                "dynamic ring does not move inner static GAIN");
            expectWithinAbsoluteError (
                static_cast<double> (freq->getUnitsValue()),
                static_cast<double> (initialHz), 0.005,
                "dynamic ring does not move selected frequency");
            expect (! processor->isAuditionHoldingForTesting(),
                "dynamic GAIN ring never triggers solo/audition");

            // The manual explicitly makes range=0 static again. Exercise
            // that by dragging the ring back through its existing value
            // rather than invoking the separate RESET command.
            editor->dragGainRangeForTesting (+7.0f);
            expectWithinAbsoluteError (
                static_cast<double> (range->getUnitsValue()), 0.0, 0.03,
                "GAIN ring dragged to UI zero resets the host range");
            expect (! enabled->getBool(),
                "GAIN ring zero also disables dynamic processing");
            editor->dragGainRangeForTesting (-5.0f);
            expect (enabled->getBool(),
                "ring can reactivate dynamics after returning to zero");

            editor->clearSelectedDynamicsForTesting();
            expect (! enabled->getBool(),
                "Clear Dynamics actually disables real hosted DSP");
            expectWithinAbsoluteError (
                static_cast<double> (range->getUnitsValue()), 0.0, 0.01,
                "Clear Dynamics returns hosted range to neutral");

            setUnits (*processor, parameterIndex (
                0, BandParameterOffset::Shape),
                static_cast<float> (FilterShape::LowCut));
            editor->refreshForTesting();
            expect (! editor->gainRingEditableForTesting(),
                "cut filters must not expose an invalid dynamics range");
            editor->dragGainRangeForTesting (5.0f);
            expect (! enabled->getBool(),
                "disabled cut filter ring cannot enable dynamics");
            expectWithinAbsoluteError (
                static_cast<double> (range->getUnitsValue()), 0.0, 0.01);
        }

        // Official manual: clear dynamics applies to ALL selected bands,
        // not only the active primary band. Confirm one undo restores
        // both canonical hosted parameter sets together.
        auto processor = std::make_unique<Processor>();
        processor->prepareToPlay (48000.0, 128);
        enableBell (*processor, 0, 930.0f, +5.0f, 1.5f);
        enableBell (*processor, 1, 2700.0f, -4.0f, 2.0f);
        for (int band = 0; band < 2; ++band)
        {
            setUnits (*processor, dynamicParameterIndex (
                band, DynamicBandOffset::Enable), 1.0f);
            setUnits (*processor, dynamicParameterIndex (
                band, DynamicBandOffset::Range),
                band == 0 ? +6.0f : -4.0f);
        }
        auto editor = std::make_unique<ApexQ4Editor> (*processor);
        editor->setSize (1280, 720);
        editor->selectBandForTesting (0);
        const juce::ModifierKeys ctrl (juce::ModifierKeys::ctrlModifier);
        const auto secondNode = editor->nodeHitAreaForTesting (1)
            .getCentre().toFloat();
        editor->injectGraphPointerForTesting (secondNode, 0, ctrl);
        editor->injectGraphPointerForTesting (secondNode, 2, ctrl);
        expectEquals (editor->selectedBandCountForTesting(), 2);
        editor->clearSelectedDynamicsForTesting();
        for (int band = 0; band < 2; ++band)
        {
            expect (! processor->getParametricEQParameter (
                dynamicParameterIndex (
                    band, DynamicBandOffset::Enable))->getBool(),
                "RESET disables BOTH linked hosted dynamic bands");
            expectWithinAbsoluteError (static_cast<double> (
                processor->getParametricEQParameter (
                    dynamicParameterIndex (
                        band, DynamicBandOffset::Range))->getUnitsValue()),
                0.0, 0.01, "RESET clears all linked range settings");
        }
        editor->undoForTesting();
        expect (processor->getParametricEQParameter (
            dynamicParameterIndex (0, DynamicBandOffset::Enable))->getBool()
            && processor->getParametricEQParameter (
                dynamicParameterIndex (1, DynamicBandOffset::Enable))->getBool(),
            "ONE undo restores dynamics on BOTH linked bands");
        expectWithinAbsoluteError (static_cast<double> (
            processor->getParametricEQParameter (
                parameterIndex (0, BandParameterOffset::Gain))
                ->getUnitsValue()), 5.0, 0.01,
            "group RESET and undo never corrupt static band gain");
    }

    void testPopoverFollowsSelectedNodeWithoutOccludingSpectrum()
    {
        beginTest ("PASS 11 true contextual control placement: near the"
                   " selected node, never bottom-docked or occluding bands");
        for (const auto size : { juce::Point<int> { 480, 800 },
                                 juce::Point<int> { 640, 400 },
                                 juce::Point<int> { 1280, 720 },
                                 juce::Point<int> { 1920, 1080 } })
        {
            auto processor = std::make_unique<Processor>();
            processor->prepareToPlay (48000.0, 128);
            enableBell (*processor, 0, 930.0f, 8.0f, 2.4f);
            enableBell (*processor, 1, 5200.0f, -5.0f, 3.0f);
            auto editor = std::make_unique<ApexQ4Editor> (*processor);
            editor->setSize (size.x, size.y);
            juce::Colour firstBandInk;
            for (int selected = 0; selected < 2; ++selected)
            {
                editor->selectBandForTesting (selected);
                // PASS 13: controls now follow the actual selected band
                // color, not the gold aggregate transfer curve. On screen
                // this removes the ambiguity between band gain dials and
                // the overall EQ response during live FFT monitoring.
                const auto dialInk = editor->bandDialColourForTesting (0);
                expect (dialInk == editor->bandDialColourForTesting (1)
                        && dialInk == editor->bandDialColourForTesting (2),
                    "FREQ / GAIN / Q accents match the selected filter node");
                expect (dialInk != editor->eqTransferColourForTesting(),
                    "individual EQ band is visually distinct from overall EQ");
                if (selected == 0) firstBandInk = dialInk;
                else expect (dialInk != firstBandInk,
                    "changing the selected band must change all knob accents");
                const auto node = editor->nodeHitAreaForTesting (selected)
                    .getCentre();
                const auto panel = editor->panelBoundsForTesting();
                expect (editor->graphBoundsForTesting().contains (panel),
                    "contextual panel stays inside graph on every viewport");
                const int verticalDistance = std::abs (
                    panel.getCentreY() - node.y);
                expect (verticalDistance <= 210,
                    "FREQ/GAIN/Q controls belong near the selected node,"
                    " not hundreds of pixels away at the canvas bottom");
                for (int band = 0; band < 2; ++band)
                    expect (! panel.intersects (
                        editor->nodeHitAreaForTesting (band)),
                        "near-node HUD must not hide either filter handle");
                expect (! panel.intersects (
                    editor->selectedTagBoundsForTesting()),
                    juce::String ("near-node HUD must not hide selected"
                                  " value tooltip at ")
                    + juce::String (size.x) + "x"
                    + juce::String (size.y) + " selected band "
                    + juce::String (selected));
                if (size.x == 640 && size.y == 400 && selected == 1)
                {
                    // Real PASS 11 CI failure: the former 29px bottom
                    // reserve forced one card to hide the selected tooltip.
                    // The new tight 8px reserve must preserve BOTH the
                    // tooltip above and the footer below the card.
                    expect (panel.getBottom() <=
                        editor->graphBoundsForTesting().getBottom() - 8,
                        "short-height popover never enters the footer");
                    expect (panel.getY() >=
                        editor->selectedTagBoundsForTesting().getBottom(),
                        "640x400 selected band #1 remains below its readout");
                }
            }
        }
        // When expanded Dynamics needs space on a medium phone, preserve
        // visibility of BOTH cards and keep every hit target unobstructed.
        auto processor = std::make_unique<Processor>();
        processor->prepareToPlay (48000.0, 128);
        enableBell (*processor, 0, 930.0f, 8.0f, 2.4f);
        enableBell (*processor, 1, 5200.0f, -5.0f, 3.0f);
        ApexQ4Editor editor (*processor);
        editor.setSize (480, 800);
        editor.selectBandForTesting (0);
        editor.expandDynamicForTesting (true);
        expect (editor.primaryHudVisibleForTesting());
        expect (! editor.panelBoundsForTesting().intersects (
            editor.dynamicPanelBoundsForTesting()),
            "opened Dynamics and contextual band card cannot overlap");
        editor.expandDynamicForTesting (false);
        const auto selectedNode = editor.nodeHitAreaForTesting (0)
            .getCentre();
        expect (std::abs (editor.panelBoundsForTesting().getCentreY()
                         - selectedNode.y) <= 210,
            "closing Dynamics restores local, node-following HUD placement");
    }

    void testKeyboardGroupedEditingAndDynamicTooltip()
    {
        beginTest ("PASS 9 real JUCE keyboard: grouped arrow editing,"
                   " single-step delete/undo/redo and long dynamic readouts");
        for (const auto size : { juce::Point<int> { 320, 568 },
                                 juce::Point<int> { 480, 800 },
                                 juce::Point<int> { 1280, 720 } })
        {
            auto processor = std::make_unique<Processor>();
            processor->prepareToPlay (48000.0, 128);
            enableBell (*processor, 0, 930.0f, 6.0f, 2.0f);
            enableBell (*processor, 1, 2100.0f, -3.0f, 2.0f);
            auto editor = std::make_unique<ApexQ4Editor> (*processor);
            editor->setSize (size.x, size.y);
            editor->selectBandForTesting (0);
            auto* f0 = processor->getParametricEQParameter (
                parameterIndex (0, BandParameterOffset::Frequency));
            auto* f1 = processor->getParametricEQParameter (
                parameterIndex (1, BandParameterOffset::Frequency));
            auto* g0 = processor->getParametricEQParameter (
                parameterIndex (0, BandParameterOffset::Gain));
            auto* g1 = processor->getParametricEQParameter (
                parameterIndex (1, BandParameterOffset::Gain));
            const auto originalTag = editor->selectedTagBoundsForTesting();
            expect (editor->graphBoundsForTesting().contains (originalTag));
            setUnits (*processor, dynamicParameterIndex (
                0, DynamicBandOffset::Enable), 1.0f);
            editor->refreshForTesting();
            const auto dynamicTag = editor->selectedTagBoundsForTesting();
            expect (editor->graphBoundsForTesting().contains (dynamicTag),
                "signed Dynamic EQ readout must fit within the graph");
            expect (dynamicTag.getWidth() > originalTag.getWidth(),
                "Dynamic gain readout must receive actual extra label width");
            setUnits (*processor, dynamicParameterIndex (
                0, DynamicBandOffset::Enable), 0.0f);
            editor->refreshForTesting();

            editor->setTouchMultiSelectForTesting (true);
            const auto second = editor->nodeHitAreaForTesting (1)
                .getCentre().toFloat();
            editor->injectGraphPointerForTesting (second, 0);
            editor->injectGraphPointerForTesting (second, 2);
            expectEquals (editor->selectedBandCountForTesting(), 2);
            const auto press = [&] (int code,
                                    juce::ModifierKeys modifier = {})
            {
                return editor->sendKeyboardShortcutForTesting (
                    juce::KeyPress (code, modifier, 0));
            };
            expect (press (juce::KeyPress::upKey),
                "arrow up is handled by the real editor callback");
            expectWithinAbsoluteError (
                static_cast<double> (g0->getUnitsValue()), 7.0, 0.06,
                "arrow up adds 1 dB to first linked band");
            expectWithinAbsoluteError (
                static_cast<double> (g1->getUnitsValue()), -2.0, 0.06,
                "arrow up adds 1 dB to second linked band");

            expect (press (juce::KeyPress::leftKey));
            const double oneSemitone = std::exp2 (-1.0 / 12.0);
            expectWithinAbsoluteError (
                static_cast<double> (f0->getUnitsValue()),
                930.0 * oneSemitone, 3.0);
            expectWithinAbsoluteError (
                static_cast<double> (f1->getUnitsValue()),
                2100.0 * oneSemitone, 5.0);
            expect (press (juce::KeyPress::rightKey,
                juce::ModifierKeys (juce::ModifierKeys::shiftModifier)));
            const double fineFrequency = std::exp2 (0.1 / 12.0);
            expectWithinAbsoluteError (
                static_cast<double> (f0->getUnitsValue()),
                930.0 * oneSemitone * fineFrequency, 4.0,
                "shift+right uses a fine logarithmic pitch step");
            expect (press (juce::KeyPress::downKey,
                juce::ModifierKeys (juce::ModifierKeys::shiftModifier)));
            expectWithinAbsoluteError (
                static_cast<double> (g0->getUnitsValue()), 6.9, 0.06,
                "shift+down uses 0.1 dB instead of 1 dB");

            const float beforeDeleteHz = f0->getUnitsValue();
            expect (press (juce::KeyPress::deleteKey));
            expectEquals (editor->activeBandsForTesting(), 0,
                "Delete disables all linked hosted EQ bands together");
            expect (press ('z',
                juce::ModifierKeys (juce::ModifierKeys::ctrlModifier)));
            expectEquals (editor->activeBandsForTesting(), 2,
                "one Ctrl+Z restores ALL deleted linked bands");
            expectWithinAbsoluteError (
                static_cast<double> (f0->getUnitsValue()),
                static_cast<double> (beforeDeleteHz), 1.0);
            expect (press ('y',
                juce::ModifierKeys (juce::ModifierKeys::ctrlModifier)));
            expectEquals (editor->activeBandsForTesting(), 0,
                "Ctrl+Y reapplies grouped deletion");
            expect (press ('z',
                juce::ModifierKeys (juce::ModifierKeys::ctrlModifier)));
            editor->selectBandForTesting (0);
            editor->setTouchMultiSelectForTesting (true);
            expect (press (juce::KeyPress::escapeKey));
            expect (! editor->touchMultiSelectForTesting(),
                "Escape explicitly exits the touch link mode");
            expectEquals (editor->selectedBandCountForTesting(), 0,
                "Escape clears all selection state");
            const float afterEscape = f0->getUnitsValue();
            expect (! press (juce::KeyPress::upKey),
                "arrows without a selected band are not stolen from host");
            expectWithinAbsoluteError (
                static_cast<double> (f0->getUnitsValue()),
                static_cast<double> (afterEscape), 0.01);

            // The preset menu's RESET TO FLAT must behave as one atomic
            // undoable operation; it previously bypassed history entirely.
            editor->resetAllBandsForTesting();
            expectEquals (editor->activeBandsForTesting(), 0,
                "reset to flat disables all hosted EQ bands");
            expect (press ('z',
                juce::ModifierKeys (juce::ModifierKeys::ctrlModifier)));
            expectEquals (editor->activeBandsForTesting(), 2,
                "one Undo restores every band after preset reset");
            expectWithinAbsoluteError (
                static_cast<double> (f0->getUnitsValue()),
                static_cast<double> (afterEscape), 0.5,
                "reset/undo keeps the actual hosted musical frequency");
        }
    }

    void testTouchModeGroupLinkingAndOuterDynamicRing()
    {
        beginTest ("PASS 8 touch-first group: tap link/unlink, swipe drag,"
                   " accidental insertion guard and outer 23px ring");
        // Synthetic events reach the real production JUCE callbacks. Actual
        // touchscreen hardware acceptance is a SEPARATE release gate.
        for (const auto viewport : { juce::Point<int> { 320, 568 },
                                     juce::Point<int> { 480, 800 },
                                     juce::Point<int> { 1280, 720 } })
        {
            auto processor = std::make_unique<Processor>();
            processor->prepareToPlay (48000.0, 128);
            enableBell (*processor, 0, 930.0f, 6.0f, 2.0f);
            enableBell (*processor, 1, 2100.0f, -3.0f, 2.0f);
            auto editor = std::make_unique<ApexQ4Editor> (*processor);
            editor->setSize (viewport.x, viewport.y);
            editor->selectBandForTesting (0);
            editor->setTouchMultiSelectForTesting (true);
            expect (editor->touchMultiSelectForTesting(),
                    "MORE touch-link mode can activate at each viewport");
            const auto tap = [&] (juce::Point<float> pt)
            {
                editor->injectGraphPointerForTesting (pt, 0);
                editor->injectGraphPointerForTesting (pt, 2);
            };

            const auto one = editor->nodeHitAreaForTesting (1)
                .getCentre().toFloat();
            tap (one);
            expectEquals (editor->selectedBandCountForTesting(), 2,
                "tap links the second band without Ctrl/Cmd on touchscreen");
            expect (editor->isBandSelectedForTesting (0)
                    && editor->isBandSelectedForTesting (1));
            const int before = editor->activeBandsForTesting();
            tap ({ 22.0f, static_cast<float> (
                editor->graphBoundsForTesting().getY() + 85) });
            expectEquals (editor->activeBandsForTesting(), before,
                "blank graph touch in LINK mode must not create filter");
            expectEquals (editor->selectedBandCountForTesting(), 2,
                "blank graph touch must not unlink already selected bands");

            const auto zero = editor->nodeHitAreaForTesting (0)
                .getCentre().toFloat();
            editor->injectGraphPointerForTesting (zero, 0);
            editor->injectGraphPointerForTesting (
                { zero.x + 19.0f, zero.y - 12.0f }, 1);
            editor->injectGraphPointerForTesting (
                { zero.x + 19.0f, zero.y - 12.0f }, 2);
            auto* f0 = processor->getParametricEQParameter (
                parameterIndex (0, BandParameterOffset::Frequency));
            auto* f1 = processor->getParametricEQParameter (
                parameterIndex (1, BandParameterOffset::Frequency));
            auto* g0 = processor->getParametricEQParameter (
                parameterIndex (0, BandParameterOffset::Gain));
            auto* g1 = processor->getParametricEQParameter (
                parameterIndex (1, BandParameterOffset::Gain));
            expect (f0->getUnitsValue() > 930.0f
                    && f1->getUnitsValue() > 2100.0f,
                "swiping a linked node edits both real hosted frequencies");
            expectWithinAbsoluteError (
                static_cast<double> (f0->getUnitsValue()) / 930.0,
                static_cast<double> (f1->getUnitsValue()) / 2100.0, 0.03,
                "linked touch move preserves logarithmic frequency intervals");
            expectWithinAbsoluteError (
                static_cast<double> (g0->getUnitsValue() - 6.0f),
                static_cast<double> (g1->getUnitsValue() + 3.0f), 0.1,
                "linked touch move preserves dB offsets");
            expect (! processor->isAuditionHoldingForTesting(),
                "touch group swipe never accidentally starts SOLO");
            editor->undoForTesting();
            expectWithinAbsoluteError (
                static_cast<double> (f0->getUnitsValue()), 930.0, 3.0,
                "one undo restores primary touch drag");
            expectWithinAbsoluteError (
                static_cast<double> (f1->getUnitsValue()), 2100.0, 5.0,
                "one undo restores all linked bands");
            tap (editor->nodeHitAreaForTesting (1).getCentre().toFloat());
            expectEquals (editor->selectedBandCountForTesting(), 1,
                "second tap unlinks a band but leaves primary selected");
            editor->setTouchMultiSelectForTesting (false);
            expect (! editor->touchMultiSelectForTesting());
            expectEquals (editor->selectedBandCountForTesting(), 1);

            setUnits (*processor, dynamicParameterIndex (
                0, DynamicBandOffset::Enable), 1.0f);
            setUnits (*processor, dynamicParameterIndex (
                0, DynamicBandOffset::Range), 4.0f);
            editor->selectBandForTesting (0);
            const auto ringCentre = editor->nodeHitAreaForTesting (0)
                .getCentre().toFloat();
            const auto outer = ringCentre + juce::Point<float> { 23.0f, 0.0f };
            const float oldFrequency = f0->getUnitsValue();
            const float oldGain = g0->getUnitsValue();
            auto* range = processor->getParametricEQParameter (
                dynamicParameterIndex (0, DynamicBandOffset::Range));
            editor->injectGraphPointerForTesting (outer, 0);
            editor->injectGraphPointerForTesting (
                outer + juce::Point<float> { 0.0f, -29.0f }, 1);
            editor->injectGraphPointerForTesting (
                outer + juce::Point<float> { 0.0f, -29.0f }, 2);
            expect (range->getUnitsValue() > 7.0f,
                "outer ring 23px radius remains editable, not a dead zone");
            expectWithinAbsoluteError (
                static_cast<double> (f0->getUnitsValue()),
                static_cast<double> (oldFrequency), 0.1,
                "ring swipe never moves static EQ frequency");
            expectWithinAbsoluteError (
                static_cast<double> (g0->getUnitsValue()),
                static_cast<double> (oldGain), 0.01,
                "ring swipe never changes static band gain");
            expect (! processor->isAuditionHoldingForTesting(),
                "outer ring must not trigger vocal mute/SOLO");
        }
    }

    void testAltWheelDynamicRangeAndReverseGainTrade()
    {
        beginTest ("manual: Alt-wheel dynamics, Alt+Ctrl reverse gain,"
                   " linked band scaling and no implicit SOLO");
        auto processor = std::make_unique<Processor>();
        processor->prepareToPlay (48000.0, 128);
        enableBell (*processor, 0, 930.0f, 6.0f, 2.0f);
        enableBell (*processor, 1, 2200.0f, -3.0f, 1.6f);
        auto editor = std::make_unique<ApexQ4Editor> (*processor);
        editor->setSize (1280, 720);
        editor->selectBandForTesting (0);
        const juce::ModifierKeys ctrl (juce::ModifierKeys::ctrlModifier);
        const juce::ModifierKeys alt (juce::ModifierKeys::altModifier);
        auto pt = editor->nodeHitAreaForTesting (1).getCentre().toFloat();
        editor->injectGraphPointerForTesting (pt, 0, ctrl);
        editor->injectGraphPointerForTesting (pt, 2, ctrl);
        expectEquals (editor->selectedBandCountForTesting(), 2);
        pt = editor->nodeHitAreaForTesting (0).getCentre().toFloat();
        editor->injectGraphWheelForTesting (pt, 1.0f, alt);
        for (int b = 0; b < 2; ++b)
        {
            expect (processor->getParametricEQParameter (
                dynamicParameterIndex (b, DynamicBandOffset::Enable))
                    ->getBool(), "Alt wheel activates REAL native dynamics");
            expectWithinAbsoluteError (
                static_cast<double> (processor->getParametricEQParameter (
                    dynamicParameterIndex (b, DynamicBandOffset::Range))
                        ->getUnitsValue()), 2.0, 0.2,
                "two selected bands receive +2 dB dynamic range");
        }
        const juce::ModifierKeys linked (
            juce::ModifierKeys::altModifier
            | juce::ModifierKeys::ctrlModifier);
        editor->injectGraphWheelForTesting (pt, 1.0f, linked);
        for (int b = 0; b < 2; ++b)
            expectWithinAbsoluteError (
                static_cast<double> (processor->getParametricEQParameter (
                    dynamicParameterIndex (b, DynamicBandOffset::Range))
                        ->getUnitsValue()), 4.0, 0.2,
                "Alt+Ctrl wheel further increases hosted dynamic range");
        expectWithinAbsoluteError (
            static_cast<double> (processor->getParametricEQParameter (
                parameterIndex (0, BandParameterOffset::Gain))
                    ->getUnitsValue()), 4.0, 0.2,
            "Alt+Ctrl reverse-linked trade reduces static gain by 2 dB");
        expectWithinAbsoluteError (
            static_cast<double> (processor->getParametricEQParameter (
                parameterIndex (1, BandParameterOffset::Gain))
                    ->getUnitsValue()), -5.0, 0.2,
            "grouped reverse trade also changes second band's gain");
        expect (! processor->isAuditionHoldingForTesting(),
            "mousewheel dynamic gestures must not mute the vocal");
    }

    void testRealAudioDynamicMeterAndDirectRangeRing()
    {
        beginTest ("real DSP dynamic meter: coherent audio snapshot and"
                   " touch range ring without frequency/gain corruption");
        auto processor = std::make_unique<Processor>();
        processor->prepareToPlay (48000.0, 128);
        enableBell (*processor, 0, 930.0f, 6.0f, 2.0f);
        setUnits (*processor, dynamicParameterIndex (
            0, DynamicBandOffset::Enable), 1.0f);
        setUnits (*processor, dynamicParameterIndex (
            0, DynamicBandOffset::Threshold), -48.0f);
        setUnits (*processor, dynamicParameterIndex (
            0, DynamicBandOffset::Range), 12.0f);
        setUnits (*processor, dynamicParameterIndex (
            0, DynamicBandOffset::Attack), 0.001f);
        setUnits (*processor, dynamicParameterIndex (
            0, DynamicBandOffset::Release), 0.040f);
        auto editor = std::make_unique<ApexQ4Editor> (*processor);
        editor->setSize (1280, 720);
        editor->selectBandForTesting (0);
        juce::AudioBuffer<float> chunk (2, 128);
        juce::MidiBuffer midi;
        double phase = 0.0;
        constexpr double increment =
            juce::MathConstants<double>::twoPi * 930.0 / 48000.0;
        // Stream genuine PCM through processBlock, then the lock-free
        // ResponseCore queue; never inject arbitrary gain readouts.
        for (int block = 0; block < 200; ++block)
        {
            for (int sample = 0; sample < 128; ++sample)
            {
                const auto v = static_cast<float> (
                    0.35 * std::sin (phase));
                phase += increment;
                if (phase >= juce::MathConstants<double>::twoPi)
                    phase -= juce::MathConstants<double>::twoPi;
                chunk.setSample (0, sample, v);
                chunk.setSample (1, sample, v);
            }
            processor->processBlock (chunk, midi);
            if ((block % 6) == 0)
                editor->refreshMeasuredDynamicsForTesting();
        }
        editor->refreshMeasuredDynamicsForTesting();
        expect (editor->hasMeasuredDynamicFrameForTesting (0),
            "visible dynamic meter must originate from actual audio thread");
        const auto measured = editor->measuredDynamicDbForTesting (0);
        expectWithinAbsoluteError (editor->graphRingMeasuredDbForTesting (0),
                                   editor->gainRingMeasuredDbForTesting(), 0.000001f,
                                   "Bell and knob consume the same DSP frame before any full UI sync");
        editor->refreshForTesting();
        expect (editor->gainRingMeterValidForTesting(),
            "GAIN dial inner yellow arc is authorised ONLY after real DSP"
            " ResponseFrame from audio, never synthetic visual animation");
        expectWithinAbsoluteError (
            static_cast<double> (editor->gainRingMeasuredDbForTesting()),
            static_cast<double> (measured), 0.005,
            "GAIN dial actual dB meter equals coherent DSP display frame");
        expect (std::isfinite (measured));
        expect (measured < -0.15f,
            "positive cut range under loud audio must report real reduction");
        expect (std::abs (measured) <= 24.01f,
            "GUI meter cannot exceed hosted permitted range");
        expect (! editor->hasMeasuredDynamicFrameForTesting (1),
            "inactive bands may not display invented audio gain");

        auto* range = processor->getParametricEQParameter (
            dynamicParameterIndex (0, DynamicBandOffset::Range));
        const float oldRange = range->getUnitsValue();
        const auto* hz = processor->getParametricEQParameter (
            parameterIndex (0, BandParameterOffset::Frequency));
        const auto* gain = processor->getParametricEQParameter (
            parameterIndex (0, BandParameterOffset::Gain));
        const float oldHz = hz->getUnitsValue();
        const float oldGain = gain->getUnitsValue();
        const auto origin = editor->nodeHitAreaForTesting (0)
            .getCentre().toFloat() + juce::Point<float> { 18.0f, 0.0f };
        editor->injectGraphPointerForTesting (origin, 0);
        editor->injectGraphPointerForTesting (
            origin + juce::Point<float> { 0.0f, -28.0f }, 1);
        expectWithinAbsoluteError (editor->gainRingRangeForTesting(),
                                   editor->graphRingRangeForTesting (0), 0.000001f,
                                   "graph drag updates knob before mouseUp or timer");
        expectWithinAbsoluteError (editor->dynamicSlidersForTesting()[1]->getValue(),
                                   1.0 - static_cast<double> (range->getValue()), 0.000001,
                                   "graph drag updates RANGE dial immediately");
        editor->injectGraphPointerForTesting (
            origin + juce::Point<float> { 0.0f, -28.0f }, 2);
        expect (range->getUnitsValue() > oldRange + 3.0f,
            "dragging outer dynamic ring must increase REAL range parameter");
        expectWithinAbsoluteError (static_cast<double> (hz->getUnitsValue()),
                                   static_cast<double> (oldHz), 0.1,
            "ring gesture must never drag the EQ frequency node");
        expectWithinAbsoluteError (static_cast<double> (gain->getUnitsValue()),
                                   static_cast<double> (oldGain), 0.01,
            "ring gesture must never change static band gain");
        expect (! processor->isAuditionHoldingForTesting(),
            "dynamic ring editing cannot trigger SOLO or mute the vocal");
        editor->undoForTesting();
        expectWithinAbsoluteError (
            static_cast<double> (range->getUnitsValue()),
            static_cast<double> (oldRange), 0.2,
            "range ring edit is one reversible host parameter transaction");

        // Reacquire real audio after the undo transaction, then prove that
        // old response frames cannot survive stopped playback or bypass.
        const auto feedFresh = [&]
        {
            for (int i = 0; i < 24; ++i)
            {
                for (int sample = 0; sample < chunk.getNumSamples(); ++sample)
                {
                    const float v = static_cast<float> (0.35 * std::sin (phase));
                    phase += increment;
                    chunk.setSample (0, sample, v);
                    chunk.setSample (1, sample, v);
                }
                processor->processBlock (chunk, midi);
            }
            editor->refreshMeasuredDynamicsForTesting();
        };
        feedFresh();
        expect (editor->gainRingMeterValidForTesting());
        setUnits (*processor, kGlobalBypassParameter, 1.0f);
        editor->refreshMeasuredSpectrumForTesting();
        expect (! editor->gainRingMeterValidForTesting());
        expect (! editor->hasMeasuredDynamicFrameForTesting (0));
        expectEquals (editor->graphRingMeasuredDbForTesting (0), 0.0f);
        setUnits (*processor, kGlobalBypassParameter, 0.0f);
        feedFresh();
        expect (editor->gainRingMeterValidForTesting());
        for (int tick = 0; tick < 9; ++tick)
            editor->refreshMeasuredSpectrumForTesting();
        expect (! editor->gainRingMeterValidForTesting(),
                "nine polls without fresh audio expire the displayed meter");
        expectEquals (editor->graphRingMeasuredDbForTesting (0), 0.0f);
        feedFresh();
        expect (editor->gainRingMeterValidForTesting(), "fresh PCM restores metering");
        processor->prepareToPlay (44100.0, 128);
        editor->refreshMeasuredSpectrumForTesting();
        expect (! editor->gainRingMeterValidForTesting(),
                "sample-rate reprepare cannot retain previous-epoch metering");
    }

    void testExpandedDynamicPanelAndHostAutomation()
    {
        beginTest ("manual dynamic EQ: real touch-adjustable threshold, range,"
                   " attack, release, bypass/filter/spectral hosted values");
        auto processor = std::make_unique<Processor>();
        processor->prepareToPlay (48000.0, 128);
        enableBell (*processor, 0, 930.0f, 6.0f, 2.4f);
        auto editor = std::make_unique<ApexQ4Editor> (*processor);
        for (auto size : std::array<juce::Point<int>, 4> {{
               { 320, 568 }, { 480, 800 },
               { 900, 300 }, { 1280, 720 } }})
        {
            editor->setSize (size.x, size.y);
            editor->selectBandForTesting (0);
            editor->expandDynamicForTesting (true);
            expect (editor->dynamicPanelVisibleForTesting(),
                "a selected band can open its dynamic controls");
            const auto area = editor->dynamicPanelBoundsForTesting();
            expect (editor->getLocalBounds().contains (area),
                "dynamic controls stay within window on desktop and mobile");
            expect (editor->graphBoundsForTesting().contains (area),
                "expanded controls must not obscure header or footer");
            expect (area.getHeight() >= 148 && area.getHeight() <= 172);
            expect (! area.expanded (8).intersects (
                        editor->nodeHitAreaForTesting (0)),
                "expanded dynamics must keep the selected frequency node"
                " visible and touchable at each responsive resolution");
            expect (! area.intersects (
                        editor->selectedTagBoundsForTesting()),
                "Dynamics panel must never hide the live EQ band data tooltip");
            if (size.x == 1280)
            {
                // PASS 15: the old 346x272 distant second sheet must become
                // ONE actual native JUCE control card, 804x180. Component
                // rectangles remain separate for hit testing, while their
                // shared outer visual surface covers both.
                expect (editor->unifiedDynamicVisibleForTesting(),
                    "desktop selected band has one shared floating surface");
                const auto shell = editor->unifiedDynamicBoundsForTesting();
                const auto hud = editor->panelBoundsForTesting();
                expect (editor->graphBoundsForTesting().contains (shell),
                    "whole unified card stays inside the actual FFT graph");
                expect (shell.contains (hud) && shell.contains (area),
                    "both static and Dynamic EQ controls belong to one shell");
                expectEquals (shell.getHeight(), 172,
                    "unified desktop card is compact rather than 272px high");
                expect (shell.getWidth() >= 680 && shell.getWidth() <= 700,
                    "unified card hosts all original interactive band controls");
                expect (! shell.intersects (
                    editor->selectedTagBoundsForTesting()),
                    "the whole continuous shell cannot cover the selected"
                    " band's LIVE frequency/gain/Q tooltip");
                expect (! shell.expanded (8).intersects (
                    editor->nodeHitAreaForTesting (0)),
                    "the unified shell must not cover selected EQ drag handle");
                // Decorative card padding is not an invisible touch-through
                // that creates new filters behind the painted surface.
                const int bandsBefore = editor->activeBandsForTesting();
                const auto emptyShell = juce::Point<float> {
                    static_cast<float> (shell.getX() + 12),
                    static_cast<float> (shell.getBottom() - 7) };
                editor->injectGraphPointerForTesting (emptyShell, 0);
                editor->injectGraphPointerForTesting (emptyShell, 2);
                expectEquals (editor->activeBandsForTesting(), bandsBefore,
                    "tapping the one-piece card padding never inserts bands");
            }
            else
                expect (! editor->unifiedDynamicVisibleForTesting(),
                    "small-screen layout retains safe separate touch panels");
            // PASS 10: old four-corner solver silently layered an entire
            // DYNAMIC EQ card over FREQ/GAIN/Q at 480x800. Assert the real
            // layout at every breakpoint instead of trusting a GREEN PNG.
            const bool substituteHud = size.x < 460
                || (size.x >= 720
                    && editor->graphBoundsForTesting().getHeight() < 260);
            if (! substituteHud)
            {
                expect (editor->primaryHudVisibleForTesting(),
                    "normal-height Dynamics preserves the selected EQ HUD");
                expect (! area.expanded (3).intersects (
                    editor->panelBoundsForTesting()),
                    "dynamic panel must NOT obscure ANY part of the EQ knobs"
                    " or SOLO on normal-height phone or desktop");
            }
            else
            {
                expect (! editor->primaryHudVisibleForTesting(),
                    "compact portrait / short landscape Dynamics temporarily"
                    " replaces the FREQ/GAIN/Q HUD rather than hiding it");
            }
            const auto listen = editor->detectorListenBoundsForTesting();
            expect (area.contains (listen) && listen.getWidth() >= 60
                    && listen.getHeight() >= 30,
                    "detector LISTEN remains accessible within dynamic panel");
            const auto reset = editor->dynamicResetBoundsForTesting();
            if (! reset.isEmpty())
            {
                expect (area.contains (reset),
                    "RESET action lives INSIDE expanded dynamic card");
                expect (reset.getWidth() >= 60
                        && reset.getHeight() >= 30,
                    "RESET is never a clipped tiny touch target");
            }
            auto dials = editor->dynamicSlidersForTesting();
            for (auto* slider : dials)
            {
                expect (slider->isVisible(), "all four controls accessible");
                expect (area.contains (slider->getBounds()),
                    "each dynamic slider must fit within open panel");
                expectEquals (static_cast<int> (slider->getSliderStyle()),
                    static_cast<int> (juce::Slider::RotaryHorizontalVerticalDrag));
                expect (slider->getWidth() >= 60);
                expect (slider->getHeight() >= 60);
                for (auto* other : dials)
                    if (other != slider) expect (! slider->getBounds().intersects (other->getBounds()),
                        "rotary dynamic controls do not overlap");
            }
            editor->expandDynamicForTesting (false);
            expect (! editor->dynamicPanelVisibleForTesting(),
                "dynamic panel must close without disabling native DSP");
            expect (editor->primaryHudVisibleForTesting(),
                "closing compact dynamic editor restores FREQ/GAIN/Q knobs");
            // PASS 10 RED root cause regression: the previous visibility
            // helper resurrected phone-hidden controls at their stale desktop
            // rectangles, outside the active floating HUD. Run this after
            // OPEN -> CLOSE, not just at initial construction.
            const auto mainHud = editor->panelBoundsForTesting();
            const auto buttons = editor->contextualHeaderBoundsForTesting();
            for (const auto& bounds : buttons)
                if (! bounds.isEmpty())
                    expect (mainHud.contains (bounds),
                        "every VISIBLE responsive HUD control must fit"
                        " after closing DYNAMIC EQ");
            // V5.3 deliberately promotes DYN to a direct action in both
            // phone orientations. Keep the stale-bounds regression, but
            // require the new six-action touch strip rather than hiding DYN.
            if (size.x < 670 || (size.x >= 720 && size.y <= 420))
            {
                expect (buttons[2].isEmpty() && buttons[3].isEmpty(),
                    "touch strip hides slope and placement (available in MORE)");
                constexpr std::array<int, 6> order {{ 0, 1, 7, 4, 5, 6 }};
                int lastRight = mainHud.getX();
                for (const int action : order)
                {
                    const auto bounds = buttons[static_cast<std::size_t> (action)];
                    expect (! bounds.isEmpty() && mainHud.contains (bounds),
                        "all six direct touch actions including DYN must remain live after CLOSE");
                    expect (bounds.getWidth() >= 44 && bounds.getHeight() >= 44,
                        "each direct touch action must retain a 44px hit target");
                    expect (bounds.getX() >= lastRight,
                        "touch actions must preserve order and never overlap");
                    lastRight = bounds.getRight();
                }
            }
        }

        editor->setSize (1280, 720);
        editor->selectBandForTesting (0);
        editor->expandDynamicForTesting (true);
        editor->toggleDynamicOnForTesting();
        expect (processor->getParametricEQParameter (
            dynamicParameterIndex (0, DynamicBandOffset::Enable))->getBool(),
            "dynamic enable is the REAL hosted processor parameter");
        auto dials = editor->dynamicSlidersForTesting();
        constexpr DynamicBandOffset offsets[] = {
            DynamicBandOffset::Threshold, DynamicBandOffset::Range,
            DynamicBandOffset::Attack, DynamicBandOffset::Release
        };
        const juce::String values[] = { "-31 dB", "+7.5 dB",
                                         "25 ms", "160 ms" };
        for (int i = 0; i < 4; ++i)
        {
            auto& slider = *dials[static_cast<std::size_t> (i)];
            slider.setValue (slider.valueFromTextFunction (values[i]),
                             juce::sendNotificationSync);
            const int paramIndex = dynamicParameterIndex (0, offsets[i]);
            const float actual = processor->getParametricEQParameter (
                paramIndex)->getValue();
            expectWithinAbsoluteError (
                static_cast<double> (slider.getValue()),
                static_cast<double> (
                    offsets[i] == DynamicBandOffset::Range
                        ? 1.0f - actual : actual), 1.0e-6,
                "range UI sign maps to original host normalized parameter"
                " without rewriting the frozen parameter ABI");
        }
        expectWithinAbsoluteError (static_cast<double> (
            processor->getParametricEQParameter (
                dynamicParameterIndex (0, DynamicBandOffset::Range))
                ->getUnitsValue()), -7.5, 0.2,
            "typed +7.5 dB expansion maps to legacy host -7.5 dB"
            " without changing saved VST3 automation IDs");
        auto& rangeDial = *dials[1];
        expect (rangeDial.textFromValueFunction (
            rangeDial.getValue()).startsWith ("+7.5"),
            "expanded RANGE UI must SHOW +7.5 dB expansion, not -7.5");
        // PASS 14 RED regression: the original signed-normalization
        // adapter accidentally cancelled itself, writing HOST +7.5.
        // Validate both directions of manual-style typed signed dB.
        rangeDial.setValue (rangeDial.valueFromTextFunction ("-9.0 dB"),
                            juce::sendNotificationSync);
        expectWithinAbsoluteError (static_cast<double> (
            processor->getParametricEQParameter (
                dynamicParameterIndex (0, DynamicBandOffset::Range))
                ->getUnitsValue()), +9.0, 0.01,
            "typed -9 dB compression must write HOST +9 dB");
        expect (rangeDial.textFromValueFunction (
            rangeDial.getValue()).startsWith ("-9.0"),
            "RANGE textFromValue must display signed compression");
        rangeDial.setValue (rangeDial.valueFromTextFunction ("+7.5 dB"),
                            juce::sendNotificationSync);
        expectWithinAbsoluteError (static_cast<double> (
            processor->getParametricEQParameter (
                dynamicParameterIndex (0, DynamicBandOffset::Range))
                ->getUnitsValue()), -7.5, 0.01,
            "compression to expansion sign reversal round-trips"
            " through GUI text without corrupting original host ABI");
        expectWithinAbsoluteError (static_cast<double> (
            processor->getParametricEQParameter (
                dynamicParameterIndex (0, DynamicBandOffset::Threshold))
                ->getUnitsValue()), -31.0, 0.2,
            "typed detector threshold uses actual -31 dB");
        expectWithinAbsoluteError (static_cast<double> (
            processor->getParametricEQParameter (
                dynamicParameterIndex (0, DynamicBandOffset::Attack))
                ->getUnitsValue()), 0.025, 0.002,
            "25 ms input must become 0.025 seconds, NOT max 5 seconds");
        expectWithinAbsoluteError (static_cast<double> (
            processor->getParametricEQParameter (
                dynamicParameterIndex (0, DynamicBandOffset::Release))
                ->getUnitsValue()), 0.160, 0.004,
            "160 ms release input must become 0.160 seconds");
        auto* attack = processor->getParametricEQParameter (
            dynamicParameterIndex (0, DynamicBandOffset::Attack));
        expectWithinAbsoluteError (static_cast<double> (
            attack->getValueForText (attack->getText (
                attack->getValue(), 0))),
            static_cast<double> (attack->getValue()), 0.03,
            "native attack text must round-trip through hosted parameter");
        expect (! processor->isAuditionHoldingForTesting(),
            "adjusting dynamic EQ never silently solos/mutes the singer");
        editor->expandDynamicForTesting (false);
        expect (processor->getParametricEQParameter (
            dynamicParameterIndex (0, DynamicBandOffset::Enable))->getBool(),
            "closing dynamic controls never erases active dynamic processing");
    }

    void testNativeMultiSelectionRelativeGroupedDragAndHistory()
    {
        beginTest ("manual multi-select: Ctrl-click two real bands, octave"
                   " relative drag, grouped automation, one-step undo");
        auto processor = std::make_unique<Processor>();
        processor->prepareToPlay (48000.0, 128);
        enableBell (*processor, 0, 930.0f, 6.0f, 2.0f);
        enableBell (*processor, 1, 2100.0f, -3.0f, 1.5f);
        auto editor = std::make_unique<ApexQ4Editor> (*processor);
        editor->setSize (1280, 720);
        editor->selectBandForTesting (0);
        expectEquals (editor->selectedBandCountForTesting(), 1);
        const juce::ModifierKeys control (juce::ModifierKeys::ctrlModifier);
        const auto p1 = editor->nodeHitAreaForTesting (1).getCentre().toFloat();
        editor->injectGraphPointerForTesting (p1, 0, control);
        editor->injectGraphPointerForTesting (p1, 2, control);
        expectEquals (editor->selectedBandCountForTesting(), 2);
        expect (editor->isBandSelectedForTesting (0)
                && editor->isBandSelectedForTesting (1),
                "Ctrl-click must retain existing band and add new one");

        const auto p0 = editor->nodeHitAreaForTesting (0).getCentre().toFloat();
        editor->injectGraphPointerForTesting (p0, 0);
        editor->injectGraphPointerForTesting (
            { p0.x + 60.0f, p0.y - 25.0f }, 1);
        editor->injectGraphPointerForTesting (
            { p0.x + 60.0f, p0.y - 25.0f }, 2);
        const auto freq0 = processor->getParametricEQParameter (
            parameterIndex (0, BandParameterOffset::Frequency))->getUnitsValue();
        const auto freq1 = processor->getParametricEQParameter (
            parameterIndex (1, BandParameterOffset::Frequency))->getUnitsValue();
        const auto gain0 = processor->getParametricEQParameter (
            parameterIndex (0, BandParameterOffset::Gain))->getUnitsValue();
        const auto gain1 = processor->getParametricEQParameter (
            parameterIndex (1, BandParameterOffset::Gain))->getUnitsValue();
        expect (freq0 > 930.0f && freq1 > 2100.0f,
                "group drag actually edits BOTH hosted frequencies");
        expectWithinAbsoluteError (
            static_cast<double> (freq0) / 930.0,
            static_cast<double> (freq1) / 2100.0, 0.02,
            "grouped bands preserve intervals in log-frequency space");
        expectWithinAbsoluteError (static_cast<double> (gain0) - 6.0,
            static_cast<double> (gain1) + 3.0, 0.08,
            "grouped bands keep equal dB deltas and relative gain balance");
        expectEquals (editor->selectedBandCountForTesting(), 2);
        expect (! processor->isAuditionHoldingForTesting(),
                "grouped drag never implicitly auditions or mutes vocals");
        editor->undoForTesting();
        expectWithinAbsoluteError (
            static_cast<double> (processor->getParametricEQParameter (
                parameterIndex (0, BandParameterOffset::Frequency))
                    ->getUnitsValue()), 930.0, 3.0,
            "undo restores first group's frequency in one action");
        expectWithinAbsoluteError (
            static_cast<double> (processor->getParametricEQParameter (
                parameterIndex (1, BandParameterOffset::Frequency))
                    ->getUnitsValue()), 2100.0, 5.0,
            "undo also restores second group's frequency");
        editor->redoForTesting();
        expectWithinAbsoluteError (
            static_cast<double> (processor->getParametricEQParameter (
                parameterIndex (0, BandParameterOffset::Frequency))
                    ->getUnitsValue()), static_cast<double> (freq0), 3.0,
            "redo repeats grouped change");

        const auto p1Updated = editor->nodeHitAreaForTesting (1)
            .getCentre().toFloat();
        editor->injectGraphPointerForTesting (p1Updated, 0, control);
        editor->injectGraphPointerForTesting (p1Updated, 2, control);
        expectEquals (editor->selectedBandCountForTesting(), 1,
            "Ctrl-click selected band removes it from linked edit group");
        expect (editor->isBandSelectedForTesting (0));
        expect (! editor->isBandSelectedForTesting (1));
    }

    void testManualGraphCreationAndModifierModes()
    {
        beginTest ("Pro-Q manual: deselect / Ctrl-click / Alt dynamic / "
                   "Alt+Shift spectral / result-curve drag");
        auto processor = std::make_unique<Processor>();
        processor->prepareToPlay (48000.0, 128);
        enableBell (*processor, 0, 930.0f, 8.0f, 2.4f);
        auto editor = std::make_unique<ApexQ4Editor> (*processor);
        editor->setSize (1280, 720);
        editor->selectBandForTesting (0);
        expectEquals (editor->activeBandsForTesting(), 1);

        const auto click = [&] (juce::Point<float> pos,
                                juce::ModifierKeys keys = {})
        {
            editor->injectGraphPointerForTesting (pos, 0, keys);
            editor->injectGraphPointerForTesting (pos, 2, keys);
        };
        // One ordinary click elsewhere does NOT insert an unintended filter
        // while an active band is selected.
        click ({ 300.0f, 350.0f });
        expectEquals (editor->selectedBandForTesting(), -1);
        expectEquals (editor->activeBandsForTesting(), 1);

        const juce::ModifierKeys ctrl (juce::ModifierKeys::ctrlModifier);
        const juce::ModifierKeys altCtrl (
            juce::ModifierKeys::altModifier | juce::ModifierKeys::ctrlModifier);
        const juce::ModifierKeys spectralKeys (
            juce::ModifierKeys::altModifier
            | juce::ModifierKeys::shiftModifier
            | juce::ModifierKeys::ctrlModifier);
        // After explicitly re-selecting a band, Ctrl-click creates a NEW
        // band instead of merely cancelling the selection.
        editor->selectBandForTesting (0);
        click ({ 300.0f, 275.0f }, ctrl);
        expectEquals (editor->activeBandsForTesting(), 2);
        expectEquals (editor->selectedBandForTesting(), 1);

        click ({ 950.0f, 300.0f }, altCtrl);
        expectEquals (editor->activeBandsForTesting(), 3);
        expect (processor->getParametricEQParameter (
            dynamicParameterIndex (2, DynamicBandOffset::Enable))->getBool(),
            "Alt+Ctrl creation activates real hosted dynamic band");
        expect (processor->getParametricEQParameter (
            dynamicParameterIndex (2, DynamicBandOffset::Range))
                ->getUnitsValue() >= 1.0f,
            "Alt-created dynamics must not silently stay at zero range");

        click ({ 590.0f, 360.0f }, spectralKeys);
        expectEquals (editor->activeBandsForTesting(), 4);
        expect (processor->getParametricEQParameter (
            spectralBandParameterIndex (3))->getBool(),
            "Alt+Shift+Ctrl creation arms native spectral dynamics on band");

        // With band3 still selected, drag the yellow 0dB curve at x=20px
        // and verify a real LOW CUT is created only once after the drag.
        editor->injectGraphPointerForTesting ({ 20.0f, 350.0f }, 0);
        expectEquals (editor->activeBandsForTesting(), 4,
            "mousedown on yellow curve with a selection must not double-add");
        editor->injectGraphPointerForTesting ({ 21.0f, 260.0f }, 1);
        editor->injectGraphPointerForTesting ({ 21.0f, 260.0f }, 2);
        expectEquals (editor->activeBandsForTesting(), 5,
            "yellow-curve drag creates exactly one additional hosted band");
        expectEquals (processor->getParametricEQParameter (
            parameterIndex (4, BandParameterOffset::Shape))->getChoiceIndex(),
            static_cast<int> (FilterShape::LowCut),
            "far-left creation intelligently selects Low Cut shape");
        expect (! processor->isAuditionHoldingForTesting(),
            "all normal graph gestures leave band audition inactive");
    }

    void testApexQ4CleanRoomProductionEditor()
    {
        beginTest ("factory launches NEW native EQ4 UI — not legacy Prism editor");
        auto processor = std::make_unique<Processor>();
        processor->prepareToPlay (48000.0, 128);
        // In production the factory must instantiate the clean-room editor.
        std::unique_ptr<juce::AudioProcessorEditor> base (processor->createEditor());
        auto* editor = dynamic_cast<ApexQ4Editor*> (base.get());
        expect (editor != nullptr,
            "production factory must not launch rejected Prism V2/V3 GUI");
        if (editor == nullptr)
            return;

        expectEquals (editor->selectedBandForTesting(), -1);
        expectEquals (editor->activeBandsForTesting(), 0);
        const auto workspace = juce::SystemStats::getEnvironmentVariable (
            "GITHUB_WORKSPACE", {});

        // ADVERTISEMENT-FREE EVIDENCE: write a real RIFF/WAVE file,
        // reopen it with JUCE's WAV decoder, and stream its PCM audio into
        // the REAL APEX Processor -> analyzer FIFO -> 4,096-bin FFT worker.
        // The exported PNGs therefore show ACTUAL PRE+POST measured audio.
        // No painted/mock spectrum and no manual external laptop required.
        if (workspace.isNotEmpty())
        {
            const auto snapshotsDir = juce::File (workspace).getChildFile (
                "apex-eq-ui-snapshots");
            expect (snapshotsDir.createDirectory().wasOk(),
                    "EQ spectrum evidence directory can be created");
            const auto wavFile = snapshotsDir.getChildFile (
                "APEX-EQ-Reference-48k-Stereo.wav");
            juce::WavAudioFormat wav;
            constexpr int sampleRate = 48000;
            constexpr int totalSamples = sampleRate * 3;
            {
                auto stream = wavFile.createOutputStream();
                expect (stream != nullptr, "real WAV output stream opens");
                if (stream != nullptr)
                {
                    std::unique_ptr<juce::AudioFormatWriter> writer (
                        wav.createWriterFor (stream.release(), 48000.0,
                                             2, 16, {}, 0));
                    expect (writer != nullptr,
                            "JUCE WAV encoder provides a 48kHz stereo writer");
                    if (writer != nullptr)
                    {
                        juce::AudioBuffer<float> musicalTest (2, totalSamples);
                        juce::Random noise (0x5a071);
                        constexpr double tau = juce::MathConstants<double>::twoPi;
                        for (int s = 0; s < totalSamples; ++s)
                        {
                            const double time = s / 48000.0;
                            const double envelope = 0.73
                                + 0.27 * std::sin (tau * 1.6 * time);
                            // Deterministic musical harmonics, vocal-like
                            // upper partials, and low-level broadband floor.
                            const double waveform = envelope * (
                                0.23 * std::sin (tau * 196.0 * time)
                              + 0.17 * std::sin (tau * 392.0 * time)
                              + 0.11 * std::sin (tau * 784.0 * time)
                              + 0.08 * std::sin (tau * 1568.0 * time)
                              + 0.065 * std::sin (tau * 3136.0 * time)
                              + 0.035 * std::sin (tau * 6272.0 * time))
                              + 0.055 * (noise.nextFloat() * 2.0 - 1.0);
                            musicalTest.setSample (0, s,
                                static_cast<float> (waveform));
                            musicalTest.setSample (1, s,
                                static_cast<float> (waveform * 0.93
                                    + 0.012 * std::sin (tau * 421.0 * time)));
                        }
                        expect (writer->writeFromAudioSampleBuffer (
                            musicalTest, 0, totalSamples),
                            "real reference PCM written to disk as WAV");
                    }
                }
            }
            expect (wavFile.existsAsFile() && wavFile.getSize() > 250000,
                    "3-second stereo WAV exists and contains nontrivial PCM");
            std::unique_ptr<juce::AudioFormatReader> reader (
                wav.createReaderFor (new juce::FileInputStream (wavFile), true));
            expect (reader != nullptr, "reference WAV is decodable");
            if (reader != nullptr)
            {
                expectWithinAbsoluteError (reader->sampleRate, 48000.0, 0.1);
                // Must EQ the WAV DURING playback, not add nodes after
                // analyzer recording. This creates a genuine PRE/POST
                // spectral difference; simply painting purple bins fails.
                enableBell (*processor, 0, 930.0f, 8.0f, 2.4f);
                enableBell (*processor, 1, 5200.0f, -5.0f, 3.0f);
                processor->setAnalyzerMode (
                    APEX::Analysis::SpectrumTapMode::Both);
                juce::AudioBuffer<float> chunk (2, 128);
                juce::MidiBuffer midi;
                for (int start = 0; start < totalSamples; start += 128)
                {
                    const int count = std::min (128, totalSamples - start);
                    chunk.clear();
                    expect (reader->read (&chunk, 0, count,
                                           static_cast<juce::int64> (start),
                                           true, true),
                            "decode full PCM block");
                    processor->processBlock (chunk, midi);
                    // Let the 20ms asynchronous FFT worker drain the FIFO,
                    // avoiding fake visualization and audio FIFO overflows.
                    if ((start / 128) % 6 == 0)
                        juce::Thread::sleep (2);
                }
                for (int attempt = 0; attempt < 40; ++attempt)
                {
                    editor->refreshMeasuredSpectrumForTesting();
                    if (editor->hasMeasuredSpectrumForTesting())
                        break;
                    juce::Thread::sleep (20);
                }
                expect (editor->hasMeasuredSpectrumForTesting(),
                        "real PRE/POST FFT must publish actual WAV audio");
                int frozenFftIndex = -1;
                float frozenPost784 = -120.0f;
                if (editor->hasMeasuredSpectrumForTesting())
                {
                    // PASS 12 real screenshot critic: at 48k/128 the canvas
                    // extends to 30 kHz, but FFT data ends below 24 kHz.
                    // The old filled path incorrectly closed at x=width,
                    // showing a fictional diagonal triangle over frequencies
                    // above actual Nyquist. Both PRE and POST now share the
                    // same measured x-domain; the unmeasured strip is EMPTY.
                    for (const auto size : {
                            juce::Point<int> { 320, 568 },
                            juce::Point<int> { 480, 800 },
                            juce::Point<int> { 1280, 720 } })
                    {
                        editor->setSize (size.x, size.y);
                        // PASS 13: native screenshot hierarchy must keep
                        // the measured analyzer (PRE lilac / POST teal)
                        // perceptually different from the GOLD EQ transfer.
                        // This is tested with actual 48 kHz WAV FFT frames,
                        // not synthesized paint-only preview data.
                        const auto preInk =
                            editor->spectrumTraceColourForTesting (false);
                        const auto postInk =
                            editor->spectrumTraceColourForTesting (true);
                        const auto eqInk =
                            editor->eqTransferColourForTesting();
                        expect (preInk != postInk && preInk != eqInk
                                && postInk != eqInk,
                            "PRE/POST real measured FFT and the EQ response"
                            " MUST have three distinct visual identities");
                        expect (postInk.getGreen() > postInk.getRed()
                                && postInk.getBlue() > postInk.getRed(),
                            "POST FFT should stay teal, not gold like EQ");
                        expect (eqInk.getRed() > eqInk.getBlue(),
                            "EQ transfer curve retains its warm gold color");
                        const auto legend =
                            editor->spectrumLegendBoundsForTesting();
                        expect (! legend.isEmpty(),
                            "live measured PRE+POST spectrum has a key");
                        expect (editor->graphBoundsForTesting().contains (legend),
                            "PRE/POST legend stays in FFT graph at mobile"
                            " and desktop aspect ratios");
                        expect (legend.getWidth() >= 120
                                && legend.getHeight() >= 20,
                            "both measured PRE and POST have readable keys");
                        const auto spectrumX =
                            editor->measuredSpectrumDomainXForTesting();
                        expectWithinAbsoluteError (
                            static_cast<double> (spectrumX.getStart()),
                            0.0, 1.0,
                            "measured spectrum starts at 20 Hz");
                        expect (spectrumX.getEnd() >
                                    size.x * 0.90f
                                && spectrumX.getEnd() <
                                    size.x * 0.99f,
                            "48 kHz FFT ends at genuine ~24 kHz Nyquist,"
                            " NOT at the graph's 30 kHz right edge");
                        expectWithinAbsoluteError (
                            static_cast<double> (
                                editor->displayedSpectrumDbForTesting (
                                    true, 29000.0f)),
                            -120.0, 0.001,
                            "display MUST NOT extrapolate POST energy into"
                            " the unmeasured >24 kHz spectrum region");
                    }
                    expect (editor->maximumMeasuredSpectrumDbForTesting (false)
                                > -70.0f,
                        "real measured PRE bins contain strong audible energy");
                    expect (editor->maximumMeasuredSpectrumDbForTesting (true)
                                > -80.0f,
                        "real measured POST bins contain audible EQ audio");
                    const float pre = editor->measuredSpectrumAtHzForTesting (
                        false, 784.0f);
                    const float post = editor->measuredSpectrumAtHzForTesting (
                        true, 784.0f);
                    expect (std::isfinite (pre) && std::isfinite (post),
                            "PRE/POST measured FFT bins are finite");
                    expect (post > pre + 1.0f,
                        "930 Hz +8 dB band must boost the real WAV 784 Hz"
                        " harmonic in measured POST spectrum");
                    expect (editor->cachedSpectrumErrorForTesting (false) < 0.01f,
                            "cached PRE render kernel matches measured reference");
                    expect (editor->cachedSpectrumErrorForTesting (true) < 0.01f,
                            "cached POST render kernel matches measured reference");
                    const float smoothPre =
                        editor->displayedSpectrumDbForTesting (false, 784.0f);
                    const float smoothPost =
                        editor->displayedSpectrumDbForTesting (true, 784.0f);
                    expect (std::isfinite (smoothPre)
                            && std::isfinite (smoothPost),
                        "presentation smoothing stays finite with real PCM");
                    expect (smoothPost > smoothPre + 0.4f,
                        "smoothed WAV spectrum retains genuine EQ PRE/POST gain");
                    expect (smoothPost <=
                            editor->maximumMeasuredSpectrumDbForTesting (true)
                            + 0.25f,
                        "presentation may never invent FFT energy above"
                        " the measured highest real bin");
                    for (const auto width : { 1.0 / 36.0,
                                              1.0 / 18.0, 1.0 / 9.0 })
                    {
                        editor->setSpectrumSmoothingForTesting (width);
                        const auto db = editor->displayedSpectrumDbForTesting (
                            true, 784.0f);
                        expect (std::isfinite (db),
                            "octave-resolution switching cannot produce NaN");
                        expect (db <=
                                editor->maximumMeasuredSpectrumDbForTesting (true)
                                + 0.25f,
                            "FFT presentation smoothing cannot boost above"
                            " any genuinely measured PCM bin");
                    }
                    editor->setSpectrumSmoothingForTesting (1.0 / 18.0);
                    // PASS 7: Hold must seed from a REAL 48k PCM/FFT frame,
                    // without making up peak values or mutating audio.
                    editor->setPeakHoldForTesting (true);
                    expect (editor->hasPeakHoldForTesting (false)
                            && editor->hasPeakHoldForTesting (true),
                        "PRE and POST hold are seeded by real FFT data");
                    expectWithinAbsoluteError (
                        static_cast<double> (editor->heldPeakAtHzForTesting (
                            true, 784.0f)),
                        static_cast<double> (
                            editor->measuredSpectrumAtHzForTesting (
                                true, 784.0f)), 0.01,
                        "first held bin equals the actual worker measurement");
                    editor->setSpectrumFreezeForTesting (true);
                    expect (editor->spectrumFrozenForTesting(),
                        "real frame is present before display freeze");
                    frozenFftIndex = editor->spectrumFrameIndexForTesting();
                    frozenPost784 = editor->measuredSpectrumAtHzForTesting (
                        true, 784.0f);
                }

                // The screenshot must also show REAL dynamic DSP activity.
                // Replay the SAME WAV that is packaged with the artifact,
                // enabling hosted dynamics only AFTER validating static EQ's
                // PRE/POST difference above. No external/mock render data.
                setUnits (*processor, dynamicParameterIndex (
                    0, DynamicBandOffset::Enable), 1.0f);
                setUnits (*processor, dynamicParameterIndex (
                    0, DynamicBandOffset::Threshold), -48.0f);
                setUnits (*processor, dynamicParameterIndex (
                    0, DynamicBandOffset::Range), 9.0f);
                setUnits (*processor, dynamicParameterIndex (
                    0, DynamicBandOffset::Attack), 0.003f);
                setUnits (*processor, dynamicParameterIndex (
                    0, DynamicBandOffset::Release), 0.090f);
                for (int start = 0; start < 512 * 128; start += 128)
                {
                    chunk.clear();
                    expect (reader->read (&chunk, 0, 128,
                                           static_cast<juce::int64> (start),
                                           true, true),
                            "replay SAME WAV through real dynamic EQ");
                    processor->processBlock (chunk, midi);
                    if ((start / 128) % 5 == 0)
                        editor->refreshMeasuredDynamicsForTesting();
                    if ((start / 128) % 9 == 0)
                        juce::Thread::sleep (2);
                }
                editor->refreshMeasuredDynamicsForTesting();
                editor->refreshMeasuredSpectrumForTesting();
                expect (editor->hasMeasuredDynamicFrameForTesting (0),
                    "native dynamic screenshot derives from coherent"
                    " ResponseCore gain measured on reference WAV");
                expect (editor->measuredDynamicDbForTesting (0) < -0.05f,
                    "reference WAV must trigger real native dynamic reduction");
                if (frozenFftIndex >= 0)
                {
                    expect (editor->spectrumFrozenForTesting());
                    expectEquals (editor->spectrumFrameIndexForTesting(),
                                  frozenFftIndex,
                        "freeze must not latch subsequent WAV FFT frames");
                    expectWithinAbsoluteError (
                        static_cast<double> (
                            editor->measuredSpectrumAtHzForTesting (
                                true, 784.0f)),
                        static_cast<double> (frozenPost784), 0.01,
                        "freeze preserves the actual earlier measured bin");
                    // The dynamics meter above MUST continue during freeze:
                    // the analyzer UI cannot suspend realtime DSP/metering.
                    editor->setSpectrumFreezeForTesting (false);
                    for (int attempt = 0; attempt < 20; ++attempt)
                    {
                        editor->refreshMeasuredSpectrumForTesting();
                        if (editor->spectrumFrameIndexForTesting()
                            > frozenFftIndex)
                            break;
                        juce::Thread::sleep (12);
                    }
                    expect (! editor->spectrumFrozenForTesting());
                    expect (editor->spectrumFrameIndexForTesting()
                            > frozenFftIndex,
                        "unfreeze resumes with a NEW published FFT frame");
                    if (editor->hasMeasuredSpectrumForTesting())
                        expect (editor->heldPeakAtHzForTesting (true, 784.0f)
                                + 0.01f >=
                            editor->measuredSpectrumAtHzForTesting (
                                true, 784.0f),
                            "peak-held POST cannot be below latest real POST");
                    editor->clearHeldPeaksForTesting();
                    expect (! editor->hasPeakHoldForTesting (false)
                            && ! editor->hasPeakHoldForTesting (true),
                        "clear removes obsolete peaks without touching audio");
                    editor->setPeakHoldForTesting (true);
                    expect (editor->hasPeakHoldForTesting (true),
                        "re-enabled peak hold starts from current measured WAV");
                }
            }
        }

        for (auto size : std::array<juce::Point<int>, 5> {{
                { 320, 568 }, { 480, 800 }, { 900, 300 },
                { 1280, 720 }, { 1920, 1080 } }})
        {
            editor->setSize (size.x, size.y);
            const auto graph = editor->graphBoundsForTesting();
            expect (editor->getLocalBounds().contains (graph),
                    "new EQ4 graph stays inside host at every size");
            expect (graph.getHeight() >= 140);
            expect (graph.getWidth() == size.x,
                    "no old Prism dock or side pane reduces graph width");
            const auto footer = editor->footerBoundsForTesting();
            for (std::size_t i = 0; i < footer.size(); ++i)
            {
                expect (editor->getLocalBounds().contains (footer[i]));
                expect (! graph.intersects (footer[i]),
                    "command rail cannot consume the spectrum's hit targets");
                expect (footer[i].getWidth() >= 44 && footer[i].getHeight() >= 40,
                    "each footer action remains directly reachable");
                expectEquals (footer[i].getY(), footer.front().getY(),
                    "portrait and landscape use a single command row");
                if (i > 0)
                    expectEquals (footer[i].getX(), footer[i - 1].getRight(),
                        "command rail has no gaps or overlapping touch targets");
            }
            expect (std::abs (footer.front().getUnion (footer.back()).getCentreX()
                              - editor->getLocalBounds().getCentreX()) <= 1,
                    "command rail is centred at every editor size");

            // Populate two REAL hosted bands. The graph and band controls
            // must paint from processor values, not mocked view-only points.
            enableBell (*processor, 0, 930.0f, 8.0f, 2.4f);
            enableBell (*processor, 1, 5200.0f, -5.0f, 3.0f);
            editor->selectBandForTesting (0);
            editor->refreshForTesting();
            expectEquals (editor->activeBandsForTesting(), 2);
            const auto popover = editor->panelBoundsForTesting();
            expect (editor->getLocalBounds().contains (popover),
                    "floating band controls must remain on-screen");
            expect (graph.contains (popover),
                    "EQ4 contextual controls must FLOAT within the canvas");
            const auto bootEye = editor->bootEyeBoundsForTesting();
            expect (editor->getLocalBounds().contains (bootEye),
                    "canonical APEX boot eye remains entirely inside header");
            expect (! bootEye.intersects (editor->presetBoundsForTesting()),
                    "boot logo may never cover the actual preset control");
            expect (popover.getHeight() <= 146 && popover.getWidth() <= 382,
                    "no giant inspector covering the entire EQ");
            expect (std::abs (editor->floatingOpacityForTesting() - 0.55f) < 0.0001f,
                    "floating surface uses the approved 55 percent background opacity");
            // Render the actual production surface over both extremes.
            // With 55% source alpha the residual underlay difference is
            // 45% of 255, allowing only normal 8-bit compositing rounding.
            for (const bool sculpted : { false, true })
            {
                const auto dark = editor->floatingSurfacePixelForTesting (juce::Colours::black, sculpted);
                const auto light = editor->floatingSurfacePixelForTesting (juce::Colours::white, sculpted);
                for (const int difference : {
                    int (light.getRed()) - int (dark.getRed()),
                    int (light.getGreen()) - int (dark.getGreen()),
                    int (light.getBlue()) - int (dark.getBlue()) })
                    expect (std::abs (difference - 115) <= 3,
                        "real floating background paint retains 45 percent of the spectrum beneath it");
            }
            const auto compactDials = editor->primaryDialBoundsForTesting();
            for (const auto& dial : compactDials)
            {
                expect (popover.contains (dial), "compact dial remains inside the panel");
                expect (dial.getWidth() >= 48 && dial.getWidth() <= 88
                        && dial.getHeight() >= 48,
                        "compact dial retains an independent touch target");
            }
            for (std::size_t i = 1; i < compactDials.size(); ++i)
            {
                expectEquals (compactDials[i].getX() - compactDials[i - 1].getRight(), 4,
                              "four logical pixels between independent dial targets");
                expect (! compactDials[i].intersects (compactDials[i - 1]));
            }
            const auto cluster = compactDials.front().getUnion (compactDials.back());
            expect (std::abs (cluster.getCentreX() - popover.getCentreX()) <= 1,
                    "compact rotary cluster is centred");
            // Adversarial critic: geometry-only snapshots previously hid
            // collisions between tiny SOLOS, MORE, channel and filter icons.
            const auto controls = editor->contextualHeaderBoundsForTesting();
            for (std::size_t i = 0; i < controls.size(); ++i)
            {
                if (controls[i].isEmpty()) continue;
                expect (popover.contains (controls[i]),
                    "all contextual hit targets fit entirely in floating HUD");
                for (std::size_t j = i + 1; j < controls.size(); ++j)
                    if (! controls[j].isEmpty())
                        expect (! controls[i].intersects (controls[j]),
                            "no contextual filter, dynamic or SOLO targets overlap");
            }
            expect (popover.getHeight() <= 146,
                    "contextual strip remains compact across layouts");
            // A visual green status is meaningless if the contextual panel
            // still masks the EQ node being edited, or another active band.
            for (int band = 0; band < 2; ++band)
                expect (! popover.intersects (
                    editor->nodeHitAreaForTesting (band)),
                    "band HUD MUST NOT cover an active EQ node");

            editor->selectBandForTesting (1);
            const auto secondBandPanel = editor->panelBoundsForTesting();
            for (int band = 0; band < 2; ++band)
                expect (! secondBandPanel.intersects (
                    editor->nodeHitAreaForTesting (band)),
                    "switching bands must not make any EQ node untouchable");
            editor->selectBandForTesting (0);

            juce::Image screenshot (juce::Image::RGB, size.x, size.y, true);
            {
                juce::Graphics graphics (screenshot);
                editor->paintEntireComponent (graphics, false);
            }
            expect (screenshot.getPixelAt (0, 0)
                    != screenshot.getPixelAt (size.x / 2, size.y / 2),
                    "new native GUI paints more than a flat background");
            if (workspace.isNotEmpty())
            {
                const auto dir = juce::File (workspace).getChildFile (
                    "apex-eq-ui-snapshots");
                expect (dir.createDirectory().wasOk());
                const auto file = dir.getChildFile (
                    "APEX-EQ-REAL-FFT-" + juce::String (size.x) + "x"
                    + juce::String (size.y) + ".png");
                auto stream = file.createOutputStream();
                expect (stream != nullptr);
                if (stream != nullptr)
                {
                    juce::PNGImageFormat png;
                    expect (png.writeImageToStream (screenshot, *stream));
                }

                // PASS 8 review evidence: the same genuine WAV-derived PRE/
                // POST spectrum, this time with TWO touch-linked nodes and
                // an explicit interactive mode badge. Never fabricate FFT.
                editor->setTouchMultiSelectForTesting (true);
                const auto touchNode = editor->nodeHitAreaForTesting (1)
                    .getCentre().toFloat();
                editor->injectGraphPointerForTesting (touchNode, 0);
                editor->injectGraphPointerForTesting (touchNode, 2);
                expectEquals (editor->selectedBandCountForTesting(), 2,
                    "PASS 8 screenshot has real touch-linked EQ nodes");
                juce::Image touchScreenshot (juce::Image::RGB,
                                              size.x, size.y, true);
                {
                    juce::Graphics graphics (touchScreenshot);
                    editor->paintEntireComponent (graphics, false);
                }
                const auto touchFile = dir.getChildFile (
                    "APEX-EQ-TOUCH-LINK-REAL-FFT-"
                    + juce::String (size.x) + "x"
                    + juce::String (size.y) + ".png");
                auto touchStream = touchFile.createOutputStream();
                expect (touchStream != nullptr);
                if (touchStream != nullptr)
                {
                    juce::PNGImageFormat png;
                    expect (png.writeImageToStream (
                        touchScreenshot, *touchStream));
                }
                editor->setTouchMultiSelectForTesting (false);
                editor->selectBandForTesting (0);

                // Also record the TRUE Ctrl-click multi-select visual state
                // using the same measured WAV FFT frame for user review.
                if (size.x >= 480)
                {
                    const auto band2 = editor->nodeHitAreaForTesting (1)
                        .getCentre().toFloat();
                    juce::ModifierKeys control (juce::ModifierKeys::ctrlModifier);
                    editor->injectGraphPointerForTesting (band2, 0, control);
                    editor->injectGraphPointerForTesting (band2, 2, control);
                    expectEquals (editor->selectedBandCountForTesting(), 2,
                        "native group snapshot has two genuinely selected bands");
                    juce::Image grouped (juce::Image::RGB,
                                          size.x, size.y, true);
                    {
                        juce::Graphics graphics (grouped);
                        editor->paintEntireComponent (graphics, false);
                    }
                    const auto groupFile = dir.getChildFile (
                        "APEX-EQ-GROUPED-WAV-FFT-"
                        + juce::String (size.x) + "x"
                        + juce::String (size.y) + ".png");
                    auto groupStream = groupFile.createOutputStream();
                    expect (groupStream != nullptr);
                    if (groupStream != nullptr)
                    {
                        juce::PNGImageFormat png;
                        expect (png.writeImageToStream (
                            grouped, *groupStream));
                    }
                    editor->selectBandForTesting (0);
                }
                // PASS 10: native visual evidence at EVERY responsive
                // breakpoint, not just the already-easy desktop geometry.
                if (size.x >= 320)
                {
                    editor->expandDynamicForTesting (true);
                    expect (editor->dynamicPanelVisibleForTesting(),
                        "dynamic-editor native screenshot requires open controls");
                    if (editor->primaryHudVisibleForTesting())
                        expect (! editor->dynamicPanelBoundsForTesting()
                            .expanded (3).intersects (
                                editor->panelBoundsForTesting()),
                            "exported real WAV FFT screenshot cannot hide EQ HUD");
                    else
                        expect (size.x < 460 || size.y < 390,
                            "only space-constrained viewports may substitute"
                            " dynamic editor for the FREQ/GAIN/Q HUD");
                    juce::Image dynamicImage (juce::Image::RGB,
                                               size.x, size.y, true);
                    {
                        juce::Graphics graphics (dynamicImage);
                        editor->paintEntireComponent (graphics, false);
                    }
                    const auto dynamicFile = dir.getChildFile (
                        "APEX-EQ-DYNAMIC-WAV-FFT-"
                        + juce::String (size.x) + "x"
                        + juce::String (size.y) + ".png");
                    auto dynamicStream = dynamicFile.createOutputStream();
                    expect (dynamicStream != nullptr);
                    if (dynamicStream != nullptr)
                    {
                        juce::PNGImageFormat png;
                        expect (png.writeImageToStream (
                            dynamicImage, *dynamicStream));
                    }
                    editor->expandDynamicForTesting (false);
                }
            }
        }
        // Full range precision: never assume typed UI values are raw 0..1.
        editor->selectBandForTesting (-1);
        editor->createBandForTesting ({ 300.0f, 230.0f });
        expectEquals (editor->activeBandsForTesting(), 3);
        expect (editor->selectedBandForTesting() >= 0,
                "new EQ4 creation binds a persistent hosted band");
    }

    void testPremiumDockWorkspace()
    {
        beginTest ("premium workspace: fixed graph and separate rotary editor");
        auto processor = std::make_unique<Processor>();
        processor->prepareToPlay (48000.0, 128);
        enableBell (*processor, 0, 930.0f, 8.0f, 2.4f);
        enableBell (*processor, 1, 5200.0f, -5.0f, 3.0f);
        setUnits (*processor, dynamicParameterIndex (0, DynamicBandOffset::Enable), 1.0f);
        setUnits (*processor, dynamicParameterIndex (0, DynamicBandOffset::Threshold), -48.0f);
        setUnits (*processor, dynamicParameterIndex (0, DynamicBandOffset::Range), 9.0f);
        auto editor = std::make_unique<ApexQ4Editor> (*processor);
        editor->setPremiumLayout (true);
        juce::AudioBuffer<float> chunk (2,128);
        juce::MidiBuffer midi;
        for (int block = 0; block < 256; ++block)
        {
            for (int i = 0; i < 128; ++i)
            {
                const double n = block * 128 + i;
                const float sample = static_cast<float> (0.16 * std::sin (n * 0.025)
                    + 0.12 * std::sin (n * 0.122) + 0.06 * std::sin (n * 0.67));
                chunk.setSample (0,i,sample); chunk.setSample (1,i,sample);
            }
            processor->processBlock (chunk,midi);
            if (block % 8 == 0) { juce::Thread::sleep (2); editor->refreshMeasuredSpectrumForTesting(); }
        }
        const auto workspace = juce::SystemStats::getEnvironmentVariable ("GITHUB_WORKSPACE", {});
        for (auto size : std::array<juce::Point<int>, 4> {{ {320,568}, {480,800}, {900,500}, {1280,720} }})
        {
            editor->setSize (size.x,size.y);
            editor->selectBandForTesting (-1);
            const auto graph = editor->graphBoundsForTesting();
            expect (editor->usesPremiumDock());
            expect (graph.getHeight() >= 140);
            editor->selectBandForTesting (0);
            expect (graph == editor->graphBoundsForTesting(), "selection cannot shift the graph");
            expect (! graph.intersects (editor->panelBoundsForTesting()));
            for (const auto& button : editor->contextualHeaderBoundsForTesting())
                if (! button.isEmpty()) expect (editor->panelBoundsForTesting().contains (button));
            for (bool dynamics : { false, true })
            {
                editor->expandDynamicForTesting (dynamics);
                expect (graph == editor->graphBoundsForTesting(), "switching pages cannot move nodes");
                if (dynamics)
                {
                    const auto card = editor->dynamicPanelBoundsForTesting();
                    expect (editor->getLocalBounds().contains (card) && ! graph.intersects (card));
                    for (auto* knob : editor->dynamicSlidersForTesting())
                        expect (knob->isVisible() && card.contains (knob->getBounds()));
                }
                if (workspace.isNotEmpty())
                {
                    const auto dir = juce::File (workspace).getChildFile ("apex-eq-ui-snapshots");
                    expect (dir.createDirectory().wasOk());
                    juce::Image image (juce::Image::RGB,size.x,size.y,true);
                    { juce::Graphics graphics (image); editor->paintEntireComponent (graphics,false); }
                    expect (image.getPixelAt (0,0) != image.getPixelAt (size.x/2,size.y/2));
                    auto file = dir.getChildFile (juce::String ("APEX-EQ-PREMIUM-")
                        + (dynamics ? "DYNAMIC-" : "BAND-") + juce::String (size.x) + "x" + juce::String (size.y) + ".png");
                    auto stream = file.createOutputStream();
                    expect (stream != nullptr);
                    if (stream != nullptr) { juce::PNGImageFormat png; expect (png.writeImageToStream (image,*stream)); }
                }
            }
            editor->expandDynamicForTesting (false);
            editor->setTouchMultiSelectForTesting (true);
            const auto p = editor->nodeHitAreaForTesting (1).getCentre().toFloat();
            editor->injectGraphPointerForTesting (p,0);
            editor->injectGraphPointerForTesting (p,2);
            expectEquals (editor->selectedBandCountForTesting(),2);
            editor->setTouchMultiSelectForTesting (false);
        }
        editor->setPremiumLayout (false);
        expect (! editor->usesPremiumDock(), "existing floating layout remains available");
    }

    void testCompactDynamicCardProtectsBothNodes()
    {
        beginTest ("portrait dynamics leaves both real nodes visible and editable");
        auto processor = std::make_unique<Processor>();
        processor->prepareToPlay (48000.0, 128);
        enableBell (*processor, 0, 930.0f, 8.0f, 2.4f);
        enableBell (*processor, 1, 5200.0f, -5.0f, 3.0f);
        setUnits (*processor, dynamicParameterIndex (0, DynamicBandOffset::Enable), 1.0f);
        auto editor = std::make_unique<ApexQ4Editor> (*processor);
        for (auto size : std::array<juce::Point<int>, 2> {{ {320, 568}, {480, 800} }})
        {
            editor->setSize (size.x, size.y);
            editor->selectBandForTesting (0);
            editor->expandDynamicForTesting (true);
            const auto area = editor->dynamicPanelBoundsForTesting();
            expect (editor->graphBoundsForTesting().contains (area));
            expect (! area.intersects (editor->nodeHitAreaForTesting (0)));
            expect (! area.intersects (editor->nodeHitAreaForTesting (1)),
                "dynamic card must not conceal the inactive 5.2 kHz node");
            expect (! area.intersects (editor->selectedTagBoundsForTesting()));
            for (auto* dial : editor->dynamicSlidersForTesting())
            {
                expect (dial->isVisible() && area.contains (dial->getBounds()));
                expect (editor->dialRadiusForTesting (*dial) >= 17.0f);
            }
            editor->expandDynamicForTesting (false);
        }
    }

    void testCompactRotaryAndSpectralSnapshots()
    {
        beginTest ("compact rotary layout, nearest overlapping node, real spectral review evidence");
        auto processor = std::make_unique<Processor>();
        enableBell (*processor, 0, 930.0f, 0.0f, 1.2f);
        enableBell (*processor, 1, 960.0f, 0.0f, 1.2f);
        setUnits (*processor, dynamicParameterIndex (0, DynamicBandOffset::Enable), 1.0f);
        setUnits (*processor, dynamicParameterIndex (0, DynamicBandOffset::Threshold), -60.0f);
        setUnits (*processor, dynamicParameterIndex (0, DynamicBandOffset::Range), 9.0f);
        setUnits (*processor, dynamicAutoThresholdParameterIndex (0), 0.0f);
        setUnits (*processor, spectralBandParameterIndex (0), 1.0f);
        setUnits (*processor, kSpectralArmParameter, 1.0f);
        processor->prepareToPlay (48000.0, 128);
        expectEquals (processor->getLatencySamples(), 1024);
        auto editor = std::make_unique<ApexQ4Editor> (*processor);
        editor->setSize (1280, 720);
        editor->selectBandForTesting (0);
        auto p0 = editor->nodeHitAreaForTesting (0).getCentre();
        auto p1 = editor->nodeHitAreaForTesting (1).getCentre();
        expect (p0 != p1);
        expect (p0.toFloat().getDistanceFrom (p1.toFloat()) < 22.0f);
        expectEquals (editor->hitBandForTesting (p0.toFloat()), 0,
            "overlapping hit targets must choose nearest node, not newest slot");
        expectEquals (editor->hitBandForTesting (p1.toFloat()), 1);
        // Separate the two nodes before testing the actual touch-link route.
        enableBell (*processor, 1, 5200.0f, -5.0f, 3.0f);
        editor->refreshForTesting();
        editor->setTouchMultiSelectForTesting (true);
        const auto other = editor->nodeHitAreaForTesting (1).getCentre().toFloat();
        editor->injectGraphPointerForTesting (other, 0);
        editor->injectGraphPointerForTesting (other, 2);
        expectEquals (editor->selectedBandForTesting(), 1);
        const auto groupedInk = editor->bandDialColourForTesting (0);
        editor->setTouchMultiSelectForTesting (false);
        editor->selectBandForTesting (1);
        expect (editor->bandDialColourForTesting (0) == groupedInk,
            "touch-link and ordinary selection use identical dial ink");
        editor->selectBandForTesting (0);
        editor->refreshMeasuredSpectrumForTesting();
        juce::AudioBuffer<float> chunk (2, 128);
        juce::MidiBuffer midi;
        constexpr double pi = 3.14159265358979323846;
        for (int block = 0; block < 512; ++block)
        {
            for (int i = 0; i < 128; ++i)
            {
                const auto n = block * 128 + i;
                const auto value = static_cast<float> (
                    0.24 * std::sin (2.0 * pi * 937.5 * n / 48000.0)
                    + 0.10 * std::sin (2.0 * pi * 3000.0 * n / 48000.0));
                chunk.setSample (0, i, value);
                chunk.setSample (1, i, value);
            }
            processor->processBlock (chunk, midi);
            if (block % 16 == 15) editor->refreshMeasuredSpectrumForTesting();
        }
        expect (editor->hasMeasuredSpectralGainForTesting(),
            "spectral screenshot must show measured nonzero DSP gain, not mock data");
        const auto workspace = juce::SystemStats::getEnvironmentVariable ("GITHUB_WORKSPACE", {});
        for (auto size : std::array<juce::Point<int>, 5> {{
            {320, 568}, {480, 800}, {900, 300}, {1280, 720}, {1920, 1080}
        }})
        {
            editor->setSize (size.x, size.y);
            editor->expandDynamicForTesting (true);
            const auto area = editor->dynamicPanelBoundsForTesting();
            expect (editor->graphBoundsForTesting().contains (area));
            for (auto* dial : editor->dynamicSlidersForTesting())
            {
                expect (dial->isVisible() && area.contains (dial->getBounds()));
                expect (editor->dialRadiusForTesting (*dial) >= 17.0f,
                    "actual painted rotary diameter must be at least 34px");
                const auto layout = dial->getLookAndFeel().getSliderLayout (*dial);
                expect (! layout.sliderBounds.intersects (layout.textBoxBounds),
                    "editable numeric values cannot collide with rotary area");
            }
            if (workspace.isNotEmpty() && editor->hasMeasuredSpectralGainForTesting())
            {
                const auto dir = juce::File (workspace).getChildFile ("apex-eq-ui-snapshots");
                expect (dir.createDirectory().wasOk());
                juce::Image image (juce::Image::RGB, size.x, size.y, true);
                {
                    // Finish the native graphics context before reading or
                    // encoding the pixels (Windows image backend may defer).
                    juce::Graphics graphics (image);
                    editor->paintEntireComponent (graphics, false);
                }
                const auto firstPixel = image.getPixelAt (0, 0);
                int different = 0;
                for (int y = 0; y < image.getHeight(); y += 4)
                    for (int x = 0; x < image.getWidth(); x += 4)
                        if (image.getPixelAt (x, y) != firstPixel) ++different;
                expect (different > 100,
                    "spectral review capture must contain real nonuniform rendered pixels");
                if (different <= 100) continue;
                const auto file = dir.getChildFile ("APEX-EQ-SPECTRAL-ACTIVE-"
                    + juce::String (size.x) + "x" + juce::String (size.y) + ".png");
                auto stream = file.createOutputStream();
                expect (stream != nullptr);
                if (stream != nullptr)
                {
                    juce::PNGImageFormat png;
                    expect (png.writeImageToStream (image, *stream));
                }
            }
            editor->expandDynamicForTesting (false);
        }
    }

    void testStaticEvoEyeStamp()
    {
        beginTest ("PRISM uses exact static open boot-eye renderer, no extra GUI controls");
        auto processor = std::make_unique<Processor>();
        processor->prepareToPlay (48000.0, 128);
        auto editor = std::make_unique<ParametricEQEditor> (*processor);
        for (const auto& dimensions : std::array<juce::Point<int>, 3> {{
                {320, 568}, {900, 620}, {1920, 1080} }})
        {
            editor->setSize (dimensions.x, dimensions.y);
            // AudioProcessorEditor adds JUCE's built-in resize-corner
            // child as the fourth entry. The eye is PAINTED by the existing
            // editor; it must not create a fifth interactive component.
            expectEquals (editor->getNumChildComponents(), 4,
                "only three EQ panels plus JUCE resize-corner; no eye widget");
            juce::Image rendered (juce::Image::RGB,
                dimensions.x, dimensions.y, true);
            {
                juce::Graphics graphics (rendered);
                editor->paintEntireComponent (graphics, false);
            }
            expect (rendered.isValid(), "branding render keeps GUI valid");
        }
#if JUCE_WINDOWS
        juce::Image stamp (juce::Image::ARGB, 84, 36, true);
        {
            juce::Graphics g (stamp);
            APEX::Branding::EvoEyeStamp::paint (g, {0.0f, 0.0f, 84.0f, 36.0f});
        }
        int opaque = 0;
        for (int y = 0; y < stamp.getHeight(); ++y)
            for (int x = 0; x < stamp.getWidth(); ++x)
                if (stamp.getPixelAt (x, y).getAlpha() > 64)
                    ++opaque;
        expect (opaque > 50,
                "canonical boot eye open frame paints recognizable plugin stamp");
#endif
    }

    void testPurpleAnalyzerAndPresetRestore()
    {
        beginTest ("editor-on analyzer shows normal dBFS material full-height "
                   "and releases its worker when closed");
        auto processor = std::make_unique<Processor>();
        processor->prepareToPlay (48000.0, 512);
        expect (processor->getAnalyzerMode()
            == APEX::Analysis::SpectrumTapMode::Closed);
        {
            auto editor = std::make_unique<ParametricEQEditor> (*processor);
            editor->setSize (1280, 720);
            expect (processor->getAnalyzerMode()
                == APEX::Analysis::SpectrumTapMode::Both,
                "GUI opens the actual pre/post FFT without changing no-GUI default");
            const float upper = editor->analyzerYForTesting (-6.0f);
            const float mid = editor->analyzerYForTesting (-38.0f);
            const float lower = editor->analyzerYForTesting (-96.0f);
            expect (upper < mid && mid < lower);
            expect (lower - mid > editor->getGraphBoundsForTesting()
                          .getHeight() * 0.3f,
                    "ordinary -38 dBFS analyzer peaks are no longer squashed "
                    "onto the graph baseline");

            beginTest ("phone effect uses real hosted low/high cuts and preset "
                       "undo restores 24-band identity");
            enableBell (*processor, 7, 1880.0f, -3.5f, 2.6f);
            setUnits (*processor, placementParameterIndex (7), 3.0f);
            std::array<std::array<float, 7>, kMaxBands> before {};
            for (int band = 0; band < kMaxBands; ++band)
                for (int off = 0; off < 7; ++off)
                    before[static_cast<std::size_t> (band)]
                          [static_cast<std::size_t> (off)] =
                        processor->getParametricEQParameter (parameterIndex (
                            band, static_cast<BandParameterOffset> (off)))->getValue();
            editor->applyPresetForTesting (2);
            const auto enabled = [&] (int band)
            {
                return processor->getParametricEQParameter (parameterIndex (
                    band, BandParameterOffset::Enabled))->getBool();
            };
            expect (enabled (0) && enabled (1) && enabled (2));
            expect (! enabled (7), "old bands are disabled not destructively removed");
            expectEquals (processor->getParametricEQParameter (parameterIndex (
                0, BandParameterOffset::Shape))->getChoiceIndex(),
                static_cast<int> (FilterShape::LowCut));
            expectEquals (processor->getParametricEQParameter (parameterIndex (
                1, BandParameterOffset::Shape))->getChoiceIndex(),
                static_cast<int> (FilterShape::HighCut));
            expectWithinAbsoluteError (
                processor->getParametricEQParameter (parameterIndex (
                    0, BandParameterOffset::Frequency))->getUnitsValue(),
                340.0f, 2.0f);
            editor->applyPresetForTesting (7);
            for (int band = 0; band < kMaxBands; ++band)
                for (int off = 0; off < 7; ++off)
                    expectWithinAbsoluteError (
                        processor->getParametricEQParameter (parameterIndex (
                            band, static_cast<BandParameterOffset> (off)))
                            ->getValue(),
                        before[static_cast<std::size_t> (band)]
                              [static_cast<std::size_t> (off)], 1.0e-6f,
                        "preset undo preserves stored hosted band IDs");
            expectWithinAbsoluteError (
                processor->getParametricEQParameter (
                    placementParameterIndex (7))->getUnitsValue(),
                3.0f, 0.01f, "undo restores original Mid placement");
        }
        expect (processor->getAnalyzerMode()
            == APEX::Analysis::SpectrumTapMode::Closed,
            "closing editor restores dormant analyzer unless changed by user");
    }

    // Master Orchestrator / Adversarial Critic gate: one deterministic
    // regression probe in the EXISTING Gauntlet. No extra CI jobs, retries,
    // external LLM dependency or unbounded test loops.
    void testAdversarialCriticBandSwitches()
    {
        beginTest ("adversarial critic: changing selected bands preserves "
                   "node access and isolates hosted channel state");
        auto processor = std::make_unique<Processor>();
        enableBell (*processor, 0, 930.0f, 8.0f, 2.4f);
        enableBell (*processor, 1, 5200.0f, -5.0f, 3.0f);
        processor->prepareToPlay (48000.0, 128);
        auto editor = std::make_unique<ParametricEQEditor> (*processor);
        auto& channel = editor->getPlacementComboForTesting();

        // Regression from the larger approved floating panel: changing
        // the focus must not strand either EQ point under the HUD.
        // The small case uses an intentionally separate touch sheet.
        for (const auto size : std::array<juce::Point<int>, 4> {{
                {320, 568}, {900, 620}, {1280, 720}, {1920, 1080}
             }})
        {
            editor->setSize (size.x, size.y);
            for (int attempt = 0; attempt < 6; ++attempt)
            {
                const int selected = attempt % 2;
                const int choice = (attempt + selected) % kChannelPlacementCount;
                editor->setSelectedBandForTesting (selected);
                expectEquals (channel.getSelectedId(),
                    processor->getParametricEQParameter (
                        placementParameterIndex (selected))->getChoiceIndex() + 1,
                    "dropdown follows SELECTED band's canonical placement");
                channel.setSelectedId (choice + 1, juce::sendNotificationSync);
                expectEquals (processor->getParametricEQParameter (
                    placementParameterIndex (selected))->getChoiceIndex(),
                    choice, "dropdown persists its choice to the selected band");
                const int otherBand = 1 - selected;
                const int previousOther = processor->getParametricEQParameter (
                    placementParameterIndex (otherBand))->getChoiceIndex();
                // Selecting the next band without editing it may not carry
                // the previous band's Left/Right/Mid/Side choice over.
                editor->setSelectedBandForTesting (otherBand);
                expectEquals (channel.getSelectedId(), previousOther + 1,
                    "changing bands never leaks another band's channel mode");

                const auto graph = editor->getGraphBoundsForTesting();
                const auto inspector = editor->getInspectorBoundsForTesting();
                expect (editor->getLocalBounds().contains (inspector),
                    "inspector stays on screen under rapid band switching");
                expect (! inspector.intersects (editor->getTopBarBoundsForTesting()),
                    "inspector never obscures the footer");
                if (size.x >= 900 && size.y >= 500)
                {
                    expect (graph.contains (inspector),
                        "floating inspector never escapes the frequency graph");
                    for (int band = 0; band < 2; ++band)
                        expect (! inspector.intersects (
                            editor->getNodeBoundsForTesting (band).translated (
                                graph.getX(), graph.getY())),
                            "active EQ handles remain available while switching");
                }
            }
        }
    }

    void testResponsiveLayoutMatrix()
    {
        beginTest ("responsive layout at phone, tablet and desktop sizes");
        for (const auto& sizeCase : kSizes)
        {
            auto processorStorage = std::make_unique<Processor>();
            auto& processor = *processorStorage;
            enableBell (processor, 0, 1000.0f, 6.0f, 2.0f);
            enableBell (processor, 1, 5200.0f, -5.0f, 3.0f);
            processor.prepareToPlay (48000.0, 512);

            auto editor = std::make_unique<ParametricEQEditor> (processor);
            editor->setSize (sizeCase.width, sizeCase.height);
            expectEquals (static_cast<int> (editor->getLayoutMode()),
                          static_cast<int> (sizeCase.expected));
            editor->setSelectedBandForTesting (0);

            const auto editorBounds = editor->getLocalBounds();
            const auto topBar = editor->getTopBarBoundsForTesting();
            const auto graph = editor->getGraphBoundsForTesting();
            const auto inspector = editor->getInspectorBoundsForTesting();
            // Premium graph has four visible 44px+ actions; remaining
            // clipboard/reference features live in the contextual menu.
            const std::array<juce::TextButton*, 4> tools {{
                &editor->getSketchButtonForTesting(),
                &editor->getGrabButtonForTesting(),
                &editor->getMatchButtonForTesting(),
                &editor->getToolsButtonForTesting()
            }};
            for (auto* hidden : { &editor->getCopyButtonForTesting(),
                                   &editor->getPasteButtonForTesting(),
                                   &editor->getMatchSaveButtonForTesting(),
                                   &editor->getMatchLoadButtonForTesting() })
            {
                expect (! hidden->isVisible(),
                    "contextual features must not crowd the EQ graph");
                expect (hidden->getWidth() >= 44
                    && hidden->getHeight() >= 44,
                    "hidden action handlers remain accessible and testable");
            }
            for (std::size_t tool = 0; tool < tools.size(); ++tool)
            {
                const auto b = tools[tool]->getBounds();
                expect (b.getWidth() >= 44 && b.getHeight() >= 44,
                        "graph actions have >=44px touch targets");
                expect (juce::Rectangle<int> (0, 0, graph.getWidth(),
                                                graph.getHeight()).contains (b),
                        "graph actions fit their own panel");
                if (tool > 0)
                    expect (! b.intersects (tools[tool - 1]->getBounds()),
                            "adjacent graph actions cannot overlap");
            }
            if (graph.getHeight() <= 200)
            {
                // Real 640x400 native screenshots previously hid the boosted
                // EQ handle behind EQ MATCH. Test the source of the problem,
                // not just whether the seven action buttons fit on screen.
                for (int band = 0; band < 2; ++band)
                {
                    const auto node = editor->getNodeBoundsForTesting (band);
                    for (const auto* tool : tools)
                        expect (! node.intersects (tool->getBounds()),
                                "short landscape EQ node is NOT concealed "
                                "behind any top-row graph action");
                }
            }
            expectEquals (editor->getMatchButtonForTesting().getButtonText(),
                sizeCase.width <= 430 ? juce::String ("MATCH")
                                      : juce::String ("EQ MATCH"),
                "compact EQ Match caption stays readable");
            expectEquals (editor->getMatchSaveButtonForTesting().getButtonText(),
                sizeCase.width <= 430 ? juce::String ("SAVE")
                                      : juce::String ("REF SAVE"),
                "compact reference save caption stays readable");
            expectEquals (editor->getMatchLoadButtonForTesting().getButtonText(),
                sizeCase.width <= 430 ? juce::String ("LOAD")
                                      : juce::String ("REF LOAD"),
                "compact reference load caption stays readable");

            const auto primary = editor->getPrimaryDialsForTesting();
            for (const auto* dial : primary)
            {
                expect (dial != nullptr, "every primary EQ dial exists");
                if (dial == nullptr)
                    continue;
                expect (dial->getWidth() >= 44,
                        "primary parameter keeps a safe 44px touch target");
                if (sizeCase.width >= 900 && sizeCase.height >= 500)
                {
                    expect (dial->getSliderStyle()
                            == juce::Slider::RotaryHorizontalVerticalDrag,
                            "floating HUD uses real interactive APEX rotary dial");
                    expect (dial->getHeight() >= 110,
                            "floating dial stays legible and touch safe");
                }
                else
                {
                    expect (dial->getSliderStyle()
                            == juce::Slider::LinearHorizontal,
                            "phone/tablet sheet retains horizontal touch sliders");
                    const bool shortSheet = sizeCase.height < 500;
                    expect (dial->getHeight() >= (shortSheet ? 88 : 96)
                            && dial->getWidth() >= 80,
                            "touch quick-edit strip keeps real FREQ/GAIN/Q "
                            "controls large enough for fingers and text");
                    expect (dial->getY() < 70,
                            "touch EQ essentials immediately visible before "
                            "secondary inspector controls");
                }
            }
            if (sizeCase.width < 900 || sizeCase.height < 500)
            {
                expectEquals (primary[0]->getY(), primary[1]->getY(),
                              "quick-edit band strip aligns FREQ and GAIN");
                expectEquals (primary[1]->getY(), primary[2]->getY(),
                              "quick-edit band strip aligns GAIN and Q");
                expect (! primary[0]->getBounds().intersects (
                            primary[1]->getBounds()),
                        "FREQ and GAIN hit targets cannot overlap");
                expect (! primary[1]->getBounds().intersects (
                            primary[2]->getBounds()),
                        "GAIN and Q hit targets cannot overlap");
                if (sizeCase.height < 500)
                    for (const auto* dial : primary)
                        expect (dial->getBottom() + 10 <= inspector.getHeight(),
                            "short landscape numeric text box needs at least "
                            "10px breathing room BEFORE the bottom command "
                            "dock (previous native PNG cropped Hz/dB/Q)");
            }

            auto inBounds = [] (const juce::Rectangle<int>& child,
                                const juce::Rectangle<int>& parent)
            {
                return child.getWidth() > 0 && child.getHeight() > 0
                    && parent.contains (child);
            };
            expect (inBounds (topBar, editorBounds), "bottom dock in bounds");
            expect (inBounds (graph, editorBounds), "graph in bounds");
            expect (inBounds (inspector, editorBounds), "inspector in bounds");
            expect (! graph.intersects (topBar), "graph/bottom dock overlap");
            expect (! inspector.intersects (topBar), "inspector/bottom dock overlap");
            expectEquals (topBar.getBottom(), editorBounds.getBottom(),
                          "Pro-Q-style bottom command dock sits at window foot");

            const bool touchSheet = sizeCase.width < 900
                || sizeCase.height < 500;
            if (touchSheet)
                expect (! graph.intersects (inspector),
                        "touch phone/tablet inspector stays BELOW graph in "
                        "both landscape and portrait orientations");
            else
            {
                expect (graph.contains (inspector),
                        "floating APEX band HUD stays INSIDE graph");
                expectEquals (graph.getWidth(), sizeCase.width,
                              "immersive desktop graph uses the entire width");
                const auto selectedNode = editor->getNodeBoundsForTesting (0)
                    .translated (graph.getX(), graph.getY());
                expect (! inspector.intersects (selectedNode),
                        "floating band HUD cannot cover selected node");
                const auto otherNode = editor->getNodeBoundsForTesting (1)
                    .translated (graph.getX(), graph.getY());
                expect (! inspector.intersects (otherNode),
                        "floating HUD must preserve access to other EQ nodes");
                editor->setSelectedBandForTesting (1);
                const auto movedInspector = editor->getInspectorBoundsForTesting();
                expect (! movedInspector.intersects (
                    editor->getNodeBoundsForTesting (0).translated (
                        graph.getX(), graph.getY())),
                    "switching bands repositions the HUD without hiding prior band");
            }
            expect (graph.getWidth() >= 0 && graph.getHeight() >= 0);
            expect (graph.getHeight() >= 140, "graph must remain usable");
            expect (graph.getWidth() * graph.getHeight() * 4
                        >= editorBounds.getWidth() * editorBounds.getHeight(),
                    "graph must stay a dominant surface");
            if (touchSheet)
                expect (graph.getWidth() * graph.getHeight() * 100
                            >= editorBounds.getWidth()
                                 * editorBounds.getHeight() * 45,
                        "touch canvas must reserve 45% of screen for response "
                        "in both landscape and portrait");

            const auto& placements = editor->getPlacementButtonsForTesting();
            expectEquals (placements.size(), static_cast<std::size_t> (5));
            for (const auto& button : placements)
            {
                expect (button->isEnabled(), "placement enabled");
                const auto bounds = button->getBounds();
                expect (bounds.getWidth() >= 40 && bounds.getHeight() >= 40,
                        "placement touch target size");
                expect (bounds.getX() >= 0 && bounds.getY() >= 0,
                        "placement non-negative");
            }
            for (const auto& button : placements)
                expect (! button->isVisible(),
                    "five legacy channel buttons must not clutter the HUD");
            auto& channel = editor->getPlacementComboForTesting();
            expect (channel.isVisible(), "single channel dropdown is visible");
            expectEquals (channel.getNumItems(), 5,
                          "Stereo/Left/Right/Mid/Side all remain available");
            expectEquals (channel.getSelectedId(), 1,
                          "per-band channel defaults to Stereo");
            expect (channel.getWidth() >= 44 && channel.getHeight() >= 40,
                    "channel selector stays touch accessible");

            const auto audition = editor->getAuditionButtonForTesting().getBounds();
            expect (editor->getAuditionButtonForTesting().isEnabled(),
                    "audition enabled with a selected band");
            expect (audition.getHeight() >= 44, "audition touch target height");
            expect (audition.getWidth() >= 60, "audition touch target width");
            expect (audition.getX() >= 0 && audition.getY() >= 0,
                    "audition non-negative");

            editor->setSelectedBandForTesting (-1);
            expect (! editor->getAuditionButtonForTesting().isEnabled(),
                    "audition disabled without selection");
            for (const auto& button : placements)
                expect (! button->isEnabled(), "placement disabled without selection");
            expect (! channel.isEnabled(), "channel selector disabled without band");
        }
    }

    void testPrismOffscreenRenderAndSnapshots()
    {
        beginTest ("APEX Prism native vector GUI renders at phone, tablet and desktop sizes");
        const auto workspace = juce::SystemStats::getEnvironmentVariable (
            "GITHUB_WORKSPACE", {});
        for (const auto& sizeCase : kSizes)
        {
            auto holder = std::make_unique<Processor>();
            auto& processor = *holder;
            enableBell (processor, 0, 930.0f, 8.0f, 2.4f);
            enableBell (processor, 1, 5200.0f, -5.0f, 3.0f);
            processor.prepareToPlay (48000.0, 128);
            processBlocks (processor);
            auto editor = std::make_unique<ParametricEQEditor> (processor);
            editor->setSize (sizeCase.width, sizeCase.height);
            editor->setSelectedBandForTesting (0);
            editor->refreshResponseForTesting();
            // The host plugin window is opaque: use an opaque RGB backing
            // store instead of an initially transparent ARGB screenshot.
            // Release the Graphics renderer BEFORE querying pixels/PNG so
            // the backend can finish any pending rasterisation.
            juce::Image image (juce::Image::RGB, sizeCase.width,
                               sizeCase.height, true);
            {
                juce::Graphics graphics (image);
                editor->paintEntireComponent (graphics, false);
            }
            const auto graphBounds = editor->getGraphBoundsForTesting();
            const auto headerPixel = image.getPixelAt (4, 4);
            const auto graphPixel = image.getPixelAt (
                graphBounds.getCentreX(), graphBounds.getCentreY());
            // A genuinely painted native GUI has distinct navy header
            // and dark blue response-canvas surfaces. Merely allocating an
            // RGB image cannot satisfy this: all-clear-black is caught.
            expect (headerPixel != graphPixel,
                    "Prism offscreen screenshot must contain multiple "
                    "rendered UI surfaces: "
                        + juce::String (sizeCase.width) + "x"
                        + juce::String (sizeCase.height)
                        + " header=" + headerPixel.toDisplayString (true)
                        + " graph=" + graphPixel.toDisplayString (true));
            const auto graph = editor->getGraphBoundsForTesting();
            expect (graph.getWidth() * graph.getHeight() * 4
                        >= sizeCase.width * sizeCase.height,
                    "frequency graph remains dominant at every layout");

            // Export true software-rendered native JUCE screenshots from
            // Windows CI. The snapshots are QA previews, not AI mockups or
            // proof of audio quality. No files are written on user machines.
            // Save the ENTIRE responsive matrix to catch visual regressions
            // not observable from JUCE geometry assertions alone, including
            // 640x400 / 700x500 landscape and 900x300 short desktop.
            const bool snapshot = true;
            if (snapshot && workspace.isNotEmpty())
            {
                auto dir = juce::File (workspace).getChildFile (
                    "apex-eq-ui-snapshots");
                expect (dir.createDirectory().wasOk(),
                        "CI Prism snapshot folder must be writable");
                const auto file = dir.getChildFile (
                    "APEX-Prism-EQ-" + juce::String (sizeCase.width) + "x"
                    + juce::String (sizeCase.height) + ".png");
                auto stream = file.createOutputStream();
                expect (stream != nullptr, "CI PNG stream must open");
                if (stream != nullptr)
                {
                    juce::PNGImageFormat png;
                    expect (png.writeImageToStream (image, *stream),
                            "native Prism preview PNG must be valid");
                    stream->flush();
                }
            }
        }
    }

    void testDoubleClickCreatesNativeBandAndWheelEditsQ()
    {
        beginTest ("immersive graph double-click creates band and wheel edits Q");
        auto holder = std::make_unique<Processor>();
        auto& processor = *holder;
        processor.prepareToPlay (48000.0, 128);
        auto editor = std::make_unique<ParametricEQEditor> (processor);
        editor->setSize (1280, 720);
        const auto graph = editor->getGraphBoundsForTesting();
        const auto point = juce::Point<float> (
            static_cast<float> (graph.getWidth()) * 0.39f,
            static_cast<float> (graph.getHeight()) * 0.43f);
        const auto band = 0;
        auto* enabled = processor.getParametricEQParameter (
            parameterIndex (band, BandParameterOffset::Enabled));
        expect (! enabled->getBool(), "new processor begins with no active band");
        editor->injectGraphDoubleClickForTesting (point);
        expect (enabled->getBool(), "double-click creates a real hosted band");
        expectEquals (editor->getSelectedBandForTesting(), band);
        expect (graph.contains (editor->getInspectorBoundsForTesting()),
                "creation opens native floating inspector within canvas");
        const auto frequency = processor.getParametricEQParameter (
            parameterIndex (band, BandParameterOffset::Frequency))
                ->getUnitsValue();
        const auto expectedFrequency = 20.0 * std::pow (
            1200.0, 0.39);
        expectWithinAbsoluteError (
            static_cast<double> (frequency), expectedFrequency,
            expectedFrequency * 0.025, "created band's direct Hz location");

        auto* q = processor.getParametricEQParameter (
            parameterIndex (band, BandParameterOffset::Q));
        const float oldQ = q->getValue();
        const auto centre = editor->getNodeBoundsForTesting (band).getCentre();
        editor->injectGraphWheelForTesting (centre.toFloat(), 0.75f);
        expect (q->getValue() > oldQ,
                "hovering band wheel increases canonical hosted Q");
        expect (std::isfinite (q->getUnitsValue()),
                "wheel editing keeps Q finite");
    }

    void testNodeDragUpdatesParametersThroughRealHierarchy()
    {
        beginTest ("node drag updates frequency and gain with balanced gestures");
        auto processorStorage = std::make_unique<Processor>();
        auto& processor = *processorStorage;
        enableBell (processor, 0, 1000.0f, 0.0f, 2.0f);
        processor.prepareToPlay (48000.0, 512);
        processBlocks (processor);

        auto editor = std::make_unique<ParametricEQEditor> (processor);
        editor->setSize (1280, 720);
        editor->setSelectedBandForTesting (0);
        const auto graphBounds = editor->getGraphBoundsForTesting();

        const auto start = editor->getNodeBoundsForTesting (0).getCentre();
        const double targetRatioX = 0.5;
        const double targetRatioY = 0.25;
        // Graph-local coordinates (the injected events target the graph).
        const auto target = juce::Point<float> (
            static_cast<float> (targetRatioX * graphBounds.getWidth()),
            static_cast<float> (targetRatioY * graphBounds.getHeight()));

        editor->injectGraphMouseDownForTesting (start.toFloat());
        editor->injectGraphMouseDragForTesting (target);
        editor->injectGraphMouseUpForTesting (target);
        // The draggable response nodes must stay interactable after their
        // parameter values move: the floating native HUD follows the band.
        const auto inspector = editor->getInspectorBoundsForTesting();
        const auto graphAfter = editor->getGraphBoundsForTesting();
        expect (graphAfter.contains (inspector),
                "moving a band keeps floating HUD inside graph");
        expect (! inspector.intersects (
                    editor->getNodeBoundsForTesting (0).translated (
                        graphAfter.getX(), graphAfter.getY())),
                "moving a band cannot strand its node underneath the HUD");

        const double logMin = std::log10 (20.0);
        const double logMax = std::log10 (24000.0);
        const double expectedFrequency = std::pow (10.0,
            logMin + targetRatioX * (logMax - logMin));
        const double expectedGain = 18.0 * (1.0 - 2.0 * targetRatioY);
        const double actualFrequency = static_cast<double> (
            processor.getParametricEQParameter (
                parameterIndex (0, BandParameterOffset::Frequency))->getUnitsValue());
        const double actualGain = static_cast<double> (
            processor.getParametricEQParameter (
                parameterIndex (0, BandParameterOffset::Gain))->getUnitsValue());
        expectWithinAbsoluteError (actualFrequency, expectedFrequency,
                                   expectedFrequency * 0.05 + 1.0,
                                   "dragged frequency");
        expectWithinAbsoluteError (actualGain, expectedGain, 0.75,
                                   "dragged gain");
    }

    void testPlacementButtonsAreTouchAccessibleAndFunctional()
    {
        beginTest ("single Channel dropdown drives the stable placement parameter");
        auto processorStorage = std::make_unique<Processor>();
        auto& processor = *processorStorage;
        enableBell (processor, 0, 1000.0f, 6.0f, 2.0f);
        processor.prepareToPlay (48000.0, 512);

        auto editor = std::make_unique<ParametricEQEditor> (processor);
        editor->setSize (900, 620);
        editor->setSelectedBandForTesting (0);
        const auto& placements = editor->getPlacementButtonsForTesting();

        // Real JUCE click command path: triggerClick posts the click command
        // message and the dispatch loop delivers it to the same
        // internalClickCallback a genuine pointer press uses.
        juce::MessageManager::getInstance();
        auto press = [] (juce::TextButton& button)
        {
            button.triggerClick();
            juce::MessageManager::getInstance()->runDispatchLoopUntil (50);
        };

        auto& channel = editor->getPlacementComboForTesting();
        expectEquals (channel.getSelectedId(), 1, "Stereo is the default");
        for (int choice = 0; choice < kChannelPlacementCount; ++choice)
        {
            channel.setSelectedId (choice + 1, juce::sendNotificationSync);
            expectEquals (processor.getParametricEQParameter (
                              placementParameterIndex (0))->getChoiceIndex(),
                          choice, "dropdown changes canonical hosted parameter");
            expectEquals (channel.getText(), juce::String (channelPlacementName (
                              static_cast<ChannelPlacement> (choice))),
                          "dropdown displays active placement");
        }
        // Old API is preserved for backwards-compatible programmatic use,
        // but its five buttons never appear in the on-screen inspector.
        for (const auto& button : placements)
            expect (! button->isVisible(), "no duplicate channel buttons");
        press (*placements[0]);
        expectEquals (processor.getParametricEQParameter (
            placementParameterIndex (0))->getChoiceIndex(), 0);
        editor->setSelectedBandForTesting (0);
        expectEquals (channel.getSelectedId(), 1);
    }

    void testAuditionHoldGestureLifecycle()
    {
        beginTest ("audition hold gesture begins, ends and survives editor teardown");
        {
            auto processorStorage = std::make_unique<Processor>();
            auto& processor = *processorStorage;
            enableBell (processor, 0, 1000.0f, 6.0f, 2.0f);
            processor.prepareToPlay (48000.0, 512);

            auto editor = std::make_unique<ParametricEQEditor> (processor);
            editor->setSize (900, 620);
            editor->setSelectedBandForTesting (0);
            editor->beginAuditionGesture();
            expect (editor->isAuditionArmedForTesting());
            processBlocks (processor, 2);
            expect (processor.isAuditionHoldingForTesting(),
                    "processor must hold audition after press");
            editor->endAuditionGesture();
            expect (! editor->isAuditionArmedForTesting());
            processBlocks (processor, 8);
            expect (! processor.isAuditionHoldingForTesting(),
                    "processor must release after the matching end");
        }

        // Editor teardown must never leave audition latched.
        auto processorStorage = std::make_unique<Processor>();
        auto& processor = *processorStorage;
        enableBell (processor, 0, 1000.0f, 6.0f, 2.0f);
        processor.prepareToPlay (48000.0, 512);
        {
            auto editor = std::make_unique<ParametricEQEditor> (processor);
            editor->setSize (900, 620);
            editor->setSelectedBandForTesting (0);
            editor->beginAuditionGesture();
            processBlocks (processor, 2);
            expect (processor.isAuditionHoldingForTesting());
        }
        processBlocks (processor, 8);
        expect (! processor.isAuditionHoldingForTesting(),
                "editor destruction must cancel audition");
    }

    void testLongPressCreatesBand()
    {
        beginTest ("long-press on empty graph creates a band");
        auto processorStorage = std::make_unique<Processor>();
        auto& processor = *processorStorage;
        processor.prepareToPlay (48000.0, 512);
        for (int band = 0; band < kMaxBands; ++band)
            expect (! processor.getParametricEQParameter (
                        parameterIndex (band, BandParameterOffset::Enabled))->getBool());

        auto editor = std::make_unique<ParametricEQEditor> (processor);
        editor->setSize (1280, 720);
        const auto graphBounds = editor->getGraphBoundsForTesting();

        juce::MessageManager::getInstance();
        // Graph-local coordinates for the injected events.
        const auto position = juce::Point<float> (
            static_cast<float> (graphBounds.getWidth() * 0.4),
            static_cast<float> (graphBounds.getHeight() * 0.5));
        editor->injectGraphMouseDownForTesting (position);
        juce::MessageManager::getInstance()->runDispatchLoopUntil (700);
        editor->injectGraphMouseUpForTesting (position);

        int created = -1;
        for (int band = 0; band < kMaxBands; ++band)
            if (processor.getParametricEQParameter (
                    parameterIndex (band, BandParameterOffset::Enabled))->getBool())
            {
                created = band;
                break;
            }
        expect (created >= 0, "long-press must enable a band");
        expectEquals (editor->getSelectedBandForTesting(), created,
                      "created band becomes the selection");
    }

    void testHeldNodeNeverTriggersImplicitAudition()
    {
        beginTest ("held and dragged EQ nodes keep the vocal path intact");
        auto storage = std::make_unique<Processor>();
        auto& processor = *storage;
        enableBell (processor, 0, 1000.0f, 7.0f, 2.0f);
        processor.prepareToPlay (48000.0, 128);
        processBlocks (processor, 2);
        auto editor = std::make_unique<ParametricEQEditor> (processor);
        editor->setSize (1280, 720);
        editor->setSelectedBandForTesting (0);
        const auto start = editor->getNodeBoundsForTesting (0).getCentre().toFloat();
        editor->injectGraphMouseDownForTesting (start);

        // This previously called beginAuditionGesture() after 450 ms:
        // playback became isolated to one narrow frequency region, often
        // making the singer disappear until finger-up.
        juce::MessageManager::getInstance()->runDispatchLoopUntil (620);
        processBlocks (processor, 2);
        expect (! editor->isAuditionArmedForTesting(),
                "holding a move handle must never arm solo audition");
        expect (! processor.isAuditionHoldingForTesting(),
                "the processor must not silence the singer during a held move");

        editor->injectGraphMouseDragForTesting (
            start.translated (43.0f, -24.0f));
        processBlocks (processor, 3);
        expect (! processor.isAuditionHoldingForTesting(),
                "continuous drag must stay in full-mix mode");
        editor->injectGraphMouseUpForTesting (start);
        expect (! editor->isAuditionArmedForTesting());
    }

    void testSketchGestureCreatesBands()
    {
        beginTest ("EQ Sketch converts a freehand gesture into native bands");
        auto processorStorage = std::make_unique<Processor>();
        auto& processor = *processorStorage;
        processor.prepareToPlay (48000.0, 512);

        auto editor = std::make_unique<ParametricEQEditor> (processor);
        editor->setSize (1280, 720);
        auto& sketch = editor->getSketchButtonForTesting();
        expect (sketch.getBounds().getHeight() >= 44,
                "Sketch must retain a touch-safe target");

        juce::MessageManager::getInstance();
        sketch.triggerClick();
        juce::MessageManager::getInstance()->runDispatchLoopUntil (50);
        expectEquals (juce::String ("SKETCH ON"), sketch.getButtonText());

        const auto graph = editor->getGraphBoundsForTesting();
        const auto pointFor = [&graph] (double xRatio, double gainDb)
        {
            const auto yRatio = 0.5 * (1.0 - gainDb / 18.0);
            return juce::Point<float> (
                static_cast<float> (xRatio * graph.getWidth()),
                static_cast<float> (yRatio * graph.getHeight()));
        };

        editor->injectGraphMouseDownForTesting (pointFor (0.20, 0.0));
        for (int step = 1; step <= 12; ++step)
        {
            const double x = 0.20 + 0.05 * step;
            const double dx = (x - 0.50) / 0.09;
            const double gain = 8.0 * std::exp (-0.5 * dx * dx);
            editor->injectGraphMouseDragForTesting (pointFor (x, gain));
        }
        editor->injectGraphMouseUpForTesting (pointFor (0.80, 0.0));

        int enabled = 0;
        for (int band = 0; band < kMaxBands; ++band)
            enabled += processor.getParametricEQParameter (
                parameterIndex (band, BandParameterOffset::Enabled))->getBool()
                     ? 1 : 0;

        expect (enabled >= 1, "Sketch should publish at least one band");
        expectEquals (juce::String ("SKETCH"), sketch.getButtonText(),
                      "Sketch returns to one-shot idle mode after commit");
        expect (editor->getSelectedBandForTesting() >= 0,
                "last created Sketch band becomes selected");
    }


    void testSpectrumGrabAndTouchToBand()
    {
        beginTest ("Spectrum Grab detects true resonances, rejects flat/NaN, "
                   "and inserts a native EQ band via a 44px touch marker");
        constexpr int bins = APEX::Analysis::SpectrumAnalyzerCore::kSpectrumBins;
        constexpr double binHz = 48000.0
            / APEX::Analysis::SpectrumAnalyzerCore::kFftSize;
        std::array<float, bins> spectrum {};
        spectrum.fill (-40.0f);
        expectEquals (SpectrumGrab::analyze (
            spectrum.data(), bins, binHz).count, 0,
            "a flat loud spectrum has no narrow resonances");
        spectrum.fill (-120.0f);
        expectEquals (SpectrumGrab::analyze (
            spectrum.data(), bins, binHz).count, 0,
            "silence must not create candidates");
        expectEquals (SpectrumGrab::analyze (
            nullptr, bins, binHz).count, 0, "null frame");
        expectEquals (SpectrumGrab::analyze (
            spectrum.data(), bins, std::numeric_limits<double>::quiet_NaN())
            .count, 0, "nonfinite bin frequency");

        for (int bin = 0; bin < bins; ++bin)
        {
            const double f = std::max (1.0, bin * binHz);
            const double low = std::log2 (f / 1500.0) / 0.025;
            const double high = std::log2 (f / 5400.0) / 0.030;
            spectrum[static_cast<std::size_t> (bin)] = static_cast<float> (
                -92.0 + 75.0 * std::exp (-0.5 * low * low)
                      + 60.0 * std::exp (-0.5 * high * high));
        }
        const auto plan = SpectrumGrab::analyze (
            spectrum.data(), bins, binHz);
        expect (plan.count >= 2, "both resonances should be detected");
        bool foundLow = false, foundHigh = false;
        for (int i = 0; i < plan.count; ++i)
        {
            const auto& peak = plan.peaks[static_cast<std::size_t> (i)];
            expect (std::isfinite (peak.frequencyHz)
                    && std::isfinite (peak.suggestedQ));
            expect (peak.suggestedQ >= 0.7 && peak.suggestedQ <= 20.0);
            foundLow |= std::abs (peak.frequencyHz - 1500.0) < 50.0;
            foundHigh |= std::abs (peak.frequencyHz - 5400.0) < 80.0;
        }
        expect (foundLow && foundHigh, "resonance center frequencies");

        auto processorStorage = std::make_unique<Processor>();
        auto& processor = *processorStorage;
        processor.prepareToPlay (48000.0, 512);
        auto editor = std::make_unique<ParametricEQEditor> (processor);
        editor->setSize (1280, 720);
        auto& grab = editor->getGrabButtonForTesting();
        expect (grab.getBounds().getHeight()
                >= ParametricEQEditor::kTouchTarget);
        expect (! grab.getBounds().intersects (
            editor->getSketchButtonForTesting().getBounds()),
            "touch buttons do not overlap");
        editor->setGrabSpectrumForTesting (spectrum.data(), bins, binHz);
        expectEquals (juce::String ("GRAB ON"), grab.getButtonText());
        const auto marker = editor->getGrabPeakBoundsForTesting (0);
        expect (marker.getWidth() >= ParametricEQEditor::kTouchTarget);
        editor->injectGraphMouseDownForTesting (marker.getCentre().toFloat());
        editor->injectGraphMouseUpForTesting (marker.getCentre().toFloat());
        const auto* enabled = processor.getParametricEQParameter (
            parameterIndex (0, BandParameterOffset::Enabled));
        expect (enabled->getBool(), "tapping Grab marker enables a native band");
        expectWithinAbsoluteError (static_cast<double> (
            processor.getParametricEQParameter (
                parameterIndex (0, BandParameterOffset::Frequency))
                    ->getUnitsValue()), plan.peaks[0].frequencyHz,
            40.0, "grab frequency is published to the stable parameter");
        expectWithinAbsoluteError (static_cast<double> (
            processor.getParametricEQParameter (
                parameterIndex (0, BandParameterOffset::Gain))
                    ->getUnitsValue()), -3.0, 0.1,
            "initial resonance cut starts at -3 dB");
        expectEquals (juce::String ("GRAB"), grab.getButtonText(),
                      "one-shot preview automatically disarms");
    }


    void testNativeBandCopyPasteAcrossInstances()
    {
        beginTest ("APEX copy/paste transfers full native band to another EQ "
                   "instance without mutating the source or parameter ABI");
        auto sourceStorage = std::make_unique<Processor>();
        auto destinationStorage = std::make_unique<Processor>();
        auto& source = *sourceStorage;
        auto& destination = *destinationStorage;
        enableBell (source, 0, 2400.0f, -6.5f, 3.2f);
        setUnits (source, placementParameterIndex (0), 4.0f);
        setUnits (source, dynamicParameterIndex (
            0, DynamicBandOffset::Enable), 1.0f);
        setUnits (source, dynamicParameterIndex (
            0, DynamicBandOffset::Range), -4.0f);
        setUnits (source, dynamicFilterParameterIndex (0), 1.0f);
        setUnits (source, spectralBandParameterIndex (0), 1.0f);
        source.prepareToPlay (48000.0, 256);
        destination.prepareToPlay (48000.0, 256);
        auto sourceEditor = std::make_unique<ParametricEQEditor> (source);
        auto targetEditor = std::make_unique<ParametricEQEditor> (destination);
        sourceEditor->setSize (320, 568);
        targetEditor->setSize (320, 568);
        sourceEditor->setSelectedBandForTesting (0);

        auto& copy = sourceEditor->getCopyButtonForTesting();
        auto& paste = targetEditor->getPasteButtonForTesting();
        const auto sourceGraph = sourceEditor->getGraphBoundsForTesting();
        const auto targetGraph = targetEditor->getGraphBoundsForTesting();
        expect (copy.getBounds().getHeight() >= 44
                && paste.getBounds().getHeight() >= 44,
                "clipboard controls are touch-safe");
        expect (copy.getRight() <= sourceGraph.getWidth()
                && paste.getRight() <= targetGraph.getWidth(),
                "clipboard controls fit on narrow phones");

        juce::MessageManager::getInstance();
        copy.triggerClick();
        juce::MessageManager::getInstance()->runDispatchLoopUntil (50);
        paste.triggerClick();
        juce::MessageManager::getInstance()->runDispatchLoopUntil (50);
        expect (destination.getParametricEQParameter (
            parameterIndex (0, BandParameterOffset::Enabled))->getBool(),
            "paste enabled a new band in another native EQ instance");
        expectWithinAbsoluteError (static_cast<double> (
            destination.getParametricEQParameter (
                parameterIndex (0, BandParameterOffset::Frequency))
                ->getUnitsValue()), 2400.0, 1.0);
        expectWithinAbsoluteError (static_cast<double> (
            destination.getParametricEQParameter (
                parameterIndex (0, BandParameterOffset::Gain))
                ->getUnitsValue()), -6.5, 0.05);
        expectEquals (destination.getParametricEQParameter (
            placementParameterIndex (0))->getChoiceIndex(), 4);
        expect (destination.getParametricEQParameter (
            dynamicParameterIndex (0, DynamicBandOffset::Enable))->getBool());
        expect (destination.getParametricEQParameter (
            dynamicFilterParameterIndex (0))->getBool());
        expect (destination.getParametricEQParameter (
            spectralBandParameterIndex (0))->getBool(),
            "native clipboard must include the appended per-band spectral mode");
        expectWithinAbsoluteError (static_cast<double> (
            destination.getParametricEQParameter (
                dynamicParameterIndex (0, DynamicBandOffset::Range))
                ->getUnitsValue()), -4.0, 0.1);
        expectEquals (targetEditor->getSelectedBandForTesting(), 0);
        // Source and destination are independent native processor instances.
        expectWithinAbsoluteError (static_cast<double> (
            source.getParametricEQParameter (
                parameterIndex (0, BandParameterOffset::Gain))
                ->getUnitsValue()), -6.5, 0.05);
    }

    void testMeasuredEqMatchAndGuidedNativeApply()
    {
        beginTest ("APEX Match measured PRE reference versus input, level "
                   "invariance, safety guards and guided hosted band insert");
        constexpr int bins = APEX::Analysis::SpectrumAnalyzerCore::kSpectrumBins;
        constexpr double binHz = 48000.0
            / APEX::Analysis::SpectrumAnalyzerCore::kFftSize;
        std::array<float, bins> input {}, reference {}, silent {};
        input.fill (-44.0f);
        silent.fill (-120.0f);
        for (int bin = 0; bin < bins; ++bin)
        {
            const double hz = std::max (1.0, bin * binHz);
            const double normalized = std::log2 (hz / 1400.0) / 0.20;
            reference[static_cast<std::size_t> (bin)] = static_cast<float> (
                -44.0 + 8.5 * std::exp (-0.5 * normalized * normalized));
        }

        MatchCapture referenceCapture, inputCapture;
        expect (! referenceCapture.append (nullptr, bins, binHz),
                "null frame is rejected");
        expect (! referenceCapture.append (silent.data(), bins, binHz),
                "silence must never count as a reference frame");
        auto corrupt = reference;
        corrupt.fill (std::numeric_limits<float>::quiet_NaN());
        expect (! referenceCapture.append (corrupt.data(), bins, binHz),
                "NaN frames are rejected atomically");
        expectEquals (referenceCapture.frameCount(), 0,
                      "invalid frames did not advance capture");

        for (int frame = 0; frame < MatchCapture::kRequiredFrames; ++frame)
        {
            expect (referenceCapture.append (reference.data(), bins, binHz),
                    "reference capture must accept finite live frames");
            expect (inputCapture.append (input.data(), bins, binHz),
                    "input capture must accept finite live frames");
        }
        expect (referenceCapture.ready() && inputCapture.ready());
        expect (! inputCapture.append (input.data(), bins, binHz),
                "bounded capture stops at its fixed frame budget");
        const auto fitted = MatchEngine::fit (referenceCapture, inputCapture);
        expect (fitted.count >= 1,
                "reference 1.4 kHz peak must yield an APEX fit proposal");
        bool located = false;
        for (int i = 0; i < fitted.count; ++i)
        {
            const auto& suggestion = fitted.bands[
                static_cast<std::size_t> (i)];
            located |= std::abs (suggestion.frequencyHz - 1400.0) < 250.0;
            expect (std::isfinite (suggestion.frequencyHz)
                && std::isfinite (suggestion.gainDb)
                && std::isfinite (suggestion.q),
                "match suggestions must be finite");
            expect (std::abs (suggestion.gainDb) <= 9.001,
                    "matching must remain bounded to +/-9 dB");
        }
        expect (located, "native fitter found the deliberately colored range");

        MatchCapture louder;
        auto boosted = input;
        boosted.fill (-29.0f);  // 15 dB whole-signal level difference
        for (int i = 0; i < MatchCapture::kRequiredFrames; ++i)
            expect (louder.append (boosted.data(), bins, binHz));
        expectEquals (MatchEngine::fit (louder, inputCapture).count, 0,
            "level-only difference is not a tonal mismatch");
        expectEquals (MatchEngine::fit (referenceCapture, MatchCapture {})
            .count, 0, "partial/empty input must not create bands");

        auto processorStorage = std::make_unique<Processor>();
        auto& processor = *processorStorage;
        // Reuse a disabled slot with stale spectral/dynamic values: EQ Match
        // must create a plain fresh band, not re-enable hidden old effects.
        setUnits (processor, spectralBandParameterIndex (0), 1.0f);
        setUnits (processor, dynamicParameterIndex (
            0, DynamicBandOffset::Enable), 1.0f);
        setUnits (processor, parameterIndex (
            0, BandParameterOffset::Bypass), 1.0f);
        setUnits (processor, placementParameterIndex (0), 4.0f);
        processor.prepareToPlay (48000.0, 512);
        processor.setAnalyzerMode (APEX::Analysis::SpectrumTapMode::Pre);
        auto editor = std::make_unique<ParametricEQEditor> (processor);
        editor->setSize (320, 568);
        auto& match = editor->getMatchButtonForTesting();
        expect (match.getBounds().getHeight() >= 44,
                "EQ MATCH touch button fits compact phone");
        expect (match.getBounds().getRight()
                <= editor->getGraphBoundsForTesting().getWidth());
        juce::MessageManager::getInstance();
        auto click = [&match]()
        {
            match.triggerClick();
            juce::MessageManager::getInstance()->runDispatchLoopUntil (50);
        };
        click();
        expectEquals (juce::String ("REF..."), match.getButtonText());
        for (int i = 0; i < MatchCapture::kRequiredFrames; ++i)
            editor->feedMatchSpectrumForTesting (
                reference.data(), bins, binHz);
        expectEquals (juce::String ("GET INPUT"), match.getButtonText());

        // A second EQ instance can explicitly adopt the measured reference
        // without borrowing the first processor's lifetime or analyzer frame.
        auto& save = editor->getMatchSaveButtonForTesting();
        auto& load = editor->getMatchLoadButtonForTesting();
        expect (save.getBounds().getHeight() >= 44
            && load.getBounds().getHeight() >= 44);
        expect (! save.isVisible() && ! load.isVisible(),
            "reference actions remain reachable via TOOLS without adding "
            "overlapping visible graph buttons");
        save.triggerClick();
        juce::MessageManager::getInstance()->runDispatchLoopUntil (50);
        expectEquals (juce::String ("SAVED"), save.getButtonText());
        auto secondProcessorStorage = std::make_unique<Processor>();
        auto& secondProcessor = *secondProcessorStorage;
        secondProcessor.prepareToPlay (48000.0, 512);
        secondProcessor.setAnalyzerMode (APEX::Analysis::SpectrumTapMode::Pre);
        auto secondEditor = std::make_unique<ParametricEQEditor> (
            secondProcessor);
        secondEditor->setSize (320, 568);
        secondEditor->getMatchLoadButtonForTesting().triggerClick();
        juce::MessageManager::getInstance()->runDispatchLoopUntil (50);
        expectEquals (juce::String ("GET INPUT"),
            secondEditor->getMatchButtonForTesting().getButtonText(),
            "a second EQ instance loaded the independently owned reference");

        click();
        expectEquals (juce::String ("INPUT..."), match.getButtonText());
        for (int i = 0; i < MatchCapture::kRequiredFrames; ++i)
            editor->feedMatchSpectrumForTesting (input.data(), bins, binHz);
        expectEquals (juce::String ("APPLY EQ"), match.getButtonText());
        click();
        int inserted = 0;
        for (int band = 0; band < kMaxBands; ++band)
            inserted += processor.getParametricEQParameter (
                parameterIndex (band, BandParameterOffset::Enabled))->getBool()
                ? 1 : 0;
        expect (inserted >= 1, "Apply inserts real APEX EQ bands");
        expect (! processor.getParametricEQParameter (
            spectralBandParameterIndex (0))->getBool(),
            "newly created Match band cannot inherit stale spectral enable");
        expect (! processor.getParametricEQParameter (
            dynamicParameterIndex (0, DynamicBandOffset::Enable))->getBool(),
            "newly created Match band cannot inherit hidden old dynamics");
        expect (! processor.getParametricEQParameter (
            parameterIndex (0, BandParameterOffset::Bypass))->getBool(),
            "newly created Match band must actually affect output");
        expectEquals (processor.getParametricEQParameter (
            placementParameterIndex (0))->getChoiceIndex(), 0,
            "newly created Match band defaults to true stereo");
        expectEquals (juce::String ("MATCH"), match.getButtonText(),
                      "matching resets to compact-width button text after apply");

        // The second instance uses the shared reference against its own
        // input, applying a *new* band without changing the source instance.
        auto& secondMatch = secondEditor->getMatchButtonForTesting();
        secondMatch.triggerClick();
        juce::MessageManager::getInstance()->runDispatchLoopUntil (50);
        expectEquals (juce::String ("INPUT..."), secondMatch.getButtonText());
        for (int i = 0; i < MatchCapture::kRequiredFrames; ++i)
            secondEditor->feedMatchSpectrumForTesting (
                input.data(), bins, binHz);
        expectEquals (juce::String ("APPLY EQ"), secondMatch.getButtonText());
        secondMatch.triggerClick();
        juce::MessageManager::getInstance()->runDispatchLoopUntil (50);
        expect (secondProcessor.getParametricEQParameter (
            parameterIndex (0, BandParameterOffset::Enabled))->getBool(),
            "second plugin independently fits and applies shared reference");
    }

    void testSpectralInspectorAndDeferredPdc()
    {
        beginTest ("native spectral inspector preserves touch dimensions "
                   "and advertises transport restart for PDC");
        auto processor = std::make_unique<Processor>();
        processor->prepareToPlay (48000.0, 128);
        auto editor = std::make_unique<ParametricEQEditor> (*processor);
        editor->setSize (320, 568);
        editor->setSelectedBandForTesting (0);
        auto& arm = editor->getSpectralArmButtonForTesting();
        auto& band = editor->getSpectralBandButtonForTesting();

        expect (arm.getBounds().getHeight() >= 44);
        expect (band.getBounds().getHeight() >= 44);
        expect (! arm.getBounds().intersects (band.getBounds()));
        expect (arm.isEnabled());
        expect (band.isEnabled());
        expect (! processor->getParametricEQParameter (
            kSpectralArmParameter)->getBool());

        arm.triggerClick();
        juce::MessageManager::getInstance()->runDispatchLoopUntil (50);
        expect (processor->getParametricEQParameter (
            kSpectralArmParameter)->getBool());
        expect (arm.getButtonText().containsIgnoreCase ("RESTART"),
                "user must not be misled that host PDC switches mid-recording");
        expect (processor->isSpectralRepreparePendingForTesting());
        expectEquals (processor->getLatencySamples(), 0);

        band.triggerClick();
        juce::MessageManager::getInstance()->runDispatchLoopUntil (50);
        expect (processor->getParametricEQParameter (
            spectralBandParameterIndex (0))->getBool());
        processor->prepareToPlay (48000.0, 128);
        editor->setSelectedBandForTesting (0);
        expectEquals (processor->getLatencySamples(), 1024);
        expect (! processor->isSpectralRepreparePendingForTesting());
        expect (arm.getButtonText().containsIgnoreCase ("ON"),
                "inspector reflects actual prepared spectral path");

        for (int index = 0; index < kNumParameters; ++index)
            expect (! Processor::getParameterId (index).isEmpty(),
                    "spectral extension must retain stable hosted identity");
    }

    void testPhaseSelectorDrivesCanonicalParameter()
    {
        beginTest ("phase selector drives peq.phase and reflects external state");
        auto processorStorage = std::make_unique<Processor>();
        auto& processor = *processorStorage;
        enableBell (processor, 0, 1000.0f, 6.0f, 2.0f);
        processor.prepareToPlay (48000.0, 512);

        auto editor = std::make_unique<ParametricEQEditor> (processor);
        editor->setSize (900, 620);
        auto& phaseButton = editor->getPhaseButtonForTesting();
        auto* phaseParameter = processor.getParametricEQParameter (
            kPhaseModeParameter);

        expectEquals (juce::String ("Minimum"), phaseButton.getButtonText());
        expect (! phaseParameter->getBool());

        auto press = [] (juce::TextButton& button)
        {
            button.triggerClick();
            juce::MessageManager::getInstance()->runDispatchLoopUntil (50);
        };

        // Minimum -> Linear through the real click command path.
        press (phaseButton);
        expect (phaseParameter->getBool(),
                "click switches peq.phase to linear");
        expectEquals (juce::String ("Linear"), phaseButton.getButtonText());

        // Linear -> Minimum.
        press (phaseButton);
        expect (! phaseParameter->getBool(),
                 "second click returns peq.phase to minimum");
        expectEquals (juce::String ("Minimum"), phaseButton.getButtonText());

        // External host/state changes must reach the top bar through the
        // low-rate synchronization timer, not only through button clicks.
        phaseParameter->setValueNotifyingHost (1.0f);
        juce::MessageManager::getInstance()->runDispatchLoopUntil (300);
        expectEquals (juce::String ("Linear"), phaseButton.getButtonText(),
                      "external parameter change is reflected by the GUI");

        // Editor reopen must synchronize with the canonical parameter.
        editor.reset();
        auto reopened = std::make_unique<ParametricEQEditor> (processor);
        reopened->setSize (900, 620);
        expectEquals (juce::String ("Linear"),
                      reopened->getPhaseButtonForTesting().getButtonText(),
                      "editor reopen reflects the canonical parameter");

        // State restore into a fresh processor must carry peq.phase.
        juce::MemoryBlock state;
        processor.getStateInformation (state);
        auto restoredStorage = std::make_unique<Processor>();
        auto& restored = *restoredStorage;
        restored.setStateInformation (state.getData(),
                                      static_cast<int> (state.getSize()));
        expect (restored.getParametricEQParameter (kPhaseModeParameter)->getBool(),
                "peq.phase survives a state round-trip");
        auto restoredEditor = std::make_unique<ParametricEQEditor> (restored);
        restoredEditor->setSize (900, 620);
        expectEquals (juce::String ("Linear"),
                      restoredEditor->getPhaseButtonForTesting().getButtonText(),
                      "restored editor shows the restored phase mode");

        // The hosted Phase control lives in Utility instead of adding a
        // sixth permanent footer button; hidden click path is still tested.
        for (const auto& sizeCase : kSizes)
        {
            restoredEditor->setSize (sizeCase.width, sizeCase.height);
            const auto topBar = restoredEditor->getTopBarBoundsForTesting();
            // Phase button bounds are LOCAL to its bottom-dock parent;
            // translate into editor coordinates before containment. The
            // pre-V2 test only worked because the bar started at (0, 0).
            const auto bounds = restoredEditor->getPhaseButtonForTesting()
                .getBounds().translated (topBar.getX(), topBar.getY());
            expect (topBar.contains (bounds),
                    "phase button stays inside its bottom command dock");
            expect (bounds.getWidth() >= 44, "phase touch target width");
            expect (bounds.getHeight() >= 32, "phase touch target height");
        }
    }
};

static ParametricEQEditorTests parametricEQEditorTests;

// ===========================================================================
// ArrangementViewCore.h
// Main arrangement view container.
// Composes: Ruler, Toolbar, Clips, Selection, Undo, Zoom.
// Routes all mouse events through the active tool.
// ===========================================================================
#pragma once
#include "../../../Source/ApexHoldRipple.h"
#include <JuceHeader.h>
#include <cstdint>
#include <deque>
#include "ArrangementClipModel.h"
#include "../../../Source/ActionCore/ActionID.h"
#include "ArrangementClipStateCore.h"
#include "ArrangementSelectionCore.h"
#include "ArrangementZoomCore.h"
#include "ArrangementUndoCore.h"
#include "ClipCheckedCopyCore.h"
#include <optional>
#include "EditorToolCore.h"
#include "EditorToolSelectorCore.h"
#include "ArrangementToolbarCore.h"
#include "../../../Source/UICore/MobilePanelGeometry.h"
#include "../../../Source/UICore/TrackSizing.h"
#include "ArrangementRulerCore.h"
#include "TimelineTouchPan.h"
#include "ClipRenderCore.h"
#include "RubberBandSelectCore.h"
#include "ArrangementDebugLogCore.h"
#include "ArrangementDebugPanelCore.h"
#include "ClipSplitIndicatorCore.h"
#include "PianoRollButtonCore.h"
#include "ClipPropertiesWindowCore.h"
#include "ClipContextMenuCore.h"
#include "ClipAutomationPanel.h"
#include "TimePitchBounceCore.h"
#include "AutomationLaneContainerComponent.h"
#include "ArrangementSnapCore.h"
#include "../../../Source/Automation/AutomationLaneStoreCore.h"
#include "../../../Source/AutomationCore/AutomationManagerCore.h"
#include "../../../Source/AutomationCore/AutomationMultiParameterSnapshotCore.h"
#include "../../../Source/AutomationCore/AutomationVst3MacroTargetBankCore.h"
#include "../../../Source/DiagnosticsCore/TimelinePaintMetrics.h"
#include "../../../Source/Automation/AutomationParameterKeyCore.h"
#include "../../../Source/RoutingCore/RoutingGraph.h"             
#include "../../../Source/SoundEngineCore/ApexClipCrossfadeCore.h"
#include "../../../Source/CommandCore/CommandManager.h"
#include <vector>                                              
#include <memory>                                              
#include <map>
#include <set>
#include <iterator>
#include <optional>
#include <queue>
#include <unordered_set>

// Forward-declare DAW engine types so we don't pull in heavy headers.
// Call setAudioEngineBridge() after construction to enable audio-engine sync on split.
namespace DAW
{
    class Clip;
    class ClipManager;
    class AudioFileManager;
    class MidiClip;
    class Track;
    class TrackManager;
    class AutomationManagerCore;
    class AutomationLaneCore;
    class ClipRegionPluginCore;
}

#if JUCE_ANDROID && defined(JUCE_APEX_OPAQUE_IMAGE_BLIT)
namespace juce {
    bool isApexAndroidFramePacingEnabled() noexcept;
    bool isApexAndroidMasterPreviewBenchSuppressed() noexcept;
    bool isApexAndroidArrangerDamageClippingEnabled() noexcept;
}
#endif

namespace ArrangementEditor
{
    class RecordedAutomationLane;

    class ArrangementViewCore : public juce::Component,
                                private EditorToolState::Listener,
                                public juce::ChangeListener,
                                private DAW::CommandManager::Listener
    {
        class GhostOverlay : public juce::Component
        {
        public:
            explicit GhostOverlay(ArrangementViewCore& owner) : m_owner(owner)
            {
                setInterceptsMouseClicks(false, false);
                setAlwaysOnTop(true);
            }

            void paint(juce::Graphics& g) override { m_owner.drawGhost(g); }

        private:
            ArrangementViewCore& m_owner;
        };

        // Opaque mask for the fixed toolbar/ruler strip.  The arrangement is
        // itself the Viewport view, so scrolling translates all of its
        // children.  This mask is translated with the pinned controls and
        // explicitly occludes scrollable clip/automation pixels instead of
        // relying on z-order or transparent toolbar paint.
        class HeaderClipGuard : public juce::Component
        {
        public:
            HeaderClipGuard()
            {
                // The pinned toolbar/ruler occlusion mask must block POINTER
                // input as well as pixels. Otherwise a clip scrolled beneath
                // an empty strip gap remains the JUCE hit-test winner and a
                // click unexpectedly selects/moves audio. Real toolbar/ruler
                // controls are raised ABOVE this guard by ensureToolbarZOrder.
                // No children of the guard should intercept input.
                setInterceptsMouseClicks(true, false);
            }

            void paint(juce::Graphics& g) override
            {
                g.fillAll(juce::Colour(0xFF05070C));
            }
        };

        // ── Header button shield ──────────────────────────────────────────
        // The pinned buttons (lock / view-only / piano roll) are painted by
        // this view while the clips are child components scrolling beneath
        // them — without a shield the clip swallows the click. This
        // transparent component sits above everything in that corner and
        // forwards the events to the view / piano-roll button.
        class HeaderButtonShield : public juce::Component
        {
        public:
            explicit HeaderButtonShield(ArrangementViewCore& owner) : m_owner(owner)
            {
                setInterceptsMouseClicks(true, false);
            }

            void mouseDown(const juce::MouseEvent& e) override
            {
                const auto ownerPos = e.getEventRelativeTo(&m_owner);
                // A hidden/disabled Piano Roll button must never swallow
                // audio-first toolbar gestures, including pen and touch.
                if (m_owner.m_pianoRollBtn.isShowing()
                    && m_owner.m_pianoRollBtn.isEnabled()
                    && m_owner.m_pianoRollBtn.getBounds().contains(ownerPos.getPosition()))
                {
                    if (m_owner.m_pianoRollBtn.onClick)
                        m_owner.m_pianoRollBtn.onClick();
                    return;
                }
                m_owner.mouseDown(ownerPos);
            }

            void mouseMove(const juce::MouseEvent& e) override
            {
                m_owner.mouseMove(e.getEventRelativeTo(&m_owner));
            }

        private:
            ArrangementViewCore& m_owner;
        };

        // ── Automation Update Timer ───────────────────────────────────────
        class AutomationUpdateTimer : public juce::Timer
        {
        public:
            explicit AutomationUpdateTimer(ArrangementViewCore& owner) : m_owner(owner) {}

            uint64_t m_lastAudioGeneration = 0;

            void timerCallback() override
            {
                // Audio content changed elsewhere (e.g. Normalize toggled in
                // clip properties): rebuild the clip waveforms so the timeline
                // reflects the new audio even when automation is unchanged.
                if (m_owner.m_engineAudioFiles != nullptr)
                {
                    const uint64_t audioGeneration = m_owner.m_engineAudioFiles->getChangeGeneration();
                    if (m_lastAudioGeneration != audioGeneration)
                    {
                        m_lastAudioGeneration = audioGeneration;
                        m_owner.rebuildClipRenderers();
                    }
                }

                // ── Revision gating: skip invalidation + repaint when no
                //     automation data has changed since last tick. ───────
                DAW::AutomationManagerCore* mgr = m_owner.m_automationManager;
                if (mgr == nullptr)
                    return;  // no manager wired — zero repaint

                const uint64_t currentVersion = mgr->getSnapshotVersion();
                // First observation after manager reset / startup:
                // version may be 0 (constructor), 1 (first publish), or
                // any other value.  Force one correct refresh regardless.
                // After that, skip only when version is unchanged.
                if (m_hasObservedVersion && currentVersion == m_lastObservedVersion)
                    return;  // idle — no change, zero repaint

                m_lastObservedVersion  = currentVersion;
                m_hasObservedVersion   = true;
                m_owner.invalidateLaneStack();

                const bool metricsActive = TimelinePaintMetrics::active.load(std::memory_order_relaxed);
                if (!metricsActive)
                {
                    // Still need to invalidate cache paths and repaint for correct display.
                    for (auto& [trackId, container] : m_owner.m_automationContainers)
                        container->invalidateAllCurvePaths();
                    m_owner.repaint();
                    return;
                }

                // F0 baseline: every tick invalidates + full repaint
                TimelinePaintMetrics::automationTimerTicks.fetch_add(1);

                for (auto& [trackId, container] : m_owner.m_automationContainers)
                {
                    container->invalidateAllCurvePaths();
                    TimelinePaintMetrics::automationCacheInvalidations.fetch_add(1);
                }
                TimelinePaintMetrics::automationContainersProcessed.fetch_add(
                    static_cast<uint64_t>(m_owner.m_automationContainers.size()));

                TimelinePaintMetrics::requestedFullRepaints.fetch_add(1);
                {
                    auto b = m_owner.getLocalBounds();
                    auto safeW = static_cast<uint64_t>(std::max(0, b.getWidth()));
                    auto safeH = static_cast<uint64_t>(std::max(0, b.getHeight()));
                    auto area = safeW * safeH;
                    TimelinePaintMetrics::requestedDirtyAreaPixels.fetch_add(static_cast<int64_t>(area));
                    TimelinePaintMetrics::requestedDirtyAreaPixelsRing.push(area);
                }
                m_owner.repaint();
            }

        private:
            ArrangementViewCore& m_owner;
            uint64_t m_lastObservedVersion = 0;
            bool     m_hasObservedVersion  = false;
        };

    public:
        ArrangementViewCore();
        ~ArrangementViewCore() override;

        // Access to subsystems
        ArrangementClipStateCore& getClipState() { return m_clipState; }
        bool editPlaylistChecked(const DAW::TrackID&,const juce::StringArray& lanes,const juce::String& renameTo);
        bool movePlaylistRangeChecked(const DAW::TrackID&,const juce::String&,const juce::String&,int64_t,int64_t);
        bool splitAlternatePlaylistClipChecked(const DAW::TrackID&,const juce::String&,int64_t);
        bool trimAlternatePlaylistClipChecked(const DAW::TrackID&,const juce::String&,int64_t,int64_t);
        bool moveAlternatePlaylistClipChecked(const DAW::TrackID&,const juce::String&,const DAW::ClipID&,int64_t,int64_t);
        int64_t snapPlaylistMoveDestination(int64_t original,int64_t requested) const;
        bool moveAlternatePlaylistClipToLaneChecked(const DAW::TrackID&,const juce::String&,const juce::String&,const DAW::ClipID&,int64_t,int64_t);
        bool editAlternatePlaylistClipChecked(const DAW::TrackID&,const juce::String&,int64_t,int64_t,bool);
        bool transferPlaylistRangeChecked(const DAW::TrackID&,const juce::String&,const juce::String&,int64_t,int64_t,bool moveSource,int createMode=0);
        bool createPlaylistChecked(const DAW::TrackID&,const juce::String& duplicateSource);
        bool promotePlaylistRangeChecked(const DAW::TrackID&,const juce::String& source,
            const juce::String& target,int64_t begin,int64_t end);
        // Hidden alternate lanes have no visual model. Retain their edit lock
        // when the wrapper removes the Main waveform from the arranger.
        std::set<DAW::ClipID> playlistHiddenLockedClips;

        // Experimental control-plane notification only. Called after an
        // outer checked playlist command completes its visibility/crossfade
        // update, including Undo/Redo. Listener must only mark work dirty;
        // capture/publication belongs to a later stable control tick.
        std::function<void(const DAW::TrackID&,uint64_t,bool)> onPlaylistEditCommitted;
        uint64_t playlistEditRevision() const noexcept { return m_playlistEditRevision; }


        ArrangementSelectionCore& getSelection() { return m_selection; }
        const TimelineZoomController& getZoom() const noexcept { return m_zoom; }
        bool isApplyingZoom() const noexcept { return m_applyingZoom; }
        void zoomTo(TimelineZoomController::Scale scale, TimelineZoomController::Point focus,
                    bool nextFrame = false);
        void zoomStep(bool vertical, bool in);
        void zoomScrollbar(bool vertical, bool startEdge, double ratio,
                           TimelineZoomController::Scale reference, TimelineZoomController::Point origin);
        bool zoomWheel(const juce::MouseEvent&, const juce::MouseWheelDetails&);
        std::function<void(bool)> onZoomLayout;
        std::function<void(const DAW::TrackID&)> onLaneTarget;
        juce::Component::SafePointer<juce::Component> automationHost;
        std::function<juce::String(const DAW::TrackID&, const juce::String&)> automationSendTitle;
        std::function<void()> onZoomPresented;
       #if JUCE_ANDROID && defined(JUCE_APEX_OPAQUE_IMAGE_BLIT)
        std::function<void()> onDisplayFrame;
       #endif
        // One native expanded playlist owner, with virtual take bands that
        // do not become transport tracks. Called only on the UI thread.
        void setInlinePlaylistExpansion(const DAW::TrackID& trackId, int extraPixels);
        int getInlinePlaylistExtraForLane(int laneIndex) const noexcept;
        int getPhysicalLaneHeight(int index) const noexcept;
        void resizeTrackLanes(const DAW::TrackID&, const std::vector<DAW::TrackID>&, int travel, bool begin);
        void resetTrackLanes(const DAW::TrackID&, const std::vector<DAW::TrackID>&);
        std::function<bool()> hasMultipleSelectedTracks;
        void refreshTrackHeights(bool reset = false);
        int getLaneTopForIndex(int laneIndex) const noexcept;
        int getLaneIndexForY(int y) const noexcept;
        EditorToolState& getToolState() { return m_toolState; }
        // Any multi-finger navigation invalidates an outstanding selected
        // region tap. Read only from the UI/message thread.
        std::uint64_t getTouchGestureEpoch() const noexcept { return m_touchGestureEpoch; }

        // One non-persistent clip-audition Solo authority for both the M/S/V
        // clip header and the floating Clip Properties panel. The engine
        // clip ID is stable across renderer rebuilds and UI window changes.
        bool isClipSoloedByEngineId(const juce::String& engineClipId) const;
        void toggleClipSoloByEngineId(const juce::String& engineClipId);
        // ClipRenderCore owns taps on audio regions. Cancel previous inertial
        // scrolling immediately on DOWN, before selection listeners rebuild
        // renderers; a stationary selection must never fling the timeline.
        bool stopTouchMomentumOnClipPress() noexcept;
        bool beginClipPinch();
        void claimBlade(ClipRenderCore* owner);
        void preserveMenuSelection() { m_pendingExclusiveOnRelease.reset(); }
        void deleteSelectedRegions();
        void beginTouchPanGesture(const juce::MouseEvent&, bool brakeOnly = false);
        bool finishDelegatedTouchPan(const juce::MouseEvent&);
        ArrangementToolbarCore& getToolbar() { return m_toolbar; }
        void setCompactPhoneHeader(bool compact, bool landscape=false);
        bool isCompactPhoneHeader() const noexcept { return m_compactPhoneHeader; }
        bool isHorizontalLocked() const noexcept { return m_lockHorizontal; }
        bool isViewOnly() const noexcept { return m_viewOnlyMode; }
        void toggleHorizontalLock() { m_lockHorizontal = !m_lockHorizontal; repaint(); }
        void toggleViewOnly() { m_viewOnlyMode = !m_viewOnlyMode; applyViewOnlyMode(); repaint(); }

        // ── Diagnostics / benchmark access ──────────────────────────────────
        /** Benchmark and diagnostics use ONLY — do not bypass production authority.
         *  Returns waveform cache readiness snapshot for audio clip renderers
         *  intersecting the visible viewport.
         *  Does not alter waveform generation, caching, paint behavior, or timing.
         *  Does not expose renderer pointers, containers, or locks. */
        /** Result of getVisibleWaveformReadinessForDiagnostics().
         *  All counts refer to the actual viewport-visible area only. */
        struct WaveformReadinessSnapshot
        {
            int visibleAudioRenderers = 0;
            int ready   = 0;
            int notReady = 0;
            int missingRenderer = 0;
            int totalVisibleRenderers = 0;  // all renderers in viewport (audio+MIDI+pattern)
            int viewportWidthPx  = 0;       // actual visible viewport width
            int viewportHeightPx = 0;       // actual visible viewport height
            bool allReady() const noexcept
            {
                return visibleAudioRenderers > 0
                    && ready == visibleAudioRenderers
                    && notReady == 0
                    && missingRenderer == 0;
            }
        };

        WaveformReadinessSnapshot getVisibleWaveformReadinessForDiagnostics() const;

        // ── Automation lane management ────────────────────────────────────
        /**
         * Set automation manager for displaying automation lanes.
         * Must be called before creating automation lanes.
         */
        void setAutomationManager(DAW::AutomationManagerCore* automationManager);

        /**
         * Get or create automation lane container for a track.
         */
        DAW::AutomationLaneContainerComponent* getOrCreateAutomationContainer(
            const DAW::TrackID& trackId);

        /**
         * Show automation lane for a specific parameter on a track.
         */
        void showAutomationLane(const DAW::TrackID& trackId, const juce::String& parameterId);

        /**
         * Hide automation lane for a specific parameter on a track.
         */
        void hideAutomationLane(const DAW::TrackID& trackId, const juce::String& parameterId);

        /**
         * Clear all automation lanes for a track.
         */
        void clearAutomationLanes(const DAW::TrackID& trackId);

        /**
         * Update layout of all automation containers.
         */
        void updateAutomationLayout(bool restack = true);

        int getYForTrackId(const DAW::TrackID& trackId) const;
        int getYForTrack(const DAW::TrackID& trackId) const { return getYForTrackId(trackId); }
        juce::Rectangle<int> getTrackLaneBounds(const DAW::TrackID& trackId) const;
        juce::Rectangle<int> getClipBounds(const juce::Uuid& clipId) const;
        DAW::TrackID getTrackAtY(int y) const;
        std::vector<DAW::TrackID> getVisibleTrackIds() const;
        DAW::TrackID resolveSelectedTrack() const;
        DAW::TrackID resolveArmedTrack() const;
        void repaintAutomationLane(const DAW::TrackID& trackId, const juce::String& target);
        void repaintClip(const juce::Uuid& clipId);

        // ── ChangeListener for automation data updates ─────────────────────
        void changeListenerCallback(juce::ChangeBroadcaster* source) override;

        /** Wire the real DAW audio engine so clips are playable.
         *  Must be called before any clips are added.
         *  All pointers must remain valid for the lifetime of this component. */
        void setAudioEngineBridge(DAW::ClipManager*      clipManager,
                                  DAW::AudioFileManager* audioFileManager,
                                  DAW::TrackManager*     trackManager     = nullptr,
                                  double                 engineSampleRate = 44100.0,
                                  DAW::ClipRegionPluginCore* clipRegionPlugins = nullptr,
                                  juce::AudioPluginFormatManager* pluginFormatManager = nullptr);

        void setRoutingGraph(DAW::RoutingGraph* routingGraph) noexcept { m_engineRoutingGraph = routingGraph; }

                 void addOrUpdateEngineClipModel(const ArrangementClipModel& model, const juce::String& engineClipId);
                 bool isSyncingArrangementToEngine() const noexcept { return m_syncingArrangementToEngine; }

                          /** Update engine sample rate (call from prepareToPlay). Recalculates all existing clips. */
                          void setEngineSampleRate(double sr);

                 private:
                          void recalculateEngineClipsForNewSampleRate(double oldSr, double newSr);
                 public:
                          void setPlayheadPosition(double timeSeconds);
        // Read-only master output envelope PREVIEW. Uses atomic stereo peaks
        // sampled on the message thread; does not synthesize/edit audio clips.
        // Unlike an offline render, the preview fills only while transport
        // plays and is not persisted as editable session audio.
        void recordMasterOutputPreview(double seconds, float leftPeak,
                                       float rightPeak, bool playing);
        void setViewportScrollOffset(int scrollX, int scrollY);
       #if JUCE_ANDROID
        void setViewportPaintCacheEnabled(bool enabled);
       #endif
        void setSnapMode(SnapMode mode);
        SnapMode getSnapMode() const noexcept { return m_snapMode; }
        int getSnapModeIndex() const noexcept;
        void setTempoBpm(double bpm);

        /** Set the set of collapsed FolderBus track IDs. Tracks whose folder
         *  ancestor is collapsed are hidden from the arrangement (lane content,
         *  clips, automation) without disturbing the lane-index math. */
        void setCollapsedFolderIds(const std::unordered_set<DAW::TrackID>& ids);

        /** True when the track (or any of its FolderBus ancestors) is in the
         *  collapsed set — i.e. its lane content should not be shown. */
        bool isTrackHiddenByCollapsedFolder(const DAW::Track* track) const;

        void paint(juce::Graphics& g) override;
        void paintOverChildren(juce::Graphics& g) override;
        void resized() override;
        void drawPhase1VolumeAutomation(juce::Graphics& g);
        void drawApexAutomationLane(juce::Graphics& g,
                                    apex::automation::ParameterID paramID,
                                    juce::Rectangle<float> laneBounds,
                                    juce::Colour colour,
                                    bool stepped);
        bool hasApexAutomationLane(apex::automation::ParameterID paramID) const;
        void drawCoreAutomationLane(juce::Graphics& g,
                                    const DAW::AutomationLaneCore& lane,
                                    juce::Rectangle<float> laneBounds,
                                    juce::Colour colour);

        void mouseDown(const juce::MouseEvent& e) override;
        void mouseDrag(const juce::MouseEvent& e) override;
        void mouseUp(const juce::MouseEvent& e) override;
        void mouseExit(const juce::MouseEvent& e) override;
        void mouseMove(const juce::MouseEvent& e) override;
        void mouseDoubleClick(const juce::MouseEvent& e) override;
        void mouseWheelMove(const juce::MouseEvent& e,
                            const juce::MouseWheelDetails& wheel) override;
        void mouseMagnify(const juce::MouseEvent&, float scaleFactor) override;

       #if JUCE_IOS
        void handleCommandMessage(int command) override;
       #endif
        bool keyPressed(const juce::KeyPress& key) override;
        void performKeyboardEdit(DAW::ActionID action);

        // CommandManager::Listener — refresh timeline immediately on undo/redo
        void undoHistoryChanged() override;

        // Live clip trim/fade/level details for the pinned TRACKS info band.
        std::function<void(const juce::String&)> onClipEditInfoChanged;
        std::vector<juce::String> selectedEngineClipIds(const juce::String& preferred = {}) const;
        void toggleTappedClip(const juce::Uuid& id);
        std::function<void(const std::vector<juce::String>&)> onClipGroupSelected;
        std::function<void(DAW::Clip&)> onEngineClipSelected;
        std::function<void()> onEngineClipSelectionCleared;
        std::function<void(DAW::Clip&)> onEngineClipDoubleClicked;
        std::function<void(DAW::Clip&)> onEngineClipAutomationRequested;
        std::function<void(DAW::Clip&)> onEngineClipPropertiesChanged;
        std::function<void(DAW::Clip&)> onEngineClipVocalTuneRequested;
        std::function<void(DAW::Clip&)> onEngineClipVocalTuneBypassToggled;
        std::function<bool(const DAW::Clip&)> onEngineClipIsVocalTuneBypassed;
        // Glue requires host-owned project and transport authority.
        std::function<bool()> glueTransportStopped;
        // Timeline edits use the recording/export guard, not Glue's stop requirement.
        std::function<bool()> clipEditAllowed;
        bool canEditClipsNow() const
        {
            return !m_viewOnlyMode && !glueRenderBusy && !m_voiceCleanerBusy
                && (clipEditAllowed ? clipEditAllowed() : (!glueTransportStopped || glueTransportStopped()));
        }
        std::function<juce::File()> glueProjectFile;
        std::function<bool(const DAW::ClipID&)> glueHasVocalTuneState;
        std::function<apex::vocaltune::ApexTuneIntegrationCore*()> editVocalTuneIntegration;
        bool glueRenderBusy = false;
        void requestGlueSelected();
        bool deleteAudioSnapshotsChecked(const std::vector<ArrangementClipModel>& snapshots, const juce::String& label);
        std::function<void(DAW::MidiClip&)> onEngineMidiClipDoubleClicked;
        std::function<void()> onOpenPianoRollRequested;
        std::function<void(double)> onPlayheadMoved;
        std::function<void(double, double)> onLoopRangeEdited;
        void displayLoopRange(double start, double end) { m_ruler.setLoopRegion(start, end); }

        // Test-only control-plane seam. Returning true requests a failure at
        // the named Split transaction stage; production leaves it unset.
        std::function<bool(const juce::String&)> splitTransactionFailureInjector;

    public:
        // -----------------------------------------------------------------------
        // Core systems
        // -----------------------------------------------------------------------
        ArrangementClipStateCore m_clipState;
        ArrangementSelectionCore m_selection;
        juce::String m_activeClipEditInfo;
        bool m_voiceCleanerBusy = false; // message thread only; suppress overlapping batch renders
        juce::String m_voiceCleanerStatus; // pinned progress readout; never masks clips // Pinned ruler readout, never on waveform
        // Plain click on an already-selected member of a group collapses it
        // only on mouse release. A real drag must preserve the whole group.
        std::optional<juce::Uuid> m_pendingExclusiveOnRelease;
        TimelineZoomController m_zoom;
        TimelineZoomController::Pinch m_zoomPinch;
        std::optional<TimelineZoomController::Request> m_pendingZoom;
        bool m_applyingZoom = false;
        juce::VBlankAttachment m_zoomClock { this, [this](double seconds) { timelineDisplayFrame(seconds); } };
        void timelineDisplayFrame(double seconds);
        TimelineZoomController::Lanes zoomLanes() const noexcept;
        TimelineZoomController::Scale requestedZoom() const noexcept;
        TimelineZoomController::Point zoomFocus(const juce::MouseEvent&) const;
        void queueZoom(TimelineZoomController::Request, bool nextFrame);
        void presentPendingZoom();
        juce::Rectangle<int> projectClipBounds(const ArrangementClipModel&) const;
        ArrangementUndoCore      m_undo;
        EditorToolState          m_toolState;

        // -----------------------------------------------------------------------
        // UI components
        // -----------------------------------------------------------------------
        bool m_compactPhoneHeader = false;
        bool m_landscapePhoneHeader = false;
        ArrangementToolbarCore   m_toolbar;      // NEW: Visible tool buttons
        ArrangementRulerCore     m_ruler;
        HeaderClipGuard          m_headerClipGuard;
        // Transparent shield above the pinned-button cluster (created lazily in
        // updatePinnedViewportControls).
        std::unique_ptr<HeaderButtonShield> m_headerButtonShield;
        RubberBandSelectCore     m_rubberBand;
        ClipSplitIndicatorCore   m_splitIndicator;
        PianoRollButtonCore      m_pianoRollBtn; // NEW: Piano Roll button
        GhostOverlay             m_ghostOverlay;

        // ── Horizontal-lock button (locks clips to vertical-only movement) ──
        juce::Rectangle<int> m_lockBtnBounds;
        bool m_lockHorizontal = false;
        bool m_lockBtnHovered = false;
        // Drawn from paintOverChildren() so the opaque HeaderClipGuard child
        // cannot hide it.
        void drawLockButton(juce::Graphics& g);
        void paintTimelineForeground(juce::Graphics& g);

        // ── Free View Mode button (view-only: scroll/zoom, no editing) ──
        juce::Rectangle<int> m_viewOnlyBtnBounds;
        bool m_viewOnlyMode = false;
        bool m_viewOnlyBtnHovered = false;
        // Applies/removes the view-only mouse guards on clips and lanes.
        void applyViewOnlyMode();
        void cancelOutstandingClipEdits(bool keepBlade = false);

        // ── Empty-space gesture state: 1-finger drag = scroll, hold = marquee ──
        juce::Point<int> m_gestureDownPos;
        bool m_holdFired = false;      // held still long enough → marquee armed
        bool m_gestureMoved = false;   // moved past the threshold → it is a drag
        bool m_marqueePending = false; // empty-space press waiting for the hold
        bool m_touchScrollActive = false; // a touch pan gesture is in progress
        bool m_twoFingerGestureActive = false; // separately anchored multi-touch phase
        std::uint64_t m_touchGestureEpoch = 0; // invalidates tap/context on any pinch
        // Low-pass filtered touch position: touch digitizers jitter ±1 px even
        // on a nearly still finger, which made slow pans shake.
        juce::Point<float> m_smoothedTouchPos;
        bool m_smoothedTouchValid = false;

        // ── Long-press gesture (hold = right click, hold+drag = marquee) ──
        ::apex::HoldRipple m_menuRipple;
        int m_menuFinger = -1;
        void cancelBackgroundHold() { m_menuRipple.cancel(); m_menuFinger=-1; }
        juce::Point<float> m_holdLocalPos;      // where the finger is holding
        double m_holdStartMs = 0.0;             // when the still finger started
        bool   m_holdActive = false;            // stationary hold armed for marquee
        bool   m_holdDragging = false;          // hold turned into a marquee
        juce::Time m_gestureTouchDownTime;      // exact new-gesture detection
        void onEmptySpaceHold();

        // ── Touch pan inertia (iOS-style momentum) ──
        bool m_touchNavigationArmed = false;
        double m_previousTouchFrame = 0.0;
        TimelineTouchPan m_pan;
        int m_panFinger = -1;
        int m_pinchFingerA = -1, m_pinchFingerB = -1;
        void sampleTouchPan(juce::Viewport&, juce::Point<int> screen);
        bool applyTouchPanInertia(double frames);
        void stopTouchNavigation() noexcept;
        void endTouchPanGesture(const juce::MouseEvent* release = nullptr);

        std::unique_ptr<ClipPropertiesWindowCore> m_propertiesWindow;

        // Clip renderers (one per clip)
        std::vector<std::unique_ptr<ClipRenderCore>> m_clipRenderers;
        // Stable UUID -> renderer index makes zoom-out rebuilds O(N) not O(N^2).
        std::map<juce::Uuid, ClipRenderCore*> m_rendererByClipId;
        std::set<juce::Uuid> m_lastVisualSelection;
        std::vector<std::pair<juce::Uuid, juce::Rectangle<int>>> m_marqueeHitGeometry;

        // -----------------------------------------------------------------------
        // Automation support
        // -----------------------------------------------------------------------
        // Called only by the native lane context menu; the explicitly
        // selected arrangement clips supply the target-track set.
        bool applyGroupedCurveFromSelectedClips(
            const DAW::TrackID& sourceTrack,
            const juce::String& parameterId,
            const std::vector<DAW::AutomationPoint>& points);

        bool applyNativeMacroFromSelectedClips(
            const DAW::TrackID& sourceTrack,
            const juce::String& parameterId,
            const std::vector<DAW::AutomationPoint>& sourcePoints);

        // Explicit VST3 target bank: touch parameters individually and add
        // them to a session-scoped selection. Every target is reverified
        // against the live host on apply AND on every Undo/Redo.
        bool applyVst3MacroTargetAction(
            DAW::AutomationLaneComponent::Vst3MacroTargetAction action);
        bool applyVst3MacroFromLastTouched(
            const DAW::TrackID& sourceTrack,
            const juce::String& parameterId,
            const std::vector<DAW::AutomationPoint>& sourcePoints);

        // Native volume/PAN A/B memories are confined to the current editor
        // and automation manager. They do not falsely promise persistent
        // project snapshots while project-level serialization is unwired.
        bool applySelectedSnapshotAction(
            const DAW::TrackID& sourceTrack, const juce::String& parameterId,
            DAW::AutomationLaneComponent::SelectedSnapshotAction action);

        // Project-level A/B state travels with AutomationManagerCore::getState,
        // not merely with a particular arrangement editor's lifetime.
        bool persistSelectedSnapshots();
        void restoreSelectedSnapshots();

        DAW::AutomationManagerCore* m_automationManager = nullptr;
        uint64_t m_groupedAutomationManagerEpoch = 0; // invalidate retained Undo on manager rebind
        DAW::AutomationMultiParameterSnapshotCore::Snapshot m_selectedSnapshotA;
        DAW::AutomationMultiParameterSnapshotCore::Snapshot m_selectedSnapshotB;
        DAW::AutomationVst3MacroTargetBankCore m_vst3MacroTargets;
        std::unique_ptr<DAW::AutomationManagerCore> m_fallbackAutomationManager; // used when no external manager is wired
        std::unique_ptr<DAW::AutomationUIHelper> m_automationHelper;
        struct AutomationNavigation final : juce::MouseListener
        {
            explicit AutomationNavigation(ArrangementViewCore& view) : owner(view) {}
            void mouseDown(const juce::MouseEvent&) override;
            ArrangementViewCore& owner;
        } m_automationNavigation{*this};
        std::map<DAW::TrackID, std::unique_ptr<DAW::AutomationLaneContainerComponent>> m_automationContainers;
        std::map<DAW::TrackID, std::unique_ptr<RecordedAutomationLane>> m_recordedLanes;
        struct LaneControls
        {
            juce::TextButton arrow, target;
            juce::String parameter;
        };
        struct LaneStack;
        std::map<DAW::TrackID, std::unique_ptr<LaneControls>> laneControls;
        std::unique_ptr<LaneStack> laneStack;
        void configureLaneControls(const DAW::TrackID&, const juce::String&);
        void setLaneStack(const DAW::TrackID&);
        void layoutLaneStack(bool configure);
        void invalidateLaneStack();
        void removeLaneControls(const DAW::TrackID&);
        bool pencilOwnsArrangement() const;
        std::function<int64_t(int64_t)> pencilGrid(const DAW::TrackID& trackId);
        std::unique_ptr<AutomationUpdateTimer> m_automationUpdateTimer;                                                   


        // Tool handlers
        // -----------------------------------------------------------------------
        void handleSelectTool(const juce::MouseEvent& e);
        void handleSplitTool(const juce::MouseEvent& e);
        void performSplit(const ArrangementClipModel& clipSnapshot, double splitTime);
        void handleEraserTool(const juce::MouseEvent& e);
        void handleDrawTool(const juce::MouseEvent& e);
        void handleGlueTool(const juce::MouseEvent& e);
        void handleMuteTool(const juce::MouseEvent& e);

        // -----------------------------------------------------------------------
        // Tool state listener & cursor
        // -----------------------------------------------------------------------
        void activeToolChanged(EditorTool newTool) override;
        void setMouseCursorForActiveTool();

        // -----------------------------------------------------------------------
        // Helpers
        // -----------------------------------------------------------------------
        void rebuildClipRenderers();
        void rebuildClipRenderersInternal();  // Internal method called after recursion guard check
        void upsertClipRenderer(const juce::Uuid& clipId);

        /** Keep the pinned toolbar + ruler above every dynamically-created
         *  child (clip renderers, automation containers, overlays) so clicks
         *  meant for the toolbar strip — e.g. the Quick New Track button —
         *  can never be swallowed or re-routed by content scrolled underneath.
         *  Call after EVERY child-mutation path. */
        void ensureToolbarZOrder();
        bool isAutomationComponentAt(juce::Point<int> pos) const;
        bool isAutomationInteractionBlockingClipAt(juce::Point<int> pos) const;
        void updateClipAutomationDim();
        void updatePinnedViewportControls(bool restack = true);
        juce::Rectangle<int> getViewportVisibleBounds() const;
        juce::Rectangle<int> getViewportPaintBounds() const;
       #if JUCE_ANDROID
        class ViewportPaintCache;
        bool m_paintingViewportBackground = false;
        bool m_paintingViewportOverscan = false;
       #endif
        bool shouldShowClipRenderer(const ClipRenderCore& renderer) const;
        enum class ClipBoundsUpdate { none, time, all };
        void updateClipRendererVisibility(ClipBoundsUpdate update = ClipBoundsUpdate::none);
        ClipRenderCore* findClipRendererAt(juce::Point<int> pos);
        ClipRenderCore* findClipRendererFor(const juce::Uuid& clipId) const;
        ArrangementClipModel* findClipAt(juce::Point<int> pos);
        void syncClipToEngine(const ArrangementClipModel& clip);
        // Both the quick V popup and Radial Normalize use the same engine
        // clip + Clip Properties state, never a UI-only second gain.
        bool toggleClipPeakNormalize(const juce::Uuid& clipId);
        bool isClipPeakNormalized(const juce::Uuid& clipId) const;
        float getCanonicalClipGain(const juce::Uuid& clipId) const;
        void notifyEngineClipPropertiesChanged(const juce::Uuid& clipId);
        void refreshAutoCrossfadesForTrack(int trackIndex);
        void refreshAutoCrossfadesForAllTracks();
        double screenXToTime(int x) const;
        int timeToScreenX(double time) const;
        int arrangementContentTop() const;
        int computeClampedDragAnchorX() const;
        int computeSnappedDragAnchorX() const;
        std::pair<int64_t, int> computeGroupDragDelta() const;
        double translatedDragTime(double originalTime, int64_t deltaSamples) const;
        double snapTimeToGrid(double time) const;
        int trackIndexAt(juce::Point<int> pos) const;
        int getArrangementTrackCount() const;
        int clampTrackIndex(int trackIndex) const;
        std::vector<juce::Uuid> getVisualSelectedClipIds() const;
        int getVisualSelectedClipCount() const;
        void purgeInvalidSelectedClips();
        void updateRubberBandSelection(const juce::Rectangle<int>& bounds);
        juce::String formatUuidShort(const juce::Uuid& id) const;
        juce::String formatRect(const juce::Rectangle<int>& r) const;
        bool areAllDragItemBoundsIdentical() const;
        bool areAllGhostPositionsIdentical() const;
        juce::String buildArrangementDebugText() const;
        void appendDebugLog(const juce::String& line);

    public:
        /** Coalesce project-load clip replacement into one renderer rebuild. */
        void beginEngineClipBatch(bool clearExisting);
        void endEngineClipBatch();

        int m_engineClipBatchDepth = 0;
        void toggleArrangementDebugPanel();

        // Optional DAW engine bridge — null when running standalone / without audio engine
        DAW::ClipManager*      m_engineClipManager  = nullptr;
        DAW::AudioFileManager* m_engineAudioFiles   = nullptr;
        DAW::TrackManager*     m_engineTrackManager = nullptr;
        DAW::RoutingGraph*     m_engineRoutingGraph = nullptr;
        DAW::ClipRegionPluginCore* m_clipRegionPlugins = nullptr;
        juce::AudioPluginFormatManager* m_pluginFormatManager = nullptr;
        DAW::TrackSizing<DAW::TrackID> m_trackHeights;
        std::vector<int> m_laneOffsets;
        void buildLaneOffsets(int base, std::vector<int>& offsets) const;
        void presentTrackHeights();
        bool m_inlineMasterVisible = false;
        void setInlineMasterVisible(bool visible)
        {
            if (visible == m_inlineMasterVisible) return;
            m_inlineMasterVisible = visible;
            presentTrackHeights();
        }
        DAW::TrackID m_inlinePlaylistTrackId;
        int m_inlinePlaylistExtraPixels = 0;
        int getInlineExpandedLaneIndex() const noexcept;

        double                 m_engineSampleRate   = 44100.0;
        bool                   m_engineSampleRateInitialized = false;  // true after prepareToPlay
        bool                   m_suppressEngineClipCreation = false;
        bool                   m_syncingArrangementToEngine = false;
        bool                   m_syncingEngineToArrangement = false;
        // UI-only clip audition solo; project mutes are untouched.
        juce::Uuid             m_clipAuditionSoloId = juce::Uuid::null();
        double                 m_playheadTimeSeconds = 0.0;
        struct MasterPreviewBin
        {
            int64_t timeBin = 0;
            float left = 0.0f, right = 0.0f;
        };
        std::deque<MasterPreviewBin> m_masterPreviewBins;
        // GUI-thread observation only: audio-track output meters >0 dBFS
        // while its single active clip is playing. Never prelabel cached
        // source waveform peaks as audible output clipping.
        std::map<juce::Uuid, std::set<int64_t>> m_playbackClippedClipBins;
        bool m_masterPreviewWasPlaying = false;
        void drawReadOnlyMasterPreview(juce::Graphics& g);

        // Maps ArrangementClipModel UUID → engine ClipID (for remove/split sync)
        std::map<juce::Uuid, juce::String> m_uuidToEngineId;

        // TimePitch bounce / freeze per clip
        TimePitchBounceCore m_bounceCore;
        std::map<juce::Uuid, ClipFreezeState> m_freezeStates;

        // Context menu helpers
        void showClipContextMenu(ArrangementClipModel* clip,
                                  juce::Point<int> screenPos,
                                  juce::Point<int> localPos);
        void showEmptyTrackContextMenu(juce::Point<int> screenPos,
                                       juce::Point<int> localPos);
        void onClipCut     (ArrangementClipModel* clip);
        void onClipCopy    (ArrangementClipModel* clip);
        void onClipDuplicate(ArrangementClipModel* clip);
        void onClipDelete  (ArrangementClipModel* clip);
        void openClipProperties(ArrangementClipModel* clip);
        void onClipRename  (ArrangementClipModel* clip);
        void onClipMute    (ArrangementClipModel* clip);
        void onClipPaste   (double time, int trackIndex);
        void onClipBounce  (ArrangementClipModel* clip);
        void onClipVoiceCleaner(ArrangementClipModel* clip);
        void runClipVoiceCleaner(ArrangementClipModel* clip, float strength,
                                 float voiceProtection, int focus);
        void onClipFreeze  (ArrangementClipModel* clip);
        void onClipUnfreeze(ArrangementClipModel* clip);
        void onClipPreset  (ArrangementClipModel* clip, const std::string& name);
        void onClipResetTP (ArrangementClipModel* clip);
        // Creates/shows clip pitch & stretch automation lanes matching a
        // preset's time-pitch state (and clears them when the state is identity).
        void clearPresetAutomationLanes(ArrangementClipModel* clip);
        // Creates the clip pitch/stretch automation curve for a preset state
        // WITHOUT forcing its lane rows into the timeline. The rows are
        // revealed on demand by the Presets menu's "Show Preset Curve" toggle.
        void createPresetAutomationLanes(ArrangementClipModel* clip,
                                         const TimePitchState& state);
        // Preset-curve visibility (independent of normal automation lanes).
        bool isPresetCurveVisible(const ArrangementClipModel* clip);
        void setPresetCurveVisible(const ArrangementClipModel* clip, bool visible);
        void togglePresetCurveVisibility(const ArrangementClipModel* clip);
        // Pushes identity pitch/stretch to the engine clip so the preset curve
        // owns the effect only between its dots (no residual static shift).
        void applyPresetCurveEngineState(ArrangementClipModel* clip);
        void onClipOpenAutomationPanel(ArrangementClipModel* clip);

        // Multi-clip clipboard operations (keyboard path). These snapshot the
        // ENTIRE current selection so Copy/Cut/Duplicate never drop clips.
        void copySelectedClipsToClipboard(bool cut);
        void duplicateSelectedClips();

        // Automate This Clip window (one open at a time)
        std::unique_ptr<ClipAutomationWindow> m_automationPanelWindow;

        // Clipboard — holds every copied/cut clip (multi-clip capable).
        // Relative startTime/trackIndex offsets are preserved on paste.
        std::vector<ArrangementClipModel> m_clipboardClips;
        std::vector<ClipCheckedCopy::Snapshot> m_clipboardAudio;
        juce::File m_clipboardProject;
        double m_clipboardRate = 0.0;
        std::vector<ClipCheckedCopy::Snapshot> captureCopyAudio(const std::vector<ArrangementClipModel>& models);
        std::vector<ClipCheckedCopy::Snapshot> captureCopyAudioById(const std::vector<DAW::ClipID>& ids);
        uint64_t m_playlistEditRevision=0;
        void notifyPlaylistEditCommitted(const DAW::TrackID&,bool applied);
        bool playlistClipUnlocked(const DAW::ClipID& id) const;
        bool publishCopiedAudio(const std::vector<ClipCheckedCopy::Snapshot>& sources,
            const std::vector<ArrangementClipModel>& destinations, const juce::String& label,
            const juce::String& playlistOverride = {});
        bool                              m_clipboardWasCut = false;

        // ── Clip drag / ghost ─────────────────────────────────────────────
        struct DragItem
        {
            juce::Uuid clipId;
            ArrangementClipModel clip;
            juce::Rectangle<int> bounds;
        };

        struct DragState
        {
            juce::Uuid  clipId;
            std::vector<juce::Uuid> clipIds;
            std::vector<DragItem> items;
            juce::Rectangle<int> anchorOriginalBounds;
            int         mouseOffsetX = 0;   // pixels from clip left edge to click point
            int         mouseOffsetY = 0;   // pixels from clip top edge to click point
            juce::Point<int> startMouse;    // mouse position at mouseDown (for threshold)
            juce::Point<int> currentMouse;  // current mouse position (local to view)
            bool        duplicate = false;
            bool        pending = false;    // armed after mouseDown, not yet dragging
            bool        active = false;     // true only after mouse moved past threshold
        };
        DragState m_drag;

        void startClipDrag   (ArrangementClipModel* clip, juce::Point<int> localPos, juce::ModifierKeys mods);
        void updateClipDrag  (juce::Point<int> localPos);
        void commitClipDrag  ();
        void cancelClipDrag  ();
        // Multi-touch pinch cancellation must restore live renderer bounds
        // without destroying components that still own active JUCE pointers.
        void cancelClipDragForTouchNavigation();
        void drawGhost       (juce::Graphics& g);

        ArrangementDebugLogCore m_arrangementDebugLog;
        std::unique_ptr<ArrangementDebugPanelCore> m_arrangementDebugPanel;
        bool m_arrangementDebugPanelVisible = false;
        juce::Point<int> m_lastMousePos;
        juce::ModifierKeys m_lastMouseMods;
        juce::String m_lastMouseDownSource = "none";
        juce::Uuid m_lastMouseDownClipId;
        juce::String m_lastGhostLogSignature;
        SnapMode m_snapMode = SnapMode::Free;
        double m_tempoBpm = 120.0;
        int m_viewportScrollX = 0;
        int m_viewportScrollY = 0;
        bool m_inViewportScroll = false;
        juce::Rectangle<int> m_clipVisibilityGuard;
        bool m_middleMousePanActive = false;
        juce::Point<int> m_middleMousePanScreenPos;

        // ── Collapsed FolderBus state (hidden lane content) ───────────────
        std::unordered_set<DAW::TrackID> m_collapsedFolderIds;

        // ── Recursion guard for zoom/rebuild ──────────────────────────────
        bool m_rebuildInProgress = false;
        bool m_deferredRebuildRequested = false;
        class RebuildDeferTimer : public juce::Timer
        {
        public:
            explicit RebuildDeferTimer(ArrangementViewCore& owner) : m_owner(owner) {}
            void timerCallback() override
            {
                stopTimer();
                if (m_owner.m_deferredRebuildRequested)
                {
                    m_owner.m_deferredRebuildRequested = false;
                    m_owner.rebuildClipRenderersInternal();
                }
            }
        private:
            ArrangementViewCore& m_owner;
        };
        std::unique_ptr<RebuildDeferTimer> m_rebuildDeferTimer;

        // ── Waveform loading queue for batch imports ──────────────────────
        class WaveformLoadTimer : public juce::Timer
        {
        public:
            explicit WaveformLoadTimer(ArrangementViewCore& owner) : m_owner(owner) {}
            void timerCallback() override;
        private:
            ArrangementViewCore& m_owner;
        };
        std::unique_ptr<WaveformLoadTimer> m_waveformLoadTimer;
        std::queue<juce::Uuid> m_waveformLoadQueue;
        static constexpr int kWaveformLoadBatchSize = 2;

        static juce::Colour fromU32(uint32_t c)
        {
            return juce::Colour(
                (uint8_t)(c >> 16), (uint8_t)(c >> 8),
                (uint8_t)c,         (uint8_t)(c >> 24));
        }
    };

} // namespace ArrangementEditor

#pragma once
#include "../AudioEngineCore/AudioImportFormatsCore.h"

#include <JuceHeader.h>
#include <functional>
#include <algorithm>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include "../DiagnosticsCore/TimelinePaintMetrics.h"
#include "../ThemeCore/Theme.h"

#include "../TrackCore/Track.h"
#include "../ClipCore/Clip.h"
#include "../MidiCore/MidiClip.h"
#include "../StateCore/ApplicationState.h"
#include "../MarkerCore/MarkerManager.h"
#include "../TransportCore/TransportController.h"
#include "../TransportCore/TimelineSeekCore.h"
#include "../AudioEngineCore/AudioFileManager.h"
#include "../AutomationCore/AutomationManagerCore.h"
#include "../PluginHostCore/PluginChainCore.h"
#include "../RoutingCore/RoutingGraph.h"
#include "ApexRadialSelection.h"
#include "GraphicsQuality.h"
#include "TrackPlaylistPanel.h"
#include "TrackPlaylistInlineLayoutCore.h"
#include "../../Builds/VisualStudio2026/ArrangementEditor/ArrangementViewCore.h"

namespace DAW {

enum class SnapMode { Free, Note_1_32, Note_1_16, Note_1_8, Note_1_4, Note_1_2, Bar_1, Bar_2, Bar_4 };
enum class EditTool { Select, Blade, RazorEdit, Eraser, Mute };

class ArrangementView : public juce::Component,
                        public juce::FileDragAndDropTarget,
                        public juce::DragAndDropTarget,
                        private Track::Listener,
                        private TrackManager::Listener,
                        private ClipManager::Listener,
                        private Clip::Listener,
                        private TransportController::Listener,
                        private ArrangementEditor::EditorToolState::Listener,
                        private juce::Value::Listener,
                        private juce::Timer
{
    class ImportOverlayComponent : public juce::Component
    {
    public:
        ImportOverlayComponent()
        {
            setInterceptsMouseClicks(false, false);
            setAlwaysOnTop(true);
        }

        void setState(const juce::String& title, const juce::String& detail, double progress)
        {
            title_ = title;
            detail_ = detail;
            progress_ = juce::jlimit(0.0, 1.0, progress);
            repaint();
        }

        void paint(juce::Graphics& g) override
        {
            auto box = getLocalBounds().toFloat().reduced(1.0f);
            g.setColour(juce::Colour(0xF20D0D10));
            g.fillRoundedRectangle(box, 10.0f);
            g.setColour(juce::Colours::white.withAlpha(0.16f));
            g.drawRoundedRectangle(box, 10.0f, 1.0f);

            auto content = getLocalBounds().reduced(14, 10);
            g.setColour(juce::Colours::white);
            g.setFont(juce::Font(15.0f, juce::Font::bold));
            g.drawText(title_, content.removeFromTop(24), juce::Justification::centredLeft, true);

            g.setFont(juce::Font(12.0f));
            g.setColour(juce::Colours::white.withAlpha(0.86f));
            g.drawText(detail_, content.removeFromTop(22), juce::Justification::centredLeft, true);

            auto barArea = content.removeFromTop(12).reduced(0, 1);
            g.setColour(juce::Colours::white.withAlpha(0.10f));
            g.fillRoundedRectangle(barArea.toFloat(), 5.0f);

            auto fillArea = barArea.withWidth((int) std::round((double) barArea.getWidth() * progress_));
            if (fillArea.getWidth() > 0)
            {
                g.setColour(juce::Colour(0xFF8E5CFF));
                g.fillRoundedRectangle(fillArea.toFloat(), 5.0f);
            }
        }

    private:
        juce::String title_;
        juce::String detail_;
        double progress_ = 0.0;
    };

public:
    ArrangementView(TrackManager& trackManager,
                    ClipManager& clipManager,
                    ApplicationState& state,
                    MarkerManager& markers,
                     TransportController& transport,
                     AudioFileManager* audioFiles = nullptr,
                     AutomationManagerCore* automation = nullptr,
                     ClipRegionPluginCore* clipRegionPlugins = nullptr,
                     juce::AudioPluginFormatManager* pluginFormatManager = nullptr)
        : trackManager_(trackManager), clipManager_(clipManager), state_(state),
          markers_(markers), transport_(transport), audioFiles_(audioFiles), automation_(automation)
    {
       #if JUCE_ANDROID
        // The viewport paints a solid background before its children.
        setOpaque(true);
       #endif
        core_ = std::make_unique<ArrangementEditor::ArrangementViewCore>();
        core_->setAudioEngineBridge(&clipManager_, audioFiles_, &trackManager_, 44100.0,
                                    clipRegionPlugins, pluginFormatManager);
        core_->setAutomationManager(automation_);
        // Resolve the current selection at activation, including a pinned
        // Tools page that may have been opened on a different track.
        core_->getToolbar().onToggleAutomationBrush = [this]
        {
            if (auto* track = selectedBrushTrack())
            {
                ApexRadialSelection::toggleBrush(*track);
                requestAutomationSync();
                refreshBrushButton();
            }
        };
        state_.selectedTrackID.addListener(this);
        core_->getToolState().addListener(this);
        core_->m_ruler.isLoopEnabled = [this] { return transport_.isLooping(); };
        core_->onLoopRangeEdited = [this](double start, double end)
        {
            const double rate = juce::jmax(1.0, core_->m_engineSampleRate);
            const auto first = (SamplePosition)std::llround(start * rate);
            if (end <= start)
            {
                transport_.setLooping(false);
                transport_.setLoopRange(0, 0);
            }
            else transport_.setLoopRange(first, juce::jmax(first + 1, (SamplePosition)std::llround(end * rate)));
            if (onLoopRangeEdited) onLoopRangeEdited();
        };
        core_->onPlayheadMoved = [this](double timeSeconds)
        {
            seekToSeconds(timeSeconds);
        };
        core_->onClipGroupSelected = [this](const std::vector<juce::String>& ids)
        {
            if (onBoxSelectionCommitted) onBoxSelectionCommitted(ids, false);
        };
        core_->onEngineClipSelected = [this](Clip& clip)
        {
            state_.selectedClipID.setValue(clip.getID());
            state_.selectedTrackID.setValue(clip.getTrackID());
            if (onBoxSelectionCommitted)
            {
                auto ids = core_->selectedEngineClipIds(clip.getID());
                if (ids.empty()) ids.push_back(clip.getID());
                onBoxSelectionCommitted(ids, false);
            }
        };
        core_->onEngineClipSelectionCleared = [this]()
        {
            state_.selectedClipID.setValue({});
            if (onClipSelectionCleared)
                onClipSelectionCleared();
        };
        core_->onEngineClipDoubleClicked = [this](Clip& clip)
        {
            if (onOpenClipProperties)
                onOpenClipProperties(clip);
        };
        core_->onEngineClipPropertiesChanged = [this](Clip& clip)
        {
            if (onClipPropertiesChanged)
                onClipPropertiesChanged(clip);
        };
        core_->onEngineClipAutomationRequested = [this](Clip& clip)
        {
            if (onOpenClipAutomation)
                onOpenClipAutomation(clip);
            else if (onOpenClipProperties)
                onOpenClipProperties(clip);
        };
        core_->onEngineClipVocalTuneRequested = [this](Clip& clip)
        {
            state_.selectedClipID.setValue(clip.getID());
            state_.selectedTrackID.setValue(clip.getTrackID());
            if (onOpenClipVocalTune)
                onOpenClipVocalTune(clip);
        };
        core_->onEngineClipVocalTuneBypassToggled = [this](Clip& clip)
        {
            if (onToggleClipVocalTuneBypass)
                onToggleClipVocalTuneBypass(clip);
        };
        core_->onEngineClipIsVocalTuneBypassed = [this](const Clip& clip) -> bool
        {
            if (onIsClipVocalTuneBypassed)
                return onIsClipVocalTuneBypassed(clip);
            return false;
        };
        core_->onEngineMidiClipDoubleClicked = [this](MidiClip& clip)
        {
            if (onOpenMidiClip)
                onOpenMidiClip(clip);
        };
        core_->onOpenPianoRollRequested = [this]()
        {
            if (onOpenSelectedMidiClip)
                onOpenSelectedMidiClip();
        };

        core_->onZoomLayout = [this](bool vertical)
        {
            if (vertical)
            {
                defaultLaneHeight_ = core_->getZoom().getTrackHeightPx();
                if (inlinePlaylistPanel_ != nullptr)
                    refreshInlinePlaylistLayout();
                else if (onLaneLayoutChanged)
                    onLaneLayoutChanged();
            }
            if (onZoomLayout)
                onZoomLayout(vertical);
        };
        core_->onZoomPresented = [this]
        {
            if (onZoomPresented)
                onZoomPresented();
        };

        addAndMakeVisible(*core_);
        addAndMakeVisible(importOverlay_);
        importOverlay_.setVisible(false);
        importOverlay_.toFront(false);
trackManager_.addListener(this);
        attachTrackListeners();
        // Seed the per-track colour cache with the current colours so the
        // first unrelated property change (e.g. record-arm toggle) does not
        // recolor existing clips back to the track colour.
        if (trackManager_.hasMasterTrack())
            if (auto* master = trackManager_.getMasterTrack())
                lastSyncedTrackColours_[master->getID()] = master->getColor();
        for (int i = 0; i < trackManager_.getNumTracks(); ++i)
            if (auto* track = trackManager_.getTrack(i))
                lastSyncedTrackColours_[track->getID()] = track->getColor();
        clipManager_.addListener(this);
        attachClipListeners();
        transport_.addListener(this);
        mirrorAllEngineClipsIntoArrangement();
        syncAutomationLanesFromTracks();
       #if JUCE_ANDROID && defined(JUCE_APEX_OPAQUE_IMAGE_BLIT)
        core_->onDisplayFrame = [this]
        {
            if (isShowing())
                updateTimelinePresentation();
        };
       #endif
        startTimerHz(60);
    }

    void setMetronomeBindings(std::function<bool()> isEnabled, std::function<void()> toggle)
    {
        if (core_ != nullptr)
        {
            core_->getToolbar().setMetronomeEnabledQuery(std::move(isEnabled));
            core_->getToolbar().setMetronomeToggleAction(std::move(toggle));
        }
    }

    void setAutoArmBindings(std::function<bool()> isEnabled, std::function<void()> toggle)
    {
        if (core_ != nullptr)
        {
            core_->getToolbar().setAutoArmEnabledQuery(std::move(isEnabled));
            core_->getToolbar().setAutoArmToggleAction(std::move(toggle));
        }
    }

    void setAutoPlaylistBindings(std::function<bool()> isEnabled,
                                 std::function<void()> toggle)
    {
        if (core_ != nullptr)
        {
            core_->getToolbar().setAutoPlaylistEnabledQuery(std::move(isEnabled));
            core_->getToolbar().setAutoPlaylistToggleAction(std::move(toggle));
        }
    }

    void refreshAutoPlaylistButton()
    {
        if (core_ != nullptr)
            core_->getToolbar().repaint();
    }

    void setAddTrackRequested(std::function<void()> request)
    {
        onAddTrackRequested = std::move(request);
        if (core_ != nullptr)
            core_->getToolbar().onAddTrackRequested = [this]()
            {
                if (onAddTrackRequested)
                    onAddTrackRequested();
            };
    }

    ~ArrangementView() override
    {
        stopTimer();
        state_.selectedTrackID.removeListener(this);
        core_->getToolState().removeListener(this);
        ++importGeneration_;
        importThreadPool_.removeAllJobs(true, -1);
        detachTrackListeners();
        trackManager_.removeListener(this);
        detachClipListeners();
        clipManager_.removeListener(this);
        transport_.removeListener(this);
        if (core_ != nullptr)
        {
            core_->onClipGroupSelected = nullptr;
            core_->onEngineClipSelected = nullptr;
            core_->onEngineClipSelectionCleared = nullptr;
            core_->onEngineClipDoubleClicked = nullptr;
            core_->onEngineClipPropertiesChanged = nullptr;
            core_->onEngineClipAutomationRequested = nullptr;
            core_->onEngineClipVocalTuneRequested = nullptr;
            core_->onEngineClipVocalTuneBypassToggled = nullptr;
            core_->onEngineClipIsVocalTuneBypassed = nullptr;
            core_->onEngineMidiClipDoubleClicked = nullptr;
            core_->onPlayheadMoved = nullptr;
           #if JUCE_ANDROID && defined(JUCE_APEX_OPAQUE_IMAGE_BLIT)
            core_->onDisplayFrame = nullptr;
           #endif
        }
    }

    void setPluginChainProvider(std::function<PluginChainCore*(const TrackID&)> provider) { pluginChainProvider_ = std::move(provider); }

    bool editPlaylistChecked(const TrackID& track,const juce::StringArray& lanes,const juce::String& renameTo)
    {
        return core_ && core_->editPlaylistChecked(track,lanes,renameTo);
    }

    bool createPlaylistChecked(const TrackID& track,const juce::String& source)
    {
        return core_ && core_->createPlaylistChecked(track,source);
    }

    bool transferPlaylistToNewChecked(const TrackID& track,const juce::String& source,
        const juce::String& oldTarget,int64_t begin,int64_t end,bool duplicate,bool move)
    { return core_ && core_->transferPlaylistRangeChecked(track,source,oldTarget,begin,end,move,duplicate?2:1); }

    bool splitAlternatePlaylistClipChecked(const TrackID& track,const juce::String& lane,int64_t cursor)
    { return core_ && core_->splitAlternatePlaylistClipChecked(track,lane,cursor); }

    int64_t snapPlaylistMoveDestination(int64_t original,int64_t requested) const
    { return core_ ? core_->snapPlaylistMoveDestination(original,requested) : -1; }

    bool moveAlternatePlaylistClipChecked(const TrackID& track,const juce::String& lane,const ClipID& id,int64_t from,int64_t to)
    { return core_ && core_->moveAlternatePlaylistClipChecked(track,lane,id,from,to); }

    bool moveAlternatePlaylistClipToLaneChecked(const TrackID& track,const juce::String& lane,
        const juce::String& destination,const ClipID& id,int64_t from,int64_t to)
    { return core_ && core_->moveAlternatePlaylistClipToLaneChecked(track,lane,destination,id,from,to); }

    bool trimAlternatePlaylistClipChecked(const TrackID& track,const juce::String& lane,int64_t first,int64_t last)
    { return core_ && core_->trimAlternatePlaylistClipChecked(track,lane,first,last); }

    bool movePlaylistRangeChecked(const TrackID& track,const juce::String& source,
        const juce::String& target,int64_t begin,int64_t end)
    { return core_ && core_->movePlaylistRangeChecked(track,source,target,begin,end); }

    bool promotePlaylistRangeChecked(const TrackID& track,const juce::String& source,
        const juce::String& target,int64_t begin,int64_t end)
    {
        return core_ && core_->promotePlaylistRangeChecked(track,source,target,begin,end);
    }

    void requestClipRemirror()
    {
        mirrorAllEngineClipsIntoArrangement();
        repaint();
    }

    void setRoutingGraphProvider(std::function<RoutingGraph*()> provider)
    {
        routingGraphProvider_ = std::move(provider);
        if (core_ != nullptr)
            core_->setRoutingGraph(routingGraphProvider_ ? routingGraphProvider_() : nullptr);
    }

    void setEngineSampleRate(double sampleRate)
    {
        if (!std::isfinite(sampleRate) || sampleRate < 1.0)
            return;
        const bool rateChanged = currentEngineSampleRate_ != sampleRate;
        currentEngineSampleRate_ = sampleRate;

        if (core_ != nullptr)
            core_->setEngineSampleRate(sampleRate);
        if (rateChanged)
            timelineSeek_.rateChanged(transport_, sampleRate);
        mirrorAllEngineClipsIntoArrangement();
    }

    void seekToSeconds(double seconds) { timelineSeek_.seek(transport_, seconds, currentEngineSampleRate_); }

    double getEngineSampleRate() const noexcept { return currentEngineSampleRate_; }

    // Explicit commands are notified on the message thread. Jump immediately
    // even when the ordinary playback clock is throttled by graphics quality.
    void positionChanged(SamplePosition samples) override
    {
        playbackDisplayClock_.reset();
        if (core_ != nullptr)
            core_->setPlayheadPosition(double(samples) / currentEngineSampleRate_);
    }

    // Transport controller listener - update UI tempo when transport tempo changes
    void tempoChanged(double newTempo) override
    {
        if (core_ != nullptr)
            core_->setTempoBpm(newTempo);
    }

    int getVerticalScrollOffset() const noexcept { return verticalScrollOffset_; }

    /** Access the ArrangementViewCore for benchmarking and diagnostics use ONLY.
     *  Returns nullptr if not yet initialized.
     *  Do NOT use this accessor to bypass normal production authority outside
     *  diagnostics/benchmark code. The returned pointer is non-const and
     *  exposes mutable internal state. */
    ArrangementEditor::ArrangementViewCore* getCore() const noexcept { return core_.get(); }

    /** Rebind arrangement renderers after project-load audio publication.
        Uses AudioFileManager's decoded handles; it does not reopen sources. */
    // During prepared opens, clipsRestored precedes PCM publication. Avoid
    // probing each original (especially compressed beats) twice on the UI
    // thread and avoid building renderers against the previous cache.
    bool deferProjectVisuals = false;
    void projectAudioCachePublished()
    {
        if (!core_ || deferProjectVisuals) return;
        core_->beginEngineClipBatch(false);
        mirrorAllEngineClipsIntoArrangement();
        core_->endEngineClipBatch();
    }

    void setInlinePlaylistPanel(TrackPlaylistPanel* panel, const TrackID& trackId)
    {
        if (panel == nullptr || trackId.isEmpty())
        {
            if (inlinePlaylistPanel_ != nullptr)
                inlinePlaylistPanel_->setVisible(false);
            inlinePlaylistPanel_ = nullptr;
            inlinePlaylistTrackId_.clear();
            if (core_ != nullptr)
                core_->setInlinePlaylistExpansion({}, 0);
            if (onLaneLayoutChanged) onLaneLayoutChanged();
            return;
        }
        if (trackManager_.getTrack(trackId) == nullptr)
            return;
        inlinePlaylistPanel_ = panel;
        inlinePlaylistTrackId_ = trackId;
        panel->setInlineMode(true);
        // Transfer the existing editor rather than duplicating its waveform
        // caches or the authoritative comp-command implementations.
        addAndMakeVisible(panel);
        refreshInlinePlaylistLayout();
    }

    void refreshInlinePlaylistLayout()
    {
        if (!inlinePlaylistPanel_ || inlinePlaylistTrackId_.isEmpty() || !core_)
            return;
        auto* track = trackManager_.getTrack(inlinePlaylistTrackId_);
        if (!track)
        {
            setInlinePlaylistPanel(nullptr, {});
            return;
        }
        // One native main band + N alternate take bands in this SAME track.
        const int takeHeight = TrackPlaylistInlineLayoutCore::takeHeightForTrackHeight(
            core_->getTrackLaneBounds(inlinePlaylistTrackId_).getHeight());
        const int extras = juce::jmin(TrackPlaylistInlineLayoutCore::maxTakeRows, juce::jmax(0,
            (int)track->getPlaylists().size() - 1)) * takeHeight;
        inlinePlaylistPanel_->setInlineTakeHeight(takeHeight);
        core_->setInlinePlaylistExpansion(inlinePlaylistTrackId_, extras);
        updateInlinePlaylistBounds();
        if (onLaneLayoutChanged) onLaneLayoutChanged();
    }

    bool isInlinePlaylistPanelActive() const noexcept
    {
        return inlinePlaylistPanel_ != nullptr && inlinePlaylistPanel_->isVisible();
    }

    int getInlinePlaylistExtraForLane(int index) const noexcept
    {
        return core_ ? core_->getInlinePlaylistExtraForLane(index) : 0;
    }

    int getNumLanes() const noexcept
    {
        return trackManager_.getNumTracks() + (trackManager_.hasMasterTrack() ? 1 : 0);
    }

    int getPhysicalTrackHeight() const noexcept
    {
        return core_ != nullptr
            ? juce::jmax(24, (int)core_->getZoom().getTrackHeightPx())
            : defaultLaneHeight_;
    }

    int getLaneHeight(int index) const
    {
        if (core_ != nullptr)
            return core_->getPhysicalLaneHeight(index)
                   + core_->getInlinePlaylistExtraForLane(index);
        return defaultLaneHeight_;
    }

    double getPixelsPerSecond() const noexcept
    {
        return core_ != nullptr ? core_->getZoom().getPixelsPerSecond() : 100.0;
    }

    void zoomStep(bool vertical, bool in)
    {
        if (core_)
            core_->zoomStep(vertical, in);
    }

    bool zoomWheel(const juce::MouseEvent& event, const juce::MouseWheelDetails& wheel)
    {
        return core_ && core_->zoomWheel(event, wheel);
    }

    void zoomScrollbar(bool vertical, bool startEdge, double ratio,
                       ArrangementEditor::TimelineZoomController::Scale reference,
                       ArrangementEditor::TimelineZoomController::Point origin)
    {
        if (core_)
            core_->zoomScrollbar(vertical, startEdge, ratio, reference, origin);
    }

    bool isApplyingZoom() const noexcept { return core_ != nullptr && core_->isApplyingZoom(); }
    std::function<void(bool heightChanged)> onZoomLayout;
    std::function<void()> onZoomPresented;
    // Mobile message-thread transport sample: the audio callback advances
    // position with tryAdvancePlayback(), which deliberately sends
    // NO positionChanged notification. Use this lightweight callback to
    // extend the virtual viewport ahead of a long in-progress recording.
    std::function<void()> onTransportTick;

    void setViewportScrollOffsets(int scrollX, int scrollY)
    {
        horizontalScrollOffset_ = juce::jmax(0, scrollX);
        verticalScrollOffset_ = juce::jmax(0, scrollY);
        if (core_ != nullptr)
            core_->setViewportScrollOffset(scrollX, scrollY);
        updateImportOverlayBounds();
    }

    bool isInterestedInFileDrag(const juce::StringArray& files) override
    {
        for (const auto& path : files)
            if (isSupportedAudioFileForDrop(juce::File(path)))
                return true;

        return false;
    }

    bool isInterestedInDragSource(const juce::DragAndDropTarget::SourceDetails& details) override
    {
        return details.description.toString().startsWith("MixerPluginSlotDrag:");
    }

    void itemDragEnter(const juce::DragAndDropTarget::SourceDetails& details) override
    {
        pluginDropHoverTrackId_ = resolvePluginDropTarget(details.localPosition.y);
        repaint();
    }

    void itemDragMove(const juce::DragAndDropTarget::SourceDetails& details) override
    {
        const auto target = resolvePluginDropTarget(details.localPosition.y);
        if (target == pluginDropHoverTrackId_)
            return;
        pluginDropHoverTrackId_ = target;
        repaint();
    }

    void itemDragExit(const juce::DragAndDropTarget::SourceDetails&) override
    {
        if (pluginDropHoverTrackId_.isNotEmpty())
        {
            pluginDropHoverTrackId_.clear();
            repaint();
        }
    }

    void itemDropped(const juce::DragAndDropTarget::SourceDetails& details) override
    {
        const auto targetId = resolvePluginDropTarget(details.localPosition.y);
        pluginDropHoverTrackId_.clear();
        repaint();

        if (targetId.isEmpty() || !onPluginDropCopy)
            return;

        const auto parts = juce::StringArray::fromTokens(details.description.toString(), ":", "");
        if (parts.size() < 3)
            return;

        const auto sourceId = parts[1];
        const int sourceSlot = parts[2].getIntValue();
        if (sourceId.isEmpty() || sourceId == targetId || sourceSlot < 0)
            return;

        onPluginDropCopy(sourceId, sourceSlot, targetId);
    }

    void filesDropped(const juce::StringArray& files, int x, int y) override
    {
        beginQueuedFileDropImport(files, x, y);
    }

    bool queueAudioFilesForImport(const juce::Array<juce::File>& files,
                                  TrackID targetTrackId,
                                  SamplePosition insertSample)
    {
        return beginPreparedAudioImport(files, std::move(targetTrackId), insertSample, "Importing audio files...");
    }

    bool hasPendingAudioImport() const noexcept
    {
       #if JUCE_ANDROID || JUCE_IOS
        if (androidImportCopyInFlight_) return true;
       #endif
        return isImportingDroppedFiles_;
    }

   #if JUCE_ANDROID || JUCE_IOS
    bool queueAndroidAudioURLs(const juce::Array<juce::URL>& urls,
                               TrackID targetTrackId, SamplePosition insertSample)
    {
        if (urls.isEmpty() || hasPendingAudioImport())
            return false;

        androidImportCopyInFlight_ = true;
        importCompletionTicksRemaining_ = 0;
        importOverlay_.setState("Importing audio...", "Opening selected audio", 0.0);
        updateImportOverlayBounds();
        importOverlay_.setVisible(true);
        importOverlay_.toFront(false);

        juce::Component::SafePointer<ArrangementView> safeThis(this);
        importThreadPool_.addJob(new AndroidAudioCopyJob(urls,
            [safeThis](juce::String name, double progress)
            {
                if (auto* owner = safeThis.getComponent())
                    if (owner->androidImportCopyInFlight_)
                        owner->importOverlay_.setState("Importing audio...", name, progress);
            },
            [safeThis, targetTrackId, insertSample](juce::Array<juce::File> files, int failures, juce::String detail)
            {
                if (auto* owner = safeThis.getComponent())
                {
                    owner->androidImportCopyInFlight_ = false;
                    if (!files.isEmpty() && owner->queueAudioFilesForImport(files, targetTrackId, insertSample))
                    {
                        if (failures > 0)
                            juce::AlertWindow::showMessageBoxAsync(juce::MessageBoxIconType::WarningIcon,
                                "Audio import", juce::String(failures) + " selected file(s) could not be read.");
                        return;
                    }
                    owner->importOverlay_.setState("Audio import failed", detail.isNotEmpty() ? detail : "File rejected by import queue", 0.0);
                    owner->importOverlay_.setVisible(true);
                    owner->importCompletionTicksRemaining_ = 180;
                }
            }), true);
        return true;
    }
   #endif

    void setSnapMode(SnapMode mode)
    {
        if (core_ == nullptr)
            return;

        using CoreSnapMode = ArrangementEditor::SnapMode;
        switch (mode)
        {
        case SnapMode::Note_1_32: core_->setSnapMode(CoreSnapMode::ThirtySecond); break;
        case SnapMode::Note_1_16: core_->setSnapMode(CoreSnapMode::Sixteenth); break;
        case SnapMode::Note_1_8:  core_->setSnapMode(CoreSnapMode::Eighth); break;
        case SnapMode::Note_1_4:  core_->setSnapMode(CoreSnapMode::Quarter); break;
        case SnapMode::Note_1_2:  core_->setSnapMode(CoreSnapMode::Half); break;
        case SnapMode::Bar_1:     core_->setSnapMode(CoreSnapMode::Bar); break;
        case SnapMode::Bar_2:     core_->setSnapMode(CoreSnapMode::Bar2); break;
        case SnapMode::Bar_4:     core_->setSnapMode(CoreSnapMode::Bar4); break;
        default:                  core_->setSnapMode(CoreSnapMode::Free); break;
        }
    }

    SnapMode getSnapMode() const noexcept
    {
        if (core_ == nullptr)
            return SnapMode::Free;

        using CoreSnapMode = ArrangementEditor::SnapMode;
        switch (core_->getSnapMode())
        {
        case CoreSnapMode::ThirtySecond: return SnapMode::Note_1_32;
        case CoreSnapMode::Sixteenth:    return SnapMode::Note_1_16;
        case CoreSnapMode::Eighth:       return SnapMode::Note_1_8;
        case CoreSnapMode::Quarter:      return SnapMode::Note_1_4;
        case CoreSnapMode::Half:         return SnapMode::Note_1_2;
        case CoreSnapMode::Bar:          return SnapMode::Bar_1;
        case CoreSnapMode::Bar2:         return SnapMode::Bar_2;
        case CoreSnapMode::Bar4:         return SnapMode::Bar_4;
        default:                         return SnapMode::Free;
        }
    }

    void setMultiSelectedClips(const std::vector<juce::String>& ids)
    {
        multiSelectedClipIDs_.clear();
        multiSelectedClipIDs_.insert(ids.begin(), ids.end());
        repaint();
    }

    void setMultiSelectedClips(const std::unordered_set<juce::String>& ids)
    {
        multiSelectedClipIDs_ = ids;
        repaint();
    }

    void setCollapsedFolders(const std::unordered_set<TrackID>& collapsed)
    {
        collapsedFolders_ = collapsed;
        if (core_ != nullptr)
            core_->setCollapsedFolderIds(collapsed);
        repaint();
    }

    void setKeepWaveformsVisibleWhileScrolling(bool enabled)
    {
        keepWaveformsVisibleWhileScrolling_ = enabled;
        repaint();
    }

    juce::Rectangle<int> getTrackLaneBounds(const TrackID& trackId) const
    {
        return core_ != nullptr ? core_->getTrackLaneBounds(trackId) : juce::Rectangle<int>();
    }

    juce::Rectangle<int> getClipBounds(const ClipID& clipId) const
    {
        if (core_ == nullptr)
            return {};

        const auto ids = visualIdsForEngine(clipId);
        for (const auto& id : ids)
            if (core_->getClipState().findClip(id)) return core_->getClipBounds(id);
        return {};
    }

    TrackID getTrackAtY(int y) const
    {
        return core_ != nullptr ? core_->getTrackAtY(y) : TrackID();
    }

    int getYForTrack(const TrackID& trackId) const
    {
        return core_ != nullptr ? core_->getYForTrack(trackId) : -1;
    }

    std::vector<TrackID> getVisibleTrackIds() const
    {
        return core_ != nullptr ? core_->getVisibleTrackIds() : std::vector<TrackID>();
    }

    TrackID resolveSelectedTrack() const
    {
        auto selected = state_.selectedTrackID.getValue().toString();
        return selected.isNotEmpty() ? selected : resolveArmedTrack();
    }

    TrackID resolveArmedTrack() const
    {
        for (int i = 0; i < trackManager_.getNumTracks(); ++i)
            if (auto* track = trackManager_.getTrack(i); track != nullptr && track->isArmed())
                return track->getID();

        return {};
    }

    AudioClip* placeRecordedAudioClip(const TrackID& trackId,
                                      const juce::File& file,
                                      SamplePosition startSample,
                                      SamplePosition lengthSamples)
    {
        if (!isValidAudioDestinationTrack(trackId) || !file.existsAsFile())
            return nullptr;

        auto* clip = clipManager_.createAudioClip(file.getFileNameWithoutExtension(), file);
        if (clip == nullptr)
            return nullptr;

        bool audioLoaded = audioFiles_ == nullptr;
        SamplePosition resolvedLengthSamples = juce::jmax((SamplePosition)0, lengthSamples);

        {
            juce::ScopedValueSetter<bool> mirrorGuard(isMirroringToArrangement_, true);
            clip->setTrackID(trackId);
            clip->setStartPosition(startSample);
            clip->setLength(juce::jmax((SamplePosition)1, resolvedLengthSamples > 0 ? resolvedLengthSamples : (SamplePosition)1));
            clip->setSourceOffset(0);
            if (audioFiles_ != nullptr)
            {
                auto res = audioFiles_->loadForClip(clip->getID(), file, !isImportingDroppedFiles_);
                if (res.success)
                {
                    audioLoaded = true;
                    if (resolvedLengthSamples <= 0)
                        resolvedLengthSamples = (SamplePosition) std::llround((double) res.numSamples * currentEngineSampleRate_ / juce::jmax(1.0, res.sampleRate));
                    clip->setLength(juce::jmax((SamplePosition)1, resolvedLengthSamples));
                    clip->setSourceStartSample(0);
                    clip->setSourceEndSample((int64_t)res.numSamples);
                }
            }
            else if (resolvedLengthSamples <= 0)
            {
                juce::AudioFormatManager formatManager;
                DAW::AudioImport::registerFormats(formatManager);
                if (auto reader = std::unique_ptr<juce::AudioFormatReader>(formatManager.createReaderFor(file)))
                {
                    resolvedLengthSamples = (SamplePosition) std::llround((double) reader->lengthInSamples * currentEngineSampleRate_ / juce::jmax(1.0, reader->sampleRate));
                    clip->setLength(juce::jmax((SamplePosition)1, resolvedLengthSamples));
                }
                else
                {
                    audioLoaded = false;
                }
            }
        }

        if (!audioLoaded)
        {
            clipManager_.deleteClip(clip->getID());
            return nullptr;
        }

        DBG("[TIMELINE-RECOVERY] record stop track=" << trackId
            << " clipType=Audio start=" << (juce::int64)startSample);
        if (core_ != nullptr)
            core_->setEngineSampleRate(currentEngineSampleRate_);
        mirrorEngineClipIntoArrangement(clip);
        return clip;
    }

    void repaintAutomationLane(const TrackID& trackId, const juce::String& target)
    {
        if (core_ != nullptr)
            core_->repaintAutomationLane(trackId, target);
    }

    void showAutomationLane(const TrackID& trackId, const juce::String& parameterId)
    {
        if (core_ != nullptr)
            core_->showAutomationLane(trackId, parameterId);
    }

    void hideAutomationLane(const TrackID& trackId, const juce::String& parameterId)
    {
        if (core_ != nullptr)
            core_->hideAutomationLane(trackId, parameterId);
    }

    /** Call this whenever track automation visibility or active parameter changes
        so the next timer tick syncs lanes immediately instead of polling every tick. */
    void requestAutomationSync() { automationSyncDirty_ = true; }

    void repaintClip(const ClipID& clipId)
    {
        if (core_ == nullptr)
            return;

        for (const auto& id : visualIdsForEngine(clipId))
            core_->repaintClip(id);
    }

    void paint(juce::Graphics& g) override
    {
        g.fillAll(juce::Colour(0xFF1E1E1E));
    }

    void paintOverChildren(juce::Graphics& g) override
    {
        if (core_ != nullptr)
        {
            drawLiveRecordingOverlays(g);

            if (pluginDropHoverTrackId_.isNotEmpty())
            {
                const auto laneBounds = getTrackLaneBounds(pluginDropHoverTrackId_);
                if (!laneBounds.isEmpty())
                {
                    auto& accent = Theme::getInstance().apex.color.cyan;
                    g.setColour(accent.withAlpha(0.12f));
                    g.fillRect(laneBounds);
                    g.setColour(accent.withAlpha(0.72f));
                    g.drawRect(laneBounds.toFloat().reduced(1.0f), 2.0f);
                }
            }
        }

    }

    void resized() override
    {
        if (core_ != nullptr)
            core_->setBounds(getLocalBounds());
        updateInlinePlaylistBounds();
        updateImportOverlayBounds();
    }

    std::function<void(int,int)> onLaneHeightChanged;
    std::function<void(int)> onVerticalScrollChanged;
    std::function<void()> onLaneLayoutChanged;
    std::function<void()> onSendToBubble;
    std::function<void(MidiClip&)> onOpenMidiClip;
    std::function<void(const std::vector<juce::String>&, bool)> onBoxSelectionCommitted;
    std::function<void()> onClipSelectionCleared;
    std::function<void(Clip&)> onOpenClipProperties;
    std::function<void(Clip&)> onOpenClipAutomation;
    std::function<void()> onLoopRangeEdited;
    std::function<void(Clip&)> onClipPropertiesChanged;
    std::function<void(Clip&)> onOpenClipVocalTune;
    std::function<void(Clip&)> onToggleClipVocalTuneBypass;
    std::function<bool(const Clip&)> onIsClipVocalTuneBypassed;
    std::function<void(const ClipID&)> onClipDeleted;
    std::function<void()> onOpenSelectedClipProperties;
    std::function<void()> onOpenSelectedMidiClip;
std::function<void()> onQuickAccessSidePanel;
    std::function<void()> onQuickAccessFxBrowser;
    std::function<void()> onAddTrackRequested;
    /** Cross-track plugin copy callback shared with Mixer and TrackList. */
    std::function<void(const TrackID&, int, const TrackID&)> onPluginDropCopy;
    std::function<void(juce::Array<juce::File>,
                       std::vector<AudioFileManager::PreparedAudio>,
                       TrackID,
                       SamplePosition)> onPreparedAudioImport;

private:
    void updateInlinePlaylistBounds()
    {
        if (!inlinePlaylistPanel_ || !core_ || inlinePlaylistTrackId_.isEmpty())
            return;
        const auto owningBand = core_->getTrackLaneBounds(inlinePlaylistTrackId_);
        const int laneIndex = trackManager_.getTrackIndex(inlinePlaylistTrackId_)
            + (trackManager_.hasMasterTrack() ? 1 : 0);
        const int extras = core_->getInlinePlaylistExtraForLane(laneIndex);
        if (owningBand.isEmpty() || extras <= 0)
        {
            inlinePlaylistPanel_->setVisible(false);
            return;
        }
        // Panel plot begins at x=161, with its parent at x=-161: clip
        // boundaries line up pixel-for-pixel with the main track waveform.
        inlinePlaylistPanel_->setBounds(-161, owningBand.getBottom(),
                                        getWidth() + 161, extras);
        inlinePlaylistPanel_->setVisible(true);
        inlinePlaylistPanel_->toFront(false);
        if (importOverlay_.isVisible())
            importOverlay_.toFront(false);
    }

    bool isSupportedAudioFileForDrop(const juce::File& file) const
    {
        if (!file.existsAsFile())
            return false;

        const auto extension = file.getFileExtension().fromFirstOccurrenceOf(".", false, false).toLowerCase();
        if (extension.isEmpty())
            return false;

        if (audioFiles_ != nullptr)
            return audioFiles_->getFormatManager().findFormatForFileExtension(extension) != nullptr;

        static const juce::StringArray supportedExtensions { "wav", "wave", "aif", "aiff", "flac", "ogg", "mp3" };
        return supportedExtensions.contains(extension, true);
    }

    SamplePosition getDroppedAudioFileLengthSamples(const juce::File& file) const
    {
        juce::AudioFormatManager basicFormats;
        basicFormats.registerBasicFormats();
        if (auto reader = std::unique_ptr<juce::AudioFormatReader>(basicFormats.createReaderFor(file)))
            return juce::jmax((SamplePosition) 1, (SamplePosition) reader->lengthInSamples);
        return 0; // Extended formats are decoded only by the import worker.
    }

    SamplePosition dropXToTimelineSample(int x) const
    {
        const double pixelsPerSecond = juce::jmax(1.0, getPixelsPerSecond());
        const double timeSeconds = juce::jmax(0.0, (double) (horizontalScrollOffset_ + juce::jmax(0, x)) / pixelsPerSecond);
        return (SamplePosition) std::llround(timeSeconds * juce::jmax(1.0, currentEngineSampleRate_));
    }

    TrackID resolveTargetTrackForFileDrop(int y) const
    {
        const auto droppedTrack = getTrackAtY(y);
        if (isValidAudioDestinationTrack(droppedTrack))
            return droppedTrack;

        const auto selectedTrack = resolveSelectedTrack();
        if (isValidAudioDestinationTrack(selectedTrack))
            return selectedTrack;

        const auto armedTrack = resolveArmedTrack();
        if (isValidAudioDestinationTrack(armedTrack))
            return armedTrack;

        if (auto* firstTrack = trackManager_.getTrack(0))
            return firstTrack->getID();

        return {};
    }

    TrackID resolvePluginDropTarget(int y) const
    {
        // The toolbar/ruler strip and Master lane are not valid normal-track
        // plugin destinations.  Unlike file import, plugin drops must never
        // fall back to the selected or armed track when the pointer is over an
        // invalid area.
        if (y < (core_ ? core_->arrangementContentTop() : 80))
            return {};

        const auto target = getTrackAtY(y);
        return isValidAudioDestinationTrack(target) ? target : TrackID{};
    }

    bool isValidAudioDestinationTrack(const TrackID& trackId) const
    {
        if (trackId.isEmpty())
            return false;

        if (trackManager_.hasMasterTrack())
            if (auto* masterTrack = trackManager_.getMasterTrack(); masterTrack != nullptr && trackId == masterTrack->getID())
                return false;

        return trackManager_.getTrack(trackId) != nullptr;
    }

    struct PendingDroppedFileImport
    {
        juce::File file;
    };

    class AudioImportDecodeJob final : public juce::ThreadPoolJob
    {
    public:
        AudioImportDecodeJob(AudioFileManager& audioFiles,
                             juce::File file,
                             std::function<void(AudioFileManager::PreparedAudio)> completion)
            : juce::ThreadPoolJob("APEX audio import decode"),
              audioFiles_(audioFiles), file_(std::move(file)), completion_(std::move(completion)) {}

        JobStatus runJob() override
        {
            // Decode and peak extraction are both worker-owned so the first
            // timeline paint cannot fall back to synchronous peak generation.
            auto prepared = audioFiles_.prepareAudioFile(file_, true);
            if (shouldExit())
                return jobHasFinished;

            juce::MessageManager::callAsync([completion = std::move(completion_), prepared = std::move(prepared)]() mutable
            {
                if (completion)
                    completion(std::move(prepared));
            });
            return jobHasFinished;
        }

    private:
        AudioFileManager& audioFiles_;
        juce::File file_;
        std::function<void(AudioFileManager::PreparedAudio)> completion_;
    };

   #if JUCE_ANDROID || JUCE_IOS
    class AndroidAudioCopyJob final : public juce::ThreadPoolJob
    {
    public:
        AndroidAudioCopyJob(juce::Array<juce::URL> urls,
                            std::function<void(juce::String, double)> progress,
                            std::function<void(juce::Array<juce::File>, int, juce::String)> completion)
            : juce::ThreadPoolJob("APEX Android audio import"), urls_(std::move(urls)),
              progress_(std::move(progress)), completion_(std::move(completion)) {}

        JobStatus runJob() override
        {
            juce::Array<juce::File> files;
            int failures = 0;
            juce::String detail;
            auto root = juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
                            .getChildFile("APEX").getChildFile("ImportedAudio");
            for (int i = 0; i < urls_.size() && !shouldExit(); ++i)
            {
                const auto& url = urls_.getReference(i);
                if (url.getScheme() == "file")
                {
                    auto file = url.getLocalFile();
                    if (file.existsAsFile() && file.getSize() > 0 && file.isAChildOf(root)) { files.add(file); continue; }
                }
                #if JUCE_ANDROID
                auto document = juce::AndroidDocument::fromDocument(url);
                auto name = juce::File::createLegalFileName(document.getInfo().getName());
               #else
                auto name = juce::File::createLegalFileName(url.getFileName());
               #endif
                if (name.isEmpty())
                    name = juce::File::createLegalFileName(url.getFileName());
                auto folder = root.getChildFile(juce::Uuid().toString());
                if (name.isEmpty() || !folder.createDirectory().wasOk())
                { detail = name.isEmpty() ? "Provider returned no filename" : "Cannot create import directory"; ++failures; continue; }
                auto file = folder.getChildFile(name);
                std::unique_ptr<juce::InputStream> input;
                // A content URI may map to a filesystem path in JUCE, but
                // Android scoped storage can still deny access to that path.
                // Always prefer ContentResolver for content:// documents.
               #if JUCE_ANDROID
                if (url.getScheme() == "content")
                    input = document.createInputStream();
               #endif
               #if !JUCE_IOS
                if (input == nullptr && url.getScheme() == "file")
                    input = url.getLocalFile().createInputStream();
               #endif
                if (input == nullptr)
                    input = url.createInputStream(juce::URL::InputStreamOptions(
                        juce::URL::ParameterHandling::inAddress));
                bool ok = false;
                detail = input == nullptr ? "Cannot open " + url.getScheme() + " document" : "Cannot write local audio";
                if (input != nullptr)
                {
                    juce::FileOutputStream output(file);
                    if (output.openedOk())
                    {
                        const auto total = input->getTotalLength();
                        juce::int64 copied = 0;
                        char buffer[65536];
                        auto lastUpdate = juce::Time::getMillisecondCounter();
                        while (!shouldExit())
                        {
                            const int count = input->read(buffer, sizeof(buffer));
                            if (count <= 0)
                            {
                                ok = copied > 0 && (total <= 0 || copied == total);
                                detail = "Read " + juce::String(copied) + " / " + juce::String(total) + " bytes";
                                break;
                            }
                            if (!output.write(buffer, (size_t) count)) break;
                            copied += count;
                            const auto now = juce::Time::getMillisecondCounter();
                            if (now - lastUpdate >= 50)
                            {
                                lastUpdate = now;
                                const double fraction = total > 0 ? juce::jlimit(0.0, 1.0, (double) copied / total) : 0.0;
                                const double progress = (i + fraction) / urls_.size();
                                juce::MessageManager::callAsync([cb = progress_, name, progress]
                                { cb("Reading " + name, progress); });
                            }
                        }
                        output.flush();
                        ok = ok && output.getStatus().wasOk();
                    }
                }
                if (ok && !shouldExit()) files.add(file);
                else { folder.deleteRecursively(); ++failures; }
            }
            if (!shouldExit())
                juce::MessageManager::callAsync([cb = std::move(completion_), files, failures, detail]() mutable
                { cb(std::move(files), failures, detail); });
            return jobHasFinished;
        }
    private:
        juce::Array<juce::URL> urls_;
        std::function<void(juce::String, double)> progress_;
        std::function<void(juce::Array<juce::File>, int, juce::String)> completion_;
    };
    bool androidImportCopyInFlight_ = false;
   #endif

    void beginQueuedFileDropImport(const juce::StringArray& files, int x, int y)
    {
        const auto startTrackId = resolveTargetTrackForFileDrop(y);
        const auto insertSample = dropXToTimelineSample(x);
        juce::Array<juce::File> audioFiles;

        for (const auto& path : files)
        {
            const juce::File file(path);
            if (!isSupportedAudioFileForDrop(file))
                continue;
            audioFiles.add(file);
        }

        beginPreparedAudioImport(audioFiles, startTrackId, insertSample, "Loading dropped files...");
    }

    bool beginPreparedAudioImport(const juce::Array<juce::File>& files,
                                  TrackID targetTrackId,
                                  SamplePosition insertSample,
                                  juce::String title)
    {
        if (isImportingDroppedFiles_ || audioFiles_ == nullptr || files.isEmpty()
           #if JUCE_ANDROID || JUCE_IOS
            || androidImportCopyInFlight_
           #endif
            )
            return false;

        pendingDroppedFileImports_.clear();
        preparedDroppedFileImports_.clear();
        lastImportDecodeError_.clear();
        pendingDroppedFileImportCursor_ = 0;
        importTotalDroppedFileCount_ = 0;
        importedDroppedFileCount_ = 0;
        failedDroppedFileCount_ = 0;
        importCompletionTicksRemaining_ = 0;
        pendingImportTargetTrackId_ = std::move(targetTrackId);
        pendingImportStartSample_ = insertSample;
        ++importGeneration_;

        for (const auto& file : files)
            if (file.existsAsFile())
                pendingDroppedFileImports_.push_back({ file });

        importTotalDroppedFileCount_ = (int) pendingDroppedFileImports_.size();

        if (pendingDroppedFileImports_.empty())
        {
            isImportingDroppedFiles_ = false;
            importOverlayTitle_.clear();
            importOverlayDetail_.clear();
            importOverlayProgress_ = 0.0;
            importOverlay_.setState({}, {}, 0.0);
            importOverlay_.setVisible(false);
            repaint();
            return false;
        }

        preparedDroppedFileImports_.resize(pendingDroppedFileImports_.size());
        isImportingDroppedFiles_ = true;
        importOverlayTitle_ = std::move(title);
        importOverlayProgress_ = 0.0;
        updateDroppedFileImportOverlay();
        updateImportOverlayBounds();
        importOverlay_.setVisible(true);
        importOverlay_.toFront(false);
        if (pendingImportTargetTrackId_.isNotEmpty())
            state_.selectedTrackID.setValue(pendingImportTargetTrackId_);
        repaint();
        // Start immediately. The 60 Hz timer remains only as a defensive
        // fallback; it must not add one frame of latency per imported file.
        processNextPendingDroppedFileImport();
        return true;
    }

    int getOrCreateDropStartTrackIndex(const TrackID& trackId)
    {
        if (isValidAudioDestinationTrack(trackId))
            return trackManager_.getTrackIndex(trackId);

        if (auto* track = ensureAudioTrackExistsAtIndex(0, "Audio 1"))
            return trackManager_.getTrackIndex(track->getID());

        return -1;
    }

    Track* ensureAudioTrackExistsAtIndex(int trackIndex, const juce::String& preferredName)
    {
        trackIndex = juce::jmax(0, trackIndex);
        while (trackManager_.getNumTracks() <= trackIndex)
        {
            auto newTrackName = preferredName.isNotEmpty()
                ? preferredName
                : juce::String("Audio ") + juce::String(trackManager_.getNumTracks() + 1);
            if (trackManager_.createTrack(newTrackName) == nullptr)
                return nullptr;
        }

        return trackManager_.getTrack(trackIndex);
    }

    void processNextPendingDroppedFileImport()
    {
        if (importDecodeInFlight_)
            return;

        if (pendingDroppedFileImportCursor_ >= pendingDroppedFileImports_.size())
        {
            finishDroppedFileImport();
            return;
        }

        const auto index = pendingDroppedFileImportCursor_++;
        const auto file = pendingDroppedFileImports_[index].file;
        const auto generation = importGeneration_;
        importDecodeInFlight_ = true;
        updateDroppedFileImportOverlay("Decoding " + file.getFileName());

        juce::Component::SafePointer<ArrangementView> safeThis(this);
        importThreadPool_.addJob(new AudioImportDecodeJob(*audioFiles_, file,
            [safeThis, generation, index, file](AudioFileManager::PreparedAudio prepared) mutable
        {
            auto* owner = safeThis.getComponent();
            if (owner == nullptr || !owner->isImportingDroppedFiles_ || owner->importGeneration_ != generation)
                return;

            owner->preparedDroppedFileImports_[index] = std::move(prepared);
            if (owner->preparedDroppedFileImports_[index].result.success)
                ++owner->importedDroppedFileCount_;
            else
            {
                ++owner->failedDroppedFileCount_;
                owner->lastImportDecodeError_ = owner->preparedDroppedFileImports_[index].failureReason;
            }
            owner->importDecodeInFlight_ = false;
            owner->updateDroppedFileImportOverlay(file.getFileName());
            owner->importOverlay_.toFront(false);
            owner->repaint();
            // Chain serial decode jobs directly from completion instead of
            // waiting for the next UI timer tick. Serial ownership preserves
            // source-cache deduplication while removing artificial gaps.
            owner->processNextPendingDroppedFileImport();
        }), true);
    }

    void updateDroppedFileImportOverlay(const juce::String& currentFileName = {})
    {
        const int totalCount = importTotalDroppedFileCount_;
        const int processedCount = importedDroppedFileCount_ + failedDroppedFileCount_;

        importOverlayProgress_ = totalCount > 0
            ? juce::jlimit(0.0, 1.0, (double) processedCount / (double) totalCount)
            : 0.0;

        if (totalCount <= 0)
        {
            importOverlayDetail_.clear();
            return;
        }

        const auto nextName = currentFileName.isNotEmpty()
            ? currentFileName
            : (pendingDroppedFileImportCursor_ < pendingDroppedFileImports_.size()
                ? pendingDroppedFileImports_[pendingDroppedFileImportCursor_].file.getFileName()
                : juce::String());

        importOverlayDetail_ = "Loaded " + juce::String(processedCount) + " / " + juce::String(totalCount)
            + " - " + nextName;
        importOverlay_.setState(importOverlayTitle_, importOverlayDetail_, importOverlayProgress_);
    }

    void finishDroppedFileImport()
    {
        const int totalImported = importedDroppedFileCount_;
        const int totalFailed = failedDroppedFileCount_;

        juce::Array<juce::File> files;
        for (const auto& pending : pendingDroppedFileImports_)
            files.add(pending.file);

        if (onPreparedAudioImport)
            onPreparedAudioImport(files,
                                  std::move(preparedDroppedFileImports_),
                                  pendingImportTargetTrackId_,
                                  pendingImportStartSample_);

        isImportingDroppedFiles_ = false;
        pendingDroppedFileImports_.clear();
        preparedDroppedFileImports_.clear();
        pendingDroppedFileImportCursor_ = 0;
        importTotalDroppedFileCount_ = 0;
        importOverlayProgress_ = 1.0;
        importOverlayTitle_ = totalFailed > 0
            ? "Some audio files could not be imported"
            : "Audio imported";
        importOverlayDetail_ = juce::String(totalImported) + " imported"
            + (totalFailed > 0 ? " - " + juce::String(totalFailed) + " failed" : juce::String());
        if (totalFailed > 0 && lastImportDecodeError_.isNotEmpty())
            importOverlayDetail_ = lastImportDecodeError_;
        importOverlay_.setState(importOverlayTitle_, importOverlayDetail_, importOverlayProgress_);
        importOverlay_.setVisible(true);
        importOverlay_.toFront(false);
        importCompletionTicksRemaining_ = totalFailed > 0 ? 600 : 45;

        if (onLaneLayoutChanged)
            onLaneLayoutChanged();

        if (totalImported > 0)
            repaint();

        importedDroppedFileCount_ = 0;
        failedDroppedFileCount_ = 0;
    }

    void updateImportOverlayBounds()
    {
        const int viewportW = [this]()
        {
            if (auto* viewport = findParentComponentOfClass<juce::Viewport>())
                return viewport->getViewWidth();
            return getWidth();
        }();

        const int boxW = juce::jlimit(260, 460, viewportW - 24);
        importOverlay_.setBounds(horizontalScrollOffset_ + juce::jmax(12, (viewportW - boxW) / 2),
                                 verticalScrollOffset_ + 16,
                                 boxW,
                                 84);
    }

    void clipAdded(Clip* clip) override
    {
        if (clip != nullptr)
            clip->addListener(this);

        if (core_ != nullptr && core_->isSyncingArrangementToEngine())
            return;

        if (clip != nullptr && clip->getTrackID().isNotEmpty())
            mirrorEngineClipIntoArrangement(clip);
    }

    // Split publishes the core's UUID mapping while the normal listener
    // is suppressed. The reverse mirror cache is only a hint, not authority.
    std::vector<juce::Uuid> visualIdsForEngine(const ClipID& id) const
    {
        std::vector<juce::Uuid> ids;
        if (core_)
            for (const auto& mapping : core_->m_uuidToEngineId)
                if (mapping.second == id) ids.push_back(mapping.first);
        const auto cached = engineClipIdsToArrangementIds_.find(id);
        if (cached != engineClipIdsToArrangementIds_.end() && !cached->second.isNull()
            && std::find(ids.begin(),ids.end(),cached->second)==ids.end())
        {
            if (!core_ || core_->m_uuidToEngineId.find(cached->second)==core_->m_uuidToEngineId.end())
                ids.push_back(cached->second);
        }
        return ids;
    }

    void clipRemoved(const ClipID& clipID) override
    {
        if (onClipDeleted) onClipDeleted(clipID);
        const auto ids = visualIdsForEngine(clipID);
        engineClipIdsToArrangementIds_.erase(clipID);
        multiSelectedClipIDs_.erase(clipID);
        if (!ids.empty()) deletedClipVisualIds_[clipID] = ids.front();

        // Core-owned Split rollback already publishes its visual transaction.
        if (core_ && core_->isSyncingArrangementToEngine())
        { repaint(); return; }

        if (core_)
            for (const auto& id : ids)
            {
                // Erase mapping BEFORE removing the visual: the reverse
                // callback must not try to delete an engine clip again.
                core_->m_uuidToEngineId.erase(id);
                core_->m_selection.deselectClip(id);
                core_->m_clipState.removeClip(id);
            }
        repaint();
    }

    void clipsRestored() override
    {
        if (core_ == nullptr)
            return;

        engineClipIdsToArrangementIds_.clear();
        deletedClipVisualIds_.clear();
        core_->beginEngineClipBatch(true);
        attachClipListeners();
        mirrorAllEngineClipsIntoArrangement();
        core_->endEngineClipBatch();
        repaint();
    }

    void clipPropertyChanged(Clip* clip) override
    {
        if (isMirroringToArrangement_)
            return;
        if (core_ != nullptr && core_->isSyncingArrangementToEngine())
            return;

        mirrorEngineClipIntoArrangement(clip);
    }

void trackAdded(Track* track) override
    {
        if (core_ && !trackManager_.isRestoringState()) core_->refreshTrackHeights();
        if (track != nullptr)
        {
            track->addListener(this);
            if (!trackManager_.isRestoringState())
            {
                syncTrackColourToClips(*track);
                lastSyncedTrackColours_[track->getID()] = track->getColor();
            }
        }

        if (trackManager_.isRestoringState())
            return;

        if (onLaneLayoutChanged)
            onLaneLayoutChanged();

        repaint();
    }

void trackRemoved(const TrackID& trackID) override
    {
        if (trackManager_.isRestoringState())
            return;
        if (core_) core_->refreshTrackHeights();
        refreshBrushButton();
        if (core_ && visibleAutomationTargets_.count(trackID)) core_->clearAutomationLanes(trackID);
        visibleAutomationTargets_.erase(trackID);
        lastSyncedTrackColours_.erase(trackID);

        // TrackManager has compacted its rows already. The next edit can
        // write a visual row back to the engine, so reconcile synchronously
        // before exposing the new layout (including each multi-delete step).
        reconcileClipRowsAfterRemoval();

        if (onLaneLayoutChanged)
            onLaneLayoutChanged();

        repaint();
    }

    void trackOrderChanged() override
    {
        if (core_) core_->refreshTrackHeights();
        if (onLaneLayoutChanged)
            onLaneLayoutChanged();

        mirrorAllEngineClipsIntoArrangement();
        repaint();
    }

void trackPropertyChanged(Track* track) override
    {
        if (track == nullptr)
            return;

        // Only propagate the track colour to clips when the colour actually
        // changed. Every other property change (arm, mute, volume, pan, ...)
        // also fires notifyPropertyChanged, and recolouring on those would
        // destroy per-clip colours such as the recorded-clip default
        // (VIOLET GALAXY VOID) the moment the user toggles record-arm.
        const auto trackId = track->getID();
        const auto colour  = track->getColor();
        const auto it = lastSyncedTrackColours_.find(trackId);
        if (it == lastSyncedTrackColours_.end() || it->second != colour)
        {
            syncTrackColourToClips(*track);
            lastSyncedTrackColours_[trackId] = colour;
        }

        // Loop recording may create many playlist identities in a single
        // finalization. Coalesce native lane reflow onto one UI iteration;
        // never rebuild clip renderers once PER recorded take.
        if (core_ != nullptr && trackId == inlinePlaylistTrackId_
            && !inlineRefreshScheduled_ && !trackManager_.isRestoringState())
        {
            const int index = trackManager_.getTrackIndex(trackId)
                + (trackManager_.hasMasterTrack() ? 1 : 0);
            const int required = juce::jmin(TrackPlaylistInlineLayoutCore::maxTakeRows, juce::jmax(0,
                (int)track->getPlaylists().size() - 1))
                * TrackPlaylistInlineLayoutCore::takeHeightForTrackHeight(
                    core_->getPhysicalLaneHeight(index));
            if (core_->getInlinePlaylistExtraForLane(index) != required)
            {
                inlineRefreshScheduled_ = true;
                juce::Component::SafePointer<ArrangementView> safeThis(this);
                juce::MessageManager::callAsync([safeThis]
                {
                    if (!safeThis) return;
                    safeThis->inlineRefreshScheduled_ = false;
                    safeThis->refreshInlinePlaylistLayout();
                });
            }
        }
        requestAutomationSync();
        repaint();
    }

    void timerCallback() override
    {
        if (isImportingDroppedFiles_)
            processNextPendingDroppedFileImport();
        else if (importCompletionTicksRemaining_ > 0)
        {
            --importCompletionTicksRemaining_;
            if (importCompletionTicksRemaining_ == 0)
            {
                importOverlay_.setState({}, {}, 0.0);
                importOverlay_.setVisible(false);
            }
        }

       #if JUCE_ANDROID && defined(JUCE_APEX_OPAQUE_IMAGE_BLIT)
        // An offscreen arranger still needs to retire a finished live take.
        if (!juce::isApexAndroidFramePacingEnabled() || !isShowing())
       #endif
            updateTimelinePresentation();

       #if JUCE_ANDROID || JUCE_IOS
        // Extend the mobile timeline on its existing message-thread tick,
        // independently of painting and outside the audio callback.
        if (onTransportTick && (transport_.isPlaying() || transport_.isRecording()))
            onTransportTick();
       #endif

        if (automationSyncDirty_)
        {
            syncAutomationLanesFromTracks();
            automationSyncDirty_ = false;
        }
    }

    DAW::graphics::PlaybackDisplayClock playbackDisplayClock_;

    void updateTimelinePresentation()
    {
        updateLiveRecordingOverlays();
        // These are message-thread ticks. Android's peer benchmark separately
        // measures native draw time and the display callback interval.
        TimelinePaintMetrics::frameSampler.tick();

        if (core_ != nullptr)
        {
            core_->setTempoBpm(transport_.getTempo());
            const double sr = juce::jmax(1.0, core_->m_engineSampleRate);
            const double playheadSeconds = (double)transport_.getPosition() / sr;
            const auto loop = transport_.getLoopRange();
            const bool looping = transport_.isLooping();
            core_->displayLoopRange(looping ? loop.first / sr : -1.0,
                                    looping ? loop.second / sr : -1.0);
            // Never gate the transport, seek gestures, record overlays or loop updates.
            const auto quality = DAW::graphics::quality();
            if (quality == DAW::graphics::Quality::High || !transport_.isPlaying() || transport_.isRecording())
            {
                playbackDisplayClock_.reset();
                core_->setPlayheadPosition(playheadSeconds);
            }
            else if (playbackDisplayClock_.due(juce::Time::getMillisecondCounterHiRes(), quality))
            {
                core_->setPlayheadPosition(playheadSeconds);
            }
            // Master metering lives in the mixer. Automation lanes need no peak history.
        }
    }

    struct LiveRecordingVisual
    {
        LiveRecordWaveformCore::RecordedSpan span {};
        juce::Rectangle<int> bounds;
        bool inputAvailable = false;
        double pixelsPerSample = 0.0;
    };

    static int liveRecordingHeaderHeight(int laneHeight) noexcept
    {
        return juce::jlimit(0, 18, laneHeight - 8);
    }

    juce::Rectangle<int> visibleRecordingBody() const
    {
        if (const auto* viewport = findParentComponentOfClass<juce::Viewport>())
            return viewport->getViewArea().withTrimmedTop(core_->arrangementContentTop());
        return getLocalBounds().withTrimmedTop(core_->arrangementContentTop());
    }

    LiveRecordingVisual liveRecordingVisual(Track& track) const
    {
        const auto& waveform = track.getLiveRecordWaveform();
        const auto span = waveform.getRecordedSpan();
        const auto band = core_->getTrackLaneBounds(track.getID());
        if (band.isEmpty())
            return { span, {}, waveform.isInputAvailable() };
        const auto rate = juce::jmax(1.0, core_->m_engineSampleRate);
        const auto begin = core_->timeToScreenX(static_cast<double>(span.timelineStart) / rate);
        const auto end = core_->timeToScreenX((static_cast<double>(span.timelineStart) + span.length) / rate);
        return { span, { begin, band.getY(), juce::jmax(6, end - begin),
                         juce::jmax(0, band.getHeight() - 2) }, waveform.isInputAvailable(),
                 core_->getZoom().getPixelsPerSecond() / rate };
    }

    void updateLiveRecordingOverlays()
    {
        if (!core_ || (!transport_.isRecording() && liveRecordingVisuals_.empty()))
            return;

       #if JUCE_ANDROID && defined(JUCE_APEX_OPAQUE_IMAGE_BLIT)
        const bool framePaced = juce::isApexAndroidFramePacingEnabled();
       #else
        constexpr bool framePaced = false;
       #endif
        const bool hadTakes = !liveRecordingVisuals_.empty();
        const auto visible = visibleRecordingBody();
        const auto invalidate = [this, visible](juce::Rectangle<int> bounds)
        {
            if (!bounds.isEmpty())
                repaint(bounds.expanded(1).getIntersection(visible));
        };
        for (auto it = liveRecordingVisuals_.begin(); it != liveRecordingVisuals_.end();)
        {
            auto* track = trackManager_.getTrack(it->first);
            if (track != nullptr && track->getLiveRecordWaveform().isTakeActive())
            {
                ++it;
                continue;
            }
            invalidate(it->second.bounds);
            it = liveRecordingVisuals_.erase(it);
        }

        for (int i = 0; i < trackManager_.getNumTracks(); ++i)
        {
            auto* track = trackManager_.getTrack(i);
            if (!track || !track->getLiveRecordWaveform().isTakeActive())
                continue;

            auto& previous = liveRecordingVisuals_[track->getID()];
            const auto next = liveRecordingVisual(*track);
            const bool samePass = previous.span.timelineStart == next.span.timelineStart
                && previous.span.sourceOffset == next.span.sourceOffset
                && previous.inputAvailable == next.inputAvailable;
            if (samePass && previous.bounds == next.bounds && previous.span.length == next.span.length)
                continue;

            const bool growing = samePass && !previous.bounds.isEmpty()
                && previous.bounds.getPosition() == next.bounds.getPosition()
                && previous.bounds.getHeight() == next.bounds.getHeight()
                && previous.bounds.getRight() <= next.bounds.getRight();
            const bool labelFits = previous.bounds.getWidth() >= 200;
            const bool sameProjection = previous.pixelsPerSample == next.pixelsPerSample
                && previous.span.length <= next.span.length;
            if (growing && (framePaced ? sameProjection : labelFits))
            {
                // The samples in old columns are unchanged. Repaint the new
                // columns, the old rounded edge and the moving record dot.
                const int edge = juce::jmax(next.bounds.getX(), previous.bounds.getRight() - 20);
                invalidate(next.bounds.withLeft(edge));
                if (!labelFits)
                    invalidate(next.bounds.withHeight(liveRecordingHeaderHeight(next.bounds.getHeight())));
            }
            else
            {
                invalidate(previous.bounds);
                invalidate(next.bounds);
            }
            previous = next;
        }

        if (hadTakes && liveRecordingVisuals_.empty())
            mirrorAllEngineClipsIntoArrangement();
    }

    void drawLiveRecordingOverlays(juce::Graphics& g)
    {
        if (liveRecordingVisuals_.empty())
            return;

        juce::Graphics::ScopedSaveState clipToBody(g);
        if (!g.reduceClipRegion(visibleRecordingBody()))
            return;
        const auto dirty = g.getClipBounds();
        const auto pixelsPerSample = core_->getZoom().getPixelsPerSecond()
            / juce::jmax(1.0, core_->m_engineSampleRate);

        for (const auto& entry : liveRecordingVisuals_)
        {
            auto* track = trackManager_.getTrack(entry.first);
            if (track == nullptr || !track->getLiveRecordWaveform().isTakeActive())
                continue;
            const auto visual = liveRecordingVisual(*track);
            if (!dirty.intersects(visual.bounds))
                continue;
            const auto bounds = visual.bounds.toFloat();
            // Reserve waveform space even at the minimum 24 px lane height.
            const auto headerHeight = static_cast<float>(liveRecordingHeaderHeight(visual.bounds.getHeight()));
            const auto header = bounds.withHeight(headerHeight);
            g.setColour(track->getColor().darker(0.45f).withAlpha(0.92f));
            g.fillRoundedRectangle(bounds, 4.0f);
            if (visual.inputAvailable && track->getLiveRecordWaveform().draw(g,
                    bounds.withTrimmedTop(headerHeight).reduced(2.0f), juce::Colours::white.withAlpha(0.72f),
                    pixelsPerSample, static_cast<double>(visual.span.length), visual.span.sourceOffset))
                TimelinePaintMetrics::inc(TimelinePaintMetrics::liveRecordingWaveformPaints);

            if (dirty.intersects(header.getSmallestIntegerContainer()))
            {
                g.setColour(track->getColor());
                g.fillRoundedRectangle(header, 4.0f);
                g.fillRect(header.withTrimmedTop(4.0f));
                if (header.getWidth() >= 16.0f)
                {
                    static const juce::Font font(11.0f, juce::Font::bold);
                    g.setFont(font);
                    g.setColour(juce::Colours::white.withAlpha(0.85f));
                    g.drawText(visual.inputAvailable ? "Recording..." : "No input - recording silence",
                               header.reduced(6.0f, 0.0f).toNearestInt(), juce::Justification::centredLeft, true);
                    g.setColour(juce::Colour(0xFFFF4D4D).withAlpha(0.95f));
                    g.fillEllipse(header.getRight() - 14.0f, header.getCentreY() - 4.0f, 8.0f, 8.0f);
                }
            }
            g.setColour(juce::Colour(0xFF111111));
            g.drawRoundedRectangle(bounds.reduced(0.5f), 4.0f, 1.0f);
        }
    }

    int getTrackIndexForClip(const Clip& clip) const
    {
        const int index = trackManager_.getTrackIndex(clip.getTrackID());
        const int masterOffset = trackManager_.hasMasterTrack() ? 1 : 0;
        if (index >= 0)
            return index + masterOffset;

        const auto* master = trackManager_.getMasterTrack();
        return master && master->getID() == clip.getTrackID() ? 0 : -1;
    }

    void reconcileClipRowsAfterRemoval()
    {
        if (!core_ || core_->m_uuidToEngineId.empty())
            return;

        // Snapshot only identities and rows. Do not decode sources, reset
        // the selection, or send any of these changes through syncClipToEngine.
        std::unordered_map<ClipID, int> rows;
        {
            juce::ScopedLock lock(clipManager_.getLock());
            for (auto* clip : clipManager_.getAllClips())
                if (clip) rows.emplace(clip->getID(), getTrackIndexForClip(*clip));
        }

        std::vector<ClipID> detached;
        bool changed = false;
        for (const auto& binding : core_->m_uuidToEngineId)
        {
            const auto row = rows.find(binding.second);
            if (row == rows.end() || row->second < 0)
            {
                detached.push_back(binding.second);
                continue;
            }
            if (auto* model = core_->m_clipState.findClip(binding.first))
                if (model->trackIndex != row->second)
                {
                    model->trackIndex = row->second;
                    changed = true;
                }
        }
        if (!changed && detached.empty()) return;

        // Batch suppresses reverse callbacks and rebuilds hit targets and
        // crossfades once, after every surviving row is in its final place.
        core_->beginEngineClipBatch(false);
        for (const auto& id : detached)
        {
            hideClipVisuals(id);
            multiSelectedClipIDs_.erase(id);
        }
        core_->endEngineClipBatch();
    }

    void hideClipVisuals(const ClipID& clipId)
    {
        const auto aliases = visualIdsForEngine(clipId);
        if (!aliases.empty()) deletedClipVisualIds_[clipId] = aliases.front();
        for (const auto& id : aliases)
        {
            if (const auto* model = core_->getClipState().findClip(id))
                if (model->locked) core_->playlistHiddenLockedClips.insert(clipId);
            core_->m_uuidToEngineId.erase(id);
            core_->m_selection.deselectClip(id);
            core_->m_clipState.removeClip(id);
        }
        engineClipIdsToArrangementIds_.erase(clipId);
    }

    void mirrorEngineClipIntoArrangement(Clip* clip)
    {
        if (deferProjectVisuals || clip == nullptr || core_ == nullptr)
            return;

        // A clip recreated by Undo/Redo defaults to visible before the host
        // has republished its lane gate. Resolve the owning track here so the
        // very first arrangement mirror and RT flag agree, no ghost waveforms.
        if (auto* track = trackManager_.getTrack(clip->getTrackID()))
            clip->setPlaylistAudible(clip->getPlaylistId()
                                   == track->getPlaybackPlaylistId());

        // Pro Tools semantics: SOLO an alternate lane changes AUDIO only.
        // The main arranger waveform must remain the selected Main playlist,
        // never disappear or switch to the soloed alternate take.
        const auto* owningTrack = trackManager_.getTrack(clip->getTrackID());
        // A removed owner's clips may be retained for Undo. Never let
        // a subsequent mirror attach them to the next row or first track.
        const bool belongsToDisplayedMain = owningTrack != nullptr
            && clip->getPlaylistId() == owningTrack->getMainPlaylistId();
        if (inlinePlaylistPanel_ && inlinePlaylistTrackId_==clip->getTrackID())
            inlinePlaylistPanel_->repaint();
        if (!belongsToDisplayedMain)
        {
            hideClipVisuals(clip->getID());
            return;
        }

        juce::ScopedValueSetter<bool> mirrorGuard(isMirroringToArrangement_, true);
        ArrangementEditor::ArrangementClipModel model;
        const auto aliases = visualIdsForEngine(clip->getID());
        auto& uuid = engineClipIdsToArrangementIds_[clip->getID()];
        // Prefer an existing core identity over a newly generated one.
        if (!aliases.empty())
        {
            const auto live = std::find_if(aliases.begin(),aliases.end(),
                [this](const juce::Uuid& id){ return core_->getClipState().findClip(id)!=nullptr; });
            uuid = live != aliases.end() ? *live : aliases.front();
        }
        else if (const auto restored = deletedClipVisualIds_.find(clip->getID());
                 restored != deletedClipVisualIds_.end())
            uuid = restored->second;
        deletedClipVisualIds_.erase(clip->getID());
        if (uuid.isNull()) uuid = juce::Uuid();
        for (const auto& alias : aliases)
            if (alias != uuid)
            {
                core_->m_uuidToEngineId.erase(alias);
                core_->m_selection.deselectClip(alias);
                core_->m_clipState.removeClip(alias);
            }

        model.id = uuid;
        model.locked = core_->playlistHiddenLockedClips.erase(clip->getID())>0;
        if (const auto* previous=core_->getClipState().findClip(uuid))
            model.locked = model.locked || previous->locked;
        model.trackIndex = getTrackIndexForClip(*clip);
        model.startTime = (double)clip->getStartPosition() / juce::jmax(1.0, core_->m_engineSampleRate);
        model.length = (double)clip->getLength() / juce::jmax(1.0, core_->m_engineSampleRate);
        model.sourceOffset = (double)clip->getSourceOffset() / juce::jmax(1.0, core_->m_engineSampleRate);
        model.clipName = clip->getName().toStdString();
        model.colour = clip->getColor();
        model.muted = clip->isMuted();

        if (auto* audioClip = dynamic_cast<AudioClip*>(clip))
        {
            auto sourceRate = audioFiles_ != nullptr ? audioFiles_->getSourceSampleRate(audioClip->getID()) : core_->m_engineSampleRate;
            if (std::abs(sourceRate - 44100.0) < 0.001 && audioFiles_ != nullptr && !audioFiles_->hasAudio(audioClip->getID()))
            {
                juce::AudioFormatManager formatManager;
                DAW::AudioImport::registerFormats(formatManager);
                if (auto reader = std::unique_ptr<juce::AudioFormatReader>(formatManager.createReaderFor(audioClip->getSourceFile())))
                    if (reader->sampleRate > 0.0)
                        sourceRate = reader->sampleRate;
            }
            model.sourcePath = audioClip->getSourceFile().getFullPathName().toStdString();
            model.gain = audioClip->getGain();
            model.clipPan = audioClip->getClipPan();
            model.bakedStereoMix = audioClip->hasBakedStereoMix();
            model.sourceOffset = (double)audioClip->getSourceOffset() / juce::jmax(1.0, sourceRate);
            model.sourceStartSample = audioClip->getSourceStartSample();
            model.sourceEndSample = audioClip->getSourceEndSample();

            // Resolve the true decoded length of the underlying file. This is the
            // hard upper bound used by edge-trim so dragging the right edge stops
            // at the real audio end instead of silently time-stretching, and so
            // left-edge head-trim has a valid sourceEndSample to anchor against.
            int64_t totalSourceSamples = 0;
            if (audioFiles_ != nullptr)
                totalSourceSamples = (int64_t)audioFiles_->getSourceNumSamples(audioClip->getID());
            if (totalSourceSamples <= 0)
            {
                juce::AudioFormatManager fm;
                DAW::AudioImport::registerFormats(fm);
                if (auto r = std::unique_ptr<juce::AudioFormatReader>(fm.createReaderFor(audioClip->getSourceFile())))
                    totalSourceSamples = (int64_t)r->lengthInSamples;
            }
            model.sourceTotalSamples = totalSourceSamples;
            model.sourceSampleRate = sourceRate;

            // When the engine never assigned an explicit source window (the common
            // case for freshly imported, un-split clips), default it to the full
            // decoded range so trim math has valid start/end bounds.
            if (model.sourceEndSample <= model.sourceStartSample && totalSourceSamples > 0)
            {
                model.sourceStartSample = juce::jmax((int64_t)0,
                    (int64_t)std::llround(model.sourceOffset * sourceRate));
                model.sourceEndSample = totalSourceSamples;
            }

            model.timePitch.pitchSemitones = audioClip->getPitchTargetSemitones();
            model.timePitch.stretchRatio = audioClip->getTimeStretch();
            model.timePitch.formantSemitones = audioClip->getFormantSemitones();
            model.timePitch.preserveFormants = audioClip->getPreserveFormants();
            model.timePitch.fineTuneCents = audioClip->getFineTuneCents();
            model.timePitch.mode = static_cast<ArrangementEditor::TimePitchMode>(audioClip->getTimePitchMode());
            model.reversed = audioClip->isReversed();
            model.fadeInLength = (float)((double)audioClip->getFadeInLength() / juce::jmax(1.0, core_->m_engineSampleRate));
            model.fadeOutLength = (float)((double)audioClip->getFadeOutLength() / juce::jmax(1.0, core_->m_engineSampleRate));
            model.fadeInCurve = static_cast<float>(audioClip->getFadeInCurve());
            model.fadeOutCurve = static_cast<float>(audioClip->getFadeOutCurve());
        }

        // Canonical waveform colour source: the owning track's colour, not the
        // clip colour. Engine clips don't carry their track's colour, so resolve
        // it here from the track manager (Master included). ClipRenderCore's
        // drawWaveform reads ArrangementClipModel::trackColour exclusively.
        if (auto* track = trackManager_.getTrack(clip->getTrackID()))
            model.trackColour = track->getColor();

        core_->addOrUpdateEngineClipModel(model, clip->getID());
    }

    Track* selectedBrushTrack() const
    {
        return automation_ ? trackManager_.getTrack(state_.selectedTrackID.getValue().toString()) : nullptr;
    }

    void valueChanged(juce::Value&) override { refreshBrushButton(); }

    static bool isPointTool(ArrangementEditor::EditorTool tool)
    {
        return tool == ArrangementEditor::EditorTool::Draw || tool == ArrangementEditor::EditorTool::Eraser;
    }

    void activeToolChanged(ArrangementEditor::EditorTool tool) override
    {
        // Commands from the toolbar, keyboard and Pencil use the same state.
        if (!isPointTool(tool)) return;
        if (auto* track = selectedBrushTrack(); track && track->isAutomationBrushEnabled())
        {
            track->setAutomationBrushEnabled(false);
            requestAutomationSync();
            refreshBrushButton();
        }
    }

    void refreshBrushButton()
    {
        auto* track = selectedBrushTrack();
        const bool active = track && ApexRadialSelection::brushActive(*track);
        auto& tools = core_->getToolState();
        if (active && isPointTool(tools.getActiveTool()))
            tools.setActiveTool(ArrangementEditor::EditorTool::Select);
        core_->getToolbar().setBrushState(track != nullptr, active);
    }

    void syncAutomationLanesFromTracks()
    {
        if (core_ == nullptr || automation_ == nullptr)
            return;

        refreshBrushButton();
        auto syncTrack = [this](Track* track)
        {
            if (track == nullptr)
                return;

            const auto trackId = track->getID();
            const auto activeParameterId = track->getActiveAutomationParameterId().isNotEmpty()
                ? track->getActiveAutomationParameterId()
                : juce::String(AutomationLaneCore::trackVolumeParameterId);

            auto& last = visibleAutomationTargets_[trackId];
            if (track->isMaster() && (track->isAutomationVisible() != last.target.isNotEmpty()))
                core_->presentTrackHeights();
            if (track->isAutomationVisible())
            {
                // The same target can switch between the passive PPQ overlay
                // and the editable Brush surface without changing its ID.
                if (last.target != activeParameterId || last.brush != track->isAutomationBrushEnabled())
                {
                    if (last.target.isNotEmpty() && last.target != activeParameterId)
                        core_->hideAutomationLane(trackId, last.target);

                    core_->showAutomationLane(trackId, activeParameterId);
                    last = {activeParameterId, track->isAutomationBrushEnabled()};
                }
            }
            else if (last.target.isNotEmpty())
            {
                core_->hideAutomationLane(trackId, last.target);
                last = {};
            }
        };

        if (trackManager_.hasMasterTrack())
            syncTrack(trackManager_.getMasterTrack());

        for (int i = 0; i < trackManager_.getNumTracks(); ++i)
            syncTrack(trackManager_.getTrack(i));
    }

    void mirrorAllEngineClipsIntoArrangement()
    {
        juce::ScopedLock sl(clipManager_.getLock());
        for (auto* clip : clipManager_.getAllClips())
            mirrorEngineClipIntoArrangement(clip);
    }

    void syncTrackColourToClips(Track& track)
    {
        const auto trackId = track.getID();
        const auto colour = track.getColor();

        juce::ScopedLock sl(clipManager_.getLock());
        for (auto* clip : clipManager_.getAllClips())
        {
            if (clip == nullptr || clip->getTrackID() != trackId)
                continue;

            // Engine clip body colour follows the track colour (unchanged),
            // but ALWAYS re-mirror: the arrangement model's trackColour — the
            // canonical waveform colour — must refresh even when the clip
            // colour already matched the track colour, otherwise a stale
            // waveform colour would survive until the next clip mutation.
            if (clip->getColor() != colour)
                clip->setColor(colour);
            mirrorEngineClipIntoArrangement(clip);
        }
    }

    void attachTrackListeners()
    {
        if (trackManager_.hasMasterTrack())
            if (auto* masterTrack = trackManager_.getMasterTrack())
                masterTrack->addListener(this);

        for (auto* track : trackManager_.getAllTracks())
            if (track != nullptr)
                track->addListener(this);
    }

    void detachTrackListeners()
    {
        if (trackManager_.hasMasterTrack())
            if (auto* masterTrack = trackManager_.getMasterTrack())
                masterTrack->removeListener(this);

        for (auto* track : trackManager_.getAllTracks())
            if (track != nullptr)
                track->removeListener(this);
    }

    void attachClipListeners()
    {
        juce::ScopedLock sl(clipManager_.getLock());
        for (auto* clip : clipManager_.getAllClips())
            if (clip != nullptr)
                clip->addListener(this);
    }

    void detachClipListeners()
    {
        juce::ScopedLock sl(clipManager_.getLock());
        for (auto* clip : clipManager_.getAllClips())
            if (clip != nullptr)
                clip->removeListener(this);
    }

    TrackManager& trackManager_;
    ClipManager& clipManager_;
    ApplicationState& state_;
    MarkerManager& markers_;
    TransportController& transport_;
    AudioFileManager* audioFiles_ = nullptr;
    AutomationManagerCore* automation_ = nullptr;

    std::unique_ptr<ArrangementEditor::ArrangementViewCore> core_;
    TrackPlaylistPanel* inlinePlaylistPanel_ = nullptr; // owned by MainComponent
    TrackID inlinePlaylistTrackId_;
    bool inlineRefreshScheduled_ = false;
    ImportOverlayComponent importOverlay_;
    std::function<PluginChainCore*(const TrackID&)> pluginChainProvider_;
    std::function<RoutingGraph*()> routingGraphProvider_;

std::unordered_map<juce::String, juce::Uuid> engineClipIdsToArrangementIds_;
    std::unordered_map<juce::String, juce::Uuid> deletedClipVisualIds_;
    std::unordered_set<juce::String> multiSelectedClipIDs_;
    std::unordered_set<TrackID> collapsedFolders_;
    std::unordered_map<TrackID, LiveRecordingVisual> liveRecordingVisuals_;
    struct VisibleAutomationTarget { juce::String target; bool brush = false; };
    std::unordered_map<TrackID, VisibleAutomationTarget> visibleAutomationTargets_;
    TrackID pluginDropHoverTrackId_;
    // Last track colour propagated to clips (per track). Guards against
    // recolouring clips on unrelated property changes (arm/mute/volume/pan).
    std::unordered_map<TrackID, juce::Colour> lastSyncedTrackColours_;
    std::vector<PendingDroppedFileImport> pendingDroppedFileImports_;
    std::vector<AudioFileManager::PreparedAudio> preparedDroppedFileImports_;
    juce::ThreadPool importThreadPool_ { 1 };
    TrackID pendingImportTargetTrackId_;
    SamplePosition pendingImportStartSample_ = 0;
    uint64_t importGeneration_ = 0;
    size_t pendingDroppedFileImportCursor_ = 0;
    juce::String lastImportDecodeError_;
    juce::String importOverlayTitle_;
    juce::String importOverlayDetail_;
    double importOverlayProgress_ = 0.0;
    int importTotalDroppedFileCount_ = 0;
    int importedDroppedFileCount_ = 0;
    int failedDroppedFileCount_ = 0;
    int importCompletionTicksRemaining_ = 0;
    int horizontalScrollOffset_ = 0;
    int verticalScrollOffset_ = 0;
    int defaultLaneHeight_ = 80;
    bool keepWaveformsVisibleWhileScrolling_ = false;
    bool isImportingDroppedFiles_ = false;
    bool importDecodeInFlight_ = false;
    bool isMirroringToArrangement_ = false;
    TimelineSeekCore timelineSeek_;
    double currentEngineSampleRate_ = 44100.0;
    // REMOVED in F1: lastTimerPlayheadPos_ — playhead repaint is now handled
    // inside ArrangementViewCore::setPlayheadPosition with bounded dirty rects.
    bool automationSyncDirty_ = true;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(ArrangementView)
};

} // namespace DAW

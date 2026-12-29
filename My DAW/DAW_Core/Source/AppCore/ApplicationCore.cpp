#include "../UtilityCore/PluginDspPolicy.h"
#include "../AudioEngineCore/AudioImportFormatsCore.h"
#include "PlaylistCallbackSafetyCore.h"
#include "ApplicationCore.h"
#include "../StateCore/ProjectKeyName.h"
#include "../AutoKeyCore/AutoKeySession.h"
#include "../TransportCore/LoopPlaybackBlock.h"
#include "../UICore/CrashRecoveryDialogComponent.h"
#include "../PluginHostCore/ApexNativePluginFormat.h"
#include "../PluginHostCore/PluginInstanceCore.h"
#include "../VocalTuneCore/IApexTuneEngineAdapter.h"
#include "../VocalTuneUI/ApexTuneEditorComponent.h"
#include "../VocalTuneCore/ApexTuneIntegrationCore.h"
#include "../VocalTuneCore/ApexTuneReplaceClip.h"
#include "../PluginScanCore/PluginScanAuditLogCore.h"
#include "../Automation/AutomationLaneStoreCore.h"
#include <unordered_map>

// Diagnostic logging from the audio thread causes disk I/O that exceeds
// the 1.45ms budget at 64-sample buffer, producing zipper/dropouts.
// Disabled by default. Enable only for development debugging.
#ifndef APEX_APP_DIAG_LOGS
#define APEX_APP_DIAG_LOGS 0
#endif

namespace DAW {

namespace
{
    static void appendStartupTrace(const juce::String& stage)
    {
        // Monotonic elapsed/step timings expose whether recovery, DSP setup,
        // automation or Bubblegum is actually holding up the startup panel.
        // No file I/O or clocks are touched from the realtime audio callback.
        const auto nowMs = juce::Time::getMillisecondCounterHiRes();
        static const double firstMs = nowMs;
        static double previousMs = nowMs;
        const auto elapsedMs = nowMs - firstMs;
        const auto stepMs = nowMs - previousMs;
        previousMs = nowMs;

        auto dir = juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
            .getChildFile("DAW_Core");
        dir.createDirectory();

        auto file = dir.getChildFile("startup_trace.log");
        auto line = juce::Time::getCurrentTime().toString(true, true)
            + " [ApplicationCore] +" + juce::String(elapsedMs, 1)
            + "ms step=" + juce::String(stepMs, 1)
            + "ms " + stage + "\n";
        file.appendText(line, false, false, "\n");
    }

    class ApplicationCoreVocalTuneAdapter final : public apex::vocaltune::IApexTuneEngineAdapter
    {
    public:
        explicit ApplicationCoreVocalTuneAdapter(ApplicationCore& owner)
            : owner_(owner)
        {
        }

        apex::vocaltune::ApexTuneAudioPayload loadClipMonoAudio(const juce::String& clipId) override
        {
            apex::vocaltune::ApexTuneAudioPayload payload;

            juce::File sourceFile;
            {
                // The worker must not retain a raw clip pointer while the
                // message thread deletes or restores that clip.
                auto& clips=owner_.getClipManager();
                const juce::ScopedLock lock(clips.getLock());
                auto* clip=dynamic_cast<AudioClip*>(clips.getClip(clipId));
                if(!clip) return payload;
                sourceFile=clip->getSourceFile();
            }
            if (!sourceFile.existsAsFile())
                return payload;

            juce::AudioFormatManager formatManager;
            DAW::AudioImport::registerFormats(formatManager);

            std::unique_ptr<juce::AudioFormatReader> reader(formatManager.createReaderFor(sourceFile));
            if (reader == nullptr || reader->lengthInSamples <= 0 || reader->numChannels <= 0
                || reader->lengthInSamples > std::numeric_limits<int>::max()
                || !std::isfinite(reader->sampleRate) || reader->sampleRate <= 0)
                return payload;

            juce::AudioBuffer<float> buffer((int) reader->numChannels, (int) reader->lengthInSamples);
            if (!reader->read(&buffer, 0, (int) reader->lengthInSamples, 0, true, true))
                return payload;

            payload.samples.assign((size_t) reader->lengthInSamples, 0.0f);
            if (reader->numChannels == 1)
            {
                const auto* src = buffer.getReadPointer(0);
                std::copy(src, src + reader->lengthInSamples, payload.samples.begin());
            }
            else
            {
                const float invNumChannels = 1.0f / (float) reader->numChannels;
                for (int sample = 0; sample < (int) reader->lengthInSamples; ++sample)
                {
                    float sum = 0.0f;
                    for (int channel = 0; channel < (int) reader->numChannels; ++channel)
                        sum += buffer.getReadPointer(channel)[sample];
                    payload.samples[(size_t) sample] = sum * invNumChannels;
                }
            }

            payload.sampleRate = reader->sampleRate;
            payload.sourceFile = sourceFile;
            return payload;
        }

        void scheduleBackgroundJob(std::function<void()> job) override
        {
            if (accepting_->load()) owner_.queueVocalTuneBackgroundJob(std::move(job));
        }

        void postToMessageThread(std::function<void()> task) override
        {
            juce::MessageManager::callAsync([accepting = accepting_, fn = std::move(task)]
            {
                if (accepting->load()) fn();
            });
        }

        void showEditorWindow(std::unique_ptr<juce::Component> editor,
                              const juce::String& title) override
        {
            juce::Component* parent = nullptr;
           #if JUCE_ANDROID || JUCE_IOS
            auto* kiosk = dynamic_cast<juce::ResizableWindow*>(juce::Desktop::getInstance().getKioskModeComponent());
            parent = kiosk ? kiosk->getContentComponent() : nullptr;
            if (!parent) { showError(title, "The APEX window is unavailable."); return; }
           #endif
            if (auto* tune = dynamic_cast<apex::vocaltune::ApexTuneEditorComponent*>(editor->getChildComponent(0)))
                tune->onCloseEditor = [this, safe = juce::Component::SafePointer<juce::Component>(editor.get())]
                {
                    if (safe) dismissEditor(*safe);
                };

            auto instance = std::make_unique<PluginInstanceCore>(
                ApexNativePluginFormat::createVocalTuneRegion(std::move(editor)));
            instance->onEditorClosed = [this, accepting = accepting_]
            {
                // Do not destroy the PluginInstanceCore inside its own callback.
                juce::MessageManager::callAsync([this, accepting]
                {
                    if (!accepting->load()) return;
                    editors_.erase(std::remove_if(editors_.begin(), editors_.end(),
                        [](const auto& item) { return !item->isEditorCreated(); }), editors_.end());
                });
            };
            instance->openRegionEditor(parent);
            if (!instance->isEditorCreated()) { showError(title, "Could not open Vocal Tune."); return; }
            editors_.push_back(std::move(instance));
        }

        void revealEditor(juce::Component& child) override
        {
            if (auto* window = child.findParentComponentOfClass<PluginInstanceCore::PluginEditorWindow>())
            {
                window->setVisible(true);
                window->toFront(true);
                window->clampToScreen();
            }
        }

        void dismissEditor(juce::Component& child) override
        {
            if (auto* window = child.findParentComponentOfClass<PluginInstanceCore::PluginEditorWindow>())
                window->closeButtonPressed(); // two-phase asynchronous editor release
        }

        void closeProjectEditors() override { editors_.clear(); }
        void closeForShutdown() override
        {
            accepting_->store(false);
            closeProjectEditors();
        }

        void markProjectDirty() override
        {
            owner_.markProjectDirty("vocal_tune_changed");
        }

        void showError(const juce::String& title, const juce::String& message) override
        {
            juce::AlertWindow::showMessageBoxAsync(juce::AlertWindow::WarningIcon, title, message);
        }

        void transportCommand(apex::vocaltune::TuneTransport command) override
        {
            using Command = apex::vocaltune::TuneTransport;
            auto& transport = owner_.getTransport();
            owner_.tuneAudition().stop();
            switch (command)
            {
                case Command::play: if (!transport.isPlaying()) transport.play(); break;
                case Command::stop: transport.stop(); break;
                case Command::returnToStart: transport.returnToZero(); break;
            }
        }

        void audition(const apex::vocaltune::ApexTuneAudition::Source& source, double rate,
                      const apex::vocaltune::ApexTuneNote& note, bool restart) override
        {
            if (!owner_.getTransport().isPlaying() && !owner_.getTransport().isRecording())
                owner_.tuneAudition().play(source, rate, note, restart);
        }

        void endAudition(const apex::vocaltune::ApexTuneAudition::Source& source) override
        {
            owner_.tuneAudition().stop(source);
        }

        apex::vocaltune::TuneTimeline timeline(const juce::String& id, double sr, int64_t samples) const override
        {
            const auto* clip = dynamic_cast<AudioClip*>(owner_.getClipManager().getClip(id));
            const auto deviceRate = owner_.getCurrentSampleRate();
            if (!clip || deviceRate <= 0 || sr <= 0) return {};
            const auto bounds = SoundEngine::ApexSourceReadContractCore::makeSourceBounds(
                clip->getSourceOffset(), clip->getSourceStartSample(), clip->getSourceEndSample(), samples);
            if (!bounds.valid) return {};
            return {clip->getStartPosition(), clip->getProcessedTimelineLength(), bounds.sourceStartBound,
                    bounds.sourceEndBound, sr / (deviceRate * juce::jmax(.01f, clip->getTimeStretch())), clip->isReversed()};
        }

        int64_t getClipPlayhead(const juce::String& id, double sr, int64_t samples) const override
        {
            const auto map = timeline(id,sr,samples);
            const auto p = getTransportSamplePosition();
            return p >= map.projectStart && p < map.projectStart + map.length ? map.toSource(p) : -1;
        }

        void seekInClip(const juce::String& id, double sr, int64_t samples, int64_t at) override
        {
            const auto map = timeline(id,sr,samples);
            if (map.length) seekProject(map.toProject(at));
        }

        void seekProject(int64_t at) override
        {
            auto& transport=owner_.getTransport();
            if (transport.isRecording()) return;
            owner_.tuneAudition().stop();
            transport.seekFromEditor(at);
        }

        void loopInClip(const juce::String& id, double sr, int64_t samples, apex::vocaltune::TuneLoopRange range) override
        {
            const auto map = timeline(id,sr,samples);
            if (!map.length) return;
            if (range.first>=range.second) { loopProject({}); return; }
            auto a=map.toProject(range.first,true), b=map.toProject(range.second,true);
            if (a!=b) loopProject({std::min(a,b),std::max(a,b)});
        }

        apex::vocaltune::TuneLoopRange projectLoop() const override
        {
            auto& transport=owner_.getTransport();
            if (!transport.isLooping()) return {};
            auto [a,b]=transport.getLoopRange();
            return {a,b};
        }

        void loopProject(apex::vocaltune::TuneLoopRange range) override
        {
            auto& transport=owner_.getTransport();
            if (transport.isRecording()) return;
            const auto [a,b]=range;
            if (a>=b) { transport.setLooping(false); return; }
            transport.setLoopRange(a,b);
            if (transport.getPosition() < a || transport.getPosition() >= b) transport.seekFromEditor(a);
            transport.setLooping(true);
        }

        apex::vocaltune::TuneLoopRange clipLoop(const juce::String& id, double sr, int64_t samples) const override
        {
            auto& transport = owner_.getTransport();
            const auto map = timeline(id,sr,samples);
            if (!transport.isLooping() || !map.length) return {};
            auto [a,b] = transport.getLoopRange();
            if (a >= b || a < map.projectStart || b > map.projectStart + map.length) return {};
            auto start = map.toSource(a,true), end = map.toSource(b,true);
            return {std::min(start,end),std::max(start,end)};
        }

        int64_t getTransportSamplePosition() const override
        {
            return (int64_t) owner_.getTransport().getPosition();
        }

    private:
        std::vector<std::unique_ptr<PluginInstanceCore>> editors_;
        const std::shared_ptr<std::atomic<bool>> accepting_ = std::make_shared<std::atomic<bool>>(true);
        ApplicationCore& owner_;
    };
}

ApplicationCore::ApplicationCore()
    : pluginScanner_([this](int tonality) { return sendAutoKey(tonality); },
                     [this](double bpm) { applyDetectedTempo(bpm); },
                     [this](int key) { applyDetectedKey(key); },
                     [this](juce::Component& anchor,int key) { if(onAutoKeyTracks) onAutoKeyTracks(anchor,key); })
{
    auto& formats = pluginScanner_.getFormatManager();
    for (int i = 0; i < formats.getNumFormats(); ++i)
        if (auto* native = dynamic_cast<ApexNativePluginFormat*>(formats.getFormat(i)))
            native->onVocalTuneEdited = [this, owner = std::weak_ptr<int>(vocalTuneOwner_)](juce::AudioProcessor* changed)
            {
                if (owner.expired()) return;
                // Ignore a deferred notification from a removed or replaced chain.
                for (const auto& entry : pluginChains_)
                    if (auto* chain = entry.second.get())
                        for (int s = 0; s < chain->getNumSlots(); ++s)
                            if (auto* slot = chain->getSlot(s); slot && slot->getProcessor() == changed)
                            {
                                markProjectDirty("vocal_tune_transfer");
                                return;
                            }
            };
}

void ApplicationCore::applyDetectedKey(int index)
{
    auto key = projectKeyName(index);
    if (key.isEmpty() || getState().projectKey.getValue().toString() == key) return;
    getState().projectKey.setValue(key);
    markProjectDirty("detected_key");
}

void ApplicationCore::applyDetectedTempo(double bpm)
{
    if (!transport_ || !std::isfinite(bpm) || bpm < 20 || bpm > 999) return;
    transport_->setTempo(bpm);
    markProjectDirty("detected_tempo");
}

bool ApplicationCore::tuneTrack(const TrackID& id, int key, juce::String& error)
{
    auto* track=trackManager_ ? trackManager_->getTrack(id) : nullptr;
    if (!track || track->getRole()!=TrackRole::Audio || track->isMaster() || key<0 || key>=24)
        return false;
    auto* chain=getPluginChain(id);
    using LiveTune = apex::v3::native::Processor;
    bool found=false;
    for (int i=0;i<chain->getNumSlots();++i)
        if (auto* slot=chain->getSlot(i))
            if (auto* tune=dynamic_cast<LiveTune*>(slot->getProcessor())) {
                tune->applyAutoKey(key); found=true;
            }
    if (found) return true;
    juce::PluginDescription desc;
    LiveTune::describe(desc);
    const int i=chain->appendPlugin(desc,pluginScanner_.getFormatManager(),error);
    if (i<0) return false;
    auto* tune=dynamic_cast<LiveTune*>(chain->getSlot(i)->getProcessor());
    if (!tune) { chain->removePlugin(i); error="Could not initialize Live Tune."; return false; }
    tune->applyAutoKey(key);
    return true;
}

int ApplicationCore::sendAutoKey(int tonality)
{
    if (!trackManager_) return 0;
    const int receivers = sendAutoKeyToSession(tonality, *trackManager_, pluginChains_, clipRegionPluginCore_);
    if (receivers > 0) markProjectDirty("live_tune_auto_key");
    return receivers;
}

ApplicationCore::~ApplicationCore()
{
    shutdown();
}

void ApplicationCore::initialize()
{
    DBG("ApplicationCore::initialize() - Starting DAW subsystems");
    appendStartupTrace("initialize.begin");

    // ── Crash recovery & session lock — must be first, before any UI ─────────
    recoverySession_  = std::make_unique<RecoverySessionCore>();
    crashRecovery_    = std::make_unique<CrashRecoveryCore>();
    autosaveManager_  = std::make_unique<AutosaveManagerCore>();

    recoverySession_->startSession(ProjectInfo::versionString);
    appendStartupTrace("initialize.recovery.ready");

    // Session-global fader format core — single source of truth for all
    // fader/meter format math across audio, UI, and persistence.
    FaderRangeCore::setGlobalInstance(&faderRangeCore_);
    faderRangeCore_.addListener(this);
    appendStartupTrace("initialize.fader.ready");

    // Initialize subsystems in dependency order
    transport_ = std::make_unique<TransportController>(appState_);
    trackManager_ = std::make_unique<TrackManager>();
    clipManager_ = std::make_unique<ClipManager>();
    markerManager_ = std::make_unique<MarkerManager>();
    routingGraph_ = std::make_unique<RoutingGraph>();

    // Quick Track Builder: project-scoped role-color families. Seed is
    // random per session; New Project reseeds so each song develops its
    // own visual language while saved projects restore their exact map.
    quickTrackColors_ = std::make_unique<QuickTrackColorSystem>(
        juce::Random::getSystemRandom().nextInt64());
    appendStartupTrace("initialize.quick-track-colors.ready");

    // C11: refuse deletion of any track with an actively-recording take so
    // the recording engine's resolved take pointers can never dangle.
    trackManager_->trackDeletionGate = [this](const TrackID& id)
    {
        return ! recordingEngine_.isTrackBeingRecorded(id);
    };
    vocalTuneEngineAdapter_ = std::make_unique<ApplicationCoreVocalTuneAdapter>(*this);
    vocalTuneIntegration_ = std::make_unique<apex::vocaltune::ApexTuneIntegrationCore>(*vocalTuneEngineAdapter_);
    vocalTuneIntegration_->onReplaceClip = [this, owner = std::weak_ptr<int>(vocalTuneOwner_)]
        (ApexTuneReplaceClip::Snapshot snapshot, apex::vocaltune::ApexTuneEditorComponent& editor)
    {
        if (owner.expired()) return;
        const auto canEdit = [this, owner]
        {
            return !owner.expired() && !projectStateRestoreSuspensionActive_.load()
                && !isOfflineRendering_.load() && !getTransport().isRecording()
                && !getRecordingEngine().isRecording();
        };
        if (!canEdit())
        {
            vocalTuneEngineAdapter_->showError("Replace Clip", "Finish recording or exporting before replacing a clip.");
            return;
        }
        editor.setWritingClip(true);
        juce::Component::SafePointer<apex::vocaltune::ApexTuneEditorComponent> safe(&editor);
        vocalTuneEngineAdapter_->scheduleBackgroundJob([this, snapshot = std::move(snapshot), safe, canEdit]() mutable
        {
            const auto folder = juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
                .getChildFile("DAW_Core").getChildFile("Media").getChildFile("Vocal Tune");
            std::shared_ptr<ApexTuneReplaceClip::Prepared> prepared;
            try { prepared = ApexTuneReplaceClip::prepare(snapshot, folder); }
            catch (const std::exception&) { /* Report allocation or decoder failures below. */ }
            vocalTuneEngineAdapter_->postToMessageThread(
                [this, safe, snapshot = std::move(snapshot), prepared = std::move(prepared), canEdit]() mutable
                {
                    if (!safe) return;
                    safe->setWritingClip(false);
                    if (!safe->isShowing()) return;
                    if (!prepared)
                    {
                        vocalTuneEngineAdapter_->showError("Replace Clip",
                            "Could not save and verify the tuned audio. Check storage space. The clip is unchanged.");
                        return;
                    }
                    auto command = std::make_unique<ApexTuneReplaceClip>(*clipManager_, audioFileManager_,
                        *vocalTuneIntegration_, std::move(snapshot), std::move(prepared), canEdit, [this]
                        {
                            tuneAudition().stop();
                            markProjectDirty("vocal_tune_replace_clip");
                        });
                    if (!CommandManager::getInstance().executeChecked(std::move(command)))
                        vocalTuneEngineAdapter_->showError("Replace Clip",
                            "The clip changed or is busy. Review the tuning and try again.");
                });
        });
    };
    appendStartupTrace("initialize.core-subsystems.ready");

    // Project manager — wired to all serializable subsystems
    projectManager_ = std::make_unique<ProjectManager>();
    // AutosaveManagerCore is the sole production autosave authority.  Keep
    // ProjectManager's legacy path available for standalone tools, but do not
    // allow a second timer writer in the application.
    projectManager_->setExternalAutosaveManaged(true);
    projectManager_->setSubsystems({
        trackManager_.get(),
        clipManager_.get(),
        transport_.get(),
        markerManager_.get(),
        routingGraph_.get(),
        &faderRangeCore_,
        &appState_,
        this,  // ApplicationCore for plugin serialization
        &folderBus_,
        bubblegumV2_.getMasterRoute(),
        &automationManager_  // automation lanes — save/restore
    });
    appendStartupTrace("initialize.project-manager.ready");

    // ── Autosave manager — wire to project manager ────────────────────────────
    autosaveManager_->prepare(*projectManager_, recoverySession_.get());
    projectManager_->onProjectEdited = [this](const juce::String& reason)
    {
        if (reason.startsWith("vocal_tune") || reason == "live_tune_auto_key")
            audioEngine_.freezes().clear();
        if (autosaveManager_) autosaveManager_->markDirty(reason);
    };
    appendStartupTrace("initialize.autosave.ready");

    // Wire query lambdas so autosave gates poll live state without callbacks
    autosaveManager_->setIsRecordingQuery([this]() { return recordingEngine_.isRecording(); });
    autosaveManager_->setIsExportingQuery([this]()
    {
        return isOfflineRendering_.load(std::memory_order_acquire)
            || projectStateRestoreSuspensionActive_.load(std::memory_order_acquire);
    });

    // Wire autosave status callbacks
    autosaveManager_->onAutosaveSucceeded = [](const juce::String& t)
    {
        juce::Logger::writeToLog("[Autosave] Success: " + t);
    };
    autosaveManager_->onAutosaveFailed = [](const juce::String& reason)
    {
        juce::Logger::writeToLog("[Autosave] FAILED: " + reason);
    };

    // Force CommandManager singleton initialization (wires EditUndo/EditRedo)
    CommandManager::getInstance();

    // Audio engine — wired to track, clip, transport, routing, and audio file subsystems
    pluginPlayheadInfoCore_.setTransportController(transport_.get());
    clipRegionPluginCore_.setPlayheadInfoCore(&pluginPlayheadInfoCore_);
    audioEngine_.setSubsystems(trackManager_.get(), clipManager_.get(),
                               transport_.get(), routingGraph_.get(),
                               &audioFileManager_);
    publishPluginChainsSnapshot();   // C3: initial (likely empty) chain-map snapshot
    // C10: pre-create heavy per-clip DSP cores on the message thread at
    // clip creation / recreation (import, project load, undo/redo).
    clipManager_->onAudioClipReady = [this](const ClipID& clipId)
    {
        audioEngine_.prewarmClipDSP(clipId);
    };
    audioEngine_.setPluginPlayheadInfoCore(&pluginPlayheadInfoCore_);
    audioEngine_.setClipRegionPluginCore(&clipRegionPluginCore_);
    audioEngine_.setFolderBusStateModel(&folderBusStateModel_);
    audioEngine_.setMidiPlayback(&midiPlayback_);
    audioEngine_.setMidiInput(&midiInput_);
    audioEngine_.setVirtualKeyboard(&virtualKeyboard_);
    audioEngine_.setAutomationManager(&automationManager_);
    trackPeakMeterManager_.setTracks(trackManager_.get());
    audioEngine_.setVocalTuneIntegration(vocalTuneIntegration_.get());
    appendStartupTrace("initialize.audio-engine.wired");

    midiInput_.setSubsystems(trackManager_.get(), clipManager_.get(), &appState_, transport_.get(), &virtualKeyboard_);
    midiInput_.setAllAvailableInputsEnabled(true);
    clickEngine_.setSubsystems(transport_.get(), &clickState_);
    pluginAutomationRecorderCore_.setSubsystems(&automationManager_,
                                                &pluginAutomationGestureCore_,
                                                [this] { return transport_ != nullptr && transport_->isPlaying(); },
                                                [this] { return transport_ != nullptr ? (int64_t)transport_->getPosition() : 0; });
    pluginAutomationRecorderCore_.setSampleRateProvider([this] { return currentSampleRate_; });
    pluginAutomationRecorderCore_.setLaneWrittenCallback([this](const LastTouchedPluginParameter& target, const juce::String& parameterId)
    {
        if (trackManager_ == nullptr || !target.isValid())
            return;

        if (auto* track = trackManager_->getTrack(target.trackId))
        {
            track->setAutomationVisible(true);
            track->setActiveAutomationParameterId(parameterId);
            auto order = track->getAutomationParameterOrder();
            if (!order.contains(parameterId))
            {
                order.add(parameterId);
                track->setAutomationParameterOrder(order);
            }
        }
    });
    pluginAutomationRecorderCore_.start60Hz();
    appendStartupTrace("initialize.automation.ready");

    // Recording engine — captures input audio to armed tracks
    recordingEngine_.setSubsystems(trackManager_.get(), clipManager_.get(),
                                    transport_.get(), &audioFileManager_);
    audioEngine_.setPostFaderRecordTap(
        &recordingEngine_,
        [](void* context, const TrackID& trackId,
           const juce::AudioBuffer<float>& postFaderBuffer,
           int numSamples, bool captureThisBlock) noexcept
        {
            static_cast<RecordingEngine*>(context)->processPostFaderBlock(
                trackId, postFaderBuffer, numSamples, captureThisBlock);
        });
    recordingEngine_.setRecordingFinalizedCallback([this]
    {
        if (autosaveManager_)
            autosaveManager_->onRecordingFinalized();
    });
    liveInputMonitor_.setSubsystems(trackManager_.get(), transport_.get());

    // Sync routing graph with track lifecycle
    trackManager_->addListener(this);
    routingGraph_->addListener(this);
    transport_->addListener(this);

    auto* masterTrack = trackManager_->createMasterTrack();
    masterTrack->addListener(this);
    masterBus_.bindMasterTrack(masterTrack);
    masterBus_.setPluginChain(getPluginChain(masterTrack->getID()));
    masterTrack->setPluginChain(getPluginChain(masterTrack->getID()));
    appendStartupTrace("initialize.master-track.ready");
    DBG("[ApplicationCore] Master identity source = Track::isMaster(), id=" + masterTrack->getID());

    // Sync the routing graph master node's trackId to the real master Track ID.
    // The graph initialises it as "master" (a sentinel string) but cable routing
    // resolves anchors by TrackID — it must match the actual master strip ID.
    if (auto* masterNode = routingGraph_->getMasterNode())
        masterNode->trackId = masterTrack->getID();

    // Initialize interaction mode manager (auto-detects touch/mouse)
    interactionManager_ = std::make_unique<InteractionModeManager>();

    // Initialize gamepad support (disabled by default)
    gamepadManager_ = std::make_unique<GamepadManager>();
    gamepadMapper_ = std::make_unique<GamepadMapper>(*gamepadManager_);

    // Gamepad is OFF by default
    gamepadManager_->setEnabled(false);
    gamepadMapper_->setEnabled(false);

    // Initialize Bubblegum V2 system — send-only routing with visual feedback
    bubblegumV2_.init(*routingGraph_, *trackManager_);
    appendStartupTrace("initialize.bubblegum.ready");

    // Create a default track for testing
    trackManager_->createTrack("Track 1");
    appendStartupTrace("initialize.default-track.ready");

    DBG("ApplicationCore::initialize() - DAW subsystems initialized successfully");
    DBG("ApplicationCore: Gamepad support available (disabled by default)");
    appendStartupTrace("initialize.complete");
#if defined(APEX_ENABLE_EXPERIMENTAL_GRAPH_PDC_PREFLIGHT) && APEX_ENABLE_EXPERIMENTAL_GRAPH_PDC_PREFLIGHT
    if(auto* message=juce::MessageManager::getInstanceWithoutCreating())
        if(message->isThisTheMessageThread())
            startTimer(40);
#endif
}

void ApplicationCore::shutdown()
{
    if (shutdownComplete_)
        return;

    // Close the realtime admission boundary before releasing chain ownership.
    // MainComponent normally removes/closes the device first, but ApplicationCore
    // also owns a public shutdown path; this makes the lifetime contract
    // explicit for both callers and reuses the existing callback drain rather
    // than adding a sleep-based grace period.
    const bool wasAlreadySuspended =
        projectStateRestoreSuspensionActive_.exchange(true, std::memory_order_acq_rel);
    if (!waitForRealtimeDeviceCallbacksToDrain(2000))
    {
        if (!wasAlreadySuspended)
            projectStateRestoreSuspensionActive_.store(false, std::memory_order_release);
        jassertfalse;
        juce::Logger::writeToLog(
            "[APPLICATION] shutdown aborted: realtime callbacks did not drain");
        return;
    }

    vocalTuneOwner_.reset();
    DBG("ApplicationCore::shutdown() - Shutting down DAW subsystems");
#if defined(APEX_ENABLE_EXPERIMENTAL_GRAPH_PDC_PREFLIGHT) && APEX_ENABLE_EXPERIMENTAL_GRAPH_PDC_PREFLIGHT
    stopTimer();
#endif

    recordingEngine_.shutdown();

    // ── Clean shutdown marker — must be before any subsystem teardown ─────────
    if (autosaveManager_)
    {
        const auto autosaveDrained = autosaveManager_->shutdown();
        if (!autosaveDrained)
        {
            juce::Logger::writeToLog(
                "[APPLICATION] autosave worker did not drain before bounded shutdown; "
                "publication authority was revoked");
        }
    }
    if (recoverySession_ && !(autosaveManager_ && autosaveManager_->shouldKeepRecoveryOnShutdown()))
        recoverySession_->markCleanShutdown();

    if (trackManager_)
    {
        for (int i = 0; i < trackManager_->getNumTracks(); ++i)
            if (auto* track = trackManager_->getTrack(i))
                track->removeListener(this);

        if (trackManager_->hasMasterTrack())
            trackManager_->getMasterTrack()->removeListener(this);
    }

    // Shutdown in reverse order of initialization
    if (vocalTuneEngineAdapter_) vocalTuneEngineAdapter_->closeForShutdown();
    vocalTuneThreadPool_.removeAllJobs(true, -1);
    audioEngine_.setVocalTuneIntegration(nullptr);
    vocalTuneIntegration_.reset();
    vocalTuneEngineAdapter_.reset();
    releaseAllPluginChainsForShutdown();
    gamepadMapper_.reset();
    gamepadManager_.reset();
    interactionManager_.reset();
    midiInput_.shutdown();
    projectManager_.reset();
    if (trackManager_) trackManager_->removeListener(this);
    if (routingGraph_) routingGraph_->removeListener(this);
    if (transport_)    transport_->removeListener(this);
    pluginAutomationRecorderCore_.stop60Hz();
    routingGraph_.reset();
    markerManager_.reset();
    clipManager_.reset();
    trackPeakMeterManager_.setTracks(nullptr);
    trackManager_.reset();
    transport_.reset();
    faderRangeCore_.removeListener(this);
    FaderRangeCore::setGlobalInstance(nullptr);

    shutdownComplete_ = true;
    projectStateRestoreSuspensionActive_.store(false, std::memory_order_release);

    DBG("ApplicationCore::shutdown() - DAW subsystems shut down successfully");
}

#if defined(APEX_ENABLE_EXPERIMENTAL_GRAPH_PDC_PREFLIGHT) && APEX_ENABLE_EXPERIMENTAL_GRAPH_PDC_PREFLIGHT
void ApplicationCore::timerCallback()
{
    // Serialized with graph/chain mutation on the JUCE message thread.
    // No polling, object lifetime access, allocation or locks on audio RT.
    if(shutdownComplete_ || routingGraph_==nullptr || currentSampleRate_<=0.0 ||
       pluginChainPublicationBatchDepth_!=0 ||
       isOfflineRendering_.load(std::memory_order_acquire) ||
       projectStateRestoreSuspensionActive_.load(std::memory_order_acquire))
        return;

    const auto published=audioEngine_.getChainLatenciesRT();
    if(!published)return;
    std::size_t activeChains=0;
    bool changed=false;
    bool hostDryPrepared=true;
    for(const auto& [trackId,chain]:pluginChains_) {
        if(!chain)continue;
        ++activeChains;
        const int latency=HostedPluginIsolationCore::effectiveHostedLatencySamples(
            chain->totalLatencySamples());
        const auto it=published->find(trackId);
        if(it!=published->end() && it->second==latency)continue;
        changed=true;
#if defined(APEX_ENABLE_EXPERIMENTAL_HOST_DRY_PDC) && APEX_ENABLE_EXPERIMENTAL_HOST_DRY_PDC
        // A VST3 can change its latency without any insert/remove event.
        // Its slot-bypass dry ring AND chain-wide dry ring must follow the
        // newly reported latency, not the previous prepare() value. Reader
        // admission is drained by PluginChainCore on this control thread.
        if(!chain->refreshResearchHostDryPdcForChangedLatencyOnControlThread())
            hostDryPrepared=false;
#endif
    }
    if(!changed && activeChains==published->size()) {
        // RoutingGraph::publishSnapshotOnly() may republish a QuickSend
        // active/bypass/tap change without notifying graph listeners or
        // changing the graph version. A bounded control-thread refresh
        // keeps the prepared bank in step; identical routing does not
        // allocate or reset delay history (publishPrepared fast path).
        refreshExperimentalGraphPdcAfterPublication();
        return;
    }

    // Publish the changed map even if dry-ring preparation fails: the
    // revision gate rejects stale PDC rather than silently accepting it.
    publishPluginChainLatencies();
    audioEngine_.markMasterPdcDirty();
#if defined(APEX_ENABLE_EXPERIMENTAL_HOST_DRY_PDC) && APEX_ENABLE_EXPERIMENTAL_HOST_DRY_PDC
    if(!hostDryPrepared)
        audioEngine_.setExperimentalGraphPdcRenderEnabledForTests(false);
#endif
}
#endif

void ApplicationCore::queueVocalTuneBackgroundJob(std::function<void()> job)
{
    class VocalTuneLambdaJob final : public juce::ThreadPoolJob
    {
    public:
        explicit VocalTuneLambdaJob(std::function<void()> fn)
            : juce::ThreadPoolJob("VocalTuneJob")
            , fn_(std::move(fn))
        {
        }

        JobStatus runJob() override
        {
            if (fn_)
                fn_();
            return jobHasFinished;
        }

    private:
        std::function<void()> fn_;
    };

    vocalTuneThreadPool_.addJob(new VocalTuneLambdaJob(std::move(job)), true);
}

void ApplicationCore::releaseAllPluginChainsForShutdown()
{
    masterBus_.setPluginChain(nullptr);
    // Publish an empty chain-map snapshot first so the audio thread never
    // holds a snapshot that references the chains about to be released.
    audioEngine_.publishPluginChainsSnapshot(std::make_shared<AudioEngine::PluginChainSnapshotMap>());
    // The callback gate in shutdown() has already drained admitted callbacks.
    // Release the audio engine's retained block snapshot on this control thread
    // before clearing the final map owners, so chain destructors can hand off
    // bypass retirement and the final drain can reclaim it deterministically.
    audioEngine_.releasePluginChainsSnapshotForControlPlane();

    for (auto& [trackId, chain] : pluginChains_)
    {
        juce::ignoreUnused(trackId);
        if (chain)
        {
#if JUCE_IOS && JUCE_PLUGINHOST_AU
            chain->cancelPendingAudioUnits();
#endif
            chain->onChainChanged = nullptr;
            chain->closeAllEditors();
            chain->releaseResources();
        }
    }

    pluginChains_.clear();
    PluginChainCore::drainAllRetiredBypassCores();
}

void ApplicationCore::closeAllPluginEditors()
{
    jassert(juce::MessageManager::existsAndIsCurrentThread());

    for (auto& [trackId, chain] : pluginChains_)
    {
        juce::ignoreUnused(trackId);
        if (chain)
            chain->closeAllEditors();
    }
}

#if JUCE_WINDOWS
void ApplicationCore::keepSandboxEditorsAbove(juce::Component& workspace)
{
    jassert(juce::MessageManager::existsAndIsCurrentThread());
    for (auto& entry : pluginChains_)
        if (auto* chain = entry.second.get())
            for (int i = 0; i < chain->getNumSlots(); ++i)
                if (auto* slot = chain->getSlot(i); slot && slot->isSandboxed())
                    slot->keepSandboxEditorAbove(workspace);
}
#endif

void ApplicationCore::syncPluginChainSidechainBusConfig()
{
    lastSidechainError_.clear();
    std::unordered_map<TrackID, std::unordered_map<int, juce::Array<int>>> busesByTrack;

    // Resolve the plugin slot a sidechain connection targets: explicit
    // destinationPluginId first, then the first slot whose processor declares
    // an input bus beyond the destination bus index.
    auto resolveTargetSlot = [](PluginChainCore& chain, const RoutingConnection& conn) -> int
    {
        if (conn.destinationPluginId.isNotEmpty())
        {
            for (int slotIndex = 0; slotIndex < chain.getNumSlots(); ++slotIndex)
            {
                auto* slot = chain.getSlot(slotIndex);
                if (slot != nullptr && slot->getPluginInstanceId() == conn.destinationPluginId)
                    return slotIndex;
            }
        }

        for (int slotIndex = 0; slotIndex < chain.getNumSlots(); ++slotIndex)
        {
            auto* slot = chain.getSlot(slotIndex);
            auto* processor = slot != nullptr ? slot->getProcessor() : nullptr;
            if (processor != nullptr && processor->getBusCount(true) > conn.destinationBusIndex)
                return slotIndex;
        }

        // A sandbox slot has no parent processor by design.  If the route has
        // no stable destinationPluginId, still resolve it to a sandbox slot so
        // the unsupported operation is rejected explicitly instead of being
        // lost as an unresolvable sidechain target.
        for (int slotIndex = 0; slotIndex < chain.getNumSlots(); ++slotIndex)
            if (auto* slot = chain.getSlot(slotIndex); slot != nullptr && slot->isSandboxed())
                return slotIndex;

        return -1;
    };

    if (routingGraph_ != nullptr)
    {
        for (auto* conn : routingGraph_->getAllConnections())
        {
            if (conn == nullptr
                || conn->type != ConnectionType::Sidechain
                || !conn->active.load(std::memory_order_relaxed)
                || conn->bypassed.load(std::memory_order_relaxed))
            {
                continue;
            }

            auto* destNode = routingGraph_->getNode(conn->destNodeId);
            if (destNode == nullptr || destNode->trackId.isEmpty())
                continue;

            auto chainIt = pluginChains_.find(destNode->trackId);
            if (chainIt == pluginChains_.end() || !chainIt->second)
                continue;

            const int targetSlotIndex = resolveTargetSlot(*chainIt->second, *conn);
            if (targetSlotIndex < 0)
                continue;

            // The sidechain bus is an AUXILIARY input bus. A connection stored
            // with bus index 0 (older/legacy creations, project files) was
            // skipped by the `> 0` test below, so the plugin's auxiliary bus
            // was never enabled: the cable stayed visible while the sidechain
            // delivered nothing. Resolve it to the plugin's first available
            // auxiliary input bus instead of dropping the route.
            int busIndex = conn->destinationBusIndex;
            if (busIndex <= 0)
            {
                if (auto* targetSlot = chainIt->second->getSlot(targetSlotIndex))
                {
                    if (auto* targetProc = targetSlot->getProcessor())
                    {
                        for (int b = 1; b < targetProc->getBusCount(true); ++b)
                        {
                            if (auto* in = targetProc->getBus(true, b))
                            {
                                // Generic bus resolution: the sidechain is the
                                // first NON-MAIN input bus. Assuming index 1
                                // breaks plugins that order their buses
                                // differently.
                                if (! in->isMain()
                                    && (in->isEnabled() || ! in->getCurrentLayout().isDisabled()))
                                {
                                    busIndex = b;
                                    break;
                                }
                            }
                        }
                    }
                }
            }

            auto& busList = busesByTrack[destNode->trackId][targetSlotIndex];
            if (busIndex > 0 && !busList.contains(busIndex))
                busList.add(busIndex);
        }
    }

    // C1: live re-prepare calls setBusesLayout/prepareToPlay on loaded
    // plugins — the audio thread must never be inside those instances.
    // Pre-check whether any chain would actually re-prepare a slot; only
    // then suppress realtime processing and drain in-flight callbacks.
    static const std::unordered_map<int, juce::Array<int>> emptySidechainConfig;
    bool anyReprepareNeeded = false;
    for (auto& [trackId, chain] : pluginChains_)
    {
        if (!chain)
            continue;
        auto it = busesByTrack.find(trackId);
        const auto& newConfig = (it != busesByTrack.end()) ? it->second : emptySidechainConfig;
        if (chain->wouldSidechainBusConfigChange(newConfig))
        {
            anyReprepareNeeded = true;
            break;
        }
    }

    if (anyReprepareNeeded)
    {
        pluginReprepareSuspensionActive_.store(true, std::memory_order_release);
        if (!waitForRealtimeDeviceCallbacksToDrain(2000))
        {
            pluginReprepareSuspensionActive_.store(false, std::memory_order_release);
            juce::Logger::writeToLog("[SIDECHAIN] re-prepare SKIPPED: realtime callbacks did not drain "
                "within 2000 ms — deactivating sidechain routes whose bus config could not be committed.");
            rollbackUncommittedSidechainRoutes(resolveTargetSlot);
            return;
        }
    }

    for (auto& [trackId, chain] : pluginChains_)
    {
        if (!chain)
            continue;

        auto it = busesByTrack.find(trackId);
        if (it != busesByTrack.end())
        {
            juce::String sidechainError;
            if (! chain->setActiveSidechainBusConfig(it->second, sidechainError)
                && sidechainError.isNotEmpty())
            {
                if (lastSidechainError_.isNotEmpty())
                    lastSidechainError_ += " ";
                lastSidechainError_ += "Track '" + trackId + "': " + sidechainError;
                juce::Logger::writeToLog("[SIDECHAIN] " + lastSidechainError_);
            }
        }
        else
            chain->setActiveSidechainBusConfig({});
    }

    if (anyReprepareNeeded)
        pluginReprepareSuspensionActive_.store(false, std::memory_order_release);

    // C6-sidechain-transaction: the graph may only report a sidechain route
    // as ACTIVE when the plugin's auxiliary bus is actually committed and
    // enabled. Plugins can reject layouts (verifyActiveSidechainBuses prunes
    // them) or the drain can fail above; either way, any active connection
    // whose bus is not committed is rolled back to inactive and republished
    // so UI state and plugin bus state can never diverge.
    rollbackUncommittedSidechainRoutes(resolveTargetSlot);

    dumpSidechainDiagnostics("after bus-config sync");
}

int ApplicationCore::migrateLegacySidechainBusIndices(ProjectUpgradeReport* report)
{
    if (routingGraph_ == nullptr)
        return 0;

    int resolved = 0;
    int reactivated = 0;
    int pluginIdsFilled = 0;

    for (auto* conn : routingGraph_->getAllConnections())
    {
        if (conn == nullptr || conn->type != ConnectionType::Sidechain)
            continue;

        // Old builds silently DEACTIVATED sidechain routes whose bus could not
        // be committed (rollbackUncommittedSidechainRoutes), and that inactive
        // flag was saved into the project. On load the bus sync skips inactive
        // connections, so an old project showed the cable while EXT received
        // nothing. Reactivate them here — the whole point of the migration is
        // to make them work with the now-correct bus handling.
        if (! conn->active.load(std::memory_order_relaxed)
            && ! conn->bypassed.load(std::memory_order_relaxed))
        {
            conn->active.store(true, std::memory_order_relaxed);
            ++reactivated;
        }

        // Resolve the destination chain ONCE — needed for both the plugin
        // target and the auxiliary-bus index below.
        auto* destNode = routingGraph_->getNode(conn->destNodeId);
        const bool hasChain = destNode != nullptr && ! destNode->trackId.isEmpty();
        auto chainIt = hasChain ? pluginChains_.find(destNode->trackId) : pluginChains_.end();
        const bool chainOk = chainIt != pluginChains_.end() && chainIt->second;

        // Legacy builds saved the sidechain's plugin target EMPTY
        // (scPluginId=""), which breaks the UI cable identification and
        // degrades the slot resolution to a fallback. Fill it from the same
        // scan that resolves the bus: the first slot exposing a non-main
        // input bus.
        if (conn->destinationPluginId.isEmpty() && chainOk)
        {
            for (int slotIndex = 0; slotIndex < chainIt->second->getNumSlots(); ++slotIndex)
            {
                auto* slot = chainIt->second->getSlot(slotIndex);
                auto* proc = slot != nullptr ? slot->getProcessor() : nullptr;
                if (proc == nullptr)
                    continue;

                bool hasNonMainInputBus = false;
                for (int b = 1; b < proc->getBusCount(true); ++b)
                {
                    if (auto* in = proc->getBus(true, b))
                    {
                        if (! in->isMain())
                        {
                            hasNonMainInputBus = true;
                            break;
                        }
                    }
                }

                if (hasNonMainInputBus)
                {
                    conn->destinationPluginId = slot->getPluginInstanceId();
                    ++pluginIdsFilled;
                    break;
                }
            }
        }

        // Already on an auxiliary bus: nothing more to resolve (idempotent).
        if (conn->destinationBusIndex > 0 || ! chainOk)
            continue;

        // Generic resolution: the sidechain is the first input bus that is not
        // the plugin's main one.
        int busIndex = 0;
        for (int slotIndex = 0; slotIndex < chainIt->second->getNumSlots() && busIndex == 0; ++slotIndex)
        {
            auto* slot = chainIt->second->getSlot(slotIndex);
            auto* proc = slot != nullptr ? slot->getProcessor() : nullptr;
            if (proc == nullptr)
                continue;

            for (int b = 1; b < proc->getBusCount(true); ++b)
            {
                if (auto* in = proc->getBus(true, b))
                {
                    if (! in->isMain())
                    {
                        busIndex = b;
                        break;
                    }
                }
            }
        }

        if (busIndex > 0)
        {
            conn->destinationBusIndex = busIndex;
            ++resolved;
        }
    }

    // NOTE: an active Send between the same node pair as a sidechain edge is
    // NOT a legacy defect — it is the standard reverb-send + sidechain-duck
    // setup (vocal sent to the reverb track, vocal sidechained into the
    // compressor on that track to duck it). An earlier revision of this
    // migration muted those routes; that broke legitimate projects and has
    // been removed. Duplicate Sends are legitimate user data and are left
    // untouched.

    if (report != nullptr)
    {
        report->add("Sidechain routes reactivated", reactivated);
        report->add("Sidechain bus indices resolved", resolved);
        report->add("Sidechain plugin targets restored", pluginIdsFilled);
    }

    if (resolved > 0 || reactivated > 0 || pluginIdsFilled > 0)
    {
        juce::Logger::writeToLog("[MIGRATION] v8->v9: " + juce::String(resolved)
            + " sidechain connection(s) resolved to their auxiliary bus, "
            + juce::String(reactivated) + " reactivated, "
            + juce::String(pluginIdsFilled) + " plugin target(s) filled.");

        // The audio engine consumes an IMMUTABLE published snapshot of the
        // routing graph (AudioEngine.h: "check for sidechain input using
        // snapshot edges (no RoutingGraph access)") and only adopts a new
        // generation when the graph notifies a change. Reactivating a
        // connection here bypasses the graph's own mutation API, so without
        // this notification the engine keeps seeing the route as INACTIVE:
        // the cable is visible and the bus is committed, yet the sidechain
        // buffer is never filled — the "EXT does not recognise the sidechain"
        // symptom on migrated projects. Notify whenever anything changed.
        routingGraph_->notifyGraphChanged();

        // Publish the resolved routes so the engine and the bus config agree
        // immediately (and the migrated project saves the clean format).
        syncPluginChainSidechainBusConfig();
    }

    dumpSidechainDiagnostics("after migration + sync");

    return resolved;
}

void ApplicationCore::dumpSidechainDiagnostics(const juce::String& context)
{
    juce::StringArray lines;
    lines.add("=== SIDECHAIN DIAGNOSTIC: " + context + " ===");

    if (routingGraph_ == nullptr)
    {
        lines.add("routingGraph: NULL");
    }
    else
    {
        int sidechainCount = 0;

        for (auto* conn : routingGraph_->getAllConnections())
        {
            if (conn == nullptr || conn->type != ConnectionType::Sidechain)
                continue;

            ++sidechainCount;
            lines.add("conn " + conn->sourceNodeId + " -> " + conn->destNodeId
                + " active=" + juce::String(conn->active.load(std::memory_order_relaxed) ? 1 : 0)
                + " bypassed=" + juce::String(conn->bypassed.load(std::memory_order_relaxed) ? 1 : 0)
                + " busIndex=" + juce::String(conn->destinationBusIndex)
                + " pluginId=\"" + conn->destinationPluginId + "\"");

            // Duplicate routes between the same pair (legacy Send cables).
            for (auto* other : routingGraph_->getAllConnections())
            {
                if (other == nullptr || other == conn)
                    continue;
                if (other->type == ConnectionType::Sidechain
                    || other->type == ConnectionType::FolderSum)
                    continue;
                if (other->sourceNodeId != conn->sourceNodeId
                    || other->destNodeId != conn->destNodeId)
                    continue;

                lines.add("   duplicate route " + other->id
                    + " type=" + juce::String((int) other->type)
                    + " active=" + juce::String(other->active.load(std::memory_order_relaxed) ? 1 : 0));
            }

            auto* destNode = routingGraph_->getNode(conn->destNodeId);
            if (destNode == nullptr)
            {
                lines.add("   destNode: NOT FOUND");
                continue;
            }

            lines.add("   destTrack=" + destNode->trackId);

            const auto chainIt = pluginChains_.find(destNode->trackId);
            if (chainIt == pluginChains_.end() || ! chainIt->second)
            {
                lines.add("   chain: NOT FOUND");
                continue;
            }

            const int numSlots = chainIt->second->getNumSlots();
            lines.add("   chain slots=" + juce::String(numSlots));

            for (int slotIndex = 0; slotIndex < numSlots; ++slotIndex)
            {
                auto* slot = chainIt->second->getSlot(slotIndex);
                auto* proc = slot != nullptr ? slot->getProcessor() : nullptr;
                if (proc == nullptr)
                {
                    lines.add("     slot " + juce::String(slotIndex) + ": no processor");
                    continue;
                }

                juce::String busInfo;
                for (int b = 0; b < proc->getBusCount(true); ++b)
                {
                    auto* in = proc->getBus(true, b);
                    if (in == nullptr)
                    {
                        busInfo += " [" + juce::String(b) + " null]";
                        continue;
                    }

                    busInfo += " [" + juce::String(b)
                        + (in->isMain() ? " main" : " aux")
                        + " ch=" + juce::String(in->getNumberOfChannels())
                        + " en=" + juce::String(in->isEnabled() ? 1 : 0) + "]";
                }

                const bool auxActive = conn->destinationBusIndex > 0
                    && chainIt->second->isAuxInputBusActive(slotIndex, conn->destinationBusIndex);

                lines.add("     slot " + juce::String(slotIndex)
                    + " '" + proc->getName() + "'"
                    + " auxActive=" + juce::String(auxActive ? 1 : 0)
                    + " inBuses:" + (busInfo.isEmpty() ? juce::String(" none") : busInfo));
            }
        }

        lines.add("total sidechain connections: " + juce::String(sidechainCount));
    }

    for (const auto& line : lines)
    {
        juce::Logger::writeToLog(line);
        PluginScanAuditLogCore::appendLine("sidechain_diagnostic.log", line);
    }
}

void ApplicationCore::rollbackUncommittedSidechainRoutes(
    const std::function<int(PluginChainCore&, const RoutingConnection&)>& resolveTargetSlot)
{
    if (routingGraph_ == nullptr)
        return;

    bool anyRolledBack = false;
    juce::StringArray rolledBackRoutes;

    for (auto* conn : routingGraph_->getAllConnections())
    {
        if (conn == nullptr
            || conn->type != ConnectionType::Sidechain
            || !conn->active.load(std::memory_order_relaxed)
            || conn->bypassed.load(std::memory_order_relaxed))
        {
            continue;
        }

        auto* destNode = routingGraph_->getNode(conn->destNodeId);
        if (destNode == nullptr || destNode->trackId.isEmpty())
            continue;

        auto chainIt = pluginChains_.find(destNode->trackId);
        if (chainIt == pluginChains_.end() || !chainIt->second)
            continue;

        const int slotIndex = resolveTargetSlot(*chainIt->second, *conn);
        if (slotIndex < 0)
            continue;

        if (chainIt->second->isAuxInputBusActive(slotIndex, conn->destinationBusIndex))
            continue;   // committed — route stays active

        conn->active.store(false, std::memory_order_relaxed);
        anyRolledBack = true;
        rolledBackRoutes.add(conn->sourceNodeId + " -> " + conn->destNodeId);
        juce::Logger::writeToLog("[SIDECHAIN] route deactivated (bus not committed): "
            + conn->sourceNodeId + " -> " + conn->destNodeId
            + " slot=" + juce::String(slotIndex)
            + " bus=" + juce::String(conn->destinationBusIndex));
    }

    if (anyRolledBack)
    {
        // Republish so the audio thread and Bubblegum UI observe the
        // rolled-back state in the same generation.
        routingGraph_->notifyGraphChanged();
    }
}

void ApplicationCore::setGamepadEnabled(bool enabled)
{
    if (gamepadManager_ && gamepadMapper_)
    {
        gamepadManager_->setEnabled(enabled);
        gamepadMapper_->setEnabled(enabled);

        if (enabled)
        {
            DBG("==============================================");
            DBG("GAMEPAD SUPPORT: ENABLED");
            DBG("==============================================");
            DBG("Supported controllers:");
            DBG("- Legion Go controllers");
            DBG("- Xbox controllers");
            DBG("- Any XInput-compatible gamepad");
            DBG("");
            DBG("Default mapping:");
            DBG("  A = Play");
            DBG("  B = Stop");
            DBG("  Y = Record");
            DBG("  X = Toggle Loop");
            DBG("  LB/RB = Previous/Next Track");
            DBG("  D-Pad = Scroll");
            DBG("  Start = Open Mixer");
            DBG("  Back = Open Settings");
            DBG("  Left Stick = Scroll");
            DBG("  Right Stick X = Pan");
            DBG("  Triggers = Volume Control");
            DBG("==============================================");
        }
        else
        {
            DBG("GamepadMapper: Gamepad support disabled");
        }
    }
}

bool ApplicationCore::isGamepadEnabled() const
{
    return gamepadManager_ && gamepadManager_->isEnabled();
}

void ApplicationCore::checkAndShowRecoveryPromptIfNeeded(juce::Component* parent)
{
    jassert(juce::MessageManager::getInstance()->isThisTheMessageThread());

    // Do not silently blacklist a plugin. Only a leftover plugin LOAD marker
    // is eligible; it identifies a suspect, not proven fault or a DSP crash.
    const auto suspect = PluginLoadRecoveryCore::getStartupSuspect();
    if (suspect.valid && !pluginRecoveryPromptShown_)
    {
        pluginRecoveryPromptShown_ = true;
        juce::WeakReference<ApplicationCore> weakSelf(this);
        auto options = juce::MessageBoxOptions()
            .withIconType(juce::MessageBoxIconType::WarningIcon)
            .withTitle("APEX Plugin Recovery")
            .withMessage(
                "The previous session stopped while initializing a plugin.\n\n"
                "Possible plugin: " + suspect.name
                + "\nFormat: " + suspect.format
                + "\nStage: " + suspect.stage
                + "\n\nAPEX cannot prove this plugin caused the crash. "
                  "Open in Safe Mode to skip loading this component once "
                  "while preserving its saved settings and automation. "
                  "All other plugins will still be loaded normally.")
            .withButton("Open in Safe Mode")
            .withButton("Open Normally");
        if (parent != nullptr)
            options = options.withAssociatedComponent(parent);

        juce::AlertWindow::showAsync(options, [weakSelf, suspect](int result)
        {
            if (auto* app = weakSelf.get())
            {
                if (result == 1)
                    app->pendingSafePluginRestore_ = suspect;

                // An acknowledged marker must not repeatedly prompt on
                // subsequent launches. The startup evidence stays cached.
                PluginLoadRecoveryCore::getMarkerFile().deleteFile();
                app->showAutosaveRecoveryPromptIfNeeded();
            }
        });
        return;
    }

    showAutosaveRecoveryPromptIfNeeded();
}

void ApplicationCore::showAutosaveRecoveryPromptIfNeeded()
{
    jassert(juce::MessageManager::getInstance()->isThisTheMessageThread());

    if (!crashRecovery_ || !crashRecovery_->hasCrashedPreviousSession())
        return;

    auto info = crashRecovery_->findRecoveryInfo();
    if (!info.available)
        return;

    // Capture references for callbacks
    auto* pm   = projectManager_.get();
    auto* rec  = crashRecovery_.get();

    recoveryDialogWindow_ = CrashRecoveryDialogComponent::showAsync(
        info,
        /* onRecoverAutosave */
        [this, pm](const juce::File& autosaveFile)
        {
            if (openRecoveryDocument) { openRecoveryDocument(autosaveFile, true); return; }
            if (pm && pm->loadFromFile(autosaveFile))
            {
                adoptRecoveredProject(autosaveFile);
                juce::Logger::writeToLog("[Autosave] Recovered from autosave: "
                                         + autosaveFile.getFullPathName());
            }
            else if (pm)
            {
                juce::Logger::writeToLog("[Autosave] Recovery load failed: "
                    + pm->getLastLoadError());
            }
        },
        /* onOpenOriginal */
        [this, pm](const juce::File& origFile)
        {
            if (openRecoveryDocument) { openRecoveryDocument(origFile, false); return; }
            if (pm && origFile.existsAsFile())
                if (!pm->loadFromFile(origFile))
                    juce::Logger::writeToLog("[Autosave] Failed to open original project: "
                        + pm->getLastLoadError());
        },
        /* onDiscard */
        [info, rec]()
        {
            rec->discardRecovery(info);
        }
    );
}

void ApplicationCore::trackAdded(Track* track)
{
    if (!routingGraph_ || !track) return;

    track->addListener(this);

    // Prepare the new track's input trim/meter cores with the CURRENT engine
    // configuration. prepareTrackInputProcessors() only runs inside
    // prepareToPlay(), so any track added mid-session would otherwise keep
    // InputMeterCore's default peakDecayPerSample_ = 1.0 (NO decay) and the
    // VU needle would peg at maximum on the first signal and never fall —
    // the "frozen needle in large projects" bug, only fixed by app restart.
    // This also covers tracks restored while the device is already running.
    {
        const double sr = (currentSampleRate_ > 0.0) ? currentSampleRate_ : 44100.0;
        const int    bs = (currentBlockSize_  > 0)   ? currentBlockSize_  : 512;
        TrackInputProcessorCore::prepareTrack(*track, sr, bs);
    }

    // The master track is not a routing source — it's the final output processor.
    // Do not add a routing node for it; its plugins/fader are applied in MasterBusEngine.
    if (track->isMaster()) return;

    if (trackManager_ != nullptr && trackManager_->isRestoringState())
    {
        // The authoritative graph and plugin chains are restored in later
        // project stages. Avoid publishing two temporary graph generations and
        // a growing chain-map snapshot for every loaded track.
        return;
    }

    // Map TrackRole to RoutingNodeType
    RoutingNodeType nodeType = RoutingNodeType::Track;
    switch (track->getRole())
    {
        case TrackRole::Aux:
        case TrackRole::Bus:        nodeType = RoutingNodeType::Bus;       break;
        case TrackRole::FolderBus:  nodeType = RoutingNodeType::FolderBus; break;
        default:                    nodeType = RoutingNodeType::Track;     break;
    }

    auto* node = routingGraph_->addNode(track->getName(), nodeType, track->getID());

    // Master routing: RoutingGraph::addNode() already established a Direct→master
    // edge for Track/Bus nodes. That single edge is the sole source of truth for
    // "this track's output goes to master" and is managed exclusively by
    // MasterRouteStateCore. Do NOT create a parallel Send→master edge here —
    // that caused a double summation and a route that Bubblegum could not
    // see or delete (master-leak bug).
    juce::ignoreUnused(node);
    track->setPluginChain(getPluginChain(track->getID()));
    syncPluginChainSidechainBusConfig();
    rebuildFolderBusSnapshot();

    if (trackManager_ == nullptr || !trackManager_->isTopologyMutationActive())
    {
        markProjectDirty("track_added");
    }
}

void ApplicationCore::faderRangeChanged()
{
    auto clampTrackVolume = [this](Track* track)
    {
        if (!track)
            return;

        const float db = FaderRangeCore::gainToDb(track->getVolume());
        const float clampedDb = faderRangeCore_.clampDb(db);
        const float clampedGain = faderRangeCore_.dbToGain(clampedDb);

        if (std::abs(clampedGain - track->getVolume()) > 0.0001f)
            track->setVolume(clampedGain);
    };

    if (trackManager_)
    {
        for (int i = 0; i < trackManager_->getNumTracks(); ++i)
            clampTrackVolume(trackManager_->getTrack(i));

        if (trackManager_->hasMasterTrack())
            clampTrackVolume(trackManager_->getMasterTrack());
    }
}

void ApplicationCore::trackRemoved(const TrackID& trackID)
{
    TrackFreezeEdits::touch(trackID);
    if (!routingGraph_) return;

    if (trackManager_ != nullptr && trackManager_->isRestoringState())
        return;

    if (trackManager_)
        if (auto* track = trackManager_->getTrack(trackID))
            track->removeListener(this);

    if (auto* node = routingGraph_->getNodeByTrackId(trackID))
        routingGraph_->removeNode(node->id);
    syncPluginChainSidechainBusConfig();
    rebuildFolderBusSnapshot();

    if (trackManager_ == nullptr || !trackManager_->isTopologyMutationActive())
    {
        markProjectDirty("track_removed");
    }
}

void ApplicationCore::connectionAdded(RoutingConnection* conn)
{
    juce::ignoreUnused(conn);
    syncPluginChainSidechainBusConfig();
}

void ApplicationCore::connectionRemoved(const RouteID& connId)
{
    juce::ignoreUnused(connId);
    syncPluginChainSidechainBusConfig();
}

void ApplicationCore::graphChanged()
{
    syncPluginChainSidechainBusConfig();
#if defined(APEX_ENABLE_EXPERIMENTAL_GRAPH_PDC_PREFLIGHT) && APEX_ENABLE_EXPERIMENTAL_GRAPH_PDC_PREFLIGHT
    // QuickSend, AutoSend, pre-fader and bus topology changes can preserve
    // the plugin-latency map. In that case publishPluginChainLatencies()
    // is NOT called, so a routing-only edit must stage its own coherent
    // graph-PDC bank. The helper enforces JUCE message-thread ownership.
    refreshExperimentalGraphPdcAfterPublication();
#endif
}

void ApplicationCore::transportStateChanged()
{
    const bool recordingStateNow = recordingEngine_.isRecording();
    const bool recordingStateChanged = recordingStateNow != wasRecordingLastTick_;

    // Detect recording start so autosave stays gated until RecordingEngine
    // signals that clip/file finalization is actually complete.
    if (autosaveManager_ && recordingStateChanged)
    {
        wasRecordingLastTick_ = recordingStateNow;
        if (wasRecordingLastTick_)
        {
            autosaveManager_->onRecordingStarted();
            // Also mark dirty so the post-record autosave will fire
            markProjectDirty("recording_started");
        }
    }

    if (recordingStateChanged && transport_ != nullptr && transport_->isRecording())
    {
        diagInputCallbackCount_.store(0, std::memory_order_relaxed);
        diagInputSamplesExpected_.store(0, std::memory_order_relaxed);
        diagInputSamplesPreserved_.store(0, std::memory_order_relaxed);
        diagInputChannelsSeen_.store(0, std::memory_order_relaxed);
        diagInputShortBlockCount_.store(0, std::memory_order_relaxed);
        diagInputZeroBlockCount_.store(0, std::memory_order_relaxed);
        diagLastInputLogMs_.store(juce::Time::getMillisecondCounter(), std::memory_order_relaxed);
    }

    if (recordingStateChanged && transport_ != nullptr && !transport_->isRecording())
    {
        const auto recDiag = recordingEngine_.getDiagnosticsSnapshot();
        juce::String summary = "[APEX-DIAG-SUMMARY] dur="
            + juce::String(currentSampleRate_ > 0.0 ? (double) recDiag.recSamplesOffered / currentSampleRate_ : 0.0, 3)
            + "s cb=" + juce::String(diagInputCallbackCount_.load(std::memory_order_relaxed))
            + " | IN expect=" + juce::String(diagInputSamplesExpected_.load(std::memory_order_relaxed))
            + " preserved=" + juce::String(diagInputSamplesPreserved_.load(std::memory_order_relaxed))
            + " short=" + juce::String(diagInputShortBlockCount_.load(std::memory_order_relaxed))
            + " zeroIn=" + juce::String(diagInputZeroBlockCount_.load(std::memory_order_relaxed))
            + " | REC offered=" + juce::String(recDiag.recSamplesOffered)
            + " shortVsCb=" + juce::String(recDiag.recShortVsCb)
            + " zeroOffered=" + juce::String(recDiag.recZeroOffered);

        for (const auto& trackDiag : recDiag.tracks)
        {
            summary << " | track=" << trackDiag.trackId
                    << " WR attempt=" << trackDiag.writer.pushAttempts
                    << " acc=" << trackDiag.writer.pushAccepted
                    << " rej=" << trackDiag.writer.pushRejected
                    << " sAcc=" << trackDiag.writer.pushSamplesAccepted
                    << " sRej=" << trackDiag.writer.pushSamplesRejected
                    << " | DUP dupInBlk=" << trackDiag.dupInputBlocks;
        }

        juce::Logger::writeToLog(summary);
    }
}

void ApplicationCore::trackPropertyChanged(Track* track)
{
    if (!trackManager_ || track == nullptr)
        return;

    rebuildFolderBusSnapshot();

    // TrackManager emits property notifications while a topology operation
    // reindexes or dissolves several tracks.  The enclosing user operation
    // owns the single dirty/Undo boundary; these internal notifications must
    // not turn one delete into one dirty event per shifted track.
    if (trackManager_->isTopologyMutationActive())
        return;

    // Mark project dirty (track rename, recolor, mute, solo, arm, etc.)
    markProjectDirty("track_property");
}

void ApplicationCore::prepareToPlay(double sampleRate, int samplesPerBlock)
{
    currentSampleRate_ = sampleRate;
    currentBlockSize_ = samplesPerBlock;

    const int safeBlockSize = juce::jmax(1, samplesPerBlock);
    const int safeInputChannels = juce::jmax(
        2, hardwareInputChannelCount_.load(std::memory_order_acquire));
    preservedHardwareInput_.setSize(safeInputChannels, juce::jmax(safeBlockSize, 8192), false, false, true);

    syncPluginChainSidechainBusConfig();
    prepareRenderGraph(sampleRate, samplesPerBlock);

    DBG("ApplicationCore::prepareToPlay() - Sample rate: " + juce::String(sampleRate) 
        + ", Block size: " + juce::String(samplesPerBlock));
}

void ApplicationCore::prepareRenderGraph(double sampleRate, int samplesPerBlock)
{
    // Guard: can be called between shutdown() (which resets routingGraph_) and
    // a racing ASIO prepareToPlay callback.
    if (!routingGraph_) return;

    if (trackManager_)
    {
        auto* masterTrack = trackManager_->createMasterTrack();
        masterBus_.bindMasterTrack(masterTrack);
        masterBus_.setPluginChain(getPluginChain(masterTrack->getID()));
    }

    midiPlayback_.prepare(sampleRate, samplesPerBlock);
    midiPlayback_.setTempo(transport_->getTempo());
    midiPlayback_.setSubsystems(clipManager_.get(), trackManager_.get());
    midiInput_.prepare(sampleRate, samplesPerBlock);
    clipRegionPluginCore_.prepare(sampleRate, samplesPerBlock);
    audioEngine_.prepare(sampleRate, samplesPerBlock);
    recordingEngine_.prepare(sampleRate, samplesPerBlock);
    liveInputMonitor_.prepare(sampleRate, samplesPerBlock);
    clickEngine_.prepare(sampleRate, samplesPerBlock);

    if (trackManager_)
    {
        for (int i = 0; i < trackManager_->getNumTracks(); ++i)
        {
            if (auto* track = trackManager_->getTrack(i))
            {
                track->getInputTrim().prepare(sampleRate, samplesPerBlock);
                track->getInputMeter().prepare(sampleRate);
                track->getInputFxChain().prepare(sampleRate, samplesPerBlock);
            }
        }
    }
    for (auto& [id, chain] : pluginChains_)
        if (chain) chain->prepare(sampleRate, samplesPerBlock);
    publishPluginChainLatencies();
    masterBus_.prepare(sampleRate, samplesPerBlock);
    controlRoom_.prepare(sampleRate, samplesPerBlock);
}

void ApplicationCore::releaseResources()
{
    audioEngine_.releaseResources();
    // Device playback has stopped: complete the JUCE processor lifecycle for
    // every track/bus/master chain before any later prepareToPlay(). A plugin
    // that has processed audio may retain resources which are invalid across a
    // block-size/device lifetime transition.
    for (auto& [id, chain] : pluginChains_)
        if (chain) chain->releaseResources();
    clipRegionPluginCore_.releaseResources();
    liveInputMonitor_.releaseResources();
    clickEngine_.releaseResources();
    masterBus_.releaseResources();
    controlRoom_.releaseResources();
    DBG("ApplicationCore::releaseResources()");
}

bool ApplicationCore::beginRealtimeDeviceCallback() noexcept
{
    activeDeviceCallbacks_.fetch_add(1, std::memory_order_acq_rel);
    if (! OfflineRenderBarrierCore::shouldProcessRealtimePath(
            isOfflineRendering_.load(std::memory_order_acquire),
            projectStateRestoreSuspensionActive_.load(std::memory_order_acquire)))
    {
        activeDeviceCallbacks_.fetch_sub(1, std::memory_order_acq_rel);
        return false;
    }

    return true;
}

void ApplicationCore::endRealtimeDeviceCallback() noexcept
{
    activeDeviceCallbacks_.fetch_sub(1, std::memory_order_acq_rel);
}

bool ApplicationCore::waitForRealtimeDeviceCallbacksToDrain(uint32_t timeoutMs) const noexcept
{
    const auto waitStart = juce::Time::getMillisecondCounter();
    while (! OfflineRenderBarrierCore::callbacksDrained(
        activeDeviceCallbacks_.load(std::memory_order_acquire)))
    {
        if (juce::Time::getMillisecondCounter() - waitStart >= timeoutMs)
            return false;

        juce::Thread::yield();
    }

    return true;
}

bool ApplicationCore::beginProjectStateRestore(uint32_t timeoutMs) noexcept
{
    jassert(juce::MessageManager::getInstance()->isThisTheMessageThread());

    // Export has a separate owner and recording finalization can retain track
    // and clip references after transport stop. Reject both before mutation.
    if (isOfflineRendering_.load(std::memory_order_acquire)
        || recordingEngine_.isRecording())
        return false;

    const bool wasAlreadySuspended =
        projectStateRestoreSuspensionActive_.exchange(true, std::memory_order_acq_rel);

    if (!waitForRealtimeDeviceCallbacksToDrain(timeoutMs))
    {
        // Preserve an existing failure latch. If this call established the
        // gate, undo it because no destructive mutation has started.
        if (!wasAlreadySuspended)
            projectStateRestoreSuspensionActive_.store(false, std::memory_order_release);
        return false;
    }

    if (transport_)
        transport_->stop();
    audioEngine_.clearLiveInputBuffer();

    // Native editor components retain raw references to the processor. Close
    // them while the audio callback is suspended, BEFORE resetting clip FX.
    try
    {
        if (beforeClipFxProjectReset_)
            beforeClipFxProjectReset_();
    }
    catch (...)
    {
        if (!wasAlreadySuspended)
            projectStateRestoreSuspensionActive_.store(false, std::memory_order_release);
        return false;
    }
    return true;
}

void ApplicationCore::endProjectStateRestore(bool restoreSucceeded) noexcept
{
    audioEngine_.freezes().clear();
    jassert(juce::MessageManager::getInstance()->isThisTheMessageThread());
    if (restoreSucceeded)
    {
        // C2-device-lifecycle: re-prepare the engine while realtime callbacks
        // are STILL suspended (the gate flag is cleared below) so the restored
        // topology's per-node routing buffers and PDC lines are sized on the
        // message thread. The first audio callback after a project load must
        // never allocate inside syncNodeBuffers() — with a 2048 device block
        // the previous behavior allocated every node buffer on the audio
        // thread, stalling the callback and cracking.
        if (currentSampleRate_ > 0.0 && currentBlockSize_ > 0)
            audioEngine_.prepare(currentSampleRate_, currentBlockSize_);
       #if APEX_DSP_OPTIMIZED
        // A restored strip can reuse an ID that was audible in the previous song.
        audioEngine_.beginIndependentMutePass();
       #endif
        projectStateRestoreSuspensionActive_.store(false, std::memory_order_release);
    }
}

// The segmented proof path must not be activated by a QA flag or an
// unrelated release configuration. This assertion forces an explicit
// production callback integration review before the gate can be changed.
static_assert(!PlaylistCallbackSafetyCore::productionEnabled,
              "Playlist segmented device callback has not been qualified");

bool ApplicationCore::getNextAudioBlock(const juce::AudioSourceChannelInfo& bufferToFill,
                                        const juce::AudioBuffer<float>* hardwareInputBuffer,
                                        int hardwareInputNumSamples,
                                        int validInputChannels)
{

    using ShadowPolicy = PlaylistCallbackSafetyCore;
    const bool stageAudit = callbackStageTimingArmed_.load(std::memory_order_relaxed);
    ShadowPolicy::ShadowObservation shadow;
    const auto recordShadow = [&]() noexcept
    {
        if (!stageAudit) return;
        switch (shadow.result())
        {
            case ShadowPolicy::ShadowResult::OuterBlocked:
                shadowOuterBlocked_.fetch_add(1, std::memory_order_relaxed); break;
            case ShadowPolicy::ShadowResult::KnownLegacy:
                shadowKnownLegacy_.fetch_add(1, std::memory_order_relaxed); break;
            case ShadowPolicy::ShadowResult::Incomplete:
                shadowIncomplete_.fetch_add(1, std::memory_order_relaxed); break;
            case ShadowPolicy::ShadowResult::Candidate:
                shadowCandidate_.fetch_add(1, std::memory_order_relaxed); break;
        }
    };

    // This is the first shared-engine decision in the device path. Callbacks
    // already in flight are counted; callbacks entering after the flag publish
    // return without touching engine, monitor, or recorder state.
    if (! OfflineRenderBarrierCore::shouldProcessRealtimePath(
            isOfflineRendering_.load(std::memory_order_acquire),
            projectStateRestoreSuspensionActive_.load(std::memory_order_acquire)))
    {
        if (stageAudit) { shadow.observe(ShadowPolicy::Realtime, false); recordShadow(); }
        bufferToFill.clearActiveBufferRegion();
        return false;
    }
    if (stageAudit) shadow.observe(ShadowPolicy::Realtime, true);

    // One immutable PPQ map for ALL tracks, sends, buses and master inserts
    // within this complete device callback. Nested chain/plugin snapshots
    // inherit it. A GUI macro batch cannot split track A vs. track B DSP.
    const apex::automation::AutomationLaneStore::ScopedRtPin callbackPpqPin(
        apex::automation::AutomationLaneStore::getInstance());

    // Keep active take writers alive through both the raw-input capture and
    // the post-fader tap inside AudioEngine. The scope also writes a silent
    // block for printed takes when routing/plugin processing is unavailable.
    RecordingEngine::AudioCallbackScope recordingCallbackScope(
        recordingEngine_, bufferToFill.numSamples);

    setHardwareInputChannelCount(validInputChannels);

    // PROFESSIONAL SIGNAL FLOW:
    //
    // 0a. Receive the true hardware input snapshot captured from the device callback.
    // 0b. Live input monitor mix is built from the hardware input.
    // 0c. Recording capture reads the same hardware input.
    // 1. AudioEngine clears the buffer then renders playback mix.
    // 2. Live monitor mix is summed into playback output.
    // 3. MasterBusEngine applies master inserts/fader/meter/render tap.
    // 4. ControlRoomEngine applies monitor-only processing.
    //
    // Render/export reads from step 3’s RenderSourceEngine.
    // Monitor processing in step 4 does NOT affect exported files.

    pluginPlayheadInfoCore_.flushPendingTransportControlRequests();

    // ── Callback stage timing (armed only by APEX_CALLBACK_AUDIT=1) ──────
    // When disarmed this costs one relaxed atomic load per callback.
    if (stageAudit)
        callbackStageTelemetry_.stageTicks.fill (0);
    int64_t stagePrevTicks = stageAudit ? juce::Time::getHighResolutionTicks() : 0;
    const auto markStage = [&] (size_t stage) noexcept
    {
        if (! stageAudit) return;
        const int64_t now = juce::Time::getHighResolutionTicks();
        callbackStageTelemetry_.stageTicks[stage] += now - stagePrevTicks;
        stagePrevTicks = now;
    };

#if APEX_APP_DIAG_LOGS
    static int callbackBlockTraceRemaining = 20;
    if (callbackBlockTraceRemaining > 0)
    {
        --callbackBlockTraceRemaining;
        juce::Logger::writeToLog("[APEX-DIAG-CB] numSamples=" + juce::String(bufferToFill.numSamples)
            + " startSample=" + juce::String(bufferToFill.startSample)
            + " callbackChannels=" + juce::String(bufferToFill.buffer != nullptr ? bufferToFill.buffer->getNumChannels() : 0)
            + " hwInCount=" + juce::String(hardwareInputChannelCount_.load(std::memory_order_acquire)));
    }
#endif

    int inputChannels = 0;
    int preservedChannels = 0;
    int preservedSamples = 0;
    bool hasFreshHardwareInput = false;
    const int hardwareInputChannelCount = juce::jmax(0, validInputChannels);

    if (hardwareInputBuffer != nullptr && hardwareInputChannelCount > 0)
    {
        inputChannels = juce::jmin(hardwareInputChannelCount,
                                   hardwareInputBuffer->getNumChannels());
        preservedChannels = juce::jmin(inputChannels, preservedHardwareInput_.getNumChannels());
        preservedSamples = juce::jmin(bufferToFill.numSamples,
                                      hardwareInputNumSamples,
                                      preservedHardwareInput_.getNumSamples());
        if (preservedChannels > 0
            && preservedSamples == bufferToFill.numSamples)
        {
            for (int ch = 0; ch < preservedChannels; ++ch)
                preservedHardwareInput_.copyFrom(ch, 0, *hardwareInputBuffer, ch, 0, preservedSamples);

            RecordingInputValidityCore::clearInvalidTailChannels(
                preservedHardwareInput_, preservedChannels, 0, preservedSamples);
            hasFreshHardwareInput = true;
        }
    }

    diagInputCallbackCount_.fetch_add(1, std::memory_order_relaxed);
    diagInputChannelsSeen_.store(inputChannels, std::memory_order_relaxed);
    diagInputSamplesExpected_.fetch_add(bufferToFill.numSamples, std::memory_order_relaxed);
    diagInputSamplesPreserved_.fetch_add(preservedSamples, std::memory_order_relaxed);
    if (preservedSamples < bufferToFill.numSamples)
        diagInputShortBlockCount_.fetch_add(1, std::memory_order_relaxed);
    if (preservedChannels == 0 || preservedSamples == 0)
        diagInputZeroBlockCount_.fetch_add(1, std::memory_order_relaxed);

    markStage (CallbackStageInput);

    constexpr bool offlineRendering = false;
    const bool routingGraphAvailable =
        routingGraph_ != nullptr && routingGraph_->getMasterNode() != nullptr;

    if (hasFreshHardwareInput)
        audioEngine_.setLiveInputBuffer(
            &preservedHardwareInput_, preservedSamples, preservedChannels);
    else
        audioEngine_.clearLiveInputBuffer();

    if (RecordingCallbackPolicyCore::shouldFeedRecorder(
            recordingCallbackScope.shouldCapture(), offlineRendering, routingGraphAvailable))
    {
        const int recordedSamples = juce::jmin(
            bufferToFill.numSamples, preservedHardwareInput_.getNumSamples());

        // TAPE-MACHINE GUARANTEE: every active realtime recording callback
        // reaches the writer, including callbacks without a valid input route.
        if (!hasFreshHardwareInput && preservedHardwareInput_.getNumChannels() > 0 && recordedSamples > 0)
        {
            preservedHardwareInput_.clear(0, recordedSamples);

            if (!recordingSilenceFallbackAnnounced_.exchange(true, std::memory_order_acq_rel))
                recGuardSilenceCount_.fetch_add(1, std::memory_order_relaxed);
        }
        else if (hasFreshHardwareInput && recordingSilenceFallbackAnnounced_.exchange(false, std::memory_order_acq_rel))
        {
            recGuardRestoredCount_.fetch_add(1, std::memory_order_relaxed);
        }

        recordingEngine_.addRecorderInputDiagnosticBlock(
            bufferToFill.numSamples,
            preservedHardwareInput_.getNumChannels() > 0 ? recordedSamples : 0);
        if (preservedHardwareInput_.getNumChannels() > 0 && recordedSamples > 0)
            recordingEngine_.processBlock(
                preservedHardwareInput_, recordedSamples,
                hasFreshHardwareInput ? preservedChannels : 0,
                recordingCallbackScope.shouldCapture());
    }

    markStage (CallbackStageRecording);

    // C1: a live plugin re-prepare is in progress on the message thread
    // (sidechain bus reconfiguration). Recording capture above is
    // unaffected; engine/plugin processing is suppressed for the bounded
    // drain window instead of racing setBusesLayout/prepareToPlay.
    if (stageAudit) shadow.observe(ShadowPolicy::Routing, routingGraphAvailable);
    if (pluginReprepareSuspensionActive_.load(std::memory_order_acquire))
    {
        if (stageAudit) { shadow.observe(ShadowPolicy::Plugins, false); recordShadow(); }
        bufferToFill.clearActiveBufferRegion();
        audioEngine_.clearLiveInputBuffer();
        return false;
    }

    if (stageAudit) shadow.observe(ShadowPolicy::Plugins, true);

    // In Release builds jassert is a no-op. Recording has already received
    // this block, but rendering still returns silence when the graph is absent.
    if (!routingGraphAvailable)
    {
        recordShadow();
        bufferToFill.clearActiveBufferRegion();
        audioEngine_.clearLiveInputBuffer();
        return true;
    }

    if (stageAudit)
    {
        shadow.observe(ShadowPolicy::Playback, transport_ != nullptr && transport_->isPlaying());
        shadow.observe(ShadowPolicy::RecorderInactive, transport_ != nullptr &&
            !transport_->isRecording() && !recordingCallbackScope.shouldCapture() &&
            !recordingEngine_.isRecording());
        // An active input is a blocker. No fresh input is NOT proof that
        // the hardware/live-monitor configuration is inactive.
        if (hardwareInputChannelCount > 0 || hasFreshHardwareInput)
            shadow.observe(ShadowPolicy::InputInactive, false);
        shadow.observe(ShadowPolicy::CountInInactive, !clickEngine_.isCountInActive());
        const auto* out = bufferToFill.buffer;
        shadow.observe(ShadowPolicy::StereoRange, out != nullptr &&
            out->getNumChannels() == 2 && bufferToFill.startSample >= 0 &&
            bufferToFill.numSamples > 0 && bufferToFill.startSample <= out->getNumSamples() &&
            bufferToFill.numSamples <= out->getNumSamples() - bufferToFill.startSample);
        const auto preflight = audioEngine_.inspectPlaylistPreflight(bufferToFill, 8);
        if (preflight.planKnown)
            shadow.observe(ShadowPolicy::LoopPlan, preflight.planSupported);
        // Scratch shortage is a definite blocker. Scratch success does not
        // certify all plugin, routing or delay-line capacity; leave unknown.
        if (preflight.scratchKnown && !preflight.scratchReady)
            shadow.observe(ShadowPolicy::Capacity, false);
        // Pinned graph/transport and positive full capacity remain unknown.
        recordShadow();
    }

    bool countInFinished = false;
    static bool loggedHardwarePath = false;
    if (!loggedHardwarePath)
    {
        loggedHardwarePath = true;
        DBG("[ApplicationCore] Master node id = master");
        DBG("[ApplicationCore] Hardware output source = post-master device buffer via AudioEngine -> MasterBusEngine -> ControlRoomEngine");
    }

    if (hasFreshHardwareInput)
        liveInputMonitor_.processBlock(
            preservedHardwareInput_, preservedSamples, preservedChannels);
    markStage (CallbackStageMonitorTrim);

    audioEngine_.setPostFaderRecordCaptureEnabled(recordingCallbackScope.shouldCapture());
    AudioEngine::PlaylistNativeShadowCounters nativeShadow;
    {
        const AudioEngine::ScopedPlaylistNativeShadow observe(audioEngine_, stageAudit ? &nativeShadow : nullptr);
        const bool allowLoop = !recordingCallbackScope.shouldCapture()
            && !(transport_ && transport_->isRecording()) && !clickEngine_.isCountInActive();
        renderPlaybackBlock(transport_.get(), bufferToFill.numSamples, allowLoop,
            [&](int offset, int count, int64_t position)
        {
            const juce::AudioSourceChannelInfo block(bufferToFill.buffer, bufferToFill.startSample + offset, count);
            if (hasFreshHardwareInput && count != bufferToFill.numSamples)
                audioEngine_.setLiveInputBufferWindow(&preservedHardwareInput_, preservedSamples,
                                                      preservedChannels, offset, count);
            countInFinished |= clickEngine_.processBlock(position, block.numSamples);
            markStage(CallbackStageClick);
            // The master strip has one owner. Accumulating the graph output too
            // would latch pre-insert peaks even with the Master fader down.
            const bool processMaster = block.buffer && block.buffer->getNumChannels() >= 2;
            audioEngine_.process(block, !processMaster);
            markStage(CallbackStageEngine);
            if (processMaster)
            {
                auto* left = block.buffer->getWritePointer(0, block.startSample);
                auto* right = block.buffer->getWritePointer(1, block.startSample);
                // Only the device path owns the Master lens. The offline pass
                // also calls MasterBusEngine and must not alter live HOLD.
                auto* master = trackManager_ ? trackManager_->getMasterTrack() : nullptr;
                const float seconds = float(block.numSamples / currentSampleRate_);
                if (master) master->trackLens().publishInputs(left, right, block.numSamples, seconds);
                masterBus_.processBlock(left, right, block.numSamples);
                if (master)
                    master->trackLens().publish(left, right, block.numSamples, seconds,
                        masterBus_.getMeter().getPeakL(), masterBus_.getMeter().getPeakR());
                markStage(CallbackStageMasterBus);
                clickEngine_.sumIntoOutput(left, right, block.numSamples,
                                            audioEngine_.getTransportFadeRamp(block.numSamples));
                markStage(CallbackStageClickSum);
            }
        });
    }
    audioEngine_.setPostFaderRecordCaptureEnabled(false);
    if (stageAudit)
    {
        nativeShadowCallbacks_.fetch_add(1, std::memory_order_relaxed);
        nativeShadowIndependent_.fetch_add(nativeShadow.independentCalls, std::memory_order_relaxed);
        nativeShadowStartups_.fetch_add(nativeShadow.startupCalls, std::memory_order_relaxed);
        nativeShadowSamples_.fetch_add(nativeShadow.startupSamples, std::memory_order_relaxed);
    }

    tuneAudition_.mix(bufferToFill, currentSampleRate_,
                      transport_ && (transport_->isPlaying() || transport_->isRecording()));
    controlRoom_.processBlock(bufferToFill);
    markStage (CallbackStageControlRoom);

    // Spike context for the forensic record (cheap atomics/counters only).
    if (stageAudit)
    {
        callbackStageTelemetry_.flags = (uint8_t) (
            (transport_ != nullptr && transport_->isPlaying() ? 1 : 0)
            | (transport_ != nullptr && transport_->isRecording() ? 2 : 0)
            | (hasFreshHardwareInput ? 4 : 0));
        callbackStageTelemetry_.trackCount = (uint32_t) (trackManager_ != nullptr
            ? trackManager_->getNumTracks() : 0);
        callbackStageTelemetry_.graphVersion = routingGraph_ != nullptr
            ? routingGraph_->getGraphVersion() : 0;
    }

#if APEX_APP_DIAG_LOGS
    const auto nowMs = juce::Time::getMillisecondCounter();
    auto lastLogMs = diagLastInputLogMs_.load(std::memory_order_relaxed);
    if (nowMs - lastLogMs >= 1000
        && diagLastInputLogMs_.compare_exchange_strong(lastLogMs, nowMs, std::memory_order_relaxed))
    {
        const auto recDiag = recordingEngine_.getDiagnosticsSnapshot();
        juce::Logger::writeToLog("[APEX-DIAG-IN] cb=" + juce::String(diagInputCallbackCount_.load(std::memory_order_relaxed))
            + " inCh=" + juce::String(diagInputChannelsSeen_.load(std::memory_order_relaxed))
            + " expect=" + juce::String(diagInputSamplesExpected_.load(std::memory_order_relaxed))
            + " preserved=" + juce::String(diagInputSamplesPreserved_.load(std::memory_order_relaxed))
            + " short=" + juce::String(diagInputShortBlockCount_.load(std::memory_order_relaxed))
            + " zeroIn=" + juce::String(diagInputZeroBlockCount_.load(std::memory_order_relaxed)));

        juce::Logger::writeToLog("[APEX-DIAG-REC-IN] recBlk=" + juce::String(recDiag.recBlocks)
            + " offered=" + juce::String(recDiag.recSamplesOffered)
            + " shortVsCb=" + juce::String(recDiag.recShortVsCb)
            + " zeroOffered=" + juce::String(recDiag.recZeroOffered));

        for (const auto& trackDiag : recDiag.tracks)
        {
            juce::Logger::writeToLog("[APEX-DIAG-WR] track=" + trackDiag.trackId
                + " attempt=" + juce::String(trackDiag.writer.pushAttempts)
                + " acc=" + juce::String(trackDiag.writer.pushAccepted)
                + " rej=" + juce::String(trackDiag.writer.pushRejected)
                + " sAttempt=" + juce::String(trackDiag.writer.pushSamplesAttempted)
                + " sAcc=" + juce::String(trackDiag.writer.pushSamplesAccepted)
                + " sRej=" + juce::String(trackDiag.writer.pushSamplesRejected));

            juce::Logger::writeToLog("[APEX-DIAG-DUP] track=" + trackDiag.trackId
                + " dupInBlk=" + juce::String(trackDiag.dupInputBlocks));
        }
    }
#endif

    audioEngine_.clearLiveInputBuffer();
    if (countInFinished)
    {
        juce::WeakReference<ApplicationCore> weakThis(this);
        juce::MessageManager::callAsync([weakThis]()
        {
            if (auto* self = weakThis.get())
                if (self->transport_)
                    self->transport_->recordWithoutSafetyCheck();
        });
    }
    return true;
}

bool ApplicationCore::beginOfflineRender(int blockSize, bool forFreeze)
{
    lastOfflineRenderError_.clear();

    // Sandboxed plugins are intentionally not part of the offline transport
    // contract yet.  Reject before taking the callback barrier or preparing
    // any render graph so an export cannot silently process a different owner
    // (or silently omit a plugin).
    for (const auto& [trackId, chain] : pluginChains_)
    {
        juce::ignoreUnused(trackId);
        if (! chain)
            continue;

        juce::String chainError;
        if (! chain->supportsOfflineRender(chainError))
        {
            lastOfflineRenderError_ =
                "Offline rendering is not available while sandboxed plugins are active in this build.";
            if (chainError.isNotEmpty())
                lastOfflineRenderError_ += " " + chainError;
            return false;
        }
    }

    bool expected = false;
    if (isProjectStateRestoreSuspended() ||
        !isOfflineRendering_.compare_exchange_strong(expected, true, std::memory_order_acq_rel))
    {
        lastOfflineRenderError_ = "Another render or project load is still active.";
        return false;
    }
    offlineRenderReady_.store(false, std::memory_order_release);

    constexpr uint32_t callbackDrainTimeoutMs = 2000;
    if (!waitForRealtimeDeviceCallbacksToDrain(callbackDrainTimeoutMs))
    {
        lastOfflineRenderError_ = "Could not acquire the offline render callback barrier.";
        isOfflineRendering_.store(false, std::memory_order_release);
        return false;
    }

    offlineRestoreSampleRate_ = currentSampleRate_;
    offlineRestoreBlockSize_ = currentBlockSize_;

    audioEngine_.clearLiveInputBuffer();

    // Publish a fresh routing snapshot so flag changes are visible to the render thread.
    if (routingGraph_)
        routingGraph_->publishSnapshotOnly();

    prepareRenderGraph(currentSampleRate_, blockSize);
    // Freeze replaces the audible device chain. Keep its block size and
    // realtime quality mode (G10, for example, changes DSP on offline export).
    if (!forFreeze)
        preparePluginChainsForOffline(currentSampleRate_, blockSize);
    logOfflinePluginChains(currentSampleRate_, blockSize);
    audioEngine_.resetOfflineRenderBuffers(blockSize);
    offlineRenderReady_.store(true, std::memory_order_release);

    // ── Zipper-noise pre-roll ──────────────────────────────────────────────
    // All per-track smoothers (VolumeRampCore, MuteFadeCore, connectionGainRamps)
    // were live at some non-zero gain state when the user hit Export.
    // resetOfflineRenderBuffers() resets pitch/DSP cores but does NOT settle
    // the gain smoothers — they need real block calls to ramp to their targets.
    // The export pre-roll below feeds actual timeline audio at zero.
    // A freeze must consume the opening samples just once, including PDC.
    if (!forFreeze)
    {
        juce::AudioBuffer<float> silentBuf(2, blockSize);
        silentBuf.clear();
        renderOfflineBlock(silentBuf, blockSize, 0);
        silentBuf.clear();
        renderOfflineBlock(silentBuf, blockSize, 0);
    }

    for (auto& [id, chain] : pluginChains_)
        if (chain) chain->resetOfflineDebugLogging(3);
    audioEngine_.resetOfflineDebugLogging(3);
    offlineMasterDebugBlocksRemaining_ = 3;
    return true;
}

bool ApplicationCore::beginOfflineStemPass(
    std::shared_ptr<const AudioEngine::OfflineStemRenderMask> mask,
    int blockSize,
    int64_t timelineSample,
    bool applyMasterProcessing)
{
    if (!OfflineRenderBarrierCore::canRender(
            isOfflineRendering_.load(std::memory_order_acquire),
            offlineRenderReady_.load(std::memory_order_acquire))
        || mask == nullptr)
        return false;

    audioEngine_.setOfflineStemRenderMask(std::move(mask));
    audioEngine_.resetOfflineRenderBuffers(blockSize);
    for (auto& [id, chain] : pluginChains_)
        if (chain) chain->reset();
    if (applyMasterProcessing)
        masterBus_.prepare(currentSampleRate_, blockSize);

    juce::AudioBuffer<float> preRoll(2, blockSize);
    for (int i = 0; i < 2; ++i)
    {
        preRoll.clear();
        if (!renderOfflineBlock(preRoll, blockSize, timelineSample, applyMasterProcessing))
            return false;
    }
    return true;
}

bool ApplicationCore::renderOfflineBlock(juce::AudioBuffer<float>& output, int numSamples,
                                         int64_t timelineSample, bool applyMasterProcessing)
{
    if (! OfflineRenderBarrierCore::canRender(
            isOfflineRendering_.load(std::memory_order_acquire),
            offlineRenderReady_.load(std::memory_order_acquire)))
        return false;

    if (output.getNumChannels() < 2 || numSamples <= 0)
        return false;

    // Bounce/stems must obey the same cross-track PPQ generation boundary
    // as realtime playback, including the master plugin chain.
    const apex::automation::AutomationLaneStore::ScopedRtPin callbackPpqPin(
        apex::automation::AutomationLaneStore::getInstance());

    output.clear(0, numSamples);
    if (!audioEngine_.renderOfflineBlock(output, numSamples, timelineSample))
        return false;

    float* L = output.getWritePointer(0);
    float* R = output.getWritePointer(1);
    const bool logMaster = offlineMasterDebugBlocksRemaining_ > 0;
    const float masterPreRms = logMaster
        ? 0.5f * (output.getRMSLevel(0, 0, numSamples) + output.getRMSLevel(1, 0, numSamples))
        : 0.0f;
    if (applyMasterProcessing)
        masterBus_.processBlock(L, R, numSamples, 0, false);
    if (logMaster)
    {
        --offlineMasterDebugBlocksRemaining_;
        int masterPluginCount = 0;
        if (trackManager_ && trackManager_->hasMasterTrack())
            if (auto* chain = getPluginChain(trackManager_->getMasterTrack()->getID()))
                masterPluginCount = chain->getNumSlots();

        const float masterPostRms = 0.5f * (output.getRMSLevel(0, 0, numSamples) + output.getRMSLevel(1, 0, numSamples));
        juce::Logger::writeToLog("[EXPORT MASTER] pluginCount=" + juce::String(masterPluginCount)
            + " preRMS=" + juce::String(masterPreRms)
            + " postRMS=" + juce::String(masterPostRms));
    }
    return true;
}

void ApplicationCore::endOfflineRender()
{
    audioEngine_.clearOfflineStemRenderMask();
    const bool wasReady = offlineRenderReady_.exchange(false, std::memory_order_acq_rel);
    if (!wasReady)
    {
        isOfflineRendering_.store(false, std::memory_order_release);
        return;
    }

    if (transport_ != nullptr)
        pluginPlayheadInfoCore_.updateSnapshot({});

    if (offlineRestoreSampleRate_ > 0.0 && offlineRestoreBlockSize_ > 0)
    {
        restorePluginChainsAfterOffline(offlineRestoreSampleRate_, offlineRestoreBlockSize_);
        prepareRenderGraph(offlineRestoreSampleRate_, offlineRestoreBlockSize_);
    }

    offlineRestoreSampleRate_ = 0.0;
    offlineRestoreBlockSize_ = 0;
    offlineMasterDebugBlocksRemaining_ = 0;

   #if APEX_DSP_OPTIMIZED
    // The last stem mask must not define the first live block after export.
    audioEngine_.beginIndependentMutePass();
   #endif
    // Re-enable the device callback path so live playback resumes.
    isOfflineRendering_.store(false, std::memory_order_release);
}

void ApplicationCore::preparePluginChainsForOffline(double sampleRate, int samplesPerBlock)
{
    for (auto& [id, chain] : pluginChains_)
    {
        if (!chain) continue;
        if (trackManager_)
            if (auto* track = trackManager_->getTrack(id))
                chain->setDebugName(track->isMaster() ? "master" : (track->getName() + " [" + id + "]"));
        if (chain->getDebugName().isEmpty())
            chain->setDebugName("chain [" + id + "]");
        syncPluginChainSidechainBusConfig();
        chain->prepareForOffline(sampleRate, samplesPerBlock);
    }

    clipRegionPluginCore_.prepareForOffline(sampleRate, samplesPerBlock);
}

void ApplicationCore::restorePluginChainsAfterOffline(double sampleRate, int samplesPerBlock)
{
    for (auto& [id, chain] : pluginChains_)
    {
        juce::ignoreUnused(id);
        syncPluginChainSidechainBusConfig();
        if (chain) chain->restoreRealtimePrepare(sampleRate, samplesPerBlock);
    }

    clipRegionPluginCore_.restoreRealtimePrepare(sampleRate, samplesPerBlock);
}

void ApplicationCore::logOfflinePluginChains(double sampleRate, int samplesPerBlock) const
{
    for (const auto& [id, chain] : pluginChains_)
    {
        if (!chain || chain->getNumSlots() <= 0) continue;

        juce::String name = chain->getDebugName();
        if (name.isEmpty()) name = "chain [" + id + "]";
        juce::Logger::writeToLog("[EXPORT CHAIN FOUND] name=" + name
            + " id=" + chain->getStableDebugId()
            + " pluginCount=" + juce::String(chain->getNumSlots())
            + " pluginNames=\"" + chain->getPluginNamesForDebug() + "\""
            + " preparedSR=" + juce::String(chain->getPreparedSampleRate())
            + " preparedBlock=" + juce::String(chain->getPreparedBlockSize())
            + " exportSR=" + juce::String(sampleRate)
            + " exportBlock=" + juce::String(samplesPerBlock));
    }
}

void ApplicationCore::reloadAudioFiles(std::function<void(int, int, const juce::String&)> progress,
                                       juce::StringArray* mediaIssues,
                                       const AudioFileManager::PreparedSources* preparedAudio)
{
   #if APEX_DSP_OPTIMIZED
    if (isProjectStateRestoreSuspended())
        audioEngine_.releaseClipSourcesForProjectChange();
   #endif
    audioFileManager_.clearAll();
    if(mediaIssues) mediaIssues->clear();
    const auto reportIssue=[mediaIssues](const juce::String& issue)
    {
        juce::Logger::writeToLog("[PROJECT MEDIA] "+issue);
        if(mediaIssues) mediaIssues->add(issue);
    };
    struct ReloadRequest
    {
        TrackID clipId;
        juce::File source;
        size_t preparedIndex = 0;
    };

    std::vector<ReloadRequest> reloadRequests;
    reloadRequests.reserve((size_t) clipManager_->getAllClips().size());
    std::vector<juce::File> uniqueSources;
    std::unordered_map<std::string, size_t> sourceIndices;
    for (auto* clip : clipManager_->getAllClips())
    {
        if (auto* ac = dynamic_cast<AudioClip*>(clip))
        {
            const auto source = ac->getSourceFile();
            const auto key = AudioFileManager::sourceIdentityKey(source);
            if (preparedAudio ? preparedAudio->count(key) != 0 : source.existsAsFile())
            {
                auto [it, inserted] = sourceIndices.emplace(key, uniqueSources.size());
                if (inserted)
                    uniqueSources.push_back(source);
                reloadRequests.push_back({ ac->getID(), source, it->second });
            }
            else
                reportIssue("Missing source for clip "+ac->getID()+" (playlist "
                    +ac->getPlaylistId()+"): "+source.getFullPathName());
        }
    }

    // Decode distinct sources on a bounded control-plane pool. Project restore
    // already owns the realtime suspension gate. Publication remains on the
    // message thread after every immutable worker result is complete.
    std::vector<AudioFileManager::PreparedAudio> prepared(uniqueSources.size());
    if (preparedAudio != nullptr)
    {
        for (size_t i = 0; i < uniqueSources.size(); ++i)
            prepared[i] = preparedAudio->at(AudioFileManager::sourceIdentityKey(uniqueSources[i]));
    }
    else if (uniqueSources.size() == 1)
    {
        prepared[0] = audioFileManager_.prepareAudioFile(uniqueSources[0], true);
    }
    else if (!uniqueSources.empty())
    {
        struct PrepareProjectAudioJob final : juce::ThreadPoolJob
        {
            PrepareProjectAudioJob(AudioFileManager& managerToUse,
                                   juce::File sourceToUse,
                                   AudioFileManager::PreparedAudio& destinationToUse)
                : juce::ThreadPoolJob("APEX project audio decode"),
                  manager(managerToUse), source(std::move(sourceToUse)), destination(destinationToUse) {}

            JobStatus runJob() override
            {
                destination = manager.prepareAudioFile(source, true);
                return jobHasFinished;
            }

            AudioFileManager& manager;
            juce::File source;
            AudioFileManager::PreparedAudio& destination;
        };

        const int workerCount = juce::jlimit(1, 4,
            juce::jmax(1, juce::SystemStats::getNumCpus() / 2));
        juce::ThreadPool decodePool(workerCount);
        std::vector<std::unique_ptr<PrepareProjectAudioJob>> jobs;
        jobs.reserve(uniqueSources.size());
        for (size_t i = 0; i < uniqueSources.size(); ++i)
        {
            auto job = std::make_unique<PrepareProjectAudioJob>(audioFileManager_, uniqueSources[i], prepared[i]);
            decodePool.addJob(job.get(), false);
            jobs.push_back(std::move(job));
        }
        for (const auto& job : jobs)
            decodePool.waitForJobToFinish(job.get(), -1);
    }

    const int total = (int) reloadRequests.size();
    int completed = 0;
    for (const auto& request : reloadRequests)
    {
        const auto published = audioFileManager_.publishPreparedForClip(
            request.clipId, prepared[request.preparedIndex]);

        if(!published.success)
            reportIssue("Could not decode source for clip "+request.clipId+": "+request.source.getFullPathName());
        else if(auto* audio=dynamic_cast<AudioClip*>(clipManager_->getClip(request.clipId)))
        {
            // Preserve the exact persisted take window for later relinking.
            // Never silently shorten it or substitute a different recording.
            if(audio->getSourceEndSample()>published.numSamples)
                reportIssue("Source shorter than saved take window for clip "+request.clipId
                    +": "+request.source.getFullPathName());
        }

        // Normalize previously lived only in AudioFileManager's in-memory
        // cache. Recreate that transform after decoding the original source,
        // using the state serialized by AudioClip::getState().
        if (published.success)
        {
            if (auto* audio = dynamic_cast<AudioClip*>(clipManager_->getClip(request.clipId)))
            {
                if (audio->isPeakNormalizeActive())
                {
                    const auto* buffer = audioFileManager_.getBuffer(request.clipId);
                    const int totalSamples = buffer != nullptr ? buffer->getNumSamples() : 0;
                    if (totalSamples > 0)
                    {
                        SamplePosition start = 0;
                        SamplePosition end = (SamplePosition)totalSamples;
                        const auto savedStart = audio->getPeakNormalizeStartSample();
                        const auto savedEnd = audio->getPeakNormalizeEndSample();

                        if (savedEnd > savedStart)
                        {
                            start = juce::jlimit<SamplePosition>(
                                0, (SamplePosition)totalSamples - 1, savedStart);
                            end = juce::jlimit<SamplePosition>(
                                start + 1, (SamplePosition)totalSamples, savedEnd);
                        }
                        else
                        {
                            // Compatibility fallback for projects whose
                            // Normalize flag has no persisted source range.
                            start = juce::jlimit<SamplePosition>(
                                0, (SamplePosition)totalSamples - 1,
                                juce::jmax<SamplePosition>(
                                    (SamplePosition)audio->getSourceOffset(),
                                    (SamplePosition)audio->getSourceStartSample()));
                            end = audio->getSourceEndSample() > 0
                                ? juce::jlimit<SamplePosition>(
                                    start + 1, (SamplePosition)totalSamples,
                                    (SamplePosition)audio->getSourceEndSample())
                                : (SamplePosition)totalSamples;
                        }

                        const auto normalizeResult = audioFileManager_.togglePeakNormalize(
                            request.clipId, start, end, audio->getPeakNormalizeTargetDb());
                        if (normalizeResult != AudioFileManager::NormalizeResult::Applied)
                        {
                            juce::Logger::writeToLog(
                                "[NORMALIZE] Could not restore persisted Normalize state for clip "
                                + juce::String(request.clipId));
                        }
                    }
                }
            }
        }

        ++completed;
        if (progress) progress(completed, total, request.source.getFileName());
    }
}

bool ApplicationCore::capturePluginChainsState(juce::ValueTree& chains,
                                               juce::String& error) const
{
    chains = juce::ValueTree("PluginChains");
    error.clear();
    for (const auto& [trackId, chain] : pluginChains_)
    {
        if (!chain) continue;
        juce::ValueTree trackChain("TrackPlugins");
        trackChain.setProperty("trackId", trackId, nullptr);
        juce::ValueTree chainState;
        juce::String chainError;
        if (! chain->captureStateForPersistence(chainState, chainError))
        {
            error = "Track '" + trackId + "' plugin state capture failed"
                + (chainError.isNotEmpty() ? ": " + chainError : juce::String());
            chains = juce::ValueTree();
            return false;
        }
        trackChain.addChild(chainState, -1, nullptr);
        chains.addChild(trackChain, -1, nullptr);
    }
    return true;
}

juce::ValueTree ApplicationCore::getPluginChainsState() const
{
    juce::ValueTree chains;
    juce::String error;
    if (! capturePluginChainsState(chains, error) && error.isNotEmpty())
        PluginScanAuditLogCore::appendLine(
            "plugin_ui_flow.log",
            "ApplicationCore::capturePluginChainsState failure error=" + error);
    return chains;
}

bool ApplicationCore::restorePluginChainsState(const juce::ValueTree& chains,
                                               juce::String& error)
{
    error.clear();
    if (!chains.isValid()) return true;

    // Plugin creation, prepareToPlay and setStateInformation are control-plane
    // lifecycle operations. Suppress plugin processing and wait for any
    // in-flight realtime callback before restoring live chains.
    pluginReprepareSuspensionActive_.store(true, std::memory_order_release);
    if (!waitForRealtimeDeviceCallbacksToDrain(2000))
    {
        pluginReprepareSuspensionActive_.store(false, std::memory_order_release);
        error = "Realtime callbacks did not drain within 2000 ms.";
        juce::Logger::writeToLog("[RESTORE] plugin state restore skipped: realtime callbacks did not drain within 2000 ms");
        return false;
    }

    struct RestoreSuspensionGuard
    {
        std::atomic<bool>& flag;
        ~RestoreSuspensionGuard() { flag.store(false, std::memory_order_release); }
    } restoreGuard { pluginReprepareSuspensionActive_ };

    beginPluginChainPublicationBatch();
    struct PluginPublicationBatchGuard
    {
        std::function<void()> finish;
        ~PluginPublicationBatchGuard() { if (finish) finish(); }
    } publicationGuard { [this] { endPluginChainPublicationBatch(); } };

    auto appendRestoreDiagnostic = [&error](const juce::String& diagnostic)
    {
        if (diagnostic.isEmpty())
            return;
        if (error.isNotEmpty())
            error += "; ";
        error += diagnostic;
    };

    // Consume the explicit recovery selection once for this project load.
    // Snapshot the decision for all tracks before clearing it; this prevents
    // an unrelated later project from silently inheriting Safe Mode.
    const auto recoverySkip = pendingSafePluginRestore_;
    pendingSafePluginRestore_ = {};

    for (int i = 0; i < chains.getNumChildren(); ++i)
    {
        auto trackChain = chains.getChild(i);
        if (!trackChain.hasType("TrackPlugins")) continue;

        juce::String trackId = trackChain.getProperty("trackId", "");
        if (trackId.isEmpty()) continue;

        auto pluginChainTree = trackChain.getChildWithName("PluginChain");
        if (!pluginChainTree.isValid()) continue;

        // Get or create the chain for this track
        auto* chain = getPluginChain(trackId);
        if (chain)
        {
            juce::String chainError;
            if (! chain->restoreState(pluginChainTree,
                                      pluginScanner_.getFormatManager(),
                                      chainError,
                                      recoverySkip.valid ? &recoverySkip : nullptr,
                                      &pluginScanner_.getKnownPlugins()))
            {
                appendRestoreDiagnostic(
                    "Track '" + trackId + "' plugin restore had rejected slot(s)"
                        + (chainError.isNotEmpty() ? ": " + chainError : juce::String()));
            }
        }
        else
        {
            appendRestoreDiagnostic(
                "Plugin chain target track '" + trackId + "' is unavailable.");
        }
    }

    syncPluginChainSidechainBusConfig();
    return true;
}

bool ApplicationCore::restorePluginChainsState(const juce::ValueTree& chains)
{
    juce::String error;
    return restorePluginChainsState(chains, error);
}

juce::ValueTree ApplicationCore::getClickStateTree() const
{
    juce::ValueTree state("ClickState");
    state.setProperty("activeMode", clickState_.activeMode.load(std::memory_order_relaxed), nullptr);
    state.setProperty("countInBars", clickState_.countInBars.load(std::memory_order_relaxed), nullptr);
    state.setProperty("volumeLinear", clickState_.volumeLinear.load(std::memory_order_relaxed), nullptr);
    state.setProperty("muted", clickState_.muted.load(std::memory_order_relaxed), nullptr);
    state.setProperty("beatsPerBar", clickState_.beatsPerBar.load(std::memory_order_relaxed), nullptr);
    state.setProperty("beatUnit", clickState_.beatUnit.load(std::memory_order_relaxed), nullptr);
    return state;
}

void ApplicationCore::restoreClickStateTree(const juce::ValueTree& state)
{
    if (!state.isValid()) return;

    clickState_.activeMode.store((int) state.getProperty("activeMode", (int) ClickActiveMode::OnDuringRecord), std::memory_order_relaxed);
    clickState_.countInBars.store((int) state.getProperty("countInBars", (int) ClickCountInBars::OneBar), std::memory_order_relaxed);
    clickState_.volumeLinear.store((float) state.getProperty("volumeLinear", 0.6f), std::memory_order_relaxed);
    clickState_.muted.store((bool) state.getProperty("muted", false), std::memory_order_relaxed);
    clickState_.beatsPerBar.store((int) state.getProperty("beatsPerBar", 4), std::memory_order_relaxed);
    clickState_.beatUnit.store((int) state.getProperty("beatUnit", 4), std::memory_order_relaxed);
}

juce::ValueTree ApplicationCore::getQuickTrackColorsState() const
{
    if (quickTrackColors_ == nullptr)
    {
        juce::ValueTree empty("QuickTrackColors");
        return empty;
    }
    return quickTrackColors_->getState();
}

bool ApplicationCore::restoreQuickTrackColorsState(const juce::ValueTree& colors)
{
    if (quickTrackColors_ == nullptr || !colors.isValid())
        return false;
    // The map is restored as-is: same normalized role key → same color,
    // and no rerandomization of existing families after reopen.
    quickTrackColors_->restoreState(colors);
    return true;
}

void ApplicationCore::resetQuickTrackColorsForNewProject()
{
    if (quickTrackColors_ == nullptr)
        return;
    // Fresh per-project map + fresh palette shuffle: Song B may assign
    // different colors to the same roles without touching the global
    // plugin registry or the application-global template store.
    quickTrackColors_->reset(juce::Random::getSystemRandom().nextInt64());
}

// TransportController::Listener — propagate tempo changes to audio engine for tempo-relative clip playback
void ApplicationCore::tempoChanged(double newTempo)
{
    audioEngine_.setCurrentTempo(newTempo);
}

} // namespace DAW

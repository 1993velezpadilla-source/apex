#include "VocalTuneProbe.h"

// Included only in the simulator build. The extension is a separate app.
// Exercise the same scanner, async insert, FX graph and restore as a project,
// but never connect test audio or a test plugin to the user's live tracks.
namespace
{
struct ApexAUProbe : std::enable_shared_from_this<ApexAUProbe>
{
    using Chain = DAW::PluginChainCore;
    juce::Component::SafePointer<MainComponent> daw;
    std::shared_ptr<Chain> chain;
    juce::String instanceID;
    juce::String results;
    int retry = 0;
    const bool lateInstall = juce::SystemStats::getEnvironmentVariable("APEX_AUV3_LATE", {}) == "1";
    const juce::String fixtureID = lateInstall ? "AudioUnit:Effects/aumf,RgMu,RdgT"
                                               : "AudioUnit:Effects/aufx,AxHf,Xzil";
    std::unique_ptr<DAW::Track> testTrack;
    std::unique_ptr<DAW::MixerPluginSidePanel> panel;
    bool picked = false;

    explicit ApexAUProbe(MainComponent* parent) : daw(parent) {}

    void status(const juce::String& line)
    {
        results << line << "\n";
        juce::File::getSpecialLocation(juce::File::tempDirectory)
            .getChildFile("apex-auv3-result").replaceWithText(results);
    }

    void discover()
    {
        if (!daw) return;
        // Enter the actual workspace before hit-testing its modeless windows.
        for (auto* child : daw->getChildren())
            if (auto* startup = dynamic_cast<DAW::StartupPanel*>(child))
            {
                startup->dismiss();
                break;
            }
        auto& scanner = daw->getAppCore().getPluginScanner();
        // Give the picker a stale native-only snapshot, just as it would
        // receive when an extension registers after the sheet opens.
        scanner.refreshIOSAudioUnits();
        auto& known = scanner.getKnownPlugins();
        for (const auto& d : known.getTypes())
            if (Chain::isAudioUnit(d))
            {
                if (!lateInstall) known.removeType(d);
                else if (d.fileOrIdentifier == fixtureID)
                    return status("FAIL fixture present before live registration test");
            }

        auto* destination = daw->getAppCore().getTrackManager().getMasterTrack();
        if (lateInstall)
        {
            testTrack = std::make_unique<DAW::Track>("auv3-test", "AUv3 test track");
            destination = testTrack.get();
        }
        if (!destination) return status("FAIL no destination");
        chain = std::make_shared<Chain>();
        chain->prepare(48000.0, 512);
        panel = std::make_unique<DAW::MixerPluginSidePanel>(scanner);
        daw->addAndMakeVisible(*panel);
        panel->setBounds(0, 0, 240, 300);
        panel->setTrack(destination, chain.get());
        panel->onLoadAudioUnitRequested = [this, expected=destination->getID()]
            (const DAW::TrackID& track, int target, const juce::PluginDescription& d)
        {
            picked = true;
            if (track != expected || target != -1 || !Chain::isAudioUnit(d)
                || d.fileOrIdentifier != fixtureID)
                return status("FAIL incorrect FX selection");
            status("Picker AUv3 " + d.fileOrIdentifier + " " + d.name);
            insert(d);
        };
        panel->showAddEffectPicker();
        selectEffect();
    }

    void selectEffect()
    {
        auto* sheet = dynamic_cast<DAW::UI::ApexSelectionSheet*>(juce::Component::getCurrentlyModalComponent());
        if (!sheet) return status("FAIL missing Add Effect sheet");
        const juce::String query = lateInstall ? "Stereo Music Gain" : "APEX Half Gain";
        // The live test enters a search only once, before installation. No
        // further tab taps, forced scans or clearing the query are allowed.
        if (!lateInstall || retry == 0)
        {
            if (!sheet->searchExternalForProbe(query)) return status("FAIL missing AUv3 tab");
            if (lateInstall) status("WAIT Track FX registration");
        }
        if (!sheet->chooseExternalForProbe(query))
        {
            // Observe without forcing discovery or touching the filter. These
            // markers distinguish delayed registration from a stale picker.
            if (lateInstall && retry % 20 == 0 && daw)
            {
                auto& scanner = daw->getAppCore().getPluginScanner();
                status("Catalog revision " + juce::String(static_cast<juce::int64>(scanner.iosAudioUnitRevision()))
                       + " / " + scanner.iosAudioUnitSummary() + " / " + scanner.iosAudioUnitProbeSummary());
            }
            if (++retry == (lateInstall ? 1800 : 40)) return status("FAIL missing or duplicate AUv3 row");
            return juce::Timer::callAfterDelay(500, [self = shared_from_this()] { self->selectEffect(); });
        }
        // finish() posted the selection to the JUCE queue. Keep the panel
        // alive through the next message on that same FIFO. A separate timer
        // can fire first on a busy simulator, destroying the target panel.
        if (!juce::MessageManager::callAsync([self = shared_from_this()] {
                if (!self->picked) self->status("FAIL picker selection not delivered");
            }))
            status("FAIL could not queue picker delivery check");
    }

    void insert(const juce::PluginDescription& effect)
    {
        auto& scanner = daw->getAppCore().getPluginScanner();
        panel->clearTrack();
        panel->setVisible(false);
        chain->loadAudioUnitAsync(-1, effect, scanner.getFormatManager(),
            [self = shared_from_this()](int index, juce::String error)
            {
                if (index != 0 || self->chain->getNumSlots() != 1 || !self->chain->getSlot(0))
                    return self->status("FAIL insert " + error);
                self->instanceID = self->chain->getSlot(0)->getPluginInstanceId();
                self->checkAudio(0);
            });
    }

    void checkAudio(int phase)
    {
        // Use a worker for rendering. Graph changes and capture are serialized
        // on the message thread between batches, never from processBlock.
        juce::Thread::launch([self = shared_from_this(), phase]
        {
            juce::AudioBuffer<float> block(2, 512);
            for (int n = 0; n < 24; ++n)
            {
                juce::FloatVectorOperations::fill(block.getWritePointer(0), 0.5f, 512);
                juce::FloatVectorOperations::fill(block.getWritePointer(1), -0.25f, 512);
                self->chain->processBlock(block, 512);
            }
            const float gain = phase == 1 ? 1.0f : 0.5f;
            bool ok = true;
            for (int i = 0; i < 512; ++i)
                if (!(std::abs(block.getSample(0, i) - 0.5f * gain) < 0.0002f
                   && std::abs(block.getSample(1, i) + 0.25f * gain) < 0.0002f))
                    ok = false;
            juce::MessageManager::callAsync([self, phase, ok, left = block.getSample(0, 511),
                                            right = block.getSample(1, 511)]
            {
                self->status(juce::String(phase == 0 ? "FX " : (phase == 1 ? "Bypass " : "Restored "))
                    + juce::String(left, 6) + " " + juce::String(right, 6));
                if (!ok) return self->status("FAIL incorrect stereo signal");
                if (phase == 2)
                {
                    if (!self->daw) return self->status("FAIL missing host");
                    const auto issue = checkVocalTuneHost(*self->daw);
                    if (issue.isNotEmpty()) return self->status("FAIL Vocal Tune " + issue);
                    self->status("PASS Vocal Tune compact/fullscreen controls and close");
                    return self->status("PASS AUv3");
                }
                self->chain->setSlotBypassed(0, phase == 0);
                if (phase == 0) return self->checkAudio(1);
                if (!self->lateInstall) return self->checkEditor(0);
                self->reopen();
            });
        });
    }

    // The host creates a UIViewComponent before the asynchronous AU response.
    // Its empty placeholder and the generic parameter fallback must not pass.
    static juce::UIViewComponent* findNativeView(juce::Component& parent)
    {
        for (auto* child : parent.getChildren())
        {
            if (auto* view = dynamic_cast<juce::UIViewComponent*>(child))
                if (view->getView() && view->isShowing()) return view;
            if (auto* nested = findNativeView(*child)) return nested;
        }
        return nullptr;
    }

    void checkEditor(int attempt)
    {
        auto* slot = chain->getSlot(0);
        if (!slot || !daw) return status("FAIL missing AU editor slot");
        if (attempt == 0) slot->openEditor(daw.getComponent());
        auto* window = slot->getEditorWindowComponent();
        if (!window) return status("FAIL missing AU editor window");
        auto* view = findNativeView(*window);
        if (view && view->getPeer() && view->getPeer() == window->getPeer()
            && view->getScreenBounds().intersects(window->getScreenBounds()))
        {
            if (window->getParentComponent() != daw.getComponent() || window->getPeer() != daw->getPeer())
                return status("FAIL AU editor on a separate mobile window");

            auto outside = std::make_shared<juce::TextButton>("Outside editor");
            outside->setBounds(0, 0, daw->getWidth(), window->getY());
            outside->setAlwaysOnTop(true);
            outside->setWantsKeyboardFocus(true);
            outside->setClickingTogglesState(true);
            daw->addAndMakeVisible(*outside);
            if (outside->getHeight() <= 0 || daw->getComponentAt(outside->getBounds().getCentre()) != outside.get())
                return status("FAIL outside control blocked");
            outside->grabKeyboardFocus();
            outside->triggerClick();
            juce::Component::SafePointer<juce::UIViewComponent> mounted(view);
            juce::Timer::callAfterDelay(300, [self = shared_from_this(), outside, mounted] {
                auto* current = self->chain->getSlot(0);
                if (!outside->getToggleState() || !current || !current->isEditorOpen()
                    || !mounted || !mounted->isShowing() || !mounted->getView())
                    return self->status("FAIL outside tap dismissed AU editor");
                self->status("PASS outside control active with native editor open");
                self->checkCloseButton(mounted);
            });
            return;
        }
        if (attempt >= 100)
        {
            slot->closeEditor();
            return status("FAIL native AU editor missing or invisible after 20 seconds");
        }
        juce::Timer::callAfterDelay(200, [self = shared_from_this(), attempt] {
            self->checkEditor(attempt + 1);
        });
    }

    void checkCloseButton(juce::Component::SafePointer<juce::UIViewComponent> mounted)
    {
        using Window = DAW::PluginInstanceCore::PluginEditorWindow;
        auto* window = dynamic_cast<Window*>(chain->getSlot(0)->getEditorWindowComponent());
        auto* host = window ? window->getContentComponent() : nullptr;
        if (!host || !daw) return status("FAIL missing AU editor header");
        const auto point = daw->getLocalPoint(host, juce::Point<int>{host->getWidth() - 12, Window::kHostHeaderH / 2});
        auto* button = daw->getComponentAt(point);
        if (!button || !host->isParentOf(button)) return status("FAIL blocked AU header X");
        const auto click = button->getLocalPoint(daw.getComponent(), point).toFloat();
        const auto now = juce::Time::getCurrentTime();
        button->mouseUp(juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), click, {},
            1, 0, 0, 0, 0, button, button, now, click, now, 1, false));
        juce::MessageManager::callAsync([self = shared_from_this(), mounted] {
            auto* current = self->chain->getSlot(0);
            if (mounted || !current || current->isEditorCreated()) return self->status("FAIL AU editor did not close");
            self->status("PASS native AU editor mounted and closed");
            self->reopen();
        });
    }

    void reopen()
    {
        if (!daw) return;
        auto& scanner = daw->getAppCore().getPluginScanner();
        juce::ValueTree state;
        juce::String error;
        if (!chain->captureStateForPersistence(state, error) || state.getNumChildren() != 1)
            return status("FAIL save " + error);
        chain = std::make_shared<Chain>();
        chain->prepare(48000.0, 512);
        if (!chain->restoreState(state, scanner.getFormatManager(), error, nullptr,
                                 &scanner.getKnownPlugins()))
            return status("FAIL restore " + error);
        retry = 0;
        pollRestore();
    }

    void pollRestore()
    {
        if (auto* slot = chain->getSlot(0))
        {
            if (instanceID.isEmpty() || slot->getPluginInstanceId() != instanceID || slot->isBypassed())
                return status("FAIL restored slot identity or bypass");
            return checkAudio(2);
        }
        if (++retry > 150) return status("FAIL restore timeout");
        juce::Timer::callAfterDelay(200, [self = shared_from_this()] { self->pollRestore(); });
    }
};
}
static void startApexAudioUnitTest(MainComponent* daw)
{
    if (juce::SystemStats::getEnvironmentVariable("APEX_AUV3_TEST", {}) == "1")
        juce::Timer::callAfterDelay(1000, [probe = std::make_shared<ApexAUProbe>(daw)] { probe->discover(); });
}

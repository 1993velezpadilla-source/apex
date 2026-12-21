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
        auto& scanner = daw->getAppCore().getPluginScanner();
        scanner.refreshIOSAudioUnits();
        scanner.refreshIOSAudioUnits();
        juce::PluginDescription effect;
        int matches = 0;
        for (const auto& d : scanner.getKnownPlugins().getTypes())
            if (Chain::isAudioUnit(d) && d.fileOrIdentifier.endsWith("aufx,AxHf,Xzil"))
            {
                effect = d;
                ++matches;
            }
        if (matches == 0 && ++retry < 40)
            return juce::Timer::callAfterDelay(500, [self = shared_from_this()] { self->discover(); });
        if (matches != 1)
            return status("FAIL registered copies " + juce::String(matches));
        status("Found " + effect.fileOrIdentifier + " " + effect.name);
        chain = std::make_shared<Chain>();
        chain->prepare(48000.0, 512);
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
                if (phase == 2) return self->status("PASS AUv3");
                self->chain->setSlotBypassed(0, phase == 0);
                if (phase == 0) return self->checkAudio(1);
                self->reopen();
            });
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

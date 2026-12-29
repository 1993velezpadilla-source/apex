#pragma once
#include "../../../Source/VocalTuneCore/ApexTuneReplaceClip.h"
#include "../../../Source/CommandCore/CommandManager.h"
#include "../../../Source/ProjectCore/PortableProjectCore.h"

namespace DAW
{
class VocalTuneReplacementTests final : public juce::UnitTest
{
public:
    VocalTuneReplacementTests() : UnitTest("vocaltune.replace.clip", "APEX.Arrangement") {}

    void runTest() override
    {
        struct Adapter final : apex::vocaltune::IApexTuneEngineAdapter
        {
            apex::vocaltune::ApexTuneAudioPayload loadClipMonoAudio(const juce::String&) override { return {}; }
            void scheduleBackgroundJob(std::function<void()>) override {}
            void postToMessageThread(std::function<void()>) override {}
            void showEditorWindow(std::unique_ptr<juce::Component>, const juce::String&) override {}
            void markProjectDirty() override {}
            void showError(const juce::String&, const juce::String&) override {}
        } adapter;
        const auto folder = juce::File::getSpecialLocation(juce::File::tempDirectory)
            .getChildFile("apex-tune-" + juce::Uuid().toString());
        auto& history = CommandManager::getInstance();
        history.clearHistory();
        const juce::ScopeGuard cleanup{[&] { history.clearHistory(); folder.deleteRecursively(); }};
        beginTest("A shared stereo take remains intact and the tuned WAV round-trips every float");
        const auto source = folder.getChildFile("Original.wav");
        expect(folder.createDirectory().wasOk());
        constexpr int frames = 32769;
        {
            std::unique_ptr<juce::OutputStream> stream = source.createOutputStream();
            juce::WavAudioFormat wav;
            auto writer = wav.createWriterFor(stream, juce::AudioFormatWriterOptions()
                .withNumChannels(2).withSampleRate(48000).withBitsPerSample(24));
            expect(writer != nullptr);
            if (!writer) return;
            juce::AudioBuffer<float> dry(2, frames);
            for (int i = 0; i < frames; ++i)
            {
                dry.setSample(0, i, .2f * std::sin(i * .06f));
                dry.setSample(1, i, .3f * std::cos(i * .04f));
            }
            expect(writer->writeFromAudioSampleBuffer(dry, 0, frames));
        }
        juce::MemoryBlock originalBytes;
        expect(source.loadFileAsData(originalBytes));
        ClipManager clips;
        AudioFileManager audio;
        ApexTuneReplaceClip::Tuner tuner(adapter);
        auto* clip = clips.createAudioClip("Lead", source);
        const auto id = clip->getID();
        clip->setStartPosition(13579);
        clip->setLength(3000);
        clip->setSourceOffset(400);
        clip->setSourceStartSample(400);
        clip->setSourceEndSample(3400);
        clip->setReversed(true);
        clip->setFadeInLength(200);
        clip->setFadeOutLength(600);
        clip->setFadeInCurve(3320);
        clip->setGain(.7f);
        clip->setClipPan(-.32f);
        expect(audio.loadForClip(id, source).success);
        const auto neighbour = clips.createAudioClip("Harmony", source)->getID();
        audio.shareForClip(id, neighbour);
        expect(audio.normalizePeak(id, 400, 3400, -2.f) == AudioFileManager::NormalizeResult::Applied);
        clip->setPeakNormalizeState(true, 400, 3400, -2.f);
        const auto initial = clip->getState();
        std::vector<float> rendered(frames);
        for (int i = 0; i < frames; ++i) rendered[size_t(i)] = 1.125f * std::sin(i * .067f);
        ApexTuneReplaceClip::Snapshot edit;
        edit.state.clipId = id;
        edit.state.sourceFile = source;
        edit.state.analyzed = true;
        edit.state.renderVersion = edit.cachedRenderVersion = 8;
        edit.state.notes.resize(1);
        edit.state.notes[0].targetMidi = 67.f;
        edit.state.alternate = std::make_shared<const apex::vocaltune::ApexTuneClipState>(edit.state);
        edit.state.clipLocal = true;
        edit.render.sampleRate = 48000;
        edit.render.audio = std::make_shared<const std::vector<float>>(rendered);
        expect(tuner.restoreEditSnapshot(id, edit));

        beginTest("An invalid destination, a pending revision or a changed edit never replaces audio");
        expect(!ApexTuneReplaceClip::prepare(edit, source));
        ++edit.state.renderVersion;
        expect(!ApexTuneReplaceClip::prepare(edit, folder));
        --edit.state.renderVersion;
        auto prepared = ApexTuneReplaceClip::prepare(edit, folder);
        expect(prepared != nullptr);
        if (prepared)
        {
            const auto abandoned = prepared->file;
            prepared.reset();
            expect(!abandoned.exists() && source.existsAsFile());
            prepared = ApexTuneReplaceClip::prepare(edit, folder);
            expect(prepared != nullptr);
        }
        if (!prepared) return;
        const auto printed = prepared->file;
        int changes = 0;
        auto submit = [&]
        {
            return history.executeChecked(std::make_unique<ApexTuneReplaceClip>(
                clips, audio, tuner, edit, prepared, [] { return true; }, [&] { ++changes; }));
        };
        tuner.setBypassedForClip(id, true);
        expect(!submit());
        expect(clip->getState().isEquivalentTo(initial) && changes == 0);
        tuner.setBypassedForClip(id, false);

        beginTest("Arrangement Undo and Redo restore both tunings, trims, gain, fades and cache");
        std::weak_ptr<const std::vector<float>> oldRender = edit.render.audio;
        expect(submit());
        edit.render.audio.reset();
        prepared.reset();
        expect(oldRender.expired());
        for (int pass = 0; pass < 3; ++pass)
        {
            expect(clip->getSourceFile() == printed && clip->hasPrintedVocalTune());
            expect(!clip->isPeakNormalizeActive() && !audio.isPeakNormalized(id));
            expect(!tuner.getClipState(id) && !tuner.readTunedAudio(id).valid());
            expect(clip->getSourceOffset() == 400 && clip->getSourceEndSample() == 3400);
            expect(clip->getFadeInCurve() == 3320 && clip->getFadeOutLength() == 600 && clip->isReversed());
            expect(clip->getGain() == .7f && clip->getClipPan() == -.32f);
            AudioClip reopened(id, "Lead");
            reopened.restoreState(clip->getState());
            expect(reopened.hasPrintedVocalTune() && reopened.getSourceFile() == printed);
            AudioFileManager reloaded;
            const auto info = reloaded.loadForClip(id, reopened.getSourceFile());
            expect(info.success && info.numChannels == 1 && info.numSamples == frames && info.sampleRate == 48000);
            if (info.success && info.numSamples == frames)
                expect(std::memcmp(reloaded.getBuffer(id)->getReadPointer(0), rendered.data(), frames * sizeof(float)) == 0);
            expect(history.undo());
            expect(clip->getState().isEquivalentTo(initial) && audio.isPeakNormalized(id));
            const auto restored = tuner.readTunedAudio(id);
            expect(restored.valid() && *restored.audio == rendered);
            const auto* state = tuner.getClipState(id);
            expect(state && state->clipLocal && state->alternate && state->notes[0].targetMidi == 67.f);
            expect(history.redo());
        }
        expect(changes == 7 && audio.getBuffer(neighbour)->getNumChannels() == 2);
        beginTest("Saving drops the unreferenced original from the package and keeps shared takes");
        const auto package = folder.getChildFile("Song.apex");
        juce::ValueTree project("DAWProject"), clipNodes("Clips");
        project.appendChild(clipNodes, nullptr);
        clipNodes.appendChild(clip->getState(), nullptr);
        clipNodes.appendChild(clips.getClip(neighbour)->getState(), nullptr);
        juce::String error;
        expect(PortableProjectCore::pack(project, package, error), error);
        expectEquals(juce::ZipFile(package).getNumEntries(), 4);
        clipNodes.removeChild(1, nullptr);
        expect(PortableProjectCore::pack(project, package, error), error);
        expectEquals(juce::ZipFile(package).getNumEntries(), 3);
        juce::ValueTree opened;
        expect(PortableProjectCore::openDocument(package, opened, error, folder), error);
        if (opened.isValid())
        {
            auto saved = opened.getChildWithName("Clips").getChild(0);
            expect(!saved.getChildWithName("ApexTuneClipState").isValid());
            AudioClip fromDisk(id, "Lead");
            fromDisk.restoreState(saved);
            expect(fromDisk.hasPrintedVocalTune() && fromDisk.getSourceFile() != source);
            const auto decoded = audio.prepareAudioFile(fromDisk.getSourceFile());
            expect(decoded.result.success && decoded.result.numSamples == frames && decoded.result.numChannels == 1
                && std::memcmp(decoded.decodedSource->getBufferRef().getReadPointer(0), rendered.data(),
                               frames * sizeof(float)) == 0);
        }
        juce::MemoryBlock after;
        expect(source.loadFileAsData(after) && after == originalBytes);
    }
};
static VocalTuneReplacementTests vocalTuneReplacementTests;
}

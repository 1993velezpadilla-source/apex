#pragma once
#include "ApexTuneIntegrationCore.h"
#include "../AudioEngineCore/AudioFileManager.h"
#include "../ClipCore/Clip.h"
#include "../CommandCore/Command.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

namespace DAW
{
// A manual tuning render is a mono, full-source replacement. Source bounds,
// reverse, time/pitch, fades, automation, inserts and routing stay on the clip.
class ApexTuneReplaceClip final : public Command
{
public:
    using Tuner = apex::vocaltune::ApexTuneIntegrationCore;
    using Snapshot = Tuner::EditSnapshot;

    struct Prepared
    {
        juce::File file;
        AudioFileManager::PreparedAudio audio;
        bool committed = false;
        ~Prepared() { if (!committed && file != juce::File()) file.deleteFile(); }
    };

    // Worker only. An isolated decoder avoids pinning abandoned files in the
    // project's source cache when the editor closes or the project changes.
    static std::shared_ptr<Prepared> prepare(const Snapshot& snapshot, const juce::File& folder)
    {
        if (!snapshot.render.valid() || !snapshot.state.analyzed || snapshot.state.useOriginalAudio
            || snapshot.state.bypassed || snapshot.state.notes.empty()
            || snapshot.cachedRenderVersion != snapshot.state.renderVersion
            || !std::isfinite(snapshot.render.sampleRate) || !snapshot.state.sourceFile.existsAsFile())
            return {};
        const auto& samples = *snapshot.render.audio;
        if (samples.size() > size_t(std::numeric_limits<int>::max())
            || !std::all_of(samples.begin(), samples.end(), [](float s) { return std::isfinite(s); })
            || folder.createDirectory().failed())
            return {};

        const auto file = folder.getChildFile("Tuned-" + juce::Uuid().toString() + ".wav");
        if (file.exists()) return {};
        auto result = std::make_shared<Prepared>();
        result->file = file;
        {
            std::unique_ptr<juce::OutputStream> output = file.createOutputStream();
            if (!output) return {};
            juce::WavAudioFormat wav;
            const auto options = juce::AudioFormatWriterOptions()
                .withNumChannels(1).withSampleRate(snapshot.render.sampleRate)
                .withBitsPerSample(32)
                .withSampleFormat(juce::AudioFormatWriterOptions::SampleFormat::floatingPoint);
            auto writer = wav.createWriterFor(output, options);
            if (!writer) return {};
            // Keep the WAV writer's interleave scratch bounded on phones.
            for (size_t at = 0; at < samples.size(); at += 16384)
            {
                const float* channels[] = { samples.data() + at, nullptr };
                if (!writer->writeFromFloatArrays(channels, 1, int(std::min<size_t>(16384, samples.size() - at))))
                    return {};
            }
            if (!writer->flush()) return {};
        }
        AudioFileManager decoder;
        result->audio = decoder.prepareAudioFile(file, true);
        const auto& info = result->audio.result;
        if (!info.success || info.numChannels != 1 || info.sampleRate != snapshot.render.sampleRate
            || info.numSamples != SamplePosition(samples.size())
            || std::memcmp(samples.data(), result->audio.decodedSource->getBufferRef().getReadPointer(0),
                           samples.size() * sizeof(float)) != 0)
            return {};
        return result;
    }

    ApexTuneReplaceClip(ClipManager& clips, AudioFileManager& files, Tuner& tuner,
                        Snapshot snapshot, std::shared_ptr<Prepared> prepared,
                        std::function<bool()> canEdit, std::function<void()> changed)
        : clips_(clips), files_(files), tuner_(tuner), edit_(std::move(snapshot)),
          prepared_(std::move(prepared)), canEdit_(std::move(canEdit)), changed_(std::move(changed))
    {
        originalRender_ = edit_.render.audio;
    }

    juce::String getDescription() const override { return "Replace Clip with Vocal Tune"; }
    juce::String getCategory() const override { return "Clip"; }
    void execute() override { (void) tryExecute(); }
    void undo() override { (void) tryUndo(); }

    bool tryExecute() override
    {
        if (!canEdit_() || !prepared_ || !prepared_->file.existsAsFile()
            || !edit_.state.sourceFile.existsAsFile()) return false;
        const auto& id = edit_.state.clipId;
        auto* clip = dynamic_cast<AudioClip*>(clips_.getClip(id));
        if (!clip || clip->getSourceFile() != edit_.state.sourceFile) return false;
        const auto current = files_.getCachedAudioSnapshot(id);
        if (!current || current->sampleRate != prepared_->audio.result.sampleRate
            || current->getBufferRef().getNumSamples() != prepared_->audio.result.numSamples)
            return false;
        if (!edit_.render.audio) edit_.render.audio = originalRender_.lock();
        if (!edit_.render.valid() || !tuner_.matchesEditSnapshot(id, edit_, !prepared_->committed))
        {
            edit_.render.audio.reset();
            return false;
        }
        originalAudio_ = current;
        while (originalAudio_->source_) originalAudio_ = originalAudio_->source_;
        originalPrinted_ = clip->hasPrintedVocalTune();
        normalized_ = clip->isPeakNormalizeActive();
        normStart_ = clip->getPeakNormalizeStartSample();
        normEnd_ = clip->getPeakNormalizeEndSample();
        normDb_ = clip->getPeakNormalizeTargetDb();
        {
            // The audio engine reads the source and tuning under this gate.
            // Prepare and validate everything before the brief publication.
            const juce::ScopedLock lock(clips_.getLock());
            if (!files_.publishPreparedForClip(id, prepared_->audio).success) return false;
            prepared_->committed = true;
            tuner_.onClipDeleted(id);
            // Live tuning reads the unnormalised file. Do not introduce a new
            // peak normalisation pass when this printed source is reopened.
            clip->setPeakNormalizeState(false);
            clip->setSourceFile(prepared_->file, true);
        }
        edit_.render.audio.reset();
        changed_();
        return true;
    }

    bool tryUndo() override
    {
        if (!canEdit_() || !originalAudio_ || !edit_.state.sourceFile.existsAsFile()) return false;
        const auto& id = edit_.state.clipId;
        auto* clip = dynamic_cast<AudioClip*>(clips_.getClip(id));
        if (!clip || clip->getSourceFile() != prepared_->file || !clip->hasPrintedVocalTune()
            || tuner_.hasEditingState(id)) return false;

        // Older split/duplicate commands may still own this exact immutable
        // render. Otherwise reconstruct it only on Undo, never pin a second
        // copy of the tuned signal in the undo stack after the replacement.
        auto restored = edit_;
        restored.render.audio = originalRender_.lock();
        if (!restored.render.audio)
        {
            const auto& pcm = prepared_->audio.decodedSource->getBufferRef();
            const auto* data = pcm.getReadPointer(0);
            restored.render.audio = std::make_shared<const std::vector<float>>(data, data + pcm.getNumSamples());
        }
        {
            const juce::ScopedLock lock(clips_.getLock());
            if (!tuner_.restoreEditSnapshot(id, restored)) return false;
            originalRender_ = restored.render.audio;
            files_.shareSnapshotForClip(originalAudio_, id);
            clip->setPeakNormalizeState(normalized_, normStart_, normEnd_, normDb_);
            clip->setSourceFile(edit_.state.sourceFile, originalPrinted_);
        }
        originalAudio_.reset();
        changed_();
        return true;
    }

private:
    ClipManager& clips_;
    AudioFileManager& files_;
    Tuner& tuner_;
    Snapshot edit_;
    std::shared_ptr<Prepared> prepared_;
    std::weak_ptr<const std::vector<float>> originalRender_;
    AudioFileManager::CachedAudioHandle originalAudio_;
    std::function<bool()> canEdit_;
    std::function<void()> changed_;
    bool originalPrinted_ = false, normalized_ = false;
    SamplePosition normStart_ = 0, normEnd_ = 0;
    float normDb_ = 0.f;
};
}

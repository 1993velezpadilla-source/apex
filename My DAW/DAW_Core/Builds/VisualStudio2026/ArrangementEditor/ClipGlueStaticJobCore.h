#pragma once
#include "ClipGlueStaticDspCore.h"
#include "ClipGlueEligibilityCore.h"

namespace ArrangementEditor::GlueRender
{
    struct StaticJobResult
    {
        StagedAudio staged;
        DAW::AudioFileManager::PreparedAudio prepared;
        juce::String error;
        bool valid() const { return error.isEmpty() && staged.success && prepared.result.success; }
    };

    // Current cache backend needs a decoded output buffer. Bound both
    // temporary stereo render and decoded result, especially on Android.
    inline constexpr std::int64_t staticJobFrameLimit = (64LL * 1024 * 1024) / (2 * sizeof(float));

    // Detached snapshot only: no live engine pointers or GUI calls.
    inline StaticJobResult renderStaticSelection(const SelectionPreflight& selection,
        double rate, const juce::File& destination)
    {
        StaticJobResult result;
        if (!selection.valid() || selection.plan.length > staticJobFrameLimit
            || selection.plan.length <= 0 || !std::isfinite(rate) || rate <= 0.0)
        {
            result.error = "Glue: invalid selection or current render memory limit exceeded.";
            return result;
        }
        for (const auto& original : selection.originals)
        {
            if (!ClipGlueTransaction::supportsDryConsolidation(original)
                && (!selection.allowCommittedTuning || !ClipGlueTransaction::supportsTunedConsolidation(original)))
            {
                result.error = "Glue: captured Vocal Tune, clip effects or automation require an isolated DSP render. Original clips unchanged.";
                return result;
            }
        }
        std::vector<AudioSlice> rendered(selection.originals.size());
        for (const auto& slice : selection.plan.slices)
        {
            if (slice.input >= selection.originals.size() || slice.length <= 0
                || slice.length > staticJobFrameLimit)
            {
                result.error = "Glue: invalid clip range.";
                return result;
            }
            const auto& original = selection.originals[slice.input];
            DAW::AudioClip clip(original.id, "Glue source");
            clip.restoreState(original.state);
            StaticClipDsp dsp;
            // A file represents steady-state clip settings, not a transient
            // UI gain change or the live engine's first-play ramp history.
            if (!dsp.prepare(clip, original.audio, rate, clip.getGain(),
                    original.tuning ? original.tuning->render.audio : nullptr))
            {
                result.error = "Glue: active pitch, time stretch or unsupported clip DSP. Original clips unchanged.";
                return result;
            }
            auto buffer = std::make_shared<DAW::AudioFileManager::CachedAudio>();
            buffer->sampleRate = rate;
            buffer->buffer.setSize(2, static_cast<int>(slice.length));
            constexpr int blockSize = 4096;
            juce::AudioBuffer<float> block(2, blockSize);
            for (int offset = 0; offset < slice.length; offset += blockSize)
            {
                const int n = static_cast<int>(std::min<std::int64_t>(blockSize, slice.length - offset));
                if (!dsp.renderNext(block, n))
                {
                    result.error = "Glue: clip DSP render failed.";
                    return result;
                }
                for (int ch = 0; ch < 2; ++ch)
                    buffer->buffer.copyFrom(ch, offset, block, ch, 0, n);
            }
            rendered[slice.input] = {{selection.plan.start + slice.offset, slice.length, 0, false},
                std::move(buffer), 0, false};
        }
        result.staged = stageAudio(rendered, rate, destination);
        rendered.clear();
        if (!result.staged.success)
        {
            result.error = result.staged.error;
            return result;
        }
        // Decode through an independent manager: no worker access to live
        // project caches or format manager. Publication occurs later on UI.
        DAW::AudioFileManager localFiles;
        // Engine-owned clip renderers deliberately cannot fall back to
        // reading files. Generate the shared min/max overview on this
        // worker BEFORE publishing the new clip, alongside its verified PCM.
        result.prepared = localFiles.prepareAudioFile(result.staged.file, true);
        if (!result.prepared.result.success)
        {
            result.staged.file.deleteFile();
            result.error = "Glue: verified WAV could not be prepared for playback.";
        }
        return result;
    }
}

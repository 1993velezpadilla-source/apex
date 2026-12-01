#pragma once
#include "ClipGlueRenderPlan.h"
#include "../../../Source/AudioEngineCore/AudioFileManager.h"
#include <JuceHeader.h>
#include <cmath>
#include <memory>

namespace ArrangementEditor::GlueRender
{
    // Worker-only staging. Inputs must be certified post-clip/pre-track
    // audio, at the engine sample rate. For a dry identity clip this can be
    // a pinned AudioFileManager snapshot with its exact trim offset.
    // Never reinterpret a pitch-shifted or stretched raw source as rendered.
    struct AudioSlice
    {
        Region region;
        DAW::AudioFileManager::CachedAudioHandle audio;
        std::int64_t firstSample = 0;
        bool silent = false;
    };

    struct StagedAudio
    {
        bool success = false;
        juce::String error;
        juce::File file;
        Plan plan;
    };

    inline StagedAudio stageAudio(const std::vector<AudioSlice>& inputs,
                                  double sampleRate, const juce::File& destination)
    {
        StagedAudio result;
        auto fail = [&](const char* reason) { result.error = reason; return result; };
        if (!std::isfinite(sampleRate) || sampleRate < 8000.0 || sampleRate > 384000.0
            || sampleRate != std::floor(sampleRate))
            return fail("Glue: invalid project sample rate");

        std::vector<Region> regions;
        regions.reserve(inputs.size());
        int channels = 1;
        for (const auto& input : inputs)
        {
            regions.push_back(input.region);
            if (!input.audio || input.audio->sampleRate != sampleRate)
                return fail("Glue: a rendered source is missing or has a different sample rate");
            const auto& b = input.audio->getBufferRef();
            if (b.getNumChannels() < 1 || b.getNumChannels() > 2
                || input.firstSample < 0 || input.firstSample > b.getNumSamples()
                || input.region.length <= 0
                || input.region.length > b.getNumSamples() - input.firstSample)
                return fail("Glue: invalid rendered source bounds");
            channels = std::max(channels, b.getNumChannels());
        }

        // Bound RIFF size and disk use; memory stays O(block size).
        const auto maxFrames = std::min<std::int64_t>(
            static_cast<std::int64_t>(sampleRate * 1800.0),
            (static_cast<std::int64_t>(1) << 30) / (4 * channels));
        result.plan = makePlan(regions, maxFrames);
        if (!result.plan.valid()) return fail("Glue: unsafe selection or duration");

        const auto parent = destination.getParentDirectory();
        if (destination.getFileExtension().toLowerCase() != ".wav"
            || destination.exists() || (!parent.isDirectory() && !parent.createDirectory()))
            return fail("Glue: output unavailable");
        const auto temporary = parent.getChildFile(".glue-" + juce::Uuid().toString() + ".part");
        struct RemoveTemporary
        {
            juce::File file;
            ~RemoveTemporary() { file.deleteFile(); }
        } cleanup{temporary};

        juce::WavAudioFormat wav;
        auto stream = std::unique_ptr<juce::OutputStream>(temporary.createOutputStream());
        if (!stream) return fail("Glue: cannot create temporary audio");
        auto writer = wav.createWriterFor(stream, juce::AudioFormatWriter::Options{}
            .withSampleRate(sampleRate).withNumChannels(channels).withBitsPerSample(32));
        if (!writer) return fail("Glue: cannot create 32-bit WAV encoder");

        constexpr int blockSize = 4096;
        juce::AudioBuffer<float> block(channels, blockSize);
        auto fill = [&](std::int64_t position, int n)
        {
            for (int ch = 0; ch < channels; ++ch)
                if (!renderBlock(result.plan, position, block.getWritePointer(ch), n,
                    [&](std::size_t index, std::int64_t local, float* dst, std::int64_t count)
                    {
                        const auto& input = inputs[index];
                        if (input.silent) { std::fill_n(dst, count, 0.0f); return true; }
                        const auto& b = input.audio->getBufferRef();
                        const auto* src = b.getReadPointer(std::min(ch, b.getNumChannels() - 1),
                            static_cast<int>(input.firstSample + local));
                        for (std::int64_t s = 0; s < count; ++s)
                        {
                            if (!std::isfinite(src[s])) return false;
                            dst[s] = src[s];
                        }
                        return true;
                    })) return false;
            return true;
        };
        for (std::int64_t pos = 0; pos < result.plan.length; pos += blockSize)
        {
            const auto n = static_cast<int>(std::min<std::int64_t>(blockSize, result.plan.length - pos));
            if (!fill(pos, n) || !writer->writeFromAudioSampleBuffer(block, 0, n))
                return fail("Glue: rendering or writing failed");
        }
        writer.reset();

        // Reopen the exact bytes that a saved/reloaded project would see.
        // Refuse quantization, clipping, truncation, or a bad WAV header.
        {
            auto inputStream = temporary.createInputStream();
            if (!inputStream) return fail("Glue: cannot reopen staged audio");
            auto reader = std::unique_ptr<juce::AudioFormatReader>(
                wav.createReaderFor(inputStream.release(), true));
            if (!reader || reader->sampleRate != sampleRate
                || reader->numChannels != static_cast<unsigned int>(channels)
                || reader->lengthInSamples != result.plan.length)
                return fail("Glue: output metadata verification failed");
            juce::AudioBuffer<float> decoded(channels, blockSize);
            for (std::int64_t pos = 0; pos < result.plan.length; pos += blockSize)
            {
                const auto n = static_cast<int>(std::min<std::int64_t>(blockSize, result.plan.length - pos));
                if (!fill(pos, n) || !reader->read(&decoded, 0, n, pos, true, true))
                    return fail("Glue: output readback failed");
                for (int ch = 0; ch < channels; ++ch)
                    for (int s = 0; s < n; ++s)
                        if (decoded.getSample(ch, s) != block.getSample(ch, s))
                            return fail("Glue: WAV did not preserve exact sample values");
            }
        }

        if (destination.exists() || !temporary.moveFileTo(destination))
            return fail("Glue: could not publish verified audio");
        result.file = destination;
        result.success = true;
        return result;
    }
}

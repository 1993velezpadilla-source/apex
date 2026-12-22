#pragma once

#include "ApexNoteSegmentationCore.h"
#include "ApexPitchDetectionCore.h"
#include "ApexSibilantDetectorCore.h"
#include <cstdint>
#include <cstring>
#include <memory>

namespace apex { namespace vocaltune {

// Immutable, offline-only results of analysing one mono source with the default
// detector settings. No editor, PCM or mutable take state is retained here.
struct ApexTuneSourceScan
{
    using Ptr = std::shared_ptr<const ApexTuneSourceScan>;

    ApexTuneAnalysis analysis;
    std::vector<ApexTuneNote> originalNotes;
    std::vector<ApexSibilantRegion> sibilants;

    // Background worker only. Always validate decoded PCM: different takes can
    // have no file metadata, or reuse a path, length and modification time.
    static Ptr acquire (const juce::File& file, const std::vector<float>& samples,
                        double rate, const Ptr& prior, const std::atomic<bool>* cancel = nullptr)
    {
        if (cancel && cancel->load (std::memory_order_relaxed)) return {};
        const auto pcm = fingerprint (samples);
        if (prior && prior->source == file && prior->analysis.sampleRate == rate
            && static_cast<size_t> (prior->analysis.numSourceSamples) == samples.size()
            && prior->pcmFingerprint == pcm)
            return prior;

        auto scan = std::make_shared<ApexTuneSourceScan>();
        scan->source = file;
        scan->pcmFingerprint = pcm;
        ApexPitchDetectionCore::Params params;
        params.cancel = cancel;
        scan->analysis = ApexPitchDetectionCore::analyzeOffline (
            samples.data(), static_cast<int> (samples.size()), rate, params);
        if (cancel && cancel->load (std::memory_order_relaxed)) return {};
        scan->originalNotes = ApexNoteSegmentationCore::segment (scan->analysis);
        scan->sibilants = ApexSibilantDetectorCore::detect (scan->analysis);
        ApexSibilantDetectorCore::markOverlappingNotes (scan->originalNotes, scan->sibilants);
        return scan;
    }

private:
    juce::File source;
    std::uint64_t pcmFingerprint = 0;

    static std::uint64_t fingerprint (const std::vector<float>& samples) noexcept
    {
        // Hash float words without aliasing or normalizing differences.
        std::uint64_t hash = 14695981039346656037ULL;
        for (const auto& sample : samples)
        {
            std::uint32_t word;
            static_assert (sizeof (word) == sizeof (sample));
            std::memcpy (&word, &sample, sizeof (word));
            hash = (hash ^ word) * 1099511628211ULL;
        }
        return hash;
    }
};

}} // namespace apex::vocaltune

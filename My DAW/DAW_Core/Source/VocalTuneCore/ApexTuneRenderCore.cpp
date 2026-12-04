// =============================================================================
//  ApexTuneRenderCore.cpp
//  See header. Drives SignalSmith Stretch with per-block pitch + formant,
//  then crossfades against dry source in sibilant regions.
//
//  Drop-in: Source/VocalTuneCore/ApexTuneRenderCore.cpp
// =============================================================================

#include "ApexTuneRenderCore.h"
#include "ApexPitchCurveCore.h"
#include "ApexFormantCore.h"
#include "ApexTuneTimeMapCore.h"

// -----------------------------------------------------------------------------
//  SignalSmith Stretch integration.
//  If your include path differs, adjust this single line. The rest of the
//  SignalSmith API surface is isolated below in renderThroughStretcher().
// -----------------------------------------------------------------------------
#include "signalsmith-stretch.h"

#include <algorithm>
#include <cmath>

namespace apex { namespace vocaltune {

namespace
{
    using SmithStretch = signalsmith::stretch::SignalsmithStretch<float>;

    // -------------------------------------------------------------------------
    // Linear interpolation of a per-control-hop float curve at a sample pos.
    // -------------------------------------------------------------------------
    float sampleControlFloat (const std::vector<float>& curve,
                              int controlHopSamples,
                              int64_t samplePos)
    {
        if (curve.empty() || controlHopSamples <= 0) return 0.0f;

        const float posF = (float) samplePos / (float) controlHopSamples;
        const int   i0   = juce::jlimit (0, (int) curve.size() - 1, (int) std::floor (posF));
        const int   i1   = juce::jlimit (0, (int) curve.size() - 1, i0 + 1);
        const float frac = posF - (float) i0;

        return curve[(size_t) i0] * (1.0f - frac) + curve[(size_t) i1] * frac;
    }

    // -------------------------------------------------------------------------
    // Same for the pitch curve (which carries ratio + voiced flag).
    // We only interpolate the ratio -- voiced is a discrete flag and we just
    // take the nearest control point's voicing state.
    // -------------------------------------------------------------------------
    float sampleControlRatio (const std::vector<ApexPitchCurveCore::CurvePoint>& curve,
                              int controlHopSamples,
                              int64_t samplePos)
    {
        if (curve.empty() || controlHopSamples <= 0) return 1.0f;

        const float posF = (float) samplePos / (float) controlHopSamples;
        const int   i0   = juce::jlimit (0, (int) curve.size() - 1, (int) std::floor (posF));
        const int   i1   = juce::jlimit (0, (int) curve.size() - 1, i0 + 1);
        const float frac = posF - (float) i0;

        return curve[(size_t) i0].ratio * (1.0f - frac)
             + curve[(size_t) i1].ratio * frac;
    }

    // -------------------------------------------------------------------------
    // Pass the source through SignalSmith with per-block ratio + formant
    // updates. Returns a sample-aligned output buffer (same length as input).
    //
    // ADJUST HERE if your SignalSmith API differs. Calls used:
    //   presetDefault(channels, sampleRate)
    //   reset()
    //   inputLatency()
    //   setTransposeFactor(float)
    //   setFormantSemitones(float)  -- only if preserveFormants && nonzero
    //   process(inputs, inputSamples, outputs, outputSamples)
    // -------------------------------------------------------------------------
    std::vector<float> renderThroughStretcher
        (const float*                                          source,
         int                                                   numSamples,
         double                                                sampleRate,
         const std::vector<ApexPitchCurveCore::CurvePoint>&    pitchCurve,
         const std::vector<float>&                             formantCurve,
         int                                                   controlHopSamples,
         int                                                   blockSize,
         bool                                                  preserveFormants)
    {
        std::vector<float> wet ((size_t) numSamples, 0.0f);
        if (numSamples <= 0) return wet;

        SmithStretch stretch;
        stretch.presetDefault (1, (float) sampleRate);
        stretch.reset();

        const int inputLatency = stretch.inputLatency();
        const int latency = inputLatency + stretch.outputLatency();

        // Offline output sample zero is stream output sample `latency`.
        // Priming with zeros does not remove a delay: feed the source first,
        // drain the entire pending tail, then retain exactly the aligned span.
        // Scratch belongs to this worker, never to the realtime callback.
        std::vector<float> input ((size_t) blockSize, 0.0f);
        std::vector<float> output ((size_t) blockSize, 0.0f);
        const int64_t streamEnd = (int64_t) numSamples + latency;
        for (int64_t pos = 0; pos < streamEnd;)
        {
            const int thisBlock = (int) std::min<int64_t> (blockSize, streamEnd - pos);
            std::fill (input.begin(), input.end(), 0.0f);
            if (pos < numSamples)
            {
                const int available = (int) std::min<int64_t> (thisBlock, numSamples - pos);
                std::copy_n (source + pos, available, input.data());
            }

            // Signalsmith centres its control at input time - inputLatency.
            // Both pre-roll and drain hold the closest valid endpoint value.
            const int64_t evalPos = juce::jlimit<int64_t>
                (0, numSamples - 1, pos - inputLatency + thisBlock / 2);
            const float ratio = sampleControlRatio (pitchCurve, controlHopSamples, evalPos);
            stretch.setTransposeFactor (juce::jlimit (0.25f, 4.0f, ratio));
            if (preserveFormants)
            {
                const float formant = sampleControlFloat (formantCurve, controlHopSamples, evalPos);
                stretch.setFormantSemitones (juce::jlimit (-12.0f, 12.0f, formant));
            }

            const float* inPtr[1] = { input.data() };
            float* outPtr[1] = { output.data() };
            stretch.process (inPtr, thisBlock, outPtr, thisBlock);
            const int64_t copyStart = std::max<int64_t> (pos, latency);
            const int64_t copyEnd = std::min<int64_t> (pos + thisBlock, streamEnd);
            if (copyEnd > copyStart)
                std::copy_n (output.data() + (copyStart - pos),
                             (size_t) (copyEnd - copyStart),
                             wet.data() + (copyStart - latency));
            pos += thisBlock;
        }

        return wet;
    }

    // A second offline pass keeps note controls/protected consonants in their
    // original source domain. No time edit means no extra spectral processing.
    // Seek by inputLatency, consume the inverse map at absolute output endpoints
    // (no accumulating block rounding), then drain outputLatency with flush.
    bool applyTimeMap(std::vector<float>& audio, double rate,
                      const std::vector<ApexTuneTimeAnchor>& map, int blockSize)
    {
        if (ApexTuneTimeMapCore::identity(map)) return true;
        const int count = (int)audio.size();
        SmithStretch stretch;
        stretch.presetDefault(1, (float)rate);
        stretch.reset();
        const int pre = stretch.inputLatency(), post = stretch.outputLatency();
        std::vector<float> input((size_t)std::max(pre, blockSize*4+2), 0.0f);
        std::vector<float> output((size_t)std::max(post, blockSize), 0.0f);
        std::vector<float> timed(audio.size(), 0.0f);
        std::copy_n(audio.data(), std::min(count, pre), input.data());
        const float* in[1] = {input.data()}; float* out[1] = {output.data()};
        stretch.seek(in, pre, (float)(ApexTuneTimeMapCore::toSource(map, 1.0)));
        auto retain = [&](int64_t streamStart, int frames)
        {
            const int64_t start = std::max<int64_t>(streamStart, post);
            const int64_t end = std::min<int64_t>(streamStart+frames, (int64_t)post+count);
            if (end > start)
                std::copy_n(output.data()+(start-streamStart), (size_t)(end-start), timed.data()+(start-post));
        };
        int64_t consumed = 0;
        for (int pos = 0; pos < count;)
        {
            const int frames = std::min(blockSize, count-pos);
            const int64_t end = (int64_t)std::llround(ApexTuneTimeMapCore::toSource(map, double(pos)+frames));
            const int take = (int)(end-consumed);
            if (take < 0 || take > (int)input.size()) return false;
            std::fill(input.begin(), input.end(), 0.0f);
            const int64_t begin = consumed+pre;
            if (begin < count)
                std::copy_n(audio.data()+begin, (size_t)std::min<int64_t>(take, count-begin), input.data());
            stretch.process(in, take, out, frames);
            retain(pos, frames);
            consumed = end;
            pos += frames;
        }
        const auto& last = map.back(); const auto& before = map[map.size()-2];
        const float tailRate = (float)double(last.sourceSample-before.sourceSample) / (float)double(last.outputSample-before.outputSample);
        stretch.flush(out, post, tailRate);
        retain(count, post);
        if (!std::all_of(timed.begin(), timed.end(), [](float x) {return std::isfinite(x);})) return false;
        audio = std::move(timed);
        return true;
    }

    // -------------------------------------------------------------------------
    // Raised-cosine ramp from `from` to `to` over `len` samples, inclusive
    // of `to` at index len-1.
    // -------------------------------------------------------------------------
    void writeRaisedCosineRamp (std::vector<float>& buf,
                                int                 startIdx,
                                int                 len,
                                float               fromVal,
                                float               toVal)
    {
        if (len <= 0) return;
        const int N = (int) buf.size();

        for (int i = 0; i < len; ++i)
        {
            const int idx = startIdx + i;
            if (idx < 0 || idx >= N) continue;

            const float t = (float) i / (float) juce::jmax (1, len - 1);
            // raised cosine: 0.5 * (1 - cos(pi * t)) -> 0..1 smoothly
            const float w = 0.5f * (1.0f - std::cos (juce::MathConstants<float>::pi * t));
            // Overlapping protection regions combine by union: a later ramp
            // must never overwrite an already dry consonant from another region.
            buf[(size_t) idx] = std::min (buf[(size_t) idx], fromVal + (toVal - fromVal) * w);
        }
    }

    // -------------------------------------------------------------------------
    // Sample-rate dry/wet mix curve. 1.0 = wet, 0.0 = dry. Sibilant regions
    // are pushed to 0.0 with raised-cosine ramps on each edge.
    // -------------------------------------------------------------------------
    std::vector<float> buildMixCurve (int                                     numSamples,
                                      const std::vector<ApexSibilantRegion>&  sibilants,
                                      double                                  sampleRate,
                                      float                                   fadeMs)
    {
    std::vector<float> mix ((size_t) numSamples, 1.0f);    // default: wet
    if (numSamples <= 0 || sampleRate <= 0.0) return mix;

    const int fadeSamples = juce::jmax (1, (int) std::round (fadeMs * 0.001f * (float) sampleRate));

    for (const auto& r : sibilants)
    {
        if (r.endSample <= r.startSample || r.endSample <= 0 || r.startSample >= numSamples)
            continue;
        const int s = (int) std::max<int64_t> (0, r.startSample);
        const int e = (int) std::min<int64_t> (numSamples - 1, r.endSample - 1);

        // Inside region: dry (0.0).
        for (int i = s; i <= e; ++i) mix[(size_t) i] = 0.0f;

        // Ramp in (1 -> 0) before s.
        writeRaisedCosineRamp (mix, s - fadeSamples, fadeSamples, 1.0f, 0.0f);
        // Ramp out (0 -> 1) after e.
        writeRaisedCosineRamp (mix, e + 1,           fadeSamples, 0.0f, 1.0f);
    }

    return mix;
    }
} // anonymous namespace

// -----------------------------------------------------------------------------
ApexTuneRenderCore::Result
ApexTuneRenderCore::renderClipMono (const float*                            source,
                                    int                                     numSamples,
                                    double                                  sampleRate,
                                    const ApexTuneAnalysis&                 analysis,
                                    const std::vector<ApexTuneNote>&        notes,
                                    const std::vector<ApexSibilantRegion>&  sibilants,
                                    const Params&                           params)
{
    Result result;
    result.sampleRate = sampleRate;

    if (source == nullptr || numSamples <= 0 || ! std::isfinite (sampleRate) || sampleRate <= 0.0)
    {
        result.errorMessage = "Invalid source buffer.";
        return result;
    }
    // A failed worker render must not publish poisoned PCM over a valid cache.
    if (! std::all_of (source, source + numSamples, [] (float x) { return std::isfinite (x); }))
    {
        result.errorMessage = "Source contains non-finite audio.";
        return result;
    }
    if (! std::isfinite (params.sibilantFadeMs) || params.sibilantFadeMs < 0.0f)
    {
        result.errorMessage = "Invalid consonant fade duration.";
        return result;
    }
    if (!ApexTuneTimeMapCore::valid(params.timeAnchors, numSamples))
    {
        result.errorMessage = "Invalid vocal timing map.";
        return result;
    }
    if (analysis.hopSamples <= 0 || analysis.frames.empty())
    {
        // Nothing to render -- return dry source unchanged.
        result.audio.assign (source, source + numSamples);
        result.success = applyTimeMap(result.audio, sampleRate, params.timeAnchors,
                                     juce::jlimit(32, 8192, params.processingBlockSize));
        if (!result.success) { result.audio.clear(); result.errorMessage = "Timing render failed."; }
        return result;
    }

    // -------------------------------------------------------------------------
    // 1. Build the three control curves.
    // -------------------------------------------------------------------------
    ApexPitchCurveCore::Params pitchP;
    pitchP.controlHopSamples = analysis.hopSamples;
    const auto pitchCurve   = ApexPitchCurveCore::buildCurve (analysis, notes, pitchP);

    ApexFormantCore::Params formantP;
    formantP.controlHopSamples = analysis.hopSamples;
    const auto formantCurve = ApexFormantCore::buildFormantCurve (analysis, notes, formantP);
    const auto gainCurve    = ApexFormantCore::buildGainCurve    (analysis, notes, formantP);

    const bool validCurves = std::all_of (pitchCurve.begin(), pitchCurve.end(),
        [] (const auto& point) { return std::isfinite (point.ratio) && point.ratio > 0; })
        && std::all_of (formantCurve.begin(), formantCurve.end(), [] (float x) { return std::isfinite (x); })
        && std::all_of (gainCurve.begin(), gainCurve.end(), [] (float x) { return std::isfinite (x); });
    if (! validCurves)
    {
        result.errorMessage = "Invalid note control curve.";
        return result;
    }

    // -------------------------------------------------------------------------
    // 2. Run source through SignalSmith with per-block ratio + formant.
    // -------------------------------------------------------------------------
    const bool needsSpectral = std::any_of (pitchCurve.begin(), pitchCurve.end(),
        [] (const auto& point) { return std::abs (point.ratio - 1.0f) > 1.0e-6f; })
        || (params.preserveFormants && std::any_of (formantCurve.begin(), formantCurve.end(),
            [] (float value) { return std::abs (value) > 1.0e-6f; }));
    const auto wet = needsSpectral
        ? renderThroughStretcher (source, numSamples, sampleRate,
                                  pitchCurve, formantCurve, analysis.hopSamples,
                                  juce::jlimit (32, 8192, params.processingBlockSize), params.preserveFormants)
        : std::vector<float>{};

    if (needsSpectral && (int) wet.size() != numSamples)
    {
        result.errorMessage = "Stretcher output length mismatch.";
        return result;
    }

    // -------------------------------------------------------------------------
    // 3. Build sample-rate dry/wet mix curve.
    // -------------------------------------------------------------------------
    const auto mixCurve = buildMixCurve (numSamples, sibilants,
                                         sampleRate, params.sibilantFadeMs);

    // -------------------------------------------------------------------------
    // 4. Final mix + per-note gain.
    // -------------------------------------------------------------------------
    result.audio.assign ((size_t) numSamples, 0.0f);
    for (int i = 0; i < numSamples; ++i)
    {
        const float m       = mixCurve[(size_t) i];
        // Preserve dry PCM exactly for neutral edits and protected consonants.
        // Gain-only changes still apply below, without spectral coloration.
        const float mixed = ! needsSpectral || m <= 0.0f ? source[i]
                          : m >= 1.0f ? wet[(size_t) i]
                          : m * wet[(size_t) i] + (1.0f - m) * source[i];
        const float gain    = sampleControlFloat (gainCurve, analysis.hopSamples, (int64_t) i);
        const float value = mixed * gain;
        if (! std::isfinite (value))
        {
            result.audio.clear();
            result.errorMessage = "Render produced non-finite audio.";
            return result;
        }
        result.audio[(size_t) i] = value;
    }

    result.success = applyTimeMap(result.audio, sampleRate, params.timeAnchors,
                                 juce::jlimit(32, 8192, params.processingBlockSize));
    if (!result.success) { result.audio.clear(); result.errorMessage = "Timing render failed."; }
    return result;
}

}} // namespace apex::vocaltune

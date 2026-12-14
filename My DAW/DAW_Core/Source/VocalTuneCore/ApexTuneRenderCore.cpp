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
         bool                                                  preserveFormants,
         const ApexTuneAnalysis&                               analysis)
    {
        std::vector<float> wet ((size_t) numSamples, 0.0f);
        if (numSamples <= 0) return wet;

        SmithStretch stretch;
        stretch.presetDefault (1, (float) sampleRate);
        stretch.reset();

        const int latency = stretch.inputLatency() + stretch.outputLatency();
        std::vector<float> padded ((size_t) numSamples + latency, 0.0f);
        std::copy (source, source + numSamples, padded.begin());
        std::vector<float> rendered (padded.size(), 0.0f);
        int pos = 0;
        while (pos < (int) padded.size())
        {
            const int count = juce::jmin (blockSize, (int) padded.size() - pos);
            const int64_t evalPos = juce::jlimit<int64_t> (0, numSamples - 1, (int64_t) pos + count / 2 - stretch.inputLatency());
            const float ratio = sampleControlRatio (pitchCurve, controlHopSamples, evalPos);
            stretch.setTransposeFactor (juce::jlimit (0.25f, 4.0f, ratio));
            const float formant = preserveFormants ? sampleControlFloat (formantCurve, controlHopSamples, evalPos) : 0.0f;
            stretch.setFormantSemitones (juce::jlimit (-12.0f, 12.0f, formant), preserveFormants);
            const auto frameIndex = juce::jlimit (0, (int) analysis.frames.size() - 1, (int) (evalPos / analysis.hopSamples));
            const auto& frame = analysis.frames[(size_t) frameIndex];
            stretch.setFormantBase (preserveFormants && frame.voiced && frame.f0Hz > 0.0f ? frame.f0Hz / (float) sampleRate : 0.0f);
            const float* inPtr[1] = { padded.data() + pos };
            float* outPtr[1] = { rendered.data() + pos };
            stretch.process (inPtr, count, outPtr, count);
            pos += count;
        }
        std::copy_n (rendered.begin() + latency, numSamples, wet.begin());
        return wet;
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
            buf[(size_t) idx] = fromVal + (toVal - fromVal) * w;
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
        const int s = (int) juce::jlimit<int64_t> (0, numSamples, r.startSample);
        const int end = (int) juce::jlimit<int64_t> (0, numSamples, r.endSample);
        if (end <= s) continue;

        // Keep the original signal inside the consonant. Extending either
        // crossfade into the edited vowel reintroduces its original pitch.
        const int ramp = juce::jmin (fadeSamples, (end - s) / 2);
        std::fill (mix.begin() + s, mix.begin() + end, 0.0f);
        if (s > 0)
            writeRaisedCosineRamp (mix, s, ramp, 1.0f, 0.0f);
        if (end < numSamples)
            writeRaisedCosineRamp (mix, end - ramp, ramp, 0.0f, 1.0f);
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

    if (source == nullptr || numSamples <= 0 || sampleRate <= 0.0)
    {
        result.errorMessage = "Invalid source buffer.";
        return result;
    }
    if (analysis.hopSamples <= 0 || analysis.frames.empty())
    {
        // Nothing to render -- return dry source unchanged.
        result.audio.assign (source, source + numSamples);
        result.success = true;
        return result;
    }

    // -------------------------------------------------------------------------
    // 1. Build the three control curves.
    // -------------------------------------------------------------------------
    ApexPitchCurveCore::Params pitchP;
    pitchP.controlHopSamples = analysis.hopSamples;
    auto pitchCurve = ApexPitchCurveCore::buildCurve (analysis, notes, pitchP);
    // A windowed shifter also uses nearby control points. Returning to unison
    // inside a protected consonant can bring back the vowel's original F0
    // before the dry consonant starts or after the next vowel begins.
    const int pointCount = (int) pitchCurve.size();
    for (const auto& region : sibilants)
    {
        const int first = (int) juce::jlimit<int64_t> (0, pointCount, region.startSample / analysis.hopSamples);
        const int end = (int) juce::jlimit<int64_t> (0, pointCount,
            region.endSample > 0 ? 1 + (region.endSample - 1) / analysis.hopSamples : 0);
        if (end <= first) continue;
        const bool leftVoiced = first > 0 && pitchCurve[(size_t)first - 1].voiced;
        const bool rightVoiced = end < pointCount && pitchCurve[(size_t)end].voiced;
        if (!leftVoiced && !rightVoiced) continue;
        const float left = pitchCurve[(size_t)(leftVoiced ? first - 1 : end)].ratio;
        const float right = rightVoiced ? pitchCurve[(size_t)end].ratio : left;
        for (int i = first; i < end; ++i)
            if (!pitchCurve[(size_t)i].voiced)
                pitchCurve[(size_t)i].ratio = juce::jmap ((float)(i - first + 1) / (end - first + 1), left, right);
    }

    ApexFormantCore::Params formantP;
    formantP.controlHopSamples = analysis.hopSamples;
    const auto formantCurve = ApexFormantCore::buildFormantCurve (analysis, notes, formantP);
    const auto gainCurve    = ApexFormantCore::buildGainCurve    (analysis, notes, formantP);

    // -------------------------------------------------------------------------
    // 2. Run source through SignalSmith with per-block ratio + formant.
    // -------------------------------------------------------------------------
    const bool neutralPitch = std::all_of (pitchCurve.begin(), pitchCurve.end(), [] (const auto& point) { return std::abs (point.ratio - 1.0f) < 1.0e-6f; });
    const bool neutralFormant = !params.preserveFormants || std::all_of (formantCurve.begin(), formantCurve.end(), [] (float v) { return std::abs (v) < 1.0e-6f; });
    const auto wet = (neutralPitch && neutralFormant) ? std::vector<float> (source, source + numSamples) : renderThroughStretcher (source, numSamples, sampleRate,
                                             pitchCurve, formantCurve,
                                             analysis.hopSamples,
                                             juce::jmax (32, params.processingBlockSize),
                                             params.preserveFormants, analysis);

    if ((int) wet.size() != numSamples)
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
        const float mixed   = m * wet[(size_t) i] + (1.0f - m) * source[i];
        const float gain    = sampleControlFloat (gainCurve, analysis.hopSamples, (int64_t) i);
        result.audio[(size_t) i] = mixed * gain;
    }

    result.success = true;
    return result;
}

}} // namespace apex::vocaltune

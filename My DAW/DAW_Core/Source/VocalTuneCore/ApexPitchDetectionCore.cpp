// =============================================================================
//  ApexPitchDetectionCore.cpp
//  YIN pitch detection -- implementation.
//
//  Drop-in: Source/VocalTuneCore/ApexPitchDetectionCore.cpp
// =============================================================================

#include "../UtilityCore/PluginDspPolicy.h"
#include "ApexPitchDetectionCore.h"

namespace apex { namespace vocaltune {

// -----------------------------------------------------------------------------
float ApexPitchDetectionCore::parabolicInterp (float yLeft, float yCenter, float yRight) noexcept
{
    const float denom = (yLeft - 2.0f * yCenter + yRight);
    if (std::abs (denom) < 1.0e-9f) return 0.0f;
    return 0.5f * (yLeft - yRight) / denom;
}

// -----------------------------------------------------------------------------
float ApexPitchDetectionCore::yinFrameHz (const float* frame,
                                          int          frameSize,
                                          double       sampleRate,
                                          int          tauMin,
                                          int          tauMax,
                                          float        threshold,
                                          float&       outConf)
{
    outConf = 0.0f;

    const int W = frameSize - tauMax;
    if (W <= 0) return 0.0f;

    // -------------------------------------------------------------------------
    // Step 1: difference function d(tau) = sum_{j=0..W-1} (x[j] - x[j+tau])^2
    // -------------------------------------------------------------------------
    // GCC can contract the fused loop differently on FMA targets.
   #if APEX_DSP_OPTIMIZED && (defined(__clang__) || (!defined(__FMA__) && !defined(__ARM_FEATURE_FMA)))
    // A first dip is final as soon as its right neighbour stops falling.
    // Preserve scalar summation order on ARM as well. Later differences
    // cannot affect the selected minimum or either interpolation neighbour.
    float runningSum = 0.0f;
    float before = 1.0f, current = 1.0f, next = 1.0f;
    int chosenTau = -1;
    // Four independent lags reuse the same input sample. Keep each
    // scalar reduction in the original order, including its final
    // partial group. Test the normalized dips strictly one at a time.
    float sums[4]{};
    int lane = 4;
    for (int tau = 1; tau <= tauMax; ++tau)
    {
        if (lane == 4)
        {
            lane = 0;
            if (tauMax - tau >= 3)
            {
                float s0 = 0, s1 = 0, s2 = 0, s3 = 0;
                for (int j = 0; j < W; ++j)
                {
                    const float x = frame[j];
                    const float d0 = x - frame[j + tau];
                    const float d1 = x - frame[j + tau + 1];
                    const float d2 = x - frame[j + tau + 2];
                    const float d3 = x - frame[j + tau + 3];
                    s0 += d0 * d0;
                    s1 += d1 * d1;
                    s2 += d2 * d2;
                    s3 += d3 * d3;
                }
                sums[0] = s0;
                sums[1] = s1;
                sums[2] = s2;
                sums[3] = s3;
            }
            else
            {
                for (int k = 0; k <= tauMax - tau; ++k)
                {
                    float v = 0;
                    for (int j = 0; j < W; ++j)
                    {
                        const float d = frame[j] - frame[j + tau + k];
                        v += d * d;
                    }
                    sums[k] = v;
                }
            }
        }
        const float sum = sums[lane++];
        runningSum += sum;
        next = runningSum > 1.0e-9f ? sum * (float) tau / runningSum : 1.0f;
        if (chosenTau >= 0 && ! (next < current)) break;
        before = current;
        current = next;
        if (tau >= tauMin && current < threshold) chosenTau = tau;
    }
    if (chosenTau < 0) return 0.0f;
    float refinedTau = (float) chosenTau;
    if (chosenTau < tauMax)
        refinedTau += parabolicInterp (before, current, next);
    outConf = juce::jlimit (0.0f, 1.0f, 1.0f - current);
   #else
    std::vector<float> d ((size_t) (tauMax + 1), 0.0f);

    for (int tau = 1; tau <= tauMax; ++tau)
    {
        float sum = 0.0f;
        for (int j = 0; j < W; ++j)
        {
            const float diff = frame[j] - frame[j + tau];
            sum += diff * diff;
        }
        d[(size_t) tau] = sum;
    }

    // -------------------------------------------------------------------------
    // Step 2: cumulative mean normalized difference function d'(tau).
    //   d'(tau) = d(tau) * tau / sum_{i=1..tau} d(i)
    //   d'(0)   = 1
    // -------------------------------------------------------------------------
    std::vector<float> dPrime ((size_t) (tauMax + 1), 1.0f);
    dPrime[0] = 1.0f;

    float runningSum = 0.0f;
    for (int tau = 1; tau <= tauMax; ++tau)
    {
        runningSum += d[(size_t) tau];
        dPrime[(size_t) tau] = (runningSum > 1.0e-9f)
            ? (d[(size_t) tau] * (float) tau / runningSum)
            : 1.0f;
    }

    // -------------------------------------------------------------------------
    // Step 3: absolute threshold. First tau >= tauMin where d'(tau) < threshold,
    //         then walk to the local minimum.
    // -------------------------------------------------------------------------
    int chosenTau = -1;
    for (int tau = tauMin; tau <= tauMax; ++tau)
    {
        if (dPrime[(size_t) tau] < threshold)
        {
            while (tau + 1 <= tauMax
                   && dPrime[(size_t) (tau + 1)] < dPrime[(size_t) tau])
            {
                ++tau;
            }
            chosenTau = tau;
            break;
        }
    }

    if (chosenTau < 0) return 0.0f;

    // -------------------------------------------------------------------------
    // Step 4: parabolic interpolation for sub-sample tau precision.
    // -------------------------------------------------------------------------
    float refinedTau = (float) chosenTau;
    if (chosenTau > 0 && chosenTau < tauMax)
    {
        refinedTau += parabolicInterp (dPrime[(size_t) (chosenTau - 1)],
                                       dPrime[(size_t)  chosenTau     ],
                                       dPrime[(size_t) (chosenTau + 1)]);
    }

    // Confidence proxy: 1 - d'(chosenTau). Higher = stronger periodicity.
    outConf = juce::jlimit (0.0f, 1.0f, 1.0f - dPrime[(size_t) chosenTau]);

   #endif
    return (refinedTau > 0.0f) ? (float) (sampleRate / refinedTau) : 0.0f;
}

// -----------------------------------------------------------------------------
ApexTuneAnalysis ApexPitchDetectionCore::analyzeOffline (const float* mono,
                                                         int          numSamples,
                                                         double       sampleRate,
                                                         const Params& p)
{
    ApexTuneAnalysis result;
    result.frameSize       = p.frameSize;
    result.hopSamples      = p.hopSamples;
    result.sampleRate      = sampleRate;
    result.numSourceSamples = numSamples;

    if (mono == nullptr || numSamples < p.frameSize || p.frameSize < 4 || p.hopSamples <= 0 || sampleRate <= 0.0)
        return result;

    const int tauMin = juce::jmax (2,                (int) std::floor (sampleRate / p.maxHz));
    const int tauMax = juce::jmin (p.frameSize / 2,  (int) std::ceil  (sampleRate / p.minHz));
    if (tauMin >= tauMax) return result;

    // Timestamp each observation at its hop, including the final partial hop.
    // At either clip edge reuse the closest complete analysis window.
    const int numFrames = 1 + (numSamples - 1) / p.hopSamples;
    result.frames.reserve ((size_t) numFrames);

   #if APEX_DSP_OPTIMIZED
    int previousStart = -1;
   #endif
    for (int i = 0; i < numFrames; ++i)
    {
        // A cancelled worker never publishes a partial analysis.
        if (p.cancel && p.cancel->load (std::memory_order_relaxed)) return {};
        const int    start = juce::jlimit (0, numSamples - p.frameSize, i * p.hopSamples - p.frameSize / 2);
       #if APEX_DSP_OPTIMIZED
        // Clamping at either edge repeats complete, identical input windows.
        if (i > 0 && start == previousStart)
        {
            result.frames.push_back (result.frames.back());
            continue;
        }
        previousStart = start;
       #endif
        const float* frame = mono + start;

        // -- Frame RMS in dBFS ------------------------------------------------
        float ss = 0.0f;
        for (int j = 0; j < p.frameSize; ++j) ss += frame[j] * frame[j];
        const float rms = std::sqrt (ss / (float) p.frameSize);
        const float dB  = 20.0f * std::log10 (rms + 1.0e-9f);

        ApexTuneFrame f;
        f.energyDb = dB;

        if (dB < p.voicedEnergyDb)
        {
            // Below energy gate -- treat as unvoiced silence/breath.
            f.f0Hz       = 0.0f;
            f.confidence = 0.0f;
            f.voiced     = false;
        }
        else
        {
            float conf = 0.0f;
            const float f0 = yinFrameHz (frame, p.frameSize, sampleRate,
                                         tauMin, tauMax, p.yinThreshold, conf);
            f.f0Hz       = f0;
            f.confidence = conf;
            f.voiced     = (f0 > 0.0f && conf >= p.voicedConfidence);
        }

        result.frames.push_back (f);
    }

    return result;
}

}} // namespace apex::vocaltune

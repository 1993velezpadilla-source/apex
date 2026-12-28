#pragma once
#include <JuceHeader.h>
#include <signalsmith-stretch.h>
#include <cmath>
#include <algorithm>
#include <array>
#include <vector>
#include <cstdint>

namespace ArrangementEditor {

struct ClipStartupSeekProfileForTests {
    int calls=0;
    int64_t ticks=0;
    int64_t samples=0;
};

struct ClipDirectBufferProfileForTests {
    int directCalls=0, bufferedCalls=0;
};

struct ClipPitchProcessParams {
    double pitchSemitones = 0.0;
    double fineTuneCents = 0.0;
    double formantSemitones = 0.0;
    bool preserveFormants = false;
    int sampleRate = 44100;
    int channels = 2;
    // Optional per-sample pitch ramp (semitones). When non-null, processBlock
    // updates targetFactor_ from rampData[s] each sample instead of using the
    // fixed pitchSemitones scalar — eliminates the block-boundary zipper artefact
    // on the non-demon ClipIndependentPitchCore path (Bug 40).
    const float* pitchRampData = nullptr;
    int pitchRampLength = 0;

    // Time stretch ratio. 1.0 = no stretch, >1.0 = clip longer,
    // <1.0 = clip shorter. SignalSmith handles this via asymmetric
    // input/output buffer sizes.
    double stretchRatio = 1.0;
    int startupPreRollSamples = 0;
    bool reuseConstantPitchFactorForTests = false;
    ClipStartupSeekProfileForTests* startupSeekProfileForTests = nullptr;
    // QA-only: reuse an exact consecutive ramp exponent; no quantization.
    bool reuseRepeatedRampFactorForTests = false;
    bool directBuffersForTests = false;
    ClipDirectBufferProfileForTests* directBufferProfileForTests = nullptr;

    double totalSemitones() const { return pitchSemitones + fineTuneCents / 100.0; }
    double pitchRatio() const { return std::pow(2.0, totalSemitones() / 12.0); }
    bool isActive() const { return std::abs(totalSemitones()) > 0.001; }
    bool isStretchActive() const { return std::abs(stretchRatio - 1.0) > 0.001; }
    bool needsProcessing() const { return isActive() || isStretchActive(); }
};

// ============================================================================
// ClipIndependentPitchCore — SignalSmith Stretch engine.
//
// Drop-in replacement for the previous STFT custom engine.
// Public interface is identical; only the DSP internals changed.
// Threading contract: audio thread only.
// ============================================================================
class ClipIndependentPitchCore {
public:
    ClipIndependentPitchCore() = default;

    void prepare(double newSampleRate, int newMaxBlockSize, int newMaxChannels)
    {
       #if JUCE_ANDROID && defined(APEX_LITE) && APEX_LITE
        resetRequired_ = true;
       #endif
        sampleRate_    = juce::jmax(1.0, newSampleRate);
        maxBlockSize_  = juce::jmax(1, newMaxBlockSize);
        maxChannels_   = juce::jmin(newMaxChannels, kMaxChannels);

        smoothingCoeff_   = computeSmoothingCoefficient();
        targetFactor_     = 1.0;
        smoothedFactor_   = 1.0;
        currentSemitones_ = 0.0;

        // scratchIn must hold up to maxBlockSize_ * 10 (worst case stretch=0.1)
        const size_t maxInputSize = (size_t)(maxBlockSize_ * 10);

        stereoStretcher_.presetDefault(maxChannels_, static_cast<float>(sampleRate_));
        maxInputPreRollSamples_ = juce::jmax(0, stereoStretcher_.outputSeekLength(10.0f));
        lastChans_ = maxChannels_;
        for (int ch = 0; ch < maxChannels_; ++ch)
        {
            scratchIn_[ch].resize(maxInputSize, 0.0f);
            scratchOut_[ch].resize((size_t)maxBlockSize_, 0.0f);
        }

        processingActive_  = false;
        bypassTailSamples_ = 0;
        activeInputLeadSamples_ = 0;
    }

    void reset()
    {
        stereoStretcher_.reset();
        for (int ch = 0; ch < maxChannels_; ++ch)
        {
            std::fill(scratchIn_[ch].begin(),  scratchIn_[ch].end(),  0.0f);
            std::fill(scratchOut_[ch].begin(), scratchOut_[ch].end(), 0.0f);
        }
        targetFactor_      = 1.0;
        smoothedFactor_    = 1.0;
        currentSemitones_  = 0.0;
        processingActive_  = false;
        bypassTailSamples_ = 0;
        activeInputLeadSamples_ = 0;
       #if JUCE_ANDROID && defined(APEX_LITE) && APEX_LITE
        resetRequired_ = false;
       #endif
    }

   #if JUCE_ANDROID && defined(APEX_LITE) && APEX_LITE
    // Only a completed reset of the entire core can establish this proof.
    // Even a bypass block or a direct sub-block call invalidates it.
    bool resetIfRequired()
    {
        if (!resetRequired_) return false;
        reset();
        return true;
    }
   #endif

    void processBlock(const float* const* input,
                      float* const*       output,
                      int numChannels,
                      int numSamples,
                      const ClipPitchProcessParams& params)
    {
       #if JUCE_ANDROID && defined(APEX_LITE) && APEX_LITE
        resetRequired_ = true;
       #endif
        const int chans = juce::jmin(numChannels, maxChannels_);
        if (chans != lastChans_)
        {
            stereoStretcher_.presetDefault(chans, static_cast<float>(sampleRate_));
            stereoStretcher_.reset();
            lastChans_ = chans;
            processingActive_ = false;
            activeInputLeadSamples_ = 0;
        }

        targetFactor_ = params.isActive() ? params.pitchRatio() : 1.0;
        const bool targetIsUnity   = isNearUnity(targetFactor_);
        const bool smoothedIsUnity = isNearUnity(smoothedFactor_);
        const bool stretchIsUnity  = !params.isStretchActive();

        // Fast bypass: neither pitch nor stretch active
        if (!processingActive_ && targetIsUnity && smoothedIsUnity && stretchIsUnity)
        {
            for (int ch = 0; ch < chans; ++ch)
                if (input[ch] != output[ch])
                    std::memcpy(output[ch], input[ch], sizeof(float) * (size_t)numSamples);
            return;
        }

        const float* processInput[kMaxChannels] = {};
        for (int ch = 0; ch < chans; ++ch)
            processInput[ch] = input[ch];

        if (!processingActive_)
        {
            startProcessing(input, chans, params);
            for (int ch = 0; ch < chans; ++ch)
                processInput[ch] += activeInputLeadSamples_;
        }

        // ── Smoother chain (Bug 40 fix preserved) ────────────────────────────
        // When a per-sample ramp arrives from PitchSmootherCore it is already
        // interpolated — bypass the internal 50ms smoother to avoid double-lag.
        const bool useRamp = (params.pitchRampData != nullptr
                              && params.pitchRampLength >= numSamples);

        RampFactorCache rampCache;
        const bool pitchInTransition = std::abs(targetFactor_ - smoothedFactor_) > 1.0e-3;
        if (!pitchInTransition)
        {
            const bool reuseFactor=params.reuseConstantPitchFactorForTests && !useRamp;
            const double fixedFactor=reuseFactor?std::pow(2.0,params.totalSemitones()/12.0):0.0;
            for (int s = 0; s < numSamples; ++s)
            {
                const double targetSt = useRamp
                    ? (double)params.pitchRampData[s] + params.fineTuneCents / 100.0
                    : params.totalSemitones();
                const double coeff = useRamp ? 1.0 : smoothingCoeff_;
                const double targetFac = reuseFactor ? fixedFactor : rampCache.factor(
                    targetSt, useRamp && params.reuseRepeatedRampFactorForTests);
                smoothedFactor_ += (targetFac - smoothedFactor_) * coeff;
            }
            currentSemitones_ = 12.0 * std::log2(juce::jmax(1e-6, smoothedFactor_));
        }

        // ── SignalSmith processing ────────────────────────────────────────────
        const double stretchRatio = juce::jmax(0.01, params.stretchRatio);
        const int inputSamples = juce::jmax(1,
            (int) std::llround((double) numSamples / stretchRatio));
        const int safeInputSamples = juce::jmin(inputSamples, (int) scratchIn_[0].size());

        // When a per-sample ramp is present it must be applied to the audio,
        // not just consumed into smoothedFactor_. The single-call path below
        // would discard every intermediate ramp value and step the transpose
        // once per block (zipper noise on automation curves). Sub-blocks apply
        // the ramp in 32-sample steps; a flat ramp is unaffected.
        if (pitchInTransition || useRamp)
        {
            processSubBlocks(processInput, output, chans, numSamples, safeInputSamples, params, useRamp);
        }
        else
        {
            stereoStretcher_.setTransposeSemitones(static_cast<float>(currentSemitones_));
            processBuffered(processInput, output, chans, 0, safeInputSamples, 0, numSamples, params);
        }

        // ── Deactivation when pitch returns to zero ───────────────────────────
        if (isNearUnity(smoothedFactor_))
        {
            if (bypassTailSamples_ <= 0)
                bypassTailSamples_ = latencySamples();
            else
            {
                --bypassTailSamples_;
                if (bypassTailSamples_ == 0)
                {
                    processingActive_ = false;
                    stereoStretcher_.reset();
                    activeInputLeadSamples_ = 0;
                }
            }
        }
        else
        {
            bypassTailSamples_ = 0;
        }
    }

    // QA-only: run the exact startup operation before the measured callback.
    // Caller owns this core exclusively, must supply identical parameters and
    // advance the next input by the returned lead. No live graph integration.
    int prepareStartupSeekForTests(const float* const* input, int numChannels,
                                   const ClipPitchProcessParams& params)
    {
        if (processingActive_ || numChannels <= 0 || numChannels != lastChans_
            || numChannels > maxChannels_ || !params.needsProcessing()
            || params.startupPreRollSamples <= 0
            || params.startupPreRollSamples > maxInputPreRollSamples_)
            return 0;
       #if JUCE_ANDROID && defined(APEX_LITE) && APEX_LITE
        resetRequired_ = true;
       #endif
        startProcessing(input, numChannels, params);
        return activeInputLeadSamples_;
    }

    int latencySamples() const noexcept
    {
        return stereoStretcher_.inputLatency() + stereoStretcher_.outputLatency();
    }

    int requiredStartupPreRollSamples(double stretchRatio) const noexcept
    {
        if (processingActive_)
            return 0;
        const float playbackRate = static_cast<float>(1.0 / juce::jmax(0.01, stretchRatio));
        return juce::jlimit(0, maxInputPreRollSamples_,
            stereoStretcher_.outputSeekLength(playbackRate));
    }

    int activeInputLeadSamples() const noexcept { return activeInputLeadSamples_; }
    int maxInputPreRollSamples() const noexcept { return maxInputPreRollSamples_; }

    static int maxInputPreRollSamplesForSampleRate(double rate)
    {
        signalsmith::stretch::SignalsmithStretch<float> probe(0);
        probe.presetDefault(2, static_cast<float>(juce::jmax(1.0, rate)));
        return juce::jmax(0, probe.outputSeekLength(10.0f));
    }

    void processSubBlocks(const float* const* input, float* const* output, int chans,
                          int numSamples, int safeInputSamples,
                          const ClipPitchProcessParams& params, bool useRamp)
    {
       #if JUCE_ANDROID && defined(APEX_LITE) && APEX_LITE
        resetRequired_ = true;
       #endif
        constexpr int kPitchSubBlock = 32;
        const double stretchRatio = juce::jmax(0.01, params.stretchRatio);
        const bool reuseFactor=params.reuseConstantPitchFactorForTests && !useRamp;
        const double fixedFactor=reuseFactor?std::pow(2.0,params.totalSemitones()/12.0):0.0;
        RampFactorCache rampCache;
        int produced = 0;
        while (produced < numSamples)
        {
            const int chunk = juce::jmin(kPitchSubBlock, numSamples - produced);
            for (int s = 0; s < chunk; ++s)
            {
                const int rampIndex = produced + s;
                const double targetSt = useRamp
                    ? (double)params.pitchRampData[rampIndex] + params.fineTuneCents / 100.0
                    : params.totalSemitones();
                const double coeff = useRamp ? 1.0 : smoothingCoeff_;
                const double targetFac = reuseFactor ? fixedFactor : rampCache.factor(
                    targetSt, useRamp && params.reuseRepeatedRampFactorForTests);
                smoothedFactor_ += (targetFac - smoothedFactor_) * coeff;
            }
            currentSemitones_ = 12.0 * std::log2(juce::jmax(1e-6, smoothedFactor_));
            stereoStretcher_.setTransposeSemitones(static_cast<float>(currentSemitones_));

            const int subInputSamples = juce::jmax(1, (int)std::llround((double)chunk / stretchRatio));
            const int inputOffset = juce::jlimit(0, juce::jmax(0, safeInputSamples - subInputSamples),
                                                (int)std::llround((double)produced / stretchRatio));
            processBuffered(input, output, chans, inputOffset, subInputSamples, produced, chunk, params);
            produced += chunk;
        }
    }

    double getCurrentPitchFactor()    const noexcept { return smoothedFactor_; }
    double getCurrentPitchSemitones() const noexcept { return currentSemitones_; }

private:
    // Compare address ranges without relational comparison of unrelated
    // pointers or addition that could overflow the address representation.
    static bool disjoint(const float* a, int na, const float* b, int nb) noexcept
    {
        if (!a || !b || na <= 0 || nb <= 0) return false;
        const auto x=reinterpret_cast<std::uintptr_t>(a);
        const auto y=reinterpret_cast<std::uintptr_t>(b);
        const auto ax=static_cast<std::uint64_t>(na)*sizeof(float);
        const auto by=static_cast<std::uint64_t>(nb)*sizeof(float);
        return x<y ? static_cast<std::uint64_t>(y-x)>=ax
                   : static_cast<std::uint64_t>(x-y)>=by;
    }

    void processBuffered(const float* const* input, float* const* output,
                         int chans, int inputOffset, int inputCount,
                         int outputOffset, int outputCount,
                         const ClipPitchProcessParams& params)
    {
        const float* inArrays[kMaxChannels] = {};
        float* outArrays[kMaxChannels] = {};
        bool direct=params.directBuffersForTests && chans>0
                    && inputCount>0 && outputCount>0;
        if(direct)
        {
            for(int c=0;c<chans;++c)
            {
                inArrays[c]=input[c]+inputOffset;
                outArrays[c]=output[c]+outputOffset;
            }
            // SignalSmith may read input while writing output. Reject any
            // cross-channel input/output or output/output overlap.
            for(int c=0;c<chans&&direct;++c)
            {
                for(int j=0;j<chans&&direct;++j)
                    direct=disjoint(inArrays[j],inputCount,outArrays[c],outputCount);
                for(int j=0;j<c&&direct;++j)
                    direct=disjoint(outArrays[j],outputCount,outArrays[c],outputCount);
            }
        }
        auto* profile=params.directBufferProfileForTests;
        if(direct)
        {
            if(profile)++profile->directCalls;
            stereoStretcher_.process(inArrays,inputCount,outArrays,outputCount);
            return;
        }
        if(profile)++profile->bufferedCalls;
        for(int ch=0;ch<chans;++ch)
        {
            std::copy(input[ch]+inputOffset,input[ch]+inputOffset+inputCount,scratchIn_[ch].begin());
            inArrays[ch]=scratchIn_[ch].data();
            outArrays[ch]=scratchOut_[ch].data();
        }
        stereoStretcher_.process(inArrays,inputCount,outArrays,outputCount);
        for(int ch=0;ch<chans;++ch)
            std::copy(scratchOut_[ch].begin(),scratchOut_[ch].begin()+outputCount,output[ch]+outputOffset);
    }

    // Block-local memoization only. Keep the smoother and 32-sample DSP
    // cadence unchanged. Non-finite inputs always take the original pow path.
    struct RampFactorCache
    {
        double previous = 0.0, value = 1.0;
        bool valid = false;
        double factor(double semitones, bool enabled) noexcept
        {
            if (!enabled) return std::pow(2.0, semitones / 12.0);
            if (valid && semitones == previous) return value;
            value = std::pow(2.0, semitones / 12.0);
            previous = semitones;
            valid = std::isfinite(semitones);
            return value;
        }
    };

    void startProcessing(const float* const* input, int chans,
                         const ClipPitchProcessParams& params)
    {
        processingActive_ = true;
        for (int ch = 0; ch < chans; ++ch)
        {
            std::fill(scratchIn_[ch].begin(), scratchIn_[ch].end(), 0.0f);
            std::fill(scratchOut_[ch].begin(), scratchOut_[ch].end(), 0.0f);
        }
        const int preRollSamples = juce::jlimit(0, maxInputPreRollSamples_,
                                                 params.startupPreRollSamples);
        if (preRollSamples > 0)
        {
            const double initialSemitones = params.pitchRampData != nullptr
                && params.pitchRampLength > 0
                ? (double) params.pitchRampData[0] + params.fineTuneCents / 100.0
                : params.totalSemitones();
            stereoStretcher_.setTransposeSemitones(static_cast<float>(initialSemitones));
            auto* seekProfile=params.startupSeekProfileForTests;
            const auto seekStart=seekProfile?juce::Time::getHighResolutionTicks():0;
            stereoStretcher_.outputSeek(input, preRollSamples);
            if(seekProfile)
            {
                ++seekProfile->calls;
                seekProfile->samples+=preRollSamples;
                seekProfile->ticks+=juce::Time::getHighResolutionTicks()-seekStart;
            }
            activeInputLeadSamples_ = preRollSamples;
        }
        else
        {
            stereoStretcher_.reset();
            activeInputLeadSamples_ = 0;
        }
    }

    static constexpr int kMaxChannels = 8;

    bool isNearUnity(double factor) const noexcept
    {
        return std::abs(factor - 1.0) < 1.0e-4;
    }

    double computeSmoothingCoefficient() const noexcept
    {
        constexpr double tau = 0.050;
        return 1.0 - std::exp(-1.0 / juce::jmax(1.0, sampleRate_ * tau));
    }

    double sampleRate_       = 44100.0;
    int    maxBlockSize_     = 512;
    int    maxChannels_      = 2;
    double targetFactor_     = 1.0;
    double smoothedFactor_   = 1.0;
    double smoothingCoeff_   = 1.0;
    double currentSemitones_ = 0.0;
    int    activeInputLeadSamples_ = 0;
    int    maxInputPreRollSamples_ = 0;
    int    bypassTailSamples_= 0;
    bool   processingActive_ = false;
   #if JUCE_ANDROID && defined(APEX_LITE) && APEX_LITE
    bool   resetRequired_ = true; // owned by the same thread as DSP state
   #endif

    // SignalSmith Stretch — one multi-channel instance keeps stereo grains phase-locked.
    mutable signalsmith::stretch::SignalsmithStretch<float> stereoStretcher_;
    int lastChans_ = 0;

    // Scratch buffers (SignalSmith requires distinct in/out pointers)
    std::vector<float> scratchIn_[kMaxChannels];
    std::vector<float> scratchOut_[kMaxChannels];
};

} // namespace ArrangementEditor

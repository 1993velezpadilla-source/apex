#pragma once

// APEX Opto Leveler: original, clean-room optical-inspired model.
// Not an extracted or verified Teletronix / UAD algorithm. Calibration and
// blinded measurements are REQUIRED before any reference-accuracy claim.
// C++17 header-only, no allocations/locks in the audio callback.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace APEX::Compressor
{

struct OptoParameters
{
    double peakReduction = 0.0;  // 0..100, musical control, NOT calibrated dB
    double gainDb = 0.0;         // 0..+29 dB, wet branch only
    double mix = 1.0;            // 0=dry, 1=wet; phase aligned / zero latency
    double emphasis = 1.0;       // 0=maximum sidechain high-pass; 1=flat
    double colorDrive = 1.0;     // normalized saturation drive; not an LA-2A knob
    bool limit = false;          // false=Compress, true=Limit
    bool colorEnabled = true;    // analog-like output stage, bypassable for A/B
    bool bypass = false;         // returns unaltered dry samples
    int voicing = 1;             // 0=FAST, 1=CLASSIC, 2=SLOW: APEX-original tunings

    static OptoParameters sanitise (OptoParameters p) noexcept
    {
        if (! std::isfinite(p.peakReduction)) p.peakReduction = 0.0;
        if (! std::isfinite(p.gainDb)) p.gainDb = 0.0;
        if (! std::isfinite(p.mix)) p.mix = 1.0;
        if (! std::isfinite(p.emphasis)) p.emphasis = 1.0;
        if (! std::isfinite(p.colorDrive)) p.colorDrive = 1.0;
        p.peakReduction = std::clamp(p.peakReduction, 0.0, 100.0);
        p.gainDb = std::clamp(p.gainDb, 0.0, 29.0);
        p.mix = std::clamp(p.mix, 0.0, 1.0);
        p.emphasis = std::clamp(p.emphasis, 0.0, 1.0);
        p.colorDrive = std::clamp(p.colorDrive, 0.25, 4.0);
        p.voicing = std::clamp(p.voicing, 0, 2);
        return p;
    }
};

class ApexOptoLevelerCore final
{
public:
    void prepare (double sampleRate) noexcept
    {
        sampleRate_ = (std::isfinite(sampleRate) && sampleRate >= 8000.0)
                    ? sampleRate : 48000.0;
        latencySamples_ = zeroLatencyMode_ ? 0 : (sampleRate_ <= 48000.0 ? 87 : 119);
        detectorLookahead_ = 0;
        scLowpassCoeff_ = timeCoefficient(1.0 / (2.0 * 3.141592653589793 * 1500.0));
        scHighCutCoeff_ = timeCoefficient(1.0 / (2.0 * 3.141592653589793 * 24000.0));
        scBandLoCoeff_ = timeCoefficient(1.0 / (2.0 * 3.141592653589793 * 80.0));
        scBandHiCoeff_ = timeCoefficient(1.0 / (2.0 * 3.141592653589793 * 320.0));
        scBandGain_ = dbToGain(3.5) - 1.0;
        outHfCoeff_ = timeCoefficient(1.0 / (2.0 * 3.141592653589793 * 12000.0));
        outHfGain_ = dbToGain(1.6) - 1.0;
        outHfHiCoeff_ = timeCoefficient(1.0 / (2.0 * 3.141592653589793 * 8000.0));
        outHfHiGain_ = dbToGain(1.2) - 1.0;
        scEnvAttackCoeff_ = timeCoefficient(0.0005);
        scEnvReleaseCoeff_ = timeCoefficient(0.010);
        memoryAttackCoeff_ = timeCoefficient(1.75);
        memoryReleaseCoeff_ = timeCoefficient(12.0);
        releaseDriverCoeff_ = timeCoefficient(30.0 * 256.0);
        controlCoeff_ = timeCoefficient(0.005);
        updateBallistics();
        reset();
    }

    void reset() noexcept
    {
        fastReduction_ = slowReduction_ = compressionMemory_ = 0.0;
        releaseDriver_ = 0.0;
        releaseState_.fill (0.0);
#if defined(APEX_LITE) && APEX_LITE
        releaseAtRest_=true;
#endif
        scLowL_ = scLowR_ = 0.0;
        scHighCutL_ = scHighCutR_ = 0.0;
        scBandLoL_ = scBandLoR_ = scBandHiL_ = scBandHiR_ = 0.0;
        outHfL_ = outHfR_ = 0.0;
        outHfHiL_ = outHfHiR_ = 0.0;
        scEnvL_ = scEnvR_ = 0.0;
        delayL_.fill (0.0);
        delayR_.fill (0.0);
        delayIndex_ = 0;
        currentMix_ = parameters_.mix;
        currentGain_ = dbToGain(parameters_.gainDb);
        currentColorDrive_ = parameters_.colorDrive;
        currentColorBlend_ = parameters_.colorEnabled ? 1.0 : 0.0;
        outputEnv_ = 0.0;
        outputEnvAttackCoeff_ = timeCoefficient(0.010);
        outputEnvReleaseCoeff_ = timeCoefficient(0.080);
        activeMix_ = parameters_.bypass ? 0.0 : 1.0;
        hasProcessed_ = false;
        gainReductionDb_ = 0.0;
    }

    void setParameters (const OptoParameters& requested) noexcept
    {
        // Call only at a safe control boundary; parent processor owns the
        // atomic parameter snapshot and automation handoff.
#if defined(APEX_LITE) && APEX_LITE
        const auto prior=parameters_;
        parameters_ = OptoParameters::sanitise(requested);
        if(!hasProcessed_ || prior.peakReduction!=parameters_.peakReduction
            || prior.limit!=parameters_.limit || prior.voicing!=parameters_.voicing)
            updateBallistics();
        else
        {
            // Retain the original host-boundary adaptive refresh schedule.
            // Base coefficients are unchanged until the tuple above,
            // sample rate or latency mode changes.
            adaptiveSamplesUntilRefresh_=0;
            detectorLookahead_=calibratedLookahead_;
        }
#else
        parameters_ = OptoParameters::sanitise(requested);
        updateBallistics();
#endif
        // Initial state restore before the first audio block should not
        // manufacture an audible ramp from the factory preset.
        if (!hasProcessed_)
        {
            activeMix_ = parameters_.bypass ? 0.0 : 1.0;
            currentMix_ = parameters_.mix;
            currentGain_ = dbToGain(parameters_.gainDb);
            currentColorDrive_ = parameters_.colorDrive;
            currentColorBlend_ = parameters_.colorEnabled ? 1.0 : 0.0;
        }
    }

    OptoParameters getParameters() const noexcept { return parameters_; }
    double getGainReductionDb() const noexcept { return gainReductionDb_; }
    double getCompressionMemory() const noexcept { return compressionMemory_; }
    int latencySamples() const noexcept { return latencySamples_; }
    void setZeroLatencyMode (bool enabled) noexcept
    {
        zeroLatencyMode_ = enabled;
        latencySamples_ = enabled ? 0 : (sampleRate_ <= 48000.0 ? 87 : 119);
        delayIndex_ = 0;
        delayL_.fill (0.0);
        delayR_.fill (0.0);
        updateBallistics();
    }
    void setDetectorLookaheadSamples (int samples) noexcept
    {
        detectorLookahead_ = std::clamp (samples, 0, std::max (0, latencySamples_ - 1));
    }

    void process (float* left, float* right, int frames) noexcept
    {
        if (left == nullptr || frames <= 0) return;
        hasProcessed_ = true;
        const bool stereo = right != nullptr && right != left;
        constexpr double epsilon = 1.0e-25;
        const double targetMix = parameters_.mix;
        const double targetGain = dbToGain(parameters_.gainDb);
        const double targetColorBlend = parameters_.colorEnabled ? 1.0 : 0.0;
        const double targetColorDrive = parameters_.colorDrive;
        // Bias only becomes signal-dependent above the asymmetric knee.
        // Share its exact baseline and the settled makeup between channels.
        const double biasBase = std::clamp (colorBiasBase_ * 11.23, 0.0, 0.50);
        const double baseTanh = std::tanh(biasBase);
        const double settledMakeup = dbToGain(colorMakeupDb_);
        const double emphasis = std::clamp((parameters_.emphasis - 0.5) * 2.0, 0.0, 1.0);
        const double highPass = 1.0 - emphasis;
        const double pr = parameters_.peakReduction * 0.01;
#if defined(APEX_LITE) && APEX_LITE
        // Both calibration rows and their weight depend only on the
        // block's Peak Reduction. The signal still selects the input
        // interval independently on every detector sample.
        const double prp = std::clamp(pr,0.0,1.0)*4.0;
        const int rowIndex = std::min(3,static_cast<int>(prp));
        const double rowFraction = prp-rowIndex;
        const double zeroRegion=pr<=0.25?0.099:pr<=0.5?0.055:0.00099;
        // Only skip a stationary control when every legal contraction of
        // the one-pole update agrees. A scalar probe and the inner loop
        // can fuse different products on ARM64. Do this once per block.
        const auto settled = [this] (double current, double target) noexcept
        {
            const double alpha = controlCoeff_, beta = 1.0 - alpha;
            const double oldTerm = alpha * current, newTerm = beta * target;
            const auto unchanged = [current] (double next) noexcept
            {
                return current == next && std::signbit(current) == std::signbit(next);
            };
            return unchanged(oldTerm + newTerm)
                && unchanged(std::fma(alpha, current, newTerm))
                && unchanged(std::fma(beta, target, oldTerm));
        };
        const bool controlsMoving = activeMix_ != (parameters_.bypass ? 0.0 : 1.0)
            || !settled(currentMix_, targetMix) || !settled(currentGain_, targetGain)
            || !settled(currentColorBlend_, targetColorBlend)
            || !settled(currentColorDrive_, targetColorDrive);

        // Separate the detector and colour passes. Each delay, filter and
        // envelope still advances in order. A moving control or overlapping
        // I/O needs the original per-sample interleaving.
        struct Stage { double left, right, gain; };
        constexpr int width=64;
        Stage stage[width];
        const auto laddr=reinterpret_cast<std::uintptr_t>(left);
        const auto raddr=reinterpret_cast<std::uintptr_t>(right);
        const bool overlap=stereo && (laddr<raddr ? raddr-laddr : laddr-raddr)
            < static_cast<std::size_t>(frames)*sizeof(float);
        const int step = controlsMoving || overlap ? 1 : width;
        for (int base = 0; base < frames; )
        {
            const int end=base+std::min(frames-base,step);
        for (int n = base; n < end; ++n)
#else
        for (int n = 0; n < frames; ++n)
#endif
        {
            const double inL = sanitiseInput(left[n]);
            const double inR = stereo ? sanitiseInput(right[n]) : inL;
            double dryL = inL;
            double dryR = inR;
            if (latencySamples_ > 0)
            {
                dryL = delayL_[(std::size_t) delayIndex_];
                dryR = stereo ? delayR_[(std::size_t) delayIndex_] : dryL;
                delayL_[(std::size_t) delayIndex_] = inL;
                delayR_[(std::size_t) delayIndex_] = inR;
                ++delayIndex_;
                if (delayIndex_ >= latencySamples_) delayIndex_ = 0;
            }
            if (! stereo) dryR = dryL;

            double detL = inL;
            double detR = inR;
            if (latencySamples_ > 0)
            {
                int idx = delayIndex_ + detectorLookahead_;
                if (idx >= latencySamples_) idx -= latencySamples_;
                detL = delayL_[(std::size_t) idx];
                detR = stereo ? delayR_[(std::size_t) idx] : detL;
            }
            scBandLoL_ = scBandLoCoeff_ * scBandLoL_ + (1.0 - scBandLoCoeff_) * detL;
            scBandLoR_ = scBandLoCoeff_ * scBandLoR_ + (1.0 - scBandLoCoeff_) * detR;
            scBandHiL_ = scBandHiCoeff_ * scBandHiL_ + (1.0 - scBandHiCoeff_) * detL;
            scBandHiR_ = scBandHiCoeff_ * scBandHiR_ + (1.0 - scBandHiCoeff_) * detR;
            detL += scBandGain_ * (scBandHiL_ - scBandLoL_);
            detR += scBandGain_ * (scBandHiR_ - scBandLoR_);

#if defined(APEX_LITE) && APEX_LITE
            if (controlsMoving)
#endif
            {
                currentMix_ = controlCoeff_ * currentMix_ + (1.0 - controlCoeff_) * targetMix;
                currentGain_ = controlCoeff_ * currentGain_ + (1.0 - controlCoeff_) * targetGain;
                currentColorBlend_ = controlCoeff_ * currentColorBlend_
                                   + (1.0 - controlCoeff_) * targetColorBlend;
                currentColorDrive_ = controlCoeff_ * currentColorDrive_
                                   + (1.0 - controlCoeff_) * targetColorDrive;
                const double targetActive = parameters_.bypass ? 0.0 : 1.0;
                activeMix_ = controlCoeff_ * activeMix_ + (1.0 - controlCoeff_) * targetActive;
                if (std::abs(activeMix_ - targetActive) < 1.0e-10)
                    activeMix_ = targetActive;
            }

            scLowL_ = scLowpassCoeff_ * scLowL_ + (1.0 - scLowpassCoeff_) * detL;
            scLowR_ = scLowpassCoeff_ * scLowR_ + (1.0 - scLowpassCoeff_) * detR;
            const double hpL = detL - highPass * scLowL_;
            const double hpR = detR - highPass * scLowR_;
            scHighCutL_ = scHighCutCoeff_ * scHighCutL_ + (1.0 - scHighCutCoeff_) * hpL;
            scHighCutR_ = scHighCutCoeff_ * scHighCutR_ + (1.0 - scHighCutCoeff_) * hpR;
            const double scL = scHighCutL_;
            const double scR = scHighCutR_;
            const double rectL = std::abs(scL);
            const double rectR = std::abs(scR);
            scEnvL_ = (rectL > scEnvL_ ? scEnvAttackCoeff_ : scEnvReleaseCoeff_) * scEnvL_
                    + (rectL > scEnvL_ ? (1.0 - scEnvAttackCoeff_)
                                       : (1.0 - scEnvReleaseCoeff_)) * rectL;
            scEnvR_ = (rectR > scEnvR_ ? scEnvAttackCoeff_ : scEnvReleaseCoeff_) * scEnvR_
                    + (rectR > scEnvR_ ? (1.0 - scEnvAttackCoeff_)
                                       : (1.0 - scEnvReleaseCoeff_)) * rectR;
#if defined(APEX_LITE) && APEX_LITE
            // Both curves in the first row pair remain zero through
            // -20 dB. Every curve extrapolates to zero below -60 dB.
            const auto envelope=std::max(scEnvL_,scEnvR_);
            double targetReduction=envelope<zeroRegion?0.0:staticReductionDb(
                20.0*std::log10(std::max(epsilon,envelope)),rowIndex,rowFraction,parameters_.limit);
#else
            const double levelDb = 20.0 * std::log10(
                std::max(epsilon, std::max(scEnvL_, scEnvR_)));
            double targetReduction = staticReductionDb(levelDb, pr, parameters_.limit);
#endif
            targetReduction = std::clamp(targetReduction, 0.0, 90.0);
            if (--adaptiveSamplesUntilRefresh_ <= 0)
            {
                updateAdaptiveCoefficients (targetReduction, releaseDriver_);
                adaptiveSamplesUntilRefresh_ = 256;
            }
            const double reduction = fastReduction_ + slowReduction_;
#if defined(APEX_LITE) && APEX_LITE
            if (releaseAtRest_ && targetReduction==0.0)
            {
                // All five release states remain zero until the first
                // positive reduction. The sidechain and timing stay live.
            }
            else
#endif
            if (targetReduction > reduction)
            {
                fastReduction_ = attackFastCoeff_ * fastReduction_
                               + (1.0 - attackFastCoeff_) * (targetReduction * attackFastWeight_);
                slowReduction_ = attackSlowCoeff_ * slowReduction_
                               + (1.0 - attackSlowCoeff_) * (targetReduction * attackSlowWeight_);
                gainReductionDb_ = std::clamp(fastReduction_ + slowReduction_, 0.0, 90.0);
                releaseState_.fill (gainReductionDb_);
#if defined(APEX_LITE) && APEX_LITE
                releaseAtRest_=false;
#endif
            }
            else
            {
                double sum = 0.0;
                for (std::size_t i = 0; i < releaseState_.size(); ++i)
                {
                    releaseState_[i] = releaseCoeff_[i] * releaseState_[i]
                                     + (1.0 - releaseCoeff_[i]) * targetReduction;
                    sum += releaseWeight_[i] * releaseState_[i];
                }
                gainReductionDb_ = std::clamp(sum, 0.0, 90.0);
                fastReduction_ = slowReduction_ = gainReductionDb_ * 0.5;
            }
            const double memTarget = std::clamp(gainReductionDb_ / 30.0, 0.0, 1.0);
            const double mc = memTarget > compressionMemory_ ? memoryAttackCoeff_
                                                              : memoryReleaseCoeff_;
            compressionMemory_ = mc * compressionMemory_ + (1.0 - mc) * memTarget;

#if defined(APEX_LITE) && APEX_LITE
            const double appliedGain = gainReductionDb_==0.0 ? 1.0 : dbToGain(-gainReductionDb_);
#else
            const double appliedGain = dbToGain(-gainReductionDb_);
#endif
#if defined(APEX_LITE) && APEX_LITE
            stage[n-base]={dryL,dryR,appliedGain};
        }
        for (int n = base; n < end; ++n)
        {
            const auto [dryL,dryR,appliedGain]=stage[n-base];
#endif
            double wetL = dryL * appliedGain;
            double wetR = dryR * appliedGain;
            if (currentColorBlend_ > 1.0e-12)
            {
                const double drive = currentColorDrive_ * colorDriveScale_;
                const double slope = 0.5 + 2.2 * std::max (0.0, drive - 0.375);
                const double coloredL = color(wetL, slope, biasBase, baseTanh, 0.020);
#if defined(APEX_LITE) && APEX_LITE
                // The transfer is memoryless. Centered vocals often
                // arrive as equal samples, even on a stereo bus.
                const double coloredR = wetR==wetL ? coloredL
                    : color(wetR, slope, biasBase, baseTanh, 0.020);
#else
                const double coloredR = stereo ? color(wetR, slope, biasBase, baseTanh, 0.020) : coloredL;
#endif
                wetL += (coloredL - wetL) * currentColorBlend_;
                wetR += (coloredR - wetR) * currentColorBlend_;
                const double colorMakeup = currentColorBlend_ == 1.0
                    ? settledMakeup : dbToGain (colorMakeupDb_ * currentColorBlend_);
                wetL *= colorMakeup;
                wetR *= colorMakeup;
            }
            wetL *= currentGain_;
            wetR *= currentGain_;
            if (currentColorBlend_ > 1.0e-12)
            {
                const double peak = std::max (std::abs (wetL), std::abs (wetR));
                const double coeff = peak > outputEnv_ ? outputEnvAttackCoeff_
                                                       : outputEnvReleaseCoeff_;
                outputEnv_ = coeff * outputEnv_ + (1.0 - coeff) * peak;
                const auto smooth = [] (double x) noexcept
                {
                    x = std::clamp (x, 0.0, 1.0);
                    return x * x * (3.0 - 2.0 * x);
                };
                const double postBiasNow =
#if defined(APEX_LITE) && APEX_LITE
                    outputEnv_ <= 0.45 ? 0.08 :
#endif
                    0.08 * (1.0 - 0.9915 * smooth ((outputEnv_ - 0.45) / 0.55));
                const double makeup = 1.0 + 0.15 * std::clamp (outputEnv_ - 1.0, 0.0, 1.0);
                const double shapedL = outputColorStage (wetL, postBiasNow) * makeup;
                const double shapedR = stereo ? outputColorStage (wetR, postBiasNow) * makeup : shapedL;
                wetL += (shapedL - wetL) * currentColorBlend_;
                wetR += (shapedR - wetR) * currentColorBlend_;
            }
            if (outHfGain_ != 0.0)
            {
                outHfL_ = outHfCoeff_ * outHfL_ + (1.0 - outHfCoeff_) * wetL;
                outHfR_ = outHfCoeff_ * outHfR_ + (1.0 - outHfCoeff_) * wetR;
                wetL += outHfGain_ * (wetL - outHfL_);
                wetR += outHfGain_ * (wetR - outHfR_);
            }
            if (outHfHiGain_ != 0.0)
            {
                const double t =
#if defined(APEX_LITE) && APEX_LITE
                    outputEnv_ <= 0.80 ? 0.0 :
#endif
                    std::clamp ((outputEnv_ - 0.80) / 0.70, 0.0, 1.0);
                const double w = t * t * (3.0 - 2.0 * t);
                const double g = outHfHiGain_ * w;
                outHfHiL_ = outHfHiCoeff_ * outHfHiL_ + (1.0 - outHfHiCoeff_) * wetL;
                outHfHiR_ = outHfHiCoeff_ * outHfHiR_ + (1.0 - outHfHiCoeff_) * wetR;
                wetL += g * (wetL - outHfHiL_);
                wetR += g * (wetR - outHfHiR_);
            }
            const double effectiveMix = currentMix_ * activeMix_;
            left[n] = static_cast<float>(dryL * (1.0 - effectiveMix) + wetL * effectiveMix);
            if (stereo)
                right[n] = static_cast<float>(dryR * (1.0 - effectiveMix) + wetR * effectiveMix);
        }
#if defined(APEX_LITE) && APEX_LITE
            base=end;
        }
#endif
    }

private:
    static double sanitiseInput (float x) noexcept
    {
        return std::isfinite(x) ? std::clamp(static_cast<double>(x), -8.0, 8.0) : 0.0;
    }
    static double dbToGain (double db) noexcept { return std::exp(db * 0.11512925464970229); }
    double timeCoefficient (double seconds) const noexcept
    {
        return std::exp(-1.0 / (sampleRate_ * std::max(seconds, 0.000001)));
    }

    void updateBallistics() noexcept
    {
        const double prRaw = std::clamp (parameters_.peakReduction * 0.01, 0.0, 1.0);
        const double pr = std::clamp (prRaw, 0.5, 1.0);
        const double pos = (pr - 0.5) / 0.25;
        const int i0 = std::min (1, (int) std::floor (pos));
        const double f = pos - (double) i0;

        static constexpr double attackFastComp[3] = {0.0015, 0.0015, 0.0015};
        static constexpr double attackSlowComp[3] = {0.0330, 0.0113, 0.0108};
        static constexpr double attackFastLimit[3] = {0.0015, 0.0015, 0.0020};
        static constexpr double attackSlowLimit[3] = {0.0310, 0.0190, 0.0210};
        static constexpr double attackFastWeightComp[3] = {0.70, 0.70, 0.70};
        static constexpr double attackSlowWeightComp[3] = {0.30, 0.30, 0.30};
        static constexpr double attackFastWeightLimit[3] = {0.70, 0.70, 0.70};
        static constexpr double attackSlowWeightLimit[3] = {0.30, 0.30, 0.30};
        static constexpr double releaseWeight[3][4] = {
            {0.25, 0.20, 0.25, 0.30},
            {0.15, 0.22, 0.33, 0.30},
            {0.15, 0.22, 0.33, 0.30}
        };
        static constexpr double releaseTau[3][4] = {
            {0.008, 0.030, 0.120, 0.875},
            {0.0080, 0.045, 0.130, 0.450},
            {0.0070, 0.040, 0.100, 0.350}
        };
        static constexpr double releaseTauLimit[3][4] = {
            {0.009, 0.050, 0.160, 0.930},
            {0.0080, 0.045, 0.130, 0.450},
            {0.0100, 0.055, 0.105, 0.350}
        };
        static constexpr double releaseLongWeightLimit[3] = {0.0, 0.005, 0.03};
        static constexpr double releaseLongTauLimit = 4.0;
        const auto lerp = [&] (const double (&a)[3])
        {
            return a[i0] * (1.0 - f) + a[i0 + 1] * f;
        };

        const double fast = zeroLatencyMode_ ? 0.0003
                           : (parameters_.limit ? lerp (attackFastLimit)
                                               : lerp (attackFastComp));
        const double slow = parameters_.limit ? lerp (attackSlowLimit)
                                              : lerp (attackSlowComp);
        static constexpr double voiceAttack[3] = {0.60, 1.0, 1.40};
        static constexpr double voiceRelease[3] = {0.80, 1.0, 1.20};
        const int voice = std::clamp (parameters_.voicing, 0, 2);
        const double voiceA = voiceAttack[voice];
        const double voiceR = voiceRelease[voice];
        attackFastBaseCoeff_ = timeCoefficient (fast * voiceA);
        attackSlowBaseCoeff_ = timeCoefficient (slow * voiceA);
        attackFastCoeff_ = attackFastBaseCoeff_;
        attackSlowCoeff_ = attackSlowBaseCoeff_;
        adaptiveSamplesUntilRefresh_ = 0;
        attackFastWeight_ = parameters_.limit ? lerp (attackFastWeightLimit)
                                              : lerp (attackFastWeightComp);
        attackSlowWeight_ = parameters_.limit ? lerp (attackSlowWeightLimit)
                                              : lerp (attackSlowWeightComp);
        colorDriveScale_ = std::clamp (0.375 * std::exp (9.9 * (pr - 0.5)), 0.1, 28.0);
        colorMakeupDb_ = 0.5 * std::clamp ((prRaw - 0.5) / 0.5, 0.0, 1.0);
        colorBiasBase_ = 0.005 + 0.085 * prRaw * prRaw * prRaw
            + 0.030 * std::exp (-std::pow ((prRaw - 0.5) / 0.18, 2.0))
            + 0.060 * std::pow (prRaw, 8.0);
        const double lookaheadSamples = (86.0 - 36.0 * prRaw) * sampleRate_ / 48000.0;
        detectorLookahead_ = std::clamp ((int) std::lround (lookaheadSamples), 0,
                                         std::max (0, latencySamples_ - 1));
#if defined(APEX_LITE) && APEX_LITE
        calibratedLookahead_=detectorLookahead_;
#endif
        const double longWeight = parameters_.limit
            ? (releaseLongWeightLimit[i0] * (1.0 - f) + releaseLongWeightLimit[i0 + 1] * f)
            : 0.0;
        for (int i = 0; i < 4; ++i)
        {
            releaseWeight_[i] = (releaseWeight[i0][i] * (1.0 - f)
                              + releaseWeight[i0 + 1][i] * f) * (1.0 - longWeight);
            const double tau = (parameters_.limit ? releaseTauLimit[i0][i] : releaseTau[i0][i]) * (1.0 - f)
                             + (parameters_.limit ? releaseTauLimit[i0 + 1][i] : releaseTau[i0 + 1][i]) * f;
            releaseBaseCoeff_[i] = timeCoefficient (tau * voiceR);
            releaseCoeff_[i] = releaseBaseCoeff_[i];
        }
        releaseWeight_[4] = longWeight;
        releaseBaseCoeff_[4] = timeCoefficient (releaseLongTauLimit);
        releaseCoeff_[4] = releaseBaseCoeff_[4];
    }

    static double quadScale (double x, double x0, double y0, double x1, double y1,
                             double x2, double y2) noexcept
    {
        x = std::clamp (x, x0, x2);
        const double l0 = ((x - x1) * (x - x2)) / ((x0 - x1) * (x0 - x2));
        const double l1 = ((x - x0) * (x - x2)) / ((x1 - x0) * (x1 - x2));
        const double l2 = ((x - x0) * (x - x1)) / ((x2 - x0) * (x2 - x1));
        return y0 * l0 + y1 * l1 + y2 * l2;
    }

    // Refreshes are infrequent. Keep their calls to pow and their
    // temporaries out of the detector's steady-state loop.
   #if defined(APEX_LITE) && APEX_LITE && (defined(__clang__) || defined(__GNUC__))
    __attribute__((noinline))
   #endif
    void updateAdaptiveCoefficients (double targetReduction, double currentReduction) noexcept
    {
        const double pr = std::clamp (parameters_.peakReduction * 0.01, 0.0, 1.0);
        const bool limit = parameters_.limit;
        const double ar = targetReduction;
        const double rr = currentReduction;

        double aScale = 1.0;
        if (pr < 0.65)
        {
            aScale = limit ? quadScale (ar, 4.18, 2.862, 10.99, 0.989, 16.58, 0.647)
                           : quadScale (ar, 3.88, 2.800, 10.19, 0.873, 15.09, 0.461);
        }
        else
        {
            aScale = limit ? quadScale (ar, 26.84, 0.870, 35.77, 1.001, 38.84, 1.394)
                           : quadScale (ar, 23.07, 0.895, 28.95, 0.912, 30.78, 1.088);
        }

        releaseDriver_ = std::max (gainReductionDb_, releaseDriver_ * releaseDriverCoeff_);
        const double t = std::clamp ((pr - 0.5) / 0.5, 0.0, 1.0);
        const double rHalf = limit ? quadScale (rr, 4.18, 1.288, 10.99, 0.948, 16.58, 0.713)
                                   : quadScale (rr, 3.88, 1.298, 10.19, 0.986, 15.09, 0.766);
        const double rFull = limit ? quadScale (rr, 26.84, 1.161, 35.77, 0.944, 38.84, 0.611)
                                   : quadScale (rr, 23.07, 1.294, 28.95, 1.060, 30.78, 0.450);
        const double rScale = rHalf * (1.0 - t) + rFull * t;

        aScale = std::clamp (aScale, 0.30, 4.0);
        const double releaseScale = std::clamp (rScale, 0.50, 1.60);
        const double memX = std::clamp ((compressionMemory_ - 0.07) / 0.08, 0.0, 1.0);
        const double memS = memX * memX * (3.0 - 2.0 * memX);
        const double memReleaseScale = 1.0 + 0.16 * memS;
        attackFastCoeff_ = std::pow (attackFastBaseCoeff_, 1.0 / aScale);
        attackSlowCoeff_ = std::pow (attackSlowBaseCoeff_, 1.0 / aScale);
        for (std::size_t i = 0; i < releaseCoeff_.size(); ++i)
            releaseCoeff_[i] = std::pow (releaseBaseCoeff_[i], 1.0 / (releaseScale * memReleaseScale));
    }

#if defined(APEX_LITE) && APEX_LITE
   #if defined(__clang__) || defined(__GNUC__)
    __attribute__((always_inline))
   #endif
    static double staticReductionDb (double inputDb, int r0, double rf, bool limit) noexcept
#else
    static double staticReductionDb (double inputDb, double pr, bool limit) noexcept
#endif
    {
        static constexpr double levels[7] = {-40.0, -30.0, -25.0, -20.0, -16.0, -12.0, -6.0};
        static constexpr double comp[5][7] = {
            {0.00, 0.00, 0.00, 0.00, 0.00, 0.16, 3.11},
            {0.00, 0.00, 0.00, 0.00, 0.02, 0.61, 4.58},
            {0.00, 0.00, 0.00, 3.72, 6.77, 10.03, 15.00},
            {1.40, 8.71, 12.85, 16.98, 20.20, 23.30, 27.73},
            {6.77, 15.00, 19.00, 23.05, 26.10, 29.00, 33.10}
        };
        static constexpr double lim[5][7] = {
            {0.00, 0.00, 0.00, 0.00, 0.00, 0.16, 3.11},
            {0.00, 0.00, 0.00, 0.00, 0.02, 0.68, 4.76},
            {0.00, 0.00, 0.00, 4.02, 7.40, 10.82, 16.51},
            {1.40, 9.50, 14.20, 18.89, 23.00, 27.17, 33.87},
            {4.40, 15.60, 21.20, 26.83, 31.30, 35.83, 41.37}
        };

#if defined(APEX_LITE) && APEX_LITE
        // Both adjacent rows address the same input interval. Search
        // once and share its exact interpolation coordinate.
        const auto& table = limit?lim:comp;
        const bool low=inputDb<levels[0], high=inputDb>=levels[6];
        int segment=0;
        // Test the middle breakpoint first. Keep exact endpoints in
        // the lower segment, as in the original forward search.
        if (!low && !high)
            segment = inputDb > levels[3]
                ? (inputDb > levels[5] ? 5 : inputDb > levels[4] ? 4 : 3)
                : (inputDb > levels[2] ? 2 : inputDb > levels[1] ? 1 : 0);
        const double t=(inputDb-levels[segment])/(levels[segment+1]-levels[segment]);
        const auto row = [&](int r)
        {
            const auto* v=table[r];
            if(low)return std::max(0.0,v[0]+((v[1]-v[0])/10.0)*(inputDb-levels[0]));
            if(high)return v[6]+((v[6]-v[5])/6.0)*(inputDb-levels[6]);
            return v[segment]*(1.0-t)+v[segment+1]*t;
        };
        const double base=rf==0.0 ? row(r0) : row(r0)*(1.0-rf)+row(r0+1)*rf;
#else
        const auto rowValue = [&] (int row, double x)
        {
            if (x < levels[0])
            {
                const double slope = (comp[row][1] - comp[row][0]) / (levels[1] - levels[0]);
                return std::max (0.0, comp[row][0] + slope * (x - levels[0]));
            }
            if (x >= levels[6])
            {
                const double slope = (comp[row][6] - comp[row][5]) / 6.0;
                return comp[row][6] + slope * (x - levels[6]);
            }
            for (int i = 0; i < 6; ++i)
            {
                if (x <= levels[i + 1])
                {
                    const double t = (x - levels[i]) / (levels[i + 1] - levels[i]);
                    return comp[row][i] * (1.0 - t) + comp[row][i + 1] * t;
                }
            }
            return 0.0;
        };

        const double prp = std::clamp (pr, 0.0, 1.0) * 4.0;
        const int r0 = std::min (3, (int) std::floor (prp));
        const double rf = prp - (double) r0;
        const auto& table = limit ? lim : comp;
        const auto value = [&] (int rowIndex, double x)
        {
            if (! limit) return rowValue (rowIndex, x);
            if (x < levels[0])
            {
                const double slope = (table[rowIndex][1] - table[rowIndex][0]) / (levels[1] - levels[0]);
                return std::max (0.0, table[rowIndex][0] + slope * (x - levels[0]));
            }
            if (x >= levels[6])
            {
                const double slope = (table[rowIndex][6] - table[rowIndex][5]) / 6.0;
                return table[rowIndex][6] + slope * (x - levels[6]);
            }
            for (int i = 0; i < 6; ++i)
            {
                if (x <= levels[i + 1])
                {
                    const double t = (x - levels[i]) / (levels[i + 1] - levels[i]);
                    return table[rowIndex][i] * (1.0 - t) + table[rowIndex][i + 1] * t;
                }
            }
            return 0.0;
        };

        const double base = value (r0, inputDb) * (1.0 - rf)
                          + value (r0 + 1, inputDb) * rf;
#endif
        if (base <= 0.0) return 0.0;
        const double trim = (limit ? 0.65 : 0.60) * std::min (1.0, base / 10.0);
        return std::clamp (base + trim, 0.0, 90.0);
    }

    static double color (double input, double slope, double biasBase, double baseTanh, double odd2) noexcept
    {
        // A simple level-dependent asymmetric saturation, not a validated
        // transformer/tube circuit clone. DC-free at zero input.
#if defined(APEX_LITE) && APEX_LITE
        if(input==0.0)return 0.0;
        // Below the asymmetric knee the bias and its tanh are already
        // known. Preserve the subtraction and division order.
        if (std::abs(input) <= 1.15)
            return (std::tanh(slope * input + biasBase) - baseTanh
                    + odd2 * input * std::abs(input)) / (slope * (1.0 - baseTanh * baseTanh));
#endif
        const double asym = std::clamp ((std::abs (input) - 1.15) / 0.20, 0.0, 1.0);
        const double bias = biasBase + 0.35 * asym;
        const double biasTanh = asym == 0.0 ? baseTanh : std::tanh(bias);
        const double slopeAtZero = slope * (1.0 - biasTanh * biasTanh);
        return (std::tanh(slope * input + bias) - biasTanh
                + odd2 * input * std::abs (input)) / slopeAtZero;
    }

    static double outputColorStage (double input, double bias) noexcept
    {
        // Post-gain soft clip for the measured high-level transformer/tube
        // signature. It is intentionally inactive below the measured knee.
        constexpr double knee = 1.30;
        constexpr double soft = 0.03;
        const auto shape = [=] (double z)
        {
            const double a = std::abs (z);
            if (a <= knee) return z;
            return std::copysign (knee + soft * std::tanh ((a - knee) / soft), z);
        };
#if defined(APEX_LITE) && APEX_LITE
        // postBiasNow is bounded by 0.08, well inside the linear knee.
        return shape (input + bias) - bias;
#else
        return shape (input + bias) - shape (bias);
#endif
    }
#if defined(APEX_LITE) && APEX_LITE
    int calibratedLookahead_=0;
    bool releaseAtRest_=true;
#endif
    OptoParameters parameters_ {};
    double sampleRate_ = 48000.0;
    double attackFastBaseCoeff_ = 0.0, attackSlowBaseCoeff_ = 0.0;
    double attackFastCoeff_ = 0.0, attackSlowCoeff_ = 0.0;
    double attackFastWeight_ = 0.5, attackSlowWeight_ = 0.5;
    double colorDriveScale_ = 1.0;
    double colorMakeupDb_ = 0.0;
    double colorBiasBase_ = 0.09;
    std::array<double,5> releaseWeight_ {}, releaseBaseCoeff_ {}, releaseCoeff_ {}, releaseState_ {};
    int adaptiveSamplesUntilRefresh_ = 0;
    double scLowpassCoeff_ = 0.0;
    double scHighCutCoeff_ = 0.0;
    double scHighCutL_ = 0.0, scHighCutR_ = 0.0;
    double scBandLoCoeff_ = 0.0, scBandHiCoeff_ = 0.0, scBandGain_ = 0.0;
    double scBandLoL_ = 0.0, scBandLoR_ = 0.0, scBandHiL_ = 0.0, scBandHiR_ = 0.0;
    double outHfCoeff_ = 0.0, outHfGain_ = 0.0, outHfL_ = 0.0, outHfR_ = 0.0;
    double outHfHiCoeff_ = 0.0, outHfHiGain_ = 0.0, outHfHiL_ = 0.0, outHfHiR_ = 0.0;
    double scEnvAttackCoeff_ = 0.0, scEnvReleaseCoeff_ = 0.0;
    double scEnvL_ = 0.0, scEnvR_ = 0.0;
    double memoryAttackCoeff_ = 0.0, memoryReleaseCoeff_ = 0.0;
    double releaseDriverCoeff_ = 1.0, releaseDriver_ = 0.0;
    double controlCoeff_ = 0.0;
    double fastReduction_ = 0.0, slowReduction_ = 0.0, compressionMemory_ = 0.0;
    double scLowL_ = 0.0, scLowR_ = 0.0, currentMix_ = 1.0, currentGain_ = 1.0;
    double gainReductionDb_ = 0.0;
    double activeMix_ = 1.0;
    double currentColorBlend_ = 0.0, currentColorDrive_ = 1.0;
    double outputEnv_ = 0.0, outputEnvAttackCoeff_ = 0.0, outputEnvReleaseCoeff_ = 0.0;
    bool hasProcessed_ = false;
    int latencySamples_ = 87;
    bool zeroLatencyMode_ = false;
    int detectorLookahead_ = 0;
    int delayIndex_ = 0;
    std::array<double,192> delayL_ {}, delayR_ {};
};

} // namespace APEX::Compressor

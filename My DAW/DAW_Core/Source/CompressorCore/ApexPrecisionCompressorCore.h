#pragma once

// APEX Precision C3 - original clean-room dynamics DSP, not FabFilter source,
// not a bit-identical/sonically calibrated Pro-C 3 model.
// C++17 portable; all audio-callback work is allocation-free and lock-free.
// The 14 mode names describe musical goals; precise proprietary transfer
// curves, TTM multiband and hardware characters require independent validation.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include "ApexPrecisionCharacterOversamplingCore.h"

namespace APEX::PrecisionC3
{
// Four independently automatable bell bands follow the existing HP and LP.
// This is six detector filters in total, not a claim of FabFilter's broader
// Pro-Q-style filter shapes. All processing runs on the detector ONLY.
struct SidechainBellBand
{
    double hz = 1000.0;
    double gainDb = 0.0;
    double q = 1.0;
};
struct Parameters
{
    int vocalCurveProfile = 0;
    double thresholdDb = -18.0;
    double ratio = 4.0;
    double kneeDb = 12.0;
    double rangeDb = 60.0;
    double attackMs = 10.0;
    double releaseMs = 120.0;
    double holdMs = 0.0;
    // Delays the MAIN/WET/DRY/BYPASS audio while the detector reads the
    // current input. This is feed-forward lookahead with real host PDC.
    double lookaheadMs = 0.0; // 0..20 ms, 0 preserves live tracking latency
    bool oversampling2x = false; // opt-in real 2x filtered character stage
    double inputDb = 0.0;
    double wetDb = 0.0;
    double dryPercent = 0.0; // legacy C3 beta session state, 0..100
    // Separate true Dry Gain in dB per reference dynamics workflow.
    // -100 = fully muted. When at this default value, preserve the old
    // beta percentage control for existing session/project recall.
    double dryGainDb = -100.0;
    double outputDb = 0.0;
    double sidechainHighpassHz = 0.0;  // 0 disables
    double sidechainLowpassHz = 20000.0;
    std::array<SidechainBellBand,4> sidechainBells {{
        {130.0,0.0,1.0}, {680.0,0.0,1.0},
        {2700.0,0.0,1.0}, {9300.0,0.0,1.0}
    }};
    double stereoLinkPercent = 100.0;
    double drive = 0.0; // 0..100%
    int style = 0;      // see kStyleNames below
    int character = 0;  // Off / Tube / Diode / Bright
    bool characterPre = false; // saturation before detector and compression
    bool autoThreshold = false;
    bool autoRelease = false;
    bool autoGain = false;
    bool bypass = false;

    static Parameters sanitise (Parameters p) noexcept
    {
        auto bounded = [] (double value, double lo, double hi, double fallback) noexcept
        {
            return std::isfinite(value) ? std::clamp(value, lo, hi) : fallback;
        };
        p.thresholdDb = bounded(p.thresholdDb, -60.0, 0.0, -18.0);
        p.ratio = bounded(p.ratio, 1.0, 40.0, 4.0);
        p.kneeDb = bounded(p.kneeDb, 0.0, 72.0, 12.0);
        p.rangeDb = bounded(p.rangeDb, 0.0, 60.0, 60.0);
        p.attackMs = bounded(p.attackMs, 0.005, 250.0, 10.0);
        p.releaseMs = bounded(p.releaseMs, 5.0, 3000.0, 120.0);
        p.holdMs = bounded(p.holdMs, 0.0, 500.0, 0.0);
        p.lookaheadMs = bounded(p.lookaheadMs, 0.0, 20.0, 0.0);
        p.inputDb = bounded(p.inputDb, -24.0, 24.0, 0.0);
        p.wetDb = bounded(p.wetDb, -24.0, 24.0, 0.0);
        p.dryPercent = bounded(p.dryPercent, 0.0, 100.0, 0.0);
        p.dryGainDb = bounded(p.dryGainDb, -100.0, 18.0, -100.0);
        p.outputDb = bounded(p.outputDb, -24.0, 24.0, 0.0);
        p.sidechainHighpassHz = bounded(p.sidechainHighpassHz, 0.0, 2000.0, 0.0);
        p.sidechainLowpassHz = bounded(p.sidechainLowpassHz, 100.0, 20000.0, 20000.0);
        // Fixed non-finite fallback values: do not call pow() four times
        // per host block just to form a rarely-used sanitisation default.
        constexpr std::array<double,4> fallbackHz {{
            130.0,585.0,2632.5,11846.25
        }};
        for (std::size_t i=0;i<p.sidechainBells.size();++i)
        {
            p.sidechainBells[i].hz = bounded(p.sidechainBells[i].hz, 20.0,20000.0,
                fallbackHz[i]);
            p.sidechainBells[i].gainDb = bounded(p.sidechainBells[i].gainDb,-18.0,18.0,0.0);
            p.sidechainBells[i].q = bounded(p.sidechainBells[i].q,0.15,18.0,1.0);
        }
        p.stereoLinkPercent = bounded(p.stereoLinkPercent, 0.0, 100.0, 100.0);
        p.drive = bounded(p.drive, 0.0, 100.0, 0.0);
        p.style = std::clamp(p.style, 0, 13);
        p.character = std::clamp(p.character, 0, 3);
        return p;
    }
};

static constexpr std::array<const char*, 14> kStyleNames {{
    "Clean", "Versatile", "Smooth", "Punch", "Upward", "TTM",
    "Op-El", "Vari-Mu", "Classic", "Opto", "Vocal", "Mastering",
    "Bus", "Pumping"
}};

// Shared by the pure transfer calculation and the prepared Lite path.
inline double precisionKnee(double over,double amount,double knee) noexcept
{
    if(knee<=0.0) return amount*std::max(0.0,over);
    if(over<=-knee*0.5) return 0.0;
    if(over>=knee*0.5) return amount*over;
    const double x=over+knee*0.5;
    return amount*x*x/(2.0*knee);
}

// Pure static gain-computer curve. DSP and the GUI's transfer overlay
// MUST use this same function. Envelope timing, Auto Threshold tracking and
// makeup gain are time-varying and intentionally not represented here.
inline double precisionStaticReductionDb(double levelDb, double threshold,
                                         const Parameters& parameters) noexcept
{
    if (!std::isfinite(levelDb) || !std::isfinite(threshold)) return 0.0;
    const int style=std::clamp(parameters.style,0,13);
    if(style==10 && parameters.vocalCurveProfile>0)
    {
        // Descriptive steady sine fit, not an asserted internal detector law.
        // Test two detector-domain offsets to account for peak vs RMS behavior.
        const double offset=parameters.vocalCurveProfile==1?0.0:3.0;
        const double z=(levelDb-threshold-3.808817957+offset)/8.748065282;
        const double softplus=std::max(0.0,z)+std::log1p(std::exp(-std::abs(z)));
        return std::min(std::clamp(parameters.rangeDb,0.0,60.0),
                        1.129563351*8.748065282*softplus);
    }
    double ratio=std::clamp(parameters.ratio,1.0,40.0);
    if(style==10) ratio=std::max(ratio,3.0); // Vocal assist
    if(style==7) ratio=1.0+(ratio-1.0)
        *(0.5+0.5*std::tanh((levelDb-threshold)*0.08));
    const double amount=1.0-1.0/ratio;
    double knee=std::clamp(parameters.kneeDb,0.0,72.0);
    if(style==9 || style==6) knee=std::max(knee,24.0);
    const double range=std::clamp(parameters.rangeDb,0.0,60.0);
    const double above=levelDb-threshold;
    const auto transfer=[amount,knee](double over) noexcept
    {
        return precisionKnee(over,amount,knee);
    };
    if(style==4) return -std::min(range,transfer(-above));
    if(style==5) return std::clamp(transfer(above)-0.35*transfer(-above),
                                  -range,range);
    return std::min(range,transfer(above));
}


class Core final
{
public:
    void prepare (double rate) noexcept
    {
        sampleRate_ = std::isfinite(rate) && rate >= 8000.0 ? rate : 48000.0;
        // Filter coefficients depend on sample rate, not only host params.
        // A prepare at a different rate MUST invalidate all cached taps.
        detectorFilterCacheValid_ = false;
        detectorCoefficientRebuilds_ = 0;
        smoothingCoeff_ = coefficient(0.012);
        detectorCoeff_ = coefficient(0.010);
        thresholdTrackingCoeff_ = coefficient(1.5);
        for(auto& core:oversamplingPre_)core.prepare();
        for(auto& core:oversamplingPost_)core.prepare();
        reset();
    }

    void reset() noexcept
    {
        for (auto& s : channels_) s = {};
        for (auto& h : holdRemaining_) h = 0;
        for (auto& ring : lookaheadHistory_) ring.fill(0.0f);
        for (auto& ring : oversamplingDryHistory_) ring.fill(0.0f);
        for (auto& ring : oversamplingWetInputHistory_) ring.fill(0.0f);
        for (auto& stage : oversamplingPre_) stage.reset();
        for (auto& stage : oversamplingPost_) stage.reset();
        lookaheadWrite_ = 0;
        oversamplingDryWrite_ = 0;
        for(auto& history:neutralWetHistory_)history.fill(0.0);
        neutralWetWrite_.fill(0);
        smoothedInput_ = dbGain(parameters_.inputDb);
        smoothedWet_ = dbGain(parameters_.wetDb);
        smoothedOutput_ = dbGain(parameters_.outputDb);
        smoothedDry_ = parameters_.dryGainDb <= -99.5
            ? parameters_.dryPercent * 0.01 : dbGain(parameters_.dryGainDb);
        smoothedBypass_ = parameters_.bypass ? 0.0 : 1.0;
        smoothedThreshold_ = parameters_.thresholdDb;
        smoothedMakeup_ = 1.0;
        smoothedDrive_ = parameters_.drive;
        smoothedAutoCorrection_ = 0.0;
        trackedLevelDb_ = -18.0;
        gainReductionDb_ = 0.0;
        signedGainActionDb_ = 0.0;
        inputPeakDb_ = outputPeakDb_ = -120.0;
        initialised_ = false;
    }

    void setParameters (const Parameters& value) noexcept
    {
        parameters_ = Parameters::sanitise(value);
        const auto requested = static_cast<int>(
            std::lround(sampleRate_ * parameters_.lookaheadMs * .001));
        lookaheadSamples_ = std::clamp(requested,0,
            static_cast<int>(kLookaheadCapacity)-1);
        const auto nyquist = 0.499 * sampleRate_;
        const auto hpf = std::min(parameters_.sidechainHighpassHz, nyquist);
        const auto lpf = std::min(parameters_.sidechainLowpassHz, nyquist);
        // The JUCE wrapper calls setParameters EVERY audio block. For unchanged
        // sidechain bands, expensive sin/cos/pow/exp were unnecessarily
        // recalculated even while the detector was not automated.
        if(!detectorFilterCacheValid_ || hpf != cachedHpHz_)
        {
            hpCoeff_ = hpf <= 0.0 ? 0.0
                : coefficient(1.0 / (6.283185307179586 * hpf));
            cachedHpHz_ = hpf;
            ++detectorCoefficientRebuilds_;
        }
        if(!detectorFilterCacheValid_ || lpf != cachedLpHz_)
        {
            lpCoeff_ = lpf >= nyquist ? 0.0
                : coefficient(1.0 / (6.283185307179586 * lpf));
            cachedLpHz_ = lpf;
            ++detectorCoefficientRebuilds_;
        }
        // All four peaking bands remain host-automatable. Recalculate ONLY
        // the changed band and preserve every coefficient when unchanged.
        for (std::size_t i=0;i<bellCoefficients_.size();++i)
        {
            const auto& b=parameters_.sidechainBells[i];
            auto& cached=cachedBellSettings_[i];
            if(detectorFilterCacheValid_ && b.hz==cached.hz
                 && b.gainDb==cached.gainDb && b.q==cached.q)
                continue;
            const double f=std::clamp(b.hz,20.0,sampleRate_*0.45);
            const double w0=6.2831853071795864769*f/sampleRate_;
            const double cs=std::cos(w0);
            const double a=std::pow(10.0,b.gainDb/40.0);
            const double alpha=std::sin(w0)/(2.0*b.q);
            const double invA0=1.0/(1.0+alpha/a);
            auto& c=bellCoefficients_[i];
            c.b0=(1.0+alpha*a)*invA0;
            c.b1=(-2.0*cs)*invA0;
            c.b2=(1.0-alpha*a)*invA0;
            c.a1=(-2.0*cs)*invA0;
            c.a2=(1.0-alpha/a)*invA0;
            c.enabled=std::abs(b.gainDb)>=1.0e-6;
            cached=b;
            ++detectorCoefficientRebuilds_;
        }
        detectorFilterCacheValid_ = true;
        if (!initialised_)
        {
            smoothedInput_ = dbGain(parameters_.inputDb);
            smoothedWet_ = dbGain(parameters_.wetDb);
            smoothedOutput_ = dbGain(parameters_.outputDb);
            smoothedDry_ = parameters_.dryGainDb <= -99.5
            ? parameters_.dryPercent * 0.01 : dbGain(parameters_.dryGainDb);
            smoothedBypass_ = parameters_.bypass ? 0.0 : 1.0;
            smoothedThreshold_ = parameters_.thresholdDb;
            smoothedMakeup_ = 1.0;
            smoothedDrive_ = parameters_.drive;
            smoothedAutoCorrection_ = 0.0;
        }
    }

    Parameters getParameters() const noexcept { return parameters_; }
    // Compatibility: positive attenuation-only GR used by older test gates.
    double getGainReductionDb() const noexcept { return gainReductionDb_; }
    // Signed gain-computer action, same sign convention as the engine:
    // positive = downward attenuation, negative = upward boost.
    // It reflects DSP action rather than inventing a nonzero Upward meter.
    double getSignedGainActionDb() const noexcept { return signedGainActionDb_; }
    double getInputPeakDb() const noexcept { return inputPeakDb_; }
    double getOutputPeakDb() const noexcept { return outputPeakDb_; }
    // Test-only observability: # HP/LP/bell coefficient recomputations since
    // prepare(). Read from the same thread that processes audio.
    std::uint64_t detectorCoefficientRebuilds() const noexcept
    { return detectorCoefficientRebuilds_; }
    // With lookahead ON, this is the exact sample delay of BOTH wet and dry
    // paths (including bypass). It must be reported to the plugin host.
    int latencySamples() const noexcept {
        return lookaheadSamples_ + (parameters_.oversampling2x
            ? CharacterOversampling2x::kLatencySamples : 0);
    }

    // Separate SC pointers are optional and must be valid for the whole block.
    // The native wrapper currently uses the internal path. This port is ready
    // for externally routed APEX sidechain when its bus contract is validated.
    void process (float* left, float* right, int samples,
                  const float* sideLeft = nullptr,
                  const float* sideRight = nullptr) noexcept
    {
        if (left == nullptr || samples <= 0) return;
#if defined(APEX_LITE) && APEX_LITE \
    && (defined(__clang__) || !defined(__GNUC__) || (!defined(__FMA__) && !defined(__ARM_FEATURE_FMA)))
        // GCC fast FMA can choose different contractions after specialization.
        // Keep that configuration on the original per-sample path.
        // Specialize the native clean bus once per block. Keep writing all
        // histories, including the aligned dry and neutral-wet delay taps,
        // so switching topology or automating a filter stays sample exact.
        if (right && right!=left && !sideLeft && !sideRight
            && parameters_.style==0 && parameters_.character==0
            && !parameters_.oversampling2x && lookaheadSamples_==0
            && parameters_.sidechainHighpassHz==0.0
            && parameters_.sidechainLowpassHz>=19999.0
            && !parameters_.autoThreshold && !parameters_.autoGain
            && !parameters_.autoRelease && parameters_.stereoLinkPercent==100.0
            && !bellCoefficients_[0].enabled && !bellCoefficients_[1].enabled
            && !bellCoefficients_[2].enabled && !bellCoefficients_[3].enabled)
            return render<true>(left,right,samples,nullptr,nullptr);
        render<false>(left,right,samples,sideLeft,sideRight);
    }
private:
    template<bool clean>
    void render(float* left, float* right, int samples, const float* sideLeft,
                const float* sideRight) noexcept
    {
#else
        constexpr bool clean=false;
#endif
        initialised_ = true;
        const bool stereo = clean || (right != nullptr && right != left);
        const bool osEnabled = !clean && parameters_.oversampling2x;
        const bool characterPre = !clean && parameters_.characterPre;
        const int style = clean ? 0 : parameters_.style;
        const int lookahead = clean ? 0 : lookaheadSamples_;
        const double attackScale = styleAttackScale(style);
        const double releaseScale = styleReleaseScale(style);
        const double attackCoeff = coefficient(parameters_.attackMs * 0.001 * attackScale);
        const double baseRelease = parameters_.releaseMs * 0.001 * releaseScale;
        // Auto Release OFF is the ordinary path. An exp() per sample AND
        // channel was wasted despite the release coefficient being constant
        // for the entire block. Auto Release ON keeps its old adaptive curve.
        const double fixedReleaseCoeff=coefficient(baseRelease);
        const auto inputTarget = dbGain(parameters_.inputDb);
        const auto wetTarget = dbGain(parameters_.wetDb);
        const auto outputTarget = dbGain(parameters_.outputDb);
        const double dryTarget = parameters_.dryGainDb <= -99.5
            ? parameters_.dryPercent * 0.01 : dbGain(parameters_.dryGainDb);
        const auto activeTarget = parameters_.bypass ? 0.0 : 1.0;
        const double link = clean ? 1.0 : parameters_.stereoLinkPercent * 0.01;
        double inputPeak = 0.0, outputPeak = 0.0;
#if defined(APEX_LITE) && APEX_LITE
        // The first four styles have the same static knee transfer.
        // Parameters have already been sanitized in setParameters().
        const bool basic=style<4;
        const double amount=1.0-1.0/parameters_.ratio;
        // Test the next exact smoothing step, including fixed points a
        // fraction away from the target. Never skip a moving ramp.
        const bool moving=smooth(smoothedInput_,inputTarget)!=smoothedInput_
            || smooth(smoothedWet_,wetTarget)!=smoothedWet_
            || smooth(smoothedDry_,dryTarget)!=smoothedDry_
            || smooth(smoothedOutput_,outputTarget)!=smoothedOutput_
            || smooth(smoothedBypass_,activeTarget)!=smoothedBypass_
            || smooth(smoothedThreshold_,parameters_.thresholdDb)!=smoothedThreshold_
            || smooth(smoothedDrive_,parameters_.drive)!=smoothedDrive_;
        std::size_t bands[4],count=0;
        for(std::size_t k=0;!clean && k<bellCoefficients_.size();++k)
            if(bellCoefficients_[k].enabled)bands[count++]=k;
#endif

        for (int i = 0; i < samples; ++i)
        {
#if defined(APEX_LITE) && APEX_LITE
            if(moving)
#endif
            {
                smoothedInput_ = smooth(smoothedInput_, inputTarget);
                smoothedWet_ = smooth(smoothedWet_, wetTarget);
                smoothedDry_ = smooth(smoothedDry_, dryTarget);
                smoothedOutput_ = smooth(smoothedOutput_, outputTarget);
                smoothedBypass_ = smooth(smoothedBypass_, activeTarget);
                smoothedThreshold_ = smooth(smoothedThreshold_, parameters_.thresholdDb);
                smoothedDrive_ = smooth(smoothedDrive_, parameters_.drive);
            }

            const double inputL = safe(left[i]);
            const double inputR = stereo ? safe(right[i]) : inputL;
            inputPeak = std::max(inputPeak, std::max(std::abs(inputL),std::abs(inputR)));

            // Persist history even at zero lookahead, so switching the mode
            // never allocates on the callback. Write before reading; for N
            // delayed samples, ring[write-N] is the exact input at t-N.
            lookaheadHistory_[0][lookaheadWrite_] = static_cast<float>(inputL);
            lookaheadHistory_[1][lookaheadWrite_] = static_cast<float>(inputR);
            const auto readIndex = (lookaheadWrite_ + kLookaheadCapacity
                 - static_cast<std::size_t>(lookahead)) % kLookaheadCapacity;
            const double dryL = lookahead == 0
                ? inputL : lookaheadHistory_[0][readIndex];
            const double dryR = lookahead == 0
                ? inputR : lookaheadHistory_[1][readIndex];
            lookaheadWrite_ = (lookaheadWrite_ + 1) % kLookaheadCapacity;

            // The FIR color path adds EXACTLY 48 host-rate samples. Keep a
            // second, shared stereo tap on the dry/bypass path; this is not
            // an unaligned parallel wet/dry mix. With 2x OFF, untouched
            // preview behaviour and zero-latency monitoring are preserved.
            const double x[2] = {dryL * smoothedInput_, dryR * smoothedInput_};
            oversamplingDryHistory_[0][oversamplingDryWrite_] =
                static_cast<float>(dryL);
            oversamplingDryHistory_[1][oversamplingDryWrite_] =
                static_cast<float>(dryR);
            // Keep the input-gain automation sample-aligned with the wet
            // FIR's 48-frame delay. Applying the CURRENT input gain to an
            // old dry sample produces an audible parallel-path mismatch.
            oversamplingWetInputHistory_[0][oversamplingDryWrite_] =
                static_cast<float>(x[0]);
            oversamplingWetInputHistory_[1][oversamplingDryWrite_] =
                static_cast<float>(x[1]);
            constexpr std::size_t extraDelay = CharacterOversampling2x::kLatencySamples;
            const auto alignedIndex=(oversamplingDryWrite_+kOversamplingDryCapacity
                -extraDelay)%kOversamplingDryCapacity;
            const double alignedDryL=osEnabled
                ? oversamplingDryHistory_[0][alignedIndex] : dryL;
            const double alignedDryR=osEnabled
                ? oversamplingDryHistory_[1][alignedIndex] : dryR;
            oversamplingDryWrite_=(oversamplingDryWrite_+1)%kOversamplingDryCapacity;

            const double alignedX[2] = {
                osEnabled
                    ? oversamplingWetInputHistory_[0][alignedIndex] : x[0],
                osEnabled
                    ? oversamplingWetInputHistory_[1][alignedIndex] : x[1]
            };
            const bool colourEnabled=parameters_.character!=0
                && smoothedDrive_>1.e-9;
            // True PRE topology: saturate the WET audio before the detector
            // and gain computer. POST topology (default) colours the output
            // after compression. Host-routed external key always overrides
            // the internal detector without colour.
            const double colouredIn[2] = {
                characterPre
                    ? (osEnabled
                        ? (colourEnabled
                            ? oversamplingPre_[0].processColour(x[0],
                                parameters_.character,smoothedDrive_)
                            : alignedX[0])
                        : colour(x[0],parameters_.character,smoothedDrive_))
                    : x[0],
                characterPre
                    ? (osEnabled
                        ? (colourEnabled
                            ? oversamplingPre_[1].processColour(x[1],
                                parameters_.character,smoothedDrive_)
                            : alignedX[1])
                        : colour(x[1],parameters_.character,smoothedDrive_))
                    : x[1]
            };
            // Detector sees input at t, but the actual output below is the
            // stored input at t-lookahead, giving it time to react.
            // At lookahead=0, preserve the prior C3 detector bit for bit.
            const double triggerL = lookahead == 0 && !osEnabled
                ? colouredIn[0] : (characterPre
                    ? colour(inputL*smoothedInput_,parameters_.character,smoothedDrive_)
                    : inputL*smoothedInput_);
            const double triggerR = lookahead == 0 && !osEnabled
                ? colouredIn[1] : (characterPre
                    ? colour(inputR*smoothedInput_,parameters_.character,smoothedDrive_)
                    : inputR*smoothedInput_);
            const double trigger[2] = {
                sideLeft ? safe(sideLeft[i]) : triggerL,
                sideRight ? safe(sideRight[i]) : (sideLeft ? safe(sideLeft[i]) : triggerR)
            };
            double detectorDb[2] {};
#if defined(APEX_LITE) && APEX_LITE
            double levels[2]{};
#endif
            for (int c = 0; c < (stereo ? 2 : 1); ++c)
            {
                auto& state = channels_[static_cast<std::size_t>(c)];
                state.hpLow = hpCoeff_ * state.hpLow + (1.0 - hpCoeff_) * trigger[c];
                double filtered = !clean && parameters_.sidechainHighpassHz > 0.0
                                    ? trigger[c] - state.hpLow : trigger[c];
                state.lpLow = lpCoeff_ * state.lpLow + (1.0 - lpCoeff_) * filtered;
                if (!clean && parameters_.sidechainLowpassHz < 19999.0)
                    filtered = state.lpLow;
                // Four true parametric bells operate ONLY on the detector
                // path, never the vocal/track audio. No block allocations.
#if defined(APEX_LITE) && APEX_LITE
                for(std::size_t k=0;k<count;++k)
                {
                    const auto band=bands[k];
                    const auto& coeff=bellCoefficients_[band];
#else
                for(std::size_t band=0;band<bellCoefficients_.size();++band)
                {
                    const auto& coeff=bellCoefficients_[band];
                    if(!coeff.enabled) continue;
#endif
                    auto& filter=state.bellState[band];
                    const double out=coeff.b0*filtered+filter.z1;
                    filter.z1=coeff.b1*filtered-coeff.a1*out+filter.z2;
                    filter.z2=coeff.b2*filtered-coeff.a2*out;
                    if(std::abs(filter.z1)<1.0e-25) filter.z1=0.0;
                    if(std::abs(filter.z2)<1.0e-25) filter.z2=0.0;
                    filtered=std::isfinite(out) ? std::clamp(out,-100.0,100.0) : 0.0;
                }
                // Smooth / opto-like modes use an RMS-ish detector.
                const bool rms = style == 2 || style == 6
                              || style == 9 || style == 11;
                const double energy = filtered * filtered;
                state.rms = detectorCoeff_ * state.rms
                          + (1.0 - detectorCoeff_) * energy;
                const double level = rms ? std::sqrt(std::max(0.0, state.rms))
                                         : std::abs(filtered);
                const double feedback = (style == 7 || style == 8)
                    ? state.lastGain : 1.0;
#if defined(APEX_LITE) && APEX_LITE
                levels[c]=std::max(1.0e-9,level*feedback);
#else
                detectorDb[c] = amplitudeDb(level * feedback);
#endif
            }
#if defined(APEX_LITE) && APEX_LITE
            const double hi=std::max(levels[0],levels[1]);
            const double lo=std::min(levels[0],levels[1]);
            // At full link, x + (y - x) equals y exactly when the
            // subtraction is exact. For 0 < hi < 1 and lo > hi^2 both
            // dB values have the same sign and differ by less than a
            // factor of two (Sterbenz). Leave headroom for log rounding
            // and retain both conversions outside this safe interval.
            if(!stereo || lo==hi || (link==1.0 && lo>1.01*hi*hi))
                detectorDb[0]=detectorDb[1]=hi==1.0e-9 ? amplitudeDb(1.0e-9) : amplitudeDb(hi);
            else
            {
                detectorDb[0]=amplitudeDb(levels[0]);
                detectorDb[1]=amplitudeDb(levels[1]);
            }
#else
            if (!stereo) detectorDb[1] = detectorDb[0];
#endif
            const auto louder = std::max(detectorDb[0], detectorDb[1]);
            if (louder > -70.0)
                trackedLevelDb_ = thresholdTrackingCoeff_ * trackedLevelDb_
                                + (1.0 - thresholdTrackingCoeff_) * louder;
            const double correction = !clean && parameters_.autoThreshold
                ? std::clamp(trackedLevelDb_ + 18.0, -18.0, 18.0) : 0.0;
            smoothedAutoCorrection_ = smooth(smoothedAutoCorrection_, correction);
            const double threshold = std::clamp(smoothedThreshold_ + smoothedAutoCorrection_, -72.0, 18.0);
            double gr[2] {};
            double firstLinkedDb = 0.0, firstTargetDb = 0.0;
#if defined(APEX_LITE) && APEX_LITE
            const bool sameEnvelope=stereo
                && channels_[0].reductionDb==channels_[1].reductionDb
                && holdRemaining_[0]==holdRemaining_[1];
#endif
            for (int c = 0; c < (stereo ? 2 : 1); ++c)
            {
                auto& state = channels_[static_cast<std::size_t>(c)];
                const auto linkedDb = detectorDb[c] + (louder - detectorDb[c]) * link;
                // Reuse the transfer curve only for identical detector
                // values. Keep independent attack, hold and release states.
                const double targetDb = c == 1 && linkedDb == firstLinkedDb
                    ? firstTargetDb
#if defined(APEX_LITE) && APEX_LITE
                    : basic ? std::min(parameters_.rangeDb,
                        precisionKnee(linkedDb-threshold,amount,parameters_.kneeDb))
#endif
                    : desiredReduction(linkedDb, threshold);
                if (c == 0) { firstLinkedDb = linkedDb; firstTargetDb = targetDb; }
#if defined(APEX_LITE) && APEX_LITE
                else if(sameEnvelope && targetDb==firstTargetDb)
                {
                    // The envelope recurrence depends on reduction, hold
                    // and its target only. Never copy detector histories.
                    state.reductionDb=channels_[0].reductionDb;
                    holdRemaining_[1]=holdRemaining_[0];
                    gr[1]=gr[0];
                    state.lastGain=channels_[0].lastGain;
                    continue;
                }
#endif
                if (std::abs(targetDb) > std::abs(state.reductionDb))
                {
                    state.reductionDb = attackCoeff * state.reductionDb
                                      + (1.0 - attackCoeff) * targetDb;
                    holdRemaining_[static_cast<std::size_t>(c)] = static_cast<int>(
                        sampleRate_ * parameters_.holdMs * 0.001);
                }
                else if (holdRemaining_[static_cast<std::size_t>(c)] > 0)
                    --holdRemaining_[static_cast<std::size_t>(c)];
                else
                {
                    // Longer gain reductions recover more slowly; stable at
                    // all host block sizes (the state advances per sample).
                    const double adaptive = !clean && parameters_.autoRelease
                        ? (1.0 + std::clamp(state.reductionDb / 12.0, 0.0, 3.0)) : 1.0;
                   #if defined(APEX_LITE) && APEX_LITE
                    const double release = adaptive != 1.0
                   #else
                    const double release = parameters_.autoRelease
                   #endif
                        ? coefficient(baseRelease * adaptive) : fixedReleaseCoeff;
                    state.reductionDb = release * state.reductionDb
                                      + (1.0 - release) * targetDb;
                }
                if (std::abs(state.reductionDb) < 1.0e-9) state.reductionDb = 0.0;
                gr[c] = std::clamp(state.reductionDb, -parameters_.rangeDb,
                                   parameters_.rangeDb);
                state.lastGain = c == 1 && gr[1] == gr[0]
                    ? channels_[0].lastGain : dbGain(-gr[c]);
            }
            if (!stereo) gr[1] = gr[0];
            // Reuse the identical gain conversion already stored for feedback.
            const double gainL = channels_[0].lastGain;
            const double gainR = stereo ? channels_[1].lastGain : gainL;
            gainReductionDb_ = std::max(0.0, std::max(gr[0], gr[1]));
            // The legacy positive-only GR meter is silent in Upward mode,
            // even though the DSP is actually boosting the audio. Preserve
            // its old API, but expose a separately measured signed meter.
            const double dominantGr = std::abs(gr[0])>=std::abs(gr[1])
                ? gr[0] : gr[1];
            signedGainActionDb_ = dominantGr * smoothedBypass_;
            const double makeup = !clean && parameters_.autoGain
                ? std::clamp((-threshold) * (1.0 - 1.0 / parameters_.ratio) * 0.15,
                             0.0, 12.0) : 0.0;
            smoothedMakeup_ = smooth(smoothedMakeup_, dbGain(makeup));
            const double wetGain = smoothedWet_ * smoothedMakeup_;
            const double compressedL=colouredIn[0]*gainL;
            const double compressedR=colouredIn[1]*gainR;
            // Always maintain neutral tap history when switching character
            // modes so mode Off cannot reveal an old/empty 48-sample tail.
            const double neutralWetL=delayNeutralWet(0,compressedL);
            const double neutralWetR=delayNeutralWet(1,compressedR);
            const double saturatedL=characterPre ? compressedL
                : (osEnabled ? (colourEnabled
                    ? oversamplingPost_[0].processColour(compressedL,
                         parameters_.character,smoothedDrive_)
                    : compressedL) : colour(compressedL,parameters_.character,smoothedDrive_));
            const double saturatedR=characterPre ? compressedR
                : (osEnabled ? (colourEnabled
                    ? oversamplingPost_[1].processColour(compressedR,
                         parameters_.character,smoothedDrive_)
                    : compressedR) : colour(compressedR,parameters_.character,smoothedDrive_));
            // For disabled character, 2x must still delay wet by 48 samples
            // while leaving it unfiltered. Preserve a separate post wet
            // history for this neutral route (including time-varying GR).
            const double postNeutralL = osEnabled && !characterPre
                && !colourEnabled ? neutralWetL : saturatedL;
            const double postNeutralR = osEnabled && !characterPre
                && !colourEnabled ? neutralWetR : saturatedR;
            double yL = postNeutralL*wetGain + alignedX[0]*smoothedDry_;
            double yR = postNeutralR*wetGain + alignedX[1]*smoothedDry_;
            yL *= smoothedOutput_;
            yR *= smoothedOutput_;
            // Bypass recovers the exact original input, with no discontinuous
            // replacement of a playing waveform on button press.
            yL = alignedDryL + (yL - alignedDryL) * smoothedBypass_;
            yR = alignedDryR + (yR - alignedDryR) * smoothedBypass_;
            if (!std::isfinite(yL)) yL = 0.0;
            if (!std::isfinite(yR)) yR = 0.0;
            left[i] = static_cast<float>(std::clamp(yL, -32.0, 32.0));
            if (stereo)
                right[i] = static_cast<float>(std::clamp(yR, -32.0, 32.0));
            outputPeak = std::max(outputPeak, std::max(std::abs(yL), std::abs(yR)));
        }
        inputPeakDb_ = amplitudeDb(inputPeak);
        outputPeakDb_ = amplitudeDb(outputPeak);
    }

private:
    struct BellCoefficients
    {
        double b0=1.0,b1=0.0,b2=0.0,a1=0.0,a2=0.0;
        bool enabled=false;
    };
    struct BellFilterState
    {
        double z1=0.0,z2=0.0;
    };
    struct Channel
    {
        double hpLow = 0.0, lpLow = 0.0, rms = 0.0;
        double reductionDb = 0.0, lastGain = 1.0;
        std::array<BellFilterState,4> bellState {};
    };

    double delayNeutralWet(int channel,double sample) noexcept
    {
        // Processing happens left then right, so track each channel's
        // own write pointer. All samples preserve exact 48-frame delay.
        const auto c=static_cast<std::size_t>(channel);
        auto& write=neutralWetWrite_[c];
        neutralWetHistory_[c][write]=sample;
        const auto read=(write+kOversamplingDryCapacity
              -CharacterOversampling2x::kLatencySamples)%kOversamplingDryCapacity;
        const double delayed=neutralWetHistory_[c][read];
        write=(write+1)%kOversamplingDryCapacity;
        return delayed;
    }

    static double safe (float value) noexcept
    {
        return std::isfinite(value) ? std::clamp(static_cast<double>(value), -32.0, 32.0) : 0.0;
    }
    static double dbGain (double db) noexcept
    {
        return db == 0.0 ? 1.0 : std::exp(db * 0.11512925464970229);
    }
    static double amplitudeDb (double amplitude) noexcept
    {
        return 20.0 * std::log10(std::max(1.0e-9, amplitude));
    }
    double coefficient (double seconds) const noexcept
    {
        return std::exp(-1.0 / (sampleRate_ * std::max(0.000001, seconds)));
    }
    double smooth (double previous, double target) const noexcept
    {
        return smoothingCoeff_ * previous + (1.0 - smoothingCoeff_) * target;
    }
    static double styleAttackScale (int style) noexcept
    {
        constexpr double factors[] = {1.0,0.9,1.8,0.65,0.75,0.8,2.8,1.1,
                                       1.3,3.5,0.85,0.55,1.4,0.65};
        return factors[style];
    }
    static double styleReleaseScale (int style) noexcept
    {
        constexpr double factors[] = {1.0,0.85,1.7,0.75,0.8,1.2,2.0,1.9,
                                       2.2,3.0,0.9,0.8,1.65,2.7};
        return factors[style];
    }
    double desiredReduction (double levelDb, double threshold) const noexcept
    {
        return precisionStaticReductionDb(levelDb,threshold,parameters_);
    }
    static double colour (double input, int mode, double drive) noexcept
    {
        if (mode == 0 || drive <= 0.0) return input;
        const double amount = drive * 0.01;
        const double x = input * (1.0 + 2.0 * amount);
        if (mode == 1) // symmetric soft saturation
            return (1.0 - amount) * input + amount * std::tanh(x) / (1.0 + amount);
        if (mode == 2) // asymmetric harmonic shape, zero crossing preserved
            return (1.0 - amount) * input + amount * (x / (1.0 + std::abs(x)));
        // 'Bright': restrained soft clip with increasing high-level edge.
        return (1.0 - amount) * input + amount * (x - (x*x*x) / (3.0 + x*x));
    }

    Parameters parameters_ {};
    double sampleRate_ = 48000.0, smoothingCoeff_ = 0.0;
    double detectorCoeff_ = 0.0;
    double thresholdTrackingCoeff_ = 0.0, trackedLevelDb_ = -18.0;
    double hpCoeff_ = 0.0, lpCoeff_ = 0.0;
    std::array<Channel,2> channels_ {};
    std::array<BellCoefficients,4> bellCoefficients_ {};
    std::array<SidechainBellBand,4> cachedBellSettings_ {};
    double cachedHpHz_ = 0.0, cachedLpHz_ = 0.0;
    std::uint64_t detectorCoefficientRebuilds_ = 0;
    bool detectorFilterCacheValid_ = false;
    // Preallocated per-channel ring: ~64 KiB. No dynamic allocation in
    // prepare(), setParameters() or process() (RT-safe, block invariant).
    static constexpr std::size_t kLookaheadCapacity = 8192;
    std::array<std::array<float,kLookaheadCapacity>,2> lookaheadHistory_ {};
    std::size_t lookaheadWrite_ = 0;
    int lookaheadSamples_ = 0;
    static constexpr std::size_t kOversamplingDryCapacity = 64;
    std::array<std::array<float,kOversamplingDryCapacity>,2> oversamplingDryHistory_ {};
    std::array<std::array<float,kOversamplingDryCapacity>,2> oversamplingWetInputHistory_ {};
    std::size_t oversamplingDryWrite_ = 0;
    std::array<std::array<double,kOversamplingDryCapacity>,2> neutralWetHistory_ {};
    std::array<std::size_t,2> neutralWetWrite_ {};
    std::array<CharacterOversampling2x,2> oversamplingPre_ {};
    std::array<CharacterOversampling2x,2> oversamplingPost_ {};
    std::array<int,2> holdRemaining_ {};
    double smoothedInput_ = 1.0, smoothedWet_ = 1.0, smoothedOutput_ = 1.0;
    double smoothedDry_ = 0.0, smoothedBypass_ = 1.0, smoothedThreshold_ = -18.0;
    double smoothedMakeup_ = 1.0, smoothedDrive_ = 0.0, smoothedAutoCorrection_ = 0.0;
    double gainReductionDb_ = 0.0, signedGainActionDb_ = 0.0;
    double inputPeakDb_ = -120.0, outputPeakDb_ = -120.0;
    bool initialised_ = false;
};
} // namespace APEX::PrecisionC3

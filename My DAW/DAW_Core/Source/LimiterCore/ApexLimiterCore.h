#pragma once
// APEX Bubblegum Limiter — original C++17 predictive peak limiting DSP.
// NOT a clone of FabFilter's proprietary algorithms. No JUCE dependency.
// All ring/deque storage is allocated in prepare(), never in process().
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <cstdint>
#include <vector>

namespace APEX { namespace Limiter {

enum class Style : int { Transparent, Punchy, Dynamic, Allround,
                         Aggressive, Modern, Bus, Safe };

struct Settings
{
    double gainDb = 0.0;
    double ceilingDb = -1.0;
    double lookaheadMs = 5.0;
    double attackMs = 0.5;
    double releaseMs = 140.0;
    bool autoRelease = false; // music-dependent decay, off preserves old DSP
    double channelLink = 1.0; // attack / transient stereo link
    double releaseLink = 1.0; // independent release stereo link
    int style = static_cast<int>(Style::Modern);
    int detectorQuality = 2; // 0=sample peak, 1=2x, 2=4x, 3=8x
    bool truePeak = true;
    bool bypass = false;
    bool unityGain = false;
    bool audition = false;
    bool dcFilter = false;
    int ditherMode = 0; // 0 off, 1 TPDF, 2 first-order noise shaping
    int ditherBits = 24;

    static Settings sanitized(Settings p) noexcept
    {
        if (!std::isfinite(p.gainDb)) p.gainDb = 0.0;
        if (!std::isfinite(p.ceilingDb)) p.ceilingDb = -1.0;
        if (!std::isfinite(p.lookaheadMs)) p.lookaheadMs = 5.0;
        if (!std::isfinite(p.attackMs)) p.attackMs = 0.5;
        if (!std::isfinite(p.releaseMs)) p.releaseMs = 140.0;
        if (!std::isfinite(p.channelLink)) p.channelLink = 1.0;
        if (!std::isfinite(p.releaseLink)) p.releaseLink = 1.0;
        p.gainDb = std::clamp(p.gainDb, 0.0, 30.0);
        p.ceilingDb = std::clamp(p.ceilingDb, -30.0, 0.0);
        p.lookaheadMs = std::clamp(p.lookaheadMs, 0.1, 20.0);
        p.attackMs = std::clamp(p.attackMs, 0.01, 1000.0);
        p.releaseMs = std::clamp(p.releaseMs, 10.0, 3000.0);
        p.channelLink = std::clamp(p.channelLink, 0.0, 1.0);
        p.releaseLink = std::clamp(p.releaseLink, 0.0, 1.0);
        p.style = std::clamp(p.style, 0, 7);
        p.detectorQuality = std::clamp(p.detectorQuality, 0, 3);
        p.ditherMode = std::clamp(p.ditherMode, 0, 2);
        p.ditherBits = p.ditherBits <= 16 ? 16 : 24;
        return p;
    }
};

class SlidingPeak final
{
public:
    void prepare(int capacity)
    {
        nodes_.assign(static_cast<size_t>(std::max(4,capacity)), Node{});
        clear();
    }
    void clear() noexcept { front_ = 0; count_ = 0; }
    void add(int64_t index, double value, int64_t oldest) noexcept
    {
        if (nodes_.empty()) return;
        const auto capacity = static_cast<int>(nodes_.size());
        while (count_ && nodes_[static_cast<size_t>(front_)].index < oldest)
        {
            if (++front_ == capacity) front_ = 0;
            --count_;
        }
        while (count_)
        {
            int tail = front_ + count_ - 1;
            if (tail >= capacity) tail -= capacity;
            if (nodes_[static_cast<size_t>(tail)].value > value) break;
            --count_;
        }
        // Window never exceeds the preallocated lookahead ring.
        if (count_ == capacity)
        {
            if (++front_ == capacity) front_ = 0;
            --count_;
        }
        int target = front_ + count_;
        if (target >= capacity) target -= capacity;
        nodes_[static_cast<size_t>(target)] = {index, value};
        ++count_;
    }
    double maximum() const noexcept
    {
        return count_ ? nodes_[static_cast<size_t>(front_)].value : 0.0;
    }
private:
    struct Node { int64_t index = 0; double value = 0.0; };
    std::vector<Node> nodes_;
    int front_ = 0, count_ = 0;
};

class Core final
{
public:
    void prepare(double rate,bool useHighRateGainTable=false,
                 bool externalDryBypass=false)
    {
        // When an external host-rate dry lane owns bypass, high-rate Core
        // operates permanently WET. Never allocate or write a duplicate dry
        // ring at 2x..32x. Caller must handle bypass outside Core, AFTER
        // decimation and with correct host-rate latency compensation.
        // Legacy stand-alone Core behavior is unchanged by default.
#if defined(APEX_LIMITER_REFERENCE_EXTERNAL_DRY)
        (void)externalDryBypass;
        externalDryBypass_=false;
#else
        externalDryBypass_=externalDryBypass;
#endif
        // Enabled ONLY for the separately prepared >1x audio-rate DSP.
        // Legacy 1x Core stays bit-identical. No table work in process().
        useHighRateGainTable_=useHighRateGainTable;
        if(useHighRateGainTable_)
        {
            reductionGainTable_.resize(kGainTableSize+1);
            for(int n=0;n<=kGainTableSize;++n)
                reductionGainTable_[static_cast<size_t>(n)]=std::exp(
                    kDbGainExponent*static_cast<double>(n)/kGainTableScale);
        }
        else reductionGainTable_.clear();
        rate_ = std::isfinite(rate) && rate >= 8000.0 ? rate : 48000.0;
        // Reserve FIR's 32 input-frame reconstruction guard in the fixed
        // host-reported latency; the 20ms user lookahead remains available.
        delaySamples_ = std::max(4, static_cast<int>(std::ceil(rate_ * 0.020))
                            + kFirHalf + 4);
        const int capacity = delaySamples_ + kGroup;
        for (auto& c : channel_)
        {
            c.input.assign(static_cast<size_t>(capacity), 0.0f);
            if(externalDryBypass_) c.dry.clear();
            else c.dry.assign(static_cast<size_t>(capacity), 0.0f);
            c.peak.assign(static_cast<size_t>(capacity), 0.0f);
            c.maximum.prepare(capacity);
        }
        prepareFIRCoefficients();
        reset();
    }
    void reset() noexcept
    {
        for (auto& c : channel_)
        {
            std::fill(c.input.begin(), c.input.end(), 0.0f);
            std::fill(c.dry.begin(), c.dry.end(), 0.0f);
            std::fill(c.peak.begin(), c.peak.end(), 0.0f);
            c.maximum.clear();
            c.dcX = c.dcY = c.reduction = 0.0;
            c.ditherError=0.0;
            c.cachedPeak=-1.0;
            c.cachedCeiling=-1.0;
            c.cachedRequiredDb=0.0;
            c.rng = (&c == &channel_[0]) ? 0x12345678u : 0x91ABCDEFu;
        }
        index_ = 0;
        writeSlot_ = 0;
        lookaheadSamples_ = -1;
        runningGain_ = 1.0;
        bypassBlend_ = settings_.bypass ? 0.0 : 1.0;
        reductionMeterDb_ = 0.0;
        blockReductionMaxDb_ = 0.0;
        peakInput_ = 0.0;
        peakOutput_.fill(0.0);
    }
    void setSettings(Settings p) noexcept { settings_ = Settings::sanitized(p); }
    const Settings& getSettings() const noexcept { return settings_; }
    int latencySamples() const noexcept { return delaySamples_; }
    double reductionDb() const noexcept { return reductionMeterDb_; }
    // Maximum instantaneous gain reduction observed in the last process()
    // span. Unlike the end-of-chunk reading, this is invariant to host
    // callback segmentation when accumulated on fixed-time display frames.
    double blockReductionMaxDb() const noexcept { return blockReductionMaxDb_; }
    double inputPeak() const noexcept { return peakInput_; }
    double outputPeak(size_t channel) const noexcept { return peakOutput_[channel]; }
    double outputPeak() const noexcept { return std::max(peakOutput_[0],peakOutput_[1]); }

    void process(float* left, float* right, int frames) noexcept
    {
#if defined(APEX_LITE) && APEX_LITE
        // A native, fully wet stereo bus with linked attack AND release
        // needs only one peak-to-dB conversion. Requalify every block so
        // automation and independent envelope histories stay authoritative.
        if (right && left!=right && settings_.channelLink==1.0 && settings_.releaseLink==1.0
            && channel_[0].reduction==channel_[1].reduction && !settings_.ditherMode
            && !settings_.unityGain && !settings_.audition && !settings_.bypass
            && bypassBlend_==1.0 && !externalDryBypass_ && !useHighRateGainTable_)
            return processImpl<true>(left,right,frames);
#endif
        processImpl<false>(left,right,frames);
    }
private:
    template<bool linkedWet>
    void processImpl(float* left, float* right, int frames) noexcept
    {
        if (!left || frames <= 0 || channel_[0].input.empty()) return;
        const bool stereo = linkedWet || (right && right != left);
        const int count = static_cast<int>(channel_[0].input.size());
        const int lookahead = std::clamp(static_cast<int>(std::lround(
            settings_.lookaheadMs * rate_ / 1000.0)), 1,
            delaySamples_ - kFirHalf - 2);
        if (lookahead != lookaheadSamples_)
        {
            // Re-seed prediction on control changes; output's local
            // instantaneous guard remains active during the transition.
            for (auto& c : channel_) c.maximum.clear();
            lookaheadSamples_ = lookahead;
        }
        const double ceiling = std::pow(10.0, settings_.ceilingDb / 20.0);
        const double targetGain = std::pow(10.0, settings_.gainDb / 20.0);
        const double smooth = std::exp(-1.0 / (0.005 * rate_));
        const double bypassSmooth = std::exp(-1.0 / (0.003 * rate_));
        const double dcPole = std::exp(-2.0 * 3.141592653589793 * 12.0 / rate_);
        static constexpr double attackScale[]  = {1.0,0.6,1.5,1.1,0.3,0.65,0.8,1.9};
        static constexpr double releaseScale[] = {1.3,0.7,0.75,1.0,0.5,0.85,0.6,2.2};
        const int style = settings_.style;
        const double attackCoeff = std::exp(-1.0 / std::max(1.0,
            settings_.attackMs * 0.001 * rate_ * attackScale[style]));
        const double releaseCoeff = std::exp(-1.0 / std::max(1.0,
            settings_.releaseMs * 0.001 * rate_ * releaseScale[style]));
        // Auto Release OFF remains bit-identical to existing sessions.
        // When enabled, deeper ongoing GR receives a longer recovery,
        // interpolated per sample between two PRECOMPUTED coefficients.
        // Unlike calling exp() per high-rate sample, this is suitable for
        // 8x/16x/32x processing without a new transcendental hot path.
        const double slowReleaseCoeff = settings_.autoRelease
            ? std::exp(-1.0 / std::max(1.0,
                settings_.releaseMs * 0.004 * rate_ * releaseScale[style]))
            : releaseCoeff;
        const double link = settings_.channelLink;
#if defined(APEX_LITE) && APEX_LITE
        constexpr bool cachePeak=true;
#else
        const bool cachePeak=useHighRateGainTable_;
#endif
        const double desiredBlend = settings_.bypass ? 0.0 : 1.0;
        // High-rate JUCE hosting has its OWN phase-aligned dry bypass lane.
        // With the internal bypass blend already exactly WET, reading the
        // Core's high-rate dry ring and updating the blend is redundant.
        // Continue to WRITE dry history so automation that enables the
        // internal bypass can still transition correctly next callback.
        // Keep the 1x and all in-flight bypass crossfades unchanged.
#if defined(APEX_LIMITER_REFERENCE_HIGH_RATE_DRY)
        const bool skipHighRateDryBlend=!linkedWet && externalDryBypass_;
#else
        const bool skipHighRateDryBlend=!linkedWet && (externalDryBypass_
            || (useHighRateGainTable_ && !settings_.bypass && bypassBlend_==1.0));
#endif
        peakInput_ = 0.0;
        peakOutput_.fill(0.0);
        blockReductionMaxDb_ = 0.0;
#if defined(APEX_LITE) && APEX_LITE
        // The extra eight ring slots let us stage exactly eight input
        // frames without overwriting any unread delayed audio. Leave
        // overlapping channel views and a short remainder on the scalar path.
        const auto laddr=reinterpret_cast<std::uintptr_t>(left);
        const auto raddr=reinterpret_cast<std::uintptr_t>(right);
        const bool grouped=settings_.truePeak && settings_.detectorQuality>0
            && (!stereo || (laddr<raddr?raddr-laddr:laddr-raddr)
                >=static_cast<size_t>(frames)*sizeof(float));
        // Identical reductions stay identical if attack and release
        // both follow the fully linked target for this entire span.
        // Preserve two separate envelopes after mono or partial linking.
        const bool sharedEnvelope=linkedWet || (stereo && link==1.0 && settings_.releaseLink==1.0
            && channel_[0].reduction==channel_[1].reduction);
        double gains[kGroup]{};
        int remaining=0;
#endif
        for (int i=0; i<frames; ++i, ++index_)
        {
#if defined(APEX_LITE) && APEX_LITE
            if (grouped && remaining==0 && index_>=kFirTaps-1 && frames-i>=kGroup)
            {
                double gain=runningGain_;
                for(auto& g:gains)
                    g=gain=smooth*gain+(1.0-smooth)*targetGain;
                stageDetector(left+i,stereo?right+i:nullptr,gains,count,dcPole);
                remaining=kGroup;
            }
            if (remaining>0)runningGain_=gains[kGroup-remaining];
            else
#endif
                runningGain_ = smooth * runningGain_ + (1.0-smooth) * targetGain;
            if(!linkedWet && !skipHighRateDryBlend)
                bypassBlend_ = bypassSmooth * bypassBlend_ + (1.0-bypassSmooth) * desiredBlend;
            // The audio ring writes sequentially. Avoid a 64-bit integer
            // remainder on every high-rate sample (1.536M/s at 32x/48k).
            const int w = writeSlot_;
            if (++writeSlot_ == count) writeSlot_ = 0;
            const int64_t outputIndex = index_ - delaySamples_;
            const int64_t keyIndex = outputIndex + lookahead;
            double raw[2] = {safe(left[i]), stereo ? safe(right[i]) : 0.0};
            double delayed[2] = {0, 0};
            double dryDelayed[2] = {0, 0};
            double required[2] = {0, 0};
            const int active = stereo ? 2 : 1;
            for (int ch=0; ch<active; ++ch)
            {
                auto& c = channel_[static_cast<size_t>(ch)];
#if defined(APEX_LITE) && APEX_LITE
                if (remaining==0)
#endif
                {
                    writeInput(c,w,raw[ch],runningGain_,dcPole);
                    if (settings_.truePeak && settings_.detectorQuality > 0
                        && index_ >= 2*kFirHalf-1)
                    {
                        // Reconstruction of the interval [n-32,n-31) requires
                        // inputs through n. Its peak is stored 32 samples back.
                        // Fixed latency reserves this full FIR lookahead so that
                        // the peak deque only reads completed measurements.
                        int peakSlot=w-kFirHalf;
                        if (peakSlot < 0) peakSlot += count;
                        double reconstructionPeak=c.peak[static_cast<size_t>(peakSlot)];
                        const int quality=settings_.detectorQuality;
                        const int factor=1 << quality;
                        for(int phase=1;phase<factor;++phase)
                        {
                            const auto& taps=firCoefficients_[static_cast<size_t>(quality)]
                                                             [static_cast<size_t>(phase)];
                            double sample=0.0;
                            for(int tap=0;tap<kFirTaps;++tap)
                            {
                                // source=index_+tap-(2*kFirHalf-1).
                                // With fixed lookahead capacity, wrap at most once.
                                int slot=w+tap-(2*kFirHalf-1);
                                if (slot < 0) slot += count;
                                sample+=taps[static_cast<size_t>(tap)]
                                       *c.input[static_cast<size_t>(slot)];
                            }
                            reconstructionPeak=std::max(reconstructionPeak,std::abs(sample));
                        }
                        c.peak[static_cast<size_t>(peakSlot)]
                            =static_cast<float>(reconstructionPeak);
                    }
                }
                if (keyIndex >= 0)
                {
                    int keySlot=w+lookahead-delaySamples_;
                    if (keySlot < 0) keySlot += count;
                    c.maximum.add(keyIndex,
                        c.peak[static_cast<size_t>(keySlot)], outputIndex);
                }
                const double future = c.maximum.maximum();
                // Keep both queues current, even while linked. In that case
                // compare their linear peaks before converting the larger
                // one. Below the ceiling both map to zero.
                required[ch]=linkedWet ? future
                    : requiredDb(c,future,ceiling,cachePeak);
                if (outputIndex >= 0)
                {
                    int read=w-delaySamples_;
                    if (read < 0) read += count;
                    delayed[ch] = c.input[static_cast<size_t>(read)];
                    if(!skipHighRateDryBlend)
                        dryDelayed[ch] = c.dry[static_cast<size_t>(read)];
                }
                peakInput_ = std::max(peakInput_,std::abs(raw[ch]));
            }
#if defined(APEX_LITE) && APEX_LITE
            if (remaining>0)--remaining;
#endif
            const double maximum=std::max(required[0],required[1]);
            const double linked=linkedWet
                ? requiredDb(channel_[0],maximum,ceiling,cachePeak) : maximum;
            double reductionGain=1.0;
            for (int ch=0; ch<active; ++ch)
            {
                auto& c = channel_[static_cast<size_t>(ch)];
#if defined(APEX_LITE) && APEX_LITE
                if(sharedEnvelope && ch==1)
                {
                    // Only the gain is shared. Each channel still runs its
                    // own delay, peak guard, audition, dither and metering.
                    c.reduction=channel_[0].reduction;
                }
                else
#endif
                {
                    double target=linked;
                    if constexpr (!linkedWet)
                    {
                        const bool rising=required[ch]>c.reduction;
                        const double stereoLink=rising?link:settings_.releaseLink;
                        target=(1.0-stereoLink)*required[ch] + stereoLink*linked;
                    }
                    const double adaptiveReleaseCoeff = settings_.autoRelease
                        ? releaseCoeff + (slowReleaseCoeff-releaseCoeff)
                            * std::clamp(c.reduction/18.0,0.0,1.0)
                        : releaseCoeff;
                    const double coeff=target>c.reduction
                        ? attackCoeff : adaptiveReleaseCoeff;
                    c.reduction = coeff*c.reduction + (1.0-coeff)*target;
                    // Last-resort sample guard: attack automation, unexpected
                    // peaks and bypass transitions must never create NaN/Inf.
#if defined(APEX_LIMITER_REFERENCE_DB_MATH)
                    reductionGain = std::pow(10.0,-c.reduction/20.0);
#else
                    // exp(-ln(10)/20 * reductionDb) is mathematically identical
                    // to pow(10, -reductionDb/20), with bounded floating-point
                    // differences. Reference code remains selectable for A/B.
                    static constexpr double kDbGainExponent=-0.1151292546497022842;
#if defined(APEX_LIMITER_REFERENCE_GAIN_EXP)
                    reductionGain=std::exp(kDbGainExponent*c.reduction);
#else
                    reductionGain=!linkedWet && useHighRateGainTable_
                        ? lookupReductionGain(c.reduction)
                        : (c.reduction == 0.0 ? 1.0 : std::exp(kDbGainExponent*c.reduction));
#endif
#endif
                }
                double processed = delayed[ch] * reductionGain;
                if (std::abs(processed) > ceiling)
                    processed = std::copysign(ceiling,processed);
                if (!linkedWet && settings_.unityGain)
                    processed /= std::max(1.0e-12,runningGain_);
                if (!linkedWet && settings_.audition)
                    processed = processed - delayed[ch];
                // Dither follows the limiter; disabled by default, with two
                // independently seeded bounded channel RNGs. The optional
                // first-order shaping feeds back quantization error only.
                if (!linkedWet && settings_.ditherMode > 0 && !settings_.audition)
                {
                    const double lsb=std::ldexp(1.0,1-settings_.ditherBits);
                    const auto uniform=[&c]() noexcept {
                        c.rng=c.rng*1664525u+1013904223u;
                        return static_cast<double>(c.rng>>8)/16777216.0;
                    };
                    const double tpdf=(uniform()-uniform())*lsb;
                    const double shaped=settings_.ditherMode==2
                        ? std::clamp(c.ditherError,-lsb,lsb)*0.85 : 0.0;
                    const double candidate=processed+tpdf+shaped;
                    const double quantized=std::round(candidate/lsb)*lsb;
                    c.ditherError=settings_.ditherMode==2
                        ? std::clamp(candidate-quantized,-lsb,lsb) : 0.0;
                    processed=std::clamp(quantized,-ceiling,ceiling);
                }
                // Retain the signed zero contributed by the dry lane.
                const double out = linkedWet ? dryDelayed[ch]*0.0 + processed
                    : skipHighRateDryBlend ? processed
                    : dryDelayed[ch]*(1.0-bypassBlend_) + processed*bypassBlend_;
                const float result = static_cast<float>(safe(out));
                if (ch == 0) left[i] = result;
                else right[i] = result;
                peakOutput_[ch] = std::max(peakOutput_[ch],std::abs(static_cast<double>(result)));
            }
            reductionMeterDb_ = std::max(channel_[0].reduction,
                                        stereo ? channel_[1].reduction : 0.0);
            blockReductionMaxDb_ = std::max(blockReductionMaxDb_,reductionMeterDb_);
        }
    }
    // 1/128 dB interpolation of the precise attenuation curve: theoretical
    // relative interpolation error < 1.1e-7 for 0..96 dB. The original
    // exact exp() remains the fallback outside that range and for 1x.
    // Prepare creates all 12,289 double entries OFF the audio thread.
    static constexpr double kDbGainExponent=-0.1151292546497022842;
    static constexpr int kGainTableScale=128;
    static constexpr int kGainTableSize=96*kGainTableScale;
    double lookupReductionGain(double reductionDb) const noexcept
    {
        if(reductionDb<=0.0)return 1.0;
        const double position=reductionDb*kGainTableScale;
        if(!(position<static_cast<double>(kGainTableSize)) ||
           reductionGainTable_.size()!=static_cast<size_t>(kGainTableSize+1))
            return std::exp(kDbGainExponent*reductionDb);
        const auto index=static_cast<size_t>(position);
        const double fraction=position-static_cast<double>(index);
        const double a=reductionGainTable_[index];
        return a+(reductionGainTable_[index+1]-a)*fraction;
    }
    static constexpr int kFirHalf=32;
    static constexpr int kGroup=8;
    static constexpr int kFirTaps=2*kFirHalf;

    // All FIR coefficients are calculated at prepare(), never from process().
    // Phases represent fractional samples in the interval immediately after
    // the stored source sample. DC normalization preserves a unity baseline.
    void prepareFIRCoefficients() noexcept
    {
        constexpr double pi=3.14159265358979323846;
        for(int quality=1;quality<=3;++quality)
        {
            const int factor=1<<quality;
            for(int phase=1;phase<factor;++phase)
            {
                auto& taps=firCoefficients_[static_cast<size_t>(quality)]
                                           [static_cast<size_t>(phase)];
                const double fraction=static_cast<double>(phase)/factor;
                double sum=0.0;
                for(int tap=0;tap<kFirTaps;++tap)
                {
                    const double delta=tap-(kFirHalf-1)-fraction;
                    const double absDelta=std::abs(delta);
                    const double sinc=absDelta<1.0e-12 ? 1.0
                           : std::sin(pi*delta)/(pi*delta);
                    const double window=absDelta>=kFirHalf ? 0.0
                        : 0.42+0.5*std::cos(pi*delta/kFirHalf)
                              +0.08*std::cos(2.0*pi*delta/kFirHalf);
                    const double coefficient=sinc*window;
                    taps[static_cast<size_t>(tap)]=coefficient;
                    sum+=coefficient;
                }
                if(std::abs(sum)>1.0e-12)
                    for(auto& coefficient:taps)coefficient/=sum;
            }
        }
    }
    static double safe(double x) noexcept
    {
        return std::isfinite(x) && std::abs(x) < 1.0e8 ? x : 0.0;
    }
    struct Channel
    {
        std::vector<float> input, dry, peak;
        SlidingPeak maximum;
        double dcX=0, dcY=0, reduction=0, ditherError=0;
        double cachedPeak=-1.0, cachedCeiling=-1.0, cachedRequiredDb=0.0;
        uint32_t rng=0x12345678u;
    };
    static double requiredDb(Channel& c, double future, double ceiling, bool cachePeak) noexcept
    {
        // The SlidingPeak queue returns the identical maximum
        // across many frames. Reuse only an EXACT peak and ceiling
        // match. Lite also enables this at native sample rate.
        // A new user ceiling automatically invalidates this cache.
#if !defined(APEX_LIMITER_REFERENCE_PEAK_LOG)
        if(cachePeak && c.cachedPeak==future
           && c.cachedCeiling==ceiling)
            return c.cachedRequiredDb;
#endif
        const double over=future/std::max(1.0e-12,ceiling);
#if defined(APEX_LIMITER_REFERENCE_DB_MATH)
        const double db=over>1.0 ? 20.0*std::log10(over) : 0.0;
#else
        static constexpr double kNeperToDb=8.68588963806503655;
        const double db=over>1.0 ? kNeperToDb*std::log(over) : 0.0;
#endif
        if(cachePeak)
        {
            c.cachedPeak=future;
            c.cachedCeiling=ceiling;
            c.cachedRequiredDb=db;
        }
        return db;
    }
    // Always retain observed sample peaks. The optional 64-tap FIR
    // estimates fractional peaks, without claiming ITU certification.
    void writeInput(Channel& c,int w,double raw,double gain,double dcPole) noexcept
    {
        double x = raw * gain;
        if (settings_.dcFilter)
        {
            const double high = x - c.dcX + dcPole * c.dcY;
            c.dcX = x; c.dcY = high;
            x = high;
        }
        else { c.dcX = x; c.dcY = 0.0; }
        c.input[static_cast<size_t>(w)] = static_cast<float>(x);
        if(!externalDryBypass_)
            c.dry[static_cast<size_t>(w)] = static_cast<float>(raw);
        c.peak[static_cast<size_t>(w)] = static_cast<float>(std::abs(x));
    }
#if defined(APEX_LITE) && APEX_LITE
    static constexpr int kDetectorSpan=kFirTaps+kGroup-1;
    void stageInput(Channel& c,const float* source,const double* gains,
                    int capacity,double dcPole) noexcept
    {
        int pos=writeSlot_;
        for(int i=0;i<kGroup;++i)
        {
            writeInput(c,pos,safe(source[i]),gains[i],dcPole);
            if(++pos==capacity)pos=0;
        }
    }
    void stageDetector(const float* left,const float* right,const double* gains,
                       int capacity,double dcPole) noexcept
    {
        stageInput(channel_[0],left,gains,capacity,dcPole);
        if(right)stageInput(channel_[1],right,gains,capacity,dcPole);
        int first=writeSlot_-(kFirTaps-1);
        if(first<0)first+=capacity;
        float wrapped[2][kDetectorSpan];
        const auto contiguous = [&](int channel) noexcept -> const float*
        {
            const float* base=channel_[static_cast<size_t>(channel)].input.data();
            if(first+kDetectorSpan<=capacity)return base+first;
            const int tail=capacity-first;
            auto* dest=wrapped[channel];
            std::copy_n(base+first,tail,dest);
            std::copy_n(base,kDetectorSpan-tail,dest+tail);
            return dest;
        };
        const float* l=contiguous(0);
        const float* r=right?contiguous(1):nullptr;
        double peak[kGroup]{};
        detect(l,peak);
        storePeaks(channel_[0],peak,capacity);
        if(r)
        {
            // Compare the complete FIR windows, including both histories.
            // A centred current sample alone cannot identify a mono tail.
            if(std::memcmp(l,r,kDetectorSpan*sizeof(float))!=0)
            {
                std::fill_n(peak,kGroup,0.0);
                detect(r,peak);
            }
            storePeaks(channel_[1],peak,capacity);
        }
    }
    // Keep each fractional phase in tap order. Independent sums may
    // share an input load, never a reduction across taps.
    void detect(const float* input,double* peak) const noexcept
    {
        static constexpr float silence[kDetectorSpan]{};
        if(std::memcmp(input,silence,sizeof(silence))==0)return;
        // One 8x detector group uses 3,584 input values from just
        // 71 distinct floats. Widen once at the original float boundary.
        double widened[kDetectorSpan];
        std::copy_n(input,kDetectorSpan,widened);
        const int quality=settings_.detectorQuality;
#if (defined(__GNUC__) || defined(__clang__)) && (defined(__aarch64__) || defined(__SSE2__))
        // The 4x detector has one triplet of fractional phases. The 8x
        // detector has two triplets plus the same single-phase kernel as 2x.
        int p=1;
        for(;p+2<(1<<quality);p+=3)
            detectPhases<3>(widened,peak,quality,p);
        if(p<(1<<quality))
            detectPhases<1>(widened,peak,quality,p);
#else
        for(int p=1;p<(1<<quality);++p)
        {
            double sum[kGroup]{};
            const auto& taps=firCoefficients_[static_cast<size_t>(quality)]
                                             [static_cast<size_t>(p)];
            for(int tap=0;tap<kFirTaps;++tap)
                for(int lane=0;lane<kGroup;++lane)
                    sum[lane]+=taps[static_cast<size_t>(tap)]*widened[tap+lane];
            for(int lane=0;lane<kGroup;++lane)
                peak[lane]=std::max(peak[lane],std::abs(sum[lane]));
        }
#endif
    }
#if (defined(__GNUC__) || defined(__clang__)) && (defined(__aarch64__) || defined(__SSE2__))
    // Reuse an input pair across independent phases. Each vector lane
    // advances a different output through all 64 taps in original order.
    template<int N>
    void detectPhases(const double* input,double* peak,int quality,int first) const noexcept
    {
        using Pair=double __attribute__((vector_size(16)));
        const auto& phases=firCoefficients_[static_cast<size_t>(quality)];
        Pair sum[N][kGroup/2]{};
#if defined(__clang__)
        // Four adjacent taps share overlapping input pairs. Each phase
        // retains its original 64 ordered multiply-accumulates per lane.
        #pragma clang loop unroll_count(4)
#endif
        for(int tap=0;tap<kFirTaps;++tap)
            for(int lane=0;lane<kGroup;lane+=2)
            {
                Pair x;
                std::memcpy(&x,input+tap+lane,sizeof(x));
                for(int p=0;p<N;++p)
                    sum[p][lane/2]+=phases[static_cast<size_t>(first+p)][static_cast<size_t>(tap)]*x;
            }
        for(int p=0;p<N;++p)
            for(int lane=0;lane<kGroup;++lane)
                peak[lane]=std::max(peak[lane],std::abs(sum[p][lane/2][lane%2]));
    }
#endif
    void storePeaks(Channel& c,const double* peak,int capacity) noexcept
    {
        int start=writeSlot_-kFirHalf;
        if(start<0)start+=capacity;
        for(int i=0;i<kGroup;++i)
        {
            auto& stored=c.peak[static_cast<size_t>(start)];
            stored=static_cast<float>(std::max(static_cast<double>(stored),peak[i]));
            if(++start==capacity)start=0;
        }
    }
#endif
    std::array<Channel,2> channel_;
    bool useHighRateGainTable_=false;
    bool externalDryBypass_=false;
    std::vector<double> reductionGainTable_;
    std::array<std::array<std::array<double,kFirTaps>,8>,4> firCoefficients_{};
    Settings settings_;
    double rate_=48000.0, runningGain_=1.0, bypassBlend_=1.0;
    double reductionMeterDb_=0.0, blockReductionMaxDb_=0.0;
    double peakInput_=0.0;
    std::array<double,2> peakOutput_{};
    int delaySamples_=0, lookaheadSamples_=-1;
    int64_t index_=0;
    int writeSlot_=0;
};

}} // namespace APEX::Limiter

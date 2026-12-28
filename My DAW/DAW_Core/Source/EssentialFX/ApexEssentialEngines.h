#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

// Framework-independent DSP. prepare() owns all allocation; tick() is bounded.
#if defined(APEX_LITE) && APEX_LITE && (defined(__aarch64__) || defined(__SSE2__)) \
    && (defined(__clang__) || (defined(__GNUC__) && __GNUC__ >= 12 && !defined(__FMA__) && !defined(__ARM_FEATURE_FMA)))
 #define APEX_ESSENTIAL_STEREO 1
 #if defined(__aarch64__)
  #include <arm_neon.h>
 #else
  #include <xmmintrin.h>
 #endif
#else
 #define APEX_ESSENTIAL_STEREO 0
#endif
namespace APEX::EssentialFX {
constexpr double pi = 3.14159265358979323846;
inline float finite(float x) noexcept { return std::isfinite(x) ? std::clamp(x, -1.0e6f, 1.0e6f) : 0.0f; }
struct Ramp {
    float value = 0, target = 0, step = 0;
    int remaining = 0, length = 1;
    void prepare(double sr, float initial, double seconds = .02) noexcept {
        length = std::max(1, int(sr * seconds)); value = target = initial; remaining = 0;
    }
    void set(float v) noexcept {
        if (v == target) return;
        target = v; remaining = length; step = (v - value) / float(length);
    }
    float next() noexcept {
        if (remaining > 0) { value += step; if (--remaining == 0) value = target; }
        return value;
    }
};
struct Delay {
    std::vector<float> data;
    size_t write = 0;
    void prepare(size_t n) { data.assign(std::max(size_t(4), n), 0); write = 0; }
    void reset() noexcept { std::fill(data.begin(), data.end(), 0); write = 0; }
    float read(float samples) const noexcept {
        const float d = std::clamp(samples, 1.0f, float(data.size() - 2));
        const auto whole = size_t(d); const float frac = d - float(whole);
        const auto a = write >= whole ? write - whole : write + data.size() - whole;
        const auto b = a ? a - 1 : data.size() - 1;
        return data[a] + frac * (data[b] - data[a]);
    }
    // Four-point interpolation preserves more upper harmonics during slow sweeps.
    float readModulated(float samples) const noexcept {
        if (samples < 2) return read(samples);
        const float delay = std::min(samples, float(data.size()-3));
       #if defined(APEX_LITE) && APEX_LITE
        // The clamped index fits in a signed integer (it indexes a vector
        // of floats). SSE2 can convert it in either direction directly.
        const auto integral = static_cast<std::int64_t>(delay);
        const auto whole = size_t(integral);
        const float u = delay-float(integral);
       #else
        const auto whole = size_t(delay);
        const float u = delay-float(whole);
       #endif
        const auto n = data.size();
        const auto i = write >= whole ? write-whole : write+n-whole;
        const auto cubic = [u](float a,float b,float c,float d) noexcept {
            return b + .5f*u*((c-a) + u*((2*a-5*b+4*c-d) + u*(3*(b-c)+d-a)));
        };
       #if defined(APEX_LITE) && APEX_LITE
        if(i>=2 && i+1<n)
            return cubic(data[i+1],data[i],data[i-1],data[i-2]);
       #endif
        return cubic(data[i+1==n ? 0 : i+1],data[i],data[i==0 ? n-1 : i-1],data[i<2 ? i+n-2 : i-2]);
    }
   #if APEX_ESSENTIAL_STEREO
    // Three independent cubic reads, with the last lane duplicated.
    // Preserve scalar tap order in the weighted sum. Use the original
    // interpolation for sub-two-sample delays at unusual rates.
    float readChorus(const float* tap, float samplesPerMs) const noexcept {
        using Four = float __attribute__((vector_size(16)));
        using Idx = int __attribute__((vector_size(16)));
        const Four raw = Four{tap[0],tap[1],tap[2],tap[2]} * samplesPerMs;
        if(raw[0]<2.f || raw[1]<2.f || raw[2]<2.f)
            return ((0.f+.34f*readModulated(raw[0]))+.38f*readModulated(raw[1]))
                     +.28f*readModulated(raw[2]);
        const float limit=float(data.size()-3);
        const Four delays=raw>limit?limit:raw;
        const Idx j=__builtin_convertvector(delays,Idx);
        const Four u=delays-__builtin_convertvector(j,Four);
        const auto load = [&](size_t whole) noexcept {
            const size_t n = data.size();
            const size_t k = write >= whole ? write-whole : write+n-whole;
            if (k >= 2 && k+1 < n) {
                // The four neighbouring samples need not be vector aligned.
                Four neighbors;
                __builtin_memcpy(&neighbors, data.data()+k-2, sizeof(neighbors));
                return neighbors;
            }
            return Four{data[k<2 ? k+n-2 : k-2], data[k ? k-1 : n-1],
                        data[k], data[k+1==n ? 0 : k+1]};
        };
        const Four p=load(j[0]),q=load(j[1]),r=load(j[2]);
        const Four a{p[3],q[3],r[3],r[3]},b{p[2],q[2],r[2],r[2]},
                   c{p[1],q[1],r[1],r[1]},d{p[0],q[0],r[0],r[0]};
        const Four z=b+.5f*u*((c-a)+u*((2.f*a-5.f*b+4.f*c-d)+u*(3.f*(b-c)+d-a)));
        return ((0.f+.34f*z[0])+.38f*z[1])+.28f*z[2];
    }
   #endif
    void push(float x) noexcept { data[write] = x; if (++write == data.size()) write = 0; }
};

class Widener {
public:
    void prepare(double sr) {
        rate = sr;
        poleValid = false;
        constexpr double ms[] = {3.17, 7.43, 11.73};
        for (size_t i = 0; i < lines.size(); ++i) {
            const size_t samples = size_t(std::ceil(sr * ms[i] / 1000));
           #if defined(APEX_LITE) && APEX_LITE
            // Integral allpass delay. The read position is the slot we
            // overwrite next. Match the old minimum capacity of 4 minus 2.
            lines[i].data.assign(std::max(size_t(2), samples), 0);
           #else
            lines[i].prepare(samples + 2);
           #endif
        }
        reset();
    }
    void reset() noexcept { for (auto& d : lines) d.reset(); hpIn = {}; hpOut = {}; }
    void tick(float& left, float& right, float width, float lowHz, bool mono) noexcept {
        float decorrelated = (left + right) * .5f;
        for (auto& d : lines) {
           #if defined(APEX_LITE) && APEX_LITE
            const float delayed = d.data[d.write];
           #else
            const float delayed = d.read(float(d.data.size() - 2));
           #endif
            const float y = delayed - .63f * decorrelated;
            d.push(decorrelated + .63f * y); decorrelated = y;
        }
        // The three allpasses feed an immediate (-.63)^3 copy into Side.
        // Cancel that direct component so a centred transient starts centred.
        decorrelated += (.63f*.63f*.63f) * ((left + right)*.5f);
        // Remove bass from the *added* side signal. Original L/R are untouched.
        // Recompute on every moving sample, but reuse the exact pole once settled.
        if (!poleValid || lowHz != lastHz) {
            lastHz = lowHz;
            pole = float(std::exp(-2 * pi * std::min(double(lowHz), rate * .45) / rate));
            poleValid = true;
        }
        const float a = pole;
        for (size_t i = 0; i < hpIn.size(); ++i) {
            const float y = a * (hpOut[i] + decorrelated - hpIn[i]);
            hpIn[i] = decorrelated; hpOut[i] = y; decorrelated = y;
        }
        const float side = width * .005f * decorrelated;
        left += side; right -= side;
        if (mono) left = right = (left + right) * .5f;
    }
private:
    double rate = 48000;
    float lastHz = 0, pole = 0;
    bool poleValid = false;
    std::array<Delay, 3> lines;
    std::array<float, 2> hpIn{}, hpOut{};
};

class Modulation {
public:
    void prepare(double sr) {
        rate = sr;
        for (auto& d : lines) d.prepare(size_t(sr * .08) + 8);
        const auto pole = [sr](double hz) { return float(1 - std::exp(-2*pi*hz/sr)); };
        bassPole = pole(115);
        airPole = pole(9300);
        feedbackPole = pole(6400);
        dcPole = pole(65);
        reset();
    }
    void reset() noexcept {
        for (auto& line : lines) line.reset();
        tone = {};
        phase = 0;
    }

    // The display and audio path use the same trajectories. Frequencies are
    // multiples of 1/1000 of Rate, so every oscillator wraps continuously.
    static constexpr double cycle = 1000.;
    // Fold one cycle onto [-pi/2, pi/2] before evaluating the sine.
    // The error stays below 1e-7 without a table or audio-thread setup.
    static double waveAt(double cycles) noexcept {
        double f = cycles - std::floor(cycles);
        if (f > .75) f -= 1.;
        else if (f > .25) f = .5-f;
        return sineKernel(f);
    }
private:
    template<class T> static T sineKernel(T f) noexcept {
        const T x = 2*pi*f, z = x*x;
        return x*(1.+z*(-1./6.+z*(1./120.+z*(-1./5040.
                     +z*(1./362880.-z/39916800.)))));
    }
   #if APEX_ESSENTIAL_STEREO
    using Stereo = double __attribute__((vector_size(16)));
    // Pair independent oscillator phases, retaining the original double precision.
    static Stereo stereoWave(Stereo cycles) noexcept {
       #if defined(__aarch64__)
        const Stereo f = cycles - vrndmq_f64(cycles);
       #else
        // Internal phases are bounded to [-1,1200]. SSE2 has truncation
        // but no floor instruction, so correct negative fractions.
        using Whole = int __attribute__((vector_size(8)));
        const auto integer = __builtin_convertvector(cycles, Whole);
        const Stereo q = __builtin_convertvector(integer, Stereo);
        const Stereo f = cycles - (cycles < q ? q-1. : q);
       #endif
        return sineKernel(f > .75 ? f-1. : (f > .25 ? .5-f : f));
    }
   #endif
    static constexpr double phaseOffset[] = {.083, .419, .758};
    static constexpr double driftRate[] = {.113, .157, .097};
    static double chorusDrift(double t, int voice) noexcept {
        return waveAt(t*driftRate[voice]+phaseOffset[voice]);
    }
    static constexpr double ratio[] = {.773, 1., 1.197};
    static constexpr double spread[] = {.34, -.106, .281};
    static constexpr float position[] = {-1.75f, .16f, 1.85f};
    static constexpr float travel[] = {4.5f, 3.2f, 3.9f};
   #if APEX_ESSENTIAL_STEREO
    static void stereoTaps(float (&taps)[2][3],double t,float hz,float depth,
                           float delayMs,float width) noexcept {
        const Stereo sides{-.005*width,.005*width};
        const float denom = std::max(1.f,hz*.92f);
        const auto firstTwo = stereoWave(t*Stereo{driftRate[0],driftRate[1]}
                                          +Stereo{phaseOffset[0],phaseOffset[1]});
        using Four = float __attribute__((vector_size(16)));
        Stereo pair[3];
        for (int v=0;v<3;++v) {
           #if defined(__aarch64__)
            const double drift = v<2 ? firstTwo[v] : chorusDrift(t,2);
           #else
            // SSE2 has no scalar floor. Reuse the bounded vector fold for
            // the remaining oscillator, with a zero in the unused lane.
            const double drift = v<2 ? firstTwo[v]
                : stereoWave(Stereo{t*driftRate[2]+phaseOffset[2],0.})[0];
           #endif
            pair[v] = stereoWave(t*ratio[v]+phaseOffset[v]+sides*spread[v]+.049*drift);
        }
        // Keep one voice per lane and narrow to float at the same point
        // as the scalar tap equation, before the excursion adjustment.
        for (int c=0;c<2;++c) {
            const Four osc{float(pair[0][c]),float(pair[1][c]),float(pair[2][c]),0.f};
            const Four motion=denom==1.f?osc:osc/denom;
            const Four ms=delayMs+depth*.01f*(Four{position[0],position[1],position[2],0.f}
                                             +Four{travel[0],travel[1],travel[2],0.f}*motion);
            for (int v=0;v<3;++v) taps[c][v]=ms[v];
        }
    }
   #endif
    static float chorusTapMs(double t, int voice, double side, double drift,
                             float hz, float depth, float delayMs, float width) noexcept {
        // The middle singer stays closer to the centre. The two outside
        // singers lean in different directions and drift independently.
        const double angle = t*ratio[voice] + phaseOffset[voice]
                           + side*.01*width*spread[voice] + .049*drift;
        // Reduce excursion at high rates to avoid large pitch dives.
        const float motion = float(waveAt(angle)) / std::max(1.f, hz*.92f);
        return delayMs + depth*.01f*(position[voice]+travel[voice]*motion);
    }
public:
    static float tapMs(bool chorus, double t, int voice, int channel,
                       float hz, float depth, float delayMs, float width) noexcept {
        const double side = channel == 0 ? -.5 : .5;
        if (chorus)
            return chorusTapMs(t,voice,side,chorusDrift(t,voice),hz,depth,delayMs,width);
        // A curved sweep spends more time at the short end, opening the
        // notches across the upper mids. Keep the two sides phase related.
        return flangerTapMs(float(waveAt(t + side*.18)),delayMs,depth);
    }
private:
    static float flangerTapMs(float wave,float delayMs,float depth) noexcept {
        const float shape = wave - .34f*(1.f-wave*wave);
        return std::max(.05f, delayMs*(1.f + depth*.0095f*shape));
    }
public:
   #if defined(APEX_LITE) && APEX_LITE
    void tick(float& left, float& right, bool chorus, float hz, float depth,
              float delayMs, float spreadOrFeedback, float mix) noexcept {
        if(chorus) render<true>(left,right,hz,depth,delayMs,spreadOrFeedback,mix);
        else render<false>(left,right,hz,depth,delayMs,spreadOrFeedback,mix);
    }
    // Delay positions are independent of the signal and filter state.
    // Compute small runs ahead of the recursive feedback filters when all
    // controls are stationary. Never predict past the end of the host block.
    struct TapFrame { float ms[2][3]; };
    static constexpr int tileSize=16;
    static constexpr bool canTile=APEX_ESSENTIAL_STEREO != 0;
    template<bool chorus>
    void prepareTaps(TapFrame* dest, int count, float hz, float depth,
                     float delayMs, float spreadOrFeedback) noexcept {
       #if APEX_ESSENTIAL_STEREO
        const double step=double(hz)/rate;
        for (int i=0;i<count;++i) {
            auto& taps=dest[i].ms;
            if constexpr (chorus) {
                stereoTaps(taps,phase,hz,depth,delayMs,spreadOrFeedback);
            } else {
                const auto waves=stereoWave(phase+Stereo{-.09,.09});
                for (int c=0;c<2;++c)
                    taps[c][0]=flangerTapMs(float(waves[c]),delayMs,depth);
            }
            // Repeated addition preserves phase rounding and wrap points.
            phase+=step;
            if (phase>=cycle) phase-=cycle;
        }
       #else
        (void)dest; (void)count; (void)hz; (void)depth;
        (void)delayMs; (void)spreadOrFeedback;
       #endif
    }
    template<bool chorus>
    void render(float& left, float& right, float hz, float depth,
                float delayMs, float spreadOrFeedback, float mix,
                [[maybe_unused]] const TapFrame* frame=nullptr) noexcept {
   #else
    void tick(float& left, float& right, bool chorus, float hz, float depth,
              float delayMs, float spreadOrFeedback, float mix) noexcept {
   #endif
        const float dry[] = {left, right};
        float wet[2]{};
        const float feedback = chorus ? 0.f : spreadOrFeedback*.01f;
        const float intensity = depth*.01f;
        const float colour = chorus ? 1.f : std::min(1.f, intensity + std::abs(feedback));
        const float samplesPerMs = float(rate*.001);
       #if APEX_ESSENTIAL_STEREO
        using Four = float __attribute__((vector_size(16)));
        Four tones{};
        float delays[2]{};
        TapFrame immediate;
        if (!frame) {
            prepareTaps<chorus>(&immediate,1,hz,depth,delayMs,spreadOrFeedback);
            frame=&immediate;
        }
        const auto& taps=frame->ms;
       #elif defined(APEX_LITE) && APEX_LITE
        // Each singer has its own drift, common to the two sides at this
        // sample. Keep the stereo offsets and the delay lines independent.
        double drift[3]{};
        if (chorus)
            for (int v=0; v<3; ++v)
                drift[v] = chorusDrift(phase,v);
       #endif
       #if APEX_ESSENTIAL_STEREO
        // Read both combs before either write. Their histories are
        // independent, so their nonlinear feedback can share a vector.
        Four regen{};
        if (!chorus) {
            for (int c=0; c<2; ++c) {
                auto& state=tone[c];
                delays[c]=lines[c].readModulated(taps[c][0]*samplesPerMs);
                state.dc += dcPole*(delays[c]-state.dc);
                state.loop += feedbackPole*((delays[c]-state.dc)-state.loop);
                regen[c]=state.loop;
            }
            const Four energy=1.f+1.6f*regen*regen;
           #if defined(__aarch64__)
            regen/=vsqrtq_f32(energy);
           #else
            regen/=_mm_sqrt_ps(energy);
           #endif
        }
       #endif
        for (int c=0; c<2; ++c) {
            auto& line = lines[size_t(c)];
            auto& state = tone[size_t(c)];
            float delayed = 0;
            if (chorus) {
               #if APEX_ESSENTIAL_STEREO
                delayed=line.readChorus(taps[c],samplesPerMs);
               #else
                constexpr float weight[] = {.34f, .38f, .28f};
                for (int v=0; v<3; ++v) {
                   #if defined(APEX_LITE) && APEX_LITE
                    const float ms = chorusTapMs(phase,v,c == 0 ? -.5 : .5,drift[v],
                                                 hz,depth,delayMs,spreadOrFeedback);
                   #else
                    const float ms = tapMs(true,phase,v,c,hz,depth,delayMs,spreadOrFeedback);
                   #endif
                    delayed += weight[v]*line.readModulated(ms*samplesPerMs);
                }
               #endif
                line.push(dry[c]);
                // Restore some energy lost when adding uncorrelated voices.
                delayed *= 1.f + .39f*std::min(1.f,intensity*3.f);
            } else {
               #if APEX_ESSENTIAL_STEREO
                delayed=delays[c];
                line.push(dry[c]+feedback*regen[c]);
               #else
                const float ms = tapMs(false,phase,0,c,hz,depth,delayMs,0);
                delayed = line.readModulated(ms*samplesPerMs);
                // Band-limit every trip through the comb. The nonlinear
                // return rounds resonances for both feedback polarities.
                state.dc += dcPole*(delayed-state.dc);
                state.loop += feedbackPole*((delayed-state.dc)-state.loop);
                const float regen = state.loop/std::sqrt(1.f+1.6f*state.loop*state.loop);
                line.push(dry[c]+feedback*regen);
               #endif
                delayed *= 1.f-.32f*feedback*feedback;
            }

            // Shape only the delayed signal. Taper the lows to leave room
            // for the direct vocal and soften the high end before colouring.
            state.bass += bassPole*(delayed-state.bass);
            state.air += airPole*(delayed-state.air);
            const float body = delayed - (chorus ? .56f : .24f)*state.bass
                                       - (chorus ? .38f : .27f)*(delayed-state.air);
            // Midpoint evaluation of the nonlinear residual, leaving the
            // small-signal path at its original sample position.
           #if APEX_ESSENTIAL_STEREO
            tones[c*2] = .5f*(body+state.previous);
            tones[c*2+1] = body;
            state.previous = body;
            delays[c] = delayed;
           #else
            const auto residual = [](float x) noexcept {
                return x/std::sqrt(1.f+.68f*x*x) - x;
            };
            const float mid = .5f*(body+state.previous);
            const float shaped = body+.5f*(residual(mid)+residual(body));
            state.previous = body;
            wet[c] = delayed + colour*(shaped-delayed);
           #endif
        }
       #if APEX_ESSENTIAL_STEREO
        // Evaluate the two midpoint and two direct residuals together.
        // Use full-precision square roots and division, without reciprocal estimates.
        const Four power = 1.f+.68f*tones*tones;
       #if defined(__aarch64__)
        const Four residuals = tones/vsqrtq_f32(power)-tones;
       #else
        const Four residuals = tones/_mm_sqrt_ps(power)-tones;
       #endif
        for (int c=0;c<2;++c) {
            const float shaped = tones[c*2+1]+.5f*(residuals[c*2]+residuals[c*2+1]);
            wet[c] = delays[c] + colour*(shaped-delays[c]);
        }
       #endif
       #if !APEX_ESSENTIAL_STEREO
        phase += double(hz)/rate;
        if (phase >= cycle) phase -= cycle;
       #endif
        const float amount = mix*.01f;
        if (amount == 0.f) return;
        const float blend = 1.f + (chorus ? .95f : .64f)*amount*(1.f-amount);
        left = blend*((1.f-amount)*dry[0]+amount*wet[0]);
        right = blend*((1.f-amount)*dry[1]+amount*wet[1]);
    }
private:
    struct Tone { float bass=0, air=0, previous=0, dc=0, loop=0; };
    double rate=48000, phase=0;
    float bassPole=0, airPole=0, feedbackPole=0, dcPole=0;
    std::array<Tone,2> tone{};
    std::array<Delay,2> lines;
};

// Conservative short-impulse repair, not a de-clipper, denoiser or plosive remover.
// Fixed 1 ms + 4 sample lookahead, independent of sensitivity and bypass.
class DeClick {
    struct Channel {
        std::vector<float> raw;
        size_t wrap(int64_t index) const noexcept {
           #if defined(APEX_LITE) && APEX_LITE
            return size_t(index) & (raw.size()-1);
           #else
            return size_t(index) % raw.size();
           #endif
        }
        int64_t time = 0;
        float previous = 0, previous2 = 0, slopeEnvelope = .001f;
        int repairLength = 0, repairPosition = 0;
        float begin = 0, end = 0, beginSlope = 0, endSlope = 0;
        float at(int64_t index) const noexcept { return index < 0 ? 0 : raw[wrap(index)]; }
    };
public:
    void prepare(double sr) {
        rate = sr; warmup = std::max(32, int(std::ceil(sr / 1500))); slopeAlpha = float(1.0-std::pow(.975,48000.0/sr)); lookahead = int(std::ceil(sr * .001)) + 4;
       #if defined(APEX_LITE) && APEX_LITE
        // Only samples t through t+lookahead are read. A power-of-two
        // ring avoids integer division for every sample and candidate.
        size_t capacity = 1;
        while (capacity <= size_t(lookahead)) capacity *= 2;
       #else
        const auto capacity = size_t(lookahead * 2 + 32);
       #endif
        for (auto& c : channels) c.raw.assign(capacity, 0);
        reset();
    }
    int latency() const noexcept { return lookahead; }
    void reset() noexcept {
        for (auto& c : channels) { std::fill(c.raw.begin(), c.raw.end(), 0); c.time = 0;
            c.previous = c.previous2 = 0; c.slopeEnvelope = .001f; c.repairLength = c.repairPosition = 0; }
        repaired = 0;
    }
    uint64_t count() const noexcept { return repaired; }
    void tick(float& left, float& right, float sensitivity, float widthMs, float strength,
              float& dryLeft, float& dryRight, bool countRepairs = true) noexcept {
        dryLeft = channel(channels[0], left, sensitivity, widthMs, strength, countRepairs);
        dryRight = channel(channels[1], right, sensitivity, widthMs, strength, countRepairs);
    }
private:
    static float median(float a, float b, float c) noexcept { return std::max(std::min(a,b), std::min(std::max(a,b),c)); }
    // Keep the shared controls in the caller across both channels.
   #if defined(APEX_LITE) && APEX_LITE && (defined(__clang__) || defined(__GNUC__))
    __attribute__((always_inline))
   #endif
    float channel(Channel& c, float& sample, float sensitivity, float widthMs, float strength, bool countRepairs) noexcept {
        c.raw[c.wrap(c.time)] = sample;
        const int64_t t = c.time++ - lookahead;
        if (t < 0) { sample = 0; return 0; }
        const float original = c.at(t);
        const float slope = c.previous - c.previous2;
        const float floor = .0005f + (100 - sensitivity) * .00009f;
        const float ratio = 4 + (100 - sensitivity) * .12f;
        const float baseline = std::max(floor, c.slopeEnvelope);
        const float edge = original - c.previous - slope;
        // Establish a local slope floor first. Without preceding context an
        // ordinary noisy recording onset can look like an isolated impulse.
        if (t >= warmup && c.repairPosition == 0 && std::abs(edge) > baseline * ratio) {
            const int maximum = std::clamp(int(std::ceil(widthMs * rate / 1000)), 1, lookahead - 4);
            for (int n = 1; n <= maximum; ++n) {
                const float r = c.at(t+n), last = c.at(t+n-1);
                const float s1 = c.at(t+n+1)-r;
                const float exit = r - last - s1;
               #if defined(APEX_LITE) && APEX_LITE
                // local >= baseline. A smaller exit than this lower bound
                // cannot pass, regardless of the next two slopes.
                if (edge * exit >= 0 || std::abs(exit) < baseline * ratio) continue;
               #endif
                const float s2 = c.at(t+n+2)-c.at(t+n+1), s3 = c.at(t+n+3)-c.at(t+n+2);
                const float after = median(std::abs(s1), std::abs(s2), std::abs(s3));
                const float local = std::max(baseline, after);
               #if !defined(APEX_LITE) || !APEX_LITE
                if (edge * exit >= 0) continue;
               #endif
                if (std::abs(exit) < local * ratio || std::abs(edge) < local * ratio) continue;
                // Both sides must support a plausible short bridge. A sustained
                // step, high-frequency tone or long clipped plateau is rejected.
                const float bridge = (r - c.previous) / float(n+1);
                if (std::abs(bridge) > local * 2.5f) continue;
                c.begin = c.previous; c.end = r;
                c.beginSlope = std::clamp(slope, -local*2, local*2);
                c.endSlope = std::clamp(s1, -local*2, local*2);
                c.repairLength = n; c.repairPosition = 1;
                if (strength > .001f && countRepairs) ++repaired;
                break;
            }
        }
        float clean = original;
        if (c.repairPosition > 0) {
            const float span = float(c.repairLength + 1), u = float(c.repairPosition) / span;
            const float u2 = u*u, u3 = u2*u;
            clean = (2*u3-3*u2+1)*c.begin + (u3-2*u2+u)*span*c.beginSlope
                  + (-2*u3+3*u2)*c.end + (u3-u2)*span*c.endSlope;
            if (++c.repairPosition > c.repairLength) c.repairPosition = 0;
        }
        c.slopeEnvelope += slopeAlpha * (std::abs(clean - c.previous) - c.slopeEnvelope);
        c.previous2 = c.previous; c.previous = clean;
        sample = original + strength * .01f * (clean - original);
        return original;
    }
    double rate = 48000;
    float slopeAlpha = .025f;
    int warmup = 32, lookahead = 52;
    uint64_t repaired = 0;
    std::array<Channel, 2> channels;
};
} // namespace APEX::EssentialFX
#undef APEX_ESSENTIAL_STEREO

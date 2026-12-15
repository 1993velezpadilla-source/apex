#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

// Framework-independent DSP. prepare() owns all allocation; tick() is bounded.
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
        const auto a = (write + data.size() - whole) % data.size();
        const auto b = (a + data.size() - 1) % data.size();
        return data[a] + frac * (data[b] - data[a]);
    }
    // Four-point interpolation preserves more upper harmonics during slow sweeps.
    float readModulated(float samples) const noexcept {
        if (samples < 2) return read(samples);
        const float delay = std::min(samples, float(data.size()-3));
        const auto whole = size_t(delay);
        const float u = delay-float(whole);
        const auto i = (write+data.size()-whole)%data.size();
        const float a=data[(i+1)%data.size()], b=data[i];
        const float c=data[(i+data.size()-1)%data.size()], d=data[(i+data.size()-2)%data.size()];
        return b + .5f*u*((c-a) + u*((2*a-5*b+4*c-d) + u*(3*(b-c)+d-a)));
    }
    void push(float x) noexcept { data[write] = x; if (++write == data.size()) write = 0; }
};

class Widener {
public:
    void prepare(double sr) {
        rate = sr;
        constexpr double ms[] = {3.17, 7.43, 11.73};
        for (size_t i = 0; i < lines.size(); ++i) lines[i].prepare(size_t(std::ceil(sr * ms[i] / 1000)) + 2);
        reset();
    }
    void reset() noexcept { for (auto& d : lines) d.reset(); hpIn = {}; hpOut = {}; }
    void tick(float& left, float& right, float width, float lowHz, bool mono) noexcept {
        float decorrelated = (left + right) * .5f;
        for (auto& d : lines) {
            const float delayed = d.read(float(d.data.size() - 2));
            const float y = delayed - .63f * decorrelated;
            d.push(decorrelated + .63f * y); decorrelated = y;
        }
        // The three allpasses feed an immediate (-.63)^3 copy into Side.
        // Cancel that direct component so a centred transient starts centred.
        decorrelated += (.63f*.63f*.63f) * ((left + right)*.5f);
        // Remove bass from the *added* side signal. Original L/R are untouched.
        const float a = float(std::exp(-2 * pi * std::min(double(lowHz), rate * .45) / rate));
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
    std::array<Delay, 3> lines;
    std::array<float, 2> hpIn{}, hpOut{};
};

class Modulation {
public:
    void prepare(double sr) { rate = sr; for (auto& d : lines) d.prepare(size_t(sr * .08) + 8); reset(); }
    void reset() noexcept { for (auto& d : lines) d.reset(); phase = 0; }
    // Feedback belongs only to the flanger; chorus uses three independent taps.
    void tick(float& left, float& right, bool chorus, float hz, float depth,
              float delayMs, float spreadOrFeedback, float mix) noexcept {
        const float dry[] = {left, right}; float wet[2]{};
        const float excursion = chorus ? depth * .06f : depth * .0095f * delayMs;
        for (int c = 0; c < 2; ++c) {
            auto& line = lines[size_t(c)];
            const int voices = chorus ? 3 : 1;
            for (int v = 0; v < voices; ++v) {
                const double offset = chorus ? v / 3.0 + c * spreadOrFeedback / 400.0 : c * .25;
                const float lfo = float(std::sin(2 * pi * (phase + offset)));
                const float ms = std::max(.05f, delayMs + excursion * lfo);
                wet[c] += line.readModulated(ms * float(rate / 1000)) / float(voices);
            }
            line.push(dry[c] + (chorus ? 0 : spreadOrFeedback * .01f * wet[c]));
        }
        phase += double(hz) / rate; if (phase >= 1) phase -= 1;
        const float amount = mix * .01f;
        left = dry[0] + amount * (wet[0] - dry[0]);
        right = dry[1] + amount * (wet[1] - dry[1]);
    }
private:
    double rate = 48000, phase = 0;
    std::array<Delay, 2> lines;
};

// Conservative short-impulse repair, not a de-clipper, denoiser or plosive remover.
// Fixed 1 ms + 4 sample lookahead, independent of sensitivity and bypass.
class DeClick {
    struct Channel {
        std::vector<float> raw;
        int64_t time = 0;
        float previous = 0, previous2 = 0, slopeEnvelope = .001f;
        int repairLength = 0, repairPosition = 0;
        float begin = 0, end = 0, beginSlope = 0, endSlope = 0;
        float at(int64_t index) const noexcept { return index < 0 ? 0 : raw[size_t(index) % raw.size()]; }
    };
public:
    void prepare(double sr) {
        rate = sr; warmup = std::max(32, int(std::ceil(sr / 1500))); slopeAlpha = float(1.0-std::pow(.975,48000.0/sr)); lookahead = int(std::ceil(sr * .001)) + 4;
        for (auto& c : channels) c.raw.assign(size_t(lookahead * 2 + 32), 0);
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
    float channel(Channel& c, float& sample, float sensitivity, float widthMs, float strength, bool countRepairs) noexcept {
        c.raw[size_t(c.time) % c.raw.size()] = sample;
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
                const float s1 = c.at(t+n+1)-r, s2 = c.at(t+n+2)-c.at(t+n+1), s3 = c.at(t+n+3)-c.at(t+n+2);
                const float after = median(std::abs(s1), std::abs(s2), std::abs(s3));
                const float local = std::max(baseline, after);
                const float exit = r - last - s1;
                if (edge * exit >= 0 || std::abs(exit) < local * ratio || std::abs(edge) < local * ratio) continue;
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

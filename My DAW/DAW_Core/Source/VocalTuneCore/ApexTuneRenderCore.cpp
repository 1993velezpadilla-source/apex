#include "ApexTuneRenderCore.h"
#include "ApexPitchCurveCore.h"
#include "ApexFormantCore.h"
#include "../../../../Research/LiveTuneV3/Prototype/PitchShifter.h"
#include "signalsmith-stretch.h"

namespace apex { namespace vocaltune {
namespace {
using Point = ApexPitchCurveCore::CurvePoint;

template<class Value>
float controlAt(int sample, int hop, size_t count, Value value)
{
    const size_t i = std::min((size_t)(sample / hop), count - 1);
    const float a = value(i);
    return a + (value(std::min(i + 1, count - 1)) - a) * ((float)(sample % hop) / hop);
}

// Returning to a unity ratio stops tap drift, but does not imply that the
// shifted waveform has returned to the original sample position. Use a
// complementary fade over the control interval at each actual boundary.
// A single neutral point between two active points is a crossing, not a
// one-sample request to restore the dry signal.
template<class Active>
std::vector<unsigned char> stageActivity(size_t count, Active active)
{
    std::vector<unsigned char> mask(count);
    for (size_t k = 0; k < count; ++k)
        mask[k] = active(k) ? 1 : 0;
    for (size_t k = 1; k + 1 < count; ++k)
        if (mask[k - 1] && mask[k + 1]) mask[k] = 1;
    return mask;
}

float blendStage(float dry, float wet, int sample, int hop,
                 const std::vector<unsigned char>& mask)
{
    const float t = controlAt(sample, hop, mask.size(),
                              [&](size_t k) { return (float)mask[k]; });
    if (t <= 0.f) return dry;
    if (t >= 1.f) return wet;
    return dry + (wet - dry) * (t * t * (3.f - 2.f * t));
}

// Only an unassigned, explicitly detected noise region may keep its natural
// articulation between two moved notes. Check for periodic energy in the PCM
// independently of the note tracker, including below the sibilant noise band.
struct GapPeriod { float hz = 0; bool noise = false; };

GapPeriod measureGap(const float* source, int size, int centre, double rate)
{
    const int stride = std::max(1, (int)std::round(rate / 6000.0));
    constexpr int window = 160;
    std::array<double, 300> low{};
    const int start = centre - (int)low.size() / 2 * stride;
    if (start < 0 || start + (int)low.size() * stride > size) return {};
    for (size_t j = 0; j < low.size(); ++j)
        for (int k = 0; k < stride; ++k)
            low[j] += source[start + (int)j * stride + k];
    const double hz = rate / stride;
    const int first = std::max(2, (int)(hz / 1200)), last = std::min(138, (int)std::ceil(hz / 50));
    std::array<double, 141> corr{};
    double strongest = 0;
    // The reference window is identical at each candidate lag.
    double a = 0;
    for (int j = 0; j < window; ++j) a += low[j] * low[j];
    for (int lag = first - 1; lag <= last + 1; ++lag)
    {
        double cross = 0, b = 0;
        for (int j = 0; j < window; ++j)
        {
            const double x = low[j], y = low[j + lag];
            cross += x * y; b += y * y;
        }
        corr[(size_t)lag] = cross / (std::sqrt(a * b) + 1.e-18);
    }
    for (int lag = first; lag <= last; ++lag)
        if (corr[lag] >= corr[lag-1] && corr[lag] >= corr[lag+1])
            strongest = std::max(strongest, corr[lag]);
    if (strongest < .30) return {0, true};
    for (int lag = first; lag <= last; ++lag)
    {
        const double mid = corr[lag], left = corr[lag-1], right = corr[lag+1];
        if (mid < .90 * strongest || mid < left || mid < right) continue;
        const double curvature = 2 * mid - left - right;
        const double delta = curvature > 1.e-8 ? .5 * (right - left) / curvature : 0.;
        return {(float)(hz / (lag + delta)), false};
    }
    return {};

}

void completePhrase(std::vector<Point>& curve, const ApexTuneAnalysis& analysis,
                    const std::vector<ApexSibilantRegion>& regions,
                    const float* source, int size, double rate)
{
    // Note ownership is independent of detector confidence. Bridge a gap only
    // when both surrounding edits agree. Extend the two ends for a whole-take
    // transposition. An untouched neighbouring note bounds a local edit.
    const auto editedTogether = [](float a, float b) {
        return (a - 1.f) * (b - 1.f) > 0 && std::abs(std::log2(a / b)) < 2.01f / 12.f;
    };
    auto first = std::find_if(curve.begin(), curve.end(), [](const Point& p){return p.periodHz > 0;});
    if (first == curve.end()) return;
    const bool whole = std::all_of(first, curve.end(), [&](const Point& p) {
        return p.periodHz == 0 || editedTogether(first->ratio, p.ratio);
    });
    size_t region = 0;
    for (size_t i = 0; i < curve.size();)
    {
        if (curve[i].periodHz > 0) { ++i; continue; }
        const auto begin = i;
        while (i < curve.size() && curve[i].periodHz == 0) ++i;
        const bool boundary = begin == 0 || i == curve.size();
        const Point left = begin ? curve[begin - 1] : curve[i];
        const Point right = i < curve.size() ? curve[i] : left;
        if ((boundary && !whole) || !editedTogether(left.ratio, right.ratio)) continue;
        for (auto k = begin; k < i; ++k)
        {
            const int pos = (int)k * analysis.hopSamples;
            while (region < regions.size() && regions[region].endSample <= pos) ++region;
            const auto& frame = analysis.frames[std::min(k, analysis.frames.size() - 1)];
            const auto measured = frame.voiced ? GapPeriod{frame.f0Hz, false} : measureGap(source, size, pos, rate);
            if (region < regions.size() && regions[region].startSample <= pos
                && measured.noise) continue;
            const float mix = (float)(k - begin + 1) / (float)(i - begin + 1);
            curve[k].ratio = left.ratio + mix * (right.ratio - left.ratio);
            curve[k].periodHz = measured.hz > 0 ? measured.hz : left.periodHz + mix * (right.periodHz - left.periodHz);
        }
    }
}

template<class Shifter>
void shiftStage(std::vector<float>& audio, const std::vector<Point>& curve, int hop,
                double rate, bool second)
{
    const auto active = stageActivity(curve.size(), [&](size_t k) {
        const float r = curve[k].ratio;
        return second ? (r < .5f || r > 2.f) : r != 1.f;
    });
    auto shifter = std::make_unique<Shifter>();
    shifter->prepare(rate, apex::v3::TransportProfile::Standard25ms);
    const int delay = shifter->nominalDelaySamples(), size = (int)audio.size();
    for (int64_t n = 0; n < (int64_t)size + delay; ++n)
    {
        const int pos = (int)std::clamp<int64_t>(n - delay, 0, size - 1);
        const float ratio = controlAt(pos, hop, curve.size(), [&](size_t k){ return curve[k].ratio; });
        const float hz = controlAt(pos, hop, curve.size(), [&](size_t k){ return curve[k].periodHz; });
        const float firstRatio = std::clamp(ratio, .5f, 2.f);
        const float input = n < size ? audio[(size_t)n] : 0.f;
        const float stageRatio = second ? ratio / firstRatio : firstRatio;
        float guideHz = second ? hz * firstRatio : hz;
        // Above the detector range a multiple-period splice is still in phase.
        while (guideHz > 1000.f) guideHz *= .5f;
        const float shifted = shifter->processSample(input, stageRatio, guideHz);
        if (n >= delay)
        {
            // Each sample is still intact until its nominal delay has elapsed.
            auto& sample = audio[(size_t)pos];
            sample = blendStage(sample, shifted, pos, hop, active);
        }
    }
}

// Delay splices on aspirated vowels can leave low-frequency energy even
// with a fully wet signal. Above an octave, the old fundamental is below
// the lowest harmonic of the edited voice. Reject that band on the Evo
// output, tracking the edited period as the singer glides.
void rejectSubfundamental(std::vector<float>& audio, const std::vector<Point>& pitch, int hop, double rate)
{
    struct HighPass
    {
        double s1 = 0, s2 = 0;
        double tick(double input, double g, double damping)
        {
            const double high = (input - (g + damping) * s1 - s2) / (1 + g * (g + damping));
            const double band = g * high + s1;
            s1 = band + g * high;
            s2 += 2 * g * band;
            return high;
        }
    };
    HighPass first, second;
    const auto coefficient = [&](size_t k) {
        const auto& p = pitch[k];
        const double ramp = std::clamp(2. * (p.ratio - 1.5), 0., 1.);
        const double cutoff = std::min(.40 * rate, .70 * p.periodHz * p.ratio * ramp);
        return std::tan(juce::MathConstants<double>::pi * cutoff / rate);
    };
    double left = coefficient(0);
    for (size_t k = 0; k < pitch.size(); ++k)
    {
        const double right = coefficient(std::min(k+1, pitch.size()-1));
        const size_t start = k * (size_t)hop;
        for (size_t i = start; i < std::min(start + (size_t)hop, audio.size()); ++i)
        {
            const double g = left + (right - left) * (double)(i - start) / hop;
            if (g <= 0) { first = {}; second = {}; continue; }
            audio[i] = (float)second.tick(first.tick(audio[i], g, 1.847759065), g, .765366865);
        }
        left = right;
    }
}

void applyFormants(std::vector<float>& audio, const std::vector<Point>& pitch,
                   const std::vector<float>& formants, int hop, int blockSize, double rate)
{
    const auto active = stageActivity(pitch.size(), [&](size_t k) {
        return pitch[k].ratio != 1.f || formants[k] != 0.f;
    });
    // The spectral stage operates on the single Evo output at unity pitch.
    signalsmith::stretch::SignalsmithStretch<float> filter;
    filter.presetDefault(1, (float)rate);
    filter.reset();
    const int size = (int)audio.size(), latency = filter.inputLatency() + filter.outputLatency();
    std::vector<float> block((size_t)blockSize), output(block.size());
    for (int64_t i = 0; i < (int64_t)size + latency;)
    {
        const int count = (int)std::min<int64_t>(blockSize, (int64_t)size + latency - i);
        const int pos = (int)std::clamp<int64_t>(i + count / 2 - filter.inputLatency(), 0, size - 1);
        const auto ratio = controlAt(pos, hop, pitch.size(), [&](size_t k){return pitch[k].ratio;});
        const auto shift = controlAt(pos, hop, formants.size(), [&](size_t k){return formants[k];});
        const auto hz = pitch[(size_t)pos / hop].periodHz;
        filter.setFormantFactor(std::exp2(shift / 12.f) / ratio);
        filter.setFormantBase(hz * ratio / (float)rate);
        for (int j = 0; j < count; ++j) block[(size_t)j] = i + j < size ? audio[(size_t)(i+j)] : 0.f;
        const float* in[] = {block.data()}; float* out[] = {output.data()};
        filter.process(in, count, out, count);
        for (int j = 0; j < count; ++j)
        {
            const auto dest = i + j - latency;
            if (dest < 0) continue;
            const float pitchRatio = controlAt((int)dest, hop, pitch.size(), [&](size_t k){return pitch[k].ratio;});
            // Keep the same fundamental floor for large shifts.
            const float floor = .35f * std::min(1.f, std::abs(std::log2(pitchRatio)));
            auto& sample = audio[(size_t)dest];
            const float filtered = floor * sample + (1.f - floor) * output[(size_t)j];
            sample = blendStage(sample, filtered, (int)dest, hop, active);
        }
        i += count;
    }
}
} // namespace

ApexTuneRenderCore::Result ApexTuneRenderCore::renderClipMono(
    const float* source, int size, double rate, const ApexTuneAnalysis& analysis,
    const std::vector<ApexTuneNote>& notes, const std::vector<ApexSibilantRegion>& regions, const Params& params)
{
    Result result;
    result.sampleRate = rate;
    if (!source || size <= 0 || !std::isfinite(rate) || rate <= 0)
    {
        result.errorMessage = "Invalid vocal source.";
        return result;
    }
    result.audio.assign(source, source + size);
    if (!notes.empty() && analysis.hopSamples > 0 && !analysis.frames.empty())
    {
        if (analysis.numSourceSamples != size)
        {
            result.errorMessage = "Vocal analysis length differs from the source.";
            return result;
        }
        const int hop = analysis.hopSamples;
        ApexPitchCurveCore::Params pitchParams;
        pitchParams.controlHopSamples = hop;
        auto pitch = ApexPitchCurveCore::buildCurve(analysis, notes, pitchParams);
        // Eliminate round-off on neutral notes before choosing DSP ownership.
        for (auto& point : pitch)
            if (std::abs(point.ratio - 1.f) < 1.e-6f) point.ratio = 1.f;
        completePhrase(pitch, analysis, regions, source, size, rate);
        const bool transposed = std::any_of(pitch.begin(), pitch.end(), [](const Point& p){return p.ratio != 1.f;});
        if (transposed)
        {
            if (rate < 8000 || rate > 384000)
            {
                result.errorMessage = "Vocal Tune supports source rates from 8 to 384 kHz.";
                return result;
            }
            const auto stage = [&](bool second) {
                if (rate <= 96000) shiftStage<apex::v3::PitchShifter>(result.audio, pitch, hop, rate, second);
                else shiftStage<apex::v3::PitchShifterAtRate<384000>>(result.audio, pitch, hop, rate, second);
            };
            stage(false);
            if (std::any_of(pitch.begin(), pitch.end(), [](const Point& p){return p.ratio < .5f || p.ratio > 2.f;}))
                stage(true);
        }
        ApexFormantCore::Params envelope;
        envelope.controlHopSamples = hop;
        if (params.preserveFormants)
        {
            const auto formants = ApexFormantCore::buildFormantCurve(analysis, notes, envelope);
            if (transposed || std::any_of(formants.begin(), formants.end(), [](float v){return v != 0.f;}))
                applyFormants(result.audio, pitch, formants, hop, std::clamp(params.processingBlockSize, 32, 2048), rate);
        }
        if (std::any_of(pitch.begin(), pitch.end(), [](const Point& p){return p.ratio > 1.5f;}))
            rejectSubfundamental(result.audio, pitch, hop, rate);
        const auto gain = ApexFormantCore::buildGainCurve(analysis, notes, envelope);
        for (int i = 0; i < size; ++i)
            result.audio[(size_t)i] *= controlAt(i, hop, gain.size(), [&](size_t k){return gain[k];});
    }
    result.success = true;
    return result;
}
}} // namespace apex::vocaltune

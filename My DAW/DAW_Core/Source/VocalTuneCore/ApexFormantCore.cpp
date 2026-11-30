// =============================================================================
//  ApexFormantCore.cpp
//  See header. Generates ramped per-note formant + gain control curves.
//
//  Drop-in: Source/VocalTuneCore/ApexFormantCore.cpp
// =============================================================================

#include "ApexFormantCore.h"
#include <algorithm>
#include <cmath>

namespace apex { namespace vocaltune {

// -----------------------------------------------------------------------------
void ApexFormantCore::writeRampedSlice (std::vector<float>& curve,
                                        int firstPt, int lastPt,
                                        float value, float outOfRangeValue,
                                        int rampPts)
{
    const int N = (int) curve.size();
    if (N == 0) return;
    firstPt = juce::jlimit (0, N - 1, firstPt);
    lastPt  = juce::jlimit (0, N - 1, lastPt);
    if (lastPt < firstPt) return;

    rampPts = juce::jmax (1, rampPts);
    const int sliceLen = lastPt - firstPt + 1;
    const int usableRamp = juce::jmin (rampPts, sliceLen / 2);

    for (int i = 0; i < sliceLen; ++i)
    {
        float v = value;
        if (usableRamp > 0)
        {
            if (i < usableRamp)
            {
                // Fade in from outOfRangeValue -> value.
                const float t = (float) i / (float) usableRamp;
                v = outOfRangeValue + (value - outOfRangeValue) * t;
            }
            else if (i >= sliceLen - usableRamp)
            {
                // Fade out value -> outOfRangeValue.
                const float t = (float) (sliceLen - 1 - i) / (float) usableRamp;
                v = outOfRangeValue + (value - outOfRangeValue) * t;
            }
        }
        curve[(size_t) (firstPt + i)] = v;
    }
}

// -----------------------------------------------------------------------------
static int numControlPointsFor (const ApexTuneAnalysis& a, int controlHopSamples)
{
    if (a.numSourceSamples <= 0 || controlHopSamples <= 0) return 0;
    return (int) (((int64_t) a.numSourceSamples + controlHopSamples - 1) / controlHopSamples);
}

namespace
{
    struct ControlSpan { int64_t start, end; float value; };
    template<typename ReadValue>
    std::vector<ControlSpan> continuousSpans(const std::vector<ApexTuneNote>& notes,
                                            int sampleCount, ReadValue readValue)
    {
        std::vector<ControlSpan> spans;
        for (const auto& note : notes)
        {
            const int64_t start = std::max<int64_t>(0, note.startSample);
            const int64_t end = std::min<int64_t>(sampleCount, note.endSample);
            if (end <= start) continue;
            spans.push_back({start, end, readValue(note)});
        }
        auto sorted = spans;
        std::stable_sort(sorted.begin(), sorted.end(), [](const auto& a, const auto& b) {
            return a.start < b.start;
        });
        std::vector<ControlSpan> runs;
        for (const auto& span : sorted)
        {
            if (!runs.empty() && span.start <= runs.back().end && span.value == runs.back().value)
                runs.back().end = std::max(runs.back().end, span.end);
            else
            {
                // Keep the existing last-note-wins order for conflicting
                // overlapping edits. Coalescing must not invent a new policy.
                if (!runs.empty() && span.start < runs.back().end) return spans;
                runs.push_back(span);
            }
        }
        return runs;
    }
}

// -----------------------------------------------------------------------------
std::vector<float> ApexFormantCore::buildFormantCurve (const ApexTuneAnalysis& a,
                                                       const std::vector<ApexTuneNote>& notes,
                                                       const Params& p)
{
    const int numPts = numControlPointsFor (a, p.controlHopSamples);
    std::vector<float> curve ((size_t) numPts, 0.0f);

    if (numPts == 0 || notes.empty()) return curve;

    const float ptsPerMs = (float) a.sampleRate / (float) p.controlHopSamples / 1000.0f;
    const int   rampPts  = juce::jmax (1, (int) std::round (p.rampMs * ptsPerMs));

    // Splitting one note with an unchanged formant value must not create
    // new neutral ramps at every internal cut. Ramp only the run's outside.
    const auto spans = continuousSpans(notes, a.numSourceSamples, [&](const auto& n) {
        return juce::jlimit(p.minShift, p.maxShift, n.formantShift);
    });
    for (const auto& span : spans)
    {
        if (std::abs(span.value) < 1.0e-4f) continue;
        const int firstPt = (int) (span.start / p.controlHopSamples);
        const int lastPt = (int) ((span.end - 1) / p.controlHopSamples);
        writeRampedSlice(curve, firstPt, lastPt, span.value, 0.0f, rampPts);
    }

    return curve;
}

// -----------------------------------------------------------------------------
std::vector<float> ApexFormantCore::buildGainCurve (const ApexTuneAnalysis& a,
                                                    const std::vector<ApexTuneNote>& notes,
                                                    const Params& p)
{
    const int numPts = numControlPointsFor (a, p.controlHopSamples);
    std::vector<float> curve ((size_t) numPts, 1.0f);

    if (numPts == 0 || notes.empty()) return curve;

    const float ptsPerMs = (float) a.sampleRate / (float) p.controlHopSamples / 1000.0f;
    const int   rampPts  = juce::jmax (1, (int) std::round (p.rampMs * ptsPerMs));

    const auto spans = continuousSpans(notes, a.numSourceSamples, [](const auto& n) {
        return juce::Decibels::decibelsToGain(n.gainDb);
    });
    for (const auto& span : spans)
    {
        if (span.value == 1.0f) continue;
        const int firstPt = (int) (span.start / p.controlHopSamples);
        const int lastPt = (int) ((span.end - 1) / p.controlHopSamples);
        writeRampedSlice(curve, firstPt, lastPt, span.value, 1.0f, rampPts);
    }

    return curve;
}

}} // namespace apex::vocaltune

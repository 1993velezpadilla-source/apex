// ===========================================================================
// ClipSplitCore.h
// Pure logic for splitting a clip at a specific time position.
//
// SPLIT RULES:
//   - Both halves inherit timePitch unchanged (same mode, pitch, stretch, formant).
//   - sourceOffset advances correctly for the right clip.
//   - sourceStartSample / sourceEndSample are set precisely for each half.
//   - Fades are reset on the cut edge.
//   - TimePitchState is NEVER modified during split.
// ===========================================================================
#pragma once
#include "ArrangementClipModel.h"
#include "TimePitchSerializationCore.h"
#include <cmath>
#include <limits>

namespace ArrangementEditor
{
    struct SplitResult
    {
        ArrangementClipModel left;
        ArrangementClipModel right;
        bool valid = false;
    };

    class ClipSplitCore
    {
    public:
        // Exact steady-state identity playback: prove that resetting the
        // source reader at the cut does not change its sample sequence.
        // Integer ratios are intentional; fractional phase needs a separate
        // persistent source-phase contract before it can be split safely.
        static bool preservesIdentityReadAtSplit(
            int64_t sourceStart, int64_t sourceEnd, int64_t totalSamples,
            int64_t leftStart, int64_t leftEnd, int64_t rightStart, int64_t rightEnd,
            int64_t leftFrames, int64_t rightFrames, double sourceRate, double engineRate,
            bool reversed, int64_t fadeIn, int64_t fadeOut) noexcept
        {
            if (!std::isfinite(sourceRate) || !std::isfinite(engineRate)
                || sourceRate <= 0.0 || engineRate <= 0.0
                || sourceStart < 0 || sourceEnd <= sourceStart || sourceEnd > totalSamples
                || leftFrames <= 0 || rightFrames <= 0
                || fadeIn < 0 || fadeOut < 0 || fadeIn > leftFrames || fadeOut > rightFrames)
                return false;
            const double ratio = sourceRate / engineRate;
            if (!std::isfinite(ratio) || ratio < 1.0 || ratio > 16.0
                || std::floor(ratio) != ratio) return false;
            const auto step = static_cast<int64_t>(ratio);
            const auto span = sourceEnd - sourceStart;
            if (leftFrames > span / step || rightFrames > span / step) return false;
            const auto leftSpan = leftFrames * step;
            const auto rightSpan = rightFrames * step;
            if (leftSpan != span - rightSpan) return false;
            return reversed
                ? leftStart == sourceEnd - leftSpan && leftEnd == sourceEnd
                    && rightStart == sourceStart && rightEnd == leftStart
                : leftStart == sourceStart && leftEnd == sourceStart + leftSpan
                    && rightStart == leftEnd && rightEnd == sourceEnd;
        }

        // Split a clip at splitTime (project time, not clip-relative).
        // Returns two new clips with correct offsets and lengths.
        // Fades are reset on the cut edges.
        static SplitResult splitClip(const ArrangementClipModel& clip, double splitTime)
        {
            SplitResult result;

            if (!std::isfinite(splitTime) || !std::isfinite(clip.startTime)
                || !std::isfinite(clip.length) || clip.length <= 0.0
                || !std::isfinite(clip.visualLength()) || clip.visualLength() <= 0.0)
                return result;
            const double visualLength = juce::jmax(0.000001, clip.visualLength());
            const double visualEndTime = clip.startTime + visualLength;

            if (splitTime <= clip.startTime || splitTime >= visualEndTime)
            {
                result.valid = false;
                return result;
            }

            const double leftVisualLength  = splitTime - clip.startTime;
            const double rightVisualLength = visualEndTime - splitTime;
            const double splitFraction = juce::jlimit(0.0, 1.0, leftVisualLength / visualLength);

            const double leftLength  = clip.length * splitFraction;
            const double rightLength = juce::jmax(0.0, clip.length - leftLength);
            const int64_t sourceStart = clip.sourceStartSample;
            const int64_t sourceEnd = clip.sourceEndSample;
            const bool hasExplicitSourceBounds = sourceEnd > sourceStart;

            // Left clip — same start, shorter end
            result.left = clip;
            result.left.id            = juce::Uuid();
            result.left.length        = leftLength;
            result.left.fadeOutLength = 0.f;
            // sourceEndSample shrinks proportionally (in source-file sample space)
            // sourceOffset and sourceStartSample stay the same
            if (hasExplicitSourceBounds)
            {
                if (sourceStart < 0
                    || (clip.sourceTotalSamples > 0 && sourceEnd > clip.sourceTotalSamples))
                    return {};
                const auto span = sourceEnd - sourceStart;
                const double rounded = std::round(double(span) * splitFraction);
                // An interior timeline cut can round to the first or last
                // source sample. Never let the engine fallback invent a range
                // for an empty fragment (especially after cross-rate trims).
                if (!std::isfinite(rounded) || rounded <= 0.0
                    || rounded >= double(span)
                    || rounded >= double(std::numeric_limits<int64_t>::max()))
                    return {};
                result.left.sourceStartSample = sourceStart;
                result.left.sourceEndSample = sourceStart + static_cast<int64_t>(rounded);
            }

            // Right clip — starts at splitTime, offset moves forward
            result.right = clip;
            result.right.id            = juce::Uuid();
            result.right.startTime     = splitTime;
            result.right.length        = rightLength;
            result.right.fadeInLength  = 0.f;
            result.right.sourceOffset  = clip.sourceOffset + leftLength;
            // sourceStartSample advances to where the left clip ended
            if (hasExplicitSourceBounds)
            {
                result.right.sourceStartSample = result.left.sourceEndSample;
                result.right.sourceEndSample = sourceEnd;
            }

            // Reverse consumes the high end of the source first.
            if (clip.reversed)
            {
                const double rate = clip.sourceSampleRate;
                if (!std::isfinite(rate) || rate <= 0.0 || !std::isfinite(clip.sourceOffset)
                    || clip.sourceOffset < 0.0
                    || clip.sourceOffset * rate >= double(std::numeric_limits<int64_t>::max()))
                    return {};
                const auto start = juce::jmax<int64_t>(sourceStart,
                    (int64_t)std::llround(clip.sourceOffset * rate));
                const auto end = sourceEnd > start ? sourceEnd : clip.sourceTotalSamples;
                if (start < 0 || end <= start
                    || (clip.sourceTotalSamples > 0 && end > clip.sourceTotalSamples))
                    return {};
                const auto consumed = (int64_t)std::llround(double(end-start) * splitFraction);
                if (consumed <= 0 || consumed >= end-start) return {};
                const auto boundary = end-consumed;
                result.left.sourceStartSample = boundary;
                result.left.sourceEndSample = end;
                result.left.sourceOffset = double(boundary)/rate;
                result.right.sourceStartSample = start;
                result.right.sourceEndSample = boundary;
                result.right.sourceOffset = double(start)/rate;
            }

            // TimePitchState: both halves get EXACT copy — no modification
            result.left.timePitch  = TimePitchSerializationCore::inheritForSplit(clip.timePitch);
            result.right.timePitch = TimePitchSerializationCore::inheritForSplit(clip.timePitch);

            result.valid = true;
            return result;
        }
    };

} // namespace ArrangementEditor

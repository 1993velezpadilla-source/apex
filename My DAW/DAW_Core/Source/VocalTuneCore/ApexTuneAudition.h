#pragma once
#include "ApexTuneTypes.h"

namespace apex { namespace vocaltune {

// The UI owns/releases the buffer. The device thread only reads it under a try-lock.
class ApexTuneAudition
{
public:
    using Source = std::shared_ptr<const std::vector<float>>;

    void play(const Source& source, double rate, const ApexTuneNote& note, bool restart)
    {
        if (!source || rate <= 0 || !std::isfinite(rate) || !std::isfinite(note.targetMidi)
            || !std::isfinite(note.detectedMidi)) return;
        const auto end = std::min<int64_t>(note.endSample, source->size());
        const auto start = std::max<int64_t>(0, note.startSample);
        if (end <= start) return;
        const juce::SpinLock::ScopedLockType guard(lock_);
        if (restart || !active_.load() || source_ != source || start_ != start || end_ != end)
            position_ = static_cast<double>(start);
        start_ = start;
        end_ = end;
        source_ = source;
        sourceRate_ = rate;
        pitchRatio_ = std::exp2(juce::jlimit(-127.f, 127.f, note.targetMidi - note.detectedMidi) / 12.0);
        active_.store(true);
    }

    void stop(const Source& source = {})
    {
        const juce::SpinLock::ScopedLockType guard(lock_);
        if (source && source_ != source) return;
        active_.store(false);
        source_.reset();
    }

    void mix(const juce::AudioSourceChannelInfo& block, double deviceRate, bool transportActive = false) noexcept
    {
        if (transportActive)
        {
            active_.store(false);
            return;
        }
        if (!active_.load() || !block.buffer || deviceRate <= 0) return;
        const juce::SpinLock::ScopedTryLockType guard(lock_);
        if (!guard.isLocked() || !source_) return;
        const double step = sourceRate_ * pitchRatio_ / deviceRate;
        const double fade = std::max(1.0, .004 * deviceRate * step);
        for (int i = 0; i < block.numSamples && position_ < end_; ++i, position_ += step)
        {
            const auto index = static_cast<int64_t>(position_);
            const float first = (*source_)[(size_t)index];
            const float next = (*source_)[(size_t)std::min(index + 1, end_ - 1)];
            const float envelope = (float)std::min({1.0, (position_ - start_) / fade, (end_ - position_) / fade});
            const float sample = envelope * (first + (next - first) * (float)(position_ - index));
            for (int ch = 0; ch < block.buffer->getNumChannels(); ++ch)
                block.buffer->setSample(ch, block.startSample + i, sample);
        }
        if (position_ >= end_) active_.store(false);
    }

private:
    Source source_;
    juce::SpinLock lock_;
    std::atomic<bool> active_{false};
    int64_t start_ = 0, end_ = 0;
    double position_ = 0, sourceRate_ = 0, pitchRatio_ = 1;
};

}}

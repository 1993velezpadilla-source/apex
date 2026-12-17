#pragma once

#include <cstdint>

namespace DAW::TakeDiagnostics {

// One owner on the audio thread, sampled only after the recorder drains.
// Six 16-frame calls and one 96-frame call cover equal amounts of audio.
struct DspFrames
{
    std::uint64_t at16 = 0, at32 = 0, at64 = 0, at96 = 0, other = 0;
    int maximum = 0, otherSize = 0; // -1 if the remaining sizes differ

    void observe(int frames) noexcept
    {
        if (frames <= 0) return;
        if (frames > maximum) maximum = frames;
        if (frames == 16) at16 += 16;
        else if (frames == 32) at32 += 32;
        else if (frames == 64) at64 += 64;
        else if (frames == 96) at96 += 96;
        else
        {
            other += static_cast<std::uint64_t>(frames);
            if (otherSize == 0) otherSize = frames;
            else if (otherSize != frames) otherSize = -1;
        }
    }

    std::uint64_t total() const noexcept { return at16 + at32 + at64 + at96 + other; }

    // For the message-thread display only. Keep raw totals until Stop.
    int tenthsOfPercent(std::uint64_t frames) const noexcept
    {
        const auto n = total();
        return n == 0 ? 0 : static_cast<int>((frames * 1000 + n / 2) / n);
    }
};

// Message thread only. One interval per successful REC -> stop, including
// multitrack takes. Never subtract two different device or Oboe sessions.
struct Snapshot
{
    std::uint64_t device = 0;
    unsigned stream = 0, poll = 0;
    int rate = 0, block = 0, queue = 0;
    int gaps = -1, input = -1, output = -1, cpu = -1;
    bool hasInput = false;
    int micQueue = -1, micPeak = -1, corrected = -1;
    std::uint32_t callbacks = 0;

    int nativeFrames = -1, nativeCalls = -1, nativeLate = -1, clipFades = -1;
    int reserve = -1, bridged = -1, lost = -1, stretch = -1;

    bool valid() const noexcept
    {
        return device != 0 && stream != 0 && rate > 0 && block > 0;
    }
};

struct Report
{
    enum class Status { empty, unavailable, changed, measured };
    Status status = Status::empty;
    int rate = 0, block = 0, initialQueue = 0, finalQueue = 0;
    int gaps = -1, input = -1, output = -1, cpu = -1;

    int micStart = -1, micEnd = -1, micPeak = -1, corrected = -1;
    std::uint32_t callbacks = 0;
    std::int64_t padded = -1, rejected = -1, missing = -1;
    std::int64_t jumps = -1, firstJump = -1;
    int signalPaths = 0;
    DspFrames dsp;

    int nativeFrames = -1, nativeCalls = -1, nativeLate = -1, clipFades = -1;
    int reserve = -1, bridged = -1, lost = -1, stretch = -1;

    bool hasEvents() const noexcept
    {
        return (block > 0 && dsp.maximum > block)
            || gaps > 0 || lost > 0 || input > 0 || output > 0 || cpu > 0 || nativeLate > 0 || clipFades > 0
            || padded > 0 || rejected > 0 || missing > 0;
    }
};

inline Report compare(const Snapshot& a, const Snapshot& b) noexcept
{
    Report result;
    if (!a.valid() || !b.valid())
    {
        result.status = Report::Status::unavailable;
        return result;
    }
    if (a.device != b.device || a.stream != b.stream || a.rate != b.rate ||
        a.block != b.block || a.hasInput != b.hasInput)
    {
        result.status = Report::Status::changed;
        return result;
    }

    const auto delta = [](int from, int to) { return from < 0 || to < from ? -1 : to - from; };
    result.status = Report::Status::measured;
    result.rate = a.rate;
    result.block = a.block;
    result.initialQueue = a.queue;
    result.finalQueue = b.queue;
    result.gaps = a.hasInput ? delta(a.gaps, b.gaps) : -1;
    result.cpu = delta(a.cpu, b.cpu);
    result.callbacks = b.callbacks - a.callbacks;
    result.nativeCalls = delta(a.nativeCalls, b.nativeCalls);
    result.nativeLate = delta(a.nativeLate, b.nativeLate);
    result.nativeFrames = result.nativeCalls > 0 ? b.nativeFrames : -1;
    result.clipFades = delta(a.clipFades, b.clipFades);
    if (a.hasInput)
    {
        result.corrected = delta(a.corrected, b.corrected);
        result.reserve = a.reserve == b.reserve ? b.reserve : -1;
        result.bridged = delta(a.bridged, b.bridged);
        result.lost = delta(a.lost, b.lost);
        result.stretch = delta(a.stretch, b.stretch);
    }
    // The endpoint poll is asynchronous. Two reads of one poll or a torn
    // update cannot establish a zero (or non-zero) XRun count for the take.
    if (a.poll != 0 && b.poll > a.poll && ((a.poll | b.poll) & 1u) == 0)
    {
        result.input = a.hasInput ? delta(a.input, b.input) : -1;
        result.output = delta(a.output, b.output);
        if (a.hasInput)
        {
            result.micStart = a.micQueue;
            result.micEnd = b.micQueue;
            result.micPeak = b.micPeak;
        }
    }
    return result;
}

} // namespace DAW::TakeDiagnostics

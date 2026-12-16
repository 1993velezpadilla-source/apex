#pragma once

#include <cstdint>

namespace DAW::TakeDiagnostics {

// Message thread only. One interval per successful REC -> stop, including
// multitrack takes. Never subtract two different device or Oboe sessions.
struct Snapshot
{
    std::uint64_t device = 0;
    unsigned stream = 0, poll = 0;
    int rate = 0, block = 0, queue = 0;
    int gaps = -1, input = -1, output = -1, cpu = -1;
    bool hasInput = false;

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

    bool hasEvents() const noexcept
    {
        return gaps > 0 || input > 0 || output > 0 || cpu > 0;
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
    // The endpoint poll is asynchronous. Two reads of one poll or a torn
    // update cannot establish a zero (or non-zero) XRun count for the take.
    if (a.poll != 0 && b.poll > a.poll && ((a.poll | b.poll) & 1u) == 0)
    {
        result.input = a.hasInput ? delta(a.input, b.input) : -1;
        result.output = delta(a.output, b.output);
    }
    return result;
}

} // namespace DAW::TakeDiagnostics

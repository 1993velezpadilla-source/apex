#include "../../My DAW/DAW_Core/Source/DeviceCore/TakeDiagnosticsCore.h"
#include <cassert>
#include <climits>
#include <initializer_list>

int main()
{
    using namespace DAW::TakeDiagnostics;
    using Status = Report::Status;
    const Snapshot a { 3, 1, 4, 48000, 128, 192, 10, 5, 9, 15, true };
    auto b = a;
    b.poll += 2;
    auto r = compare(a, b);
    assert(r.status == Status::measured && !r.hasEvents());
    assert(r.gaps == 0 && r.input == 0 && r.output == 0 && r.cpu == 0);
    b.gaps += 3; b.input += 2; b.output += 5; b.cpu += 8; b.queue = 384;
    r = compare(a, b);
    assert(r.hasEvents() && r.gaps == 3 && r.input == 2 && r.output == 5 && r.cpu == 8);
    assert(r.initialQueue == 192 && r.finalQueue == 384);
    assert(compare(b, a).cpu == -1 && compare(b, a).gaps == -1);
    b.output = -1; b.input = 1; b.cpu = INT_MIN;
    r = compare(a, b);
    assert(r.input == -1 && r.output == -1 && r.cpu == -1 && r.gaps == 3);
    for (unsigned poll : { 0u, 4u, 7u })
    {
        b = a; b.poll = poll;
        assert(compare(a, b).input == -1 && compare(a, b).output == -1);
    }
    b = a; ++b.device; assert(compare(a, b).status == Status::changed);
    b = a; ++b.stream; assert(compare(a, b).status == Status::changed);
    b = a; b.rate = 44100; assert(compare(a, b).status == Status::changed);
    b = a; b.block = 256; assert(compare(a, b).status == Status::changed);
    b = a; b.hasInput = false; assert(compare(a, b).status == Status::changed);
    assert(compare({}, a).status == Status::unavailable);
    assert(compare(a, {}).status == Status::unavailable);
    const auto muted = b;
    b.poll += 2;
    r = compare(muted, b);
    assert(r.gaps == -1 && r.input == -1 && r.output == 0);

    auto start = a;
    start.micQueue = 96; start.corrected = 50; start.callbacks = UINT_MAX - 4;
    b = start;
    b.micQueue = 421; b.micPeak = 532; b.corrected = 81;
    b.callbacks = 100;
    r = compare(start, b);
    assert(r.micStart == -1 && r.micEnd == -1 && r.micPeak == -1);
    b.poll += 2;
    r = compare(start, b);
    assert(r.micStart == 96 && r.micEnd == 421 && r.micPeak == 532);
    assert(r.callbacks == 105 && r.corrected == 31 && !r.hasEvents());
    r.padded = 20; assert(r.hasEvents());
    r.padded = 0; r.rejected = 4; assert(r.hasEvents());
    r.rejected = 0; r.missing = 9; assert(r.hasEvents());
    b.stream++;
    r = compare(start, b);
    assert(r.status == Status::changed && r.corrected == -1 && r.micEnd == -1);
}

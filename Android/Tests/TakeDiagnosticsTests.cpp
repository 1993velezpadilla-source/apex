#include "../../My DAW/DAW_Core/Source/DeviceCore/TakeDiagnosticsCore.h"
#include "../../My DAW/DAW_Core/Source/RecordingCore/TakeSignalProbe.h"
#include <array>
#include <cassert>
#include <climits>
#include <initializer_list>

static void testTakeSignalProbe()
{
    using Probe = DAW::TakeSignalProbe;
    std::array<float, 256> left {}, right {};
    std::int64_t count = -1, first = -1;
    int paths = 0;
    Probe clean;
    clean.skip(32);
    clean.mergeInto(count, first, paths);
    assert(count == -1 && first == -1 && paths == 0);
    for (int i = 0; i < 256; ++i)
    {
        left[i] = float(i) / 256.f;
        right[i] = 0.75f * std::sin(0.65f * float(i));
    }
    clean.observe(left.data(), right.data(), 256, Probe::dry);
    clean.mergeInto(count, first, paths);
    assert(count == 0 && first == -1 && paths == Probe::dry);

    left.fill(0.f);
    right.fill(0.f);
    left[31] = right[31] = -0.5f; // pulse returns across callback boundary
    for (int i = 96; i < 256; ++i) right[i] = 0.4f; // right channel only
    left[161] = 0.025f; // subthreshold pulse
    const auto originalLeft = left, originalRight = right;
    for (int block : {1, 7, 16, 32, 96, 256})
    {
        Probe stereo;
        for (int i = 0; i < 256; i += block)
            stereo.observe(left.data()+i, right.data()+i, std::min(block,256-i), Probe::post);
        std::int64_t n = -1, t = -1;
        int route = 0;
        stereo.mergeInto(n, t, route);
        assert(n == 2 && t == 31 && route == Probe::post);
        if (block == 32) stereo.mergeInto(count, first, paths);
    }
    assert(left == originalLeft && right == originalRight);
    assert(count == 2 && first == 31 && paths == 3);
    {
        Probe transition;
        std::int64_t events=-1, offset=-1;
        int seen=0;
        left.fill(.3f); right.fill(.3f);
        transition.observe(left.data(),left.data(),16,Probe::dry);
        right[0]=-.5f;
        transition.observe(left.data(),right.data(),16,Probe::post);
        transition.mergeInto(events,offset,seen);
        assert(events==1 && offset==16 && seen==3);
    }
    Probe mono;
    left.fill(0.3f);
    mono.observe(left.data(), nullptr, 9, Probe::dry);
    mono.skip(3);
    left.fill(-0.2f);
    left[8] = 0.5f;
    mono.observe(left.data(), left.data(), 256, Probe::dry);
    mono.mergeInto(count, first, paths);
    assert(count == 3 && first == 20 && paths == 3);
}

static void testDspFrames()
{
    DAW::TakeDiagnostics::DspFrames dsp;
    dsp.observe(-16);
    dsp.observe(0);
    assert(dsp.total() == 0 && dsp.maximum == 0 && dsp.tenthsOfPercent(0) == 0);

    // 10 engine calls spanning three equal-length native callbacks.
    for (int i = 0; i < 6; ++i) dsp.observe(16);
    for (int i = 0; i < 3; ++i) dsp.observe(32);
    dsp.observe(96);
    assert(dsp.at16 == 96 && dsp.at32 == 96 && dsp.at96 == 96 && dsp.other == 0);
    assert(dsp.maximum == 96 && dsp.otherSize == 0 && dsp.total() == 288);
    assert(dsp.tenthsOfPercent(dsp.at16) == 333);
    assert(dsp.tenthsOfPercent(dsp.at32) == 333);
    assert(dsp.tenthsOfPercent(dsp.at96) == 333);
    dsp.observe(7);  // a short tail must never be claimed as 16, 32 or 96
    dsp.observe(96);
    assert(dsp.other == 7 && dsp.otherSize == 7 && dsp.at96 == 192 && dsp.maximum == 96);
    dsp.observe(64);
    assert(dsp.other == 7 && dsp.otherSize == 7 && dsp.at64 == 64 && dsp.at96 == 192 && dsp.total() == 455);
    dsp.observe(5);
    assert(dsp.other == 12 && dsp.otherSize == -1 && dsp.total() == 460);

    // CB96 can be 64+32 before the guard groups one complete delivery.
    dsp = {};
    dsp.observe(64);
    dsp.observe(32);
    assert(dsp.maximum == 64 && dsp.total() == 96 && dsp.other == 0);
    assert(dsp.tenthsOfPercent(dsp.at64) == 667 && dsp.tenthsOfPercent(dsp.at32) == 333);
    dsp.observe(96);
    assert(dsp.tenthsOfPercent(dsp.at64) == 333 && dsp.tenthsOfPercent(dsp.at32) == 167);
    assert(dsp.tenthsOfPercent(dsp.at96) == 500 && dsp.total() == 192);

    dsp = {}; // Auto 32 handles one full native block at 32, then two at 96.
    for (int i = 0; i < 3; ++i) dsp.observe(32);
    dsp.observe(96);
    dsp.observe(96);
    assert(dsp.tenthsOfPercent(dsp.at32) == 333 && dsp.tenthsOfPercent(dsp.at96) == 667);
    dsp.observe(16);
    dsp.observe(3);
    assert(dsp.at16 == 16 && dsp.at32 == 96 && dsp.at96 == 192 && dsp.other == 3);
    assert(dsp.total() == 307 && dsp.otherSize == 3);

    dsp = {}; // new take starts without the previous peak or distribution
    dsp.observe(16);
    assert(dsp.tenthsOfPercent(dsp.at16) == 1000 && dsp.maximum == 16);
    assert(dsp.at32 == 0 && dsp.at64 == 0 && dsp.at96 == 0 && dsp.other == 0 && dsp.otherSize == 0);
    for (int i = 0; i < 70000; ++i) dsp.observe(96);
    assert(dsp.at16 == 16 && dsp.at96 == 6720000 && dsp.total() == 6720016);
    assert(dsp.tenthsOfPercent(dsp.at96) == 1000 && dsp.tenthsOfPercent(dsp.at16) == 0);
}

int main()
{
    testTakeSignalProbe();
    testDspFrames();
    using namespace DAW::TakeDiagnostics;
    using Status = Report::Status;
    const Snapshot a { 3, 1, 4, 48000, 128, 192, 10, 5, 9, 15, true };
    auto b = a;
    b.poll += 2;
    auto r = compare(a, b);
    assert(r.status == Status::measured && !r.hasEvents());
    r.dsp.observe(16);
    r.block = 16;
    assert(!r.hasEvents());
    r.dsp.observe(32);
    assert(r.hasEvents());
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
    // 96 native frames, three 32-frame slices. One slow slice does
    // not imply that the entire callback ran past its budget.
    {
        auto from = a;
        from.block = 32;
        from.clipFades = 0; from.nativeCalls = 7; from.nativeLate = 2;
        auto to = from;
        to.nativeFrames = 96; to.nativeCalls += 100; to.callbacks = 300;
        to.cpu += 1;
        auto s = compare(from, to);
        assert(s.nativeLate == 0 && s.nativeCalls == 100 && s.nativeFrames == 96);
        assert(s.cpu == 1 && s.callbacks == 300);
        to.cpu = from.cpu;
        to.clipFades = 1;
        assert(compare(from,to).hasEvents());
        to.clipFades = 0;
        ++to.nativeLate;
        assert(compare(from,to).hasEvents());
        to.stream++;
        s = compare(from, to);
        assert(s.clipFades == -1 && s.nativeLate == -1 && s.nativeFrames == -1);
    }
    {
        auto from = a;
        from.reserve = 192; from.bridged = 10; from.stretch = 5; from.lost = 17;
        auto to = from;
        to.bridged += 13; to.stretch += 6;
        auto s = compare(from, to);
        assert(s.bridged == 13 && s.stretch == 6 && s.lost == 0 && !s.hasEvents());
        to.lost += 23; ++to.gaps;
        s = compare(from, to);
        assert(s.hasEvents() && s.gaps == 1 && s.lost == 23);
        to.stream++;
        s = compare(from, to);
        assert(s.reserve == -1 && s.bridged == -1 && s.lost == -1);
    }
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

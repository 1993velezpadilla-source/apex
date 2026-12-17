#include "../../My DAW/DAW_Core/Source/RecordingCore/RecordingWriterWake.h"
#include <array>
#include <cassert>
#include <cstdio>
#include <initializer_list>

namespace {
using DAW::RecordingWriterWake;

// Model the producer publishing PCM before deciding whether to signal.
// Verify continuous slices, a bounded notification interval and tail drain.
int exercise(int block)
{
    RecordingWriterWake wake;
    std::array<int, 32768> fifo {};
    int written = 0, read = 0, calls = 0, lastWake = 0;
    for (int i = 0; i < 1001; ++i)
    {
        for (int j = 0; j < block; ++j)
        {
            fifo[written % fifo.size()] = written;
            ++written;
        }
        if (wake.shouldNotify(block, int(fifo.size()), written - read))
        {
            ++calls;
            if (block == 16 || block == 32) assert(written - lastWake <= 128);
            lastWake = written;
        }
        // Simulate independent disk service. Leave one block queued.
        while (written - read > block)
        {
            assert(fifo[read % fifo.size()] == read);
            ++read;
        }
    }
    while (read < written)
    {
        assert(fifo[read % fifo.size()] == read);
        ++read;
    }
    assert(read == 1001 * block);
    return calls;
}
}

int main()
{
    assert(exercise(16) == 126);
    assert(exercise(32) == 251);
    for (int frames : {1, 7, 15, 17, 24, 33, 48, 64, 96, 128, 256, 512})
        assert(exercise(frames) == 1001);

    for (int capacity : {256, 8192, 16384, 32767, 32769, 65536})
    {
        RecordingWriterWake normal;
        for (int i = 0; i < 5; ++i)
            assert(normal.shouldNotify(16, capacity, (i + 1) * 16));
    }
    RecordingWriterWake wake;
    assert(!wake.shouldNotify(0, 32768, 0));
    assert(wake.shouldNotify(16, 32768, 2048));
    assert(!wake.shouldNotify(16, 32768, 2064));
    assert(wake.shouldNotify(32, 32768, 32)); // first after drain
    assert(!wake.shouldNotify(32, 32768, 24575));
    assert(wake.shouldNotify(16, 32768, 24576)); // pressure
    assert(wake.shouldNotify(16, 32768, 32767));
    assert(!wake.shouldNotify(16, 32768, 200));
    assert(wake.shouldNotify(64, 32768, 264)); // standard block resets budget
    for (int frames : {32, 16, 32, 16, 16})
        assert(!wake.shouldNotify(frames, 32768, 512));
    assert(wake.shouldNotify(16, 32768, 528));
    std::puts("APEX_WRITER_WAKE_PASS steady notifications per 1001 writes: 16=126 32=251 64=1001; idle, pressure, mixed blocks, tail drain");
}

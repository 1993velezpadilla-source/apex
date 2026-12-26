#include <algorithm>
#include <cstdlib>
#include <iostream>
#include "../Source/ApexOboeInputContinuity.h"

namespace
{
int checks = 0;
void require(bool condition)
{
    ++checks;
    if (!condition)
        std::exit(1);
}

struct Result
{
    bool ok;
    explicit operator bool() const { return ok; }
};

struct Endpoint
{
    int burst;
    int capacity;
    int actual = 768;
    int requested = 0;
    int calls = 0;
    bool reject = false;

    Result setBufferSizeInFrames(int frames)
    {
        requested = frames;
        ++calls;
        if (reject)
            return {false};
        actual = std::min(capacity, ((frames + burst - 1) / burst) * burst);
        return {true};
    }
};

// Compile the queue request extracted from the patched JUCE backend itself.
// Endpoint models driver rounding, clamping and rejection; it is not hardware.
#define JUCE_OBOE_LOG(...) do {} while (false)
void configure(Endpoint* stream, int newBufferSize)
{
#include "ApexOboeQueueRequest.inc"
}
#undef JUCE_OBOE_LOG

int burstHint = 0;
struct AndroidHighPerformanceAudioHelpers
{
    static int getNativeBufferSizeHint() { return burstHint; }
};
using std::max;
constexpr auto jmax = [](int a, int b) { return max(a, b); };
int captureCapacity(int newBufferSize)
{
    return
#include "ApexOboeInputCapacity.inc"
    ;
}

// Each input burst arrives before the due output callbacks pull their blocks.
// A bounded capture queue discards overflow; after priming, balanced clocks
// should deliver the complete stream with no gaps.
int lostFrames(int capacity, int block, int burst)
{
    int queued = 0, due = 0, lost = 0;
    for (int i = 0; i < 1000; ++i)
    {
        queued += burst;
        lost += max(0, queued - capacity);
        queued = std::min(queued, capacity);
        due += burst;
        while (due >= block)
        {
            queued -= std::min(block, queued);
            due -= block;
        }
    }
    return lost;
}
}

int main()
{
    int cases = 0;
    for (int burst : {48, 96, 192, 240})
        for (int requested : {16, 32, 48, 64, 96, 128, 160, 192, 256, 384, 512, 768, 1024, 1536, 2048, 4096})
        {
            Endpoint endpoint {burst, 4096};
            configure(&endpoint, requested);
            require(endpoint.calls == 1);
            require(endpoint.requested == requested); // no APEX two-burst floor
            require(endpoint.actual == std::min(4096, ((requested + burst - 1) / burst) * burst));
            endpoint.reject = true;
            const int previous = endpoint.actual;
            configure(&endpoint, requested);
            require(endpoint.calls == 2);
            require(endpoint.requested == requested);
            require(endpoint.actual == previous); // never invent a successful grant
            ++cases;
        }
    for (int burst : {96, 192, 240})
        for (int block : {16, 32, 48, 64, 128, 256, 512, 1024})
        {
            burstHint = burst;
            require(lostFrames(captureCapacity(block), block, burst) == 0);
            if (block % burst != 0)
                require(lostFrames(block, block, burst) > 0);
        }
    // Reproduce the observed 2048 request and 1024 output grant.
    Endpoint limited {96, 1024};
    for (int size : {32, 2048, 64, 4096, 128, 1024, 2048, 32})
    {
        configure(&limited, size);
        require(limited.requested == size);
        require(limited.actual == (size >= 1024 ? 1024 : size <= 96 ? 96 : 192));
    }
    Endpoint pixelBurst {96, 4096};
    for (int limit : {16, 32, 64})
    {
        configure(&pixelBurst, limit);
        require(pixelBurst.requested == limit && pixelBurst.actual == 96);
    }
    // The initial request above is separate from the guarded low-latency
    // margin requested at stream start and a driver's eventual grant.
    for (int limit : {32, 64})
        for (int rate : {44100, 48000})
        {
            using Reserve = apex_oboe::CaptureReserve;
            require(Reserve::outputTarget(limit, 96, 96, 5760, rate) == 288);
            require(Reserve::outputTarget(limit, 96, 96, 192, rate) == 192);
            require(Reserve::outputTarget(limit, 288, 96, 5760, rate) == 0);
            apex_oboe::OutputGuard guard;
            for (int i = 0; i < 5; ++i)
                require(!guard.observe(0, 192, 96, 5760, rate, limit));
            require(!guard.observe(1, 192, 96, 5760, rate, limit));
            require(guard.observe(2, 192, 96, 5760, rate, limit) == 288);
            require(!guard.observe(5, 192, 96, 5760, rate, limit));
        }
    // Android 13 normal mixer: 20 ms notification and a 2116-frame capacity.
    using Guard = apex_oboe::OutputGuard;
    for (int block : apex_oboe::processingSizes)
    {
        const int wanted = Guard::standardTarget(block, 960, 2116, 48000);
        require(std::max(block, wanted) == std::max(block, 1920));
    }
    require(Guard::standardTarget(960, 960, 2116, 48000) == 1920);
    require(Guard::standardTarget(960, 960, 1500, 48000) == 1500);
    require(Guard::standardTarget(1920, 960, 2116, 48000) == 0);
    require(Guard::standardTarget(192, 192, 4096, 44100) == 384);
    require(Guard::standardTarget(0, 960, 2116, 48000) == 0);
    require(Guard::standardTarget(128, 0, 2116, 48000) == 0);
    require(Guard::standardTarget(128, 960, 0, 48000) == 0);
    require(Guard::standardTarget(128, 960, 2116, 0) == 0);
    require(Guard::standardTarget(128, 1440, 6000, 48000) == 0);
    for (int grant : {960, 1920, 2116})
    {
        Guard normal, fast;
        for (int i = 0; i < 20; ++i)
        {
            require(!normal.observe(12, grant, 960, 2116, 48000, 128, true));
            require(!fast.observe(12, grant, 960, 2116, 48000, 128));
        }
        require(!normal.observe(13, grant, 960, 2116, 48000, 128, true));
        require(!fast.observe(14, grant, 960, 2116, 48000, 128));
        require(normal.observe(14, grant, 960, 2116, 48000, 128, true)
                == (grant == 960 ? 1920 : grant == 1920 ? 2116 : 0));
        require(!normal.observe(40, grant, 960, 2116, 48000, 128, true));
    }
    // Recovery should fit on a normal 20 ms endpoint, without changing
    // steady-state latency or the DSP quantum. A smaller grant still wins.
    for (int rate : { 44100, 48000, 96000 })
        for (int block : apex_oboe::processingSizes)
        {
            const int period = rate / 50;
            const auto capacity = Guard::recoveryCapacity(rate, block, 3914, false);
            require(capacity == 3 * period);
            require(!Guard::recoveryCapacity(rate, block, 4096, true));
            require(!Guard::recoveryCapacity(rate, block, 4097, false));
            require(!Guard::recoveryCapacity(rate, block, 0, false));
            const auto initial = std::max(block, Guard::standardTarget(block, period, capacity, rate));
            require(initial == std::max(2 * period, block));
            Guard recovery;
            for (int i = 0; i < 12; ++i)
                require(!recovery.observe(0, initial, period, capacity, rate, block, true));
            require(!recovery.observe(1, initial, period, capacity, rate, block, true));
            require(recovery.observe(2, initial, period, capacity, rate, block, true) == capacity);
            require(!recovery.observe(4, capacity, period, capacity, rate, block, true));
        }
    require(!Guard::recoveryCapacity(8000, 512, 4096, false));
    require(!Guard::recoveryCapacity(0, 128, 4096, false));
    require(!Guard::recoveryCapacity(48000, -1, 4096, false));
    require(Guard::recoveryCapacity(48000, 128, 4096, false) == 2880);
    Guard capped;
    for (int i = 0; i < 5; ++i)
        require(!capped.observe(0, 2400, 1200, 5000, 48000, 128, true));
    require(capped.observe(2, 2400, 1200, 5000, 48000, 128, true) == 2880);
    configure(&pixelBurst, 128);
    require(pixelBurst.actual == 192); // a driver can still round this up
    configure(&pixelBurst, 256);
    require(pixelBurst.actual == 288);
    std::cout << "OBOE_OUTPUT_QUEUE_PASS cases=" << cases << " checks=" << checks
              << " (unchanged requests, driver rounding, capacity, rejection)\n";
}

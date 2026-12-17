#include <algorithm>
#include <cstdlib>
#include <iostream>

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
        for (int requested : {16, 32, 48, 64, 96, 128, 192, 256, 512, 1024, 4096})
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
    Endpoint pixelBurst {96, 4096};
    for (int limit : {16, 32})
    {
        configure(&pixelBurst, limit);
        require(pixelBurst.requested == limit && pixelBurst.actual == 96);
    }
    configure(&pixelBurst, 64);
    require(pixelBurst.actual == 96); // previous APEX floor forced 192
    configure(&pixelBurst, 128);
    require(pixelBurst.actual == 192); // a driver can still round this up
    configure(&pixelBurst, 256);
    require(pixelBurst.actual == 288);
    std::cout << "OBOE_OUTPUT_QUEUE_PASS cases=" << cases << " checks=" << checks
              << " (unchanged requests, driver rounding, capacity, rejection)\n";
}

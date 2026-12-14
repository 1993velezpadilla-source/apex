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
}

int main()
{
    int cases = 0;
    for (int burst : {48, 96, 192, 240})
        for (int requested : {32, 64, 96, 128, 192, 256, 512, 1024, 4096})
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
    Endpoint pixelBurst {96, 4096};
    configure(&pixelBurst, 64);
    require(pixelBurst.actual == 96); // previous APEX floor forced 192
    configure(&pixelBurst, 128);
    require(pixelBurst.actual == 192); // a driver can still round this up
    configure(&pixelBurst, 256);
    require(pixelBurst.actual == 288);
    std::cout << "OBOE_OUTPUT_QUEUE_PASS cases=" << cases << " checks=" << checks
              << " (unchanged requests, driver rounding, capacity, rejection)\n";
}

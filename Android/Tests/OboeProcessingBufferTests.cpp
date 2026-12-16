#include "FixedBlockReader.h"
#include "../Source/ApexOboeInputContinuity.h"
#include "../../My DAW/DAW_Core/Source/DeviceCore/AudioDeviceBlockAdapterCore.h"
#include <array>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <vector>

// Link Google's actual Oboe block adapter shipped in the pinned JUCE SDK.
// Verify fixed processing sizes against differently sized device bursts,
// including the 64/192, 256/288 and 512/576 cases reported on Pixel Fold.
namespace
{
int checks = 0;
void require(bool condition)
{
    ++checks;
    if (!condition)
    {
        std::cerr << "Oboe processing-buffer check failed: " << checks << '\n';
        std::exit(1);
    }
}

struct Render final : FixedBlockProcessor
{
    int blockBytes = 0;
    int calls = 0;
    uint64_t position = 0;

    int32_t onProcessFixedBlock(uint8_t* data, int32_t bytes) override
    {
        require(bytes == blockBytes);
        ++calls;
        for (int i = 0; i < bytes; ++i)
            data[i] = static_cast<uint8_t>((position++ * 37 + 11) % 251);
        return bytes;
    }
};

void exercise(int processingFrames, int deviceFrames, int bytesPerFrame)
{
    Render render;
    render.blockBytes = processingFrames * bytesPerFrame;
    FixedBlockReader adapter(render);
    require(adapter.open(render.blockBytes) == 0);
    std::vector<uint8_t> output(static_cast<size_t>(deviceFrames * 3 * bytesPerFrame));
    const std::array<int, 5> demands { deviceFrames, 1, deviceFrames * 3,
                                      deviceFrames / 2, deviceFrames + 7 };
    uint64_t consumed = 0;
    for (int iteration = 0; iteration < 70; ++iteration)
    {
        const int bytes = demands[static_cast<size_t>(iteration) % demands.size()] * bytesPerFrame;
        const auto before = render.calls;
        require(adapter.read(output.data(), bytes) == bytes);
        require(render.calls - before <= (bytes + render.blockBytes - 1) / render.blockBytes);
        for (int i = 0; i < bytes; ++i)
            require(output[static_cast<size_t>(i)] == static_cast<uint8_t>((consumed++ * 37 + 11) % 251));
    }
    require(render.calls > 0);
    require(render.position >= consumed && render.position - consumed < static_cast<uint64_t>(render.blockBytes));
    require(adapter.close() == 0);

    // A newly opened stream must not replay the tail of the previous stream.
    render.position = 0;
    require(adapter.open(render.blockBytes) == 0);
    require(adapter.read(output.data(), bytesPerFrame) == bytesPerFrame);
    require(output[0] == 11);
}
}

int main()
{
    // Native callbacks may be shorter, larger or a non-multiple of the
    // engine limit. A pull must never consume future input to pad its tail.
    static_assert(apex_oboe::defaultLiveBlock == 128);
    static_assert(!apex_oboe::nativeCadence(0) && !apex_oboe::nativeCadence(512));
    int liveCases = 0;
    for(int limit : {16,32,48,64,92,96,128,160,192,256})
    {
        require(apex_oboe::nativeCadence(limit));
        for(int native : {1,47,96,128,191,192,240,256,288,480,576,1024,1920,8192})
        {
            int consumed=0;
            DAW::AudioDeviceBlockAdapterCore::forEachPreparedChunk(native,limit,
                [&](int offset, int count) {
                    require(offset==consumed && count>0 && count<=limit);
                    consumed+=count;
                    require(consumed<=native);
                });
            require(consumed==native);
            ++liveCases;
        }
    }
    std::cout << "NATIVE_CADENCE_PASS cases=" << liveCases << " (bounded, no carry)\n";
    int cases = 0;
    for (int processing : {16, 32, 64, 92, 96, 128, 192, 256, 512, 1024, 2048, 4096})
        for (int device : {96, 192, 240, 256, 288, 576})
            for (int frameBytes : {2, 4, 8}) // PCM16 mono/stereo, float stereo
            {
                exercise(processing, device, frameBytes);
                ++cases;
            }
    std::cout << "OBOE_PROCESSING_BUFFER_PASS cases=" << cases << " checks=" << checks
              << " (fixed callbacks, continuous samples, varying bursts, reopen)\n";
}

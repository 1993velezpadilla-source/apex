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

static void testMicSync()
{
    apex_oboe::MicBacklog meter;
    for (int i = 0; i < 20; ++i)
        require(meter.observe(1500,96,96,5760,44100,0,false) == 0);
    for (int i = 0; i < 20; ++i)
        require(meter.observe(i % 2 ? 120 : 1500,96,96,5760,44100,0,true) == 0);
    for (int i = 0; i < 10; ++i)
        require((meter.observe(1500,96,i % 2 ? 96 : 192,5760,44100,0,true) > 0) == (i >= 3));
    require(meter.observe(1500,96,96,5760,44100,1,true) == 0);
    require(meter.observe(-1,96,96,5760,44100,1,true) == 0);

    // Two ramps with equal and opposite slopes expose phase slips. Account
    // for each actual input, including one optional lookahead short read.
    for (int cut : {0,1,2,3})
    {
        apex_oboe::MicSlew bridge;
        float a[100] {}, b[100] {};
        float* planes[] = {a,b};
        int input = 0, output = 0;
        float previous = -1.f;
        for (int step = 0; step < 250; ++step)
        {
            const int n = bridge.request(96,100,2,step < 100 ? 1024 : 0);
            require(n >= 94 && n <= 98);
            const int got = n - (step == 10 ? cut : 0);
            for (int i = 0; i < got; ++i) { a[i] = float(input++); b[i] = -a[i]; }
            const int valid = bridge.process(planes,got);
            require(valid == (step == 10 && cut == 3 ? 95 : 96));
            output += valid;
            for (int i = 0; i < valid; ++i)
            {
                require(a[i] == -b[i] && a[i] - previous > .97f && a[i] - previous < 1.01f);
                previous = a[i];
            }
            require(input == output + bridge.adjusted() + bridge.held());
        }
        require(bridge.held() == 0 && (cut != 0 || bridge.adjusted() > 0));
        bridge.reset();
        require(bridge.adjusted() == 0 && bridge.request(96,96,2,0) == 96);
        for (int i=0;i<96;++i) a[i]=float(i);
        require(bridge.process(planes,96)==96);
        for (int i=0;i<96;++i) require(a[i]==float(i));
    }
    std::cout << "MIC_SYNC_PASS phase, channel alignment, frame accounting, short reads, neutral bypass\n";
}

int main()
{
    testMicSync();
    // Native callbacks may be shorter, larger or a non-multiple of the
    // engine limit. A pull must never consume future input to pad its tail.
    static_assert(apex_oboe::defaultLiveBlock == 128);
    using apex_oboe::initialProcessingLimit;
    static_assert(initialProcessingLimit(0, 48000, 960, 4096, true) == 256);
    static_assert(initialProcessingLimit(0, 48000, 960, 4096, false) == 128);
    static_assert(initialProcessingLimit(0, 44100, 882, 3900, true) == 256);
    static_assert(initialProcessingLimit(0, 48000, 960, 4097, true) == 128);
    static_assert(initialProcessingLimit(0, 48000, 960, 0, true) == 128);
    static_assert(initialProcessingLimit(0, 48000, 511, 4096, true) == 128);
    static_assert(initialProcessingLimit(0, 48000, 512, 4096, true) == 256);
    static_assert(initialProcessingLimit(0, 48000, 1201, 4096, true) == 128);
    static_assert(initialProcessingLimit(0, 0, 960, 4096, true) == 128);
    for (int saved = 1; saved <= 32768; ++saved)
        require(initialProcessingLimit(saved, 48000, 960, 4096, true) == apex_oboe::processingPreference(saved));
    std::cout << "APEX_STANDARD_AUTO_PASS 960 frames, 8 to 4 graph slices, 32768 explicit preferences preserved\n";
    static_assert(std::size(apex_oboe::processingSizes) == 7);
    int expected = 32;
    for (const int size : apex_oboe::processingSizes)
    {
        require(size == expected);
        require(apex_oboe::processingPreference(size) == size);
        expected *= 2;
    }
    for (int saved = -1; saved <= 32768; ++saved)
    {
        int nearest = 32;
        for (int size : apex_oboe::processingSizes)
            if (std::abs(saved - size) <= std::abs(saved - nearest))
                nearest = size;
        require(apex_oboe::processingPreference(saved) == (saved <= 0 ? 128 : nearest));
    }
    std::cout << "APEX_BUFFER_MENU_PASS 32 to 2048, default 128, legacy preferences migrated\n";
    static_assert(!apex_oboe::liveCaptureBlock(0) && !apex_oboe::liveCaptureBlock(512));
    int liveCases = 0;
    for(int limit : {16,32,48,64,92,96,128,160,192,256,384,512,768,1024,1536,2048,4096})
    {
        require(apex_oboe::liveCaptureBlock(limit) == (limit <= 256));
        for(int native : {1,47,96,128,191,192,240,256,288,480,576,882,960,1024,1920,8192})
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

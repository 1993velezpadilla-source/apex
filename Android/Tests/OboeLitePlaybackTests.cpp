#include "../Source/ApexOboeInputContinuity.h"
#include "../Source/ApexOboePlayback.h"
#include "../../My DAW/DAW_Core/Source/DeviceCore/AudioDeviceBlockAdapterCore.h"
#include <atomic>
#include <cassert>
#include <cstdio>
#include <mutex>
#include <vector>

// Execute the patched JUCE methods against deterministic AAudio grants.
namespace oboe {
enum class AudioApi { AAudio };
enum class PerformanceMode { LowLatency, None };
}
struct SystemStats
{
    static inline int memory = 4096;
    static int getMemorySizeInMegabytes() { return memory; }
};
struct Sink
{
    int burst = 960, capacity = 2880;
    bool fast = false, reject = false;
    bool openedOk() const { return true; }
    Sink* getNativeStream() { return this; }
    oboe::AudioApi getAudioApi() const { return oboe::AudioApi::AAudio; }
    oboe::PerformanceMode getPerformanceMode() const
    {
        return fast ? oboe::PerformanceMode::LowLatency : oboe::PerformanceMode::None;
    }
    int getHardwareSampleRate() const { return 48000; }
    int getSampleRate() const { return 48000; }
    int getFramesPerBurst() const { return burst; }
    int getBufferCapacityInFrames() const { return capacity; }
    struct Grant
    {
        int frames;
        explicit operator bool() const { return frames > 0; }
        int value() const { return frames; }
    };
    Grant setBufferSizeInFrames(int n) const { return {reject ? 0 : std::min(n, capacity)}; }
};
using ScopedLock = std::lock_guard<std::mutex>;
constexpr int jmax(int a, int b) { return std::max(a, b); }
constexpr int jmin(int a, int b) { return std::min(a, b); }
struct Session
{
    Sink sink;
    Sink* outputStream = &sink;
    int bufferSize = 128, sampleRate = 48000;
    std::mutex queueChangeLock;
    std::atomic<int> requestedBlock{128}, takeStream{1}, sampledQueue{128}, autoGroup{128};
    #include "ApexResolveGroup.inc"
    #include "ApexChangeQueue.inc"

    void start(int preference, int numInputChannels)
    {
        bufferSize = apex_oboe::processingPreference(preference);
        resolveInitialLimit(preference);
        autoGroup.store(bufferSize);
        requestedBlock.store(bufferSize);
        const auto out = outputStream;
        const auto in = numInputChannels ? outputStream : nullptr;
        const int outputBurst = out->getFramesPerBurst();
        if (!sink.fast)
        {
            #include "ApexStartStandard.inc"
        }
    }
};

struct Core
{
    bool playing = true, recording = false, looping = false;
    apex_oboe::LiveTracks live;
    std::vector<int> lanes, native;
    Core& getTransport() { return *this; }
    Core& getRecordingEngine() { return *this; }
    Core& getTrackManager() { return *this; }
    Core& getAutomationManager() { return *this; }
    Core& getSnapshotPublisher() { return *this; }
    const Core* get() const { return this; }
    const auto* getEffectiveLaneSnapshotRT() const { return &native; }
    bool hasLiveTracksRT() const { return live.any(); }
    bool isPlaying() const { return playing; }
    bool isRecording() const { return recording; }
    bool isLooping() const { return looping; }
};

#define JUCE_ANDROID 1
#define jassert(x) assert(x)
struct AudioIODeviceCallbackContext {};
struct AudioIODevice
{
    int group, inputs;
    int getApexLiveGroup() const { return group; }
    int getCurrentBufferSizeSamples() const { return 256; }
    struct Mask { int n; int countNumberOfSetBits() const { return n; } };
    Mask getActiveInputChannels() const { return {inputs}; }
    Mask getActiveOutputChannels() const { return {2}; }
};
struct AudioIODeviceCallback
{
    virtual ~AudioIODeviceCallback() = default;
    virtual void audioDeviceStopped() {}
    virtual void audioDeviceAboutToStart(AudioIODevice*) {}
    virtual bool tryApexGroup(const float* const*, int, float* const*, int, int,
                              const AudioIODeviceCallbackContext&) { return false; }
    virtual void audioDeviceIOCallbackWithContext(const float* const*, int, float* const*, int, int,
                                                  const AudioIODeviceCallbackContext&) = 0;
};
#include "ApexPinnedSizeEnforcer.inc"

struct Client final : AudioIODeviceCallback
{
    Core core;
    bool prepared = true;
    int count = 0, calls = 0;
    bool tryApexGroup(const float* const* in, int ni, float* const* out, int no, int n,
                      const AudioIODeviceCallbackContext& ctx) override
    {
        if (!prepared || n > 512) return false;
        audioDeviceIOCallbackWithContext(in, ni, out, no, n, ctx);
        return true;
    }
    void audioDeviceIOCallbackWithContext(const float* const* in, int ni, float* const* out,
                                          int no, int n, const AudioIODeviceCallbackContext&) override
    {
        assert(no == 2 && n <= (prepared ? 512 : 256));
        const int limit = apex_oboe::canGroupPlayback(core, core, false) ? 512 : 256;
        DAW::AudioDeviceBlockAdapterCore::forEachPreparedChunk(n, limit, [&](int off, int len)
        {
            ++calls;
            for (int i = off; i < off + len; ++i)
            {
                const float value = static_cast<float>(++count);
                if (ni > 0) assert(in[0][i] == value);
                if (ni > 1) assert(in[1][i] == -value);
                out[0][i] = value;
                out[1][i] = -value;
            }
        });
    }
};

int main()
{
    Core core;
    assert(apex_oboe::canGroupPlayback(core, core, false));
    assert(!apex_oboe::canGroupPlayback(core, core, true));
    for (auto* state : {&core.playing, &core.recording, &core.looping})
    {
        *state = !*state;
        assert(!apex_oboe::canGroupPlayback(core, core, false));
        *state = !*state;
    }
    {
        Core second;
        apex_oboe::LiveTracks::Membership armed, monitoring;
        armed.attach(core.live, false);
        armed.set(true);
        armed.set(true);
        assert(!apex_oboe::canGroupPlayback(core, core, false));
        assert(apex_oboe::canGroupPlayback(second, second, false));
        // Restore another live track and delete the original.
        monitoring.attach(core.live, true);
        armed.set(false);
        assert(!apex_oboe::canGroupPlayback(core, core, false));
        monitoring.set(false);
        assert(apex_oboe::canGroupPlayback(core, core, false));
        monitoring.set(true);
    }
    assert(apex_oboe::canGroupPlayback(core, core, false));
    for (auto* lanes : {&core.lanes, &core.native})
    {
        lanes->push_back(1);
        assert(!apex_oboe::canGroupPlayback(core, core, false));
        lanes->clear();
    }
    for (int ram : {0, 3900, 4096, 4097})
        for (int preference : {0, 32, 64, 128, 256, 512, 1024, 2048})
            for (int burst : {96, 511, 512, 882, 960, 1200, 1201})
                for (bool fast : {true, false})
                {
                    Session s;
                    SystemStats::memory = ram;
                    s.sink.burst = burst;
                    s.sink.fast = fast;
                    s.start(preference, 2);
                    const bool eligible = APEX_LITE && preference == 0 && !fast && ram > 0
                        && ram <= 4096 && burst >= 512 && burst <= 1200;
                    assert(s.standardMixer.automatic == eligible);
                    assert(s.autoGroup == (eligible ? 512 : s.bufferSize));
                }
    SystemStats::memory = 4096;
    for (int channels : {0, 1, 2})
    {
        Session s;
        s.start(0, channels);
        assert(s.bufferSize == 256 && s.requestedBlock == 256);
        assert(s.sampledQueue == (APEX_LITE && channels == 0 ? 2880 : 1920));
        for (bool prepared : {false, true})
            for (bool recording : {false, true})
            {
                AudioIODevice d{s.autoGroup, channels};
                Client c;
                c.prepared = prepared;
                c.core.recording = recording;
                CallbackMaxSizeEnforcer split(c);
                split.audioDeviceAboutToStart(&d);
                int sent = 0;
                for (int n : {960, 882, 511, 255, 257, 512, 513, 1, 2048, 8192})
                {
                    std::vector<float> a(n), b(n), l(n), r(n);
                    for (int i = 0; i < n; ++i) b[i] = -(a[i] = float(sent + i + 1));
                    const float* in[] = {a.data(), b.data()};
                    float* out[] = {l.data(), r.data()};
                    const int before = c.calls;
                    split.audioDeviceIOCallbackWithContext(in, channels, out, 2, n, {});
                    const int limit = APEX_LITE && prepared && !recording ? 512 : 256;
                    assert(c.calls - before == (n + limit - 1) / limit);
                    for (int i = 0; i < n; ++i) assert(l[i] == a[i] && r[i] == b[i]);
                    sent += n;
                    assert(c.count == sent);
                }
            }
        s.sink.reject = true;
        assert(!s.changeQueue(256) && s.autoGroup == (APEX_LITE ? 512 : 256));
        s.sink.reject = false;
        assert(s.changeQueue(256) && !s.standardMixer.automatic && s.autoGroup == 256);
        assert(s.sampledQueue == 1920);
    }
    using Guard = apex_oboe::OutputGuard;
    assert(Guard::standardTarget(1920, 960, 2116, 48000, true) == 2116);
    assert(Guard::standardTarget(2400, 1200, 8000, 48000, true) == 2880);
    assert(Guard::standardTarget(3000, 960, 5000, 48000, true) == 0);
    std::printf("APEX_STANDARD_GROUP_PASS lite=%d automatic/manual, duplex, lanes, REC, tails and exact PCM\n", APEX_LITE);
}

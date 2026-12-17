// Host exercise of the pinned JUCE splitter plus the production capture
// reserve. The endpoint produces numbered stereo frames so lost/repeated
// frames, swapped channels or processing an oversized slice fail the test.
#include "../Source/ApexOboeInputContinuity.h"
#include "../../My DAW/DAW_Core/Source/DeviceCore/AudioDeviceBlockAdapterCore.h"
#include "../../My DAW/DAW_Core/Source/RecordingCore/TakeSignalProbe.h"
#include <algorithm>
#include <array>
#include <cassert>
#include <cstdio>
#include <vector>

#define jassert(x) assert(x)
constexpr int jmin(int a, int b) { return std::min(a,b); }
struct AudioIODeviceCallbackContext {};
struct AudioIODevice
{
    int limit, inputs;
    struct Mask { int count; int countNumberOfSetBits() const { return count; } };
    int getCurrentBufferSizeSamples() const { return limit; }
    Mask getActiveInputChannels() const { return {inputs}; }
    Mask getActiveOutputChannels() const { return {2}; }
};
struct AudioIODeviceCallback
{
    virtual ~AudioIODeviceCallback() = default;
    virtual void audioDeviceAboutToStart(AudioIODevice*) = 0;
    virtual void audioDeviceStopped() = 0;
    virtual void audioDeviceIOCallbackWithContext(const float* const*,int,float* const*,int,int,
                                                  const AudioIODeviceCallbackContext&) = 0;
};
#include "ApexPinnedSizeEnforcer.inc"

struct Recorder final : AudioIODeviceCallback
{
    int limit=0, channels=0, processed=0, maxBlock=0, calls=0;
    DAW::TakeSignalProbe probe;
    void audioDeviceAboutToStart(AudioIODevice* d) override { limit=d->limit; channels=d->inputs; }
    void audioDeviceStopped() override {}
    void audioDeviceIOCallbackWithContext(const float* const* in, int nin, float* const* out,
                                         int nout, int n, const AudioIODeviceCallbackContext&) override
    {
        assert(nin==channels && nout==2 && n>0 && n<=limit);
        DAW::AudioDeviceBlockAdapterCore::forEachPreparedChunk(n,512,[&](int offset,int frames) {
            assert(offset==0 && frames==n);
            maxBlock=std::max(maxBlock,frames);
            ++calls;
            for(int i=0;i<frames;++i)
            {
                const float x = float(++processed) / 1048576.f;
                assert(in[0][i]==x && (nin==1 || in[1][i]==-x));
                out[0][i]=in[0][i];
                out[1][i]=in[nin-1][i];
            }
            probe.observe(out[0],out[1],frames,DAW::TakeSignalProbe::dry);
        });
    }
};

static void capture(int rate,int block,int channels,int burst,int micBurst)
{
    using R=apex_oboe::CaptureReserve;
    const bool capable=apex_oboe::canTrackDuplex(block,channels,true,true,micBurst,burst,4096);
    const int reserve=R::targetFor(block,rate,std::max(burst,micBurst),capable);
    assert(reserve>=std::max(burst,micBurst) && reserve<=384);
    const int margin=R::sourceMargin(reserve,micBurst,4096,rate,48000);
    R fifo;
    fifo.reset(reserve,margin);
    Recorder recorder;
    AudioIODevice device{block,channels};
    CallbackMaxSizeEnforcer split(recorder);
    split.audioDeviceAboutToStart(&device);
    float left[1024]{},right[1024]{},lout[512]{},rout[512]{};
    float* planes[]={left,right};
    float* outputs[]={lout,rout};
    int input=0, total=0, rescued=0;
    for (int i=0;i<1024;++i)
    {
        const int frames=(i%17==16) ? burst-1 : burst;
        const int wanted=fifo.request(frames,1024,channels,true);
        // Empty read followed by the delayed input. No synthesized frames.
        const int received=i%101==10 ? 0 : wanted;
        for(int k=0;k<received;++k) {left[k]=float(++input)/1048576.f; right[k]=-left[k];}
        assert(fifo.process(planes,received)==frames);
        if (fifo.rescued()) ++rescued;
        const int before=recorder.calls;
        split.audioDeviceIOCallbackWithContext(planes,channels,outputs,2,frames,{});
        assert(recorder.calls-before==(frames+block-1)/block);
        if (frames==96 && block==16) assert(recorder.calls-before==6);
        for(int k=0;k<frames;++k)
        {
            const float x=float(++total)/1048576.f;
            assert(lout[k]==x && rout[k]==(channels==1 ? x : -x));
        }
        assert(total==recorder.processed && total+fifo.held()==input);
    }
    split.audioDeviceStopped();
    assert(fifo.stretched()==0 && rescued>0 && recorder.maxBlock==block);
    std::int64_t count=-1,first=-1; int paths=0;
    recorder.probe.mergeInto(count,first,paths);
    assert(count==0 && first==-1 && paths==1);
}

int main()
{
    using namespace apex_oboe;
    int cases=0;
    for(int rate:{44100,48000,96000})
        for(int limit:{16,32})
            for(int inputs:{1,2})
                for(int period:{48,96,128,192,240,256})
                    for(int mic:{96,192,240})
                    {
                        capture(rate,limit,inputs,period,mic);
                        ++cases;
                    }
    for(int n:{0,3,4,8}) assert(!canTrackDuplex(16,n,true,true,96,96,4096));
    assert(!canTrackDuplex(16,2,false,true,96,96,4096));
    assert(!canTrackDuplex(16,2,true,false,96,96,4096));
    assert(!canTrackDuplex(16,1,true,true,0,96,4096));
    assert(!canTrackDuplex(16,1,true,true,96,96,48));
    assert(!canTrackDuplex(512,2,true,true,96,96,4096));
    assert(CaptureReserve::targetFor(16,44100,512,true)==0);
    // Playback must remain protected even when the input is absent or cannot sync.
    assert(CaptureReserve::outputTarget(16,96,96,5760,48000)==288);
    assert(CaptureReserve::outputTarget(16,192,192,4096,48000)==384);
    assert(CaptureReserve::outputTarget(16,240,240,4096,44100)==480);
    assert(CaptureReserve::outputTarget(16,256,256,4096,44100)==512);
    assert(CaptureReserve::outputTarget(16,256,256,400,44100)==0);
    assert(CaptureReserve::outputTarget(16,240,240,4096,32000)==0);
    assert(CaptureReserve::outputTarget(64,96,96,5760,48000)==0);
    for(int block:{16,32,128})
    {
        OutputGuard g;
        for(int i=0;i<6;++i) assert(g.observe(0,288,96,5760,44100,block)==0);
        assert(g.observe(1,288,96,5760,44100,block)==0);
        assert(g.observe(2,288,96,5760,44100,block)==(block==16 ? 384 : 0));
        assert(g.observe(8,288,96,5760,44100,block)==0);
    }
    OutputGuard bounded;
    for(int i=0;i<5;++i) assert(!bounded.observe(0,288,96,5760,44100,16));
    assert(!bounded.observe(2,288,96,340,44100,16));
    assert(!bounded.observe(4,384,128,5760,44100,16));
    std::printf("APEX_LIVE16_PASS %d duplex configurations, exact channel sequence, JUCE 96 -> 6 x 16, bounded output recovery\n",cases);
}

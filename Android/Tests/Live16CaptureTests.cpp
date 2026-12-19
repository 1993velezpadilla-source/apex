// Host exercise of the pinned JUCE splitter plus the production capture
// reserve. The endpoint produces numbered stereo frames so lost/repeated
// frames, swapped channels or processing an oversized slice fail the test.
#include "../Source/ApexOboeInputContinuity.h"
#include "../../My DAW/DAW_Core/Source/DeviceCore/AudioDeviceBlockAdapterCore.h"
#include "../../My DAW/DAW_Core/Source/RecordingCore/TakeSignalProbe.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cassert>
#include <cstdio>
#include <vector>

#define JUCE_ANDROID 1
#define jassert(x) assert(x)
constexpr int jmin(int a, int b) { return std::min(a,b); }
struct AudioIODeviceCallbackContext {};
struct AudioIODevice
{
    int limit, inputs;
    int liveGroup=0;
    int getApexLiveGroup() const noexcept { return liveGroup; }
    struct Mask { int count; int countNumberOfSetBits() const { return count; } };
    int getCurrentBufferSizeSamples() const { return limit; }
    Mask getActiveInputChannels() const { return {inputs}; }
    Mask getActiveOutputChannels() const { return {2}; }
};
struct AudioIODeviceCallback
{
    virtual ~AudioIODeviceCallback() = default;
    virtual bool tryApexGroup(const float* const*,int,float* const*,int,int,
                              const AudioIODeviceCallbackContext&){return false;}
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
    bool allowAuto=false;
    bool tryApexGroup(const float* const* in,int ni,float* const* out,int no,int n,
                      const AudioIODeviceCallbackContext& ctx) override
    {
        if(!allowAuto)return false;
        audioDeviceIOCallbackWithContext(in,ni,out,no,n,ctx);
        return true;
    }
    void audioDeviceAboutToStart(AudioIODevice* d) override { limit=d->limit; channels=d->inputs; }
    void audioDeviceStopped() override {}
    void audioDeviceIOCallbackWithContext(const float* const* in, int nin, float* const* out,
                                         int nout, int n, const AudioIODeviceCallbackContext&) override
    {
        assert(nin==channels && nout==2 && n>0 && n<=limit);
        DAW::AudioDeviceBlockAdapterCore::forEachPreparedChunk(n,std::max(512,limit),[&](int offset,int frames) {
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
    assert(fifo.stretched()==0 && rescued>0 && recorder.maxBlock==std::min(block,burst));
    std::int64_t count=-1,first=-1; int paths=0;
    recorder.probe.mergeInto(count,first,paths);
    assert(count==0 && first==-1 && paths==1);
}

static void testAuto32()
{
    using apex_oboe::LiveLoadGuard;
    auto tick = [](LiveLoadGuard& g,int in,int out,int q,unsigned poll,bool late=false) {
        return g.observe(32,44100,96,late,in,out,q,96,poll);
    };
    LiveLoadGuard g;
    assert(g.observe(32,0,0,true,0,0,0,96,0)==32);
    // A cumulative counter on open isn't an error in this stream. Replaying
    // a single poll, an odd writer stamp or an isolated glitch can't promote.
    assert(tick(g,27747,565,365,2)==32);
    assert(tick(g,27747,566,1600,4,true)==32);
    for (int k=0;k<500;++k)
        assert(tick(g,99999,99999,10160,k%2?4:5)==32);
    for(unsigned p=6; p<=24; p+=2) assert(tick(g,27747,566,365,p)==32);
    assert(tick(g,27747,567,365,26)==32);
    // Evenly spaced 46 output XRuns in ~98 seconds can be nine polls apart.
    for(unsigned p=28; p<44; p+=2) assert(tick(g,27747,567,365,p)==32);
    assert(tick(g,27747,568,365,44)==96);
    for(unsigned p=46; p<1046; p+=2) assert(tick(g,0,0,365,p)==96);

    // Independent input/output failures and the measured 95801 extremes.
    for (const auto& bad : {std::array<int,3>{0,2,365}, {2,0,365},
                            {0,1152,365}, {27747,565,10160}})
    {
        g={};
        assert(tick(g,0,0,365,2)==32);
        assert(tick(g,bad[0],bad[1],bad[2],4)==96);
    }
    // Reopening resets. A saturated mic can stop growing while still
    // sounding an entire syllable late, even without hardware XRun counters.
    for (int rate:{44100,48000,96000})
        for (int burst:{48,96,192,240})
        {
            g={};
            const int healthy=std::max(rate/125,burst*4);
            const int full=rate*230/1000;
            for(unsigned i=0;i<48000;++i)
                assert(g.observe(32,rate,burst,i%100==0,-1,-1,healthy,burst,2*(i/115+1))==32);
            assert(g.observe(32,rate,burst,false,-1,-1,full,burst,1000)==32);
            assert(g.observe(32,rate,burst,false,-1,-1,full,burst,1002)==96);
        }
    g={};
    for(int i=0;i<5;++i) assert(tick(g,-1,-1,-1,0,true)==32);
    assert(tick(g,-1,-1,-1,0,true)==96);
    g={};
    assert(tick(g,-1,-1,365,2)==32);
    assert(tick(g,-1,-1,740,4)==32);
    assert(tick(g,-1,-1,865,6)==96);
    std::puts("APEX_AUTO32_PASS repeated XRuns, sustained overload, rising and saturated mic queues, stale polls and reopen");
}

static void testLoadGuard()
{
    using apex_oboe::LiveLoadGuard;
    auto tick = [](LiveLoadGuard& g,int in,int out,int q,unsigned poll,bool late=false) {
        return g.observe(16,44100,96,late,in,out,q,96,poll);
    };
    LiveLoadGuard g;
    for (unsigned i=0; i<12000; ++i)
        assert(tick(g,0,0,384,2*(i/115+1),i%111==2)==16);
    // Clean I/O with six separated late timers in 100 ms, followed by
    // normal headroom. Repeat for a full take, on both sides of 16 -> 32.
    for (int level:{16,32})
    {
        if (level==32) assert(tick(g,0,2,384,5000)==32);
        for (unsigned i=0;i<48000;++i)
        {
            const unsigned phase=i%480;
            const bool late=phase<42 && phase%7==0;
            assert(tick(g,0,level==16?0:2,384,200u*level+2*(i/115+1),late)==level);
        }
    }
    g={};
    assert(tick(g,0,0,384,220)==16);
    // An isolated underrun, a stale observation and a counter reset do not arm it.
    assert(tick(g,0,1,384,222)==16);
    assert(tick(g,0,22,4500,223)==16);
    for (int k=0;k<500;++k) assert(tick(g,0,1,4800,222)==16);
    for (unsigned p=224;p<240;p+=2) assert(tick(g,0,0,384,p)==16);
    assert(tick(g,0,1,384,240)==16);
    assert(tick(g,0,2,384,242)==32);
    for (int k=0;k<300;++k) assert(tick(g,0,2,384,244)==32);
    assert(tick(g,0,3,384,246)==32);
    assert(tick(g,7,10,900,248)==96);
    for (int k=0;k<5000;++k) assert(tick(g,7,10,384,250)==96);
    for (int n:{0,8193,16384}) assert(g.observe(16,44100,n,true,10,7,384,96,252)==96);
    g={};
    assert(tick(g,3657,435,365,2)==16);
    assert(tick(g,3657,435,710,4)==16);
    assert(tick(g,3657,435,820,6)==32);
    // The new grouping can settle while still reacting to fresh I/O
    // evidence. Never wait half a second while monitor latency runs away.
    LiveLoadGuard fault=g;
    assert(tick(fault,3664,440,830,8)==96);
    assert(tick(g,3657,435,820,8)==32);
    assert(tick(g,3657,435,940,10)==32);
    assert(tick(g,3657,435,900,12)==32);
    assert(tick(g,3657,435,1020,14)==32);
    assert(tick(g,3657,435,1140,16)==96);
    g={};
    for (int i=0;i<2;++i) assert(tick(g,-1,-1,-1,0,true)==16);
    assert(tick(g,-1,-1,-1,0,true)==32);
    for (int i=0;i<23;++i) assert(tick(g,-1,-1,-1,0,true)==32);
    for (int i=0;i<5;++i) assert(tick(g,-1,-1,-1,0,true)==32);
    assert(tick(g,-1,-1,-1,0,true)==96);
    // A device without telemetry still responds to sustained pressure
    // even when an occasional on-time callback breaks the streak.
    for (int rate:{44100,48000,96000})
        for (int burst:{48,96,192,240})
        {
            LiveLoadGuard guard;
            int level=16;
            for (int i=0;i*burst<rate/5;++i)
                level=guard.observe(16,rate,burst,i%2==0,-1,-1,-1,burst,0);
            assert(level==96);
        }
    for (int limit : {48,96,128,256,512})
        assert(g.observe(limit,48000,96,true,3657,435,5800,96,32)==limit);

    // Exercise the actual patched JUCE dispatch across both changes, with
    // variable native tails and with opt-out. No duplication, FIFO or drift.
    for(int request : {32,64}) for(bool accepts : {true,false}) for(int ch:{1,2})
    {
        Recorder recorder;
        recorder.allowAuto=accepts;
        AudioIODevice d{request,ch,request};
        CallbackMaxSizeEnforcer split(recorder);
        split.audioDeviceAboutToStart(&d);
        int sent=0;
        for(int limit:{request,96})
        {
            if(limit<request)continue;
            d.liveGroup=limit;
            recorder.limit=accepts ? limit : request;
            for(int n:{96,128,64,63,95,1,16,17,31,32,48,65,96,191,192,240,256,511})
            {
                float a[512],b[512],l[512]{},r[512]{};
                for(int i=0;i<n;++i){ a[i]=float(sent+i+1)/1048576.f; b[i]=-a[i]; }
                const float* ins[]{a,b}; float* outs[]{l,r};
                const int before=recorder.calls;
                split.audioDeviceIOCallbackWithContext(ins,ch,outs,2,n,{});
                assert(recorder.calls-before==(n+recorder.limit-1)/recorder.limit);
                for(int i=0;i<n;++i) assert(l[i]==a[i] && r[i]==(ch==1?a[i]:b[i]));
                sent+=n;
                assert(recorder.processed==sent);
            }
        }
        split.audioDeviceStopped();
    }
    std::puts("APEX_LIVE_GROUPS_PASS 32/64/96, 96-frame dispatches 3/2/1, mono/stereo variable tails, fixed clients, stale polls, overload and reset");
}

// Use the same enforcer across reopen, exactly as AudioDeviceManager does.
// Each input frame must reach its output in this delivery, including tails.
static void testRecordToMix()
{
    int cases=0;
    for (int rate : {44100,48000,96000})
        for (int channels : {1,2})
        {
            Recorder sink;
            AudioIODevice d{32,channels,32};
            CallbackMaxSizeEnforcer dispatch(sink);
            std::vector<float> a(8192), b(8192), l(8192), r(8192);
            const float* ins[]{a.data(),b.data()};
            float* outs[]{l.data(),r.data()};
            int sent=0;
            for (int limit : {32,2048,64,4096,128,384,512,768,1024,1536,2048,4096,256,192,160,96,48,32})
            {
                d.limit=d.liveGroup=limit;
                dispatch.audioDeviceAboutToStart(&d);
                for (int n : {96,96,rate/500,1,95,97,192,240,384,576,1024,2047,2048,4097,8192,31})
                {
                    for (int i=0;i<n;++i)
                    {
                        a[i]=float(sent+i+1)/1048576.f;
                        b[i]=-a[i];
                        l[i]=r[i]=0;
                    }
                    const int before=sink.calls;
                    dispatch.audioDeviceIOCallbackWithContext(ins,channels,outs,2,n,{});
                    assert(sink.calls-before==(n+limit-1)/limit);
                    for (int i=0;i<n;++i)
                        assert(l[i]==a[i] && r[i]==(channels==1?a[i]:b[i]));
                    sent+=n;
                    assert(sink.processed==sent);
                    ++cases;
                }
                dispatch.audioDeviceStopped();
            }
        }
    std::printf("APEX_RECORD_TO_MIX_PASS deliveries=%d variable tails, reopen and sample order\n",cases);
}

struct RunningSession
{
    int bufferSize=128, inputClock=48000, captureClock=0, captureBurst=96;
    int sampleRate=48000, freshForFrames=0;
    bool clockCapable=true, fastMic=true, captureReady=false;
    std::atomic<int> requestedBlock{128}, autoGroup{128}, micBurst{96}, micCapacity{11520};
    std::atomic<int> sourceMargin{0}, reserveTarget{0}, reservedInput{0};
    std::atomic<bool> duplexSync{true};
    apex_oboe::CaptureReserve captureReserve;
    apex_oboe::MicSlew micSlew;
    apex_oboe::IdleMicRecovery idleRecovery;
    apex_oboe::LiveLoadGuard loadGuard;
    #include "ApexAcceptBlockChange.inc"
};

static void testRunningChange()
{
    int count=0;
    for (int initial : apex_oboe::processingSizes)
        for (int rate : {44100,48000,96000})
        {
            RunningSession session;
            session.sampleRate=rate;
            Recorder sink;
            sink.allowAuto=true;
            AudioIODevice d{initial,2,initial};
            CallbackMaxSizeEnforcer dispatch(sink);
            dispatch.audioDeviceAboutToStart(&d);
            int sent=0;
            for (int limit : {initial,32,64,2048,2048,128,1024,256,512,32})
            {
                session.requestedBlock.store(limit);
                session.acceptBlockChange();
                assert(session.duplexSync.load()==(limit<=256));
                assert((session.reserveTarget.load()>0)==(limit<=64));
                assert(session.autoGroup.load()==limit);
                d.liveGroup=session.autoGroup.load();
                sink.limit=std::min(limit,std::max(initial,512));
                for (int n : {1,96,128,97,192,512,1024,1824,2048,2049})
                {
                    float a[2049], b[2049], l[2049]{}, r[2049]{};
                    for (int i=0;i<n;++i) { a[i]=float(sent+i+1)/1048576.f; b[i]=-a[i]; }
                    const float* ins[]{a,b};
                    float* outs[]{l,r};
                    dispatch.audioDeviceIOCallbackWithContext(ins,2,outs,2,n,{});
                    for (int i=0;i<n;++i) assert(l[i]==a[i] && r[i]==b[i]);
                    sent+=n;
                    assert(sink.processed==sent);
                    ++count;
                }
            }
            dispatch.audioDeviceStopped();
        }
    std::printf("APEX_RUNNING_BUFFER_PASS deliveries=%d, exact stereo samples without restart\n",count);
}

int main()
{
    testRunningChange();
    testRecordToMix();
    testAuto32();
    testLoadGuard();
    using namespace apex_oboe;
    int cases=0;
    for(int rate:{44100,48000,96000})
        for(int limit:{16,32,64})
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
    assert(CaptureReserve::outputTarget(64,96,96,5760,48000)==288);
    for(int block:{16,32,64,128})
    {
        OutputGuard g;
        for(int i=0;i<6;++i) assert(g.observe(0,288,96,5760,44100,block)==0);
        assert(g.observe(1,288,96,5760,44100,block)==0);
        assert(g.observe(2,288,96,5760,44100,block)==0);
        assert(g.observe(8,288,96,5760,44100,block)==0);
        OutputGuard two;
        for(int i=0;i<6;++i)assert(!two.observe(0,192,96,5760,44100,block));
        assert(two.observe(2,192,96,5760,44100,block)==((block==16 || block==32 || block==64) ? 288 : 0));
        assert(two.observe(4,288,96,5760,44100,block)==0);
    }
    OutputGuard bounded;
    for(int i=0;i<5;++i) assert(!bounded.observe(0,288,96,5760,44100,16));
    assert(!bounded.observe(2,288,96,340,44100,16));
    assert(!bounded.observe(4,384,128,5760,44100,16));
    std::printf("APEX_LIVE_CAPTURE_PASS %d duplex configurations, exact channel sequence, JUCE 96 -> 64+32 or 3 x 32, bounded output recovery\n",cases);
}

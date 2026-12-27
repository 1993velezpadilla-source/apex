#include "../Source/ApexOboeInputContinuity.h"
#include "../../My DAW/DAW_Core/Source/AudioEngineCore/ClipReadEdge.h"
#include <cassert>
#include <cstdio>
#include <optional>

struct Capture
{
    int queued = 960;
    std::optional<int> getAvailableFrames() const { return queued; }
    int getFramesPerBurst() const { return 96; }
    void read(float*, int n, int) { queued -= n; }
};

struct Stereo
{
    float x[2][193]{};
    int getNumSamples() const { return 193; }
    int getNumChannels() const { return 2; }
    const float* getReadPointer(int ch) const { return x[ch]; }
    float* getWritePointer(int ch) { return x[ch]; }
};

// The missing samples become available again on the next pull. Do not
// confuse this with a device permanently losing part of the waveform.
static void testReserve()
{
    using R = apex_oboe::CaptureReserve;
    assert(R::targetFor(32,44100,96,true) == 192);
    assert(R::targetFor(16,48000,96,true) == 192);
    assert(R::targetFor(32,44100,96,false) == 0);
    assert(R::targetFor(64,44100,96,true) == 192);
    assert(R::targetFor(64,44100,96,false) == 0);
    assert(R::targetFor(128,44100,96,true) == 0);
    assert(R::targetFor(32,44100,0,true) == 0);
    assert(R::outputTarget(32,96,96,5760,44100) == 288);
    assert(R::outputTarget(64,96,96,5760,44100) == 288);
    assert(R::outputTarget(0,96,96,5760,44100) == 0);
    assert(R::outputTarget(32,192,96,5760,44100) == 288);
    assert(R::outputTarget(32,288,96,5760,44100) == 0);
    assert(R::outputTarget(32,384,96,5760,44100) == 0);
    assert(R::outputTarget(32,96,96,192,44100) == 192);
    assert(R::outputTarget(32,192,96,192,44100) == 0);
    assert(R::outputTarget(32,96,96,5760,0) == 0);
    assert(R::outputTarget(32,80,96,5760,44100) == 288);
    assert(R::outputTarget(32,128,128,5760,44100) == 256);
    assert(R::sourceMargin(192,96,5760,44100,48000) == 96);
    assert(R::sourceMargin(192,96,5760,44100,0) == 96);
    assert(R::sourceMargin(192,96,5760,48000,48000) == 0);
    assert(R::sourceMargin(192,96,192,44100,48000) == 0);
    assert(R::sourceMargin(192,96,5760,44100,44100) == 0);
    assert(R::sourceMargin(0,96,5760,44100,48000) == 0);
    assert(R::outputTarget(32,96,96,96,44100) == 0);
    R r;
    float a[512]{}, b[512]{};
    float* planes[] = {a,b};
    for (int channels : {1,2})
    {
        r.reset(192);
        int input=0, output=0, covered=0;
        for (int i=0; i<160; ++i)
        {
            const int want = r.request(96,512,channels,true);
            const int pending=(i+1)*96-input;
            const int got=(i>=10 && i<=130 && i%10==0) ? 0 : std::min(want,pending);
            for (int k=0; k<got; ++k) { a[k]=static_cast<float>(++input); b[k]=-a[k]; }
            const int n=r.process(planes,got);
            assert(n==(i<2 ? 0 : 96));
            for (int k=0; k<n; ++k)
            {
                assert(a[k]==float(++output));
                if (channels==2) assert(b[k]==-a[k]);
            }
            if (r.rescued()) ++covered;
            assert(input==output+r.held());
        }
        assert(covered==13 && r.stretched()==0 && r.held()==192);
        for (int i=0; i<7; ++i)
        {
            r.request(96,512,channels,true);
            assert(r.process(planes,0)==(i<2 ? 96 : 0));
        }
        assert(r.held()==0 && r.ready());
    }
    // A persistent slower input should not drain the FIFO. Preserve a
    // monotonic ramp with phase-locked channels during fractional steps.
    r.reset(192);
    int input=0, output=0;
    float last=0;
    for (int i=0; i<12000; ++i)
    {
        const int want=r.request(96,512,2,true);
        const int got=std::min(want,96-(i%50==49 ? 1 : 0));
        for (int k=0;k<got;++k) { a[k]=float(++input); b[k]=-a[k]; }
        const int n=r.process(planes,got);
        if (i>1) assert(n==96);
        for(int k=0;k<n;++k)
        {
            assert(a[k]==-b[k] && a[k]-last>.8f && a[k]-last<1.2f);
            last=a[k];
        }
        output+=n;
        assert(input+r.stretched()==output+r.held());
    }
    assert(r.stretched()>0 && r.held()>0);
    r.reset(0);
    assert(r.request(32,512,2,true)==32 && r.process(planes,12)==12 && r.held()==0);
    std::puts("APEX_RESERVE_PASS exact, mono, stereo, delayed input, starvation, clock drift and reset");
}

// Model nonblocking reads from a 48 kHz producer in 96-frame bursts.
// Its release phase varies independently of the 44.1 kHz USB endpoint.
// A short read is NOT a lost frame. Check the actual sample sequence too.
static int convertedPulls(int margin, int phase, bool jitter)
{
    apex_oboe::CaptureReserve fifo;
    fifo.reset(192,margin);
    float a[512] {}, b[512] {};
    float* channels[] = {a,b};
    int input=0, output=0, partial=0;
    for (int i=1; i<=38544; ++i)
    {
        const int available = int(((phase + i*96LL*48000/44100)/96)*96*44100/48000);
        const int want=fifo.request(96,512,2,true);
        const int read=(jitter && i%911==0) ? 0 : std::min(want,available-input);
        assert(read>=0 && want<=512);
        for (int j=0; j<read; ++j) { a[j]=float(++input); b[j]=-a[j]; }
        const int n=fifo.process(channels,read);
        if (i>=5) assert(n==96);
        for (int j=0; j<n; ++j)
            assert(a[j]==float(++output) && b[j]==-a[j]);
        if (fifo.rescued()) ++partial;
        assert(input==output+fifo.held());
    }
    assert(fifo.stretched()==0);
    fifo.reset(192,margin);
    assert(!fifo.ready() && fifo.held()==0);
    return partial;
}

int main()
{
    int oldReads=0, newReads=0;
    for (int phase=0; phase<96; phase+=8)
    {
        oldReads+=convertedPulls(0,phase,false);
        newReads+=convertedPulls(96,phase,false);
        assert(convertedPulls(96,phase,true)>=42);
    }
    std::printf("APEX_INPUT_CADENCE_PASS 12 phases: partial pulls %d -> %d, zero loss\n",oldReads,newReads);
    assert(oldReads>0 && newReads < oldReads/10);
    testReserve();
    int trials = 0;
    for (int rate : {44100,48000})
        for (int n : {16,32,48,64,96})
            for (int phase = 0; phase < 96; ++phase)
            {
                Capture input;
                apex_oboe::StartupInput trim;
                float scratch[2048]{};
                trim.prime(input, scratch, 2048, n, 96, 48000, rate);
                const int initial = input.queued;
                trim.delivered(n);
                trim.prime(input, scratch, 2048, n, 96, 48000, rate);
                assert(input.queued == initial);
                for (int i = 0; i < 500; ++i)
                {
                    const auto device = phase + 1LL * i * n * 48000 / rate;
                    const auto produced = device / 96 * 96 * rate / 48000;
                    assert(produced + initial - i*n >= n);
                }
                ++trials;
            }
    for (int n : {16,32,48,64,96,128,192})
    {
        DAW::ClipReadEdge guard, neighbour;
        Stereo a{}, adjacent{};
        for (int i=0; i<n; ++i)
        {
            a.x[0][i] = 0.6f;
            a.x[1][i] = -0.3f;
            adjacent.x[0][i] = i & 1 ? 0.25f : -0.75f;
            adjacent.x[1][i] = i == 0 ? 0.5f : 0.f; // intentional hard onset
        }
        const Stereo untouched = adjacent;
        assert(!neighbour.process(adjacent,n,true,1,1,0));
        assert(!guard.process(a,n,true,1,1,0));
        Stereo lost{};
        lost.x[0][n] = 42.f;
        assert(guard.process(lost,n,false,1,2,n));
        assert(!neighbour.process(adjacent,n,true,1,2,n));
        assert(lost.x[0][0] == 0.6f && lost.x[0][n-1] == 0.f && lost.x[0][n] == 42.f);
        for (int i=0; i<n; ++i)
            assert(lost.x[0][i] == -2.f * lost.x[1][i]);
        Stereo missing{};
        assert(!guard.process(missing,n,false,1,3,2*n));
        assert(!neighbour.process(adjacent,n,true,1,3,2*n));
        assert(!guard.process(a,n,true,1,4,3*n));
        assert(!neighbour.process(adjacent,n,true,1,4,3*n));
        for (int ch=0; ch<2; ++ch)
            for (int i=0; i<n; ++i) assert(adjacent.x[ch][i] == untouched.x[ch][i]);
        assert(a.x[0][0] == 0 && a.x[0][n-1] == 0.6f);
        // Replacing a graph, seeking or skipping a callback invalidates the tail.
        assert(!guard.process(missing,n,false,2,5,4*n));
        assert(!guard.process(a,n,true,2,6,5*n));
        assert(!guard.process(missing,n,false,2,7,0));
        assert(!guard.process(a,n,true,2,8,n));
        assert(!guard.process(missing,n,false,2,10,2*n));
        for (int i=0; i<n; ++i) assert(missing.x[0][i] == 0.f);
    }
    std::printf("APEX_SMALL_BLOCK_PASS capturePhases=%d clipTransitions=7\n",trials);
}

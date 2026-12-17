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

int main()
{
    int trials = 0;
    for (int rate : {44100,48000})
        for (int n : {16,32,48,96})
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
        DAW::ClipReadEdge guard;
        Stereo a{};
        for (int i=0; i<n; ++i)
        {
            a.x[0][i] = 0.6f;
            a.x[1][i] = -0.3f;
        }
        assert(!guard.process(a,n,true,1,1,0));
        Stereo lost{};
        lost.x[0][n] = 42.f;
        assert(guard.process(lost,n,false,1,2,n));
        assert(lost.x[0][0] == 0.6f && lost.x[0][n-1] == 0.f && lost.x[0][n] == 42.f);
        for (int i=0; i<n; ++i)
            assert(lost.x[0][i] == -2.f * lost.x[1][i]);
        Stereo missing{};
        assert(!guard.process(missing,n,false,1,3,2*n));
        assert(!guard.process(a,n,true,1,4,3*n));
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

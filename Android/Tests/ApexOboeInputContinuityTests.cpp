#include "../Source/ApexOboeInputContinuity.h"
#include <array>
#include <cassert>
#include <cmath>
#include <iostream>

static void testAuto64()
{
    using apex_oboe::LiveLoadGuard;
    constexpr int rate = 44100, burst = 96, requested = 64;
    LiveLoadGuard guard;
    const auto tick = [&](unsigned poll, int in, int out, int depth, bool late = false)
    {
        return guard.observe(requested, rate, burst, late, in, out, depth, burst, poll);
    };
    // A full healthy take with occasional late deliveries remains at 64.
    assert(tick(0, -1, -1, -1) == 64);
    for (unsigned cb = 0; cb < 47546; ++cb)
        assert(tick(2 * (cb / 115 + 1), 0, 0, 384, cb % 26 == 0) == 64);
    // One overrun, a torn poll and stale readings do not force a change.
    assert(tick(830, 0, 1, 384) == 64);
    assert(tick(831, 90, 20, 10161) == 64);
    assert(tick(830, 90, 20, 10161) == 64);
    for (unsigned stamp = 832; stamp < 848; stamp += 2)
        assert(tick(stamp, 0, 1, 384) == 64);
    assert(tick(848, 0, 2, 384) == 96);
    for (unsigned cb = 0; cb < 47546; ++cb)
        assert(tick(850 + 2 * (cb / 115), 0, 2, 384) == 96);
    // Reopening restores 64. Sustained overload, a burst of XRuns or
    // a persistently backed-up microphone each protect the next delivery.
    guard = {};
    for (int i = 0; i < 5; ++i) assert(tick(2, -1, -1, -1, true) == 64);
    assert(tick(2, -1, -1, -1, true) == 96);
    guard = {};
    assert(tick(2, 0, 0, 384) == 64);
    assert(tick(4, 2, 0, 384) == 96);
    guard = {};
    assert(tick(2, -1, -1, 10161) == 64);
    assert(tick(4, -1, -1, 10161) == 96);
    std::cout << "APEX_AUTO64_PASS CB96, isolated and repeated errors, deadline pressure, backlog and reopen\n";
}

int main()
{
    testAuto64();
    struct Stream {
        int queued=0, burst=192, dropped=0, calls=0;
        struct Available {
            int count;
            explicit operator bool() const { return count>=0; }
            int value() const { return count; }
        };
        Available getAvailableFrames() { ++calls; return {queued}; }
        int getFramesPerBurst() const { return burst; }
        int read(float*, int n, int timeout) { assert(timeout==0); dropped+=n; return n; }
    };
    {
        apex_oboe::StartupInput startup;
        std::array<float,1024> scratch{};
        Stream mic;
        for (int q : {-1, 0, 0, 768}) {
            mic.queued=q;
            startup.prime(mic,scratch.data(),1024,96,96);
            startup.delivered(q > 0 ? 96 : 0);
        }
        assert(mic.calls==4 && mic.dropped==768-192-96);
        startup.prime(mic,scratch.data(),1024,96,96);
        assert(mic.calls==4);
        // A race between an empty availability query and a successful
        // partial read must never cause a subsequent trim of valid input.
        startup.reset();
        mic.queued=0;
        startup.prime(mic,scratch.data(),1024,96,96);
        startup.delivered(1);
        mic.queued=768;
        startup.prime(mic,scratch.data(),1024,96,96);
        assert(mic.calls==5);
    }
    {
        using R = apex_oboe::CaptureResult;
        const auto check = [](int channels, bool probe, R stereo, R mono, int expect, int expectedOpens) {
            int opens=0, last=0;
            const auto result=apex_oboe::openCapture(channels,probe,[&](int n) {
                ++opens;
                last=n;
                return n==1 ? mono : stereo;
            });
            assert(result==expect && opens==expectedOpens);
            assert(last==expect || (stereo==R::failed && mono==R::failed));
        };
        check(2,true,R::standard,R::lowLatency,1,2);
        check(2,true,R::lowLatency,R::lowLatency,2,1);
        check(2,true,R::standard,R::standard,2,3);
        check(2,true,R::standard,R::failed,2,3);
        check(2,true,R::failed,R::standard,1,2);
        check(2,true,R::failed,R::failed,2,2);
        check(2,false,R::standard,R::lowLatency,2,1);
        check(8,false,R::standard,R::lowLatency,8,1);
        check(1,true,R::lowLatency,R::standard,1,1);
    }
    {
        apex_oboe::OutputGuard guard;
        for(int i=0;i<5;++i) assert(!guard.observe(i,96,96,960,48000));
        assert(!guard.observe(5,96,96,960,48000));
        for(int i=0;i<9;++i) assert(!guard.observe(5,96,96,960,48000));
        assert(!guard.observe(6,96,96,960,48000));
        assert(guard.observe(7,96,96,960,48000)==192);
        assert(!guard.observe(42,96,96,960,48000));
        for(auto q : {96,192}) {
            apex_oboe::OutputGuard g;
            for(int i=0;i<5;++i) assert(!g.observe(0,q,96,960,48000));
            assert(!g.observe(-1,q,96,960,48000));
            assert(!g.observe(2,q,96,120,48000));
            assert(!g.observe(4,192,192,960,48000));
            assert(!g.observe(0,q,96,960,48000));
            assert(g.observe(3,q,96,960,48000)==(q==96 ? 192 : 0));
        }
    }
    std::cout<<"OBOE_DUPLEX_PASS: empty startup, route fallback, bounded output recovery\n";
    for(int n : {16,32,64,92,96,128,192,256,512,1024}) {
        apex_oboe::StartupInput startup;
        std::array<float,1024> scratch{};
        Stream stream;
        stream.queued=n+stream.burst+350;
        startup.prime(stream,scratch.data(),1024,n,240);
        assert(stream.dropped==350);
        for(int i=0;i<1000;++i) startup.prime(stream,scratch.data(),1024,n,240);
        assert(stream.dropped==350 && stream.calls==1);
        for(int queued : {-1,0,n,n+stream.burst}) {
            startup.reset();
            stream.queued=queued;
            startup.prime(stream,scratch.data(),1024,n,240);
            assert(stream.dropped==350);
        }
        startup.reset();
        stream.queued=5000;
        startup.prime(stream,scratch.data(),1024,n,240);
        assert(stream.dropped==1374);
    }
    // Adversarial fixed callback phases, including non-divisors. The
    // initial reserve must cover every grouped pull before a new burst.
    for (int burst : {48, 96, 128, 192, 240, 256}) {
        for (int n : {16,32,64,92,96,128,192,256,512,1024}) {
            apex_oboe::StartupInput startup;
            std::array<float,1024> scratch{};
            Stream stream;
            stream.burst=burst;
            stream.queued=n+burst+350;
            startup.prime(stream,scratch.data(),1024,n,burst);
            const int retained=stream.queued-stream.dropped;
            assert(retained>=n && retained<=n+burst);
            if (burst==192 && n==96) assert(retained==216);
            for(int phase=0;phase<n;phase+=std::gcd(n,burst)) {
                int due=phase+burst, queued=retained;
                for(int block=0;block<128;++block) {
                    while(due>=n) { assert(queued>=n); queued-=n; due-=n; }
                    due+=burst; queued+=burst;
                }
            }
            startup.prime(stream,scratch.data(),1024,n,burst);
            assert(stream.calls==1);
        }
    }
    using apex_oboe::InputContinuity;
    // Input repair must neither boost nor attenuate healthy capture.
    for (int n : {16,32,64,92,96,128,192,256,512}) {
        InputContinuity continuity(24);
        std::array<float,512> x{};
        for (int pass=0;pass<64;++pass) {
            for (int i=0;i<n;++i)
                x[i]=float(.85*std::sin((n*pass+i)*.083));
            const auto original=x;
            continuity.process(x.data(),n,n);
            for (int i=0;i<n;++i) {
                assert(std::abs(x[i])<=std::abs(original[i]));
                if (pass*n+i>=24) assert(x[i]==original[i]);
            }
        }
    }
    InputContinuity a(24), b(24);
    std::array<float, 64> x{}, y{};
    x.fill(0.48f); y=x;
    a.process(x.data(),64,64);
    b.process(y.data(),64,64);
    assert(x==y && x.back()==0.48f);
    x.fill(99.0f); y=x;
    // Completely empty reads must decay continuously across callbacks,
    // and must not leak a pre-existing input sample after the fade.
    a.process(x.data(),64,0);
    b.process(y.data(),7,0);
    b.process(y.data()+7,11,0);
    b.process(y.data()+18,46,0);
    assert(x==y);
    assert(std::abs(x[0]-0.48f)<0.021f);
    for(int i=24;i<64;++i) assert(x[i]==0.0f);
    x.fill(0.48f); y=x;
    a.process(x.data(),64,64);
    b.process(y.data(),3,3);
    b.process(y.data()+3,61,61);
    assert(x==y && x.back()==0.48f);
    // Partial read followed by full and partial callbacks; missing suffix
    // is synthesized, not stale. Once valid again, normal samples are exact.
    x.fill(0.48f);
    a.process(x.data(),64,13);
    assert(x[12]==0.48f);
    assert(std::abs(x[13]-x[12])<0.021f);
    assert(x.back()==0.0f);
    x.fill(0.48f);
    a.process(x.data(),64,64);
    assert(x.back()==0.48f);
    // A single missing sample must not produce a large gain dip.
    x.fill(0.48f);
    a.process(x.data(),64,63);
    assert(x.back() > 0.48f * 0.994f && x.back() <= 0.48f);
    x.fill(0.48f);
    a.process(x.data(),64,64);
    for(auto sample:x) assert(sample>0.48f*0.994f && sample<=0.480001f);
    a.reset();
    x.fill(9.0f);
    a.process(x.data(),64,0);
    for(auto sample:x) assert(sample==0.0f);
    std::cout<<"OBOE_INPUT_CONTINUITY_PASS: zero/partial reads, recovery, partition invariance\n";
}

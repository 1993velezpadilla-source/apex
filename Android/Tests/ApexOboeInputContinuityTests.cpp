#include "../Source/ApexOboeInputContinuity.h"
#include <array>
#include <cassert>
#include <cmath>
#include <iostream>

int main()
{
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

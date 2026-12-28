// g++ -std=c++17 -O2 Android/Tests/LitePlaybackRecoveryTests.cpp && ./a.out
#include "../Source/ApexOboeInputContinuity.h"
#include <cassert>
#include <cstdio>
using apex_oboe::OutputGuard;

int main()
{
    apex_oboe::PlaybackInterval interval;
    for (unsigned mask=0; mask<1024; ++mask)
    {
        for (int delivery=0; delivery<10; ++delivery)
            interval.observe((mask & (1u << delivery)) == 0);
        assert(interval.consume() == (mask == 0));
        assert(!interval.consume());
    }
    interval.observe(true);
    interval.reset();
    assert(!interval.consume());
    int cases=0;
    for(int rate : {32000,44100,48000,88200,96000,192000})
    for(int burst : {512,640,768,882,960,1024,1440,1920,4096})
    for(int extra : {0,123,512,882,960,1024,4096})
    for(int first : {0,13,124566})
    {
        const int current=burst*2, capacity=current+extra;
        const int expected=std::min({current+burst,capacity,rate*60/1000});
        const bool valid=burst<=rate/40 && expected>current;
        OutputGuard guard;
        const auto poll=[&](int count,bool playing=true)
        {
            guard.playbackEvidence(playing);
            return guard.observe(count,current,burst,capacity,rate,256,true);
        };
        // Unknown driver counters and a previous session's xrun history.
        assert(poll(-1)==0 && poll(first)==0 && poll(first)==0);
        assert(poll(first+1)==(valid ? expected : 0));
        // No repeated queue changes after the first attempt.
        assert(poll(first+4)==0 && poll(first+5)==0);
        ++cases;
    }
    const auto check=[](bool standard,int block,bool approve)
    {
        OutputGuard guard;
        const auto poll=[&](int count)
        {
            guard.playbackEvidence(approve);
            return guard.observe(count,1920,960,2880,48000,block,standard);
        };
        assert(poll(31)==0 && poll(0)==0);
        return poll(1);
    };
    assert(check(true,256,true)==2880);
    assert(check(true,256,false)==0);
    assert(check(false,256,true)==0);
    for(int n : {16,32,64,128,512,1024,2048})
        assert(check(true,n,true)==0);
    OutputGuard guard;
    auto plain=[&](int count){return guard.observe(count,1920,960,2880,48000,256,true);};
    guard.playbackEvidence(true);
    assert(plain(0)==0 && plain(1)==0); // evidence consumed, not sticky
    for(int i=0;i<9;++i) assert(plain(1)==0);
    assert(plain(2)==0 && plain(3)==2880); // prior two-fault rule still works
    for (bool missing : {false, true})
    {
        OutputGuard session;
        session.playbackEvidence(true);
        assert(session.observe(5,1920,960,2880,48000,256,true)==0);
        session.playbackEvidence(missing);
        assert(session.observe(missing ? -1 : 7,1920,960,2880,48000,256,true)==0);
        for (int counter : {12,13})
        {
            session.playbackEvidence(true);
            assert(session.observe(counter,1920,960,2880,48000,256,true)==(counter==13 ? 2880 : 0));
        }
    }
    std::printf("PASS %d automatic queue cases and isolated manual, fast and live policies\n",cases);
}

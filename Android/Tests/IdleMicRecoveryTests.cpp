#include "../Source/ApexOboeInputContinuity.h"

#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace
{
using Recovery = apex_oboe::IdleMicRecovery;
using Reserve = apex_oboe::CaptureReserve;
constexpr int rate = 44100;
constexpr int burst = 96;
constexpr int cap = 5760;
constexpr int errors = 27747;
constexpr int lag = 10161 - 192; // 230.4 ms including the application's retained reserve
constexpr int quarter = (rate / 4 + burst - 1) / burst;

void check(bool ok, int line)
{
    if (ok) return;
    std::fprintf(stderr, "IdleMicRecovery check failed on line %d\n", line);
    std::abort();
}
#define CHECK(x) check((x), __LINE__)

int poll(Recovery& r, unsigned stamp, int depth = lag, int xruns = errors,
         bool idle = true, bool enabled = true)
{
    return r.request(idle, enabled, burst, rate, burst, cap, depth, xruns, stamp);
}

void stallDuringTake()
{
    // Reproduce a full 34,921-delivery take, then recover on idle hardware
    // polls. The DSP subdivisions must not count as idle device callbacks.
    for (const int dsp : {16, 32, 64})
    {
        Recovery r;
        const int reserve = Reserve::targetFor(dsp, rate, burst, true);
        CHECK(reserve == 192);
        int xruns = 0;
        unsigned stamp = 2;
        for (int cb = 0; cb < 34921; ++cb)
        {
            if (cb % quarter == 0) stamp += 2;
            if (cb >= 34921 - errors) ++xruns;
            CHECK(poll(r, stamp, xruns ? lag : 192, xruns, false) == 0);
        }
        CHECK(xruns == errors);
        int depth = lag;
        int pulls = 0;
        for (int tick = 0; tick < 8; ++tick)
        {
            stamp += 2;
            if (depth > cap) xruns += quarter;
            const int measured = depth;
            int removed = 0;
            for (int cb = 0; cb < quarter; ++cb)
            {
                const int n = poll(r, stamp, measured, xruns);
                if (tick == 0) CHECK(n == 0);
                CHECK(n >= 0 && n <= burst * 4);
                if (n > 0)
                {
                    ++pulls;
                    depth -= n;
                    removed += n;
                    r.completed(n, n, burst + reserve);
                }
                CHECK(removed <= rate / 16 && depth >= burst * 3);
            }
        }
        CHECK(pulls > 0 && depth == burst * 3);
    }
}

int arm(Recovery& r)
{
    CHECK(poll(r, 2, lag, errors, false) == 0);
    for (int i = 0; i < quarter; ++i) CHECK(poll(r, 4, lag, errors+1) == 0);
    const int n = poll(r, 6, lag, errors+2);
    CHECK(n == 4 * burst);
    return n;
}

void cancellation()
{
    for (const int got : {0, 1, 4 * burst - 1})
    {
        Recovery r;
        const int n = arm(r);
        r.completed(n, got, burst + 192);
        CHECK(poll(r, 6, lag, errors+2) == 0);
        CHECK(poll(r, 8, lag, errors+3) == 0);
        CHECK(poll(r, 10, lag, errors+4) > 0);
    }
    for (const bool idle : {false, true})
    {
        Recovery r;
        const int n = arm(r);
        r.completed(n, n, burst + 192);
        // Either REC starts or the user disables sync during the ticket.
        for (int i=0; i<quarter; ++i)
            CHECK(poll(r, 8, lag, errors+3, idle, !idle) == 0);
        CHECK(poll(r, 8, lag, errors+3) == 0);
        for (int i=0; i<quarter; ++i) CHECK(poll(r, 10, lag, errors+4) == 0);
        CHECK(poll(r, 12, lag, errors+5) > 0);
    }
}

void staleAndInvalid()
{
    Recovery r;
    for (unsigned stamp=2; stamp<=400; stamp+=2)
        for (int cb=0; cb<quarter; ++cb)
            CHECK(poll(r, stamp, lag, errors) == 0); // old XRuns, no evidence of new overwrite
    CHECK(poll(r, 402, lag, errors + 1) == 0);
    CHECK(poll(r, 403, lag, errors + 2) == 0); // torn poll
    CHECK(poll(r, 406, lag, errors + 3) == 0); // missed a poll
    CHECK(poll(r, 408, -1, errors + 4) == 0);
    CHECK(poll(r, 410, lag, -1) == 0);
    CHECK(poll(r, 412, lag, 0) == 0);
    for (unsigned stamp=414; stamp<450; stamp+=2)
        CHECK(poll(r, stamp, stamp % 4 ? 576 : 1500, 0) == 0); // transient
    CHECK(poll(r, 450, 0, 0) == 0);
    CHECK(poll(r, 452, 1500, 0) == 0);
    CHECK(poll(r, 454, 1500, 0) == burst * 4); // sustained, within capacity
    CHECK(poll(r, 456, burst, 0) == 0); // new low observation revokes outstanding ticket

    Recovery bad;
    for (unsigned stamp=2; stamp<500; stamp+=2)
    {
        for (int hz : {0, 7999, 192001})
            CHECK(!bad.request(true, true, burst, hz, burst, cap, 2000, 0, stamp));
        for (int frames : {-1, 0, rate/80+1})
            CHECK(!bad.request(true, true, frames, rate, burst, cap, 2000, 0, stamp));
        CHECK(!bad.request(true, true, burst, rate, 0, cap, 2000, 0, stamp));
        CHECK(!bad.request(true, true, burst, rate, burst, 0, 2000, 0, stamp));
    }
}

void deadlines()
{
    Recovery r;
    CHECK(!poll(r, 2, 2000));
    CHECK(!poll(r, 4, 2000)); // two polls but not yet 250 ms idle
    for (int i=0; i<quarter; ++i) CHECK(!poll(r, 4, 2000));
    CHECK(poll(r, 6, 2000) == 4 * burst);

    // Here the 1024-frame per-call bound makes a ticket expire before the
    // whole allowance can be used. No more pulls until a fresh poll arrives.
    Recovery slow;
    const auto next = [&](unsigned stamp)
    {
        return slow.request(true, true, 2400, 192000, 2400, 48000, 30000, 0, stamp);
    };
    for (int i=0; i<20; ++i) CHECK(next(2) == 0);
    for (int i=0; i<5; ++i)
    {
        CHECK(next(4) == 1024);
        slow.completed(1024, 1024, 2400);
    }
    for (int i=0; i<20; ++i) CHECK(next(4) == 0);
    CHECK(next(6) == 1024);

    Recovery stuck;
    int total = 0;
    for (unsigned stamp=2; stamp<200; stamp+=2)
        for (int cb=0; cb<quarter; ++cb)
        {
            const int n = poll(stuck, stamp, lag, errors + int(stamp));
            total += n;
            if (n) stuck.completed(n, n, burst + 192);
            CHECK(total <= rate/4);
        }
    CHECK(total == rate/4);
    CHECK(poll(stuck, 200, 100) == 0);
    CHECK(poll(stuck, 202, 2200) == 0);
    CHECK(poll(stuck, 204, 2200) > 0);
}

// Numbered stereo input proves that taking REC on the very next delivery
// cannot splice an old reserve with a new source, even for short reads.
void immediateRecord()
{
    for (int chs : {1, 2})
        for (int n : {1, 31, 95, 96, 191, 192, 384, 1024})
            for (int tail : {0, 1, 2})
            {
                Reserve fifo;
                fifo.reset(192);
                std::array<float, 1024> l{}, r{};
                float* planes[] = { l.data(), r.data() };
                const auto put = [&](int first, int count)
                {
                    for (int i=0; i<count; ++i)
                    {
                        l[i]=float(first+i);
                        r[i]=-l[i];
                    }
                };
                const int initial=fifo.request(96,1024,chs,true);
                put(0, initial);
                CHECK(fifo.process(planes, initial)==96);
                put(initial, n);
                const int retired=fifo.replaceIdlePrefix(planes,n,tail);
                CHECK(retired==n+192+tail-std::min(192,n));
                const int start=initial+n-fifo.held();
                int incoming=initial+n;
                for (int cb=0;cb<16;++cb)
                {
                    const auto wanted=fifo.request(96,1024,chs,true);
                    put(incoming,wanted);
                    incoming += wanted;
                    CHECK(fifo.process(planes,wanted)==96);
                    for(int i=0;i<96;++i)
                    {
                        CHECK(l[i]==float(start+cb*96+i));
                        if(chs==2) CHECK(r[i]==-l[i]);
                    }
                }
            }
}

void monitor()
{
    // Every sample outside n, including a future tail, must stay untouched.
    for (const int held : {0, 1, 2, 192, 193, 194})
    {
        Recovery r;
        const int n = arm(r);
        const int seam = burst + held; // current output + reserve + fractional slew tail
        r.completed(n, n, seam);
        float previous = 1.0f;
        int pos = 0;
        for (int frames : {96, 96, 32, 16, 48, 96, 7, 1, 96})
        {
            std::array<float, 98> l{}, right{}, other{};
            l.fill(1.f); right.fill(-0.5f); other.fill(0.4f);
            float* planes[] {l.data()+1, right.data()+1, other.data()+1};
            r.smoothMonitor(planes, 2, frames, rate, true);
            for (int i=0; i<98; ++i)
            {
                CHECK(other[i] == 0.4f && right[i] == -0.5f*l[i]);
                if (i == 0 || i > frames) { CHECK(l[i] == 1.f); continue; }
                CHECK(l[i] >= 0.f && l[i] <= 1.f);
                CHECK(std::abs(l[i] - previous) <= 1.f/44.f + 1.e-6f);
                if (pos == seam || pos == seam-1) CHECK(l[i] == 0.f);
                if (pos > seam+45) CHECK(l[i] == 1.f);
                previous = l[i];
                ++pos;
            }
        }
    }
    Recovery r;
    std::array<float, burst> mono{};
    float* planes[] {mono.data()};
    mono.fill(1.f);
    r.completed(384, 0, burst + 192);
    r.smoothMonitor(planes, 1, burst, rate, true);
    for (float sample : mono) CHECK(sample == 1.f);
    r.completed(384, 384, burst + 192);
    r.smoothMonitor(planes, 1, burst, rate, true);
    CHECK(mono.back() == 0.f);
    mono.fill(1.f);
    r.smoothMonitor(planes, 1, burst, rate, false);
    CHECK(mono.front() > 0.f && mono.back() == 1.f);
    mono.fill(1.f);
    r.smoothMonitor(planes, 1, burst, rate, false);
    for (float sample : mono) CHECK(sample == 1.f);
}
}

int main()
{
    stallDuringTake();
    cancellation();
    staleAndInvalid();
    deadlines();
    immediateRecord();
    monitor();
    std::puts("APEX_IDLE_MIC_RECOVERY_PASS 16/32/64, 34921 recording callbacks, 230.4ms over-capacity, stale polls, short reads, bounded idle drain, stereo seam");
}

#include "../../My DAW/DAW_Core/Source/DeviceCore/LiteBoostCore.h"
#include "../../My DAW/DAW_Core/Source/UICore/GraphicsQuality.h"
#include <cassert>
#include <cstdio>

using namespace DAW::lite;
struct Hints
{
    int opens = 0, closes = 0, reports = 0, updates = 0;
    int tid = 0;
    long long target = 0;
    bool accept = true;
    bool open(int t, long long ns)
    {
        assert(!tid && t > 0 && ns > 0);
        if (!accept) return false;
        tid = t;
        target = ns;
        ++opens;
        return true;
    }
    void close() { assert(tid); tid = 0; ++closes; }
    bool report(long long ns) { assert(tid && ns > 0); ++reports; return accept; }
    bool update(long long ns) { assert(tid && ns > 0); target = ns; ++updates; return accept; }
};

int main()
{
    SampleGate g;
    assert(!g.take());
    g.arm(); g.arm();
    assert(g.take() && !g.take());
    g.arm(); g.stop();
    assert(!g.take());
    int left=192;
    assert(!finishDelivery(nullptr,192,192));
    assert(!finishDelivery(&left,128,192) && left==64);
    assert(finishDelivery(&left,64,192) && !finishDelivery(&left,64,192));
    left=960;
    assert(!finishDelivery(&left,512,960) && finishDelivery(&left,448,960));
    left=128;
    assert(!finishDelivery(&left,0,128) && !finishDelivery(&left,128,128));
    left=64;
    assert(!finishDelivery(&left,128,192) && left<0);
    left=256;
    assert(!finishDelivery(&left,128,192) && left<0);
    int reports=0;
    for (int ms=0; ms<1000; ms+=4)
    {
        if (ms%16==0) g.arm();
        left=192;
        for (int n : {128,64})
            if (finishDelivery(&left,n,192) && g.take()) ++reports;
    }
    assert(reports==63);
    CycleQueue q;
    Hints h;
    CycleReporter<Hints> r(h);
    assert(!q.push({0, 1, 1, 0}));
    assert(!q.push({1, 0, 1, 0}));
    assert(!q.push({1, 1, -1, 0}));
    for (int n=0; n<4; ++n)
    {
        for (unsigned i=1; i<CycleQueue::capacity; ++i)
            assert(q.push({23, 16000000, 9000000, 0}));
        assert(!q.push({23, 16000000, 8000000, 0}));
        assert(r.drain(q, 80));
    }
    assert(h.reports == 4 * (CycleQueue::capacity - 1) && h.opens == 1 && !h.updates);
    assert(q.push({23, 8000000, 10200000, 85}) && r.drain(q, 87));
    assert(h.updates == 1 && h.target == 8000000);
    assert(q.push({29, 5000000, 4100000, 100}) && r.drain(q, 100));
    assert(h.tid == 29 && h.opens == 2 && h.closes == 1);
    assert(q.push({30, 4000000, 3900000, 102}) && r.drain(q, 400));
    assert(!r.connected() && h.opens == 2 && h.closes == 2);
    h.accept = false;
    assert(q.push({25, 8000000, 6400000, 405}) && !r.drain(q, 406));
    assert(!r.connected());
    h.accept = true;
    assert(q.push({25, 8000000, 6400000, 410}) && r.drain(q, 412));
    h.accept = false;
    assert(q.push({25, 8000000, 6400000, 420}) && !r.drain(q, 420));
    assert(!r.connected() && h.closes == h.opens);
    assert(q.push({25, 8000000, 6400000, 425}));
    q.discard();
    assert(r.drain(q, 425) && !r.connected());
    r.reset();
    using namespace DAW::graphics;
    for (int id=1; id<=autoId; ++id)
    {
        select(id, Quality::Low);
        const int normal = visualHz(60);
        assert(decorationHz(60)==normal && retainPixels(-19, 10, 0, 100));
        boostEnabled.store(true);
        assert(boost() && selectedId()==id && visualHz(60)==normal);
        assert(trimImages() && !retainPixels(-19, 10, 0, 100) && retainPixels(-9, 10, 0, 100));
        assert(retainPixels(-17,10,0,100) && !retainPixels(-18,10,0,100));
        assert(retainPixels(107,1,0,100) && !retainPixels(108,1,0,100));
        assert(decorationHz(60)==10 && decorationHz(5)==5);
        boostEnabled.store(false);
        assert(selectedId()==id && decorationHz(60)==normal);
    }
    std::puts("PASS Boost queue, lifecycle, fallback, cache range, decoration and quality independence");
}

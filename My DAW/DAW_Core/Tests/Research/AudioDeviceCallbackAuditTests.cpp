#include "../../Source/DiagnosticsCore/CallbackAuditCore.h"
#include <cstdio>
#include <cstdlib>
#include <thread>
#include <atomic>
std::uint64_t checks=0;
void check(bool b){++checks;if(!b){std::fprintf(stderr,"CALLBACK failure %llu\n",(unsigned long long)checks);std::abort();}}
int main()
{
    CallbackAuditAccumulator acc;
    CallbackAuditRecord rec;
    rec.periodTicks=1000;rec.durationTicks=500;rec.numSamples=64;
    acc.add(rec);
    rec.intervalTicks=1000;rec.intervalPeriodTicks=1000;
    rec.periodTicks=500;rec.durationTicks=250;rec.numSamples=32;
    acc.add(rec);
    auto s=acc.snapshot(0);
    check(s.callbacks==2&&s.deliveredFrames==96&&s.observedIntervals==1);
    check(s.lateDeliveries==0);
    rec.intervalTicks=700;rec.intervalPeriodTicks=500;rec.periodTicks=1000;
    rec.durationTicks=500;rec.numSamples=64;acc.add(rec);
    s=acc.snapshot(0);check(s.lateDeliveries==1&&s.observedIntervals==2);
    check(s.intervalMaximum==1.4);
    acc.reset();s=acc.snapshot(0);
    check(!s.maxRecordAvailable&&s.callbacks==0&&s.deliveredFrames==0);
    constexpr std::uint64_t count=250000;
    std::atomic<bool> done{false};
    std::thread producer([&]{
        for(std::uint64_t i=1;i<=count;++i)
        {
            CallbackAuditRecord d;
            d.sequence=i;d.startTicks=static_cast<int64_t>(i*11);
            d.durationTicks=static_cast<int64_t>(i);
            d.periodTicks=static_cast<int64_t>(count+1);
            d.intervalTicks=i==1?0:d.periodTicks;
            d.intervalPeriodTicks=d.periodTicks;
            d.numSamples=32;d.streamGeneration=7;
            d.contextTrackCount=unsigned(i%128);d.contextGraphVersion=i*13;
            d.flags=uint8_t(i%8);
            for(size_t j=0;j<d.stageTicks.size();++j)d.stageTicks[j]=int64_t(i*(j+1));
            acc.add(d);
        }
        done.store(true,std::memory_order_release);
    });
    std::uint64_t coherent=0,snapshots=0;
    do
    {
        const auto snap=acc.snapshot(0);++snapshots;
        if(!snap.maxRecordAvailable)continue;
        const auto& d=snap.maxRecord;
        const auto i=d.sequence;
        check(i>0&&i<=count&&d.durationTicks==int64_t(i));
        check(d.startTicks==int64_t(i*11)&&d.contextGraphVersion==i*13);
        check(d.contextTrackCount==i%128&&d.flags==i%8&&d.streamGeneration==7);
        for(size_t j=0;j<d.stageTicks.size();++j)check(d.stageTicks[j]==int64_t(i*(j+1)));
        ++coherent;
    }while(!done.load(std::memory_order_acquire));
    producer.join();
    s=acc.snapshot(0);
    check(s.callbacks==count&&s.deliveredFrames==count*32);
    check(s.observedIntervals==count-1&&s.engineOverruns==0&&s.lateDeliveries==0);
    check(s.maxRecordAvailable&&s.maxRecord.sequence==count);
    std::printf("DEVICE_AUDIT records=%llu snapshots=%llu coherent=%llu checks=%llu failures=0\n",
        (unsigned long long)count,(unsigned long long)snapshots,
        (unsigned long long)coherent,(unsigned long long)checks);
}

#include "../../Source/DiagnosticsCore/StreamingWorkerEvidenceCore.h"
#include <thread>
#include <vector>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <algorithm>

using T=DAW::AudioStreamingLiveTelemetryCore;
using W=apex::streaming::StreamingWorkerEvidenceCore;
static void check(bool b){if(!b)std::abort();}
static void workers(unsigned count){
    T t, unrelated;
    W w;
    const W::Key key{7,123};
    const auto mask=count==64?~W::U{0}:(W::U{1}<<count)-1;
    w.begin(key,mask);
    std::array<W::Result,64> results{};
    std::vector<std::thread> threads;
    {
        T::CallbackScope callback(&t,true);
        for(unsigned i=0;i<count;++i) threads.emplace_back([&,i]{
            T::CallbackScope worker(&t,true);
            T::Event e;e.outcome=T::Outcome::selected;
            for(unsigned n=0;n<10000;++n){
                t.add(e);
                unrelated.add(e);
            }
            e.outcome=T::Outcome::protectedFallback;t.add(e);
            results[i]={key,i,worker.summary()};
        });
        for(auto& thread:threads)thread.join(); // test harness only
        check(callback.summary().events==0);
    }
    check(!w.complete());
    for(unsigned i=count;i>0;--i) check(w.merge(results[i-1]));
    check(w.complete());
    check(w.summary().events==count*10001ull);
    check(w.summary().selectedEvents==count*10000ull);
    check(w.summary().faultEvents==count);
    check(!w.merge(results[0])&&!w.complete());
    w.begin({8,123},mask);check(!w.merge(results[0])&&!w.complete());
    w.begin({7,124},mask);check(!w.merge(results[0])&&!w.complete());
    w.begin(key,mask);
    auto bad=results[0];bad.worker=64;check(!w.merge(bad)&&!w.complete());
    w.begin(key,mask);
    bad=results[0];bad.summary.faultEvents=bad.summary.events+1;
    check(!w.merge(bad)&&!w.complete());
    check(!w.runtimeAuthorized());
    std::printf("workers=%u events=%llu faults=%u PASS\n",count,
        static_cast<unsigned long long>(count*10001ull),count);
}
static double bench(bool enabled){
    using C=std::chrono::steady_clock;
    T t;T::Event event;event.outcome=T::Outcome::selected;
    constexpr unsigned n=1000000;
    const auto start=C::now();
    for(unsigned i=0;i<n;++i){
        T::CallbackScope scope(&t,enabled);
        t.add(event);
        check(scope.summary().events==(enabled?1u:0u));
    }
    const auto finish=C::now();
    check(t.snapshot().calls[static_cast<unsigned>(T::Outcome::selected)]==n);
    return std::chrono::duration<double,std::nano>(finish-start).count()/n;
}
int main(){
    for(unsigned n:{1u,2u,4u,8u,16u,32u,64u})workers(n);
    W w;
    w.begin({1,1},3);
    check(w.merge({{1,1},0,{~W::U{0},0,0}}));
    check(!w.merge({{1,1},1,{1,0,0}})&&!w.complete());
    w.begin({1,1},0);check(!w.complete());
    std::array<double,7> off{},on{};
    for(unsigned i=0;i<off.size();++i){
        if(i%2){on[i]=bench(true);off[i]=bench(false);}
        else{off[i]=bench(false);on[i]=bench(true);}
    }
    std::sort(off.begin(),off.end());std::sort(on.begin(),on.end());
    std::printf("synthetic scope+event median off_ns=%.3f on_ns=%.3f delta_ns=%.3f (not hardware callback cost)\n",
        off[3],on[3],on[3]-off[3]);
    std::puts("Worker evidence research PASS; production dispatch remains disabled");
}

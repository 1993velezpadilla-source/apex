#include "../../Source/AudioEngineCore/AudioStreamingAdaptiveAdmissionCore.h"
#include "../../Source/DiagnosticsCore/AdaptiveAdmissionTelemetry.h"
#include "../../Source/AudioEngineCore/AudioStreamingLiveTelemetryCore.h"
#include <cstdlib>
#include <cstdio>
#include <initializer_list>
using A = apex::streaming::AdaptiveAdmission;
using S = A::State;
void check(bool x) { if (!x) std::abort(); }
int main() {
    A a;
    const A::Observation good{100,1000,false,false,true};
    for (unsigned b : {32u,64u,128u,256u}) {
        a.configure(false,true,b); check(a.observe(good)==S::blocked);
        a.configure(true,false,b); check(a.observe(good)==S::blocked);
        a.configure(true,true,b);
        if(b==32) { check(a.observe(good)==S::blocked); continue; }
        for(unsigned i=0;i<8191;++i) check(a.observe(good)==S::observing);
        check(a.observe(good)==S::candidate);
        check(a.observe({750,1000,false,false,true})==S::cooldown);
        for(unsigned i=0;i<4095;++i) check(a.observe(good)==S::cooldown);
        check(a.observe(good)==S::observing);
        for(unsigned i=0;i<8192;++i) a.observe(good);
        check(a.current()==S::candidate);
        check(a.observe({501,1000,false,false,true})==S::observing);
        for(auto bad : {A::Observation{0,1000,true,false,true}, A::Observation{0,1000,false,true,true}, A::Observation{0,0,false,false,true}, A::Observation{0,1000,false,false,false}}) {
            check(a.observe(bad)==S::cooldown);
            check(a.observe(good)==S::cooldown);
        }
        check(!a.runtimeAuthorized());
    }
    apex::streaming::AdaptiveAdmissionTelemetry bridge;
    bridge.configure(true,true,64,7);
    CallbackAuditRecord r;
    r.numSamples=64; r.streamGeneration=7; r.periodTicks=1000;
    r.durationTicks=100; r.intervalTicks=1100;
    for(unsigned i=0;i<8192;++i) {
        r.sequence=i;
        check(bridge.consume(r,true,false,true,false)==(i==8191?S::candidate:S::observing));
    }
    r.sequence+=2;
    check(bridge.consume(r,true,false,true,false)==S::cooldown);
    bridge.configure(true,true,64,7);
    check(bridge.consume(r,false,false,true,false)==S::cooldown);
    bridge.configure(true,true,64,7);
    check(bridge.consume(r,true,false,false,false)==S::cooldown);
    bridge.configure(true,true,64,8);
    check(bridge.consume(r,true,false,true,false)==S::cooldown);
    check(!bridge.runtimeAuthorized());
    apex::streaming::AdaptiveAdmissionLiveObserver live;
    check(live.observedRecords()==0 && live.current()==S::blocked);
    CallbackAuditRing<16> ring;
    r.streamGeneration=10; r.numSamples=64; r.durationTicks=100; r.periodTicks=1000;
    // The production observer consumes the existing SPSC drain, not the audio thread.
    for(unsigned i=0;i<10000;++i) {
        r.sequence=i;
        check(ring.tryPush(r));
        CallbackAuditRecord drained;
        check(ring.tryPop(drained));
        live.consume(drained);
        check(live.current()==S::blocked);
    }
    check(live.observedRecords()==10000 && live.observedGeneration()==10);
    r.sequence=0; r.streamGeneration=11; r.numSamples=128;
    live.consume(r);
    check(live.observedRecords()==1 && live.observedGeneration()==11);
    r.sequence=2; r.deadlineMiss=1; r.durationTicks=2000;
    live.consume(r);
    check(live.observedRecords()==2 && live.current()==S::blocked);
    check(!live.runtimeAuthorized());
    using E = apex::streaming::NativeAdmissionIntervalEvidence;
    using ES = E::Status;
    E evidence;
    E::Counters counters{};
    auto interval = evidence.sample(11,0,counters);
    check(interval.driver==ES::unknown && interval.streaming==ES::unknown);
    interval=evidence.sample(11,0,counters);
    check(interval.driver==ES::unchanged && interval.streaming==ES::unchanged);
    check(!interval.callbackEvidenceKnown);
    counters[2]=1;
    interval=evidence.sample(11,3,counters);
    check(interval.driver==ES::increased && interval.driverDelta==3);
    check(interval.streaming==ES::increased && !interval.callbackEvidenceKnown);
    interval=evidence.sample(11,-1,counters);
    check(interval.driver==ES::unknown && interval.streaming==ES::unchanged);
    interval=evidence.sample(11,0,counters);
    check(interval.driver==ES::unknown);
    counters[2]=0;
    interval=evidence.sample(11,0,counters);
    check(interval.streaming==ES::unknown);
    interval=evidence.sample(12,0,counters);
    check(interval.driver==ES::unknown && interval.streaming==ES::unknown);
    for(unsigned i=0;i<8192;++i) {
        interval=evidence.sample(12,0,counters);
        check(!interval.callbackEvidenceKnown);
    }
    using T = DAW::AudioStreamingLiveTelemetryCore;
    T t, other;
    T::Event event;
    event.outcome=T::Outcome::selected;
    {
        T::CallbackScope scope(&t,true);
        other.add(event);
        check(scope.summary().events==0);
        t.add(event);
        check(scope.summary().events==1 && scope.summary().selectedEvents==1);
        {
            T::CallbackScope nested(&t,true);
            event.outcome=T::Outcome::protectedFallback;
            t.add(event);
            check(nested.summary().faultEvents==1);
        }
        check(scope.summary().events==1);
        event.outcome=T::Outcome::unavailable;
        t.add(event);
        check(scope.summary().events==2 && scope.summary().faultEvents==1);
        CallbackAuditRecord correlated;
        correlated.streamGeneration=13; correlated.numSamples=64;
        const auto evidenceSummary=scope.summary();
        correlated.setStreamingInlineEvidence(evidenceSummary.events,
            evidenceSummary.faultEvents,evidenceSummary.selectedEvents);
        check(correlated.streamingInlineScope==1);
        live.consume(correlated);
        check(live.inlineScopedRecords()==1 && live.inlineObservedEvents()==2);
        check(live.inlineFaultEvents()==1 && live.current()==S::blocked);
    }
    t.add(event);
    {
        T::CallbackScope disabled(&t,false);
        t.add(event);
        check(disabled.summary().events==0);
    }
    for(unsigned i=0;i<10000;++i) {
        T::CallbackScope scope(&t,true);
        check(scope.summary().events==0);
        t.add(event);
        check(scope.summary().events==1 && scope.summary().faultEvents==1);
    }
    check(!live.runtimeAuthorized());
    CallbackAuditRecord compact;
    check(sizeof(compact)<=144);
    compact.setStreamingInlineEvidence(65535,65535,0);
    check(compact.streamingInlineScope==1 && compact.streamingInlineEvents==65535);
    compact.setStreamingInlineEvidence(65536,0,0);
    check(compact.streamingInlineScope==2 && compact.streamingInlineEvents==0);
    compact.setStreamingInlineEvidence(1,2,0);
    check(compact.streamingInlineScope==2);
    compact.streamGeneration=14;
    live.consume(compact);
    check(live.inlineInvalidRecords()==1 && live.inlineScopedRecords()==0);
    compact.setStreamingInlineEvidence(2,1,1);
    live.consume(compact);
    check(live.inlineScopedRecords()==1 && live.inlineFaultEvents()==1);
    std::puts("Adaptive admission shadow policy PASS");
}

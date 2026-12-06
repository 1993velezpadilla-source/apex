#include "../../Source/AudioEngineCore/AudioStreamingAdaptiveAdmissionCore.h"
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
    std::puts("Adaptive admission shadow policy PASS");
}

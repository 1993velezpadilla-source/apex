#include "../../Source/AudioEngineCore/AudioStreamingRuntimeProtectionCore.h"
#include <array>
#include <cstdio>
#include <cstdlib>
#include <random>
using P=DAW::AudioStreamingRuntimeProtectionCore;
using D=P::Decision;
std::uint64_t checks=0;
void check(bool ok){++checks;if(!ok){std::fprintf(stderr,"RUNTIME_PROTECTION failure %llu\n",(unsigned long long)checks);std::abort();}}
int main()
{
    P p;
    check(p.latched()&&p.observe(0,100,false)==D::latched);
    p.armQuiescent();
    check(p.observe(25,100,false)==D::allow);
    check(p.observe(50,100,false)==D::allow);
    check(p.observe(26,100,false)==D::allow);
    check(p.observe(26,100,false)==D::rollingBudget);
    check(p.observe(0,100,false)==D::latched);
    p.armQuiescent();check(p.observe(51,100,false)==D::hardBudget);
    p.armQuiescent();check(p.observe(0,100,true)==D::recovery);
    p.armQuiescent();check(p.observe(0,0,false)==D::invalidClock);
    p.armQuiescent();check(p.observe(30,100,false)==D::allow);
    for(int i=0;i<8;++i)check(p.observe(0,100,false)==D::allow);
    check(p.observe(30,100,false)==D::allow);
    check(p.observe(30,100,false)==D::allow);
    p.disarmQuiescent();check(p.observe(0,100,false)==D::latched);
    std::mt19937_64 rng(14525);
    constexpr unsigned trials=1000000;
    std::array<bool,8> history{};
    bool latched=true;
    unsigned cursor=0;
    std::array<std::uint64_t,6> decisions{};
    for(unsigned i=0;i<trials;++i)
    {
        if(rng()%19==0){p.armQuiescent();history.fill(false);cursor=0;latched=false;}
        if(rng()%101==0){p.disarmQuiescent();latched=true;}
        const auto budget=std::uint64_t(rng()%4096);
        const auto elapsed=std::uint64_t(rng()%(budget+1));
        const bool recovery=rng()%97==0;
        D expected=D::allow;
        if(latched)expected=D::latched;
        else if(!budget)expected=D::invalidClock;
        else if(recovery)expected=D::recovery;
        else if(elapsed>budget/2)expected=D::hardBudget;
        else
        {
            history[cursor++%8]=elapsed>budget/4;
            unsigned strikes=0;for(bool v:history)strikes+=v;
            if(strikes>=3)expected=D::rollingBudget;
        }
        if(expected!=D::allow)latched=true;
        const auto actual=p.observe(elapsed,budget,recovery);
        check(actual==expected&&p.latched()==latched);
        ++decisions[static_cast<unsigned>(actual)];
    }
    for(auto n:decisions)check(n>0);
    std::printf("STREAM_RUNTIME_PROTECTION trials=%u checks=%llu hard=%llu rolling=%llu recovery=%llu failures=0\n",
        trials,(unsigned long long)checks,(unsigned long long)decisions[1],
        (unsigned long long)decisions[2],(unsigned long long)decisions[3]);
}

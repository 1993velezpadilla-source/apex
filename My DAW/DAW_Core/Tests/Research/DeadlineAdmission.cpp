// Standalone C++17 admission model; not a production scheduler or WCET proof.
#include <array>
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <random>
#include <stdexcept>
namespace {
using U=std::uint64_t;
constexpr unsigned maxJobs=32, lanes=4;
constexpr U horizon=3;
struct Key { U graph,epoch,block; };
struct Task { Key key; U cost,control; bool independent,live,ready,known; };
struct Window { Key current; U budget,elapsed,critical,guard; std::array<U,lanes> available; };
enum class Reason { accepted, invalidWindow, wrongGeneration, wrongBlock, unsafe, unknownCost, noControl, noWorker };
struct Decision { Reason reason=Reason::invalidWindow; unsigned lane=lanes; };
struct Plan { bool valid=false; U controlLeft=0; std::array<U,lanes> workerLeft{}; std::array<Decision,maxJobs> decision{}; };
// All times are integer ns, and costs are supplied by a trusted control-plane model.
// No threads, allocations, locks or clocks inside this function. Fixed maximum work.
Plan admit(const Window& w,const std::array<Task,maxJobs>& jobs,unsigned n) noexcept {
    Plan p;
    if(n>maxJobs||w.budget==0||w.elapsed>w.budget||w.critical>w.budget-w.elapsed||w.guard>w.budget-w.elapsed-w.critical)return p;
    p.valid=true; p.controlLeft=w.budget-w.elapsed-w.critical-w.guard;
    const U workerLimit=w.budget-w.elapsed-w.guard;
    for(unsigned l=0;l<lanes;++l)p.workerLeft[l]=std::min(w.available[l],workerLimit);
    // Earliest target block first, stable input order. Task identity is input slot.
    std::array<unsigned,maxJobs> order{};
    for(unsigned i=0;i<n;++i){unsigned j=i;while(j&&jobs[order[j-1]].key.block>jobs[i].key.block){order[j]=order[j-1];--j;}order[j]=i;}
    for(unsigned k=0;k<n;++k){const auto i=order[k];const auto& t=jobs[i];auto& d=p.decision[i];
        if(t.key.graph!=w.current.graph||t.key.epoch!=w.current.epoch){d.reason=Reason::wrongGeneration;continue;}
        if(t.key.block<=w.current.block||t.key.block-w.current.block>horizon){d.reason=Reason::wrongBlock;continue;}
        if(!t.independent||t.live||!t.ready){d.reason=Reason::unsafe;continue;}
        if(!t.known||t.cost==0||t.control==0){d.reason=Reason::unknownCost;continue;}
        if(t.control>p.controlLeft){d.reason=Reason::noControl;continue;}
        unsigned best=lanes;
        for(unsigned l=0;l<lanes;++l)if(p.workerLeft[l]>=t.cost&&(best==lanes||p.workerLeft[l]>p.workerLeft[best]))best=l;
        if(best==lanes){d.reason=Reason::noWorker;continue;}
        p.controlLeft-=t.control;p.workerLeft[best]-=t.cost;d={Reason::accepted,best};
    }
    return p;
}
U checks=0, accepted=0,rejected=0,windows=0;std::array<U,8> reasons{};
void check(bool b){++checks;if(!b)throw std::runtime_error("check failed");}
// Independent accounting oracle uses addition only after bounding each term.
void verify(const Window& w,const std::array<Task,maxJobs>& jobs,unsigned n,const Plan& p){
    check(p.valid);++windows;U ctrl=0;std::array<U,lanes> used{};
    for(unsigned i=0;i<n;++i){const auto& t=jobs[i];const auto& d=p.decision[i];++reasons[static_cast<unsigned>(d.reason)];
        if(d.reason!=Reason::accepted){++rejected;check(d.lane==lanes);continue;}
        ++accepted;check(d.lane<lanes);check(t.key.graph==w.current.graph&&t.key.epoch==w.current.epoch);
        check(t.key.block>w.current.block&&t.key.block-w.current.block<=horizon);
        check(t.independent&&!t.live&&t.ready&&t.known&&t.cost>0&&t.control>0);
        check(t.control<=w.budget-ctrl);ctrl+=t.control;
        check(t.cost<=w.budget-used[d.lane]);used[d.lane]+=t.cost;
    }
    const U controlCap=w.budget-w.elapsed-w.critical-w.guard;
    check(ctrl<=controlCap);check(p.controlLeft==controlCap-ctrl);
    for(unsigned l=0;l<lanes;++l){const U cap=std::min(w.available[l],w.budget-w.elapsed-w.guard);check(used[l]<=cap);check(p.workerLeft[l]==cap-used[l]);}
    for(unsigned i=n;i<maxJobs;++i)check(p.decision[i].reason==Reason::invalidWindow);
}
Task good(Key k,U cost,U ctrl){return {{k.graph,k.epoch,k.block+1},cost,ctrl,true,false,true,true};}
}
int main(){try{
    std::array<Task,maxJobs> jobs{};Window w{{1,2,3},1000,100,400,100,{800,0,0,0}};
    jobs[0]=good(w.current,800,400);auto p=admit(w,jobs,1);verify(w,jobs,1,p);check(p.decision[0].reason==Reason::accepted&&p.controlLeft==0&&p.workerLeft[0]==0);
    jobs[0]=good(w.current,801,400);p=admit(w,jobs,1);verify(w,jobs,1,p);check(p.decision[0].reason==Reason::noWorker);
    jobs[0]=good(w.current,800,401);p=admit(w,jobs,1);verify(w,jobs,1,p);check(p.decision[0].reason==Reason::noControl);
    jobs[0]=good(w.current,800,400);jobs[0].key.block=6;jobs[1]=good(w.current,800,400);p=admit(w,jobs,2);verify(w,jobs,2,p);check(p.decision[1].reason==Reason::accepted&&p.decision[0].reason==Reason::noControl);
    for(unsigned k=0;k<8;++k){auto bad=w;unsigned n=1;switch(k){case 0:bad.budget=0;break;case 1:bad.elapsed=1001;break;case 2:bad.critical=901;break;case 3:bad.guard=501;break;case 4:bad.critical=std::numeric_limits<U>::max();break;case 5:bad.guard=std::numeric_limits<U>::max();break;case 6:n=maxJobs+1;break;case 7:bad.elapsed=std::numeric_limits<U>::max();break;}p=admit(bad,jobs,n);check(!p.valid);for(auto d:p.decision)check(d.reason==Reason::invalidWindow);}
    auto end=w;end.current.block=std::numeric_limits<U>::max();jobs[0]=good(end.current,1,1);p=admit(end,jobs,1);verify(end,jobs,1,p);check(p.decision[0].reason==Reason::wrongBlock);
    std::mt19937 rng(35135);
    for(unsigned t=0;t<20000;++t){
        constexpr U rates[]{44100,48000,96000};constexpr U frames[]{32,64,128,256};
        Window x{{1+t/31,1+t/17,100+t},frames[t%4]*1000000000ull/rates[(t/4)%3],0,0,0,{}};
        x.elapsed=rng()%(x.budget/5+1);x.critical=x.budget*45/100;x.guard=x.budget/10;
        for(auto& a:x.available)a=(rng()%5==0)?0:rng()%(x.budget+1);
        const unsigned n=1+rng()%maxJobs;
        for(unsigned i=0;i<n;++i){auto& j=jobs[i];j=good(x.current,1+rng()%(x.budget+1),1+rng()%(x.budget/5+1));j.key.block=x.current.block+rng()%5;
            switch(rng()%12){case 0:--j.key.graph;break;case 1:--j.key.epoch;break;case 2:j.live=true;break;case 3:j.independent=false;break;case 4:j.ready=false;break;case 5:j.known=false;break;case 6:j.cost=0;break;case 7:j.control=std::numeric_limits<U>::max();break;default:break;}}
        p=admit(x,jobs,n);verify(x,jobs,n,p);
        const auto repeat=admit(x,jobs,n);check(p.controlLeft==repeat.controlLeft&&p.workerLeft==repeat.workerLeft);
        for(unsigned i=0;i<n;++i){check(p.decision[i].reason==repeat.decision[i].reason&&p.decision[i].lane==repeat.decision[i].lane);}
    }
    std::printf("APEX_DEADLINE_ADMISSION checks=%llu valid_windows=%llu accepted=%llu rejected=%llu invalid_windows=8 failures=0\n",(unsigned long long)checks,(unsigned long long)windows,(unsigned long long)accepted,(unsigned long long)rejected);
    for(unsigned i=0;i<reasons.size();++i)std::printf("reason_%u=%llu\n",i,(unsigned long long)reasons[i]);
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"FAIL: %s\n",e.what());return 1;}}

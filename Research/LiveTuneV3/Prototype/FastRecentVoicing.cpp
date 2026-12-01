#include "CorrectionController.h"
#include <vector>
#include <cstdio>
#include <memory>
namespace {
using namespace apex::v3;
unsigned checks=0,failures=0;
void check(bool v){++checks;if(!v)++failures;}
void run(double sr,double hz){
    auto a=std::make_unique<CorrectionController>(),b=std::make_unique<CorrectionController>(),old=std::make_unique<CorrectionController>();
    check(a->prepare(sr,AcquisitionProfile::ExperimentalRecent10ms));
    check(b->prepare(sr,AcquisitionProfile::ExperimentalRecent10ms));
    check(old->prepare(sr,AcquisitionProfile::ExperimentalRecentVoicing));
    check(a->analysisWindow()==old->analysisWindow());
    check(a->analysisHop()==int(std::round(sr*.010)));
    check(old->analysisHop()==int(std::round(sr*.020)));
    check(a->analysisHop()==b->analysisHop());
    check(a->analysisWindow()==b->analysisWindow());
    const int n=int(sr*.36);
    std::vector<float>x(n);
    std::vector<double>ra(n),rb(n),ro(n),fa(n),fb(n),fo(n);
    for(int i=0;i<n;++i){
        const double t=i/sr,p=6.283185307179586*hz*t;
        x[i]=(t<.14||t>=.22)?float(.30*std::sin(p)+.08*std::sin(2*p+.2)):0.f;
    }
    a->process(x.data(),ra.data(),n,fa.data());
    old->process(x.data(),ro.data(),n,fo.data());
    for(int i=0;i<n;){int k=std::min(127,n-i);b->process(x.data()+i,rb.data()+i,k,fb.data()+i);i+=k;}
    unsigned before=0,after=0;
    for(int i=0;i<n;++i){
        check(std::isfinite(ra[i])&&ra[i]==rb[i]&&fa[i]==fb[i]);
        const double t=i/sr;
        if((t>.08&&t<.13)||t>.30)check(fa[i]>0&&std::abs(1200*std::log2(fa[i]/hz))<5);
        if(t>=.16&&t<.22){before+=fo[i]>0;after+=fa[i]>0;}
    }
    // Diagnostic: different analysis epochs can shift silence release.
    check(after<=unsigned(std::ceil(sr*.020)));
    std::printf("FastRecentVoicing sr=%.0f hz=%.0f old_silence=%u new_silence=%u\n",sr,hz,before,after);
}
}
int main(){
    for(double sr:{44100.,48000.,96000.})for(double hz:{55.,110.,220.,440.,880.})run(sr,hz);
    std::printf("Fast recent voicing: %u checks; %u failures\n",checks,failures);
    return failures!=0;
}

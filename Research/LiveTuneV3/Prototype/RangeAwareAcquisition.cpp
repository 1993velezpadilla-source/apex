#include "CorrectionController.h"
#include <cstdio>
#include <vector>
namespace {
using namespace apex::v3;
constexpr double pi=3.14159265358979323846;
unsigned checks=0, failures=0;
void check(bool ok){++checks;if(!ok)++failures;}
void run(double sr,VocalRange range,double hz,int shape){
    CorrectionController a,b,c;
    check(a.prepare(sr));
    check(b.prepare(sr,AcquisitionProfile::ExperimentalRangeAware));
    check(c.prepare(sr,AcquisitionProfile::ExperimentalRangeAware));
    Controls cfg{};
    cfg.retuneMs=0;cfg.vocalRange=range;
    check(a.setControls(cfg));check(b.setControls(cfg));check(c.setControls(cfg));
    const int n=int(sr*.24);
    std::vector<float>x(n);
    std::vector<double>ra(n),rb(n),rc(n),fa(n),fb(n),fc(n);
    for(int i=0;i<n;++i){
        const double p=2*pi*hz*i/sr;
        x[i]=float(.3*std::sin(p)+(shape?.15*std::sin(2*p+.2)+.07*std::sin(3*p):0.));
    }
    a.process(x.data(),ra.data(),n,fa.data());
    b.process(x.data(),rb.data(),n,fb.data());
    for(int i=0;i<n;){int k=std::min(127,n-i);c.process(x.data()+i,rc.data()+i,k,fc.data()+i);i+=k;}
    int firstA=-1,firstB=-1;
    double maxCents=0;
    for(int i=0;i<n;++i){
        check(std::isfinite(rb[i])&&rb[i]==rc[i]&&fb[i]==fc[i]);
        if(firstA<0&&fa[i]>0)firstA=i;
        if(firstB<0&&fb[i]>0)firstB=i;
        if(i>=int(sr*.1)&&fb[i]>0)maxCents=std::max(maxCents,std::abs(1200*std::log2(fb[i]/hz)));
    }
    check(firstA==a.analysisWindow()-1);
    check(firstB==b.analysisWindow()-1);
    check(firstB<firstA);
    check(fa.back()>0&&fb.back()>0);
    check(maxCents<4);
    check(std::abs(1200*std::log2(rb.back()/ra.back()))<4);
    std::printf("AcquisitionAB sr=%.0f range=%u hz=%.3f shape=%d standard_ms=%.6f short_ms=%.6f max_cents=%.9g\n",sr,unsigned(range),hz,shape,1000.*(firstA+1)/sr,1000.*(firstB+1)/sr,maxCents);
}
void rangeChange(double sr){
    CorrectionController c;
    check(c.prepare(sr,AcquisitionProfile::ExperimentalRangeAware));
    Controls cfg{};cfg.vocalRange=VocalRange::Soprano;cfg.retuneMs=0;
    check(c.setControls(cfg));
    int n=int(sr*.025);
    std::vector<float>x(n);
    std::vector<double>r(n),f(n);
    for(int i=0;i<n;++i)x[i]=float(.3*std::sin(2*pi*440*i/sr));
    c.process(x.data(),r.data(),n,f.data());check(f.back()>0);
    cfg.vocalRange=VocalRange::Full;check(c.setControls(cfg));
    float v=.1f;double ratio=0,hz=1;
    c.process(&v,&ratio,1,&hz);
    check(hz==0);check(c.targetNote()==-1);
    // The wider window must wait for sufficient genuine samples.
    check(c.analysisWindow()>n+1);
    for(int i=n+1;i<c.analysisWindow();++i){
        v=float(.3*std::sin(2*pi*440*i/sr));
        c.process(&v,&ratio,1,&hz);
        if(i<c.analysisWindow()-1)check(hz==0);
    }
    check(hz>0);
}
}
int main(){
    for(double sr:{44100.,48000.,96000.}){
        for(auto range:{VocalRange::Full,VocalRange::BaritoneBass,VocalRange::AltoTenor,VocalRange::Soprano}){
            const double hz=range==VocalRange::BaritoneBass?110.:range==VocalRange::Soprano?440.:220.;
            for(double f:{hz,hz*std::exp2(20./1200)})for(int shape=0;shape<2;++shape)run(sr,range,f,shape);
        }
        rangeChange(sr);
    }
    std::printf("Range-aware acquisition: %u checks; %u failures\n",checks,failures);
    return failures!=0;
}

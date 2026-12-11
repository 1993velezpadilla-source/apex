#include "CorrectionController.h"
#include <vector>
int main(){
    using apex::v3::CorrectionController;
    unsigned checks=0, failures=0;
    auto check=[&](bool ok){++checks;if(!ok)++failures;};
    constexpr double pi=3.14159265358979323846;
    double worst=0;
    for(double sr:{44100.,48000.}){
        for(double humanize:{0.,1.}){
            const int n=int(sr*0.5);
            const int active=int(sr*0.32);
            const double hz=440*std::exp2(20./1200);
            std::vector<float>x(n);
            std::vector<double>a(n),b(n);
            for(int i=0;i<active;++i) x[i]=float(0.5*std::sin(2*pi*hz*i/sr));
            CorrectionController c,d;
            check(c.setControls({440,20,humanize,0,0xfff}));
            check(d.setControls({440,20,humanize,0,0xfff}));
            check(c.prepare(sr));check(d.prepare(sr));
            c.process(x.data(),a.data(),n);
            const int blocks[]={1,17,64,127,256,511,1024};
            for(int i=0,j=0;i<n;++j){
                const int k=std::min(blocks[j%7],n-i);
                d.process(x.data()+i,b.data()+i,k);i+=k;
            }
            for(int i=0;i<n;++i){
                check(a[i]==b[i]);
                check(std::isfinite(a[i])&&a[i]>=0.5&&a[i]<=2);
                if(i>0)worst=std::max(worst,std::abs(1200*std::log2(a[i]/a[i-1])));
            }
            check(a[0]==1);
            check(a[c.analysisWindow()-2]==1);
            check(std::abs(1200*std::log2(a[active-1])+20)<2);
            check(c.targetNote()==-1&&d.targetNote()==-1);
            check(a.back()>a[active-1]);
            check(!c.prepare(0));
            check(!c.setControls({0,20,0,0,0xfff}));
        }
    }
    check(worst<1);
    std::printf("%u checks; %u failures; max adjacent ratio step %.6f cents\n",checks,failures,worst);
    return failures!=0;
}

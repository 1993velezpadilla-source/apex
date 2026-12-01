#include "PitchShifter.h"
#include <vector>

static double measure(const std::vector<float>& x,int start,double sr){
    double first=0,last=0;
    int count=0;
    for(int i=start+1;i<int(x.size());++i)if(x[i-1]<=0&&x[i]>0){
        const double at=i-1-double(x[i-1])/(double(x[i])-x[i-1]);
        if(!count)first=at;
        last=at;++count;
    }
    return count>1?sr*(count-1)/(last-first):0;
}
int main(){
    constexpr double pi=3.14159265358979323846;
    unsigned checks=0,failures=0;
    double worst=0,maxStep=0,maxEngineCents=0;
    auto check=[&](bool pass){++checks;if(!pass)++failures;};
    for(double sr:{44100.,48000.}){
        int n=int(sr*0.55);
        for(double hz:{55.,220.,440.})for(double r:{0.88,1.,1.12}){
            apex::v3::PitchShifter sh;
            check(sh.prepare(sr));
            std::vector<float>x(n),y(n);
            for(int i=0;i<n;++i){
                x[i]=float(0.5*std::sin(2*pi*hz*i/sr));
                y[i]=sh.processSample(x[i],r,hz);
                check(std::isfinite(y[i]));
                if(r==1)check(y[i]==(i>=sh.nominalDelaySamples()?x[i-sh.nominalDelaySamples()]:0.f));
                if(i>int(sr*0.15))maxStep=std::max(maxStep,std::abs(double(y[i])-y[i-1]));
            }
            const double measured=measure(y,int(sr*0.15),sr);
            const double cents=measured>0?std::abs(1200*std::log2(measured/(hz*r))):1e9;
            worst=std::max(worst,cents);
            check(cents<1);
            double rms=0;
            for(int i=int(sr*0.15);i<n;++i)rms+=double(y[i])*y[i];
            rms=std::sqrt(rms/(n-int(sr*0.15)));
            check(rms>0.34&&rms<0.37);
        }
        const double hz=440*std::exp2(20./1200);
        std::vector<float>x(n),y(n),z(n),inplace(n);
        for(int i=0;i<n;++i)x[i]=float(0.5*std::sin(2*pi*hz*i/sr));
        inplace=x;
        apex::v3::VocalCorrectionPrototype a,b,c;
        for(auto* p:{&a,&b,&c}){
            check(p->prepare(sr));check(p->setControls({440,20,0,0,0xfff}));
        }
        a.process(x.data(),y.data(),n);
        const int sizes[]={1,17,64,127,256,511,1024};
        for(int i=0,j=0;i<n;++j){
            const int k=std::min(sizes[j%7],n-i);
            b.process(x.data()+i,z.data()+i,k);i+=k;
        }
        c.process(inplace.data(),inplace.data(),n);
        for(int i=0;i<n;++i){
            check(y[i]==z[i]);check(y[i]==inplace[i]);check(std::isfinite(y[i]));
        }
        const double measured=measure(y,int(sr*0.3),sr);
        const double cents=measured>0?std::abs(1200*std::log2(measured/440)):1e9;
        maxEngineCents=std::max(maxEngineCents,cents);
        check(cents<2);
        check(!a.prepare(0));
        check(a.prepare(sr));
        std::fill(x.begin(),x.end(),0);
        a.process(x.data(),y.data(),n);
        for(float v:y)check(v==0.f);
    }
    check(maxStep<0.1);
    std::printf("%u checks; %u failures; fixed ratio worst %.5f cents; integrated worst %.5f cents; steady max sample delta %.6f\n",checks,failures,worst,maxEngineCents,maxStep);
    return failures!=0;
}

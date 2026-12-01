#include "FormantEnvelope.h"
#include <cstdio>
#include <vector>
#include <cstdint>
#include <limits>

namespace {
constexpr double pi=3.14159265358979323846;
struct Metrics { double peak=0, step=0, tail=0, energy=0; };
unsigned checks=0, failures=0;
void check(bool pass){++checks;if(!pass)++failures;}
std::vector<float> fixture(double sr){
    const int n=int(sr*1.8);
    std::vector<float> x(n);
    double phase=0;
    std::uint32_t rng=0x13579bdf;
    for(int i=0;i<n;++i){
        const double t=i/sr;
        double f=233.0, amp=0;
        if(t>=0.10&&t<0.35){f=233; amp=.48;}
        else if(t>=0.35&&t<0.62){f=329.0; amp=.48;}
        else if(t>=0.62&&t<0.85){f=329+160*(t-.62)/.23; amp=.48;}
        else if(t>=0.85&&t<1.07){f=249*std::exp2(0.04*std::sin(2*pi*5*t));amp=.48;}
        else if(t>=1.17&&t<1.35){f=113; amp=.48;}
        phase+=2*pi*f/sr;
        rng=1664525u*rng+1013904223u;
        const double noise=2.0*double(rng)/4294967295.0-1;
        const double burst=t>=1.07&&t<1.17?.25*noise:0;
        x[i]=float(amp*(.65*std::sin(phase)+.23*std::sin(2*phase)+.12*std::sin(3*phase))+burst);
    }
    return x;
}
apex::v3::Controls controls(int stage){
    apex::v3::Controls c{};
    c.retuneMs=stage==0?0:stage==1?8:stage==2?100:20;
    c.humanize=stage==2?.7:0;
    c.flexTune=stage==3?.5:0;
    c.root=stage==1?2:0;
    c.mask=stage==1?0xab5:0xfff;
    return c;
}
template<class Engine>
std::vector<float> render(const std::vector<float>& x,double sr,int mode){
    Engine e;
    check(e.prepare(sr));
    auto y=x;
    const int ends[]={int(.35*sr),int(.62*sr),int(1.07*sr),int(x.size())};
    const int blocks[]={1,17,64,127,256,511,1024};
    int start=0;
    for(int stage=0;stage<4;++stage){
        check(e.setControls(controls(stage)));
        for(int pos=start,k=0;pos<ends[stage];++k){
            const int n=mode==0?ends[stage]-pos:std::min(ends[stage]-pos,blocks[k%7]);
            if(mode==2)e.process(y.data()+pos,y.data()+pos,n);
            else e.process(x.data()+pos,y.data()+pos,n);
            pos+=n;
        }
        start=ends[stage];
    }
    return y;
}
template<class Engine>
void scenario(double sr,const char* name,bool guarded){
    const auto x=fixture(sr);
    const auto a=render<Engine>(x,sr,0);
    const auto b=render<Engine>(x,sr,1);
    const auto c=render<Engine>(x,sr,2);
    Metrics m{};
    for(size_t i=0;i<a.size();++i){
        const double v=a[i];
        check(std::isfinite(v));
        check(a[i]==b[i]);
        check(a[i]==c[i]);
        if(guarded)check(std::abs(v)<=0.980001);
        m.peak=std::max(m.peak,std::abs(v));
        if(i)m.step=std::max(m.step,std::abs(v-a[i-1]));
        if(i>size_t(sr*1.65))m.tail=std::max(m.tail,std::abs(v));
        if(i>size_t(sr*.20)&&i<size_t(sr*.30))m.energy+=v*v;
    }
    check(m.energy>1e-6);
    // Diagnostic metrics only: no universal click/chorus threshold.
    std::printf("%s %.0f Hz peak %.9g max_sample_delta %.9g late_tail %.9g voiced_energy %.9g\n",name,sr,m.peak,m.step,m.tail,m.energy);
}
}
int main(){
    for(double sr:{44100.,48000.,96000.}){
        scenario<apex::v3::VocalCorrectionPrototype>(sr,"wet",false);
        scenario<apex::v3::FormantCorrectionPrototype>(sr,"formant_guarded",true);
    }
    std::printf("Transition stress: %u checks; %u failures\n",checks,failures);
    return failures!=0;
}

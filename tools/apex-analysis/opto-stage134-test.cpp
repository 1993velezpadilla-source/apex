#include "ApexOptoLevelerCore.h"
#include <array>
#include <cmath>
#include <complex>
#include <iostream>
#include <iomanip>
#include <cstdlib>
using namespace APEX::Compressor;
using C=std::complex<double>;
constexpr double pi=3.14159265358979323846;
constexpr int n=6;
using Coeff=std::array<double,n>;
int checks=0;
void check(bool v,const char* s){++checks;if(!v){std::cerr<<"FAIL "<<s<<"\n";std::exit(1);}}
double db(double v){return 20*std::log10(std::max(v,1e-15));}
struct Band {
    double b0=0,b2=0,a1=0,a2=0,z1=0,z2=0,ap=0,px=0,py=0;
    void prepare(double fs,double f){
        double w=2*pi*std::min(f,fs*.45)/fs,alpha=std::sin(w)/12.;
        b0=alpha/(1+alpha);b2=-b0;a1=-2*std::cos(w)/(1+alpha);a2=(1-alpha)/(1+alpha);
        double t=std::tan(w*.5);ap=(t-1)/(t+1);
        z1=z2=px=py=0;
    }
    std::array<double,2> process(double x){
        double y=b0*x+z1;z1=-a1*y+z2;z2=b2*x-a2*y;
        double q=ap*y+px-ap*py;px=y;py=q;return {y,q};
    }
};
struct Residual {
    std::array<Band,3> bands;std::array<double,192> delay{};int pos=0,latency=0;
    void prepare(double fs,int lat){latency=lat;pos=0;delay.fill(0);for(int i=0;i<3;++i)bands[i].prepare(fs,std::array<double,3>{300,3000,15000}[i]);}
    Coeff process(double x){
        if(latency){double y=delay[pos];delay[pos]=x;pos=(pos+1)%latency;x=y;}
        x=std::clamp(x,-1.,1.);double cube=x*x*x;Coeff out{};
        for(int i=0;i<3;++i){auto v=bands[i].process(cube);out[i*2]=v[0];out[i*2+1]=v[1];}
        return out;
    }
};
struct Measurement {std::array<C,4> base{},candidate{};std::array<C,n> basis{};double gr=0,peak=0;};
Measurement measure(int fs,int f,double level,double pr,bool color,const Coeff& coeff){
    ApexOptoLevelerCore core;OptoParameters p;p.peakReduction=pr;p.gainDb=14.5;p.colorEnabled=color;
    core.setParameters(p);core.prepare(fs);Residual residual;residual.prepare(fs,core.latencySamples());
    double weight=color?std::max(0.,1-std::abs(pr-50.)/25.):0.;
    Measurement m;const double A=std::pow(10.,level/20.);
    for(int i=0;i<4*fs;++i){
        double t=2*pi*f*i/fs;float x=float(A*std::sin(t)),y=x;
        core.process(&y,nullptr,1);auto v=residual.process(x);double add=0;
        for(int j=0;j<n;++j)add+=coeff[j]*v[j];
        double z=y+weight*add;check(std::isfinite(z),"finite");
        if(weight==0)check(z==y,"disabled candidate exact");
        if(i<3*fs)continue;
        m.peak=std::max(m.peak,std::abs(z));
        for(int h=1;h<=3;++h){C rot=std::polar(2./fs,-h*t);m.base[h]+=double(y)*rot;m.candidate[h]+=z*rot;}
        C rot=std::polar(2./fs,-3*t);for(int j=0;j<n;++j)m.basis[j]+=v[j]*rot;
    }
    m.gr=core.getGainReductionDb();return m;
}
double harmonic(const std::array<C,4>& a,int h){return db(std::abs(a[h])/std::abs(a[1]));}
Coeff solve(std::array<std::array<double,n+1>,n> A){
    for(int i=0;i<n;++i){
        int p=i;for(int j=i+1;j<n;++j)if(std::abs(A[j][i])>std::abs(A[p][i]))p=j;
        std::swap(A[i],A[p]);check(std::abs(A[i][i])>1e-10,"non-singular fit");
        double pivot=A[i][i];for(int k=i;k<=n;++k)A[i][k]/=pivot;
        for(int j=0;j<n;++j)if(j!=i){double v=A[j][i];for(int k=i;k<=n;++k)A[j][k]-=v*A[i][k];}
    }
    Coeff c{};for(int i=0;i<n;++i)c[i]=A[i][n];return c;
}
int main(){
    std::cout<<std::setprecision(10);
    const std::array<int,3> freq{100,1000,5000};
    const std::array<double,3> target{-37.19,-57.21,-67.69};
    std::array<std::array<double,n+1>,n> system{};
    for(int i=0;i<3;++i){
        auto m=measure(48000,freq[i],-12,50,true,{});
        // Preserve baseline H3 phase as a hypothesis. Silver phase unavailable.
        C desired=m.base[3]*(std::abs(m.base[1])*std::pow(10.,target[i]/20.)/std::abs(m.base[3]));
        C delta=desired-m.base[3];
        for(int j=0;j<n;++j){system[2*i][j]=m.basis[j].real();system[2*i+1][j]=m.basis[j].imag();}
        system[2*i][n]=delta.real();system[2*i+1][n]=delta.imag();
    }
    auto c=solve(system);
    for(double v:c){check(std::isfinite(v)&&std::abs(v)<10,"bounded coefficient");std::cout<<"COEFF "<<v<<"\n";}
    for(int i=0;i<3;++i){
        auto m=measure(48000,freq[i],-12,50,true,c);
        double old=harmonic(m.base,3),now=harmonic(m.candidate,3),fund=db(std::abs(m.candidate[1])/std::abs(m.base[1]));
        double h2delta=harmonic(m.candidate,2)-harmonic(m.base,2);
        std::cout<<"FIT hz="<<freq[i]<<" target="<<target[i]<<" baseline="<<old<<" candidate="<<now<<" fundDelta="<<fund<<" h2Delta="<<h2delta<<" gr="<<m.gr<<"\n";
        check(std::abs(now-target[i])<.5,"fitted harmonic");check(std::abs(fund)<.25,"fundamental preservation");check(std::abs(h2delta)<.25,"H2 preservation");
    }
    // Engineering checks, not held-out Silver accuracy.
    for(int fs:{44100,48000,96000})for(int f:{160,500,2000,4000}){
        auto m=measure(fs,f,-12,50,true,c);
        double fund=db(std::abs(m.candidate[1])/std::abs(m.base[1]));
        std::cout<<"NEIGHBOR fs="<<fs<<" hz="<<f<<" fundDelta="<<fund<<" peak="<<m.peak<<" h3="<<harmonic(m.candidate,3)<<"\n";
        check(std::abs(fund)<.5&&m.peak<2,"neighbor bounded");
    }
    for(double pr:{0.,25.,75.,100.})measure(48000,1000,-12,pr,true,c);
    measure(48000,1000,-12,50,false,c);
    std::cout<<"PASS "<<checks<<" checks\n";
    return 0;
}

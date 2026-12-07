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
// Band-limit the nonlinear excitation only; the main audio is untouched.
// Four Butterworth sections; this reduces rather than universally eliminates aliasing.
struct Lowpass {
    double b0=0,b1=0,b2=0,a1=0,a2=0,z1=0,z2=0;
    void prepare(double fs,double cutoff,double q){
        const double w=2*pi*cutoff/fs,c=std::cos(w),alpha=std::sin(w)/(2*q),d=1+alpha;
        b0=(1-c)/(2*d);b1=2*b0;b2=b0;a1=-2*c/d;a2=(1-alpha)/d;
        z1=z2=0;
    }
    double process(double x){
        double y=b0*x+z1;z1=b1*x-a1*y+z2;z2=b2*x-a2*y;return y;
    }
};
struct Residual {
    std::array<Band,3> bands;std::array<Lowpass,4> lp;
    std::array<double,192> delay{};int pos=0,latency=0;
    double peak=0,release=0;
    void prepare(double fs,int lat){
        latency=lat;pos=0;delay.fill(0);peak=0;release=std::exp(-1/(.020*fs));
        for(int i=0;i<3;++i)bands[i].prepare(fs,std::array<double,3>{300,3000,15000}[i]);
        for(int i=0;i<4;++i)lp[i].prepare(fs,std::min(6500.,fs*.145),1/(2*std::cos((2*i+1)*pi/16)));
    }
    Coeff process(double x){
        if(latency){double y=delay[pos];delay[pos]=x;pos=(pos+1)%latency;x=y;}
        x=std::clamp(x,-1.,1.);
        peak=std::max(std::abs(x),peak*release);
        // Bound the strong-signal cubic excitation relative to the fitted region.
        const double limit=std::min(1.,.26/std::max(peak,1e-15));
        for(auto& filter:lp)x=filter.process(x);
        x*=limit;double cube=x*x*x;Coeff out{};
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
Coeff fitAndCheck(){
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
    return c;
}

struct Probe {
    double residualRms=0,baseRms=0,peak=0,gr=0;
    std::array<C,4> base{},out{},res{};
};
Probe probe(int fs,double level,double gain,const std::array<int,2>& tones,const std::array<int,4>& bins,const Coeff& calibrated){
    ApexOptoLevelerCore core;OptoParameters p;p.peakReduction=50;p.gainDb=gain;p.colorEnabled=true;
    core.setParameters(p);core.prepare(fs);Residual r;r.prepare(fs,core.latencySamples());
    Probe m;const double A=std::pow(10.,level/20.);int count=0;
    for(int i=0;i<3*fs;++i){
        double phase=2*pi*i/fs;
        float x=float(A*(tones[1]?(std::sin(tones[0]*phase)+std::sin(tones[1]*phase))*.5:std::sin(tones[0]*phase))),y=x;
        core.process(&y,nullptr,1);auto v=r.process(x);double add=0;
        for(int j=0;j<n;++j)add+=calibrated[j]*v[j];
        add*=std::pow(10.,(gain-14.5)/20.);
        double z=y+add;check(std::isfinite(z),"finite stress");
        if(i<2*fs)continue;
        ++count;m.peak=std::max(m.peak,std::abs(z));m.residualRms+=add*add;m.baseRms+=double(y)*y;
        for(int k=0;k<4;++k){C rot=std::polar(2./fs,-bins[k]*phase);m.base[k]+=double(y)*rot;m.out[k]+=z*rot;m.res[k]+=add*rot;}
    }
    m.residualRms=std::sqrt(m.residualRms/count);m.baseRms=std::sqrt(m.baseRms/count);m.gr=core.getGainReductionDb();return m;
}
int main(){
    const auto calibrated=fitAndCheck();
    std::cout<<std::setprecision(10);int warnings=0;
    for(int fs:{44100,48000,96000}){
        for(double lev:{-30.,-12.,-6.})for(double gain:{0.,14.5,29.}){
            auto m=probe(fs,lev,gain,{100,0},{100,300,500,700},calibrated);
            double relative=db(m.residualRms/std::max(m.baseRms,1e-15));
            std::cout<<"LEVEL fs="<<fs<<" input="<<lev<<" gain="<<gain<<" residualRelativeDb="<<relative<<" peak="<<m.peak<<" gr="<<m.gr<<"\n";
            if(relative>-20.)++warnings;
        }
        // 7/8 kHz two-tone IM3: 6 and 9 kHz. These are non-aliased
        // products at every test rate. No Silver targets available.
        auto m=probe(fs,-12,14.5,{7000,8000},{7000,8000,6000,9000},calibrated);
        double baseFund=std::max(std::abs(m.base[0]),std::abs(m.base[1]));
        double outFund=std::max(std::abs(m.out[0]),std::abs(m.out[1]));
        std::cout<<"IMD fs="<<fs<<" base6k="<<db(std::abs(m.base[2])/baseFund)<<" new6k="<<db(std::abs(m.out[2])/outFund)<<" base9k="<<db(std::abs(m.base[3])/baseFund)<<" new9k="<<db(std::abs(m.out[3])/outFund)<<"\n";
        // At 15 kHz the cubic third harmonic is 45 kHz; it folds into
        // the audio band at 44.1/48 kHz. At 96 kHz it is not aliased.
        const int folded=fs==44100?900:fs==48000?3000:45000;
        auto alias=probe(fs,-12,14.5,{15000,0},{15000,folded,1000,2000},calibrated);
        double aliasDb=db(std::abs(alias.res[1])/std::max(std::abs(alias.base[0]),1e-15));
        std::cout<<"CUBIC fs="<<fs<<" productHz="<<folded<<" folded="<<(fs!=96000)<<" residualDbc="<<aliasDb<<"\n";
        if(fs!=96000 && aliasDb>-90.)++warnings;
    }
    // Candidate residual follows the nominal linear makeup gain law.
    auto low=probe(48000,-12,0,{100,0},{100,300,500,700},calibrated);
    auto high=probe(48000,-12,29,{100,0},{100,300,500,700},calibrated);
    const double scaleDb=db(high.residualRms/low.residualRms);
    check(std::abs(scaleDb-29.)<1e-7,"scaled residual follows gain");
    std::cout<<"GAIN_SCALE_DB "<<scaleDb<<"\n";
    std::cout<<"GAIN_LAW residualLow="<<low.residualRms<<" residualHigh="<<high.residualRms<<"\n";
    std::cout<<"ENGINEERING_WARNINGS "<<warnings<<" (heuristic flags, no Silver reference)\n";
    check(warnings==0,"no Stage135 heuristic warnings");
    std::cout<<"PASS "<<checks<<" finite/structural checks; NOT a production admission\n";
    return 0;
}

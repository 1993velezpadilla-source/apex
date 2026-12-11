#include "FormantEnvelope.h"
#include <vector>
static constexpr double pi=3.14159265358979323846;
static double magnitude(const std::vector<float>& y,int start,double sr,double hz){
    double a=0,b=0;
    for(int i=start;i<int(y.size());++i){
        const double phase=2*pi*hz*i/sr;
        a+=y[i]*std::cos(phase);b+=y[i]*std::sin(phase);
    }
    return std::hypot(a,b);
}
int main(){
    unsigned checks=0,failures=0;
    auto check=[&](bool ok){++checks;if(!ok)++failures;};
    for(double sr:{44100.,48000.}){
        int n=int(sr*0.8);
        std::vector<float>x(n),raw(n),wet(n);
        // Periodic impulse train through a known stable vocal-resonance proxy.
        // 100 Hz excitation; one resonant peak at 1000 Hz.
        const double pole=std::exp(-pi*100/sr), c=2*pole*std::cos(2*pi*1000/sr);
        double phase=0,s1=0,s2=0;
        for(int i=0;i<n;++i){
            phase+=100/sr;
            double impulse=0;
            if(phase>=1){phase-=1;impulse=0.025;}
            const double y=impulse+c*s1-pole*pole*s2;
            s2=s1;s1=y;x[i]=float(y);
        }
        apex::v3::FormantEnvelope env, identity;
        apex::v3::PitchShifter a,b;
        check(env.prepare(sr));check(identity.prepare(sr));check(a.prepare(sr));check(b.prepare(sr));
        double maxIdentity=0,maxWet=0;
        for(int i=0;i<n;++i){
            raw[i]=a.processSample(x[i],1.25,100);
            wet[i]=env.reconstruct(b.processSample(env.residual(x[i]),1.25,100));
            maxIdentity=std::max(maxIdentity,std::abs(double(identity.reconstruct(identity.residual(x[i])))-x[i]));
            maxWet=std::max(maxWet,std::abs(double(wet[i])));
            check(std::isfinite(wet[i]));
        }
        int start=int(sr*0.4);
        const double rawContrast=20*std::log10((magnitude(raw,start,sr,1000)+1e-12)/(magnitude(raw,start,sr,1250)+1e-12));
        const double wetContrast=20*std::log10((magnitude(wet,start,sr,1000)+1e-12)/(magnitude(wet,start,sr,1250)+1e-12));
        std::printf("sr %.0f: resonance contrast raw %.4f dB, LPC %.4f dB, improvement %.4f dB; identity error %.8f, peak %.5f\n",sr,rawContrast,wetContrast,wetContrast-rawContrast,maxIdentity,maxWet);
        check(maxIdentity<0.001);check(maxWet<8);check(wetContrast>rawContrast+3);
        apex::v3::FormantCorrectionPrototype p,q;
        check(p.prepare(sr));check(q.prepare(sr));
        std::vector<float>u(n),v(n);
        p.process(x.data(),u.data(),n);
        for(int i=0;i<n;){int k=std::min(127,n-i);q.process(x.data()+i,v.data()+i,k);i+=k;}
        for(int i=0;i<n;++i){check(u[i]==v[i]);check(std::isfinite(u[i]));}
        check(p.prepare(sr));std::fill(x.begin(),x.end(),0.f);p.process(x.data(),u.data(),n);
        for(float z:u)check(z==0.f);
    }
    std::printf("%u checks; %u failures\n",checks,failures);
    return failures!=0;
}

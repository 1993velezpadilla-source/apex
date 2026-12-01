#include "FormantEnvelope.h"
#include <cstdio>
#include <vector>
#include <memory>
namespace {
using namespace apex::v3;
constexpr double pi=3.14159265358979323846;
unsigned checks=0,failures=0;
void check(bool ok){++checks;if(!ok)++failures;}
template<class Engine>
void integrated(double sr,TransportProfile transport,VocalRange range,bool guarded){
    auto a=std::make_unique<Engine>(),b=std::make_unique<Engine>();
    check(a->prepare(sr,transport,AcquisitionProfile::ExperimentalOctaveAware));
    check(b->prepare(sr,transport,AcquisitionProfile::ExperimentalOctaveAware));
    auto detector=std::make_unique<CorrectionController>();
    check(detector->prepare(sr,AcquisitionProfile::ExperimentalOctaveAware));
    Controls cfg{};cfg.retuneMs=0;cfg.vocalRange=range;
    check(a->setControls(cfg));check(b->setControls(cfg));check(detector->setControls(cfg));
    const double low=range==VocalRange::BaritoneBass?110.:220.;
    const double detune=std::exp2(20./1200);
    const int n=int(sr*1.2);
    std::vector<float>x(n),y(n),z(n);
    std::vector<double>ratio(n),hz(n);
    double phase=.17;
    for(int i=0;i<n;++i){
        const double t=i/sr;
        const double f=(t<.4||t>=.8?low:2*low)*detune;
        phase+=2*pi*f/sr;
        x[i]=t<1.0?float(.28*std::sin(phase)+.08*std::sin(2*phase+.3)):0.f;
    }
    detector->process(x.data(),ratio.data(),n,hz.data());
    a->process(x.data(),y.data(),n);
    z=x;
    const int sizes[]={1,31,64,127,256,511};
    for(int i=0,k=0;i<n;++k){
        const int count=std::min(n-i,sizes[k%6]);
        b->process(z.data()+i,z.data()+i,count);i+=count;
    }
    double peak=0,tail=0,maxCents=0;
    unsigned correct=0,total=0;
    double projection[3]{},dryProjection[3]{};
    for(int i=0;i<n;++i){
        const double t=i/sr;
        check(std::isfinite(y[i])&&y[i]==z[i]);
        peak=std::max(peak,std::abs(double(y[i])));
        if(t>1.15)tail=std::max(tail,std::abs(double(y[i])));
        const bool stable=(t>=.15&&t<.35)||(t>=.55&&t<.75)||(t>=.90&&t<.99);
        if(stable){
            const double f=(t<.4||t>=.8?low:2*low)*detune;
            const double error=hz[i]>0?std::abs(1200*std::log2(hz[i]/f)):1e9;
            ++total;if(error<10)++correct;
            maxCents=std::max(maxCents,error);
            check(std::abs(1200*std::log2(ratio[i])+20)<10);
        }
    }
    // Independent matched-tone projection over settled audio, not a latency or
    // perceptual artifact measurement. Use a Hann window to reduce leakage.
    for(int s=0;s<3;++s){
        const double start=s==0?.18:s==1?.58:.90;
        const double stop=s==2?.99:start+.15;
        const int begin=int(sr*start),end=int(sr*stop);
        const double target=s==1?2*low:low;
        double ar=0,ai=0,dr=0,di=0;
        for(int i=begin;i<end;++i){
            const double w=.5-.5*std::cos(2*pi*(i-begin)/(end-begin-1));
            const double p=2*pi*target*i/sr,q=p*detune;
            ar+=w*y[i]*std::cos(p);ai+=w*y[i]*std::sin(p);
            dr+=w*y[i]*std::cos(q);di+=w*y[i]*std::sin(q);
        }
        projection[s]=std::hypot(ar,ai);
        dryProjection[s]=std::hypot(dr,di);
        check(projection[s]>1e-6);
    }
    check(total>0&&correct==total);
    check(peak>0&&peak<(guarded?.980001:1.));
    check(tail<1e-4);
    std::printf("IntegratedOctave sr=%.0f range=%u transport=%d guarded=%d accurate=%u total=%u max_cents=%.9g peak=%.9g tail=%.9g target_dry_db=%.5f/%.5f/%.5f\n",
        sr,unsigned(range),transport==TransportProfile::Standard25ms?25:20,int(guarded),correct,total,maxCents,peak,tail,
        20*std::log10(projection[0]/std::max(1e-12,dryProjection[0])),
        20*std::log10(projection[1]/std::max(1e-12,dryProjection[1])),
        20*std::log10(projection[2]/std::max(1e-12,dryProjection[2])));
}
}
int main(){
    for(double sr:{44100.,48000.,96000.})
        for(auto range:{VocalRange::Full,VocalRange::BaritoneBass,VocalRange::AltoTenor,VocalRange::Soprano})
            for(auto transport:{TransportProfile::Standard25ms,TransportProfile::Experimental20ms}){
                integrated<VocalCorrectionPrototype>(sr,transport,range,false);
                integrated<FormantCorrectionPrototype>(sr,transport,range,true);
            }
    std::printf("Integrated octave transitions: %u checks; %u failures\n",checks,failures);
    return failures!=0;
}

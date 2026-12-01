#include "ParametricEQSpectralBlend.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <iomanip>
#include <iostream>
#include <memory>
#include <vector>
using namespace APEX::ParametricEQ;
using Clock = std::chrono::steady_clock;
constexpr double pi = 3.14159265358979323846;
static void require(bool ok, const char* message) {
    if (!ok) { std::cerr << "FAIL: " << message << '\n'; std::exit(1); }
}
template<int N, bool Staged, bool Cached = false, bool Fast = false, bool Gain = false> void run(double rate, int block, int mode) {
    using Core = SpectralDynamicsCoreT<N, Staged, Cached, Fast, Gain>;
    using Blend = SpectralAlignedBlendT<N, Staged, Cached, Fast, Gain>;
    constexpr int latency = Blend::kLatencySamples;
    auto engine = std::make_unique<Blend>();
    engine->prepare(rate);
    std::array<typename Core::Band,kMaxBands> bands{};
    for (int i=0;i<kMaxBands;++i) {
        auto& b=bands[i]; b.enabled=mode!=0; b.dynamic.enabled=mode!=0;
        b.shape=i%3==0?FilterShape::LowShelf:i%3==1?FilterShape::HighShelf:FilterShape::Bell;
        b.frequencyHz=100.0*std::pow(100.0,i/23.0); b.q=0.6;
        b.density=0.35; b.tilt=true; b.dynamic.thresholdDb=-32;
        b.dynamic.rangeDb=i%2?2.0:-2.0; b.dynamic.attackSeconds=0.01; b.dynamic.releaseSeconds=0.12;
        b.autoThreshold=mode>=2; b.adaptiveTiming=mode>=2;
    }
    engine->setActivityBand(mode?12:-1);
    std::vector<float> l(block),r(block);
    std::vector<double> elapsed;
    const int warm=(N*3+block-1)/block;
    const int measured=std::max(128,static_cast<int>(rate*0.35/block));
    elapsed.reserve(measured);
    double peak=0, err=0; long long sample=0;
    const auto signal=[&](long long n,int ch) {
        if(n<0)return 0.0f;
        return static_cast<float>(0.12*std::sin(2*pi*187.5*n/rate)
            +0.08*std::sin(2*pi*(ch?2600:1125)*n/rate)
            +0.04*std::sin(2*pi*6300*n/rate));
    };
    for(int j=0;j<warm+measured;++j) {
        for(int i=0;i<block;++i){l[i]=signal(sample+i,0);r[i]=signal(sample+i,1);}
        if(mode==3 && j%16==0) {
            // Worst-case all-band mask rebuild; not representative of ordinary playback.
            for(int i=0;i<kMaxBands;++i) bands[i].density=(j/16)%2?0.2:0.8;
        }
        float* channels[]{l.data(),r.data()};
        auto start=Clock::now();
        engine->process(channels,2,block,bands,mode!=0 || (j/7)%2==0);
        auto stop=Clock::now();
        if(j>=warm) elapsed.push_back(std::chrono::duration<double,std::micro>(stop-start).count());
        for(int i=0;i<block;++i) {
            require(std::isfinite(l[i])&&std::isfinite(r[i]),"nonfinite output");
            peak=std::max({peak,std::abs(double(l[i])),std::abs(double(r[i]))});
            if(mode==0) err=std::max({err,std::abs(double(l[i])-signal(sample+i-latency,0)),std::abs(double(r[i])-signal(sample+i-latency,1))});
        }
        sample+=block;
    }
    require(Blend::latencySamples()==N+(Staged?N/4:0),"latency contract");
    if(mode==0)require(err<1e-4,"neutral delayed reconstruction");
    require(peak<=64.0,"output safety bound");
    std::sort(elapsed.begin(),elapsed.end());
    double total=0;for(double v:elapsed)total+=v;
    double budget=1e6*block/rate;
    double p95=elapsed[static_cast<size_t>(0.95*(elapsed.size()-1))];
    double max=elapsed.back();
    int misses=0;for(double v:elapsed)misses+=v>budget;
    std::cout<<N<<','<<rate<<','<<block<<','<<mode<<','<<sizeof(Blend)<<','<<measured<<','
        <<total/elapsed.size()<<','<<p95<<','<<max<<','<<budget<<','<<misses<<','<<peak<<','<<err<<','<<Staged<<','<<latency<<','<<Cached<<','<<Fast<<','<<Gain<<'\n';
}
template<int N> void all(){for(double rate:{44100.,48000.,96000.,192000.})for(int block:{64,128,512})for(int mode=0;mode<4;++mode){run<N,false>(rate,block,mode);run<N,true>(rate,block,mode);run<N,true,true>(rate,block,mode);run<N,true,true,true>(rate,block,mode);run<N,true,true,true,true>(rate,block,mode);}}
// Compare the actual native active-band signal, after removing the explicit
// extra hop of latency. Static settings and variable callback sizes.
template<int N, bool CompareCached = false, bool CompareFast = false, bool CompareGain = false> void equivalence(double rate) {
    using A = SpectralDynamicsCoreT<N,CompareCached,CompareFast,CompareGain,false>;
    using B = SpectralDynamicsCoreT<N,true,CompareCached,CompareFast,CompareGain>;
    auto a=std::make_unique<A>(); auto b=std::make_unique<B>();
    a->prepare(rate); b->prepare(rate);
    std::array<typename A::Band,kMaxBands> aa{};
    std::array<typename B::Band,kMaxBands> bb{};
    for(int k=0;k<kMaxBands;++k) {
        auto& x=aa[k]; x.enabled=true; x.dynamic.enabled=true;
        x.frequencyHz=100*std::pow(100.,k/23.); x.q=.7; x.density=.4;
        x.dynamic.thresholdDb=-35; x.dynamic.rangeDb=k%2?3:-3;
        x.autoThreshold=k%2; x.adaptiveTiming=true;
        x.placement=static_cast<ChannelPlacement>(k%5);
        auto& y=bb[k]; y.enabled=x.enabled; y.dynamic=x.dynamic;
        y.frequencyHz=x.frequencyHz; y.q=x.q; y.density=x.density;
        y.autoThreshold=x.autoThreshold; y.adaptiveTiming=x.adaptiveTiming;
        y.placement=x.placement;
    }
    constexpr int count=N*10, extra=CompareCached?0:N/4;
    std::vector<float> l(count),r(count),sl(count),sr(count);
    for(int i=0;i<count;++i){l[i]=.12f*std::sin(i*.137)+.04f*std::cos(i*.03);r[i]=.10f*std::cos(i*.219)+.03f*std::sin(i*.091);}
    sl=l;sr=r;
    for(int i=0,k=0;i<count;++k){
        int n=std::min(count-i,k%3==0?17:k%3==1?128:777);
        if constexpr (CompareCached) {
            // Exercise each cache key, and repeated density-only updates.
            for(int band=0;band<kMaxBands;++band) {
                auto& x=aa[band];auto& y=bb[band];
                x.density=y.density=(k%5)*0.2;
                x.q=y.q=0.7+(k/5%3)*0.3;
                x.tilt=y.tilt=(k/7%2)==0;
                x.frequencyHz=y.frequencyHz=100*std::pow(100.,band/23.)*(1.0+0.02*(k/11%3));
                x.shape=y.shape= k/13%3==0?FilterShape::Bell:k/13%3==1?FilterShape::LowShelf:FilterShape::HighShelf;
            }
        }
        float* x[]={l.data()+i,r.data()+i};float* y[]={sl.data()+i,sr.data()+i};
        a->process(x,2,n,aa);b->process(y,2,n,bb);i+=n;
    }
    double maxError=0;
    for(int i=0;i<count-extra;++i)maxError=std::max({maxError,std::abs(double(l[i])-sl[i+extra]),std::abs(double(r[i])-sr[i+extra])});
    require(maxError<1e-6,"staged active audio equivalence");
    std::cerr<<"EQUIVALENCE fft="<<N<<" rate="<<rate<<" cached="<<CompareCached<<" fast="<<CompareFast<<" gain="<<CompareGain<<" maxError="<<maxError<<'\n';
}
void detectorMathGate() {
    double maxError=0; int cases=0;
    for(double scale:{1.0/1024,1.0/2048,1.0/4096,.002,1.0})
        for(int exponent=-300;exponent<=300;++exponent)
            for(double ratio:{0.0,0.01,0.5,1.0,-1.0}) {
                const double mag=std::pow(10.0,exponent);
                const std::complex<double> x{mag,mag*ratio};
                const double old=20.0*std::log10(std::max(1.0e-10,std::abs(x)*scale));
                const double now=SpectralDetectorMath::levelDb(x,scale,scale*scale);
                require(std::isfinite(now),"finite detector math");
                maxError=std::max(maxError,std::abs(old-now));++cases;
            }
    require(maxError<1e-9,"detector numerical equivalence");
    std::cerr<<"DETECTOR MATH cases="<<cases<<" maxDbError="<<maxError<<'\n';
}
void gainMathGate() {
    SpectralGainTable<true> lut;
    lut.prepare();
    double maxRel=0, maxDb=0;
    for(int i=0;i<=1000000;++i) {
        double db=-24.+48.*i/1000000.;
        double a=std::pow(10.,db/20.),b=lut(db);
        require(std::isfinite(b)&&b>0,"finite positive gain");
        maxRel=std::max(maxRel,std::abs(b/a-1));
        maxDb=std::max(maxDb,std::abs(20*std::log10(b/a)));
    }
    require(maxRel<2e-12&&lut(0.)==1.,"gain table numerical equivalence");
    // Test both sides of every nearest-node boundary.
    for(int i=0;i<256;++i) {
        const double db=-24.+48.*(i+.5)/256.;
        const double lo=std::nextafter(db,-24.), hi=std::nextafter(db,24.);
        require(std::abs(lut(lo)/lut(hi)-1)<4e-12,"gain table node seam");
    }
    std::cerr<<"GAIN MATH cases=1000001 seams=256 maxRel="<<maxRel<<" maxDb="<<maxDb<<'\n';
}
int main(){gainMathGate();detectorMathGate();for(double rate:{44100.,48000.,96000.,192000.}){equivalence<1024>(rate);equivalence<2048>(rate);equivalence<4096>(rate);equivalence<1024,true>(rate);equivalence<2048,true>(rate);equivalence<4096,true>(rate);equivalence<1024,true,true>(rate);equivalence<2048,true,true>(rate);equivalence<4096,true,true>(rate);equivalence<1024,true,true,true>(rate);equivalence<2048,true,true,true>(rate);equivalence<4096,true,true,true>(rate);}std::cout<<std::setprecision(9)<<"fft,rate,block,mode,bytes,blocks,mean_us,p95_us,max_us,budget_us,deadline_misses,peak,neutral_error,staged,latency_samples,cached_masks,fast_detector,fast_gain\n";all<1024>();all<2048>();all<4096>();std::cerr<<"PASS: 720 native cases and 48 active equivalence cases\n";}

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
template<int N> void run(double rate, int block, int mode) {
    using Core = SpectralDynamicsCoreT<N>;
    using Blend = SpectralAlignedBlendT<N>;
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
            if(mode==0) err=std::max({err,std::abs(double(l[i])-signal(sample+i-N,0)),std::abs(double(r[i])-signal(sample+i-N,1))});
        }
        sample+=block;
    }
    require(Blend::latencySamples()==N,"latency contract");
    if(mode==0)require(err<1e-4,"neutral delayed reconstruction");
    require(peak<=64.0,"output safety bound");
    std::sort(elapsed.begin(),elapsed.end());
    double total=0;for(double v:elapsed)total+=v;
    double budget=1e6*block/rate;
    double p95=elapsed[static_cast<size_t>(0.95*(elapsed.size()-1))];
    double max=elapsed.back();
    int misses=0;for(double v:elapsed)misses+=v>budget;
    std::cout<<N<<','<<rate<<','<<block<<','<<mode<<','<<sizeof(Blend)<<','<<measured<<','
        <<total/elapsed.size()<<','<<p95<<','<<max<<','<<budget<<','<<misses<<','<<peak<<','<<err<<'\n';
}
template<int N> void all(){for(double rate:{44100.,48000.,96000.,192000.})for(int block:{64,128,512})for(int mode=0;mode<4;++mode)run<N>(rate,block,mode);}
int main(){std::cout<<std::setprecision(9)<<"fft,rate,block,mode,bytes,blocks,mean_us,p95_us,max_us,budget_us,deadline_misses,peak,neutral_error\n";all<1024>();all<2048>();all<4096>();std::cerr<<"PASS: 144 native cases, finite output and neutral latency/reconstruction gates\n";}

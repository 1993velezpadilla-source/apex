#include "../../Source/EssentialFX/ApexEssentialEngines.h"
#include <cstdlib>
#include <iostream>
#include <limits>
#include <new>
#include <random>
#include <stdexcept>

static bool realtime = false;
void* operator new(std::size_t n) { if(realtime)std::abort();if(auto* p=std::malloc(n?n:1))return p;throw std::bad_alloc(); }
void* operator new[](std::size_t n) { return ::operator new(n); }
void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p,std::size_t) noexcept { std::free(p); }
void operator delete[](void* p,std::size_t) noexcept { std::free(p); }
using namespace APEX::EssentialFX;
static int checks=0;
static void require(bool good,const char* message) { ++checks;if(!good)throw std::runtime_error(message); }
static float tone(int n,double rate,double hz=440) { return .2f*float(std::sin(2*pi*hz*n/rate)); }
static void wideTests(double sr) {
    Widener w;w.prepare(sr);std::mt19937 random(751);std::uniform_real_distribution<float> noise(-.4f,.4f);
    double difference=0;
    for(int n=0;n<20000;++n) {
        float l=noise(random),r=noise(random);const float before=l+r;
        realtime=true;w.tick(l,r,200,120,false);realtime=false;
        require(std::abs(l+r-before)<2e-7f,"widener changed mono sum");difference+=std::abs(l-r);
    }
    require(difference>100,"widener does not produce side energy");
    w.reset();double spread=0;
    for(int n=0;n<20000;++n) {
        float l=tone(n,sr),r=l;const float dry=l;
        w.tick(l,r,0,120,false);require(l==dry&&r==dry,"zero width must be exact dry");
        w.tick(l,r,150,120,false);spread+=std::abs(l-r);
    }
    require(spread>100,"mono source was not widened");
    for(int n=0;n<5000;++n) {float l=.2f,r=-.1f;w.tick(l,r,200,300,true);require(l==r&&std::abs(l-.05f)<1e-7f,"mono check is incorrect");}
    auto bassEnergy=[&](float cutoff) {w.reset();double e=0;for(int n=0;n<int(sr);++n) {float l=tone(n,sr,40),r=l;w.tick(l,r,200,cutoff,false);if(n>int(sr/2))e+=double(l-r)*(l-r);}return e;};
    const double low=bassEnergy(20),protectedBass=bassEnergy(500);
    require(protectedBass<low*.002,"low bypass failed to protect bass");
}
static void modulationTests(double sr) {
    for(bool chorus:{false,true}) {
        Modulation effect;effect.prepare(sr);
        for(int n=0;n<20000;++n) {float l=tone(n,sr),r=l;const float dry=l;realtime=true;effect.tick(l,r,chorus,.7f,80,chorus?16.f:2.f,chorus?100.f:90.f,0);realtime=false;require(l==dry&&r==dry,"zero mix changed audio");}
        effect.reset();double wet=0,stereo=0;float peak=0;
        for(int n=0;n<int(sr*2);++n) {
            float l=n==0?1.f:0,r=l;
            realtime=true;effect.tick(l,r,chorus,.6f,60,chorus?18.f:3.f,chorus?100.f:-90.f,100);realtime=false;
            require(std::isfinite(l)&&std::isfinite(r),"nonfinite modulation output");
            wet+=double(l)*l+double(r)*r;stereo+=std::abs(l-r);peak=std::max(peak,std::max(std::abs(l),std::abs(r)));
            if(n>int(sr))require(std::abs(l)+std::abs(r)<.0001f,"modulation tail did not decay");
        }
        require(wet>.001&&peak<3,"modulation has no delayed impulse or unstable feedback");
        require(stereo>.01,"stereo modulation inactive");
        effect.reset();float l=0,r=0;effect.tick(l,r,chorus,.6f,60,18,60,100);require(l==0&&r==0,"reset retained modulation tail");
    }
    // A static flanger creates the expected comb cancellation: at 2 ms,
    // 250 Hz is a notch and 500 Hz is a peak for a 50/50 mix.
    auto amplitude=[&](double hz) {Modulation m;m.prepare(sr);double e=0;for(int n=0;n<int(sr);++n){float l=tone(n,sr,hz),r=l;m.tick(l,r,false,0,0,2,0,50);if(n>int(sr/2))e+=double(l)*l;}return e;};
    const double notch=amplitude(250),peak=amplitude(500);
    require(notch<peak*.001,"flanger comb response is incorrect");
}
static void colourTests(double sr) {
    // Phase wraps must be seamless even with unequal voice speeds.
    for(int i=0;i<2048;++i) {
        const double t=(i-1024)/1024.;
        require(std::abs(Modulation::waveAt(t)-std::sin(2*pi*t))<1.e-7,"oscillator accuracy");
    }
    for(int v=0;v<3;++v) for(int c=0;c<2;++c) {
        auto read=[&](double t) { return Modulation::tapMs(true,t,v,c,.6f,100,8,100); };
        require(std::abs(read(Modulation::cycle)-read(0.))<.0001f,"voice phase jump");
        require(std::abs(read(.2)-read(1.2))>.01f,"chorus repeated all voices at base rate");
    }
    for(bool chorus:{true,false}) {
        Modulation m;m.prepare(sr);
        double side=0,mid=0;
        for(int i=0;i<int(sr);++i) {
            float a=tone(i,sr,211)+tone(i,sr,643)+tone(i,sr,1603), b=a;
            realtime=true;
            m.tick(a,b,chorus,.45f,60,chorus?17.f:2.f,chorus?95.f:68.f,35);
            realtime=false;
            side+=(a-b)*(a-b);mid+=(a+b)*(a+b);
        }
        require(mid>side && side>.001*mid,"stereo motion or mono centre lost");
        m.reset();
        for(int i=0;i<int(sr*.08);++i) {
            float a=tone(i,sr,441),b=a;
            m.tick(a,b,chorus,.6f,chorus?45.f:0.f,chorus?16.f:2.f,0,100);
            require(a==b,"zero width or static sweep changed mono image");
        }
    }
    for(float fb:{-90.f,90.f}) {
        Modulation m;m.prepare(sr);
        for(int i=0;i<int(sr*2.5);++i) {
            float a=i<int(sr*.5) ? 3*tone(i,sr,220)+tone(i,sr,2345) : 0.f, b=a;
            realtime=true;m.tick(a,b,false,10,100,10,fb,50);realtime=false;
            require(std::abs(a)<2.f && std::abs(b)<2.f,"unstable sweep at maximum feedback");
            if(i>int(sr*2.4))require(std::abs(a)+std::abs(b)<1.e-5f,"regeneration failed to decay");
        }
    }
}
static void clickTests(double sr) {
    for(int length:{1,3,8}) {
        DeClick d;d.prepare(sr);const int N=int(sr*.15),event=int(sr*.04);
        std::vector<float> output(size_t(N),0);double before=0,after=0,cleanError=0;
        for(int n=0;n<N;++n) {
            float l=tone(n,sr),r=tone(n,sr,317);if(n>=event&&n<event+length)l+=.8f;
            float dl=0,dr=0;realtime=true;d.tick(l,r,50,1,100,dl,dr);realtime=false;output[size_t(n)]=l;
            if(n>=d.latency()) {
                const int t=n-d.latency();const float clean=tone(t,sr);
                require(std::abs(dr-tone(t,sr,317))<1e-7f,"dry reference is not sample aligned");
                if(t>=event-2&&t<event+length+2) {before+=double(dl-clean)*(dl-clean);after+=double(l-clean)*(l-clean);}
                else cleanError+=double(l-clean)*(l-clean);
            } else require(l==0&&r==0,"lookahead startup is not silent");
        }
        std::cout<<"click sr="<<sr<<" length="<<length<<" residual="<<after/before<<" count="<<d.count()<<'\n';
        require(after<before*.02,"click repair did not improve impulse error by 17 dB");
        require(cleanError<1e-8,"de-click damaged clean tone");require(d.count()>0,"repair counter did not advance");
        d.reset();require(d.count()==0,"reset did not clear repair counter");
    }
    for(double hz:{80.,1000.,8000.,std::min(17000.,sr*.4)}) {
        DeClick d;d.prepare(sr);double error=0;
        for(int n=0;n<int(sr*.15);++n) {float l=tone(n,sr,hz),r=l,dl=0,dr=0;d.tick(l,r,50,1,100,dl,dr);error+=double(l-dl)*(l-dl);}
        require(error<1e-8,"de-click altered a clean sine");
    }
    DeClick dry;dry.prepare(sr);
    for(int n=0;n<int(sr*.1);++n) {float l=n%173==0?.9f:tone(n,sr),r=l,dl=0,dr=0;dry.tick(l,r,100,1,0,dl,dr);require(l==dl&&r==dr,"repair zero must preserve delayed original");}
    require(dry.count()==0,"zero repair reports removed clicks");
    // A long overload/step cannot be repaired by this short-impulse tool.
    DeClick step;step.prepare(sr);double err=0;
    for(int n=0;n<int(sr*.1);++n) {float l=n>int(sr*.02)&&n<int(sr*.05)?.8f:0,r=l,dl=0,dr=0;step.tick(l,r,50,1,100,dl,dr);err+=std::abs(l-dl);}
    require(err==0,"short-impulse repair damaged a sustained step");
    DeClick noise;noise.prepare(sr);std::mt19937 random(527);std::uniform_real_distribution<float> white(-.15f,.15f);
    double noiseError=0;
    for(int n=0;n<int(sr*.1);++n) {float l=white(random),r=l,dl=0,dr=0;noise.tick(l,r,50,1,100,dl,dr);noiseError+=std::abs(l-dl);}
    require(noiseError==0,"de-click altered continuous broadband noise");
    DeClick percussion;percussion.prepare(sr);double drumError=0;
    for(int n=0;n<int(sr*.1);++n) {
        const int t=n-int(sr*.02);float l=t>=0?.8f*float(std::exp(-t/(sr*.012)))*float(std::cos(2*pi*180*t/sr)):0;
        float r=l,dl=0,dr=0;percussion.tick(l,r,50,1,100,dl,dr);drumError+=std::abs(l-dl);
    }
    require(drumError==0,"de-click damaged a wanted drum onset");
}
int main() {
    try {
        require(finite(std::numeric_limits<float>::quiet_NaN())==0,"NaN guard failed");
        require(finite(std::numeric_limits<float>::infinity())==0,"infinity guard failed");
        Ramp r;r.prepare(48000,0);r.set(1);for(int n=0;n<960;++n)r.next();require(r.value==1,"ramp missed target");
        for(double sr:{44100.,48000.,96000.,192000.}) {wideTests(sr);modulationTests(sr);colourTests(sr);clickTests(sr);}
        std::cout<<"PASS "<<checks<<" behavioral assertions; realtime allocation guard active\n";
    }catch(const std::exception& e){realtime=false;std::cerr<<"FAIL after "<<checks<<": "<<e.what()<<'\n';return 1;}
}

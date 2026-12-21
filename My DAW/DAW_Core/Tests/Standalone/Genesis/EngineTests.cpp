#include "GenesisDsp.h"
#include <cstdint>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <limits>
#include <array>
#include <vector>
#include <random>
#include <chrono>
using namespace APEX::Genesis;
static bool guard=false;
void* operator new(std::size_t n)
{
    if(guard) std::abort();
    if(auto* p=std::malloc(n)) return p;
    throw std::bad_alloc();
}
void* operator new[](std::size_t n) {return ::operator new(n);}
void operator delete(void* p) noexcept {std::free(p);}
void operator delete[](void* p) noexcept {std::free(p);}
void operator delete(void* p,std::size_t) noexcept {std::free(p);}
void operator delete[](void* p,std::size_t) noexcept {std::free(p);}
static int checks=0;
void test(bool ok,const char* what)
{
    ++checks;
    if(!ok){std::fprintf(stderr,"failure %s\n",what);std::exit(1);}
}
using Pair=std::array<float,2>;
int main()
{
    std::mt19937 rng(33);
    std::vector<Pair> data(16384),expected(data.size());
    for(auto& d:data) d={float(int(rng()%65536)-32768)/32768.f,float(int(rng()%65536)-32768)/32768.f};
    guard=true;
    for(int rate:{32000,44100,48000,88200,96000,176400,192000})
    {
        for(int q=0;q<4;++q)
        {
            Engine dsp;
            dsp.prepare(rate);
            const size_t lag=dsp.latency();
            test(lag==48+size_t(std::lround(rate*.002)),"reported latency");
            for(int kind=0;kind<3;++kind)
            {
                Settings s;s.quality=q;
                if(kind==0){s.amount=0;s.limiter=false;}
                else if(kind==1){s.bypass=true;s.output=5.f;s.low=4.f;s.amount=190;}
                dsp.set(s,true);dsp.reset();
                for(size_t i=0;i<data.size();++i)
                {
                    auto y=data[i];dsp.process(y[0],y[1],0,0,false,kind==2);
                    test(y==(i<lag?Pair{}:data[i-lag]),"latency compensated null");
                }
            }
            Settings hot;hot.quality=q;hot.drive=18;hot.low=6;hot.mid=6;hot.high=6;hot.input=18;hot.output=6;hot.amount=200;
            dsp.set(hot,true);
            for(int block:{32,64,128,256,512,1024,2048})
            {
                dsp.reset();
                for(size_t i=0;i<data.size();++i)
                {
                    if(i%block==0)dsp.set(hot);
                    auto y=data[i];dsp.process(y[0],y[1]);
                    test(std::max(std::abs(y[0]),std::abs(y[1]))<=.891251f,"sample ceiling");
                    if(block==32)expected[i]=y;
                    else test(y==expected[i],"block-size invariance");
                }
            }
            dsp.reset();
            for(size_t i=0;i<data.size();++i)
            {
                if(i%73==0)
                {
                    hot.amount=float(rng()%201);
                    hot.quality=int(rng()%4);hot.external=(rng()%2)==0;
                    hot.input=float(int(rng()%37)-18);hot.drive=float(rng()%19);
                    hot.limiter=(rng()%2)==0;hot.bypass=(rng()%2)==0;
                    dsp.set(hot);
                }
                float a=i==7?std::numeric_limits<float>::infinity():data[i][0];
                float b=i==99?std::numeric_limits<float>::quiet_NaN():data[i][1];
                dsp.process(a,b,data[i][1],data[i][0],true);
                test(std::isfinite(a)&&std::isfinite(b),"finite automation");
            }
            dsp.reset();hot.external=true;dsp.set(hot,true);
            for(const auto& sample:data)
            {
                float l=0,r=0;
                dsp.process(l,r,sample[0],sample[1],true);
                test(l==0&&r==0,"aux leak");
            }
        }
    }
    guard=false;
    std::printf("PASS %d checks, 7 rates x 4 modes, 32..2048, zero C++ new calls.\n",checks);
}

#include "ref.h"
#include <InputMeterCore.h>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <limits>
using namespace DAW;
int blocks = 0;
int checks = 0;
void eq(float a,float b){
    ++checks;
    if(std::memcmp(&a,&b,4)){std::printf("difference at block %d %a %a\n",blocks,a,b); std::abort();}
}
template<class T,class U> void compare(T& a,U& b){
    eq(a.getPeakLevelL(),b.getPeakLevelL()); eq(a.getPeakLevelR(),b.getPeakLevelR());
    eq(a.getPeakMaxLevelL(),b.getPeakMaxLevelL()); eq(a.getPeakMaxLevelR(),b.getPeakMaxLevelR());
    eq(a.getRmsLevelL(),b.getRmsLevelL()); eq(a.getRmsLevelR(),b.getRmsLevelR());
    for(int m=0;m<5;++m){
        auto mode=(VuChannelMode)m;eq(a.getVuLevel(mode),b.getVuLevel(mode));eq(a.getVuMaxLevel(mode),b.getVuMaxLevel(mode));
    }
}
int main(){
    std::mt19937 gen(5432);
    InputMeterRef a; InputMeterCore b;
    auto run=[&](const float* l,const float* r,int n){
        ++blocks; auto x=a.processBlockWithPeaks(l,r,n),y=b.processBlockWithPeaks(l,r,n);
        eq(x[0],y[0]);eq(x[1],y[1]);compare(a,b);
    };
    float vals[]={-0.f,0.f,1e-39f,std::numeric_limits<float>::denorm_min(),std::numeric_limits<float>::min(),1e-24f,1e-6f,.99f,-.01f,.33f,1.1f,NAN,INFINITY,-INFINITY};
    int sizes[]={1,15,31,32,33,64,128,192,256,480,511,512,513,544,1025,2048};
    for(bool ftz:{true,false}){
        juce::flush=ftz;
        for(double rate:{0.,44100.,48000.,96000.,8000.,192000.,44100.}){
            if(rate){a.prepare(rate);b.prepare(rate);compare(a,b);}
            for(int trial=0;trial<250;++trial){
                a.reset();b.reset();compare(a,b);
                int n=sizes[gen()%16]; float left[2048]{},right[2048]{};
                run(left,right,n);
                auto pos=gen()%n;
                left[pos]=vals[gen()%14];right[n-1]=vals[gen()%14];
                switch(trial%5){case 0:run(left,nullptr,n);break;case 1:run(nullptr,right,n);break;case 2:run(right,right,n);break;default:run(left,right,n);}
                run(nullptr,nullptr,0);run(left,right,-1);
                run(nullptr,nullptr,n);
                b.resetPeakHold();a.resetPeakHold();compare(a,b);
                run(nullptr,nullptr,192);run(nullptr,nullptr,n);
                b.resetVuMax();a.resetVuMax();compare(a,b);
                run(nullptr,nullptr,192);run(nullptr,nullptr,n);
                run(right,left,n);run(nullptr,nullptr,512);
                if(trial==0) for(int i=0;i<120;++i)run(nullptr,nullptr,1024);
            }
        }
    }
    std::printf("%d blocks %d bitwise checks passed\n",blocks,checks);
}

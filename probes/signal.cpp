#include "G10AnalogEngineCore.h"
#include "G10MiniEqCore.h"
constexpr float v[32]={.5f,0.f,.52f,.56f,.5f,.5f,.5f,.72f,.81f,.78f,1.f,.65f,0,0,0,.22f,1.f,1.f,.77f,.82f,.38f};
#include <chrono>
#include <cstdio>
#include <ctime>
#include <random>
#include <cassert>
#include <cstring>
using namespace APEX::G10;
int main(int argc, char** argv) {
    FILE* f=argc>1?fopen(argv[1],"wb"):nullptr;
    std::mt19937 r(889);
    juce::AudioBuffer<float> buffer(2, 2048);
    float noise[2][2048];
    for (auto& ch : noise) for (float& v : ch) v= (int32_t)r() / 2147483648.f * .18f;
    for (int mode=0; mode<(f?5:3); ++mode) {
        double cpu=0,miniCpu=0;
        int total=0,blocks=0;
        for(double rate : {44100.,48000.,96000.,192000.})
          for (int channels : {1,2})
            for (int factor : {2,4}) {
                if (!f && (channels==1 || factor==4 || rate!=48000.)) continue;
                G10AnalogChainCore chain;
                chain.prepare(rate,2048,channels,factor);
                G10MiniEqCore mini;
                mini.prepare(rate,channels);
                G10MiniEqCore::Targets m;
                chain.setInputTargetDb(-18.f+36.f*v[0]);
                chain.setOutputTargetDb(-18.f+36.f*v[11]);
                for(int j=0;j<10;++j)chain.setBandTargetGainDb(j,-12.f+24.f*v[j+1]);
                m.hpfNorm=v[15]; m.lpfNorm=v[16];
                for(int j=0;j<3;++j){auto &p=m.bell[j];int i=17+j*4;p.enabled=v[i]>.5f;p.freqNorm=v[i+1]; p.gainDb=-12.f+24.f*v[i+2];p.qNorm=v[i+3];p.bypassed=v[29+j]>.5f;}
                const auto start=std::clock();
                for (int i=0; i<(f?81:4000); ++i) {
                    int n = f ? (int[]){1,16,32,64,128,240,256,480,512,1024,2048}[i%11] : 256;
                    for(int c=0; c<channels; ++c) buffer.copyFrom(c,0,noise[mode==1?1:c],n);
                    if (mode==2) {
                        m.hpfNorm=.18f; m.lpfNorm=.8f;
                        for (int b=0; b<3; ++b) {
                            m.bell[b].enabled=true;
                            m.bell[b].gainDb=4.f + b;
                            m.bell[b].freqNorm=.25f+.2f*b;
                            m.bell[b].qNorm=.25f+.2f*b;
                        }
                    }
                    if (mode==3 || (mode==4 && ((i/35)%2==0))) {
                        auto v=[&](){return float(r()%1000)/1000.f;};
                        for(int b=0;b<10;++b) if(i%3 == 0 || int(r()%10)==b) chain.setBandTargetGainDb(b,i%9==0?0.f:24.f*v()-12.f);
                        if (i%11==0) {chain.setInputTargetDb(v()*7.f-4.f); chain.setOutputTargetDb(v()*5.f-3.f);}
                        m.bypass=(i/20)%3==1;chain.setBypassTarget(m.bypass);
                        m.hpfNorm=v(); m.lpfNorm=v();
                        for(auto& b: m.bell) {b.freqNorm=v(); b.qNorm=v(); b.gainDb=24.f*v()-12.f; b.enabled=v()>.3f; b.bypassed=v()<.12f;}
                    }
                    chain.processBlock(buffer,channels,n);
                    const auto startMini=std::clock();
                    mini.processBlock(buffer.getArrayOfWritePointers(),n,m);
                    miniCpu+=1.e6*(std::clock()-startMini)/CLOCKS_PER_SEC;
                    total+=channels*n; ++blocks;
                    if (f) for (int c=0;c<channels;++c) {
                      for(int s=0;s<n;++s) if (!std::isfinite(buffer.getSample(c,s))) return 3;
                      std::fwrite(buffer.getReadPointer(c),sizeof(float),n,f);
                    }
                }
                cpu+=1.e6*(std::clock()-start)/CLOCKS_PER_SEC;
            }
        std::printf("%s mode=%d samples=%d blocks=%d %.3f us/block mini %.3f\n",argv[0],mode,total,blocks,cpu/blocks,miniCpu/blocks);
    }
    if (f) std::fclose(f);
}

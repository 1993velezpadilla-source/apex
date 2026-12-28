#include "EssentialFX/ApexEssentialEngines.h"
#include <cstdio>
#include <random>
int main(int argc,char** argv) {
    using namespace APEX::EssentialFX;
    std::mt19937 rng(45);
    FILE* f=fopen(argv[1],"wb");
    for(double rate:{8000.,44100.,48000.,96000.,192000.}){
        Modulation e;e.prepare(rate);
        for(int t=0;t<100000;++t){
            float l=float(int32_t(rng()))*0x1p-34f,r=float(int32_t(rng()))*0x1p-35f;
            e.tick(l,r,true,t<50000?.6f:.6f+float(t)*.00002f,40.f,16.f,77.f,64.f);
            if(!std::isfinite(l)||!std::isfinite(r))return 1;
            fwrite(&l,4,1,f);fwrite(&r,4,1,f);
        }
    }fclose(f);
}

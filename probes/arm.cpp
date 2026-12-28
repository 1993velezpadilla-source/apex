#include "RestorationCore/RestorationDsp.h"
#include "GenesisCore/GenesisDsp.h"
#include <cstdio>
#include <cstdint>

int main(int argc, char **argv) {
    FILE *dest=argc==2?std::fopen(argv[1],"wb"):stdout;
    if (!dest) return 1;
    std::uint32_t seed=10154191;
    auto sample = [&seed] {
        seed = 1664525u*seed + 1013904223u;
        return (int(seed>>16)-32768)/32768.f;
    };
    using namespace APEX::Restoration;
    for(int rate:{44100,48000,96000,192000}) {
        PeakRepair repair;
        SpectralRepair still(Mode::Noise),room(Mode::Room);
        APEX::Genesis::Engine genesis;
        APEX::Genesis::Settings settings;
        still.prepare(rate);room.prepare(rate);repair.prepare(rate);genesis.prepare(rate);
        for(int i=0;i<24576;++i) {
            if (i==10667) {still.reset();room.reset();repair.reset();genesis.reset();}
            if (i%1091==0) {
                settings.quality=(i/1091)%4;
                settings.external=(i/1091)%3==0;
                settings.amount=float((i/1091*53)%200);
                settings.drive=sample()*5;
                settings.limiter=(i/1091)%5!=2;
                settings.bypass=(i/1091)%7==5;
                genesis.set(settings);
            }
            float x[] {sample(),sample()}, y[14]{};
            int phase=(i/1429)%5;
            if (phase==1) x[0]=x[1];
            if (phase==2) x[1]=0;
            if (phase==3) x[0]=x[1]=0;
            if (phase==4) x[0]=std::clamp(2*x[0],-.45f,.45f);
            float detail=(sample()+1)*.5f;
            still.tick(x,y,y+2,2,detail);
            room.tick(x,y+4,y+6,2,detail);
            repair.tick(x[0],y[8],y[9]);
            y[10]=x[0]; y[11]=x[1];
            genesis.process(y[10],y[11],x[1],x[0],true,i%514==0);
            y[12]=genesis.inputRms(); y[13]=genesis.outputRms();
            for(float v:y) if(!std::isfinite(v)) return 2;
            if (std::fwrite(y,sizeof(float),14,dest)!=14) return 3;
        }
    }
    return std::fclose(dest)!=0;
}

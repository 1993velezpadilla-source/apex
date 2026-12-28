// Run with the same Signalsmith checkout as APEX. Exercise FFT sharing
// across the history boundary. Sign inversion on the right channel keeps
// linked power unchanged while forcing an independent stereo transform.
#include "../../Source/RestorationCore/RestorationDsp.h"
#include <cmath>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <random>

using namespace APEX::Restoration;
static unsigned checked = 0;

static void check(bool ok) {
    if (!ok) {
        std::fprintf(stderr, "restoration history mismatch at %u\n", checked);
        std::exit(1);
    }
    ++checked;
}

int main() {
    std::mt19937 rng(83);
    for (int rate : {32000, 44100, 48000, 96000, 192000}) {
        for (auto mode : {Mode::Noise, Mode::Room}) {
           #if defined(APEX_LITE) && APEX_LITE
            // Alternate contiguous reads with per-frame processing like
            // an automation ramp starting or ending partway through a hop.
            SpectralRepair block(mode), scalar(mode);
            block.prepare(rate); scalar.prepare(rate);
            for(int pass=0;pass<6;++pass) {
                const int channels=pass==3?1:2;
                for(int n:{1,17,127,128,129,448,512,513}) {
                    float x[2][513]{}, expected[2][513]{};
                    auto mix=[](float dry,float wet){return dry+.7f*(wet-dry);};
                    for(int i=0;i<n;++i) {
                        x[0][i]=pass==2?0.f:std::sin(.034f*i);
                        x[1][i]=pass==0?x[0][i]:-.6f*x[0][i];
                        const float in[]={x[0][i],x[1][i]};
                        float dry[2]{},wet[2]{};
                        scalar.tick(in,dry,wet,channels,.5f);
                        for(int c=0;c<channels;++c) expected[c][i]=mix(dry[c],wet[c]);
                    }
                    float* data[]={x[0],x[1]};
                    if(n==17) {
                        for(int i=0;i<n;++i) {
                            const float in[]={x[0][i],x[1][i]};
                            float dry[2]{},wet[2]{};
                            block.tick(in,dry,wet,channels,.5f);
                            for(int c=0;c<channels;++c) x[c][i]=mix(dry[c],wet[c]);
                        }
                    } else block.processSteady(data,n,channels,.5f,mix);
                    for(int c=0;c<channels;++c)
                        check(std::memcmp(x[c],expected[c],n*sizeof(float))==0);
                }
            }
           #endif
            SpectralRepair first(mode), second(mode);
            first.prepare(rate);
            second.prepare(rate);
            for (int i=0; i<32768; ++i) {
                if (i==13177) { first.reset(); second.reset(); }
                auto signal = [&] { return (int(rng()%131071)-65535)/131072.f; };
                float a=signal(), b=signal();
                // Left-only, unrelated stereo, centred, silent, resume.
                // The overlapping synthesis histories can differ even
                // when all 512 samples in the analysis windows agree.
                switch ((i/1091)%5) {
                    case 0: b=0; break;
                    case 2: b=a; break;
                    case 3: a=b=0; break;
                    default: break;
                }
                const float input[] {a,b}, reversed[] {a,-b};
                float dry[2], wet[2], altDry[2], altWet[2];
                const float detail=float(i%997)/996;
                first.tick(input,dry,wet,2,detail);
                second.tick(reversed,altDry,altWet,2,detail);
                check(dry[0]==altDry[0] && dry[1]==-altDry[1]);
                check(std::isfinite(wet[0]) && std::isfinite(wet[1]));
                check(wet[0]==altWet[0] && wet[1]==-altWet[1]);
            }
        }
        PeakRepair repair;
        repair.prepare(rate);
        const int latency=int(std::ceil(rate*.004));
        check(repair.latency()==latency);
        bool repaired=false;
        for (int i=0; i<latency+8; ++i) {
            constexpr float crest[] {0,.15f,.35f,.4f,.4f,.4f,.33f,.1f};
            const float x=i<8?crest[i]:0;
            float dry,wet;
            repair.tick(x,dry,wet);
            check(dry==(i>=latency?crest[i-latency]:0));
            if(i>=latency+3 && i<latency+6) {
                check(wet>=dry && wet<=1.f);
                repaired|=wet>dry;
            } else check(wet==dry);
        }
        check(repaired);
        repair.reset();
        float dry,wet;
        repair.tick(0,dry,wet);
        check(dry==0 && wet==0);
    }
    std::printf("Restoration history and latency PASS (%u checks)\n", checked);
}

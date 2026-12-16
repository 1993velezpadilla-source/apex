#include "../Native/VoiceTools.h"
#include <cassert>
#include <vector>
using namespace apex::v3;
using namespace apex::v3::native;

static std::optional<VocalRange> learn(int rate,double hz,int block){
    RangeCapture capture;
    RangeAnalysis probe(50);
    std::vector<float> x(size_t(block),0.f);
    capture.start();
    for(int i=0;i<rate*5;i+=block){
        const int n=std::min(rate*5-i,block);
        for(int k=0;k<n;k++)x[size_t(k)]=float(.2*std::sin(6.283185307179586*hz*(i+k)/rate));
        capture.push(x.data(),n,rate);
        const auto status=probe.poll(capture);
        assert(status==(i+n==rate*5?RangeAnalysis::Status::complete:RangeAnalysis::Status::active));
    }
    assert(probe.observations()==500);
    return probe.suggestion();
}
int main(){
    assert(vocalStyles[0].retuneMs==55 && vocalStyles[0].humanize==.6f && vocalStyles[0].flex==.4f);
    assert(vocalStyles[1].retuneMs==16 && vocalStyles[1].humanize==.25f && vocalStyles[1].flex==.1f);
    assert(vocalStyles[2].retuneMs==2 && vocalStyles[2].humanize==0 && vocalStyles[2].flex==0);
    assert(learn(44100,150,96)==VocalRange::BaritoneBass);
    assert(learn(48000,360,128)==VocalRange::AltoTenor);
    assert(learn(96000,610,256)==VocalRange::Soprano);
    assert(!learn(48000,0,512));
    RangeCapture c; RangeAnalysis a(50);
    float buf[512]{};
    c.start(); c.push(buf,512,48000);
    c.stop(); c.start();
    assert(a.poll(c)==RangeAnalysis::Status::active && a.observations()==0);
    c.push(buf,512,48000);
    assert(a.poll(c)==RangeAnalysis::Status::active && a.observations()==1);
    c.interrupt();
    assert(a.poll(c)==RangeAnalysis::Status::interrupted);
    c.stop(); c.start(); RangeAnalysis b(50);
    for(int i=0;i<33;i++)c.push(buf,512,48000);
    assert(b.poll(c)==RangeAnalysis::Status::interrupted);
    c.stop(); c.start();
    c.push(buf,512,44100); c.push(buf,512,48000);
    assert(b.poll(c)==RangeAnalysis::Status::interrupted);
}

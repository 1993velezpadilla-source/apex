// Standalone QA. Persistent, exclusive route history; owner reduces in edge order.
#include "PersistentFanoutPool.h"
#include "../../Source/SoundEngineCore/ApexPdcDelayLineCore.h"
#include <cmath>
#include <cstdio>
namespace {
using Line=DAW::SoundEngine::ApexPdcDelayLineCore;
using Mix=DAW::SoundEngine::ApexMixFanoutCore;
constexpr unsigned routes=16,dests=4,maxFrames=256,blocks=1024,capacity=2048;
using PCM=std::array<float,maxFrames>;
struct Stereo{PCM l{},r{};};
struct Route{Line line;Stereo input,output;PCM gain{};int delay=0;};
struct Context{std::array<Route,routes> route{};unsigned frames=0;};
std::uint64_t checks=0,pcm=0,impulse=0;
void check(bool b){++checks;if(!b)throw std::runtime_error("PDC QA failed");}
void compare(float a,float b,std::uint64_t& counter){check(std::isfinite(a)&&std::memcmp(&a,&b,sizeof(float))==0);++counter;}
void init(Context& c){for(auto& r:c.route){r.line.prepare(capacity);r.line.setCrossfadeSamples(221);}}
void render(Context& c,unsigned lane)noexcept{for(unsigned i=lane;i<routes;i+=4){auto& r=c.route[i];r.line.push(r.input.l.data(),r.input.r.data(),int(c.frames));r.line.read(r.output.l.data(),r.output.r.data(),int(c.frames),r.delay);}}
void impulses(){for(int delay:{0,1,73,513,1025}){Line l;l.prepare(capacity);l.setCrossfadeSamples(221);Stereo in{},out{};unsigned pos=0;for(unsigned b=0;b<32;++b){const unsigned n=32u<<(b%4);in={};if(b==0){in.l[0]=1.f;in.r[0]=-1.f;}l.push(in.l.data(),in.r.data(),int(n));l.read(out.l.data(),out.r.data(),int(n),delay);for(unsigned i=0;i<n;++i){compare(out.l[i],pos+i==unsigned(delay)?1.f:0.f,impulse);compare(out.r[i],pos+i==unsigned(delay)?-1.f:0.f,impulse);}pos+=n;}}}
void run(){Context actual{},oracle{};init(actual);init(oracle);DAW::Research::PersistentFanoutPool pool;const auto job=+[](void* p,unsigned lane)noexcept{render(*static_cast<Context*>(p),lane);};unsigned resets=0,transitions=0;std::uint64_t mixed=0;
    for(unsigned b=0;b<blocks;++b){if(b&&b%128==0){init(actual);init(oracle);++resets;}actual.frames=oracle.frames=32u<<(b%4);const auto n=actual.frames;
        for(unsigned i=0;i<routes;++i){auto& a=actual.route[i];auto& o=oracle.route[i];const int d=int((i*73+(b/16)*131)%1026);if(b&&a.delay!=d)++transitions;a.delay=o.delay=d;
            for(unsigned f=0;f<n;++f){a.input.l[f]=float(int((b*7+i*13+f*3)%251)-125)/128.f;a.input.r[f]=float(int((b*3+i*17+f*11)%239)-119)/128.f;a.gain[f]=float(int((b+i+f)%33)-16)/16.f;}o.input=a.input;o.gain=a.gain;
            a.output.l.fill(123.f);a.output.r.fill(-123.f);o.output=a.output;}
        std::uint64_t ticket=0;check(pool.submit(job,&actual,ticket));for(unsigned l=0;l<4;++l)render(oracle,l);check(pool.wait(ticket,std::chrono::seconds(5)));
        std::array<Stereo,dests*2> sumA{},sumO{};
        for(unsigned i=0;i<routes;++i){const auto& a=actual.route[i];const auto& o=oracle.route[i];for(unsigned f=0;f<n;++f){compare(a.output.l[f],o.output.l[f],pcm);compare(a.output.r[f],o.output.r[f],pcm);}for(unsigned f=n;f<maxFrames;++f){check(a.output.l[f]==123.f);check(a.output.r[f]==-123.f);}const unsigned dest=2*((i/2)%dests)+i%2;
            Mix::addStereoWithGain(a.output.l.data(),a.output.r.data(),a.gain.data(),sumA[dest].l.data(),sumA[dest].r.data(),int(n));Mix::addStereoWithGain(o.output.l.data(),o.output.r.data(),o.gain.data(),sumO[dest].l.data(),sumO[dest].r.data(),int(n));}
        for(unsigned d=0;d<sumA.size();++d)for(unsigned f=0;f<n;++f){compare(sumA[d].l[f],sumO[d].l[f],mixed);compare(sumA[d].r[f],sumO[d].r[f],mixed);}
    }check(resets==7);check(transitions==1008);std::printf("APEX_PARALLEL_PDC blocks=%u routes=%u resets=%u transitions=%u pcm=%llu mixed=%llu impulse=%llu checks=%llu failures=0\n",blocks,routes,resets,transitions,(unsigned long long)pcm,(unsigned long long)mixed,(unsigned long long)impulse,(unsigned long long)checks);
}
}
int main(){try{impulses();run();return 0;}catch(const std::exception& e){std::fprintf(stderr,"FAIL %s\n",e.what());return 1;}}

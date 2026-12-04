#include "../../Source/AudioEngineCore/AudioStreamingPrefetchCore.h"
#include <cstdio>
#include <cstdlib>
#include <memory>

using P=DAW::AudioStreamingPrefetchCore;
using Pos=P::Position;
using U=std::uint64_t;
U checks=0,pcm=0,warm=0,cold=0,notReady=0,retry=0;
void check(bool ok){++checks;if(!ok){std::fprintf(stderr,"SEEK failure check=%llu\n",(unsigned long long)checks);std::abort();}}
float sample(Pos p,int ch){return float((U(p)%251+U(ch)*31)%251+1)/256.f;}
struct Fixture
{
    std::unique_ptr<P> p=std::make_unique<P>();
    std::array<float,256> l{},r{};
    Pos fail=-1;
    unsigned reads=0;
    void service()
    {
        int n=0;
        while(p->cache().serviceOne([&](const P::Cache::Key& k,float* a,float* b){
            ++reads;
            if(k.start==fail)return -1;
            for(int i=0;i<k.count;++i){a[i]=sample(k.start+i,0);b[i]=sample(k.start+i,1);}
            return k.count;
        }))check(++n<=4);
    }
    void render(Pos start,int n,bool available=true,bool failed=false)
    {
        l.fill(9.f);r.fill(9.f);
        const auto a=p->render(start,n,l.data(),r.data(),256);
        check(a.valid&&a.missing==(available||failed?0:n)&&a.failed==(failed?n:0)&&a.padded==0);
        for(int i=0;i<n;++i){
            check(l[i]==(available?sample(start+i,0):0.f));
            check(r[i]==(available?sample(start+i,1):0.f));pcm+=2;
        }
        if(n<256)check(l[n]==9.f&&r[n]==9.f);
    }
};
int main()
{
    constexpr int page=P::pageFrames;
    for(int n:{32,64,128,256})for(int iteration=0;iteration<64;++iteration)
    {
        Fixture f;
        const Pos base=(Pos(1)<<33)+Pos(iteration)*16*page;
        check(f.p->prefetch(base));f.service();
        check(f.p->seekReady(base,n));
        f.render(base,n);
        const auto initial=f.reads;
        // Explicit and implicit jumps among verified resident pages. No
        // decoder calls are allowed until after all three warm renders.
        f.render(base+page-13,n);++warm;
        f.render(base+17,n);++warm;
        check(f.p->prepareSeek(base+2*page-11));
        check(f.p->seekReady(base+2*page-11,n));
        f.render(base+2*page-11,n);++warm;
        check(f.reads==initial);
        // Unknown landing: caller must not commit until ready. A held worker
        // leaves the first readiness check false, even with old PCM resident.
        const Pos target=base+8*page+page-7;
        check(f.p->prepareSeek(target));
        check(!f.p->seekReady(target,n));++notReady;
        // Drain obsolete FIFO work, then prime current epoch.
        for(int i=0;i<3;++i){f.service();if(f.p->seekReady(target,n))break;}
        check(f.p->seekReady(target,n));
        f.render(target,n);++cold;
        // Failed page must be retried rather than promoted to the next epoch.
        const Pos broken=base+32*page;
        f.fail=broken;
        check(f.p->prepareSeek(broken));
        for(int i=0;i<3;++i){f.service();f.p->seekReady(broken,n);}
        check(!f.p->seekReady(broken,n));
        f.render(broken,n,false,true);
        f.fail=-1;
        check(f.p->prepareSeek(broken));
        for(int i=0;i<3;++i){f.service();if(f.p->seekReady(broken,n))break;}
        check(f.p->seekReady(broken,n));
        f.render(broken,n);++retry;
    }
    check(warm==768&&cold==256&&notReady==256&&retry==256);
    std::printf("STREAM_SEEK warm=%llu cold=%llu not_ready=%llu retry=%llu pcm=%llu checks=%llu failures=0\n",
      (unsigned long long)warm,(unsigned long long)cold,(unsigned long long)notReady,
      (unsigned long long)retry,(unsigned long long)pcm,(unsigned long long)checks);
}

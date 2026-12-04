#include "../../Source/AudioEngineCore/AudioStreamingPrefetchCore.h"
#include <cstdio>
#include <cstdlib>
#include <memory>

using P=DAW::AudioStreamingPrefetchCore;
using Pos=P::Position;
using U=std::uint64_t;
U checks=0,pcm=0,callbacks=0,missing=0,failed=0,padded=0;
void check(bool ok){++checks;if(!ok){std::fprintf(stderr,"FAIL check=%llu\n",(unsigned long long)checks);std::abort();}}
float sample(Pos p,int ch)noexcept{return float((U(p)%251+U(ch)*31)%251)/128.f-1.f;}
struct Fixture
{
    std::unique_ptr<P> p=std::make_unique<P>();
    std::array<float,256> l{},r{};
    Pos end=std::numeric_limits<Pos>::max(),bad=-1;
    unsigned reads=0;
    void service()
    {
        auto decode=[&](const P::Cache::Key& k,float* a,float* b){
            ++reads;
            if(k.start==bad){a[0]=9.f;b[0]=9.f;return -1;}
            const int n=k.start>=end?0:int(std::min<Pos>(k.count,end-k.start));
            for(int i=0;i<n;++i){a[i]=sample(k.start+i,0);b[i]=sample(k.start+i,1);}
            return n;
        };
        unsigned done=0;
        while(p->cache().serviceOne(decode)){++done;check(done<=4);}
    }
    void prime(Pos at){check(p->prefetch(at));service();check(p->prefetch(at));}
    void render(Pos at,int n,bool miss=false)
    {
        l.fill(9.f);r.fill(9.f);
        const auto result=p->render(at,n,l.data(),r.data(),256);
        check(result.valid);++callbacks;
        int m=0,f=0,z=0;
        for(int i=0;i<n;++i){
            const auto pos=at+i;
            const bool error=pos-pos%P::pageFrames==bad;
            const bool silence=miss||error||pos>=end;
            if(miss)++m;else if(error)++f;else if(pos>=end)++z;
            check(l[i]==(silence?0.f:sample(pos,0)));
            check(r[i]==(silence?0.f:sample(pos,1)));pcm+=2;
        }
        check(result.missing==m&&result.failed==f&&result.padded==z);
        missing+=m;failed+=f;padded+=z;
        if(n<256)check(l[n]==9.f&&r[n]==9.f);
    }
};
int main(){
    constexpr int page=P::pageFrames;
    for(int size:{32,64,128,256}){
        Fixture f;
        f.prime(0);check(f.reads==4);
        for(int i=0;i<512;++i){
            f.render(Pos(i)*size,size);
            f.service();
        }
        // Explicit seek and crossing a page boundary.
        check(f.p->seek());
        f.prime(100*page+page-13);f.render(100*page+page-13,size);
        f.service();
        // Automatic discontinuity: old pages must never be rendered.
        const Pos jump=200*page+3;
        f.render(jump,size,true);
        f.service();f.prime(jump+size);f.render(jump+size,size);
        // Outstanding old requests deliberately remain at FIFO head on seek.
        check(f.p->seek());check(f.p->prefetch(300*page));
        check(f.p->seek());f.render(400*page,size,true);
        f.service();f.prime(400*page+size);f.render(400*page+size,size);
    }
    {
        Fixture f;f.bad=page;f.end=3*page+17;
        f.prime(page-16);f.render(page-16,64);
        check(f.p->seek());f.prime(f.end-9);f.render(f.end-9,32);
        f.service();f.render(f.end+23,32);
    }
    {
        Fixture f;const Pos max=std::numeric_limits<Pos>::max();
        const Pos at=max-32;
        f.prime(at);f.render(at,32);
        f.l.fill(9.f);f.r.fill(9.f);
        check(!f.p->render(max-3,4,f.l.data(),f.r.data(),256).valid);
        check(f.l[0]==9.f&&f.r[0]==9.f);
        check(!f.p->prefetch(max));check(!f.p->prefetch(-1));
        check(f.p->seek());const Pos hi=(Pos(1)<<33)+13;
        f.prime(hi);f.render(hi,256);
    }
    std::printf("STREAM_PREFETCH callbacks=%llu pcm=%llu checks=%llu missing=%llu failed=%llu padded=%llu failures=0\n",
        (unsigned long long)callbacks,(unsigned long long)pcm,(unsigned long long)checks,
        (unsigned long long)missing,(unsigned long long)failed,(unsigned long long)padded);
}

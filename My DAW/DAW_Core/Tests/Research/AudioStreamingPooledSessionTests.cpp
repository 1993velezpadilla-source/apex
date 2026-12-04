#include "../../Source/AudioEngineCore/AudioStreamingPooledSession.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
using S=DAW::AudioStreamingPooledSession;
using M=S::Manager;
using A=M::Admission;
using P=S::Controller;
using C=DAW::AudioStreamingCacheCore;
std::uint64_t checks=0,compared=0;
void check(bool ok){++checks;if(!ok){std::fprintf(stderr,"POOL integration failed at %llu\n",(unsigned long long)checks);std::abort();}}
float sample(std::int64_t pos,int ch){return float((pos%65521)*2+ch-65520)/65536.f;}
int main()
{
    const A::Input large{48000*60,2,true,true,false,true};
    const A::Input small{128,2,true,true,false,true};
    constexpr auto bytes=A::streamPcmBytes;
    static_assert(P::pcmFloats*sizeof(float)==640*1024);
    static_assert(S::totalFloats*sizeof(float)==788480);
    M pool(8*bytes+4096,4096);
    check(!S::create(pool,1,small)&&pool.stats().bytes==0);
    auto a=S::create(pool,1,large);
    check(bool(a)&&pool.stats().bytes==bytes);
    check(!S::create(pool,1,large));
    check(!pool.acquire(1,large));
    auto b=S::create(pool,2,large);
    check(bool(b)&&pool.stats().bytes==2*bytes);
    check(a->decodeLeft()!=b->decodeLeft());
    check(a->decodeRight()-a->decodeLeft()==C::maxFrames);
    check(a->outputLeft()-a->decodeRight()==C::maxFrames);
    check(a->outputRight()-a->outputLeft()==P::maxCallback);
    std::array<std::unique_ptr<S>,6> rest;
    for(unsigned i=0;i<rest.size();++i){rest[i]=S::create(pool,i+3,large);check(bool(rest[i]));}
    check(pool.stats().streams==8&&pool.stats().bytes==8*bytes);
    check(!S::create(pool,99,large));
    for(auto& s:rest)s.reset();
    pool.collectIdle();
    check(pool.stats().streams==2);
    P legacy;
    auto decode=[](C::Key k,float* l,float* r)
    {
        for(int i=0;i<k.count;++i){l[i]=sample(k.start+i,0);r[i]=sample(k.start+i,1);}
        return k.count;
    };
    auto prime=[&](P& p,std::int64_t start,int n)
    {
        check(p.prepareSeek(start));
        for(int i=0;i<16;++i)
        {
            while(p.cache().serviceOne(decode)){}
            if(p.seekReady(start,n))return;
        }
        check(false);
    };
    std::array<float,P::maxCallback> l{},r{};
    std::mt19937_64 rng(1458);
    constexpr unsigned trials=8192;
    for(unsigned i=0;i<trials;++i)
    {
        const auto start=std::int64_t(rng()%2000000);
        const int n=int(rng()%P::maxCallback)+1;
        auto& target=(i%2)?*a:*b;
        auto& p=target.controller();
        prime(p,start,n);prime(legacy,start,n);
        const auto x=p.render(start,n,target.outputLeft(),target.outputRight(),P::maxCallback);
        const auto y=legacy.render(start,n,l.data(),r.data(),P::maxCallback);
        check(x.valid&&y.valid&&!x.missing&&!x.failed&&!x.padded&&!y.missing&&!y.failed&&!y.padded);
        check(std::memcmp(l.data(),target.outputLeft(),n*sizeof(float))==0);
        check(std::memcmp(r.data(),target.outputRight(),n*sizeof(float))==0);
        for(int j=0;j<n;++j)
        {
            check(target.outputLeft()[j]==sample(start+j,0));
            check(target.outputRight()[j]==sample(start+j,1));
            compared+=2;
        }
    }
    auto* old=a->decodeLeft();old[0]=42.f;
    a.reset();
    check(pool.stats().idle==1);
    a=S::create(pool,1,large);
    check(bool(a)&&a->decodeLeft()==old&&a->decodeLeft()[0]==0.f);
    check(!a->controller().seekReady(123,32));
    prime(a->controller(),123,32);
    check(a->controller().render(123,32,a->outputLeft(),a->outputRight(),P::maxCallback).missing==0);
    a.reset();b.reset();pool.collectIdle();
    check(pool.stats().bytes==0&&pool.stats().streams==0);
    std::unique_ptr<S> survivor;
    {M temporary(bytes);survivor=S::create(temporary,10,large);check(bool(survivor));}
    prime(survivor->controller(),500,64);
    check(survivor->controller().render(500,64,survivor->outputLeft(),survivor->outputRight(),P::maxCallback).missing==0);
    survivor.reset();
    bool invalid=false;
    try{P p(nullptr,0);}catch(const std::invalid_argument&){invalid=true;}
    check(invalid);
    std::printf("STREAM_POOL trials=%u pcm=%llu checks=%llu failures=0\n",trials,(unsigned long long)compared,(unsigned long long)checks);
}

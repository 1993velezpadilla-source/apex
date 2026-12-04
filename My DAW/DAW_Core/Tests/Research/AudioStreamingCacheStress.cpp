#include "../../Source/AudioEngineCore/AudioStreamingCacheCore.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <thread>

using Cache=DAW::AudioStreamingCacheCore;
using Status=Cache::Status;
using U=std::uint64_t;
static U checks=0,pcm=0;
void check(bool b){++checks;if(!b){std::fprintf(stderr,"FAIL check=%llu\n",(unsigned long long)checks);std::abort();}}
float sample(std::int64_t start,int i,int ch)noexcept
{return float((U(start)%251+U(i)*7+U(ch)*31)%251)/128.f-1.f;}
int decode(const Cache::Key& k,float* l,float* r)
{
    const int mode=int(k.start%11);
    if(mode==0){l[0]=99.f;r[0]=99.f;return -1;}
    if(mode==1)throw 1;
    const int n=mode==2?k.count/2:k.count;
    for(int i=0;i<n;++i){l[i]=sample(k.start,i,0);r[i]=sample(k.start,i,1);}
    return n;
}
int main()
{
    auto cache=std::make_unique<Cache>();
    std::array<float,Cache::maxFrames> l{},r{};
    check(cache->submit({0,0,32})==0);
    check(cache->submit({1,-1,32})==0);
    check(cache->submit({1,0,0})==0);
    check(cache->submit({1,0,Cache::maxFrames+1})==0);
    check(cache->consume(0,1,l.data(),r.data(),32).status==Status::invalid);
    constexpr unsigned batches=4096;
    std::atomic<bool> stop{false},hold{true};
    std::atomic<unsigned> serviced{0};
    std::thread worker([&]{
        while(!stop.load(std::memory_order_acquire)){
            if(!hold.load(std::memory_order_acquire)&&cache->serviceOne(decode))
                serviced.fetch_add(1,std::memory_order_relaxed);
            else std::this_thread::yield();
        }
    });
    unsigned complete=0,padded=0,failed=0,stale=0;
    for(unsigned b=0;b<batches;++b){
        std::array<Cache::Ticket,4> tickets{};
        std::array<Cache::Key,4> keys{};
        const U epoch=U(b)+1;
        hold.store(true,std::memory_order_release);
        for(unsigned i=0;i<4;++i){
            const int count=b%257==0?Cache::maxFrames:32<<((b+i)%4);
            keys[i]={epoch,std::int64_t((U(1)<<33)+U(b)*4+i),count};
            tickets[i]=cache->submit(keys[i]);check(tickets[i]!=0);
        }
        check(cache->submit({epoch,0,32})==0);
        check(cache->consume(tickets[1],epoch,l.data(),r.data(),Cache::maxFrames).status==Status::invalid);
        l.fill(7.f);r.fill(7.f);
        // Worker may have passed its hold check during the previous batch;
        // pending is therefore only asserted before any first release.
        if(b==0)check(cache->consume(tickets[0],epoch,l.data(),r.data(),Cache::maxFrames).status==Status::pending);
        hold.store(false,std::memory_order_release);
        for(unsigned i=0;i<4;++i){
            const auto& k=keys[i];const U current=(b+i)%13==0?epoch+1:epoch;
            l.fill(7.f);r.fill(7.f);
            Cache::Result result;
            const auto limit=std::chrono::steady_clock::now()+std::chrono::seconds(5);
            do{
                result=cache->consume(tickets[i],current,l.data(),r.data(),Cache::maxFrames);
                if(result.status==Status::pending){check(std::chrono::steady_clock::now()<limit);std::this_thread::yield();}
            }while(result.status==Status::pending);
            if(current!=epoch){
                check(result.status==Status::stale);++stale;
                check(l[0]==7.f&&r[0]==7.f);continue;
            }
            const int mode=int(k.start%11),n=mode<2?0:mode==2?k.count/2:k.count;
            const auto status=mode<2?Status::failed:mode==2?Status::padded:Status::complete;
            check(result.status==status&&result.decodedFrames==n);
            if(mode<2)++failed;else if(mode==2)++padded;else ++complete;
            for(int j=0;j<k.count;++j){
                check(l[j]==(j<n?sample(k.start,j,0):0.f));
                check(r[j]==(j<n?sample(k.start,j,1):0.f));pcm+=2;
            }
            if(k.count<Cache::maxFrames)check(l[k.count]==7.f&&r[k.count]==7.f);
            check(cache->consume(tickets[i],epoch,l.data(),r.data(),Cache::maxFrames).status==Status::invalid);
        }
    }
    stop.store(true,std::memory_order_release);worker.join();
    check(serviced.load()==batches*4);
    check(complete+padded+failed+stale==batches*4);
    std::printf("STREAM_CACHE requests=%u complete=%u padded=%u failed=%u stale=%u checks=%llu pcm=%llu failures=0\n",
        batches*4,complete,padded,failed,stale,(unsigned long long)checks,(unsigned long long)pcm);
}

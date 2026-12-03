// Offline QA only. Owner retains exclusive bank/snapshot ownership from stage
// through commit. Workers receive only numeric private storage, no JUCE views.
#include "PersistentFanoutPool.h"
#include "../../Source/SoundEngineCore/ApexRoutingBufferCore.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <new>
namespace {
using DAW::RoutingSnapshot;using DAW::SoundEngine::ApexRoutingBufferCore;using Mix=DAW::SoundEngine::ApexMixFanoutCore;
constexpr unsigned nodes=8,edges=32,frames=64,capacity=128;
using PCM=std::array<float,frames>;
struct Stereo{PCM l{},r{};};
struct Key{std::uint64_t graph,epoch,block;};
bool same(Key a,Key b)noexcept{return a.graph==b.graph&&a.epoch==b.epoch&&a.block==b.block;}
struct Contribution{unsigned edge=0;Stereo src{};PCM gain{},mute{};};
struct Work{unsigned dest=0;bool side=false;Contribution pcm{};};
struct Job{std::array<Stereo,nodes*2> baseline{},out{};std::array<Work,edges> work{};unsigned count=0;};
// Owner-only lifecycle facade. No raw bank escape. Borrowed views must not
// survive a lifecycle change. IDs are never reused, even at the same address.
class BankOwner final {
    ApexRoutingBufferCore bank_;
    static std::uint64_t issueId(){
        static std::atomic<std::uint64_t> last{0};
        auto n=last.load(std::memory_order_relaxed);
        for(;;){if(n==std::numeric_limits<std::uint64_t>::max())throw std::overflow_error("bank identity exhausted");
            if(last.compare_exchange_weak(n,n+1,std::memory_order_relaxed))return n+1;}
    }
    const std::uint64_t id_=issueId();std::uint64_t revision_=0;
public:
    BankOwner()=default;BankOwner(const BankOwner&)=delete;BankOwner& operator=(const BankOwner&)=delete;
    std::uint64_t id()const noexcept{return id_;}
    std::uint64_t revision()const noexcept{return revision_;}
    bool beginMutation()noexcept{if(revision_==std::numeric_limits<std::uint64_t>::max())return false;++revision_;return true;}
    void prepare(){if(!beginMutation())throw std::overflow_error("revision exhausted");bank_.prepare(capacity,nodes);}
    void sync(const RoutingSnapshot& s){if(!beginMutation())throw std::overflow_error("revision exhausted");bank_.syncFromSnapshot(s,capacity);}
    void release(){if(!beginMutation())throw std::overflow_error("revision exhausted");bank_.releaseResources();}
    auto inspectPreparedCapacity(const RoutingSnapshot& s,int f)const noexcept{return bank_.inspectPreparedCapacity(s,f);}
    auto findBufferPair(const juce::String& id)noexcept{return bank_.findBufferPair(id);}
    auto findDestinationBuffers(const RoutingSnapshot::EdgeSnapshot& e)noexcept{return bank_.findDestinationBuffers(e);}
};
// Exercise object lifetime/address reuse with explicit RAII storage.
class ReusedBank final {
    alignas(BankOwner) unsigned char storage_[sizeof(BankOwner)];
    BankOwner* p_=nullptr;
public:
    ReusedBank(){emplace();}
    ~ReusedBank(){reset();}
    ReusedBank(const ReusedBank&)=delete;ReusedBank& operator=(const ReusedBank&)=delete;
    void reset()noexcept{if(p_){p_->~BankOwner();p_=nullptr;}}
    void emplace(){reset();p_=::new(static_cast<void*>(storage_)) BankOwner();}
    BankOwner* operator->()noexcept{return p_;}
    BankOwner& operator*()noexcept{return *p_;}
};
using Views=std::array<juce::AudioBuffer<float>*,nodes*2>;
bool views(BankOwner& bank,const RoutingSnapshot& snap,Views& out)noexcept{
    if(snap.nodes.size()!=nodes||!bank.inspectPreparedCapacity(snap,frames).ready())return false;
    for(unsigned n=0;n<nodes;++n){auto p=bank.findBufferPair(snap.nodes[n].id);out[2*n]=p.audio;out[2*n+1]=p.sidechain;}
    for(unsigned i=0;i<out.size();++i){if(!out[i]||out[i]->getNumSamples()<int(frames)||out[i]->getNumChannels()<2)return false;for(unsigned j=0;j<i;++j)if(out[i]==out[j])return false;}return true;
}
void read(const juce::AudioBuffer<float>& b,Stereo& p)noexcept{std::copy_n(b.getReadPointer(0),frames,p.l.data());std::copy_n(b.getReadPointer(1),frames,p.r.data());}
bool equal(const Stereo& a,const Stereo& b)noexcept{return std::memcmp(a.l.data(),b.l.data(),sizeof(PCM))==0&&std::memcmp(a.r.data(),b.r.data(),sizeof(PCM))==0;}
void apply(const Contribution& c,Stereo& out)noexcept{Mix::addStereoWithGainAndMute(c.src.l.data(),c.src.r.data(),c.gain.data(),c.mute.data(),out.l.data(),out.r.data(),frames);}
class Bridge{
    Job job_{};Key key_{};std::uint64_t bankId_=0,revision_=0;const RoutingSnapshot* snapshot_=nullptr;bool staged_=false,drained_=false;
public:
    // Ordered contributions already selected and rendered by owner. No PDC or tap selection here.
    bool stage(BankOwner& bank,const RoutingSnapshot& snap,Key k,const std::array<Contribution,edges>& ordered)noexcept{
        if(staged_||k.graph!=snap.version||snap.edges.size()!=edges)return false;
        Views v{};if(!views(bank,snap,v))return false;
        job_.count=0;
        for(unsigned i=0;i<edges;++i){const auto& c=ordered[i];if(c.edge!=i)return false;const auto& e=snap.edges[i];
            if(!e.active||e.bypassed||e.retiring)return false; // conservative whole batch rejection
            const auto n=snap.resolveProcessingNodeIndex(e.destNodeId);if(n>=nodes||!(snap.nodes[n].id==e.destNodeId))return false;
            const bool side=e.type==DAW::ConnectionType::Sidechain;auto p=bank.findDestinationBuffers(e);if((side?p.sidechain:p.audio)!=v[2*n+unsigned(side)])return false;
            job_.work[job_.count++]={unsigned(n),side,c};}
        for(unsigned i=0;i<v.size();++i)read(*v[i],job_.baseline[i]);
        key_=k;bankId_=bank.id();revision_=bank.revision();snapshot_=&snap;drained_=false;staged_=true;return true;
    }
    void markDrained()noexcept{if(staged_)drained_=true;}
    Job& job()noexcept{return job_;}
    static void render(void* ptr,unsigned lane)noexcept{auto& j=*static_cast<Job*>(ptr);for(unsigned d=lane;d<j.out.size();d+=4){j.out[d]=j.baseline[d];for(unsigned i=0;i<j.count;++i){const auto& w=j.work[i];if(2*w.dest+unsigned(w.side)==d)apply(w.pcm,j.out[d]);}}}
    // Call only after pool drains. Current snapshot must remain pinned, bank exclusive.
    // Validate every target and baseline before the first write. No worker touches bank.
    bool commit(BankOwner& bank,const RoutingSnapshot& snap,Key k)noexcept{
        if(!staged_||!drained_)return false;
        staged_=false;if(bank.id()!=bankId_||bank.revision()!=revision_||snapshot_!=&snap||!same(k,key_)||k.graph!=snap.version)return false;
        Views v{};if(!views(bank,snap,v))return false;
        for(unsigned i=0;i<v.size();++i){Stereo p;read(*v[i],p);if(!equal(p,job_.baseline[i]))return false;for(unsigned f=0;f<frames;++f)if(!std::isfinite(job_.out[i].l[f])||!std::isfinite(job_.out[i].r[f]))return false;}
        if(!bank.beginMutation())return false;
        for(unsigned i=0;i<v.size();++i){std::copy_n(job_.out[i].l.data(),frames,v[i]->getWritePointer(0));std::copy_n(job_.out[i].r.data(),frames,v[i]->getWritePointer(1));}return true;
    }
};
std::uint64_t checks=0,pcm=0;void check(bool b){++checks;if(!b)throw std::runtime_error("routing QA failed");}
RoutingSnapshot fixture(unsigned b){RoutingSnapshot s;s.version=1+b/16;for(unsigned n=0;n<nodes;++n){RoutingSnapshot::NodeSnapshot v;v.id=juce::String(std::to_string((n+b)%nodes).c_str());s.nodes.push_back(v);s.processingOrder.push_back(v.id);s.nodeIndexById.emplace(v.id,n);}for(unsigned i=0;i<edges;++i){RoutingSnapshot::EdgeSnapshot e;e.sourceNodeId=s.nodes[i%nodes].id;e.destNodeId=s.nodes[(i*3+1)%nodes].id;e.type=(i/8)%2?DAW::ConnectionType::Sidechain:DAW::ConnectionType::Send;s.edges.push_back(e);}s.buildDestinationIndices();if(b%2==0)for(auto& e:s.edges)e.preparedDestinationIndex=(e.preparedDestinationIndex+1)%nodes;return s;}
void fill(Views& v,const std::array<Stereo,nodes*2>& values){for(unsigned d=0;d<v.size();++d)for(unsigned ch=0;ch<2;++ch)for(unsigned f=0;f<capacity;++f)v[d]->getWritePointer(ch)[f]=f<frames?(ch?values[d].r[f]:values[d].l[f]):123.f;}
void verify(Views& v,const std::array<Stereo,nodes*2>& expected){for(unsigned d=0;d<v.size();++d){Stereo got;read(*v[d],got);for(unsigned f=0;f<frames;++f){check(std::memcmp(&got.l[f],&expected[d].l[f],sizeof(float))==0);check(std::memcmp(&got.r[f],&expected[d].r[f],sizeof(float))==0);pcm+=2;}for(unsigned ch=0;ch<2;++ch)for(unsigned f=frames;f<capacity;++f)check(v[d]->getReadPointer(ch)[f]==123.f);}}
void run(){BankOwner owner;owner.prepare();std::array<Bridge,3> candidates{};DAW::Research::PersistentFanoutPool pool;
    constexpr unsigned rounds=768;constexpr unsigned order[6][3]={{0,1,2},{0,2,1},{1,0,2},{1,2,0},{2,0,1},{2,1,0}};
    unsigned accepted=0,rejected=0,invalid=0,conflicts=0,early=0,replays=0,noOp=0,allRejected=0;
    struct Batch{std::array<Bridge,3>* slots;};Batch batch{&candidates};
    const auto job=+[](void* p,unsigned lane)noexcept{auto& q=*static_cast<Batch*>(p);for(auto& c:*q.slots)Bridge::render(&c.job(),lane);};
    for(unsigned b=0;b<rounds;++b){auto s=fixture(b);owner.sync(s);Views v{};check(views(owner,s,v));std::array<Stereo,nodes*2> baseline{},expected{};
        check(owner.beginMutation());for(unsigned d=0;d<v.size();++d)for(unsigned f=0;f<frames;++f){baseline[d].l[f]=float(int((d*7+b+f)%31)-15)/32.f;baseline[d].r[f]=float(int((d*7+b+1+f)%31)-15)/32.f;}fill(v,baseline);expected=baseline;
        const Key key{s.version,1+b/8,b};const unsigned mode=(b/6)%4;const auto rev=owner.revision();
        std::array<std::array<Contribution,edges>,3> inputs{};
        for(unsigned k=0;k<3;++k){for(unsigned i=0;i<edges;++i){auto& c=inputs[k][i];c.edge=i;for(unsigned f=0;f<frames;++f){c.src.l[f]=float(int((i*3+f+b+k*17)%251)-125)/128.f;c.src.r[f]=float(int((i+f*3+b+k*23)%239)-119)/128.f;c.gain[f]=mode==2?0.f:float(int((i+b+f+k)%33)-16)/16.f;c.mute[f]=float((i+f)%9)/8.f;}}
            check(candidates[k].stage(owner,s,key,inputs[k]));check(!candidates[k].stage(owner,s,key,inputs[k]));check(!candidates[k].commit(owner,s,key));++early;}
        check(owner.revision()==rev);std::uint64_t ticket=0;check(pool.submit(job,&batch,ticket));check(pool.wait(ticket,std::chrono::seconds(5)));for(auto& c:candidates)c.markDrained();
        const auto* perm=order[b%6];if(mode==1)candidates[perm[0]].job().out[0].l[0]=std::numeric_limits<float>::quiet_NaN();
        bool won=false;for(unsigned j=0;j<3;++j){const unsigned k=perm[j];auto supplied=key;if(mode==3)++supplied.epoch;const bool bad=mode==3||(mode==1&&j==0);const bool expect=!won&&!bad;
            const auto before=owner.revision();const bool got=candidates[k].commit(owner,s,supplied);check(got==expect);check(owner.revision()==before+unsigned(got));
            if(got){++accepted;won=true;for(unsigned i=0;i<edges;++i){const auto& e=s.edges[i];const auto d=s.resolveProcessingNodeIndex(e.destNodeId);apply(inputs[k][i],expected[2*d+unsigned(e.type==DAW::ConnectionType::Sidechain)]);}if(mode==2){++noOp;for(unsigned d=0;d<v.size();++d)check(equal(expected[d],baseline[d]));}}
            else{++rejected;if(bad)++invalid;else ++conflicts;}
            verify(v,expected);check(!candidates[k].commit(owner,s,key));++replays;check(owner.revision()==before+unsigned(got));}
        if(mode==3){++allRejected;check(!won&&owner.revision()==rev);}else check(won&&owner.revision()==rev+1);
    }
    check(accepted==576&&rejected==1728&&invalid==768&&conflicts==960&&early==2304&&replays==2304&&noOp==192&&allRejected==192);
    std::printf("APEX_TRANSACTION_STRESS rounds=%u accepted=%u rejected=%u invalid=%u conflicts=%u early=%u replay=%u noop=%u all_rejected=%u pcm=%llu checks=%llu failures=0\n",rounds,accepted,rejected,invalid,conflicts,early,replays,noOp,allRejected,(unsigned long long)pcm,(unsigned long long)checks);
}
}
int main(){try{run();return 0;}catch(const std::exception& e){std::fprintf(stderr,"FAIL %s\n",e.what());return 1;}}

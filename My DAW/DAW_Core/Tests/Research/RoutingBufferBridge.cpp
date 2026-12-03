// Offline QA only. Owner retains exclusive bank/snapshot ownership from stage
// through commit. Workers receive only numeric private storage, no JUCE views.
#include "PersistentFanoutPool.h"
#include "../../Source/SoundEngineCore/ApexRoutingBufferCore.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
namespace {
using DAW::RoutingSnapshot;using DAW::SoundEngine::ApexRoutingBufferCore;using Mix=DAW::SoundEngine::ApexMixFanoutCore;
constexpr unsigned nodes=8,edges=32,frames=64,capacity=128,blocks=512;
using PCM=std::array<float,frames>;
struct Stereo{PCM l{},r{};};
struct Key{std::uint64_t graph,epoch,block;};
bool same(Key a,Key b)noexcept{return a.graph==b.graph&&a.epoch==b.epoch&&a.block==b.block;}
struct Contribution{unsigned edge=0;Stereo src{};PCM gain{},mute{};};
struct Work{unsigned dest=0;bool side=false;Contribution pcm{};};
struct Job{std::array<Stereo,nodes*2> baseline{},out{};std::array<Work,edges> work{};unsigned count=0;};
using Views=std::array<juce::AudioBuffer<float>*,nodes*2>;
bool views(ApexRoutingBufferCore& bank,const RoutingSnapshot& snap,Views& out)noexcept{
    if(snap.nodes.size()!=nodes||!bank.inspectPreparedCapacity(snap,frames).ready())return false;
    for(unsigned n=0;n<nodes;++n){auto p=bank.findBufferPair(snap.nodes[n].id);out[2*n]=p.audio;out[2*n+1]=p.sidechain;}
    for(unsigned i=0;i<out.size();++i){if(!out[i]||out[i]->getNumSamples()<int(frames)||out[i]->getNumChannels()<2)return false;for(unsigned j=0;j<i;++j)if(out[i]==out[j])return false;}return true;
}
void read(const juce::AudioBuffer<float>& b,Stereo& p)noexcept{std::copy_n(b.getReadPointer(0),frames,p.l.data());std::copy_n(b.getReadPointer(1),frames,p.r.data());}
bool equal(const Stereo& a,const Stereo& b)noexcept{return std::memcmp(a.l.data(),b.l.data(),sizeof(PCM))==0&&std::memcmp(a.r.data(),b.r.data(),sizeof(PCM))==0;}
void apply(const Contribution& c,Stereo& out)noexcept{Mix::addStereoWithGainAndMute(c.src.l.data(),c.src.r.data(),c.gain.data(),c.mute.data(),out.l.data(),out.r.data(),frames);}
class Bridge{
    Job job_{};Key key_{};const RoutingSnapshot* snapshot_=nullptr;bool staged_=false;
public:
    // Ordered contributions already selected and rendered by owner. No PDC or tap selection here.
    bool stage(ApexRoutingBufferCore& bank,const RoutingSnapshot& snap,Key k,const std::array<Contribution,edges>& ordered)noexcept{
        if(staged_||k.graph!=snap.version||snap.edges.size()!=edges)return false;
        Views v{};if(!views(bank,snap,v))return false;
        job_.count=0;
        for(unsigned i=0;i<edges;++i){const auto& c=ordered[i];if(c.edge!=i)return false;const auto& e=snap.edges[i];
            if(!e.active||e.bypassed||e.retiring)return false; // conservative whole batch rejection
            const auto n=snap.resolveProcessingNodeIndex(e.destNodeId);if(n>=nodes||!(snap.nodes[n].id==e.destNodeId))return false;
            const bool side=e.type==DAW::ConnectionType::Sidechain;auto p=bank.findDestinationBuffers(e);if((side?p.sidechain:p.audio)!=v[2*n+unsigned(side)])return false;
            job_.work[job_.count++]={unsigned(n),side,c};}
        for(unsigned i=0;i<v.size();++i)read(*v[i],job_.baseline[i]);
        key_=k;snapshot_=&snap;staged_=true;return true;
    }
    Job& job()noexcept{return job_;}
    static void render(void* ptr,unsigned lane)noexcept{auto& j=*static_cast<Job*>(ptr);for(unsigned d=lane;d<j.out.size();d+=4){j.out[d]=j.baseline[d];for(unsigned i=0;i<j.count;++i){const auto& w=j.work[i];if(2*w.dest+unsigned(w.side)==d)apply(w.pcm,j.out[d]);}}}
    // Call only after pool drains. Current snapshot must remain pinned, bank exclusive.
    // Validate every target and baseline before the first write. No worker touches bank.
    bool commit(ApexRoutingBufferCore& bank,const RoutingSnapshot& snap,Key k)noexcept{
        if(!staged_)return false;
        staged_=false;if(snapshot_!=&snap||!same(k,key_)||k.graph!=snap.version)return false;
        Views v{};if(!views(bank,snap,v))return false;
        for(unsigned i=0;i<v.size();++i){Stereo p;read(*v[i],p);if(!equal(p,job_.baseline[i]))return false;for(unsigned f=0;f<frames;++f)if(!std::isfinite(job_.out[i].l[f])||!std::isfinite(job_.out[i].r[f]))return false;}
        for(unsigned i=0;i<v.size();++i){std::copy_n(job_.out[i].l.data(),frames,v[i]->getWritePointer(0));std::copy_n(job_.out[i].r.data(),frames,v[i]->getWritePointer(1));}return true;
    }
};
std::uint64_t checks=0,pcm=0;void check(bool b){++checks;if(!b)throw std::runtime_error("routing QA failed");}
RoutingSnapshot fixture(unsigned b){RoutingSnapshot s;s.version=1+b/16;for(unsigned n=0;n<nodes;++n){RoutingSnapshot::NodeSnapshot v;v.id=juce::String(std::to_string((n+b)%nodes).c_str());s.nodes.push_back(v);s.processingOrder.push_back(v.id);s.nodeIndexById.emplace(v.id,n);}for(unsigned i=0;i<edges;++i){RoutingSnapshot::EdgeSnapshot e;e.sourceNodeId=s.nodes[i%nodes].id;e.destNodeId=s.nodes[(i*3+1)%nodes].id;e.type=(i/8)%2?DAW::ConnectionType::Sidechain:DAW::ConnectionType::Send;s.edges.push_back(e);}s.buildDestinationIndices();if(b%2==0)for(auto& e:s.edges)e.preparedDestinationIndex=(e.preparedDestinationIndex+1)%nodes;return s;}
void run(){ApexRoutingBufferCore bank;bank.prepare(capacity,nodes);Bridge bridge;DAW::Research::PersistentFanoutPool pool;unsigned accepted=0,rejected=0;
    for(unsigned b=0;b<blocks;++b){auto s=fixture(b);bank.syncFromSnapshot(s,capacity);Views v{};check(views(bank,s,v));std::array<Stereo,nodes*2> expected{};std::array<Contribution,edges> c{};
        for(unsigned d=0;d<v.size();++d)for(unsigned ch=0;ch<2;++ch)for(unsigned f=0;f<capacity;++f)v[d]->getWritePointer(ch)[f]=f<frames?float(int((d*7+b+ch+f)%31)-15)/32.f:123.f;
        for(unsigned d=0;d<v.size();++d)read(*v[d],expected[d]);
        for(unsigned i=0;i<edges;++i){c[i].edge=i;for(unsigned f=0;f<frames;++f){c[i].src.l[f]=float(int((i*3+f+b)%251)-125)/128.f;c[i].src.r[f]=float(int((i+f*3+b)%239)-119)/128.f;c[i].gain[f]=float(int((i+b+f)%33)-16)/16.f;c[i].mute[f]=float((i+f)%9)/8.f;}}
        const Key key{s.version,1+b/8,b};if(b%8==0){s.edges[0].retiring=true;check(!bridge.stage(bank,s,key,c));s.edges[0].retiring=false;}check(bridge.stage(bank,s,key,c));std::uint64_t ticket=0;check(pool.submit(&Bridge::render,&bridge.job(),ticket));check(pool.wait(ticket,std::chrono::seconds(5)));
        const unsigned mode=b%8;bool ok=false;
        if(mode==1){auto wrong=key;++wrong.epoch;ok=bridge.commit(bank,s,wrong);}
        else if(mode==2){auto other=s;ok=bridge.commit(bank,other,key);}
        else if(mode==3){v[0]->getWritePointer(0)[0]+=1.f;expected[0].l[0]+=1.f;ok=bridge.commit(bank,s,key);}
        else if(mode==4){bridge.job().out[0].l[0]=std::numeric_limits<float>::quiet_NaN();ok=bridge.commit(bank,s,key);}
        else ok=bridge.commit(bank,s,key);
        const bool should=mode==0||mode>=5;check(ok==should);if(ok){++accepted;for(unsigned i=0;i<edges;++i){const auto& e=s.edges[i];const auto d=s.resolveProcessingNodeIndex(e.destNodeId);apply(c[i],expected[2*d+unsigned(e.type==DAW::ConnectionType::Sidechain)]);}}else ++rejected;
        check(!bridge.commit(bank,s,key));for(unsigned d=0;d<v.size();++d){Stereo got;read(*v[d],got);for(unsigned f=0;f<frames;++f){check(std::memcmp(&got.l[f],&expected[d].l[f],sizeof(float))==0);check(std::memcmp(&got.r[f],&expected[d].r[f],sizeof(float))==0);pcm+=2;}for(unsigned ch=0;ch<2;++ch)for(unsigned f=frames;f<capacity;++f){check(v[d]->getReadPointer(ch)[f]==123.f);}}
    }check(accepted==256&&rejected==256);std::printf("APEX_ROUTING_BRIDGE blocks=%u accepted=%u rejected=%u pcm=%llu checks=%llu failures=0\n",blocks,accepted,rejected,(unsigned long long)pcm,(unsigned long long)checks);}
}
int main(){try{run();return 0;}catch(const std::exception& e){std::fprintf(stderr,"FAIL %s\n",e.what());return 1;}}

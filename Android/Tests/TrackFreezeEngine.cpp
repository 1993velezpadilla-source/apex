// JUCE integration regression. Compile as a standalone APEX test executable
// with APEX_ENABLE_TEST_HOOKS=1 and APEX_ENABLE_EXPERIMENTAL_GRAPH_PDC_PREFLIGHT=1
// for the existing synthetic input seam. The production PDC path stays selected.
// Drive the real offline renderer and realtime AudioEngine::process at 48 kHz.
// Ten 16-sample probes split between an audio track and a vocal bus.
// No audio files, user project, external devices or UI interactions are needed.
#include <JuceHeader.h>
#include "AudioEngineCore/AudioEngine.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <vector>
#include <stdexcept>
#define FREEZE_CHECK(x) do { if (!(x)) throw std::runtime_error("CHECK failed at " + std::to_string(__LINE__) + " " #x); }while(0)
namespace {
class FreezeDelayProbe final : public juce::AudioPluginInstance {
public:
    FreezeDelayProbe()
      : AudioPluginInstance(BusesProperties()
            .withInput("Input",juce::AudioChannelSet::stereo(),true)
            .withOutput("Output",juce::AudioChannelSet::stereo(),true)) {}
    const juce::String getName() const override {return "APEX Exact Latency Test";}
    void fillInPluginDescription(juce::PluginDescription& d) const override {
        d.name=getName();
        d.descriptiveName=getName();
        d.pluginFormatName="APEX Native"; // Exercise the native FX boundary with a test double.
        d.manufacturerName="APEX";
        d.version="1";
        d.uniqueId=0x454C3332;
        d.deprecatedUid=d.uniqueId;
        d.numInputChannels=2;
        d.numOutputChannels=2;
        d.isInstrument=false;
    }
    bool isBusesLayoutSupported(const BusesLayout& l) const override {
        return l.getMainInputChannelSet()==juce::AudioChannelSet::stereo()
            && l.getMainOutputChannelSet()==juce::AudioChannelSet::stereo();
    }
    void prepareToPlay(double sr,int block) override {
        setRateAndBufferSizeDetails(sr,block);
        reset();
        setLatencySamples(latency_);
    }
    void releaseResources() override {}
    void reset() override {for(auto& v:delay_)v.fill(0.f);index_=0;}
    void processBlock(juce::AudioBuffer<float>& b,juce::MidiBuffer&) override {
        if(b.getNumChannels()<2)return;
        ++processCalls;
        float* l=b.getWritePointer(0);
        float* r=b.getWritePointer(1);
        for(int n=0;n<b.getNumSamples();++n) {
            const float oldL=delay_[0][index_],oldR=delay_[1][index_];
            delay_[0][index_]=l[n];delay_[1][index_]=r[n];
            l[n]=oldL;r[n]=oldR;
            index_=(index_+1)%static_cast<std::size_t>(latency_);
        }
    }
    bool acceptsMidi() const override {return false;}
    bool producesMidi() const override {return false;}
    double getTailLengthSeconds() const override {return 0.0;}
    bool hasEditor() const override {return false;}
    juce::AudioProcessorEditor* createEditor() override {return nullptr;}
    int getNumPrograms() override {return 1;}
    int getCurrentProgram() override {return 0;}
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override {return "Default";}
    void changeProgramName(int,const juce::String&) override {}
    void getStateInformation(juce::MemoryBlock&) override {}
    void setStateInformation(const void*,int) override {}
    int processCalls=0;
private:
    std::array<std::array<float,16>,2> delay_{};
    std::size_t index_=0;
    static constexpr int latency_=16;
};

constexpr int projectFrames=8197;
struct Graph {
    DAW::ApplicationState state;
    DAW::TransportController transport{state};
    DAW::TrackManager tracks;
    DAW::RoutingGraph routing;
    DAW::Track *source,*bus;
    DAW::AudioEngine engine;
    int bs;
    int64_t pos=0;
    std::shared_ptr<DAW::PluginChainCore> sourceChain, busChain;
    std::vector<FreezeDelayProbe*> probes;
    explicit Graph(int block,int sourceSlots=1):bs(block) {
        source=tracks.createTrack("An input");
        bus=tracks.createTrack("Vocal bus");
        bus->setRole(DAW::TrackRole::Bus);
        for(auto t:{source,bus}){
            t->setArmed(false);t->setMonitoring(false);
            t->getInputTrim().prepare(48000,bs);t->getInputMeter().prepare(48000);
            t->getInputFxChain().prepare(48000,bs);
        }
        auto *a=routing.addNode("input",DAW::RoutingNodeType::Track,source->getID());
        auto *b=routing.addNode("bus",DAW::RoutingNodeType::Bus,bus->getID());
        FREEZE_CHECK(routing.disconnect(a->id,"master",DAW::ConnectionType::Direct));
        FREEZE_CHECK(routing.connect(a->id,b->id,DAW::ConnectionType::Direct)!=nullptr);
        auto chains=std::make_shared<DAW::AudioEngine::PluginChainSnapshotMap>();
        auto lat=std::make_shared<DAW::AudioEngine::ChainLatencyMap>();
        for(auto t:{source,bus}){
            auto& c=t==source?sourceChain:busChain;
            c=std::make_shared<DAW::PluginChainCore>();c->prepare(48000,bs);
            const int slots=t==source?sourceSlots:10-sourceSlots;
            for(int i=0;i<slots;++i) {
                auto p=std::make_unique<FreezeDelayProbe>();
                probes.push_back(p.get());FREEZE_CHECK(c->appendPluginInstanceForTesting(std::move(p))==i);
            }
            c->setAutomationContext(t->getID(),nullptr,nullptr);
            FREEZE_CHECK(c->totalLatencySamples()==16*slots);
            (*chains)[t->getID()]=c;(*lat)[t->getID()]=c->totalLatencySamples();
        }
        engine.setSubsystems(&tracks,nullptr,&transport,&routing);
        engine.prepare(48000,bs);
        engine.publishPluginChainsSnapshot(chains);
        engine.publishChainLatencies(lat);
        engine.setGraphPdcTrackInputForTests(this,[](void* user,const DAW::TrackID&,
                                                juce::AudioBuffer<float>& out,int n) noexcept {
            auto& g=*static_cast<Graph*>(user);
            for(int i=0;i<n;++i,++g.pos) {
                const float v=g.pos==1024 ? 0.33f
                    : g.pos>=2048 && g.pos<projectFrames ? float(g.pos%41-20)/128.0f
                    : 0.0f;
                out.setSample(0,i,v);
                out.setSample(1,i,-0.5f*v);
            }
        });
    }

    void renderCache(const DAW::TrackID& id,int through=0) {
        juce::String error;
        auto take=engine.prepareTrackFreeze(id,projectFrames,error,DAW::TrackFreezeStore::byteLimit,through);
        if (!take) throw std::runtime_error(error.toStdString());
        FREEZE_CHECK(!take->complete());
        sourceChain->prepare(48000,bs);
        busChain->prepare(48000,bs);
        engine.resetOfflineRenderBuffers(bs);
        engine.setFreezeCapture(take.get());
        juce::AudioBuffer<float> buf(2,bs);
        for (int64_t start=0;start<take->frames;start+=bs) {
            const int length=int(std::min<int64_t>(bs,take->frames-start));
            FREEZE_CHECK(engine.renderOfflineBlock(buf,length,start));
        }
        engine.setFreezeCapture(nullptr);
        FREEZE_CHECK(take->complete());
        for (auto& chain:{sourceChain,busChain}) chain->reset();
        engine.prepare(48000,bs);
        for (auto& chain:{sourceChain,busChain}) chain->prepare(48000,bs);
        FREEZE_CHECK(engine.freezes().publish(std::move(take)));
        FREEZE_CHECK(engine.freezes().isFrozen(id));
        const auto& target = id==bus->getID() ? busChain : sourceChain;
        const int prefix=through>0 && target->hasInsertAfter(through) ? through : 0;
        FREEZE_CHECK(engine.freezes().frozenThrough(id)==prefix);
        pos=0;
        for(auto* probe:probes) probe->processCalls=0;
    }
};

void checkBoundary(int block,bool onBus,int through=0,int count=-1,bool omitEmpty=false) {
    const int sourceSlots=count<0 ? (!onBus && through>0 ? 9 : 1) : (onBus ? 10-count : count);
    auto reference=std::make_unique<Graph>(block,sourceSlots);
    auto test=std::make_unique<Graph>(block,sourceSlots);
    const auto target=onBus?test->bus:test->source;
    const auto id=target->getID();
    if (omitEmpty) {
        FREEZE_CHECK(count==0);
        auto chains=std::make_shared<DAW::AudioEngine::PluginChainSnapshotMap>();
        if (onBus) (*chains)[test->source->getID()]=test->sourceChain;
        else (*chains)[test->bus->getID()]=test->busChain;
        test->engine.publishPluginChainsSnapshot(chains);
    }
    test->renderCache(id,through);
    // An export or a second freeze republishes the same routing metadata.
    // This must not silently thaw the first track.
    test->routing.publishSnapshotOnly();
    FREEZE_CHECK(test->sourceChain->totalLatencySamples()==16*sourceSlots);
    FREEZE_CHECK(test->busChain->totalLatencySamples()==16*(10-sourceSlots));
    juce::AudioBuffer<float> expected(2,block),actual(2,block);
    for(auto* g:{test.get(),reference.get()}) g->transport.applyPlayRT(0);
    bool altered=false,impulse=false;
    int blocks=0;
    const int renderEnd=projectFrames+160; // include the last delayed source frame
    for(int i=0;i<renderEnd;) {
        // Alternate short and full live callbacks, ending with a partial block.
        const int n=std::min(renderEnd-i,blocks++%2?block:block-7);
        if(!altered && i>=4096) {
            altered=true;
            for(auto* g:{test.get(),reference.get()}) {
                auto* t=onBus?g->bus:g->source;
                t->setVolume(0.41f);
                t->setPan(-0.37f);
                t->setPolarityInverted(true);
            }
        }
        reference->engine.process(juce::AudioSourceChannelInfo(&expected,0,n));
        test->engine.process(juce::AudioSourceChannelInfo(&actual,0,n));
        FREEZE_CHECK(test->engine.freezes().isFrozen(id));
        for(int ch=0;ch<2;++ch)
            FREEZE_CHECK(!std::memcmp(actual.getReadPointer(ch),expected.getReadPointer(ch),size_t(n)*sizeof(float)));
        FREEZE_CHECK(test->bus->getPeakLevelLeft()==reference->bus->getPeakLevelLeft());
        FREEZE_CHECK(test->bus->getPeakLevelRight()==reference->bus->getPeakLevelRight());
        for(int j=0;j<n && i+j<2048;++j) {
            if(i+j==1184) {
                impulse=true;
                FREEZE_CHECK(actual.getSample(0,j)>0.1f && actual.getSample(1,j)<-0.05f);
            } else FREEZE_CHECK(actual.getSample(0,j)==0.f && actual.getSample(1,j)==0.f);
        }
        i+=n;
    }
    FREEZE_CHECK(impulse && altered);
    FREEZE_CHECK(test->engine.freezes().replayedFrames(id)==uint64_t(renderEnd));
    if (sourceSlots==0) FREEZE_CHECK(test->pos==0); // no re-render of the cached clip source
    for(size_t i=0;i<test->probes.size();++i) {
        const size_t first=onBus ? size_t(sourceSlots) : 0;
        const size_t end=through>0 ? first+size_t(through) : (onBus ? 10u : size_t(sourceSlots));
        const bool frozenProcessor=i>=first && i<end;
        FREEZE_CHECK(reference->probes[i]->processCalls>0);
        FREEZE_CHECK(test->probes[i]->processCalls==(frozenProcessor ? 0 : reference->probes[i]->processCalls));
    }
    // An idle callback must not replay the cache at a stopped cursor.
    test->transport.applyPauseRT();
    test->engine.process(juce::AudioSourceChannelInfo(&actual,0,block)); // stop fade
    test->transport.setPositionFromAudioThread(3072);
    for (int k=0;k<6;++k)
        test->engine.process(juce::AudioSourceChannelInfo(&actual,0,block));
    FREEZE_CHECK(actual.getMagnitude(0,block)==0.0f);
    FREEZE_CHECK(test->engine.freezes().isFrozen(id));
    test->engine.freezes().remove(id);
    FREEZE_CHECK(!test->engine.freezes().isFrozen(id));
    test->engine.process(juce::AudioSourceChannelInfo(&actual,0,block));
    for(auto* p:test->probes) FREEZE_CHECK(p->processCalls>0);
    std::printf("PASS %s through=%d block=%d stereoFrames=%d meterPairs=%d latency=160\n",
                onBus?"bus":"track",through,block,renderEnd,blocks);
}

void checkLiveSuffix() {
    constexpr int block=256, through=6;
    auto reference=std::make_unique<Graph>(block);
    auto test=std::make_unique<Graph>(block);
    const auto id=test->bus->getID();
    juce::String error;
    for(int bad:{-1,10}) {
        FREEZE_CHECK(!test->busChain->canFreezeThrough(bad));
        FREEZE_CHECK(!test->engine.prepareTrackFreeze(id,projectFrames,error,DAW::TrackFreezeStore::byteLimit,bad));
    }
    FREEZE_CHECK(!test->busChain->canFreezeThrough(0));
    FREEZE_CHECK(test->busChain->canFreezeThrough(through));
    for(auto* g:{test.get(),reference.get()}) {
        g->busChain->setChainOutputMix(0.67f); // dry input must be unprocessed and blended once
        g->busChain->setSlotMix(1,0.72f);
        g->busChain->setSlotMix(7,0.51f);
    }
    test->renderCache(id,through);
    for(auto* g:{test.get(),reference.get()}) g->transport.applyPlayRT(0);
    juce::AudioBuffer<float> expected(2,block),actual(2,block);
    for(int i=0;i<34;++i) {
        for(auto* g:{test.get(),reference.get()}) {
            if(i==12) g->busChain->setSlotBypassed(6,true);
            if(i==14) g->busChain->setSlotMix(8,0.34f);
            if(i==16) g->busChain->setSlotBypassed(6,false);
            if(i==20) {
                g->pos=3072;
                g->transport.setPosition(g->pos);
            }
        }
        reference->engine.process(juce::AudioSourceChannelInfo(&expected,0,block));
        test->engine.process(juce::AudioSourceChannelInfo(&actual,0,block));
        FREEZE_CHECK(test->engine.freezes().frozenThrough(id)==through);
        FREEZE_CHECK(test->probes[through]->processCalls==0);
        FREEZE_CHECK(test->probes.back()->processCalls==reference->probes.back()->processCalls);
        // The cache includes pre-seek history. Compare once the live delay
        // probes have filled at the new position.
        if(i!=20) for(int ch=0;ch<2;++ch)
            FREEZE_CHECK(!std::memcmp(actual.getReadPointer(ch),expected.getReadPointer(ch),block*sizeof(float)));
    }
    const auto replayed=test->engine.freezes().replayedFrames(id);
    FREEZE_CHECK(replayed==34*block);
    test->transport.applyPauseRT();
    test->pos=0;
    test->engine.resetOfflineRenderBuffers(block);
    FREEZE_CHECK(test->engine.renderOfflineBlock(actual,block,0));
    FREEZE_CHECK(test->probes[through]->processCalls>0); // export uses original inserts
    FREEZE_CHECK(test->engine.freezes().replayedFrames(id)==replayed);
    FREEZE_CHECK(test->engine.freezes().frozenThrough(id)==through);
    test->busChain->setSlotBypassed(through-1,true);
    FREEZE_CHECK(!test->engine.freezes().isFrozen(id));
    reference->renderCache(reference->bus->getID(),through);
    reference->sourceChain->setSlotMix(0,0.25f);
    FREEZE_CHECK(!reference->engine.freezes().isFrozen(reference->bus->getID()));
    std::puts("PASS partial mix, live suffix bypass/wet, seek, export, prefix and upstream edits");
}

void checkSmallRacks() {
    constexpr int block=256;
    for (bool onBus : {false,true}) {
        checkBoundary(block,onBus,0,0);
        checkBoundary(block,onBus,0,0,true);
        checkBoundary(block,onBus,1,1); // only slot
        checkBoundary(block,onBus,1,2); // first of two
        checkBoundary(block,onBus,2,2); // last of two
    }
    for (int count : {1,2,3}) {
        for (int cut=1;cut<=count;++cut) {
            auto reference=std::make_unique<Graph>(block,count);
            auto test=std::make_unique<Graph>(block,count);
            for (auto* g : {test.get(),reference.get()}) {
                auto& chain=*g->sourceChain;
                chain.setChainOutputMix(.67f);
                // Include all-bypassed racks, a bypassed prefix followed by
                // a live effect and the last effect after bypassed inserts.
                for (int i=0;i<(count==3 ? 2 : count);++i) chain.setSlotBypassed(i,true);
                FREEZE_CHECK(chain.canFreezeThrough(cut));
                FREEZE_CHECK(chain.hasInsertAfter(cut)==(cut<count));
            }
            const auto id=test->source->getID();
            test->renderCache(id,cut);
            juce::AudioBuffer<float> expected(2,block),actual(2,block);
            for (auto* g : {test.get(),reference.get()}) g->transport.applyPlayRT(0);
            for (int i=0;i<projectFrames;i+=block) {
                reference->engine.process(juce::AudioSourceChannelInfo(&expected,0,block));
                test->engine.process(juce::AudioSourceChannelInfo(&actual,0,block));
                for(int ch=0;ch<2;++ch)
                    FREEZE_CHECK(!std::memcmp(actual.getReadPointer(ch),expected.getReadPointer(ch),size_t(block)*sizeof(float)));
                FREEZE_CHECK(test->engine.freezes().isFrozen(id));
            }
            FREEZE_CHECK(test->engine.freezes().replayedFrames(id)>0);
        }
    }
    auto none=std::make_unique<Graph>(block,0);
    none->engine.publishPluginChainsSnapshot({});
    const auto id=none->source->getID();
    none->renderCache(id);
    none->transport.applyPlayRT(0);
    juce::AudioBuffer<float> out(2,block);
    none->engine.process(juce::AudioSourceChannelInfo(&out,0,block));
    FREEZE_CHECK(none->engine.freezes().replayedFrames(id)==block && none->pos==0);
    DAW::TrackFreezeEdits::touch(id);
    FREEZE_CHECK(!none->engine.freezes().isFrozen(id));
    none->engine.process(juce::AudioSourceChannelInfo(&out,0,block));
    FREEZE_CHECK(none->pos==block);
    std::puts("PASS empty/unpublished racks, one insert, first/last and all bypassed");
}

void checkClipFxEdits()
{
    // Use the real edit/undo paths with a retained clip insert. Even a
    // no-insert freeze must depend on the effects owned by its source clips.
    DAW::ClipRegionPluginCore regions;
    const DAW::ClipID a = "clip-a", b = "clip-b";
    auto entry = std::make_shared<DAW::ClipRegionPluginCore::Entry>();
    entry->clipId = a;
    entry->instanceId = "test-delay";
    entry->instance = std::make_unique<FreezeDelayProbe>();
    auto chain = regions.retainEditChain(a);
    chain.entries.push_back(entry);
    DAW::TrackFreezeAudio empty, unrelated;
    empty.observeClip(a);
    unrelated.observeClip(b);
    FREEZE_CHECK(regions.restoreRetainedEditChain(chain));
    FREEZE_CHECK(!empty.currentEdits() && unrelated.currentEdits());
    DAW::TrackFreezeAudio wet;
    wet.observeClip(a);
    regions.setBypassed(a, entry->instanceId, false);
    FREEZE_CHECK(wet.currentEdits());
    regions.setBypassed(a, entry->instanceId, true);
    FREEZE_CHECK(!wet.currentEdits() && unrelated.currentEdits());
    DAW::TrackFreezeAudio dry;
    dry.observeClip(a);
    regions.removeAllEntriesForClip(a);
    FREEZE_CHECK(!dry.currentEdits() && unrelated.currentEdits());
    std::puts("PASS Clip FX add, bypass and removal thaw only dependent freeze audio");
}

void checkInvalidation() {
    auto g=std::make_unique<Graph>(256);
    const auto id=g->bus->getID();
    juce::String error;
    FREEZE_CHECK(!g->engine.prepareTrackFreeze("nonexistent",projectFrames,error));
    FREEZE_CHECK(!g->engine.prepareTrackFreeze(id,projectFrames,error,8));
    auto partial=g->engine.prepareTrackFreeze(id,projectFrames,error);
    FREEZE_CHECK(partial && !g->engine.freezes().publish(std::move(partial)));
    g->source->setArmed(true);
    FREEZE_CHECK(!g->engine.prepareTrackFreeze(id,projectFrames,error));
    g->source->setArmed(false);
    g->renderCache(id);
    g->source->setVolume(0.22f);
    g->transport.applyPlayRT(0);
    juce::AudioBuffer<float> buf(2,256);
    g->engine.process(juce::AudioSourceChannelInfo(&buf,0,256));
    for(auto* p:g->probes) FREEZE_CHECK(p->processCalls>0);
    FREEZE_CHECK(!g->engine.freezes().isFrozen(id));
    std::puts("PASS missing target, memory budget, partial cache, record arm, upstream edit");
    for(int edit=0;edit<5;++edit) {
        auto sub=std::make_unique<Graph>(256);
        auto& e=sub->engine;
        const auto fx=sub->bus->getID();
        sub->renderCache(fx);
        if(edit==0) sub->busChain->setSlotBypassed(1,true);
        if(edit==1) sub->sourceChain->setChainOutputMix(0.5f);
        if(edit==2) sub->source->setMonitoring(true);
        if(edit==3) sub->transport.setTempo(125.0);
        if(edit==4) {
            // A routing gain-only update can leave graphVersion unchanged.
            const auto* from=sub->routing.getNodeByTrackId(sub->source->getID());
            const auto* to=sub->routing.getNodeByTrackId(fx);
            bool updated=false;
            for(auto* route:sub->routing.getAllConnections())
                if(route->sourceNodeId==from->id && route->destNodeId==to->id) {
                    route->gain.store(0.1f);
                    updated=true;
                }
            FREEZE_CHECK(updated);
            sub->routing.publishSnapshotOnly();
        }
        sub->transport.applyPlayRT(0);
        e.process(juce::AudioSourceChannelInfo(&buf,0,256));
        FREEZE_CHECK(!e.freezes().isFrozen(fx));
        FREEZE_CHECK(sub->probes.back()->processCalls>0);
    }
    std::puts("PASS slot bypass, upstream mix, monitoring, tempo, route gain");
}
} // namespace

int main() {
    juce::ScopedJuceInitialiser_GUI init;
    try {
        for (int block:{64,128,256,512}) {
            checkBoundary(block,true);
            checkBoundary(block,false);
            checkBoundary(block,true,6);
            checkBoundary(block,false,6);
        }
        checkSmallRacks();
        checkLiveSuffix();
        checkClipFxEdits();
        checkInvalidation();
    } catch(const std::exception& e) {
        std::fprintf(stderr,"FAIL %s\n",e.what());
        return 1;
    }
}

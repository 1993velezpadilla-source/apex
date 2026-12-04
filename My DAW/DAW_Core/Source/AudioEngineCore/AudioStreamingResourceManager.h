#pragma once
#include "AudioStreamingAdmissionCore.h"
#include <array>
#include <cstddef>
#include <memory>
#include <new>
#include <utility>

namespace DAW {
// Experimental control-thread-only PCM pool. Every operation, including lease
// destruction and access, must be serialized by the caller OFF the audio thread.
// A key identifies one immutable source revision AND its preparation policy.
// Storage is real zero-initialized PCM backing, not yet the native cache/loader.
class AudioStreamingResourceManager final
{
public:
    using Admission=AudioStreamingAdmissionCore;
    using Bytes=Admission::Bytes;
    using Choice=Admission::Choice;
    using Input=Admission::Input;
    static constexpr std::size_t capacity=64;
    struct Stats { Bytes bytes=0; unsigned streams=0,active=0,idle=0; };
private:
    struct Entry
    {
        std::uint64_t key=0;
        Input input{};
        Choice choice=Choice::invalid;
        Bytes bytes=0;
        unsigned owners=0;
        bool exclusive=false;
        std::unique_ptr<float[]> pcm;
    };
    struct State
    {
        Admission::Budget budget;
        std::array<Entry,capacity> entries{};
        State(Bytes limit,Bytes headroom,Bytes threshold)
            :budget{limit,0,headroom,0,threshold}{}
        void collectIdle() noexcept
        {
            for(auto& e:entries)
                if(e.pcm&&e.owners==0)
                {
                    budget.used-=e.bytes;
                    if(e.choice==Choice::streamCandidate)--budget.streams;
                    e=Entry{};
                }
        }
        std::size_t freeSlot() const noexcept
        {
            for(std::size_t i=0;i<capacity;++i)if(!entries[i].pcm)return i;
            return capacity;
        }
    };
    std::shared_ptr<State> state;
    static bool same(const Input& a,const Input& b) noexcept
    {
        return a.frames==b.frames&&a.channels==b.channels&&
            a.immutableWav==b.immutableWav&&a.nativeIdentityPath==b.nativeIdentityPath&&
            a.needsWholeBuffer==b.needsWholeBuffer&&a.researchEnabled==b.researchEnabled;
    }
public:
    class Lease final
    {
        friend class AudioStreamingResourceManager;
        std::shared_ptr<State> state;
        std::size_t index=0;
        Lease(const std::shared_ptr<State>& s,std::size_t i) noexcept:state(s),index(i){}
    public:
        Lease() noexcept=default;
        Lease(const Lease&)=delete;
        Lease& operator=(const Lease&)=delete;
        Lease(Lease&& other) noexcept:state(std::move(other.state)),index(other.index){}
        Lease& operator=(Lease&& other) noexcept
        {
            if(this!=&other){reset();state=std::move(other.state);index=other.index;}
            return *this;
        }
        ~Lease(){reset();}
        void reset() noexcept
        {
            if(state){--state->entries[index].owners;state.reset();}
        }
        explicit operator bool() const noexcept{return bool(state);}
        Choice choice() const noexcept{return state?state->entries[index].choice:Choice::invalid;}
        Bytes bytes() const noexcept{return state?state->entries[index].bytes:0;}
        float* data() const noexcept{return state?state->entries[index].pcm.get():nullptr;}
    };

    explicit AudioStreamingResourceManager(Bytes limit,Bytes headroom=0,
        Bytes threshold=16*Admission::MiB)
        :state(std::make_shared<State>(limit,headroom,threshold)){}
    AudioStreamingResourceManager(const AudioStreamingResourceManager&)=delete;
    AudioStreamingResourceManager& operator=(const AudioStreamingResourceManager&)=delete;
    // Active leases keep storage alive even if the manager itself is destroyed.
    Lease acquire(std::uint64_t key,const Input& input) noexcept
    {return acquireImpl(key,input,false);}
    // Mutable per-playhead cache memory must never be shared.
    Lease acquireStreamExclusive(std::uint64_t key,const Input& input) noexcept
    {return acquireImpl(key,input,true);}
private:
    Lease acquireImpl(std::uint64_t key,const Input& input,bool exclusive) noexcept
    {
        if(key==0)return {};
        auto& s=*state;
        for(std::size_t i=0;i<capacity;++i)
        {
            auto& e=s.entries[i];
            if(e.pcm&&e.key==key)
            {
                if(!same(e.input,input)||e.exclusive!=exclusive||
                   (exclusive&&e.owners)||e.owners==std::numeric_limits<unsigned>::max())return {};
                if(exclusive)std::fill_n(e.pcm.get(),std::size_t(e.bytes/sizeof(float)),0.f);
                ++e.owners;
                return Lease(state,i);
            }
        }
        auto d=Admission::decide(input,s.budget);
        if(d.choice==Choice::invalid)return {};
        auto i=s.freeSlot();
        if(d.choice==Choice::defer||i==capacity||(exclusive&&d.choice!=Choice::streamCandidate))
        {
            s.collectIdle();
            d=Admission::decide(input,s.budget);
            i=s.freeSlot();
        }
        if(i==capacity||(d.choice!=Choice::resident&&d.choice!=Choice::streamCandidate)||
            (exclusive&&d.choice!=Choice::streamCandidate))return {};
        const Bytes bytes=d.choice==Choice::resident?d.residentBytes:d.streamBytes;
        if(bytes==0||bytes%sizeof(float)!=0||
            bytes>Bytes(std::numeric_limits<std::ptrdiff_t>::max())||
            bytes>Bytes(std::numeric_limits<std::size_t>::max()))return {};
        std::unique_ptr<float[]> pcm;
        try{pcm.reset(new(std::nothrow) float[std::size_t(bytes/sizeof(float))]{});}
        catch(const std::bad_alloc&){return {};}
        if(!pcm)return {};
        auto& e=s.entries[i];
        e.key=key;e.input=input;e.choice=d.choice;e.bytes=bytes;e.owners=1;e.exclusive=exclusive;
        e.pcm=std::move(pcm);
        s.budget.used+=bytes;
        if(d.choice==Choice::streamCandidate)++s.budget.streams;
        return Lease(state,i);
    }
public:
    void collectIdle() noexcept{state->collectIdle();}
    Stats stats() const noexcept
    {
        Stats out{state->budget.used,state->budget.streams,0,0};
        for(const auto& e:state->entries)
            if(e.pcm){if(e.owners)++out.active;else ++out.idle;}
        return out;
    }
};
}

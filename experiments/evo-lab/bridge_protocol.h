#pragma once
// Windows x86/x64 shared-memory wire format. No pointers or size_t on the wire.
// Single producer (DAW audio thread), single consumer (worker).
// The mapping must be zero-initialized and exclusively owned before either endpoint starts.
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <cstdint>
#include <cstddef>
#include <cstring>
#include <type_traits>

namespace apex::evo {
constexpr uint32_t magic = 0x45564f32;
constexpr uint32_t version = 2;
constexpr uint32_t maxFrames = 1024, maxChannels = 2, slotCount = 4;
enum State : LONG { Free=0, Writing=1, Ready=2, Processing=3, Done=4, Reading=5 };
struct alignas(64) Slot {
    volatile LONG state;
    uint32_t sequence, frames, channels;
    int32_t result;
    uint32_t reserved[11];
    float input[maxChannels][maxFrames];
    float output[maxChannels][maxFrames];
};
struct alignas(64) Shared {
    uint32_t signature, protocolVersion, sampleRate, blockSize;
    volatile LONG workerStatus, stopRequested;
    uint32_t inputChannels, outputChannels, pluginDelay;
    uint32_t reserved[7];
    Slot slots[slotCount];
};
static_assert(sizeof(float)==4 && sizeof(LONG)==4);
static_assert(std::is_standard_layout_v<Shared>);
static_assert(offsetof(Slot,input)==64 && offsetof(Slot,output)==8256);
static_assert(sizeof(Slot)==16448 && offsetof(Shared,slots)==64 && sizeof(Shared)==65856);
inline bool transition(Slot& s, State from, State to) noexcept {
    return InterlockedCompareExchange(&s.state,to,from)==from;
}
inline void publish(Slot& s, State to) noexcept { InterlockedExchange(&s.state,to); }
inline bool valid(const Shared& m) noexcept {
    return m.signature==magic && m.protocolVersion==version &&
        m.sampleRate>=8000 && m.sampleRate<=192000 &&
        m.blockSize>0 && m.blockSize<=maxFrames;
}
inline bool initialize(Shared& m,uint32_t rate,uint32_t block) noexcept {
    if(rate<8000 || rate>192000 || !block || block>maxFrames) return false;
    std::memset(&m,0,sizeof(m));
    m.signature=magic; m.protocolVersion=version; m.sampleRate=rate; m.blockSize=block;
    return true;
}
// A full queue returns false immediately. No locks, waits, allocations or file I/O.
inline bool submit(Shared& m,uint32_t seq,const float* const* input,uint32_t channels,uint32_t frames) noexcept {
    if(!valid(m)||!input||!channels||channels>maxChannels||frames!=m.blockSize) return false;
    for(uint32_t c=0;c<channels;++c) if(!input[c]) return false;
    Slot& s=m.slots[seq%slotCount];
    if(!transition(s,Free,Writing)) return false;
    s.sequence=seq; s.frames=frames; s.channels=channels; s.result=-1;
    for(uint32_t c=0;c<channels;++c) std::memcpy(s.input[c],input[c],frames*sizeof(float));
    publish(s,Ready); return true;
}
// Worker claims only its expected sequence; the caller processes outside the DAW thread.
inline Slot* claim(Shared& m,uint32_t seq) noexcept {
    if(!valid(m)) return nullptr;
    Slot& s=m.slots[seq%slotCount];
    if(!transition(s,Ready,Processing)) return nullptr;
    if(s.sequence!=seq){publish(s,Ready);return nullptr;}
    if(s.frames!=m.blockSize||!s.channels||s.channels>maxChannels){
        s.result=-2; publish(s,Done); return nullptr;
    }
    return &s;
}
inline void finish(Slot& s,int32_t result) noexcept {
    s.result=result; publish(s,Done);
}
// Returns false without consuming an unfinished or mismatched slot.
// Failed DSP results release the matching slot but never copy untrusted output.
inline bool collect(Shared& m,uint32_t seq,float* const* output,uint32_t channels,uint32_t frames) noexcept {
    if(!valid(m)||!output||!channels||channels>maxChannels||frames!=m.blockSize) return false;
    for(uint32_t c=0;c<channels;++c) if(!output[c]) return false;
    Slot& s=m.slots[seq%slotCount];
    if(!transition(s,Done,Reading)) return false;
    if(s.sequence!=seq){publish(s,Done);return false;}
    const bool ok=s.result==0 && s.channels==channels && s.frames==frames;
    if(ok) for(uint32_t c=0;c<channels;++c) std::memcpy(output[c],s.output[c],frames*sizeof(float));
    publish(s,Free); return ok;
}
// Reclaim late completed results explicitly. Never overwrite in-flight DSP.
inline bool discard(Shared& m,uint32_t seq) noexcept {
    Slot& s=m.slots[seq%slotCount];
    if(!transition(s,Done,Reading)) return false;
    if(s.sequence!=seq){publish(s,Done);return false;}
    publish(s,Free); return true;
}
} // namespace apex::evo

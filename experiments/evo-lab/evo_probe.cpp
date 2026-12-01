// Independent VST2 interoperability probe. No proprietary SDK or DSP code.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <cstdint>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <array>
#include <cmath>
#include <vector>
#include <algorithm>
#include "bridge_protocol.h"

#if !defined(_M_IX86) && !defined(__i386__)
#error Build this helper as Win32 (x86).
#endif
struct Effect;
using Host = intptr_t (__cdecl *)(Effect*, int32_t, int32_t, intptr_t, void*, float);
using Dispatch = Host;
using Process = void (__cdecl *)(Effect*, float**, float**, int32_t);
using SetParameter = void (__cdecl *)(Effect*, int32_t, float);
using GetParameter = float (__cdecl *)(Effect*, int32_t);
struct Effect {
    int32_t magic;
    Dispatch dispatcher;
    Process process;
    SetParameter setParameter;
    GetParameter getParameter;
    int32_t numPrograms, numParams, numInputs, numOutputs, flags;
    intptr_t reserved1, reserved2;
    int32_t initialDelay, realQualities, offQualities;
    float ioRatio;
    void *object, *user;
    int32_t uniqueID, version;
    Process processReplacing;
    void* processDoubleReplacing;
    char future[56];
};
static_assert(sizeof(Effect)==144, "Unexpected Win32 VST2 ABI");
static_assert(offsetof(Effect, processReplacing)==80, "Unexpected layout");
using Entry = Effect* (__cdecl *)(Host);
static int32_t sampleRate=44100, blockSize=256;
static intptr_t __cdecl host(Effect*, int32_t opcode, int32_t, intptr_t, void* ptr, float) {
    switch(opcode) {
        case 1: return 2400; // audioMasterVersion
        case 16: return sampleRate; // audioMasterGetSampleRate
        case 17: return blockSize; // audioMasterGetBlockSize
        case 23: return 4; // audioMasterGetCurrentProcessLevel: offline
        case 32: if(ptr) std::memcpy(ptr,"APEX",5); return ptr ? 1 : 0;
        case 33: if(ptr) std::memcpy(ptr,"APEX EVO Lab",13); return ptr ? 1 : 0;
        case 34: return 1000;
        default: return 0;
    }
}
// Offline only: exercises the actual plugin callback, not a replacement DSP.
static bool smoke(Effect* e) {
    if (!(e->flags & (1<<4)) || !e->processReplacing ||
        e->numInputs < 1 || e->numOutputs < 1 ||
        e->numInputs > 16 || e->numOutputs > 16) {
        std::fprintf(stderr,"Unsupported replacing callback or channel layout\n");
        return false;
    }
    bool ok=true;
    for (int32_t rate : {44100,48000}) {
        for (int32_t block : {64,128,256,512}) {
            sampleRate=rate; blockSize=block;
            std::vector<std::vector<float>> in(e->numInputs,std::vector<float>(block));
            std::vector<std::vector<float>> out(e->numOutputs,std::vector<float>(block));
            std::vector<float*> ip,op;
            for(auto& c:in) ip.push_back(c.data());
            for(auto& c:out) op.push_back(c.data());
            e->dispatcher(e,10,0,0,nullptr,static_cast<float>(rate));
            e->dispatcher(e,11,0,block,nullptr,0);
            e->dispatcher(e,12,0,1,nullptr,0);
            double power=0, diff=0, peak=0;
            uint64_t nonfinite=0, count=0;
            // Four seconds; a harmonic-rich, deliberately detuned test tone.
            const int blocks=(4*rate+block-1)/block;
            for(int b=0;b<blocks;++b) {
                for(int i=0;i<block;++i) {
                    const double t=double(b*block+i)/rate;
                    const double phase=6.283185307179586*227.0*t;
                    const double fade=std::min(1.0,t*50.0);
                    const float x=static_cast<float>(fade*(0.17*std::sin(phase)+0.06*std::sin(2*phase)+0.025*std::sin(3*phase)));
                    for(auto& c:in)c[i]=x;
                }
                for(auto& c:out)std::fill(c.begin(),c.end(),0.0f);
                e->processReplacing(e,ip.data(),op.data(),block);
                for(const auto& c:out)for(int i=0;i<block;++i){
                    const double y=c[i];
                    if(!std::isfinite(y)){++nonfinite;continue;}
                    power+=y*y;
                    const double d=y-in[0][i];diff+=d*d;
                    peak=std::max(peak,std::abs(y));++count;
                }
            }
            e->dispatcher(e,12,0,0,nullptr,0);
            const double rms=count?std::sqrt(power/count):0;
            const double delta=count?std::sqrt(diff/count):0;
            const bool pass=nonfinite==0 && count>0 && rms>1e-8;
            std::printf("smoke rate=%d block=%d delay=%d rms=%g peak=%g delta=%g nonfinite=%llu result=%s\n",
                rate,block,e->initialDelay,rms,peak,delta,
                static_cast<unsigned long long>(nonfinite),pass?"PASS":"FAIL");
            ok=ok&&pass;
        }
    }
    return ok;
}
// Offline IPC certification worker; not yet a real-time DAW endpoint.
static int runWorker(const wchar_t* mapping, const wchar_t* dll) {
    using namespace apex::evo;
    HANDLE h=OpenFileMappingW(FILE_MAP_ALL_ACCESS,FALSE,mapping);
    if(!h) return 10;
    auto* m=static_cast<Shared*>(MapViewOfFile(h,FILE_MAP_ALL_ACCESS,0,0,sizeof(Shared)));
    if(!m){CloseHandle(h);return 11;}
    auto cleanup=[&]{UnmapViewOfFile(m);CloseHandle(h);};
    if(!valid(*m)){cleanup();return 12;}
    HMODULE module=nullptr; Effect* e=nullptr;
    bool opened=false, active=false;
    auto closePlugin=[&]{
        if(active)e->dispatcher(e,12,0,0,nullptr,0);
        if(opened)e->dispatcher(e,1,0,0,nullptr,0);
        if(module)FreeLibrary(module);
    };
    auto fail=[&](int code){InterlockedExchange(&m->workerStatus,-code);closePlugin();cleanup();return code;};
    sampleRate=static_cast<int32_t>(m->sampleRate);
    blockSize=static_cast<int32_t>(m->blockSize);
    if(dll){
        module=LoadLibraryExW(dll,nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
        if(!module)return fail(13);
        auto entry=reinterpret_cast<Entry>(GetProcAddress(module,"VSTPluginMain"));
        if(!entry)entry=reinterpret_cast<Entry>(GetProcAddress(module,"main"));
        if(!entry)return fail(14);
        e=entry(host);
        if(!e||e->magic!=0x56737450||!e->dispatcher)return fail(15);
        e->dispatcher(e,0,0,0,nullptr,0);opened=true;
        if(!(e->flags&(1<<4))||!e->processReplacing||e->numInputs<1||e->numInputs>2||
            e->numInputs!=e->numOutputs)return fail(16);
        e->dispatcher(e,10,0,0,nullptr,static_cast<float>(sampleRate));
        e->dispatcher(e,11,0,blockSize,nullptr,0);
        e->dispatcher(e,12,0,1,nullptr,0);active=true;
        m->inputChannels=static_cast<uint32_t>(e->numInputs);
        m->outputChannels=static_cast<uint32_t>(e->numOutputs);
        m->pluginDelay=static_cast<uint32_t>(std::max(0,e->initialDelay));
    }else{
        // Explicit test-only mode, never presented as pitch correction.
        m->inputChannels=m->outputChannels=2;m->pluginDelay=0;
    }
    InterlockedExchange(&m->workerStatus,1);
    uint32_t seq=0;
    while(InterlockedCompareExchange(&m->stopRequested,0,0)==0){
        auto* slot=claim(*m,seq);
        if(!slot){Sleep(1);continue;}
        int result=0;
        if(slot->channels!=m->inputChannels)result=-4;
        else {
            float* in[2]={slot->input[0],slot->input[1]};
            float* out[2]={slot->output[0],slot->output[1]};
            for(uint32_t c=0;c<slot->channels;++c)std::fill_n(out[c],slot->frames,0.0f);
            if(e)e->processReplacing(e,in,out,static_cast<int32_t>(slot->frames));
            else for(uint32_t c=0;c<slot->channels;++c)
                for(uint32_t i=0;i<slot->frames;++i)out[c][i]=in[c][i]*0.5f;
            for(uint32_t c=0;c<slot->channels;++c)
                for(uint32_t i=0;i<slot->frames;++i)if(!std::isfinite(out[c][i]))result=-5;
        }
        finish(*slot,result);++seq;
    }
    closePlugin();InterlockedExchange(&m->workerStatus,2);cleanup();return 0;
}
int wmain(int argc, wchar_t** argv) {
    if(argc==3 && std::wcscmp(argv[1],L"--bridge-test")==0)return runWorker(argv[2],nullptr);
    if(argc==4 && std::wcscmp(argv[1],L"--bridge")==0)return runWorker(argv[2],argv[3]);
    if(argc != 2 && !(argc==3 && std::wcscmp(argv[2],L"--smoke")==0)) { std::fprintf(stderr,"Usage: evo_probe.exe <installed licensed VST2 DLL> [--smoke]\n"); return 2; }
    HMODULE module = LoadLibraryExW(argv[1],nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    if(!module) { std::fprintf(stderr,"LoadLibraryExW failed: %lu\n",GetLastError()); return 3; }
    auto entry = reinterpret_cast<Entry>(GetProcAddress(module,"VSTPluginMain"));
    if(!entry) entry = reinterpret_cast<Entry>(GetProcAddress(module,"main"));
    if(!entry) { FreeLibrary(module); return 4; }
    auto* e = entry(host);
    if(!e || e->magic != 0x56737450 || !e->dispatcher) {
        std::fprintf(stderr,"Invalid or unavailable VST effect. Check installation and licensing.\n");
        FreeLibrary(module); return 5;
    }
    e->dispatcher(e,0,0,0,nullptr,0); // effOpen
    auto close = [&]{ e->dispatcher(e,1,0,0,nullptr,0); FreeLibrary(module); };
    if(e->numParams<0 || e->numParams>4096 || e->numInputs<0 || e->numOutputs<0) { close(); return 6; }
    std::array<char,256> name{};
    e->dispatcher(e,45,0,0,name.data(),0); // effGetEffectName
    name.back()=0;
    std::printf("effect=%s\nprograms=%d\nparameters=%d\ninputs=%d\noutputs=%d\nflags=0x%x\nreported_initial_delay=%d\n",name.data(),e->numPrograms,e->numParams,e->numInputs,e->numOutputs,static_cast<unsigned>(e->flags),e->initialDelay);
    for(int32_t i=0;i<e->numParams;++i) {
        std::array<char,256> param{};
        e->dispatcher(e,8,i,0,param.data(),0); // effGetParamName
        param.back()=0;
        const float v=e->getParameter ? e->getParameter(e,i) : 0.0f;
        std::printf("parameter[%d]=%s value=%g\n",i,param.data(),static_cast<double>(v));
    }
    const bool passed=argc==2 || smoke(e);
    close();
    return passed?0:7;
}

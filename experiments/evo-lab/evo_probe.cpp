// Independent VST2 interoperability probe. No proprietary SDK or DSP code.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <cstdint>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <array>
#include <cmath>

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
static intptr_t __cdecl host(Effect*, int32_t opcode, int32_t, intptr_t, void* ptr, float) {
    switch(opcode) {
        case 1: return 2400; // audioMasterVersion
        case 16: return 44100; // audioMasterGetSampleRate
        case 17: return 256; // audioMasterGetBlockSize
        case 23: return 4; // audioMasterGetCurrentProcessLevel: offline
        case 32: if(ptr) std::memcpy(ptr,"APEX",5); return ptr ? 1 : 0;
        case 33: if(ptr) std::memcpy(ptr,"APEX EVO Lab",13); return ptr ? 1 : 0;
        case 34: return 1000;
        default: return 0;
    }
}
int wmain(int argc, wchar_t** argv) {
    if(argc != 2) { std::fprintf(stderr,"Usage: evo_probe.exe <installed licensed VST2 DLL>\n"); return 2; }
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
    close();
    return 0;
}

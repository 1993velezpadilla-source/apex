#include "bridge_protocol.h"
#include <cstdio>
#include <cwchar>
#include <string>
#include <filesystem>
#include <cmath>
#include <algorithm>
#include <new>

using namespace apex::evo;
struct Session {
    HANDLE mapping=nullptr, process=nullptr, job=nullptr;
    Shared* shared=nullptr;
    ~Session(){
        if(shared)InterlockedExchange(&shared->stopRequested,1);
        if(process){
            if(WaitForSingleObject(process,2000)==WAIT_TIMEOUT){
                TerminateProcess(process,99);WaitForSingleObject(process,2000);
            }
            CloseHandle(process);
        }
        if(job)CloseHandle(job);
        if(shared)UnmapViewOfFile(shared);
        if(mapping)CloseHandle(mapping);
    }
};
// Windows command-line quoting, including backslashes before embedded quotes.
static std::wstring quote(const std::wstring& s){
    std::wstring r=L"\""; size_t slashes=0;
    for(wchar_t c:s){
        if(c==L'\\'){++slashes;continue;}
        r.append(c==L'"'?2*slashes+1:slashes,L'\\');slashes=0;r+=c;
    }
    r.append(2*slashes,L'\\');r+=L'"';return r;
}
static bool running(HANDLE p){return WaitForSingleObject(p,0)==WAIT_TIMEOUT;}
int wmain(int argc,wchar_t** argv){
    if(argc!=3){std::fprintf(stderr,"Usage: bridge_client <Win32 evo_probe.exe> <--test or installed DLL path>\n");return 2;}
    const bool test=std::wcscmp(argv[2],L"--test")==0;
    Session s;
    const std::wstring name=L"Local\\ApexEvoLab-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64());
    s.mapping=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,0,sizeof(Shared),name.c_str());
    if(!s.mapping||GetLastError()==ERROR_ALREADY_EXISTS)return 3;
    void* view=MapViewOfFile(s.mapping,FILE_MAP_ALL_ACCESS,0,0,sizeof(Shared));
    if(!view)return 4;
    s.shared=new(view) Shared{};
    if(!initialize(*s.shared,44100,256))return 5;
    const auto exe=std::filesystem::absolute(argv[1]).wstring();
    auto cmd=quote(exe)+(test?L" --bridge-test ":L" --bridge ")+quote(name);
    if(!test)cmd+=L" "+quote(std::filesystem::absolute(argv[2]).wstring());
    // Fail closed if we cannot own the worker lifetime.
    s.job=CreateJobObjectW(nullptr,nullptr);
    if(!s.job)return 6;
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limit{};
    limit.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if(!SetInformationJobObject(s.job,JobObjectExtendedLimitInformation,&limit,sizeof(limit)))return 6;
    STARTUPINFOW si{};si.cb=sizeof(si);PROCESS_INFORMATION pi{};
    if(!CreateProcessW(exe.c_str(),cmd.data(),nullptr,nullptr,FALSE,CREATE_SUSPENDED,nullptr,nullptr,&si,&pi))return 7;
    s.process=pi.hProcess;
    if(!AssignProcessToJobObject(s.job,s.process)||ResumeThread(pi.hThread)==DWORD(-1)){
        TerminateProcess(s.process,98);CloseHandle(pi.hThread);return 8;
    }
    CloseHandle(pi.hThread);
    auto* m=s.shared;
    const auto readyDeadline=GetTickCount64()+10000;
    LONG status=0;
    while((status=InterlockedCompareExchange(&m->workerStatus,0,0))==0 &&
        running(s.process)&&GetTickCount64()<readyDeadline)Sleep(1);
    if(status!=1||m->inputChannels<1||m->inputChannels>2||m->inputChannels!=m->outputChannels){
        std::fprintf(stderr,"Worker unavailable, status=%ld. Check plugin installation/license.\n",status);return 9;
    }
    std::printf("worker_ready channels=%u delay=%u mode=%s\n",m->inputChannels,m->pluginDelay,test?"transport-test":"original-dll");
    float a[256]{},b[256]{},oa[256]{},ob[256]{};
    const float* in[]={a,b};float* out[]={oa,ob};
    double power=0;ULONGLONG worst=0;
    const uint32_t blocks=test?64:512;
    for(uint32_t seq=0;seq<blocks;++seq){
        for(uint32_t i=0;i<256;++i){
            const double t=double(seq*256+i)/44100.0;
            a[i]=float(0.2*std::sin(6.283185307179586*227*t)*std::min(1.0,t*50.0));
            b[i]=-a[i];
        }
        const auto start=GetTickCount64();
        if(!submit(*m,seq,in,m->inputChannels,256))return 10;
        auto& slot=m->slots[seq%slotCount];
        while(InterlockedCompareExchange(&slot.state,0,0)!=Done &&
            running(s.process)&&GetTickCount64()-start<2000)Sleep(1);
        if(!collect(*m,seq,out,m->outputChannels,256)){
            std::fprintf(stderr,"Failed or late block %u\n",seq);return 11;
        }
        worst=std::max(worst,GetTickCount64()-start);
        for(uint32_t c=0;c<m->outputChannels;++c)for(uint32_t i=0;i<256;++i){
            const float y=out[c][i];if(!std::isfinite(y))return 12;
            if(test&&y!=in[c][i]*0.5f)return 13;
            power+=double(y)*y;
        }
    }
    if(power<=0)return 14;
    InterlockedExchange(&m->stopRequested,1);
    if(WaitForSingleObject(s.process,5000)!=WAIT_OBJECT_0)return 15;
    DWORD exitCode=1;
    if(!GetExitCodeProcess(s.process,&exitCode)||exitCode!=0)return 16;
    std::printf("PASS %u blocks; worst offline polling round trip %llu ms (not real-time latency)\n",blocks,static_cast<unsigned long long>(worst));
    return 0;
}

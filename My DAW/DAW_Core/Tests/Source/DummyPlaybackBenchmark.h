#pragma once
// Explicit test executable mode only. No physical device, no shipping changes.
// Pacing drives the production engine/master/control-room path, not the GUI
// application's hardware callback. No experimental routing activation.
#include "../../Source/AudioEngineCore/AudioEngine.h"
#include "../../Source/MasterCore/MasterBusEngine.h"
#include "../../Source/MonitorCore/ControlRoomEngine.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <iostream>
#include <thread>
#include <vector>
#include <array>
#include <cstring>
#if JUCE_WINDOWS
#include <windows.h>
#include <psapi.h>
#endif

namespace ApexDummyBenchmark {
inline bool verifyPanRamp()
{
    using Core=DAW::SoundEngine::ApexClipGainFadeCore;
    std::array<float,8192> l{},r{},refL{},refR{};
    constexpr std::array<float,7> pans{{-1.0f,-0.73f,-0.0f,0.0f,0.11f,0.83f,1.0f}};
    long long checks=0;
    for(double rate : {44100.0,48000.0,96000.0})
    for(bool baked : {false,true})
    for(float initial : pans)
    for(float target : pans)
    for(int count : {0,1,16,64,512,8192})
    {
        float a=initial, b=initial;
        const float coeff=float(1.0-std::exp(-1.0/juce::jmax(1.0,rate*0.005)));
        for(int i=0;i<count;++i)
        {
            b+=(target-b)*coeff;
            Core::panGains(b,baked,refL[i],refR[i]);
        }
        Core::panRamp(a,target,coeff,baked,l.data(),r.data(),count);
        if(std::memcmp(&a,&b,sizeof(float)) ||
           std::memcmp(l.data(),refL.data(),size_t(count)*sizeof(float)) ||
           std::memcmp(r.data(),refR.data(),size_t(count)*sizeof(float)))
            return false;
        checks+=1+2LL*count;
    }
    std::cout<<"[RC7.9-PAN] bit_exact_values="<<checks<<" PASS"<<std::endl;
    return true;
}
inline void memoryStage(int n,const char* stage)
{
#if JUCE_WINDOWS
    using Fn=BOOL (WINAPI*)(HANDLE,PPROCESS_MEMORY_COUNTERS,DWORD);
    auto fn=reinterpret_cast<Fn>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"),"K32GetProcessMemoryInfo"));
    PROCESS_MEMORY_COUNTERS_EX m{};
    m.cb=sizeof(m);
    if(fn && fn(GetCurrentProcess(),reinterpret_cast<PPROCESS_MEMORY_COUNTERS>(&m),sizeof(m)))
        std::cout<<"[RC7.9-MEM] tracks="<<n<<" stage="<<stage<<" rss_bytes="<<m.WorkingSetSize<<" private_bytes="<<m.PrivateUsage<<std::endl;
    else
        std::cout<<"[RC7.9-MEM] tracks="<<n<<" stage="<<stage<<" unavailable=1"<<std::endl;
#else
    juce::ignoreUnused(n,stage);
#endif
}
inline int run(const juce::File& wav)
{
    if(!verifyPanRamp()) return 6;
    using Clock=std::chrono::steady_clock;
    constexpr int rate=44100, quantum=512, blocks=516;
    const double period=double(quantum)/rate;
    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader(formats.createReaderFor(wav));
    if(!reader || reader->sampleRate!=rate || reader->lengthInSamples!=rate*12 || reader->numChannels!=1)
        return 2;
    for(int n : {1,8,16,32,64,128})
    {
        DAW::ApplicationState state;
        DAW::TransportController transport(state);
        DAW::TrackManager tracks;
        DAW::ClipManager clips;
        DAW::RoutingGraph routing;
        DAW::AudioFileManager files;
        DAW::AudioEngine engine;
        DAW::MasterBusEngine master;
        DAW::ControlRoomEngine control;
        memoryStage(n,"constructed");
        tracks.createMasterTrack();
        routing.addNode("master",DAW::RoutingNodeType::Master);
        for(int i=0;i<n;++i)
        {
            auto* track=tracks.createTrack("Dummy "+juce::String(i));
            if(!track) return 3;
            track->setVolume(1.0f);
            track->setPan(0.0f);
            if(!routing.addNode("n"+juce::String(i),DAW::RoutingNodeType::Track,track->getID())) return 3;
            auto* clip=clips.createAudioClip("input",wav);
            if(!clip) return 3;
            clip->setTrackID(track->getID());
            clip->setStartPosition(0);
            clip->setLength(rate*12);
            if(!files.loadForClip(clip->getID(),wav,false).success) return 4;
        }
        routing.publishSnapshotOnly();
        engine.setSubsystems(&tracks,&clips,&transport,&routing,&files);
        master.bindMasterTrack(tracks.getMasterTrack());
        memoryStage(n,"session_loaded");
        engine.prepare(rate,quantum);
        memoryStage(n,"engine_prepared");
        master.prepare(rate,quantum);
        control.prepare(rate,quantum);
        memoryStage(n,"master_control_prepared");
        juce::AudioBuffer<float> output(2,8192);
        juce::AudioSourceChannelInfo active(&output,0,quantum);
        std::vector<double> us;
        us.reserve(blocks);
        double peak=0.0;
        int overruns=0,late=0,nonfinite=0,deadlineMisses=0;
        double engineUs=0,masterUs=0,controlUs=0,maxStartLateUs=0;
        transport.setPosition(0);
        transport.play();
        std::cout<<"[APEX-DUMMY-BEGIN] tracks="<<n<<std::endl;
        const auto start=Clock::now();
        auto target=start;
        for(int b=0;b<blocks;++b)
        {
            target=start+std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(b*period));
            std::this_thread::sleep_until(target);
            const auto before=Clock::now();
            if(std::chrono::duration<double>(before-target).count()>period) ++late;
            maxStartLateUs=std::max(maxStartLateUs,std::chrono::duration<double,std::micro>(before-target).count());
            engine.process(active);
            const auto e=Clock::now();
            master.processBlock(output.getWritePointer(0),output.getWritePointer(1),quantum);
            const auto m=Clock::now();
            control.processBlock(active);
            const auto after=Clock::now();
            engineUs+=std::chrono::duration<double,std::micro>(e-before).count();
            masterUs+=std::chrono::duration<double,std::micro>(m-e).count();
            controlUs+=std::chrono::duration<double,std::micro>(after-m).count();
            if(std::chrono::duration<double>(after-target).count()>period) ++deadlineMisses;
            const double elapsed=std::chrono::duration<double>(after-before).count();
            us.push_back(elapsed*1e6);
            if(elapsed>period) ++overruns;
            for(int c=0;c<2;++c)
                for(int s=0;s<quantum;++s)
                {
                    const auto v=output.getSample(c,s);
                    if(!std::isfinite(v)) ++nonfinite;
                    else peak=std::max(peak,double(std::abs(v)));
                }
            // Fixed timeline. Late callbacks are measured, never concealed by reanchoring.
            // No dropped blocks; backlog may execute without sleeping.
        }
        const auto wall=std::chrono::duration<double>(Clock::now()-start).count();
        std::cout<<"[APEX-DUMMY-END] tracks="<<n<<std::endl;
        memoryStage(n,"playback_complete");
        std::cout<<"[RC7.9-STAGES] tracks="<<n<<" engine_mean_us="<<engineUs/blocks<<" master_mean_us="<<masterUs/blocks<<" control_mean_us="<<controlUs/blocks<<" absolute_deadline_misses="<<deadlineMisses<<" max_start_late_us="<<maxStartLateUs<<std::endl;
        const auto frames=static_cast<long long>(transport.getPosition());
        transport.stop();
        engine.releaseResources();
        memoryStage(n,"engine_released");
        std::sort(us.begin(),us.end());
        const auto pct=[&](double q){return us[static_cast<size_t>(q*(us.size()-1))];};
        std::cout<<"[APEX-DUMMY] tracks="<<n<<" fx=0 rate="<<rate<<" block="<<quantum
                 <<" callbacks="<<blocks<<" frames="<<frames<<" wall_seconds="<<wall
                 <<" transport_seconds="<<double(frames)/rate<<" peak="<<peak
                 <<" p50_us="<<pct(.50)<<" p95_us="<<pct(.95)<<" p99_us="<<pct(.99)
                 <<" engine_overruns="<<overruns<<" late_starts="<<late<<" nonfinite="<<nonfinite<<std::endl;
        if(frames!=static_cast<long long>(blocks)*quantum || peak<=0.0 || nonfinite!=0) return 5;
    }
    std::cout<<"APEX DUMMY ENGINE PLAYBACK PASS (not physical device or full application callback)"<<std::endl;
    return 0;
}
}

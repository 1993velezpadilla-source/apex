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
#include <future>
#include <utility>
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
// Isolated owner-thread preparation; retain all groups simultaneously to
// avoid freeing one group's heap into the allocator before measuring the next.
inline void isolatePrewarmMemory()
{
    constexpr int n=128;
    constexpr double rate=44100.0;
    constexpr int block=512;
    std::vector<std::unique_ptr<ArrangementEditor::PitchSmootherCore>> smooth;
    std::vector<std::unique_ptr<ArrangementEditor::ClipIndependentPitchCore>> pitch;
    std::vector<std::unique_ptr<ArrangementEditor::TimePitchDSPCore>> timePitch;
    std::vector<std::unique_ptr<APEX::TapeStop::ProcessorCore>> tape;
    smooth.reserve(n); pitch.reserve(n); timePitch.reserve(n); tape.reserve(n);
    memoryStage(n,"isolated_begin");
    for(int i=0;i<n;++i)
    {
        auto x=std::make_unique<ArrangementEditor::PitchSmootherCore>();
        x->prepare(rate,0.050); smooth.push_back(std::move(x));
    }
    memoryStage(n,"isolated_smoother");
    for(int i=0;i<n;++i)
    {
        auto x=std::make_unique<ArrangementEditor::ClipIndependentPitchCore>();
        x->prepare(rate,block,2); pitch.push_back(std::move(x));
    }
    memoryStage(n,"isolated_independent_pitch");
    for(int i=0;i<n;++i)
    {
        auto x=std::make_unique<ArrangementEditor::TimePitchDSPCore>();
        x->prepare(rate,block); timePitch.push_back(std::move(x));
    }
    memoryStage(n,"isolated_time_pitch");
    for(int i=0;i<n;++i)
    {
        auto x=std::make_unique<APEX::TapeStop::ProcessorCore>();
        x->prepare(rate,block,2); tape.push_back(std::move(x));
    }
    memoryStage(n,"isolated_tape_stop");
    std::cout<<"[RC7.10-PREWARM] smoother="<<smooth.size()<<" independent_pitch="<<pitch.size()
             <<" time_pitch="<<timePitch.size()<<" tape_stop="<<tape.size()<<std::endl;
}
// ABBA microbenchmark in the same process: compare original loop versus fast
// path on identical changing and stable pan cases. Volatile output sink prevents
// dead-code elimination; this is a kernel test, not a DAW speed measurement.
inline void comparePanKernels()
{
    using Clock=std::chrono::steady_clock;
    using Core=DAW::SoundEngine::ApexClipGainFadeCore;
    constexpr int count=512, iterations=16384;
    std::array<float,count> l{},r{};
    volatile float sink=0;
    const float coeff=float(1.0-std::exp(-1.0/(44100.0*0.005)));
    for(bool moving : {false,true})
    for(bool fast : {false,true,true,false})
    {
        const auto begin=Clock::now();
        for(int i=0;i<iterations;++i)
        {
            const float target=float(i%101-50)/50.0f;
            float smoothed=moving ? -target : target;
            if(fast) Core::panRamp(smoothed,target,coeff,false,l.data(),r.data(),count);
            else for(int j=0;j<count;++j)
            {
                smoothed+=(target-smoothed)*coeff;
                Core::panGains(smoothed,false,l[j],r[j]);
            }
            sink=sink+l[(i*17)%count]+r[(i*31)%count]+smoothed;
        }
        const auto elapsed=std::chrono::duration<double,std::micro>(Clock::now()-begin).count();
        std::cout<<"[RC7.10-PAN-ABBA] moving="<<moving<<" fast="<<fast
                 <<" mean_block_us="<<elapsed/iterations<<" sink="<<sink<<std::endl;
    }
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
    std::vector<float> referencePcm, candidatePcm;
    referencePcm.reserve(2ULL*blocks*quantum);
    candidatePcm.reserve(2ULL*blocks*quantum);
    for(int mode : {0,1})
    for(int n : {1,8,16,32,64,128})
    {
        const bool dryAdmission=mode==1;
        if(dryAdmission && n!=128) continue;
#if !APEX_ENABLE_TEST_HOOKS
        if(dryAdmission) continue;
#endif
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
#if APEX_ENABLE_TEST_HOOKS
        engine.setImmutableDryFixtureAdmissionForTests(dryAdmission);
#endif
        engine.prepare(rate,quantum);
        const auto preparedResources=engine.getClipResourceCountsForTesting();
        if(dryAdmission && (preparedResources[2] || preparedResources[3] || preparedResources[5])) return 7;
        if(dryAdmission) memoryStage(n,"dry_admission_prepared");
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
        if(!dryAdmission) std::cout<<"[APEX-DUMMY-BEGIN] tracks="<<n<<std::endl;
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
                    if(n==128) (dryAdmission ? candidatePcm : referencePcm).push_back(v);
                    if(!std::isfinite(v)) ++nonfinite;
                    else peak=std::max(peak,double(std::abs(v)));
                }
            // Fixed timeline. Late callbacks are measured, never concealed by reanchoring.
            // No dropped blocks; backlog may execute without sleeping.
        }
        const auto wall=std::chrono::duration<double>(Clock::now()-start).count();
        if(!dryAdmission) std::cout<<"[APEX-DUMMY-END] tracks="<<n<<std::endl;
        memoryStage(n,"playback_complete");
        std::cout<<"[RC7.9-STAGES] tracks="<<n<<" engine_mean_us="<<engineUs/blocks<<" master_mean_us="<<masterUs/blocks<<" control_mean_us="<<controlUs/blocks<<" absolute_deadline_misses="<<deadlineMisses<<" max_start_late_us="<<maxStartLateUs<<std::endl;
        const auto frames=static_cast<long long>(transport.getPosition());
        if(dryAdmission)
        {
            const auto resources=engine.getClipResourceCountsForTesting();
            std::cout<<"[RC7.11-OWNERSHIP] time_pitch="<<resources[2]<<" independent_pitch="<<resources[3]<<" tape_stop="<<resources[5]<<std::endl;
            if(resources[2] || resources[3] || resources[5]) return 8;
            if(referencePcm.size()!=candidatePcm.size()+2ULL*384*quantum ||
               candidatePcm.size()!=2ULL*blocks*quantum ||
               std::memcmp(referencePcm.data(),candidatePcm.data(),candidatePcm.size()*sizeof(float))) return 9;
            memoryStage(n,"dry_admission_playback");
            std::cout<<"[RC7.11-DRY] bit_exact_pcm="<<candidatePcm.size()
                     <<" heavy_cores=0 wall_seconds="<<wall<<" overruns="<<overruns
                     <<" absolute_deadline_misses="<<deadlineMisses<<" PASS"<<std::endl;
        }
        // Capture a fixed reference horizon with the same uninterrupted graph.
        if(!dryAdmission && n==128)
        {
            for(int k=0;k<384;++k)
            {
                engine.process(active);
                master.processBlock(output.getWritePointer(0),output.getWritePointer(1),quantum);
                control.processBlock(active);
                for(int ch=0;ch<2;++ch)
                    for(int sample=0;sample<quantum;++sample)
                        referencePcm.push_back(output.getSample(ch,sample));
            }
        }
        if(!dryAdmission) transport.stop();
#if APEX_ENABLE_TEST_HOOKS
        if(dryAdmission)
        {
            // The fixture is the sole callback owner; no callback is active here.
            const auto& all=clips.getAllClips();
            if(all.isEmpty()) return 10;
            const auto id=all[0]->getID();
            if(engine.admitClipDSPAfterDrainForTests(id,false,true,true,true)) return 11;
            size_t pcmCursor=candidatePcm.size();
            const auto verifyConcurrentPCM = [&]() {
                for(int ch=0;ch<2;++ch)
                    for(int sample=0;sample<quantum;++sample)
                    {
                        const float v=output.getSample(ch,sample);
                        if(pcmCursor>=referencePcm.size() ||
                           std::memcmp(&v,&referencePcm[pcmCursor],sizeof(float))) return false;
                        ++pcmCursor;
                    }
                return true;
            };
            // RC7.15: isolated worker, no engine access during preparation.
            const auto epoch=engine.getDetachedDspEpochForTests();
            auto future = std::async(std::launch::async, [rate, quantum, epoch] {
                const auto start = Clock::now();
                auto prepared = decltype(engine)::prepareDetachedClipDSPForTests(rate, quantum, epoch);
                const auto elapsed = std::chrono::duration<double,std::micro>(Clock::now()-start).count();
                return std::make_pair(std::move(prepared), elapsed);
            });
            // Keep the production engine advancing while the detached worker
            // owns its private cores. No engine state is shared with the worker.
            const auto concurrentStart = transport.getPosition();
            int concurrentBlocks = 0;
            std::vector<double> concurrentUs;
            concurrentUs.reserve(64);
            const double deadlineUs = 1.0e6 * quantum / rate;
            int concurrentMisses = 0;
            do
            {
                const auto callbackStart = Clock::now();
                engine.process(active);
                master.processBlock(output.getWritePointer(0),output.getWritePointer(1),quantum);
                control.processBlock(active);
                if(!verifyConcurrentPCM()) return 30;
                const auto callbackUs = std::chrono::duration<double,std::micro>(Clock::now()-callbackStart).count();
                concurrentUs.push_back(callbackUs);
                if(callbackUs > deadlineUs) ++concurrentMisses;
                for(int ch=0;ch<2;++ch)
                    for(int sample=0;sample<quantum;++sample)
                        if(!std::isfinite(output.getSample(ch,sample))) return 24;
                ++concurrentBlocks;
            }
            while(concurrentBlocks < 64 &&
                  future.wait_for(std::chrono::seconds(0)) != std::future_status::ready);
            if(transport.getPosition()!=concurrentStart+concurrentBlocks*quantum) return 25;
            const bool readyBeforeJoin = future.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
            // RC7.15.3: a not-ready result never grants admission.
            // Continue dry playback for a bounded additional horizon.
            int deferredBlocks = 0;
            while(future.wait_for(std::chrono::seconds(0)) != std::future_status::ready &&
                  deferredBlocks < 256)
            {
                engine.process(active);
                master.processBlock(output.getWritePointer(0),output.getWritePointer(1),quantum);
                control.processBlock(active);
                if(!verifyConcurrentPCM()) return 30;
                for(int ch=0;ch<2;++ch)
                    for(int sample=0;sample<quantum;++sample)
                        if(!std::isfinite(output.getSample(ch,sample))) return 27;
                ++deferredBlocks;
            }
            if(transport.getPosition()!=concurrentStart+(concurrentBlocks+deferredBlocks)*quantum) return 28;
            const bool readyForAdmission = future.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
            std::cout<<"[RC7.15.3-DEFER] blocks="<<deferredBlocks
                     <<" ready="<<readyForAdmission<<" transport_continuous=1"<<std::endl;
            if(!readyForAdmission)
            {
                // Fixture teardown may wait, but admission must not.
                transport.stop();
                future.wait();
                return 29;
            }
            const auto joinStart = Clock::now();
            auto detached = future.get();
            const auto joinUs = std::chrono::duration<double,std::micro>(Clock::now()-joinStart).count();
            if(concurrentUs.size()!=static_cast<size_t>(concurrentBlocks)) return 26;
            std::sort(concurrentUs.begin(),concurrentUs.end());
            const auto concurrentPct = [&](double q) { return concurrentUs[static_cast<size_t>(q*(concurrentUs.size()-1))]; };
            std::cout<<"[RC7.15.2-DEADLINE] budget_us="<<deadlineUs
                     <<" p50_us="<<concurrentPct(.50)<<" p95_us="<<concurrentPct(.95)
                     <<" p99_us="<<concurrentPct(.99)<<" max_us="<<concurrentUs.back()
                     <<" misses="<<concurrentMisses<<" join_us="<<joinUs
                     <<" ready_before_join="<<readyBeforeJoin<<std::endl;
            std::cout<<"[RC7.15.1-CONCURRENT] blocks="<<concurrentBlocks
                     <<" ready_before_join="<<readyBeforeJoin
                     <<" finite=1 transport_continuous=1 PASS"<<std::endl;
            if(engine.adoptDetachedClipDSPForTests(id,false,detached.first)) return 21;
            detached.first.epoch=epoch-1;
            if(engine.adoptDetachedClipDSPForTests(id,true,detached.first)) return 35;
            if(!detached.first.pitch || !detached.first.timePitch || !detached.first.tape) return 36;
            detached.first.epoch=epoch;
            std::cout<<"[RC7.15.6-EPOCH] stale_rejected=1 ownership_retained=1 PASS"<<std::endl;
            if(!detached.first.pitch || !detached.first.timePitch || !detached.first.tape) return 22;
            const auto prepStart=Clock::now();
            if(!engine.admitClipDSPAfterDrainForTests(id,true,true,false,false)) return 12;
            auto counts=engine.getClipResourceCountsForTesting();
            if(counts[2]!=0 || counts[3]!=1 || counts[5]!=0) return 13;
            const auto adoptStart=Clock::now();
            if(!engine.adoptDetachedClipDSPForTests(id,true,detached.first)) return 14;
            const auto adoptUs=std::chrono::duration<double,std::micro>(Clock::now()-adoptStart).count();
            if(!detached.first.pitch || detached.first.timePitch || detached.first.tape) return 23;
            // RC7.15.5: a partially consumed bundle cannot be replayed.
            const auto ownershipBeforeReplay=engine.getClipResourceCountsForTesting();
            if(engine.adoptDetachedClipDSPForTests(id,true,detached.first)) return 31;
            const auto ownershipAfterReplay=engine.getClipResourceCountsForTesting();
            if(ownershipBeforeReplay[2]!=ownershipAfterReplay[2] ||
               ownershipBeforeReplay[3]!=ownershipAfterReplay[3] ||
               ownershipBeforeReplay[5]!=ownershipAfterReplay[5]) return 32;
            auto wrongRate=decltype(engine)::prepareDetachedClipDSPForTests(rate+1000,quantum,epoch);
            if(engine.adoptDetachedClipDSPForTests(id,true,wrongRate)) return 33;
            if(!wrongRate.pitch || !wrongRate.timePitch || !wrongRate.tape) return 34;
            std::cout<<"[RC7.15.5-OWNERSHIP] replay_rejected=1 stale_rate_rejected=1 retained_on_rejection=1 PASS"<<std::endl;
            std::cout<<"[RC7.15-DETACHED] worker_us="<<detached.second<<" adopt_us="<<adoptUs<<" rejected_undrained=1 ownership_transfer=1 PASS"<<std::endl;
            if(!engine.admitClipDSPAfterDrainForTests(id,true,true,true,true)) return 15;
            counts=engine.getClipResourceCountsForTesting();
            if(counts[2]!=1 || counts[3]!=1 || counts[5]!=1) return 16;
            std::cout<<"[RC7.14-PREP-COST] total_us="<<std::chrono::duration<double,std::micro>(Clock::now()-prepStart).count()<<std::endl;
            // Resume the same transport timeline with admitted but inactive cores.
            const auto beforeResume=transport.getPosition();
            const auto admissionStart=Clock::now();
            if(!transport.isPlaying()) return 17;
            for(int k=0;k<64;++k)
            {
                engine.process(active);
                master.processBlock(output.getWritePointer(0),output.getWritePointer(1),quantum);
                control.processBlock(active);
                if(!verifyConcurrentPCM()) return 30;
                for(int ch=0;ch<2;++ch)
                    for(int s=0;s<quantum;++s)
                        if(!std::isfinite(output.getSample(ch,s))) return 18;
            }
            if(transport.getPosition()!=beforeResume+64*quantum) return 19;
            const auto resumeUs=std::chrono::duration<double,std::micro>(Clock::now()-admissionStart).count();
            counts=engine.getClipResourceCountsForTesting();
            if(counts[2]!=1 || counts[3]!=1 || counts[5]!=1) return 20;
            std::cout<<"[RC7.15.4-PCM] bit_exact_values="<<pcmCursor-candidatePcm.size()<<" PASS"<<std::endl;
            std::cout<<"[RC7.14-RESUME-COST] blocks=64 mean_us="<<resumeUs/64<<std::endl;
            std::cout<<"[RC7.13-RESUME] active_transport=1 frames="<<64*quantum<<" ownership_stable=1 finite=1 PASS"<<std::endl;
            std::cout<<"[RC7.12-ADMISSION] rejected_undrained=1 selective=1 idempotent=1 PASS"<<std::endl;
        }
#endif
        transport.stop();
        engine.releaseResources();
        memoryStage(n,"engine_released");
        std::sort(us.begin(),us.end());
        const auto pct=[&](double q){return us[static_cast<size_t>(q*(us.size()-1))];};
        std::cout<<(dryAdmission?"[RC7.11-DRY-TIMING] tracks=":"[APEX-DUMMY] tracks=")<<n<<" fx=0 rate="<<rate<<" block="<<quantum
                 <<" callbacks="<<blocks<<" frames="<<frames<<" wall_seconds="<<wall
                 <<" transport_seconds="<<double(frames)/rate<<" peak="<<peak
                 <<" p50_us="<<pct(.50)<<" p95_us="<<pct(.95)<<" p99_us="<<pct(.99)
                 <<" engine_overruns="<<overruns<<" late_starts="<<late<<" nonfinite="<<nonfinite<<std::endl;
        if(frames!=static_cast<long long>(blocks)*quantum || peak<=0.0 || nonfinite!=0) return 5;
    }
    // Separate unpaced matrix: preserve existing paced REAPER comparison contract.
    for(int q : {64,128,256,512})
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
        tracks.createMasterTrack();
        routing.addNode("master",DAW::RoutingNodeType::Master);
        for(int i=0;i<n;++i)
        {
            auto* track=tracks.createTrack("Stress "+juce::String(i));
            if(!track) return 37;
            track->setVolume(1.0f); track->setPan(0.0f);
            if(!routing.addNode("n"+juce::String(i),DAW::RoutingNodeType::Track,track->getID())) return 37;
            auto* clip=clips.createAudioClip("input",wav);
            if(!clip) return 37;
            clip->setTrackID(track->getID()); clip->setStartPosition(0); clip->setLength(rate*12);
            if(!files.loadForClip(clip->getID(),wav,false).success) return 38;
        }
        routing.publishSnapshotOnly();
        engine.setSubsystems(&tracks,&clips,&transport,&routing,&files);
        master.bindMasterTrack(tracks.getMasterTrack());
#if APEX_ENABLE_TEST_HOOKS
        engine.setImmutableDryFixtureAdmissionForTests(true);
#endif
        engine.prepare(rate,q); master.prepare(rate,q); control.prepare(rate,q);
        juce::AudioBuffer<float> output(2,8192);
        juce::AudioSourceChannelInfo active(&output,0,q);
        std::vector<double> timings; timings.reserve(256);
        int misses=0; double peak=0;
        int firstMiss=-1, worstBlock=-1; double worstUs=0, firstBlockUs=0;
        double engineTotal=0, masterTotal=0, controlTotal=0;
        double engineMax=0, masterMax=0, controlMax=0;
        const double budget=1e6*q/rate;
        transport.setPosition(0); transport.play();
        for(int k=0;k<256;++k)
        {
            const auto t=Clock::now();
            engine.process(active);
            const auto e=Clock::now();
            master.processBlock(output.getWritePointer(0),output.getWritePointer(1),q);
            const auto m=Clock::now();
            control.processBlock(active);
            const auto end=Clock::now();
            const double eu=std::chrono::duration<double,std::micro>(e-t).count();
            const double mu=std::chrono::duration<double,std::micro>(m-e).count();
            const double cu=std::chrono::duration<double,std::micro>(end-m).count();
            engineTotal+=eu; masterTotal+=mu; controlTotal+=cu;
            engineMax=std::max(engineMax,eu); masterMax=std::max(masterMax,mu); controlMax=std::max(controlMax,cu);
            const auto elapsed=std::chrono::duration<double,std::micro>(end-t).count();
            timings.push_back(elapsed);
            if(k==0) firstBlockUs=elapsed;
            if(elapsed>worstUs) { worstUs=elapsed; worstBlock=k; }
            if(elapsed>budget)
            {
                if(firstMiss<0) firstMiss=k;
                ++misses;
                std::cout<<"[RC7.15.9-MISS] tracks="<<n<<" block="<<q<<" index="<<k
                         <<" engine_us="<<eu<<" master_us="<<mu<<" control_us="<<cu<<std::endl;
            }
            for(int ch=0;ch<2;++ch) for(int j=0;j<q;++j)
            {
                const auto v=output.getSample(ch,j);
                if(!std::isfinite(v)) return 39;
                peak=std::max(peak,double(std::abs(v)));
            }
        }
        if(transport.getPosition()!=256*q || peak<=0) return 40;
        transport.stop(); engine.releaseResources();
        std::cout<<"[RC7.15.9-COLD] tracks="<<n<<" block="<<q
                 <<" first_us="<<firstBlockUs<<" worst_index="<<worstBlock
                 <<" first_miss_index="<<firstMiss<<std::endl;
        std::sort(timings.begin(),timings.end());
        std::cout<<"[RC7.15.7-LOW-BUFFER] tracks="<<n<<" block="<<q
                 <<" callbacks=256 budget_us="<<budget<<" p50_us="<<timings[127]
                 <<" p95_us="<<timings[242]<<" p99_us="<<timings[252]
                 <<" max_us="<<timings.back()<<" misses="<<misses
                 <<" finite=1 transport_exact=1 unpaced=1"<<std::endl;
        std::cout<<"[RC7.15.8-STAGES] tracks="<<n<<" block="<<q
                 <<" engine_mean_us="<<engineTotal/256<<" master_mean_us="<<masterTotal/256
                 <<" control_mean_us="<<controlTotal/256<<" engine_max_us="<<engineMax
                 <<" master_max_us="<<masterMax<<" control_max_us="<<controlMax<<std::endl;
    }
    isolatePrewarmMemory();
    comparePanKernels();
    std::cout<<"APEX DUMMY ENGINE PLAYBACK PASS (not physical device or full application callback)"<<std::endl;
    return 0;
}
}

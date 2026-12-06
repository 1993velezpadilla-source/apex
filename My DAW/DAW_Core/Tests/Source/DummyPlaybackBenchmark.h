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

namespace ApexDummyBenchmark {
inline int run(const juce::File& wav)
{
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
        engine.prepare(rate,quantum);
        master.prepare(rate,quantum);
        control.prepare(rate,quantum);
        juce::AudioBuffer<float> output(2,8192);
        juce::AudioSourceChannelInfo active(&output,0,quantum);
        std::vector<double> us;
        us.reserve(blocks);
        double peak=0.0;
        int overruns=0,late=0,nonfinite=0;
        transport.setPosition(0);
        transport.play();
        std::cout<<"[APEX-DUMMY-BEGIN] tracks="<<n<<std::endl;
        const auto start=Clock::now();
        auto target=start;
        for(int b=0;b<blocks;++b)
        {
            std::this_thread::sleep_until(target);
            const auto before=Clock::now();
            if(std::chrono::duration<double>(before-target).count()>period) ++late;
            engine.process(active);
            master.processBlock(output.getWritePointer(0),output.getWritePointer(1),quantum);
            control.processBlock(active);
            const auto after=Clock::now();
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
            target=before+std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(period));
            // Do not accelerate to recover missed deadlines.
            if(target<after) target=after;
        }
        const auto wall=std::chrono::duration<double>(Clock::now()-start).count();
        std::cout<<"[APEX-DUMMY-END] tracks="<<n<<std::endl;
        const auto frames=static_cast<long long>(transport.getPosition());
        transport.stop();
        engine.releaseResources();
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

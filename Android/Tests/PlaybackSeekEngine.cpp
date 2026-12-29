// Standalone JUCE regression for the real transport and engine. Use the same
// test flags as TrackFreezeEngine.cpp. The synthetic source below coordinates
// an exact interleaving between message-thread commands and the render thread.
// No device, audio files, UI or production scheduling hooks are required.
#include <JuceHeader.h>
#include "AudioEngineCore/AudioEngine.h"
#include "TransportCore/TimelineSeekCore.h"
#include "TransportCore/LoopPlaybackBlock.h"
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <thread>

namespace {
int checks = 0;
#define CHECK(x) do { ++checks; if (!(x)) { std::fprintf(stderr, "Playback seek failed at %d: %s\n", __LINE__, #x); std::abort(); } } while (false)
struct Graph {
    DAW::ApplicationState state;
    DAW::TransportController transport{state};
    DAW::TimelineSeekCore ruler;
    DAW::TrackManager tracks;
    DAW::RoutingGraph routing;
    DAW::PluginPlayheadInfoCore clock;
    DAW::AudioEngine engine;
    juce::AudioBuffer<float> output;
    // 0 = normal, 1 = stop inside this test block, 2 = waiting for command.
    std::atomic<int> phase{0};
    int64_t renderedAt = -1;
    const int rate;
    explicit Graph(int hz, int block) : output(2,block), rate(hz)
    {
        auto* source = tracks.createTrack("Seek probe");
        source->setArmed(false);
        source->setMonitoring(false);
        source->getInputTrim().prepare(hz,block);
        source->getInputMeter().prepare(hz);
        source->getInputFxChain().prepare(hz,block);
        routing.addNode("source", DAW::RoutingNodeType::Track, source->getID());
        clock.setTransportController(&transport);
        engine.setSubsystems(&tracks, nullptr, &transport, &routing);
        engine.setPluginPlayheadInfoCore(&clock);
        engine.prepare(hz,block);
        engine.setGraphPdcTrackInputForTests(this, [](void* p,const DAW::TrackID&,
                                                       juce::AudioBuffer<float>& b,int n) noexcept
        {
            auto& g = *static_cast<Graph*>(p);
            g.renderedAt = *g.clock.getPlayhead()->getPosition()->getTimeInSamples();
            if (g.phase.load() == 1)
            {
                g.phase.store(2);
                while (g.phase.load() != 0) std::this_thread::yield(); // test rendezvous only
            }
            // The first second has positive polarity, later audio is negative.
            const float marker = g.renderedAt < g.rate ? 0.2f : -0.2f;
            for (int ch = 0; ch < 2; ++ch)
                std::fill_n(b.getWritePointer(ch), n, marker);
        });
    }

    void render()
    {
        DAW::renderPlaybackBlock(&transport,output.getNumSamples(),!transport.isRecording(),
            [&](int offset, int count, int64_t) {
                engine.process(juce::AudioSourceChannelInfo(&output,offset,count));
            });
    }
    template<class Command>
    void duringRender(Command command)
    {
        phase.store(1);
        std::thread audio([this] { render(); phase.store(3); });
        while (phase.load() == 1) std::this_thread::yield();
        CHECK(phase.load() == 2);
        command();
        phase.store(0);
        audio.join();
        CHECK(phase.load() == 3);
        phase.store(0);
    }
};
void run(int hz,int block)
{
    auto g = std::make_unique<Graph>(hz,block);
    auto& t = g->transport;
    g->ruler.seek(t,29.0,hz);
    t.play();
    g->render();
    CHECK(g->renderedAt == 29*hz);
    CHECK(g->output.getSample(0,block-1) < 0.0f);
    const auto home = t.getPosition();
    g->duringRender([&] { g->ruler.seek(t,0.5,hz); });
    CHECK(g->renderedAt == home);
    CHECK(t.isPlaying());
    CHECK(t.getPosition() == hz/2);
    g->render();
    CHECK(g->renderedAt == hz/2);
    CHECK(t.getPosition() == hz/2 + block);
    CHECK(g->output.getSample(0,block-1) > 0.0f);
    g->duringRender([&] { g->ruler.seek(t,6.25,hz); });
    CHECK(t.getPosition() == 25*hz/4);
    g->render();
    CHECK(g->renderedAt == 25*hz/4);
    CHECK(g->output.getSample(0,block-1) < 0.0f);
    g->duringRender([&] { t.returnToZero(); });
    CHECK(t.isPlaying() && t.getPosition() == 0);
    g->render();
    CHECK(g->renderedAt == 0 && t.getPosition() == block);
    CHECK(g->output.getSample(0,block-1) > 0.0f);
    // Repeated seeks in a single callback, including a return to the same frame.
    g->duringRender([&] {
        g->ruler.seek(t,7.0,hz);
        t.returnToZero();
        t.setPosition(block);
    });
    CHECK(t.getPosition() == block);
    g->render();
    CHECK(g->renderedAt == block && t.getPosition() == 2*block);
    g->duringRender([&] { t.pause(); });
    CHECK(t.isPaused() && !t.isPlaying() && t.getPosition() == 2*block);
    g->ruler.seek(t,4.0,hz);
    t.play();
    g->render();
    CHECK(g->renderedAt == 4*hz);
    t.setReturnToLastPosition(true);
    g->duringRender([&] { t.stop(); });
    CHECK(!t.isPlaying() && t.getPosition() == 4*hz);
    g->ruler.seek(t,2.0,hz);
    t.record();
    g->render();
    CHECK(t.isRecording() && t.getPosition() == 2*hz + block);
    t.stopRecording();
    CHECK(t.isPlaying());
    // Crossing a loop boundary must neither lose a fresh ruler position
    // nor overrun the originally allocated device buffer.
    const int end = 3*hz;
    t.setLoopRange(2*hz,end);
    t.setLooping(true);
    t.setPosition(end - block/2);
    g->render();
    CHECK(g->renderedAt == 2*hz && t.getPosition() == 2*hz + block/2);
    t.setPosition(end - block/2);
    g->duringRender([&] { t.returnToZero(); });
    CHECK(g->renderedAt == 0 && t.getPosition() == block/2);
    CHECK(t.isLooping() && t.isPlaying());
    // A seek near the loop edge requires another split in the suffix.
    t.setPosition(end - block/2);
    g->duringRender([&] { t.setPosition(end - block/4); });
    CHECK(g->renderedAt == 2*hz && t.getPosition() == 2*hz + block/4);
    t.setPosition(end+7);
    g->render();
    CHECK(g->renderedAt == 2*hz+7 && t.getPosition() == 2*hz+7+block);
    // Practice loops can be smaller than a device block.
    t.setLoopRange(2*hz,2*hz + 13);
    t.setPosition(2*hz + 1);
    const auto epoch = t.playlistTransportEpoch();
    g->render();
    CHECK(t.getPosition() == 2*hz + (block+1)%13 && t.playlistTransportEpoch() == epoch);
    t.setLooping(false);
    g->clock.requestSeekSamples(4*hz);
    g->render();
    CHECK(g->renderedAt == 4*hz && t.getPosition() == 4*hz + block);
    g->ruler.seek(t,9.0,hz);
    const auto lastCommand = t.playlistTransportEpoch();
    g->render();
    CHECK(g->renderedAt == 9*hz && t.getPosition() == 9*hz + block);
    CHECK(t.playlistTransportEpoch() == lastCommand);
}
}
int main()
{
    juce::ScopedJuceInitialiser_GUI gui;
    for (int hz : {44100,48000,96000})
        for (int block : {32,64,128,192,256,512,1024,2048})
            run(hz,block);
    std::printf("Playback seek passed %d checks in 24 graph configurations\n", checks);
}

// C++17, APEX_LITE=1, JUCE core/events/data_structures/audio_basics.
// Compare the routed blocks before and after omitting redundant operations.
#include "../../My DAW/DAW_Core/Source/AudioEngineCore/MuteFadeCore.h"
#include "../../My DAW/DAW_Core/Source/AudioEngineCore/VolumeRampCore.h"
#include "../../My DAW/DAW_Core/Source/AudioEngineCore/ConnectionGainRampCore.h"
#include "../../My DAW/DAW_Core/Source/MasterCore/MasterPdcCore.h"
#include "../../My DAW/DAW_Core/Source/SoundEngineCore/ApexMixFanoutCore.h"
#include "../../My DAW/DAW_Core/Source/InputMonitorCore/InputMeterCore.h"
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>

namespace {
constexpr int capacity = 8192;
constexpr int lengths[] = {1, 17, 64, 127, 128, 448, 480, 512, 513, 960, 2048, 8192, 7, 8192};
using Samples = std::array<float, capacity>;

void check(bool ok, const char* stage, int rate, int frames)
{
    if (ok) return;
    std::fprintf(stderr, "Mismatch at %s, %d Hz, %d frames\n", stage, rate, frames);
    std::exit(1);
}

int checkRoutes(int rate)
{
    DAW::ConnectionGainRampCore block, scalar;
    for (auto* ramp : {&block, &scalar}) ramp->prepare(rate, capacity, 128);
    int tested = 0;
    const auto verify = [&](float gain, int frames)
    {
        const auto* samples = block.generate(gain, frames);
        for (int i = 0; i < frames; ++i)
        {
            const auto* next = scalar.generate(gain, 1);
            check(std::memcmp(samples + i, next, sizeof(float)) == 0, "send ramp", rate, frames);
        }
        ++tested;
    };

    for (float reset : {1.f, 0.f, -0.f, 0.625f})
    {
        for (auto* ramp : {&block, &scalar}) ramp->reset(reset);
        const auto* flat = block.generate(reset, capacity);
        for (int i = 0; i < capacity; ++i)
            check(std::memcmp(flat + i, &reset, sizeof(float)) == 0, "reset", rate, capacity);
        verify(reset, 17);
        verify(0.25f, 63);
        verify(0.75f, 1);
        verify(std::numeric_limits<float>::quiet_NaN(), 9);
        for (float gain : {0.125f, 1.f, 0.f})
            for (int n : lengths) verify(gain, n);
        for (auto* ramp : {&block, &scalar}) ramp->prepare(rate, capacity, 512);
        verify(0.f, capacity);
        check(block.generate(1.f, 0) == nullptr && block.generate(1.f, capacity + 1) == nullptr,
              "invalid route size", rate, capacity);
    }
    return tested;
}

int checkMute(int rate)
{
    DAW::MuteFadeCore mute;
    DAW::VolumeRampCore fader;
    mute.prepare(rate, 128); // A fresh device can deliver longer callbacks.
    fader.prepare(rate, capacity);
    Samples left{}, right{}, originalL{}, originalR{};
    int tested = 0;
    for (bool muted : {false, true, false, true, false})
    {
        for (int n : lengths)
        {
            const auto* ramp = mute.generate(muted, n);
            const bool skip = mute.isUnityBlock(n);
            if (tested == 0) check(skip, "initial unity", rate, n);
            for (int i = 0; i < n; ++i)
            {
                check(!skip || ramp[i] == 1.f, "partial mute", rate, n);
                left[i] = float(i % 29 - 14) * 0.0625f;
                right[i] = -left[i];
            }
            if (n >= 5)
            {
                left[0] = std::numeric_limits<float>::quiet_NaN();
                left[1] = std::numeric_limits<float>::signaling_NaN();
                right[2] = std::numeric_limits<float>::denorm_min();
                right[3] = -0.f;
                right[4] = std::numeric_limits<float>::infinity();
            }

            // Like the engine, apply the actual fader before the mute stage.
            fader.applyAndMeasure(left.data(), right.data(), n);
            originalL = left;
            originalR = right;
            using Fanout = DAW::SoundEngine::ApexMixFanoutCore;
            Fanout::applyStereoMuteRamp(originalL.data(), originalR.data(), ramp, n);
            if (!skip) Fanout::applyStereoMuteRamp(left.data(), right.data(), ramp, n);
            check(std::memcmp(left.data(), originalL.data(), sizeof(float) * n) == 0
               && std::memcmp(right.data(), originalR.data(), sizeof(float) * n) == 0,
                  "mute", rate, n);
            ++tested;
        }
    }
    // The track, bus and graph-free paths ask isFullyMuted() after
    // generate(). They may skip a block only if the whole ramp is silent.
    for (int n : {64, 448, 512, 960, 2048, 4096, 8192})
    {
        DAW::MuteFadeCore transition;
        transition.prepare(rate, 128);
        transition.generate(false, 64);
        float previous = 1.f;
        bool finished = false;
        for (int j = 0; j < 2 + rate / n; ++j)
        {
            const auto* fade = transition.generate(true, n);
            check(j != 0 || fade[0] > .95f, "initial fade", rate, n);
            check(transition.isFullyMuted() == (fade[0] == 0.f), "cut fade", rate, n);
            for (int k = 0; k < n; ++k)
            {
                check(fade[k] >= 0.f && fade[k] <= previous, "mute monotonic", rate, n);
                previous = fade[k];
            }
            ++tested;
            if (transition.isFullyMuted()) { finished = true; break; }
            if (j == 0) transition.prepare(rate, 256);
        }
        check(finished, "mute did not settle", rate, n);
        DAW::MuteFadeCore loaded;
        loaded.prepare(rate, 128);
        loaded.generate(false, 0);
        const auto* silent = loaded.generate(true, n);
        check(loaded.isFullyMuted(), "loaded mute", rate, n);
        for (int k = 0; k < n; ++k)
            check(silent[k] == 0.f, "muted project leaked", rate, n);
        loaded.generate(false, n);
        check(!loaded.isFullyMuted(), "loaded unmute", rate, n);
        loaded.reset(false);
        check(loaded.generate(true, n)[0] > .95f && !loaded.isFullyMuted(),
              "explicit unmuted reset", rate, n);
        tested += 3;
        // Simulate ID reuse, different offline stem masks, then live audio.
        for (bool muted : {false, true, false, true, true, false})
        {
            loaded.beginIndependentPass();
            loaded.generate(!muted, 0);
            const float* first = loaded.generate(muted, n);
            check(loaded.isFullyMuted() == muted, "inherited mute state", rate, n);
            for (int k = 0; k < n; ++k)
                check(first[k] == (muted ? 0.f : 1.f), "pass boundary", rate, n);
            const float* moving = loaded.generate(!muted, n);
            check(moving[0] > 0.f && moving[0] < 1.f, "lost live fade", rate, n);
            tested += 2;
        }
    }

    mute.reset(true);
    mute.generate(false, capacity);
    check(!mute.isUnityBlock(capacity), "unmute transition", rate, capacity);
    mute.reset(false);
    check(mute.isUnityBlock(capacity) && !mute.isUnityBlock(capacity + 1)
          && !mute.isUnityBlock(0), "prepared range", rate, capacity);
    return tested;
}

int checkInputMeter(int rate)
{
    DAW::InputMeterCore pair, left, right;
    for (auto* m : {&pair, &left, &right}) m->prepare(rate);
    int blocks = 0;
    Samples l {}, r {};
    for (int pass = 0; pass < 12; ++pass)
    {
        if (pass == 6)
            for (auto* m : {&pair, &left, &right}) m->reset();
        for (int n : lengths)
        {
            for (int i = 0; i < n; ++i)
                l[i] = r[i] = pass == 4 ? 0.f : float((i % 23) - 11) / 12.f;
            // The same planes must not cause a stereo release to collapse.
            if (pass == 2) r[n - 1] = 2.f;
            if (pass == 7) l[0] = r[0] = std::numeric_limits<float>::quiet_NaN();
            for (auto* m : {&pair, &left, &right})
                if (blocks % 7 == 0) { m->resetPeakHold(); m->resetVuMax(); }

            const float* rightSamples = pass == 3 ? l.data() : r.data();
            const auto peaks = pair.processBlockWithPeaks(l.data(), rightSamples, n);
            // A null opposite channel forces each reference down the stereo loop.
            const auto leftPeaks = left.processBlockWithPeaks(l.data(), nullptr, n);
            const auto rightPeaks = right.processBlockWithPeaks(nullptr, rightSamples, n);
            check(peaks[0] == leftPeaks[0] && peaks[1] == rightPeaks[1]
                  && pair.getPeakLevelL() == left.getPeakLevelL()
                  && pair.getPeakLevelR() == right.getPeakLevelR()
                  && pair.getRmsLevelL() == left.getRmsLevelL()
                  && pair.getRmsLevelR() == right.getRmsLevelR()
                  && pair.getPeakMaxLevelL() == left.getPeakMaxLevelL()
                  && pair.getPeakMaxLevelR() == right.getPeakMaxLevelR(), "peaks/RMS", rate, n);
            for (auto mode : {DAW::VuChannelMode::LeftOnly, DAW::VuChannelMode::RightOnly})
            {
                const auto& reference = mode == DAW::VuChannelMode::LeftOnly ? left : right;
                check(pair.getVuLevel(mode) == reference.getVuLevel(mode)
                      && pair.getVuMaxLevel(mode) == reference.getVuMaxLevel(mode), "VU history", rate, n);
            }
            ++blocks;
        }
    }
    return blocks;
}

int checkMasterDelay()
{
    constexpr int rate = 48000;
    DAW::RoutingSnapshot graph;
    graph.nodes.push_back({"bus", "a", DAW::RoutingNodeType::Bus, true});
    graph.nodes.push_back({"other", "b", DAW::RoutingNodeType::Track, true});
    graph.nodeIndexById = {{"bus", 0}, {"other", 1}};
    graph.edges.push_back({"bus-master", "bus", "master"});
    graph.edges.push_back({"other-master", "other", "master"});
    const auto& id = graph.edges.front().id;
    DAW::MasterPdcCore original, tested;
    std::map<DAW::TrackID, int> latency {{"a", 0}, {"b", 256}};
    for (auto* pdc : {&original, &tested})
    {
        pdc->prepare(rate, 128);
        pdc->sync(graph, &latency, 128);
    }
    int blocks = 0;
    Samples left{}, right{}, copyL{}, copyR{};
    for (int delay : {0, 256, 32, 0, 0, 51, 7, 0})
    {
        latency["b"] = delay;
        for (auto* pdc : {&original, &tested}) pdc->syncRealtime(graph, &latency, 128);
        check(tested.getEdgeDelay(id) == delay, "delay lookup", rate, delay);
        for (int n : lengths)
        {
            for (int i = 0; i < n; ++i)
            {
                left[i] = float((blocks + i) % 31) * 0.03125f;
                right[i] = float((blocks - i) % 37) * 0.015625f;
            }
            copyL = left;
            copyR = right;
            original.processEdge(id, copyL.data(), copyR.data(), n);
            if (tested.getEdgeDelay(id) > 0) tested.processEdge(id, left.data(), right.data(), n);
            check(std::memcmp(left.data(), copyL.data(), sizeof(float) * n) == 0
               && std::memcmp(right.data(), copyR.data(), sizeof(float) * n) == 0,
                  "PDC history", rate, n);
            ++blocks;
        }
    }
    return blocks;
}
} // namespace

int main()
{
    int routes = 0, mute = 0, meters = 0;
    for (int rate : {8000, 44100, 48000, 96000, 192000})
    {
        meters += checkInputMeter(rate);
        routes += checkRoutes(rate);
        mute += checkMute(rate);
        juce::ScopedNoDenormals noDenormals;
        mute += checkMute(rate);
    }
    std::printf("PASS %d send, %d mute, %d bus PDC and %d input meter blocks\n",
                routes, mute, checkMasterDelay(), meters);
}

// ===========================================================================
// TrackCreationInputTests.cpp
// APEX Quick Track Builder — recording-input default + playback proofs.
//
// Proves:
//   * new audio tracks default to MONO input on hardware channel 1
//   * stereo 1/2 remains selectable
//   * bus/return tracks have no hardware recording input
//   * a mono input renders CENTERED through the stereo path (L == R)
//   * imported stereo audio plays back fully stereo on a Mono-1-default
//     track (input configuration never converts playback channel mode)
//
// Deterministic buffers only — no real audio hardware.
// ===========================================================================
#include <JuceHeader.h>
#include "PlaylistRecoveryAdmissionPrototype.h"
#include "../../../Source/TrackCore/Track.h"
#include "../../../Source/RoutingCore/RoutingGraph.h"
#include "../../../Source/AudioEngineCore/AudioEngine.h"
#include "../../../Source/ClickCore/ClickEngineCore.h"
#include "../../../Source/MasterCore/MasterBusEngine.h"
#include "../../../Source/AppCore/PlaylistSegmentedMonitorProof.h"
#include "../../../Source/DiagnosticsCore/CallbackAuditCore.h"
#include <algorithm>
#include <array>
#include <type_traits>
#include <tuple>
#include <functional>
#include <new>
#include <unordered_map>
#include "../../../Source/AudioEngineCore/AudioFileManager.h"
#include "../../../Source/TransportCore/TransportController.h"
#include "../../../Source/StateCore/ApplicationState.h"
#include "../../../Source/QuickTrackCore/QuickTrackRoles.h"
#include "../../../Source/QuickTrackCore/QuickTrackColorSystem.h"
#include "../../../Source/QuickTrackCore/QuickTrackBuilderCore.h"
#include "../../../Source/RoutingCore/MasterRouteStateCore.h"
#include "../../../Source/Bubblegum/BubblegumSendStateCore.h"
#include "../../../Source/VocalTuneCore/ApexTuneIntegrationCore.h"
#include "../../../Builds/VisualStudio2026/ArrangementEditor/ClipPreparedHandoffProof.h"
#include "../../../Builds/VisualStudio2026/ArrangementEditor/ClipPreparedWorkerProof.h"
#include "../../../Builds/VisualStudio2026/ArrangementEditor/ClipPreparedScheduleProof.h"
#include "../../../Builds/VisualStudio2026/ArrangementEditor/ClipPreparedShadowAdmissionProof.h"
#include "../../../Source/AudioEngineCore/PlaylistImmutablePreRollProof.h"
#include "../../../Source/AudioEngineCore/PlaylistAtomicGroupHandoffProof.h"
#include "../../../Source/AudioEngineCore/PlaylistReusableGroupProof.h"
#include <atomic>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <chrono>
#include <vector>

// Vocal Tune is linked from the production implementation in APEXTests.jucer.
// Do not provide duplicate test-only definitions of its playback methods.


namespace
{

using namespace DAW;

class PlaylistRoutingCapacityTests final : public juce::UnitTest
{
public:
    PlaylistRoutingCapacityTests()
        : juce::UnitTest("playlist.routing.capacity.monotonic", "APEX.Arrangement") {}

    void runTest() override
    {
        beginTest("Prepared hash capacity never shrinks for smaller routing graphs");
        for (float load : {0.5f, 1.0f, 2.0f})
        {
            std::unordered_map<int, int> map;
            map.max_load_factor(load);
            SoundEngine::reserveRoutingMapAtLeast(map, 128);
            const auto buckets = map.bucket_count();
            for (int i = 0; i < 32; ++i) map.emplace(i, i * 3);
            for (std::size_t requested : {0u, 4u, 32u, 64u, 128u})
            {
                SoundEngine::reserveRoutingMapAtLeast(map, requested);
                expect(map.bucket_count() == buckets);
                expect(map.size() == 32);
                for (int i = 0; i < 32; ++i)
                {
                    const auto it = map.find(i);
                    expect(it != map.end() && it->second == i * 3);
                }
            }
            const auto growth = static_cast<std::size_t>(buckets * load) + 256;
            SoundEngine::reserveRoutingMapAtLeast(map, growth);
            expect(map.bucket_count() > buckets);
            expect(static_cast<long double>(map.bucket_count()) * load >= growth);
            expect(map.size() == 32);
            for (int i = 0; i < 32; ++i)
            {
                const auto it = map.find(i);
                expect(it != map.end() && it->second == i * 3);
            }
        }
    }
};
static PlaylistRoutingCapacityTests playlistRoutingCapacityTests;

class PlaylistRoutingReadinessTests final : public juce::UnitTest
{
public:
    PlaylistRoutingReadinessTests()
        : juce::UnitTest("playlist.routing.prepared.capacity", "APEX.Arrangement") {}

    void runTest() override
    {
        beginTest("Readiness probe is read-only and covers both buffer banks");
        SoundEngine::ApexRoutingBufferCore buffers;
        buffers.prepare(8192, 8);
        RoutingSnapshot snapshot;
        snapshot.nodes.push_back({"master", "", RoutingNodeType::Master, true});
        snapshot.nodes.push_back({"track", "t1", RoutingNodeType::Track, true});
        snapshot.processingOrder = {"track", "master"};
        auto report = buffers.inspectPreparedCapacity(snapshot, 64);
        expect(!report.ready());
        expect(report.missing == 4 && report.undersized == 0);
        expect(buffers.findNodeBuffer("master") == nullptr);
        expect(buffers.findSidechainBuffer("track") == nullptr);
        buffers.syncFromSnapshot(snapshot, 64);
        expect(buffers.inspectPreparedCapacity(snapshot, 64).ready());
        expect(buffers.inspectPreparedCapacity(snapshot, 8192).ready());
        auto* audio = buffers.findNodeBuffer("track");
        auto* sidechain = buffers.findSidechainBuffer("track");
        expect(audio != nullptr && sidechain != nullptr);
        if (!audio || !sidechain) return;
        audio->setSample(0, 0, 0.5f);
        sidechain->setSample(1, 0, -0.25f);
        report = buffers.inspectPreparedCapacity(snapshot, 8193);
        expect(!report.ready() && report.missing == 0 && report.undersized == 4);
        expectEquals(audio->getSample(0, 0), 0.5f);
        expectEquals(sidechain->getSample(1, 0), -0.25f);
        snapshot.nodes.push_back({"new", "t2", RoutingNodeType::Track, true});
        report = buffers.inspectPreparedCapacity(snapshot, 64);
        expect(!report.ready() && report.missing == 2 && report.undersized == 0);
        expect(buffers.findNodeBuffer("new") == nullptr);
        expect(buffers.findSidechainBuffer("new") == nullptr);
        buffers.syncFromSnapshot(snapshot, 8193);
        expect(buffers.inspectPreparedCapacity(snapshot, 8193).ready());
        expect(!buffers.inspectPreparedCapacity(snapshot, 0).ready());
        RoutingSnapshot empty;
        expect(!buffers.inspectPreparedCapacity(empty, 64).ready());
        snapshot.nodes.push_back({"", "", RoutingNodeType::Track, false});
        expect(!buffers.inspectPreparedCapacity(snapshot, 64).ready());
        snapshot.nodes.pop_back();
        buffers.releaseResources();
        report = buffers.inspectPreparedCapacity(snapshot, 64);
        expect(!report.ready() && report.missing == 6);
    }
};
static PlaylistRoutingReadinessTests playlistRoutingReadinessTests;

class PlaylistRoutingAllocationAuditTests final : public juce::UnitTest
{
public:
    PlaylistRoutingAllocationAuditTests()
        : juce::UnitTest("playlist.routing.sync.allocation.audit", "APEX.Arrangement") {}
    void runTest() override
    {
        beginTest("Warm graph sync requests no new buffers or explicit reservations");
        SoundEngine::ApexRoutingBufferCore buffers;
        buffers.prepare(8192, 8);
        RoutingSnapshot graph;
        graph.nodes.push_back({"master", "", RoutingNodeType::Master, true});
        graph.nodes.push_back({"track", "t1", RoutingNodeType::Track, true});
        buffers.syncFromSnapshot(graph, 512);
        const auto cold = buffers.getSyncActivityForTests();
        expect(cold.calls == 1 && cold.insertions == 4 && cold.resizeRequests == 4);
        expect(cold.mapInsertions == 2);
        for (int i = 0; i < 256; ++i)
            buffers.syncFromSnapshot(graph, 64 + (i % 8) * 64);
        const auto warm = buffers.getSyncActivityForTests();
        expect(warm.calls == cold.calls + 256);
        expect(warm.reserveRequests == cold.reserveRequests);
        expect(warm.insertions == cold.insertions);
        expect(warm.mapInsertions == cold.mapInsertions);
        expect(warm.resizeRequests == cold.resizeRequests);
        graph.nodes.push_back({"new", "t2", RoutingNodeType::Track, true});
        buffers.syncFromSnapshot(graph, 512);
        const auto grown = buffers.getSyncActivityForTests();
        expect(grown.insertions == warm.insertions + 2);
        expect(grown.mapInsertions == warm.mapInsertions + 1);
        expect(grown.resizeRequests == warm.resizeRequests + 2);
        buffers.syncFromSnapshot(graph, 8193);
        const auto enlarged = buffers.getSyncActivityForTests();
        expect(enlarged.insertions == grown.insertions);
        expect(enlarged.mapInsertions == grown.mapInsertions);
        expect(enlarged.resizeRequests == grown.resizeRequests + 6);
        expect(buffers.inspectPreparedCapacity(graph, 8193).ready());
    }
};
static PlaylistRoutingAllocationAuditTests playlistRoutingAllocationAuditTests;

class PlaylistPairedRoutingBufferTests final : public juce::UnitTest
{
public:
    PlaylistPairedRoutingBufferTests()
        : juce::UnitTest("playlist.routing.buffer.pair", "APEX.Arrangement") {}
    void runTest() override
    {
        beginTest("Paired entries preserve independent stereo storage, ranges and retained nodes");
        SoundEngine::ApexRoutingBufferCore buffers;
        buffers.prepare(128, 1);
        RoutingSnapshot graph;
        graph.nodes.push_back({"first", "t1", RoutingNodeType::Track, true});
        graph.nodes.push_back({"retained", "t2", RoutingNodeType::Track, false});
        graph.processingOrder = {"first", "retained"};
        buffers.syncFromSnapshot(graph, 128);
        auto* audio = buffers.findNodeBuffer("first");
        auto* sc = buffers.findSidechainBuffer("first");
        auto* retainedAudio = buffers.findNodeBuffer("retained");
        auto* retainedSc = buffers.findSidechainBuffer("retained");
        expect(audio && sc && retainedAudio && retainedSc && audio != sc);
        if (!audio || !sc || !retainedAudio || !retainedSc) return;
        for (int i = 0; i < 128; ++i)
            for (int ch = 0; ch < 2; ++ch)
            {
                audio->setSample(ch, i, 0.25f);
                sc->setSample(ch, i, -0.5f);
                retainedAudio->setSample(ch, i, 0.75f);
                retainedSc->setSample(ch, i, -0.125f);
            }
        RoutingSnapshot expanded;
        expanded.nodes.push_back(graph.nodes[0]);
        expanded.processingOrder = {"first", "unknown", "first"};
        for (int i = 0; i < 256; ++i)
            expanded.nodes.push_back({"new_" + juce::String(i), "", RoutingNodeType::Track, true});
        buffers.syncFromSnapshot(expanded, 128);
        expect(buffers.findNodeBuffer("first") == audio);
        expect(buffers.findSidechainBuffer("first") == sc);
        expect(buffers.findNodeBuffer("retained") == retainedAudio);
        expect(buffers.findSidechainBuffer("retained") == retainedSc);
        expect(buffers.inspectPreparedCapacity(expanded, 128).ready());
        buffers.clearSnapshotAudio(expanded, 64);
        for (int i = 0; i < 128; ++i)
            for (int ch = 0; ch < 2; ++ch)
            {
                expectEquals(audio->getSample(ch, i), i < 64 ? 0.0f : 0.25f);
                expectEquals(sc->getSample(ch, i), i < 64 ? 0.0f : -0.5f);
                expectEquals(retainedAudio->getSample(ch, i), 0.75f);
                expectEquals(retainedSc->getSample(ch, i), -0.125f);
            }
        expect(buffers.findNodeBuffer("unknown") == nullptr);
        expect(buffers.findSidechainBuffer("unknown") == nullptr);
        const auto counts = buffers.getSyncActivityForTests();
        expect(counts.mapInsertions == 258 && counts.insertions == 516);
        buffers.clearAllAudio();
        for (auto* buffer : {audio, sc, retainedAudio, retainedSc})
            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < 128; ++i)
                    expectEquals(buffer->getSample(ch, i), 0.0f);
        buffers.releaseResources();
        expect(buffers.findNodeBuffer("first") == nullptr);
        expect(buffers.findSidechainBuffer("retained") == nullptr);
    }
};
static PlaylistPairedRoutingBufferTests playlistPairedRoutingBufferTests;

class PlaylistDirectBufferViewTests final : public juce::UnitTest
{
public:
    PlaylistDirectBufferViewTests()
        : juce::UnitTest("playlist.routing.buffer.direct.view", "APEX.Arrangement") {}
    void runTest() override
    {
        beginTest("Borrowed pair resolves both independent banks without inserting");
        SoundEngine::ApexRoutingBufferCore buffers;
        buffers.prepare(128, 1);
        const auto missing = buffers.findBufferPair("node");
        expect(missing.audio == nullptr && missing.sidechain == nullptr);
        expect(buffers.getSyncActivityForTests().mapInsertions == 0);
        RoutingSnapshot snapshot;
        snapshot.nodes.push_back({"node", "track", RoutingNodeType::Track, true});
        snapshot.processingOrder = {"node"};
        buffers.syncFromSnapshot(snapshot, 128);
        const auto view = buffers.findBufferPair("node");
        expect(view.audio != nullptr && view.sidechain != nullptr && view.audio != view.sidechain);
        if (!view.audio || !view.sidechain) return;
        expect(view.audio == buffers.findNodeBuffer("node"));
        expect(view.sidechain == buffers.findSidechainBuffer("node"));
        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < 128; ++i)
            {
                view.audio->setSample(ch, i, 0.25f);
                view.sidechain->setSample(ch, i, -0.5f);
            }
        for (int i = 0; i < 256; ++i)
            snapshot.nodes.push_back({"extra_" + juce::String(i), "", RoutingNodeType::Track, true});
        buffers.syncFromSnapshot(snapshot, 128);
        const auto afterGrowth = buffers.findBufferPair("node");
        expect(afterGrowth.audio == view.audio && afterGrowth.sidechain == view.sidechain);
        const auto activity = buffers.getSyncActivityForTests();
        for (int i = 0; i < 256; ++i)
        {
            const auto a = buffers.findBufferPair("node");
            const auto b = buffers.findBufferPair("missing");
            expect(a.audio == afterGrowth.audio && a.sidechain == afterGrowth.sidechain);
            expect(b.audio == nullptr && b.sidechain == nullptr);
        }
        expect(buffers.getSyncActivityForTests().mapInsertions == activity.mapInsertions);
        expect(buffers.getSyncActivityForTests().resizeRequests == activity.resizeRequests);
        for (int ch = 0; ch < 2; ++ch)
            for (int i = 0; i < 128; ++i)
            {
                expectEquals(afterGrowth.audio->getSample(ch, i), 0.25f);
                expectEquals(afterGrowth.sidechain->getSample(ch, i), -0.5f);
            }
        buffers.releaseResources();
        const auto afterRelease = buffers.findBufferPair("node");
        expect(afterRelease.audio == nullptr && afterRelease.sidechain == nullptr);
        // Never dereference the old borrowed view after release.
        buffers.syncFromSnapshot(snapshot, 128);
        const auto fresh = buffers.findBufferPair("node");
        expect(fresh.audio != nullptr && fresh.sidechain != nullptr);
        expect(fresh.audio == buffers.findNodeBuffer("node"));
        expect(fresh.sidechain == buffers.findSidechainBuffer("node"));
    }
};
static PlaylistDirectBufferViewTests playlistDirectBufferViewTests;

class PlaylistDirectDestinationTests final : public juce::UnitTest
{
public:
    PlaylistDirectDestinationTests()
        : juce::UnitTest("playlist.routing.destination.direct", "APEX.Arrangement") {}
    void runTest() override
    {
        beginTest("Prepared destination slots match exact legacy buffer identity");
        SoundEngine::ApexRoutingBufferCore buffers;
        buffers.prepare(128, 8);
        RoutingSnapshot snap;
        snap.nodes.push_back({"a", "a", RoutingNodeType::Track, true});
        snap.nodes.push_back({"b", "b", RoutingNodeType::Bus, true});
        snap.nodes.push_back({"master", "", RoutingNodeType::Master, true});
        for (const auto& id : {"a", "b", "master", "absent"})
        {
            RoutingSnapshot::EdgeSnapshot e;
            e.destNodeId = id;
            snap.edges.push_back(e);
        }
        snap.buildDestinationIndices();
        for (size_t i = 0; i < 3; ++i)
            expect(snap.edges[i].preparedDestinationIndex == i);
        expect(snap.edges[3].preparedDestinationIndex == RoutingSnapshot::missingProcessingNode);
        buffers.syncFromSnapshot(snap, 128);
        const auto verify = [&](const RoutingSnapshot::EdgeSnapshot& e)
        {
            const auto actual = buffers.findDestinationBuffers(e);
            expect(actual.audio == buffers.findNodeBuffer(e.destNodeId));
            expect(actual.sidechain == buffers.findSidechainBuffer(e.destNodeId));
        };
        for (const auto& e : snap.edges) verify(e);
        auto a = buffers.findBufferPair("a");
        auto b = buffers.findBufferPair("b");
        expect(a.audio && a.sidechain && b.audio && b.sidechain);
        if (!a.audio || !a.sidechain || !b.audio || !b.sidechain) return;
        a.audio->setSample(0, 0, 0.25f);
        a.sidechain->setSample(0, 0, -0.25f);
        b.audio->setSample(0, 0, 0.75f);
        b.sidechain->setSample(0, 0, -0.75f);
        auto wrong = snap.edges[0];
        wrong.preparedDestinationIndex = 1;
        verify(wrong);
        wrong.preparedDestinationIndex = 9999;
        verify(wrong);
        wrong.preparedDestinationIndex = RoutingSnapshot::missingProcessingNode;
        verify(wrong);

        beginTest("Reordered and retained destinations preserve legacy identity");
        RoutingSnapshot reordered = snap;
        std::swap(reordered.nodes[0], reordered.nodes[1]);
        reordered.nodes.pop_back();
        reordered.buildDestinationIndices();
        buffers.syncFromSnapshot(reordered, 128);
        for (const auto& e : snap.edges) verify(e); // previous generation
        for (const auto& e : reordered.edges) verify(e);
        expectEquals(buffers.findDestinationBuffers(snap.edges[0]).audio->getSample(0, 0), 0.25f);
        expectEquals(buffers.findDestinationBuffers(snap.edges[1]).sidechain->getSample(0, 0), -0.75f);
        const auto before = buffers.getSyncActivityForTests();
        for (int i = 0; i < 256; ++i)
            for (const auto& e : reordered.edges) verify(e);
        const auto after = buffers.getSyncActivityForTests();
        expect(before.mapInsertions == after.mapInsertions);
        expect(before.destinationReserveRequests == after.destinationReserveRequests);
        expect(before.resizeRequests == after.resizeRequests);
        buffers.releaseResources();
        for (const auto& e : snap.edges) verify(e);
        expect(buffers.findDestinationBuffers(snap.edges[0]).audio == nullptr);
        buffers.syncFromSnapshot(reordered, 128);
        for (const auto& e : snap.edges) verify(e);

        beginTest("Published and retiring direct edges carry final destination slots");
        RoutingGraph graph;
        auto* source = graph.addNode("Source", RoutingNodeType::Track, "src");
        expect(source != nullptr);
        if (!source) return;
        const auto sourceId = source->id;
        auto previous = graph.getSnapshotPublisher().get();
        expect(graph.disconnect(sourceId, "master", ConnectionType::Direct));
        auto retired = graph.getSnapshotPublisher().get();
        bool sawRetirement = false;
        for (const auto* generation : {previous.get(), retired.get()})
            for (const auto& edge : generation->edges)
            {
                if (edge.retiring) sawRetirement = true;
                expect(edge.preparedDestinationIndex < generation->nodes.size());
                if (edge.preparedDestinationIndex < generation->nodes.size())
                    expect(generation->nodes[edge.preparedDestinationIndex].id == edge.destNodeId);
            }
        expect(sawRetirement);
    }
};
static PlaylistDirectDestinationTests playlistDirectDestinationTests;

class PlaylistSidechainCapacityTests final : public juce::UnitTest
{
public:
    PlaylistSidechainCapacityTests()
        : juce::UnitTest("playlist.sidechain.prepared.capacity", "APEX.Arrangement") {}
    void runTest() override
    {
        using Contract = SoundEngine::ApexPluginPdcContractCore;
        using Status = Contract::PreparedLineStatus;
        beginTest("Checked capacity agrees with legacy formula on supported ranges");
        for (int frames : {1, 64, 128, 256, 512, 8192, 8193, 32768})
            for (int delay : {0, 1, 73, 1024, 8192, 65536, 1000000})
            {
                int required = 0;
                expect(Contract::tryPreparedDelayLineCapacity(delay, frames, required));
                expectEquals(required, Contract::computeDelayLineCapacity(delay, frames));
                expect(Contract::inspectPreparedLine(delay, frames, false, 0, 0) == Status::Missing);
                expect(Contract::inspectPreparedLine(delay, frames, true, required - 1, delay) == Status::Undersized);
                expect(Contract::inspectPreparedLine(delay, frames, true, required, delay + 1) == Status::DelayMismatch);
                expect(Contract::inspectPreparedLine(delay, frames, true, required, delay) == Status::Ready);
                expect(Contract::inspectPreparedLine(delay, frames, true, required + 1, delay) == Status::Ready);
            }
        beginTest("Malformed and overflow requests never enter ring arithmetic");
        int required = 123;
        expect(!Contract::tryPreparedDelayLineCapacity(-1, 512, required));
        expectEquals(required, 0);
        expect(!Contract::tryPreparedDelayLineCapacity(0, 0, required));
        expect(!Contract::tryPreparedDelayLineCapacity(0, (std::numeric_limits<int>::max)(), required));
        expect(!Contract::tryPreparedDelayLineCapacity((std::numeric_limits<int>::max)(), 8192, required));
        expect(Contract::inspectPreparedLine(0, 512, true,
            (std::numeric_limits<int>::max)(), 0) == Status::Undersized);

        beginTest("Inspect real delay line without resetting buffered PCM");
        SoundEngine::ApexPdcDelayLineCore line;
        line.prepare(32768);
        line.setDelaySamples(73);
        std::array<float, 128> left{}, right{}, outLeft{}, outRight{};
        left[0] = 0.75f; right[0] = -0.25f;
        line.push(left.data(), right.data(), 128);
        expect(Contract::inspectPreparedLine(73, 8192, true, line.getCapacity(),
                                             line.getDelaySamples()) == Status::Ready);
        line.read(outLeft.data(), outRight.data(), 128);
        expectEquals(outLeft[73], 0.75f);
        expectEquals(outRight[73], -0.25f);
    }
};
static PlaylistSidechainCapacityTests playlistSidechainCapacityTests;

// ── Engine harness (real AudioEngine + TransportController, no hardware) ────
struct EngineHarness
{
    ApplicationState appState;
    TransportController transport { appState };
    TrackManager tracks;
    ClipManager clips;
    RoutingGraph graph;
    AudioFileManager audioFiles;
    AudioEngine engine;

    explicit EngineHarness(double rate=44100.0)
    {
        engine.setSubsystems(&tracks, &clips, &transport, &graph, &audioFiles);
        engine.prepare(rate, 512);
        tracks.createMasterTrack();
    }

    Track* addTrack(const juce::String& name)
    {
        auto* track = tracks.createTrack(name); // Mono 1 default
        graph.addNode(track->getName(), RoutingNodeType::Track, track->getID());
        return track;
    }

    void processBlocks(int count)
    {
        for (int i = 0; i < count; ++i)
        {
            juce::AudioBuffer<float> out(2, 512);
            out.clear();
            juce::AudioSourceChannelInfo info(out);
            engine.process(info);
        }
    }

    void processInto(juce::AudioBuffer<float>& out)
    {
        out.clear();
        juce::AudioSourceChannelInfo info(out);
        engine.process(info);
    }
};

class PlaylistDrainedPreparationTests final : public juce::UnitTest
{
public:
    PlaylistDrainedPreparationTests()
        : juce::UnitTest("playlist.routing.drained.preparation", "APEX.Arrangement") {}
    void runTest() override
    {
        using Status = SoundEngine::ApexPluginPdcContractCore::PreparedLineStatus;
        beginTest("New sidechain is prepared before the first routed callback");
        EngineHarness h;
        auto* source = h.addTrack("Preparation source");
        auto* target = h.addTrack("Preparation target");
        expect(source != nullptr && target != nullptr);
        if (!source || !target) return;
        auto* src = h.graph.getNodeByTrackId(source->getID());
        auto* dst = h.graph.getNodeByTrackId(target->getID());
        expect(src != nullptr && dst != nullptr);
        if (!src || !dst) return;
        auto* edge = h.graph.connect(src->id, dst->id, ConnectionType::Sidechain);
        expect(edge != nullptr);
        if (!edge) return;
        const auto route = edge->id;
        h.graph.publishSnapshotOnly();
        auto latency = std::make_shared<AudioEngine::ChainLatencyMap>();
        (*latency)[source->getID()] = 73;
        h.engine.publishChainLatencies(latency);
        expect(h.engine.inspectPreparedSidechainLineForTests(route, 73, 512) == Status::Missing);
        expect(!h.engine.prepareDrainedPlaylistRoutingForTests(0));
        expect(!h.engine.prepareDrainedPlaylistRoutingForTests(8193));
        expect(h.engine.inspectPreparedSidechainLineForTests(route, 73, 512) == Status::Missing);
        expect(h.engine.prepareDrainedPlaylistRoutingForTests(512));
        expect(h.engine.inspectPreparedSidechainLineForTests(route, 73, 8192) == Status::Ready);
        expect(h.engine.prepareDrainedPlaylistRoutingForTests(8192));
        h.transport.play();
        expect(!h.engine.prepareDrainedPlaylistRoutingForTests(512));
        h.processBlocks(1);
        expect(h.engine.inspectPreparedSidechainLineForTests(route, 73, 512) == Status::Ready);
        h.transport.stop();
    }
};
static PlaylistDrainedPreparationTests playlistDrainedPreparationTests;

class PlaylistReadOnlyPreflightTests final : public juce::UnitTest
{
public:
    PlaylistReadOnlyPreflightTests()
        : juce::UnitTest("playlist.production.preflight.observation", "APEX.Arrangement") {}
    void runTest() override
    {
        beginTest("Bounded loop and scratch inspection does not dispatch or alter PCM");
        EngineHarness h;
        h.transport.setLoopRange(0,192);
        h.transport.setLooping(true);
        h.transport.setPosition(128);
        juce::AudioBuffer<float> output(2,544);
        for(int ch=0;ch<2;++ch)
            for(int i=0;i<544;++i)
                output.setSample(ch,i,ch==0?0.25f:-0.5f);
        const juce::AudioSourceChannelInfo range(&output,16,512);
        const auto initialPosition=h.transport.getPosition();
        const auto initialEpoch=h.transport.playlistTransportEpoch();
        expect(initialPosition==128);
        const auto initialGraph=h.graph.getSnapshotPublisher().get();
        for(int iteration=0;iteration<64;++iteration)
        {
            const auto ok=h.engine.inspectPlaylistPreflight(range,8);
            expect(ok.planKnown && ok.planSupported && ok.scratchKnown && ok.scratchReady);
            expectEquals(ok.segments,4);
            expectEquals(ok.largestSlice,192);
            const auto rejected=h.engine.inspectPlaylistPreflight(range,3);
            expect(rejected.planKnown && !rejected.planSupported && !rejected.scratchKnown);
            const auto excessive=h.engine.inspectPlaylistPreflight(range,65);
            expect(excessive.planKnown && !excessive.planSupported && !excessive.scratchKnown);
        }
        expect(h.transport.getPosition()==initialPosition);
        expect(h.transport.playlistTransportEpoch()==initialEpoch);
        expect(h.graph.getSnapshotPublisher().get()==initialGraph);
        for(int ch=0;ch<2;++ch)
            for(int i=0;i<544;++i)
                expectEquals(output.getSample(ch,i),ch==0?0.25f:-0.5f);

        beginTest("Invalid ranges and unsupported loop mode stay blocked");
        h.transport.setLooping(false);
        const auto nonloop=h.engine.inspectPlaylistPreflight(range,8);
        expect(nonloop.planKnown && !nonloop.planSupported);
        h.transport.setLooping(true);
        juce::AudioSourceChannelInfo invalid;
        const auto bad=h.engine.inspectPlaylistPreflight(invalid,8);
        expect(bad.planKnown && !bad.planSupported && !bad.scratchKnown);
        juce::AudioBuffer<float> mono(1,512);
        const juce::AudioSourceChannelInfo monoRange(mono);
        const auto badChannels=h.engine.inspectPlaylistPreflight(monoRange,8);
        expect(badChannels.planKnown && !badChannels.planSupported);
        AudioEngine unconfigured;
        const auto unknown=unconfigured.inspectPlaylistPreflight(range,8);
        expect(!unknown.planKnown && !unknown.scratchKnown);
    }
};
static PlaylistReadOnlyPreflightTests playlistReadOnlyPreflightTests;

class PlaylistRoutingRetirementTests final : public juce::UnitTest
{
public:
    PlaylistRoutingRetirementTests()
        : juce::UnitTest("playlist.routing.snapshot.retirement", "APEX.Arrangement") {}
    void runTest() override
    {
        beginTest("Multiple publications retain all reader-owned generations");
        RoutingGraph graph;
        graph.publishSnapshotOnly();
        auto first = graph.getSnapshotPublisher().get();
        std::weak_ptr<const RoutingSnapshot> firstWeak = first;
        const auto firstVersion = first->version;
        graph.publishSnapshotOnly();
        auto second = graph.getSnapshotPublisher().get();
        std::weak_ptr<const RoutingSnapshot> secondWeak = second;
        const auto secondVersion = second->version;
        expect(secondVersion > firstVersion);
        for (int i = 0; i < 128; ++i) graph.publishSnapshotOnly();
        expect(first->version == firstVersion);
        expect(second->version == secondVersion);
        // Simulate the audio thread dropping its last reader references.
        std::thread release([a = std::move(first), b = std::move(second)]() mutable
        {
            a.reset();
            b.reset();
        });
        release.join();
        expect(!firstWeak.expired());
        expect(!secondWeak.expired());
        graph.publishSnapshotOnly();
        expect(firstWeak.expired());
        expect(secondWeak.expired());
        expect(graph.getSnapshotPublisher().get()->version > secondVersion);
    }
};
static PlaylistRoutingRetirementTests playlistRoutingRetirementTests;

class PlaylistIndexedFanoutTests final : public juce::UnitTest
{
public:
    PlaylistIndexedFanoutTests()
        : juce::UnitTest("playlist.routing.indexed.fanout", "APEX.Arrangement") {}
    void runTest() override
    {
        const auto verify = [this](const RoutingSnapshot& snap, const juce::String& source)
        {
            std::vector<const RoutingSnapshot::EdgeSnapshot*> expected, actual;
            for (const auto& edge : snap.edges)
                if (edge.sourceNodeId == source) expected.push_back(&edge);
            for (const auto& edge : snap.outgoingEdges(source))
                if (edge.sourceNodeId == source) actual.push_back(&edge);
            expect(actual == expected, "Exact edge identity and original ordering");
        };

        beginTest("Indexed fanout preserves ordering, disabled routes and retirement tombstones");
        RoutingSnapshot synthetic;
        for (int i = 0; i < 512; ++i)
        {
            RoutingSnapshot::EdgeSnapshot edge;
            edge.id = "edge_" + juce::String(i);
            edge.sourceNodeId = "source_" + juce::String(i % 16);
            edge.destNodeId = "master";
            edge.type = i % 3 == 0 ? ConnectionType::Sidechain
                      : i % 3 == 1 ? ConnectionType::PreSend : ConnectionType::Direct;
            edge.active = i % 5 != 0;
            edge.bypassed = i % 7 == 0;
            edge.retiring = i % 11 == 0;
            synthetic.edges.push_back(edge);
        }
        for (int i = 0; i < 16; ++i)
            verify(synthetic, "source_" + juce::String(i)); // unindexed fallback
        synthetic.buildOutgoingEdgeIndex();
        for (int i = 0; i < 16; ++i)
        {
            const auto source = "source_" + juce::String(i);
            verify(synthetic, source);
            int visited = 0;
            for (const auto& edge : synthetic.outgoingEdges(source))
            {
                expect(edge.sourceNodeId == source);
                ++visited;
            }
            expectEquals(visited, 32);
        }
        expectEquals((int)synthetic.outgoingEdges("absent").count, 0);
        const auto copied = synthetic;
        verify(copied, "source_3");

        beginTest("Actual publications build ranges and retain old generations");
        RoutingGraph graph;
        auto* first = graph.addNode("First", RoutingNodeType::Track, "track_first");
        auto* second = graph.addNode("Second", RoutingNodeType::Track, "track_second");
        expect(first != nullptr && second != nullptr);
        if (!first || !second) return;
        const auto firstId = first->id;
        const auto secondId = second->id;
        graph.publishSnapshotOnly();
        const auto old = graph.getSnapshotPublisher().get();
        expect(old->outgoingEdgeIndexReady);
        verify(*old, firstId);
        verify(*old, secondId);
        expect(old->outgoingEdges(firstId).count > 0);
        expect(graph.disconnect(firstId, "master", ConnectionType::Direct));
        const auto current = graph.getSnapshotPublisher().get();
        expect(current->outgoingEdgeIndexReady);
        verify(*current, firstId);
        verify(*current, secondId);
        verify(*old, firstId);
        expect(old->outgoingEdges(firstId).count > 0);
        bool tombstone = false;
        for (const auto& edge : current->outgoingEdges(firstId))
            tombstone = tombstone || edge.retiring;
        expect(tombstone, "Retirement edge must be included in published index");
        graph.publishSnapshotOnly();
        const auto next = graph.getSnapshotPublisher().get();
        verify(*next, firstId);
        expectEquals((int)next->outgoingEdges(firstId).count, 0);
    }
};
static PlaylistIndexedFanoutTests playlistIndexedFanoutTests;

class PlaylistIncomingSidechainIndexTests final : public juce::UnitTest
{
public:
    PlaylistIncomingSidechainIndexTests()
        : juce::UnitTest("playlist.routing.incoming.sidechain.index", "APEX.Arrangement") {}
    void runTest() override
    {
        // Verify candidate identity, order, and the original eligibility
        // predicate, including an independently varying stem permission.
        const auto verify = [this](const RoutingSnapshot& snap, const juce::String& dest)
        {
            for (int mask = 0; mask < 4; ++mask)
            {
                const auto eligible = [&](const RoutingSnapshot::EdgeSnapshot& e)
                {
                    const bool stemAllowed = (mask & (e.sourceNodeId == "excluded" ? 2 : 1)) != 0;
                    return e.destNodeId == dest && e.type == ConnectionType::Sidechain
                        && e.active && !e.bypassed && stemAllowed;
                };
                std::vector<const RoutingSnapshot::EdgeSnapshot*> expected, actual;
                for (const auto& e : snap.edges)
                    if (eligible(e)) expected.push_back(&e);
                for (const auto& e : snap.incomingSidechainEdges(dest))
                    if (eligible(e)) actual.push_back(&e);
                expect(actual == expected, "Exact eligible sidechain identity and order");
            }
        };

        beginTest("Incoming index excludes unrelated edges but retains eligibility flags");
        RoutingSnapshot snap;
        for (int i = 0; i < 512; ++i)
        {
            RoutingSnapshot::EdgeSnapshot e;
            e.sourceNodeId = i % 3 == 0 ? "excluded" : "included";
            e.destNodeId = "destination_" + juce::String(i % 16);
            e.type = (i / 16) % 4 == 0 ? ConnectionType::Sidechain : ConnectionType::Direct;
            e.active = i % 5 != 0;
            e.bypassed = i % 7 == 0;
            snap.edges.push_back(e);
        }
        for (int i = 0; i < 16; ++i)
            verify(snap, "destination_" + juce::String(i)); // legacy fallback
        snap.buildIncomingSidechainIndex();
        for (int i = 0; i < 16; ++i)
        {
            const auto dest = "destination_" + juce::String(i);
            verify(snap, dest);
            int visited = 0;
            for (const auto& e : snap.incomingSidechainEdges(dest))
            {
                expect(e.destNodeId == dest && e.type == ConnectionType::Sidechain);
                ++visited;
            }
            expectEquals(visited, 8);
        }
        expectEquals((int)snap.incomingSidechainEdges("absent").count, 0);
        const auto copied = snap;
        verify(copied, "destination_3");

        beginTest("Real track and bus publications preserve old incoming generations");
        RoutingGraph graph;
        auto* source = graph.addNode("Source", RoutingNodeType::Track, "source");
        auto* track = graph.addNode("Track", RoutingNodeType::Track, "track");
        auto* bus = graph.addNode("Bus", RoutingNodeType::Bus, "bus");
        expect(source && track && bus);
        if (!source || !track || !bus) return;
        const auto src = source->id, dst = track->id, busId = bus->id;
        auto* trackEdge = graph.connect(src, dst, ConnectionType::Sidechain);
        auto* busEdge = graph.connect(src, busId, ConnectionType::Sidechain);
        expect(trackEdge && busEdge);
        if (!trackEdge || !busEdge) return;
        const auto initial = graph.getSnapshotPublisher().get();
        expect(initial->incomingSidechainIndexReady);
        expectEquals((int)initial->incomingSidechainEdges(dst).count, 1);
        expectEquals((int)initial->incomingSidechainEdges(busId).count, 1);
        verify(*initial, dst);
        verify(*initial, busId);

        trackEdge->active.store(false);
        busEdge->bypassed.store(true);
        graph.notifyGraphChanged();
        const auto changed = graph.getSnapshotPublisher().get();
        expectEquals((int)changed->incomingSidechainEdges(dst).count, 1);
        expectEquals((int)changed->incomingSidechainEdges(busId).count, 1);
        for (const auto& e : changed->incomingSidechainEdges(dst)) expect(!e.active);
        for (const auto& e : changed->incomingSidechainEdges(busId)) expect(e.bypassed);
        for (const auto& e : initial->incomingSidechainEdges(dst)) expect(e.active);
        for (const auto& e : initial->incomingSidechainEdges(busId)) expect(!e.bypassed);
        verify(*changed, dst);
        verify(*changed, busId);

        const auto routeId = trackEdge->id;
        expect(graph.disconnect(routeId));
        const auto removed = graph.getSnapshotPublisher().get();
        expectEquals((int)removed->incomingSidechainEdges(dst).count, 0);
        expectEquals((int)removed->incomingSidechainEdges(busId).count, 1);
        expectEquals((int)initial->incomingSidechainEdges(dst).count, 1);
        verify(*removed, dst);
        verify(*removed, busId);
    }
};
static PlaylistIncomingSidechainIndexTests playlistIncomingSidechainIndexTests;

class PlaylistNodeOrderIndexTests final : public juce::UnitTest
{
public:
    PlaylistNodeOrderIndexTests()
        : juce::UnitTest("playlist.routing.node.order.index", "APEX.Arrangement") {}
    void runTest() override
    {
        const auto verify = [this](const RoutingSnapshot& snap)
        {
            for (size_t slot = 0; slot < snap.processingOrder.size(); ++slot)
            {
                const auto& id = snap.processingOrder[slot];
                const RoutingSnapshot::NodeSnapshot* expected = nullptr;
                const auto indexed = snap.nodeIndexById.find(id);
                if (indexed != snap.nodeIndexById.end() && indexed->second < snap.nodes.size())
                    expected = &snap.nodes[indexed->second];
                else
                    for (const auto& node : snap.nodes)
                        if (node.id == id) { expected = &node; break; }
                expect(snap.processingNodeAt(slot) == expected, "Exact legacy node identity at every slot");
            }
            expect(snap.processingNodeAt(snap.processingOrder.size()) == nullptr);
        };

        beginTest("Prepared slots preserve permutations, inactive nodes, missing IDs and duplicates");
        RoutingSnapshot snap;
        for (int i = 0; i < 128; ++i)
        {
            RoutingSnapshot::NodeSnapshot node;
            node.id = "node_" + juce::String(i);
            node.active = i % 3 != 0;
            node.type = i % 2 == 0 ? RoutingNodeType::Track : RoutingNodeType::Bus;
            if (i % 5 == 0) snap.nodeIndexById.emplace(node.id, 9999);
            else if (i % 7 != 0) snap.nodeIndexById.emplace(node.id, snap.nodes.size());
            snap.nodes.push_back(node);
        }
        for (int i = 0; i < 128; ++i)
            snap.processingOrder.push_back("node_" + juce::String((i * 37) % 128));
        snap.processingOrder.push_back("absent");
        snap.processingOrder.push_back("node_0");
        verify(snap); // missing or invalid hash entries use legacy scan
        snap.buildProcessingNodeIndex();
        expect(snap.processingNodeIndexReady);
        expectEquals((int)snap.processingNodeIndices.size(), 130);
        verify(snap);
        expect(snap.processingNodeAt(128) == nullptr);
        const auto copied = snap;
        verify(copied);
        auto moved = std::move(snap);
        verify(moved);
        moved.processingNodeIndices.pop_back(); // malformed length falls back
        verify(moved);

        beginTest("Final published order includes master retirement and old generations");
        RoutingGraph graph;
        auto* source = graph.addNode("Source", RoutingNodeType::Track, "source");
        auto* bus = graph.addNode("Bus", RoutingNodeType::Bus, "bus");
        expect(source && bus);
        if (!source || !bus) return;
        const auto sourceId = source->id, busId = bus->id;
        expect(graph.connect(sourceId, busId, ConnectionType::Send) != nullptr);
        const auto old = graph.getSnapshotPublisher().get();
        expect(old->processingNodeIndexReady);
        verify(*old);
        expect(graph.disconnect(sourceId, "master", ConnectionType::Direct));
        const auto retired = graph.getSnapshotPublisher().get();
        expect(retired->processingNodeIndexReady);
        verify(*retired);
        expect(!retired->processingOrder.empty());
        if (!retired->processingOrder.empty())
        {
            const auto* last = retired->processingNodeAt(retired->processingOrder.size() - 1);
            expect(last != nullptr && last->id == "master");
        }
        graph.publishSnapshotOnly();
        const auto next = graph.getSnapshotPublisher().get();
        verify(*next);
        verify(*retired);
        verify(*old);
    }
};
static PlaylistNodeOrderIndexTests playlistNodeOrderIndexTests;

// Paired microbenchmark of the exact snapshot traversal used by track fanout.
// No engine-level CPU claim: graph creation, plugin DSP and audio mixing are
// deliberately excluded. Both paths visit the SAME immutable edge storage.
class PlaylistFanoutPairedBenchmark final : public juce::UnitTest
{
public:
    PlaylistFanoutPairedBenchmark()
        : juce::UnitTest("playlist.routing.fanout.paired", "APEX.Arrangement") {}
    void runTest() override
    {
        beginTest("Paired indexed and full-scan fanout traversal");
        constexpr int trials = 8, repeats = 64, routesPerSource = 4, passes = 3;
        const auto frequency = juce::Time::getHighResolutionTicksPerSecond();
        expect(frequency > 0);
        if (frequency <= 0) return;
        for (const int sources : {8, 32, 128})
        {
            RoutingSnapshot snap;
            std::vector<juce::String> ids;
            for (int i = 0; i < sources; ++i)
                ids.push_back("source_" + juce::String(i));
            // Interleave edges across sources, retaining original edge order.
            for (int route = 0; route < routesPerSource; ++route)
                for (int i = 0; i < sources; ++i)
                {
                    RoutingSnapshot::EdgeSnapshot edge;
                    edge.sourceNodeId = ids[(size_t)i];
                    edge.destNodeId = "master";
                    edge.type = route == 0 ? ConnectionType::PreSend
                              : route == 3 ? ConnectionType::Sidechain
                                           : ConnectionType::Direct;
                    edge.active = (i + route) % 7 != 0;
                    edge.bypassed = (i + route) % 11 == 0;
                    snap.edges.push_back(edge);
                }
            snap.buildOutgoingEdgeIndex();

            struct Result { uint64_t visits = 0, accepted = 0, hash = 0; double us = 0; };
            const auto measure = [&](bool indexed)
            {
                // QA fixture only, no readers or concurrent publications.
                snap.outgoingEdgeIndexReady = indexed;
                Result result;
                const auto start = juce::Time::getHighResolutionTicks();
                for (int repeat = 0; repeat < repeats; ++repeat)
                    for (const auto& source : ids)
                    {
                        const auto outgoing = snap.outgoingEdges(source);
                        for (int pass = 0; pass < passes; ++pass)
                            for (const auto& edge : outgoing)
                            {
                                ++result.visits;
                                if (edge.sourceNodeId != source || !edge.active || edge.bypassed)
                                    continue;
                                const int stage = edge.type == ConnectionType::PreSend ? 0
                                                : edge.type == ConnectionType::Sidechain ? 2 : 1;
                                if (stage != pass) continue;
                                ++result.accepted;
                                const auto ordinal = static_cast<uint64_t>(&edge - snap.edges.data());
                                // Unsigned overflow is intentional: order-sensitive checksum.
                                result.hash = result.hash * 1099511628211ull + ordinal + 1;
                            }
                    }
                const auto end = juce::Time::getHighResolutionTicks();
                result.us = (end - start) * 1.0e6 / static_cast<double>(frequency);
                return result;
            };
            const auto warmLegacy = measure(false);
            const auto warmIndexed = measure(true);
            const auto expectedLegacy = uint64_t(repeats) * sources * passes * snap.edges.size();
            const auto expectedIndexed = uint64_t(repeats) * passes * snap.edges.size();
            expect(warmLegacy.accepted > 0 && warmLegacy.accepted == warmIndexed.accepted);
            expect(warmLegacy.hash == warmIndexed.hash);
            std::array<double, trials> legacyTimes{}, indexedTimes{};
            int failures = 0;
            for (int i = 0; i < trials; ++i)
            {
                Result legacy, indexed;
                // Four AB and four BA trials reduce order/cache bias.
                if (i % 2 == 0) { legacy = measure(false); indexed = measure(true); }
                else { indexed = measure(true); legacy = measure(false); }
                const bool equivalent = legacy.visits == expectedLegacy &&
                    indexed.visits == expectedIndexed &&
                    legacy.accepted == warmLegacy.accepted && indexed.accepted == legacy.accepted &&
                    legacy.hash == warmLegacy.hash && indexed.hash == legacy.hash &&
                    std::isfinite(legacy.us) && std::isfinite(indexed.us) &&
                    legacy.us >= 0.0 && indexed.us >= 0.0;
                expect(equivalent);
                if (!equivalent) ++failures;
                legacyTimes[(size_t)i] = legacy.us;
                indexedTimes[(size_t)i] = indexed.us;
            }
            std::sort(legacyTimes.begin(), legacyTimes.end());
            std::sort(indexedTimes.begin(), indexedTimes.end());
            const auto median = [](const auto& times)
            { return (times[3] + times[4]) * 0.5; };
            logMessage("[PLAYLIST-FANOUT-PAIRED] sources=" + juce::String(sources)
                + " edges=" + juce::String(static_cast<int>(snap.edges.size()))
                + " trials=8 repeats=64 legacy_visits=" + juce::String(static_cast<juce::int64>(expectedLegacy))
                + " indexed_visits=" + juce::String(static_cast<juce::int64>(expectedIndexed))
                + " legacy_median_us=" + juce::String(median(legacyTimes),3)
                + " indexed_median_us=" + juce::String(median(indexedTimes),3)
                + " failures=" + juce::String(failures));
            // Timing is reported, not a flaky CI pass/fail threshold.
        }
    }
};
static PlaylistFanoutPairedBenchmark playlistFanoutPairedBenchmark;

juce::File writeStereoWav(float leftLevel, float rightLevel, int numSamples, const juce::String& tag, bool varying=false, int sampleRate=44100)
{
    const auto dir = juce::File::getSpecialLocation(juce::File::tempDirectory)
        .getChildFile("APEX_TT_" + tag + "_" + juce::Uuid().toString().substring(0, 8));
    dir.createDirectory();
    const auto file = dir.getChildFile("stereo_import.wav");

    // Minimal canonical PCM WAV: 44-byte header + interleaved 16-bit stereo.
    // Written manually — fully deterministic, no JUCE writer dependency.
    const int bytesPerSample = 2;
    const int numChannels = 2;
    const int dataBytes = numSamples * numChannels * bytesPerSample;

    juce::MemoryBlock block((size_t) 44 + (size_t) dataBytes);
    auto* d = static_cast<uint8_t*> (block.getData());
    auto putU32 = [d](int pos, uint32_t v)
    {
        d[pos]     = (uint8_t) (v & 0xff);
        d[pos + 1] = (uint8_t) ((v >> 8) & 0xff);
        d[pos + 2] = (uint8_t) ((v >> 16) & 0xff);
        d[pos + 3] = (uint8_t) ((v >> 24) & 0xff);
    };
    auto putU16 = [d](int pos, uint16_t v)
    {
        d[pos]     = (uint8_t) (v & 0xff);
        d[pos + 1] = (uint8_t) ((v >> 8) & 0xff);
    };

    std::memcpy(d, "RIFF", 4);
    putU32(4, 36u + (uint32_t) dataBytes);
    std::memcpy(d + 8, "WAVE", 4);
    std::memcpy(d + 12, "fmt ", 4);
    putU32(16, 16u);
    putU16(20, 1);                        // PCM
    putU16(22, (uint16_t) numChannels);
    putU32(24, (uint32_t) sampleRate);
    putU32(28, (uint32_t) (sampleRate * numChannels * bytesPerSample));
    putU16(32, (uint16_t) (numChannels * bytesPerSample));
    putU16(34, 16);                       // bits per sample
    std::memcpy(d + 36, "data", 4);
    putU32(40, (uint32_t) dataBytes);

    for (int s = 0; s < numSamples; ++s)
    {
        auto putSample = [d](int idx, float v)
        {
            const int32_t iv = (int32_t) (juce::jlimit(-1.0f, 1.0f, v) * 32767.0f);
            d[idx]     = (uint8_t) (iv & 0xff);
            d[idx + 1] = (uint8_t) ((iv >> 8) & 0xff);
        };
        putSample(44 + s * 4, varying ? leftLevel*static_cast<float>(0.65*std::sin(s*0.071)+0.35*std::cos(s*0.013)) : leftLevel);
        putSample(46 + s * 4, varying ? rightLevel*static_cast<float>(0.55*std::cos(s*0.047)+0.45*std::sin(s*0.019)) : rightLevel);
    }

    file.replaceWithData(block.getData(), block.getSize());
    return file;
}

class TrackCreationInputTests final : public juce::UnitTest
{
public:
    TrackCreationInputTests() : juce::UnitTest("TrackCreation.Input", "APEX.TrackCreation") {}

    void runTest() override
    {
        beginTest("DefaultInputIsMono1");
        {
            EngineHarness h;
            auto* track = h.addTrack("Vocal");
            expect(track != nullptr);
            expectEquals(track->getInputFirstChannel(), 0, "hardware channel 1 (0-based)");
            expect(track->isInputMono(), "mono input default");
        }

        beginTest("StereoInputStillSelectable");
        {
            EngineHarness h;
            auto* track = h.addTrack("Synth");
            track->setInputSource(0, false); // Stereo 1/2
            expect(!track->isInputMono(), "stereo remains selectable");
            expectEquals(track->getInputFirstChannel(), 0);
            // Persisted value survives a state round trip.
            const auto state = track->getState();
            Track restored("restored_id", "Synth");
            restored.restoreState(state);
            expect(!restored.isInputMono(), "stereo choice persists");
            expectEquals(restored.getInputFirstChannel(), 0);
        }

        beginTest("BusHasNoHardwareInput");
        {
            QuickTrackColorSystem colors(7);
            TrackManager tracks;
            RoutingGraph graph;
            MasterRouteStateCore masterRoute(graph);
            BubblegumSendStateCore sends;
            QuickTrackBuilderCore builder(tracks, graph, masterRoute, sends, colors);

            const auto* busRole = QuickTrackRoleCatalog::findById("doubles_bus");
            auto result = builder.createBatch({ { busRole, 1 } });
            expect(result.ok());
            auto* track = tracks.getTrack(result.created[0].trackId);
            expect(track != nullptr);
            expect(!track->isInputMono(), "bus has no mono hardware input");
            expectEquals((int) track->getRole(), (int) TrackRole::Bus);
        }

        beginTest("MonoInputPlaysCenteredStereo");
        {
            EngineHarness h;
            auto* track = h.addTrack("Lead Vocal");
            track->setArmed(true);

            // Feed a deterministic mono input (channel 1 only).
            juce::AudioBuffer<float> monoInput(1, 512);
            monoInput.clear();
            for (int s = 0; s < 512; ++s)
                monoInput.setSample(0, s, 0.5f);

            // Let ramps settle across several blocks.
            for (int i = 0; i < 4; ++i)
            {
                h.engine.setLiveInputBuffer(&monoInput, 512, 1);
                juce::AudioBuffer<float> out(2, 512);
                h.processInto(out);
            }

            juce::AudioBuffer<float> out(2, 512);
            h.engine.setLiveInputBuffer(&monoInput, 512, 1);
            h.processInto(out);

            const float* L = out.getReadPointer(0);
            const float* R = out.getReadPointer(1);

            float maxAbs = 0.0f;
            bool centered = true;
            for (int s = 0; s < 512; ++s)
            {
                maxAbs = juce::jmax(maxAbs, std::fabs(L[s]));
                if (std::fabs(L[s] - R[s]) > 0.002f)
                    centered = false;
            }
            expect(centered, "mono input plays CENTERED (L == R)");
            expect(maxAbs > 0.2f, "mono signal present in both channels: " + juce::String(maxAbs));
            expect(maxAbs < 1.0f, "no overshoot");
        }

        beginTest("MixerPolaritySwitchAffectsRealRoutedAudioWithoutTouchingSource");
        {
            EngineHarness h;
            auto* track = h.addTrack("Snare Bottom");
            track->setArmed(true);

            juce::AudioBuffer<float> input(1, 512);
            for (int sample = 0; sample < 512; ++sample)
                input.setSample(0, sample, 0.5f);

            auto captureStereo = [&h, &input]()
            {
                juce::AudioBuffer<float> output(2, 512);
                // The production volume/mute paths can ramp; use steady state.
                for (int block = 0; block < 6; ++block)
                {
                    h.engine.setLiveInputBuffer(&input, 512, 1);
                    h.processInto(output);
                }
                return std::pair<float, float> { output.getSample(0, 256),
                                                 output.getSample(1, 256) };
            };

            const auto normal = captureStereo();
            expect(normal.first > 0.2f, "normal signal is audible");
            expect(std::abs(normal.first - normal.second) < 0.002f,
                   "normal mono input centered L/R");

            track->setPolarityInverted(true);
            // A real AudioEngine callback starts its 64-sample transition at
            // the previously established output gain; no +/-1 sign jump.
            juce::AudioBuffer<float> transition(2, 512);
            h.engine.setLiveInputBuffer(&input, 512, 1);
            h.processInto(transition);
            expect(std::abs(transition.getSample(0, 0) - normal.first) < 0.08f,
                   "real routed gain ramps continuously at first inverted sample");
            expect(transition.getSample(0, 100) < -0.2f,
                   "real routed gain has settled negative by sample 100");
            expect(std::abs(transition.getSample(0, 0)
                            - transition.getSample(1, 0)) < 0.002f,
                   "same transition gain is applied to both output channels");

            const auto inverted = captureStereo();
            expect(inverted.first < -0.2f, "actual routed left channel inverted");
            expect(inverted.second < -0.2f, "actual routed right channel inverted");
            expect(std::abs(normal.first + inverted.first) < 0.02f,
                   "normal + inverted left audio cancels");
            expect(std::abs(normal.second + inverted.second) < 0.02f,
                   "normal + inverted right audio cancels");

            track->setPolarityInverted(false);
            h.engine.setLiveInputBuffer(&input, 512, 1);
            h.processInto(transition);
            expect(std::abs(transition.getSample(0, 0) - inverted.first) < 0.08f,
                   "real routed gain ramps continuously when Ø is turned off");
            expect(transition.getSample(0, 100) > 0.2f,
                   "real routed gain has settled positive by sample 100");

            const auto restored = captureStereo();
            expect(std::abs(normal.first - restored.first) < 0.02f,
                   "turning Ø off restores actual left audio");
            expect(std::abs(normal.second - restored.second) < 0.02f,
                   "turning Ø off restores actual right audio");
        }

        beginTest("PreFaderSendIsSingleTapAndPolarityFeedsBus");
        {
            EngineHarness h;
            auto* source = h.addTrack("Snare Top");
            source->setArmed(true);
            auto* sourceNode = h.graph.getNodeByTrackId(source->getID());

            auto* returnTrack = h.tracks.createTrack("Snare Parallel Bus");
            returnTrack->setRole(TrackRole::Bus);
            auto* returnNode = h.graph.addNode("Snare Parallel Bus",
                                                RoutingNodeType::Bus,
                                                returnTrack->getID());
            expect(sourceNode != nullptr && returnNode != nullptr,
                   "source and bus have routed graph nodes");

            if (sourceNode != nullptr && returnNode != nullptr)
            {
                // Isolate one PreSend path. The pre-fader tap must not be
                // emitted again by the post-fader fanout.
                const auto removed = h.graph.disconnect(
                    sourceNode->id, "master", ConnectionType::Direct);
                auto* preSend = h.graph.connect(
                    sourceNode->id, returnNode->id, ConnectionType::PreSend);
                expect(removed, "track direct-master edge removed for send-only test");
                expect(preSend != nullptr, "pre-fader send to bus connected");

                juce::AudioBuffer<float> input(1, 512);
                for (int sample = 0; sample < 512; ++sample)
                    input.setSample(0, sample, 0.5f);

                auto capture = [&]()
                {
                    juce::AudioBuffer<float> output(2, 512);
                    for (int block = 0; block < 8; ++block)
                    {
                        h.engine.setLiveInputBuffer(&input, 512, 1);
                        h.processInto(output);
                    }
                    return std::pair<float, float> {
                        output.getSample(0, 256), output.getSample(1, 256) };
                };

                source->setVolume(0.1f);
                const auto sendLowFader = capture();
                expect(sendLowFader.first > 0.1f,
                       "real PreSend reaches bus and master with low source fader");
                expect(std::abs(sendLowFader.first - sendLowFader.second) < 0.005f,
                       "pre-fader send remains stereo centered");

                source->setVolume(1.0f);
                const auto sendHighFader = capture();
                expect(std::abs(sendLowFader.first - sendHighFader.first) < 0.02f,
                       "one pre-fader send is independent of source fader (no post-fader duplicate)");
                expect(std::abs(sendLowFader.second - sendHighFader.second) < 0.02f,
                       "right channel has no duplicate post-fader send");

                source->setPolarityInverted(true);
                const auto invertedSource = capture();
                expect(invertedSource.first < -0.1f && invertedSource.second < -0.1f,
                       "Ø on source affects the pre-fader send after its transition");
                expect(std::abs(sendHighFader.first + invertedSource.first) < 0.02f,
                       "inverted source send cancels its normal pre-fader signal");

                returnTrack->setPolarityInverted(true);
                const auto invertedBoth = capture();
                expect(invertedBoth.first > 0.1f && invertedBoth.second > 0.1f,
                       "independent Ø on bus restores positive sign");
                expect(std::abs(sendHighFader.first - invertedBoth.first) < 0.02f,
                       "inverting source and bus twice preserves magnitude");

                source->setPolarityInverted(false);
                returnTrack->setPolarityInverted(false);
                const auto restored = capture();
                expect(std::abs(restored.first - sendHighFader.first) < 0.02f,
                       "restored bus and source preserve normal routed audio");
            }
        }

        beginTest("ImportedStereoPlaybackUnaffected");
        {
            // CONTRACT UNDER TEST (spec): the Mono-1 recording-input default
            // is a recording/monitoring property. It must NEVER convert
            // imported stereo playback into mono or alter the decoded
            // clip data — imported stereo plays back full L/R.
            const int numSamples = 2048;
            const auto file = writeStereoWav(0.25f, 0.75f, numSamples, "stereo_import");
            expect(file.existsAsFile(), "stereo wav written");

            EngineHarness h;
            auto* track = h.addTrack("Instrumental / Beat"); // Mono 1 default input
            expect(track->isInputMono(), "track carries the Mono 1 recording default");

            auto* clip = h.clips.createAudioClip("stereo beat", file);
            expect(clip != nullptr, "stereo clip created");

            auto loaded = h.audioFiles.loadForClip(clip->getID(), file, true);
            expect(loaded.success, "stereo file decoded");
            clip->setTrackID(track->getID());
            clip->setStartPosition(0);
            clip->setLength((SamplePosition) numSamples);
            clip->setSourceStartSample(0);
            clip->setSourceEndSample(numSamples);

            // 1) The decoded source stays FULL STEREO (2 channels, L != R).
            const auto handle = h.audioFiles.getCachedAudioSnapshot(clip->getID());
            expect(handle != nullptr, "decoded handle present");
            if (handle != nullptr)
            {
                const auto& buffer = handle->getBufferRef();
                expectEquals(buffer.getNumChannels(), 2, "imported source remains 2-channel");
                expectEquals(buffer.getNumSamples(), numSamples, "full source length decoded");
                const float l0 = buffer.getSample(0, 100);
                const float r0 = buffer.getSample(1, 100);
                expect(std::fabs(l0 - 0.25f) < 0.01f, "left channel content intact");
                expect(std::fabs(r0 - 0.75f) < 0.01f, "right channel content intact");
                expect(std::fabs(r0 - l0) > 0.4f, "channels differ — true stereo source");
            }

            // 2) Changing the recording input source NEVER touches the
            //    decoded playback data or clip geometry.
            const auto before = h.audioFiles.getCachedAudioSnapshot(clip->getID());
            const auto clipLengthBefore = clip->getLength();
            track->setInputSource(0, true);  // Mono 1 (the new default)
            track->setInputSource(2, false); // Stereo 3/4 — any valid selection
            const auto after = h.audioFiles.getCachedAudioSnapshot(clip->getID());
            expect(clip->getLength() == clipLengthBefore, "clip length untouched by input changes");
            if (before != nullptr && after != nullptr)
            {
                expectEquals(after->getBufferRef().getNumChannels(), 2,
                             "input selection never converts playback channel mode");
                bool identical = true;
                for (int ch = 0; ch < 2 && identical; ++ch)
                    for (int s = 0; s < 256 && identical; ++s)
                        if (before->getBufferRef().getSample(ch, s) != after->getBufferRef().getSample(ch, s))
                            identical = false;
                expect(identical, "decoded playback data bit-identical across input changes");
            }

            // 3) The engine's live-render path still executes with a playing
            //    transport (the clip render loop is exercised without error).
            h.transport.play();
            for (int i = 0; i < 8; ++i)
                h.processBlocks(1);
            h.transport.stop();
            expect(true, "engine clip-render path executed while playing");
        }
    }
};

static TrackCreationInputTests trackCreationInputTests;

// Separate arrangement category so the focused playlist CI exercises the
// production routing callback, not merely the detached shadow renderer.
class PlaylistLiveCallbackProofTests final : public juce::UnitTest
{
public:
    PlaylistLiveCallbackProofTests()
        : juce::UnitTest("playlist.callback.real.engine.v1", "APEX.Arrangement") {}

    void runTest() override
    {
        using Audit=AudioEngine::PlaylistAudit;
        using Descriptor=SoundEngine::PlaylistIdentityRenderDescriptor;
        beginTest("Real routed PCM: shadow parity and unchanged audible output");
        constexpr int extent=65536;
        const auto file=writeStereoWav(0.25f,0.75f,extent,"playlist_callback");
        expect(file.existsAsFile());
        {
            EngineHarness h;
            auto* track=h.addTrack("Live comping audit");
            expect(track!=nullptr);if(!track)return;
            auto* clip=h.clips.createAudioClip("Identity stereo",file);
            expect(clip!=nullptr);if(!clip)return;
            const auto loaded=h.audioFiles.loadForClip(clip->getID(),file,true);
            expect(loaded.success);if(!loaded.success)return;
            clip->setTrackID(track->getID());
            clip->setPlaylistId("main");
            clip->setPlaylistAudible(true);
            clip->setStartPosition(0);
            clip->setLength(extent);
            clip->setSourceStartSample(0);
            clip->setSourceEndSample(extent);
            auto pcm=h.audioFiles.getCachedAudioSnapshot(clip->getID());
            expect(pcm!=nullptr);if(!pcm)return;
            auto makeSnapshot=[&](uint64_t generation,bool silent)
            {
                auto snapshot=std::make_unique<Audit::Snapshot>();
                snapshot->generation=generation;
                if(!silent)
                {
                    auto d=Descriptor::capture(*clip,pcm,44100.0,{true,true});
                    if(!d)return std::unique_ptr<const Audit::Snapshot>{};
                    snapshot->clips.push_back(std::move(d));
                }
                return std::unique_ptr<const Audit::Snapshot>(std::move(snapshot));
            };
            // Attach only while the callback is quiescent. Warm up without
            // a published snapshot so the existing gain/transport ramps
            // settle before asserting steady-state PCM equivalence.
            auto owned=std::make_unique<Audit>(track->getID(),512);
            auto* audit=owned.get();
            h.engine.setPlaylistCallbackAuditForTests(std::move(owned));
            h.transport.play();
            h.processBlocks(20);
            juce::AudioBuffer<float> reference(2,512);
            h.processInto(reference);
            expect(reference.getMagnitude(0,0,512)>0.05f);
            expect(reference.getMagnitude(1,0,512)>reference.getMagnitude(0,0,512));
            auto initial=makeSnapshot(1,false);
            expect(initial!=nullptr);if(!initial)return;
            expect(audit->publish(initial));
            auto checkOutput=[&](int size)
            {
                juce::AudioBuffer<float> actual(2,size);
                h.processInto(actual);
                float difference=0.f;
                bool finite=true;
                for(int ch=0;ch<2;++ch)
                    for(int i=0;i<size;++i)
                    {
                        const float value=actual.getSample(ch,i);
                        const float expected=reference.getSample(ch,i);
                        if(!std::isfinite(value) || !std::isfinite(expected))finite=false;
                        else difference=std::max(difference,std::abs(value-expected));
                    }
                expect(finite && difference<=1.0e-6f,
                       "Audit must not change audible master PCM");
            };
            for(int size:{31,64,128,256,512})checkOutput(size);
            auto counts=audit->counts();
            expectEquals(counts.compared,uint32_t(5));
            expectEquals(counts.mismatched,uint32_t(0));
            expectEquals(counts.rejected,uint32_t(0));
            beginTest("Repeated publication: bounded callback partitions and non-audible transitions");
            uint64_t generation=2;
            for(int repeat=0;repeat<12;++repeat)
            {
                // Identical content, new immutable generation.
                auto next=makeSnapshot(generation++,false);
                expect(audit->publish(next));
                for(int size:{31,64,128,256,512})checkOutput(size);
            }
            counts=audit->counts();
            expect(counts.transitions>=12);
            expectEquals(counts.mismatched,uint32_t(0));
            expectEquals(counts.rejected,uint32_t(0));
            beginTest("Concurrent immutable publication bursts during actual routed callbacks");
            constexpr int rounds=96,burst=8;
            std::vector<std::unique_ptr<const Audit::Snapshot>> prepared;
            prepared.reserve(rounds*burst);
            for(int i=0;i<rounds*burst;++i)
            {
                auto next=makeSnapshot(generation++,false);
                expect(next!=nullptr);if(!next)return;
                prepared.push_back(std::move(next));
            }
            // The message-thread fixture captures all Clip/cache state before
            // starting the publisher. Only immutable ownership moves on the
            // writer thread; it never touches the live clip or engine state.
            std::atomic<int> requested{0},finished{0};
            int accepted=0,deferred=0,ownershipErrors=0;
            const auto preStress=audit->counts();
            std::thread publisher([&]
            {
                for(int round=1;round<=rounds;++round)
                {
                    while(requested.load(std::memory_order_acquire)<round)
                        std::this_thread::yield();
                    for(int i=0;i<burst;++i)
                    {
                        auto& pending=prepared[static_cast<std::size_t>((round-1)*burst+i)];
                        if(audit->publish(pending))
                        {
                            ++accepted;
                            if(pending)++ownershipErrors;
                        }
                        else
                        {
                            ++deferred;
                            if(!pending)++ownershipErrors;
                        }
                    }
                    finished.store(round,std::memory_order_release);
                }
            });
            constexpr int sizes[]={31,64,128,256,512};
            for(int round=1;round<=rounds;++round)
            {
                requested.store(round,std::memory_order_release);
                checkOutput(sizes[(round-1)%5]);
                // Control/test thread only. No waiting inside AudioEngine.
                while(finished.load(std::memory_order_acquire)<round)
                    std::this_thread::yield();
            }
            publisher.join();
            expectEquals(accepted+deferred,rounds*burst);
            expect(accepted>0,"At least one concurrent publication accepted");
            expectEquals(ownershipErrors,0);
            counts=audit->counts();
            expectEquals((counts.compared-preStress.compared)+
                         (counts.transitions-preStress.transitions),uint32_t(rounds));
            expectEquals(counts.mismatched,preStress.mismatched);
            expectEquals(counts.rejected,preStress.rejected);
            logMessage("Playlist callback publication: accepted="+juce::String(accepted)
                       +" deferred="+juce::String(deferred));
            // Drain outgoing and coalesced generations before forcing the
            // deterministic mismatch below. Each block exceeds the fade.
            for(int i=0;i<3;++i)checkOutput(512);
            beginTest("Intentional shadow mismatch is detected without modifying the real signal");
            auto empty=makeSnapshot(generation++,true);
            expect(audit->publish(empty));
            checkOutput(512); // transition ends within this callback
            const auto before=audit->counts();
            checkOutput(512); // empty snapshot cannot match non-silent legacy
            counts=audit->counts();
            expectEquals(counts.compared,before.compared+1);
            expectEquals(counts.mismatched,before.mismatched+1);
            beginTest("Explicit same-position seek discards obsolete transition history");
            // A new identity snapshot would normally transition from the
            // empty generation. Explicit seek to the expected next sample
            // must instead adopt it directly, even though positions agree.
            auto restored=makeSnapshot(generation++,false);
            expect(audit->publish(restored));
            const auto oldEpoch=h.transport.playlistTransportEpoch();
            const auto samePosition=h.transport.getPosition();
            h.transport.setPosition(samePosition);
            const auto seekEpoch=h.transport.playlistTransportEpoch();
            expect(seekEpoch!=oldEpoch);
            expect(h.transport.getPosition()==samePosition);
            const auto preSeek=audit->counts();
            checkOutput(512);
            const auto postSeek=audit->counts();
            expectEquals(postSeek.compared,preSeek.compared+1);
            expectEquals(postSeek.transitions,preSeek.transitions);
            expectEquals(postSeek.mismatched,preSeek.mismatched);
            expectEquals(h.transport.playlistTransportEpoch(),seekEpoch);
            checkOutput(128);
            expectEquals(h.transport.playlistTransportEpoch(),seekEpoch);
            beginTest("Loop boundary diagnostic coverage and recovery");
            expect(!Audit::crossesLoopBoundary(100,64,50,164));
            expect(Audit::crossesLoopBoundary(100,65,50,164));
            expect(Audit::crossesLoopBoundary(100,512,90,110));
            expect(Audit::crossesLoopBoundary(164,1,50,164));
            expect(!Audit::crossesLoopBoundary(100,64,164,164));
            expect(Audit::crossesLoopBoundary(100,1,-1,164));
            expect(!Audit::crossesLoopBoundary(
                std::numeric_limits<int64_t>::max()-1,1,0,
                std::numeric_limits<int64_t>::max()));
            expect(Audit::crossesLoopBoundary(
                std::numeric_limits<int64_t>::max()-1,2,0,
                std::numeric_limits<int64_t>::max()));
            const auto edge=h.transport.getPosition();
            h.transport.setLoopRange(edge-1024,edge+64);
            h.transport.setLooping(true);
            const auto preEdge=audit->counts();
            juce::AudioBuffer<float> exact(2,64);
            h.processInto(exact);
            expect(h.transport.getPosition()==edge-1024);
            const auto postEdge=audit->counts();
            expectEquals(postEdge.compared,preEdge.compared+1);
            expectEquals(postEdge.loopBoundarySkipped,preEdge.loopBoundarySkipped);
            juce::AudioBuffer<float> contiguous(2,128);
            h.processInto(contiguous);
            const auto recoveredLoop=audit->counts();
            expectEquals(recoveredLoop.compared,postEdge.compared+1);
            const auto near=h.transport.getPosition();
            // Deliberately shorter than the callback: multiple wraps would
            // be required by a sample-accurate graph renderer.
            h.transport.setLoopRange(near-16,near+31);
            h.processInto(contiguous);
            const auto skipped=audit->counts();
            expectEquals(skipped.loopBoundarySkipped,recoveredLoop.loopBoundarySkipped+1);
            expectEquals(skipped.compared,recoveredLoop.compared);
            expectEquals(skipped.transitions,recoveredLoop.transitions);
            expectEquals(skipped.mismatched,recoveredLoop.mismatched);
            expectEquals(skipped.rejected,recoveredLoop.rejected);
            expect(h.transport.getPosition()==near-16+(128-31)%47);
            h.transport.setLooping(false);
            h.processInto(contiguous);
            const auto resumedLoop=audit->counts();
            expectEquals(resumedLoop.compared,skipped.compared+1);
            expectEquals(resumedLoop.transitions,skipped.transitions);
            expectEquals(resumedLoop.mismatched,skipped.mismatched);
            h.transport.stop();
            expect(h.transport.playlistTransportEpoch()!=seekEpoch);
            h.processBlocks(2);
            h.engine.setPlaylistCallbackAuditForTests(nullptr);
        }
        file.getParentDirectory().deleteRecursively();
    }
};
static PlaylistLiveCallbackProofTests playlistLiveCallbackProofTests;

class PlaylistAuditSessionLifecycleTests final : public juce::UnitTest
{
public:
    PlaylistAuditSessionLifecycleTests()
        :juce::UnitTest("playlist.audit.session.lifecycle.v1","APEX.Arrangement"){}
    void runTest() override
    {
        using Status=SoundEngine::PlaylistAuditSession::Status;
        EngineHarness h;
        auto* track=h.addTrack("Session owner");
        expect(track!=nullptr);if(!track)return;
        const auto id=track->getID();
        auto proof=[](const DAW::AudioClip&)
        {return SoundEngine::PlaylistIdentityRenderDescriptor::Eligibility{true,true};};
        auto tick=[&](uint64_t revision,bool stable=true)
        {return h.engine.tickPlaylistAuditSessionForTests(revision,stable,proof);};
        beginTest("Explicit diagnostic session capture and suspension");
        expect(tick(0)==Status::Suspended);
        expect(!h.engine.configurePlaylistAuditSessionForTests("missing",512));
        expect(!h.engine.configurePlaylistAuditSessionForTests(id,0));
        expect(h.engine.configurePlaylistAuditSessionForTests(id,512));
        expect(tick(0)==Status::Published);
        expect(tick(0)==Status::Idle);
        expect(tick(1,false)==Status::Suspended);
        expect(tick(1)==Status::Published);
        h.engine.invalidatePlaylistAuditSessionForTests();
        expect(tick(1)==Status::Published);
        beginTest("Device prepare and release retire the previous session");
        h.engine.prepare(44100,512);
        expect(tick(2)==Status::Suspended);
        expect(h.engine.configurePlaylistAuditSessionForTests(id,512));
        expect(tick(2)==Status::Published);
        h.engine.releaseResources();
        expect(tick(2)==Status::Suspended);
        h.engine.prepare(44100,512);
        expect(h.engine.configurePlaylistAuditSessionForTests(id,512));
        expect(tick(3)==Status::Published);
        beginTest("Subsystem replacement retires project-specific snapshot ownership");
        h.engine.setSubsystems(&h.tracks,&h.clips,&h.transport,&h.graph,&h.audioFiles);
        expect(tick(3)==Status::Suspended);
    }
};
static PlaylistAuditSessionLifecycleTests playlistAuditSessionLifecycleTests;

#if APEX_ENABLE_TEST_HOOKS
class PlaylistResampleStateRetentionTests final : public juce::UnitTest
{
public:
    PlaylistResampleStateRetentionTests()
        : juce::UnitTest("playlist.resample.state.retention","APEX.Arrangement") {}
    void runTest() override
    {
        beginTest("Resample cursor resets without destroying the retained node");
        const auto file=writeStereoWav(0.2f,0.35f,4096,"resample_retention");
        expect(file.existsAsFile());
        if(!file.existsAsFile())return;
        {
            EngineHarness h;
            auto* track=h.addTrack("Resample retention");
            auto* clip=h.clips.createAudioClip("Resample PCM",file);
            expect(track!=nullptr && clip!=nullptr);
            if(!track || !clip)return;
            const auto loaded=h.audioFiles.loadForClip(clip->getID(),file,true);
            expect(loaded.success);if(!loaded.success)return;
            clip->setTrackID(track->getID());
            clip->setPlaylistId("main");clip->setPlaylistAudible(true);
            clip->setStartPosition(0);clip->setLength(4096);
            clip->setSourceStartSample(0);clip->setSourceEndSample(4096);
            clip->setTimePitchMode(DAW::TimePitchModeIds::Resample);
            h.engine.prewarmClipDSP(clip->getID());
            h.transport.play();
            juce::AudioBuffer<float> buffer(2,512);
            h.transport.setPosition(0);
            h.processInto(buffer);
            auto counts=h.engine.getResampleReadStateCountsForTesting();
            expect(counts.first==1 && counts.second==1);
            auto history=h.engine.getClipRenderHistoryCountsForTesting();
            expect(history.first==1 && history.second==1);
            for(int i=0;i<16;++i)
            {
                h.transport.setPosition(8192);
                h.processInto(buffer);
                counts=h.engine.getResampleReadStateCountsForTesting();
                expect(counts.first==1 && counts.second==0);
                history=h.engine.getClipRenderHistoryCountsForTesting();
                expect(history.first==1 && history.second==0);
                h.transport.setPosition(0);
                h.processInto(buffer);
                counts=h.engine.getResampleReadStateCountsForTesting();
                expect(counts.first==1 && counts.second==1);
                history=h.engine.getClipRenderHistoryCountsForTesting();
                expect(history.first==1 && history.second==1);
            }
            beginTest("Drained device prepare prunes deleted history and keeps inactive live clips");
            const auto survivorId=clip->getID();
            clip->setPlaylistAudible(false);
            constexpr int churn=16;
            std::array<std::weak_ptr<const AudioFileManager::CachedAudio>, churn> retiredHandles;
            AudioFileManager::CachedAudioHandle externalOwner;
            for(int i=0;i<churn;++i)
            {
                auto* transient=h.clips.createAudioClip("Transient PCM",file);
                expect(transient!=nullptr);if(!transient)return;
                const auto id=transient->getID();
                expect(id!=survivorId);
                const auto transientLoad=h.audioFiles.loadForClip(id,file,true);
                expect(transientLoad.success);if(!transientLoad.success)return;
                transient->setTrackID(track->getID());
                transient->setPlaylistId("main");transient->setPlaylistAudible(true);
                transient->setStartPosition(0);transient->setLength(4096);
                transient->setSourceStartSample(0);transient->setSourceEndSample(4096);
                transient->setTimePitchMode(DAW::TimePitchModeIds::Resample);
                h.engine.prewarmClipDSP(id);
                retiredHandles[static_cast<size_t>(i)]=h.audioFiles.getCachedAudioSnapshot(id);
                if(i==0)externalOwner=h.audioFiles.getCachedAudioSnapshot(id);
                h.transport.setPosition(0);
                h.processInto(buffer);
                expect(h.engine.getResampleReadStateCountsForTesting().first==static_cast<size_t>(i+2));
                expect(h.engine.getClipRenderHistoryCountsForTesting().first==static_cast<size_t>(i+2));
                expect(h.clips.deleteClip(id));
                h.audioFiles.unloadClip(id);
                expect(!retiredHandles[static_cast<size_t>(i)].expired());
            }
            const auto retained=h.engine.getClipResourceCountsForTesting();
            for(size_t i=0;i<retained.size();++i)
            {
                // Pan/gain are lazy and mode-dependent; all other maps were
                // explicitly prewarmed or populated by the render path.
                if(i!=8 && i!=9)expect(retained[i]==static_cast<size_t>(churn+1));
            }
            // No device/offline renderer is admitted in this synchronous fixture.
            h.transport.stop();
            h.engine.prepare(44100.0,512);
            expect(h.engine.getResampleReadStateCountsForTesting().first==1);
            expect(h.engine.getClipRenderHistoryCountsForTesting().first==1);
            const auto reclaimed=h.engine.getClipResourceCountsForTesting();
            for(size_t i=0;i<reclaimed.size();++i)
            {
                expect(reclaimed[i]<=1);
                if(i!=8 && i!=9)expect(reclaimed[i]==1);
            }
            // The engine released deleted cache wrappers, not other owners.
            for(int i=1;i<churn;++i)
                expect(retiredHandles[static_cast<size_t>(i)].expired());
            expect(!retiredHandles[0].expired());
            expect(externalOwner && externalOwner->getBufferRef().getNumSamples()==4096);
            externalOwner.reset();
            h.audioFiles.collectRetiredAudioOnControlThread();
            expect(retiredHandles[0].expired());
            auto* survivor=dynamic_cast<AudioClip*>(h.clips.getClip(survivorId));
            expect(survivor!=nullptr);if(!survivor)return;
            survivor->setPlaylistAudible(true);
            h.transport.play();
            h.transport.setPosition(0);
            h.processInto(buffer);
            expect(h.engine.getResampleReadStateCountsForTesting().second==1);
            expect(h.engine.getClipRenderHistoryCountsForTesting().second==1);
            h.transport.stop();
            h.engine.releaseResources();
            counts=h.engine.getResampleReadStateCountsForTesting();
            expect(counts.first==0 && counts.second==0);
            history=h.engine.getClipRenderHistoryCountsForTesting();
            expect(history.first==0 && history.second==0);
        }
        file.getParentDirectory().deleteRecursively();
    }
};
static PlaylistResampleStateRetentionTests playlistResampleStateRetentionTests;

class PlaylistCacheRetirementTests final : public juce::UnitTest
{
public:
    PlaylistCacheRetirementTests()
        : juce::UnitTest("playlist.cache.publisher.retirement","APEX.Arrangement") {}
    void runTest() override
    {
        beginTest("More than 256 retired cache versions remain safe for existing readers");
        const auto file=writeStereoWav(0.2f,0.35f,4096,"cache_retirement");
        expect(file.existsAsFile());if(!file.existsAsFile())return;
        {
            AudioFileManager manager;
            const auto prepared=manager.prepareAudioFile(file,true);
            expect(prepared.result.success);if(!prepared.result.success)return;
            const ClipID id="retirement-fixture";
            constexpr int versions=300;
            std::array<AudioFileManager::CachedAudioHandle,versions> readers;
            std::array<std::weak_ptr<const AudioFileManager::CachedAudio>,versions> retired;
            for(int i=0;i<versions;++i)
            {
                expect(manager.publishPreparedForClip(id,prepared).success);
                readers[static_cast<size_t>(i)]=manager.getCachedAudioSnapshot(id);
                expect(readers[static_cast<size_t>(i)]!=nullptr);
                retired[static_cast<size_t>(i)]=readers[static_cast<size_t>(i)];
            }
            manager.unloadClip(id);
            expect(!manager.getCachedAudioSnapshot(id));
            for(const auto& weak:retired)expect(!weak.expired());
            // This simulates readers dropping ownership on the audio thread;
            // no retired wrapper may be destroyed by those drops.
            std::thread reader([&readers](){for(auto& handle:readers)handle.reset();});
            reader.join();
            for(const auto& weak:retired)expect(!weak.expired());
            manager.collectRetiredAudioOnControlThread();
            for(const auto& weak:retired)expect(weak.expired());

            beginTest("Engine adopts every new cache publication beyond old ring capacity");
            EngineHarness h;
            auto* track=h.addTrack("Cache retirement");
            auto* clip=h.clips.createAudioClip("Cache PCM",file);
            expect(track!=nullptr && clip!=nullptr);if(!track || !clip)return;
            const auto clipId=clip->getID();
            const auto enginePrepared=h.audioFiles.prepareAudioFile(file,true);
            expect(enginePrepared.result.success);if(!enginePrepared.result.success)return;
            expect(h.audioFiles.publishPreparedForClip(clipId,enginePrepared).success);
            clip->setTrackID(track->getID());
            clip->setPlaylistId("main");clip->setPlaylistAudible(true);
            clip->setStartPosition(0);clip->setLength(4096);
            clip->setSourceStartSample(0);clip->setSourceEndSample(4096);
            h.transport.play();
            juce::AudioBuffer<float> buffer(2,64);
            for(int i=0;i<24;++i)h.processInto(buffer);
            for(int i=0;i<versions;++i)
            {
                std::weak_ptr<const AudioFileManager::CachedAudio> previous=h.audioFiles.getCachedAudioSnapshot(clipId);
                expect(h.audioFiles.publishPreparedForClip(clipId,enginePrepared).success);
                expect(!previous.expired());
                h.transport.setPosition(0);
                h.processInto(buffer);
                expect(!previous.expired());
                h.audioFiles.collectRetiredAudioOnControlThread();
                expect(previous.expired());
                expect(h.transport.getPosition()==64);
                for(int ch=0;ch<2;++ch)
                    for(int sample=0;sample<64;++sample)
                        expect(std::isfinite(buffer.getSample(ch,sample)));
            }
            h.transport.stop();
        }
        file.getParentDirectory().deleteRecursively();
    }
};
static PlaylistCacheRetirementTests playlistCacheRetirementTests;

class PlaylistConcurrentCacheTests final : public juce::UnitTest
{
public:
    PlaylistConcurrentCacheTests()
        : juce::UnitTest("playlist.cache.concurrent.qualification","APEX.Arrangement") {}
    void runTest() override
    {
        beginTest("Reader survives concurrent replacement, normalize, revert, share, unload and clear");
        const auto file=writeStereoWav(0.2f,0.35f,4096,"cache_concurrent");
        expect(file.existsAsFile());if(!file.existsAsFile())return;
        {
            AudioFileManager manager;
            const auto prepared=manager.prepareAudioFile(file,true);
            expect(prepared.result.success);if(!prepared.result.success)return;
            const ClipID id="concurrent-target", source="concurrent-source";
            constexpr int rounds=72;
            for(int i=0;i<rounds;++i)
            {
                const int operation=i%6;
                expect(manager.publishPreparedForClip(id,prepared).success);
                expect(manager.publishPreparedForClip(source,prepared).success);
                if(operation==2)
                    expect(manager.normalizePeak(id,0,0,-6.f)==AudioFileManager::NormalizeResult::Applied);
                auto initial=manager.getCachedAudioSnapshot(id);
                expect(initial!=nullptr);if(!initial)return;
                const float oldSample=initial->getBufferRef().getSample(0,128);
                std::weak_ptr<const AudioFileManager::CachedAudio> old=initial;
                initial.reset();
                std::mutex mutex;
                std::condition_variable cv;
                bool acquired=false, published=false;
                bool readerOK=false;
                std::thread reader([&]()
                {
                    auto held=manager.getCachedAudioSnapshot(id);
                    {
                        std::lock_guard<std::mutex> lock(mutex);
                        acquired=true;
                    }
                    cv.notify_one();
                    {
                        std::unique_lock<std::mutex> lock(mutex);
                        cv.wait(lock,[&](){return published;});
                    }
                    // Read the retained immutable PCM and acquire the newest
                    // live version only after the publisher has mutated it.
                    const auto latest=manager.getCachedAudioSnapshot(id);
                    const bool removed=operation==4 || operation==5;
                    readerOK=held && held->getBufferRef().getNumSamples()==4096
                        && held->getBufferRef().getSample(0,128)==oldSample
                        && (removed ? !latest : latest && latest!=held
                            && latest->getBufferRef().getNumSamples()==4096);
                });
                {
                    std::unique_lock<std::mutex> lock(mutex);
                    cv.wait(lock,[&](){return acquired;});
                }
                const auto gen=manager.getChangeGeneration();
                bool success=true;
                switch(operation)
                {
                    case 0: success=manager.publishPreparedForClip(id,prepared).success;break;
                    case 1: success=manager.normalizePeak(id,0,0,-6.f)==AudioFileManager::NormalizeResult::Applied;break;
                    case 2: success=manager.togglePeakNormalize(id,0,0,-6.f)==AudioFileManager::NormalizeResult::Applied;break;
                    case 3: manager.shareForClip(source,id);break;
                    case 4: manager.unloadClip(id);break;
                    case 5: manager.clearAll();break;
                }
                manager.collectRetiredAudioOnControlThread();
                const bool retainedWhileHeld=!old.expired();
                const bool generationAdvanced=manager.getChangeGeneration()>gen;
                {
                    std::lock_guard<std::mutex> lock(mutex);
                    published=true;
                }
                cv.notify_one();
                reader.join();
                expect(success);
                expect(generationAdvanced);
                expect(retainedWhileHeld);
                expect(readerOK);
                expect(!old.expired());
                manager.collectRetiredAudioOnControlThread();
                expect(old.expired());
                const auto latest=manager.getCachedAudioSnapshot(id);
                if(operation<4)
                {
                    expect(latest!=nullptr);
                    if(latest)
                    {
                        const auto& pcm=latest->getBufferRef();
                        const float expectedPeak=operation==1
                            ? juce::Decibels::decibelsToGain(-6.f)
                            : prepared.decodedSource->getBufferRef().getMagnitude(1,0,4096);
                        expectWithinAbsoluteError(pcm.getMagnitude(1,0,4096),expectedPeak,1.0e-5f);
                    }
                }
                else expect(!latest);
            }
            logMessage("[PLAYLIST-CACHE-CONCURRENT] rounds=72 operations=6 retained_reader=1");
        }
        file.getParentDirectory().deleteRecursively();
    }
};
static PlaylistConcurrentCacheTests playlistConcurrentCacheTests;

class PlaylistConcurrentPlaybackTests final : public juce::UnitTest
{
public:
    PlaylistConcurrentPlaybackTests()
        : juce::UnitTest("playlist.cache.concurrent.playback","APEX.Arrangement") {}
    void runTest() override
    {
        beginTest("Actual engine playback with concurrent cache publisher and settled PCM oracle");
        constexpr int rounds=128, writes=4, frames=64, sourceFrames=65536;
        constexpr double rate=44100.0, budget=frames*1.0e6/rate;
        const auto a=writeStereoWav(0.20f,0.35f,sourceFrames,"concurrent_play_a");
        const auto b=writeStereoWav(-0.20f,-0.35f,sourceFrames,"concurrent_play_b");
        struct Cleanup
        {
            juce::File a,b;
            ~Cleanup(){a.getParentDirectory().deleteRecursively();b.getParentDirectory().deleteRecursively();}
        } cleanup{a,b};
        expect(a.existsAsFile() && b.existsAsFile());
        if(!a.existsAsFile() || !b.existsAsFile())return;
        EngineHarness h;
        auto* track=h.addTrack("Concurrent playback");
        auto* clip=h.clips.createAudioClip("Cache stress PCM",a);
        expect(track!=nullptr && clip!=nullptr);if(!track || !clip)return;
        const auto id=clip->getID();
        const auto positive=h.audioFiles.prepareAudioFile(a,true);
        const auto negative=h.audioFiles.prepareAudioFile(b,true);
        expect(positive.result.success && negative.result.success);
        if(!positive.result.success || !negative.result.success)return;
        expect(h.audioFiles.publishPreparedForClip(id,positive).success);
        clip->setTrackID(track->getID());
        clip->setPlaylistId("main");clip->setPlaylistAudible(true);
        clip->setStartPosition(0);clip->setLength(sourceFrames);
        clip->setSourceStartSample(0);clip->setSourceEndSample(sourceFrames);
        h.transport.play();
        juce::AudioBuffer<float> buffer(2,frames);
        // The clip gain ramps from zero with a 10 ms one-pole time
        // constant. 24 x 64 frames is only 34.8 ms at 44.1 kHz:
        // it is not a settled PCM oracle at the 1e-5 tolerance.
        constexpr int warmup=256, stableBlocks=8;
        static_assert((warmup+stableBlocks+2*rounds)*frames<sourceFrames,
            "Fixture must not run past its constant PCM source");
        for(int i=0;i<warmup;++i)h.processInto(buffer);
        std::array<float,2> reference{};
        for(int ch=0;ch<2;++ch)
        {
            reference[static_cast<size_t>(ch)]=buffer.getSample(ch,frames/2);
            expect(reference[static_cast<size_t>(ch)]>0.01f);
        }
        double baselineMaxDelta=0.0;
        bool baselineFinite=true;
        for(int i=0;i<stableBlocks;++i)
        {
            h.processInto(buffer);
            for(int ch=0;ch<2;++ch)
                for(int sample=0;sample<frames;++sample)
                {
                    const auto actual=buffer.getSample(ch,sample);
                    baselineFinite=baselineFinite && std::isfinite(actual);
                    baselineMaxDelta=std::max(baselineMaxDelta,
                        std::abs(static_cast<double>(actual)-reference[static_cast<size_t>(ch)]));
                }
        }
        logMessage("[PLAYLIST-CACHE-ORACLE] warmup=256 stable_blocks=8 baseline_max_delta="
            +juce::String(baselineMaxDelta,9)+" finite="+juce::String(baselineFinite?1:0));
        expect(baselineFinite && baselineMaxDelta<=1.0e-5,
            "PCM reference must be stable before concurrent publications");
        if(!baselineFinite || baselineMaxDelta>1.0e-5)
        {
            h.transport.stop();
            return;
        }
        const auto initial=h.transport.getPosition();
        const auto ticksPerSecond=static_cast<double>(juce::Time::getHighResolutionTicksPerSecond());
        expect(ticksPerSecond>0.0);if(ticksPerSecond<=0.0)return;
        std::mutex mutex;
        std::condition_variable cv;
        int requested=0,started=0,completed=0;
        int publisherFailures=0;
        std::array<int64_t,rounds> publicationStart{},publicationEnd{};
        std::thread publisher([&]()
        {
            for(int i=0;i<rounds;++i)
            {
                {
                    std::unique_lock<std::mutex> lock(mutex);
                    cv.wait(lock,[&](){return requested>i;});
                    publicationStart[static_cast<size_t>(i)]=juce::Time::getHighResolutionTicks();
                    started=i+1;
                }
                cv.notify_one();
                for(int j=0;j<writes;++j)
                {
                    // Finish even rounds negative and odd rounds positive.
                    const auto& next=((i+j)&1)?negative:positive;
                    if(!h.audioFiles.publishPreparedForClip(id,next).success)
                        ++publisherFailures;
                }
                publicationEnd[static_cast<size_t>(i)]=juce::Time::getHighResolutionTicks();
                {
                    std::lock_guard<std::mutex> lock(mutex);
                    completed=i+1;
                }
                cv.notify_one();
            }
        });
        std::array<double,rounds> contended{},settled{};
        int overlap=0,contendedOverruns=0,settledOverruns=0,pcmFailures=0;
        double settledMaxDelta=0.0;
        int settledSignFailures=0;
        for(int i=0;i<rounds;++i)
        {
            {
                std::lock_guard<std::mutex> lock(mutex);
                requested=i+1;
            }
            cv.notify_one();
            {
                std::unique_lock<std::mutex> lock(mutex);
                cv.wait(lock,[&](){return started>i;});
            }
            const auto t0=juce::Time::getHighResolutionTicks();
            h.processInto(buffer);
            const auto t1=juce::Time::getHighResolutionTicks();
            contended[static_cast<size_t>(i)]=(t1-t0)*1.0e6/ticksPerSecond;
            if(contended[static_cast<size_t>(i)]>budget)++contendedOverruns;
            for(int ch=0;ch<2;++ch)
                for(int sample=0;sample<frames;++sample)
                    if(!std::isfinite(buffer.getSample(ch,sample)))++pcmFailures;
            {
                std::unique_lock<std::mutex> lock(mutex);
                cv.wait(lock,[&](){return completed>i;});
            }
            if(t0<publicationEnd[static_cast<size_t>(i)] &&
               publicationStart[static_cast<size_t>(i)]<t1)++overlap;
            const auto t2=juce::Time::getHighResolutionTicks();
            h.processInto(buffer);
            const auto t3=juce::Time::getHighResolutionTicks();
            settled[static_cast<size_t>(i)]=(t3-t2)*1.0e6/ticksPerSecond;
            if(settled[static_cast<size_t>(i)]>budget)++settledOverruns;
            // No publication is active here. Require the entire block to
            // match the warmed constant PCM (the two files differ in sign).
            for(int ch=0;ch<2;++ch)
                for(int sample=0;sample<frames;++sample)
                {
                    const float expected=reference[static_cast<size_t>(ch)]*((i&1)?1.f:-1.f);
                    const auto actual=buffer.getSample(ch,sample);
                    if(std::isfinite(actual))
                        settledMaxDelta=std::max(settledMaxDelta,
                            std::abs(static_cast<double>(actual)-expected));
                    if(!std::isfinite(actual) || std::abs(actual-expected)>1.0e-5f)
                        ++pcmFailures;
                    if(!std::isfinite(actual) || (actual*expected<=0.f))
                        ++settledSignFailures;
                }
        }
        publisher.join();
        const auto finalPosition=h.transport.getPosition();
        h.transport.stop();
        h.audioFiles.collectRetiredAudioOnControlThread();
        expectEquals(publisherFailures,0);
        expectEquals(pcmFailures,0);
        expectEquals(settledSignFailures,0);
        logMessage("[PLAYLIST-CACHE-PCM] settled_samples=16384 max_delta="
            +juce::String(settledMaxDelta,9)+" sign_failures="+juce::String(settledSignFailures));
        expect(finalPosition==initial+2*rounds*frames);
        std::sort(contended.begin(),contended.end());
        std::sort(settled.begin(),settled.end());
        const auto p99=[](const auto& values){return values[126];};
        logMessage("[PLAYLIST-CACHE-STRESS] rounds=128 writes=512 callbacks=256 overlap="+juce::String(overlap)
            +" contended_p99_us="+juce::String(p99(contended),3)
            +" contended_max_us="+juce::String(contended.back(),3)
            +" settled_p99_us="+juce::String(p99(settled),3)
            +" settled_max_us="+juce::String(settled.back(),3)
            +" budget_us="+juce::String(budget,3)
            +" contended_overruns="+juce::String(contendedOverruns)
            +" settled_overruns="+juce::String(settledOverruns)
            +" publication_failures="+juce::String(publisherFailures)
            +" pcm_failures="+juce::String(pcmFailures));
    }
};
static PlaylistConcurrentPlaybackTests playlistConcurrentPlaybackTests;

// A real JUCE hosted processor, with a physical fixed-delay ring and
// matching reported latency. No external binary, no mocked audio output.
class PlaylistHostedDelayProcessor final : public juce::AudioPluginInstance
{
public:
    static constexpr int latency=73;
    PlaylistHostedDelayProcessor():juce::AudioPluginInstance(BusesProperties()
        .withInput("Input",juce::AudioChannelSet::stereo(),true)
        .withOutput("Output",juce::AudioChannelSet::stereo(),true))
    {setLatencySamples(latency);}
    const juce::String getName() const override{return "APEX Playlist Delay Fixture";}
    void prepareToPlay(double,int) override
    {for(auto& ch:ring_)ch.fill(0.f);cursor_=0;processed=0;}
    void releaseResources() override{}
    bool isBusesLayoutSupported(const BusesLayout& layout) const override
    {return layout.getMainInputChannels()==2 && layout.getMainOutputChannels()==2;}
    void processBlock(juce::AudioBuffer<float>& b,juce::MidiBuffer&) override
    {
        for(int i=0;i<b.getNumSamples();++i)
        {
            for(int ch=0;ch<2;++ch)
            {
                const auto input=b.getSample(ch,i);
                b.setSample(ch,i,ring_[ch][cursor_]);
                ring_[ch][cursor_]=input;
            }
            cursor_=(cursor_+1)%latency;
            ++processed;
        }
        if (insideCallbackForTests) insideCallbackForTests();
        if(auto* transport=restartTransportOnNextBlock)
        {
            restartTransportOnNextBlock=nullptr;
            transport->applyPlayRT(transport->getPosition());
        }
    }
    void processBlock(juce::AudioBuffer<double>&,juce::MidiBuffer&) override{}
    bool hasEditor() const override{return false;}
    juce::AudioProcessorEditor* createEditor() override{return nullptr;}
    bool acceptsMidi() const override{return false;}
    bool producesMidi() const override{return false;}
    double getTailLengthSeconds() const override{return 73.0/44100.0;}
    int getNumPrograms() override{return 1;}
    int getCurrentProgram() override{return 0;}
    void setCurrentProgram(int) override{}
    const juce::String getProgramName(int) override{return {};}
    void changeProgramName(int,const juce::String&) override{}
    void getStateInformation(juce::MemoryBlock&) override{}
    void setStateInformation(const void*,int) override{}
    void fillInPluginDescription(juce::PluginDescription& d) const override
    {
        d.name=getName();d.descriptiveName=d.name;d.pluginFormatName="APEX Test";
        d.manufacturerName="APEX";d.version="1";d.uniqueId=0x504c4431;
        d.deprecatedUid=d.uniqueId;d.numInputChannels=2;d.numOutputChannels=2;
    }
    int64_t processed=0; // single-thread fixture
    TransportController* restartTransportOnNextBlock=nullptr;
    std::function<void()> insideCallbackForTests; // QA only
private:
    std::array<std::array<float,latency>,2> ring_{};
    int cursor_=0;
};

// Timing intentionally excluded: the hosted fixture blocks inside the real
// callback to force publication before callback exit, independent of OS
// scheduling. This does not prove that an individual cache read overlaps a
// write; the natural stress test remains separate.
class PlaylistControlledPublicationTests final : public juce::UnitTest
{
public:
    PlaylistControlledPublicationTests()
        : juce::UnitTest("playlist.cache.controlled.publication", "APEX.Arrangement") {}
    void runTest() override
    {
        beginTest("Publication completes inside an actual hosted audio callback");
        constexpr int rounds=32, frames=256, warmup=80, sourceFrames=65536;
        static_assert((warmup+8+3*rounds)*frames<sourceFrames,"Constant source coverage");
        const auto a=writeStereoWav(0.20f,0.35f,sourceFrames,"controlled_pub_a");
        const auto b=writeStereoWav(-0.20f,-0.35f,sourceFrames,"controlled_pub_b");
        struct Cleanup { juce::File a,b; ~Cleanup(){a.getParentDirectory().deleteRecursively();b.getParentDirectory().deleteRecursively();} } cleanup{a,b};
        expect(a.existsAsFile() && b.existsAsFile());
        if(!a.existsAsFile() || !b.existsAsFile())return;
        EngineHarness h;
        auto* track=h.addTrack("Controlled publication");
        auto* clip=h.clips.createAudioClip("Controlled PCM",a);
        expect(track && clip);
        if(!track || !clip)return;
        const auto id=clip->getID();
        const auto positive=h.audioFiles.prepareAudioFile(a,true);
        const auto negative=h.audioFiles.prepareAudioFile(b,true);
        expect(positive.result.success && negative.result.success);
        if(!positive.result.success || !negative.result.success)return;
        const auto initialPublish=h.audioFiles.publishPreparedForClip(id,positive);
        expect(initialPublish.success);if(!initialPublish.success)return;
        clip->setTrackID(track->getID());clip->setPlaylistId("main");clip->setPlaylistAudible(true);
        clip->setStartPosition(0);clip->setLength(sourceFrames);
        clip->setSourceStartSample(0);clip->setSourceEndSample(sourceFrames);
        auto chain=std::make_shared<PluginChainCore>();
        chain->prepare(44100.0,512);
        auto plugin=std::make_unique<PlaylistHostedDelayProcessor>();
        auto* probe=plugin.get();
        const auto slot=chain->appendPluginInstanceForTesting(std::move(plugin));
        expectEquals(slot,0);if(slot!=0)return;
        auto chains=std::make_shared<AudioEngine::PluginChainSnapshotMap>();
        (*chains)[track->getID()]=chain;
        auto latencies=std::make_shared<AudioEngine::ChainLatencyMap>();
        (*latencies)[track->getID()]=chain->totalLatencySamples();
        h.engine.publishPluginChainsSnapshot(chains);
        h.engine.publishChainLatencies(latencies);
        h.engine.markMasterPdcDirty();
        h.transport.play();
        juce::AudioBuffer<float> buffer(2,frames);
        for(int i=0;i<warmup;++i)h.processInto(buffer);
        std::array<float,2> reference{{buffer.getSample(0,frames/2),buffer.getSample(1,frames/2)}};
        bool stable=reference[0]>0.01f && reference[1]>0.01f;
        for(int i=0;i<8;++i)
        {
            h.processInto(buffer);
            for(int ch=0;ch<2;++ch)
                for(int j=0;j<frames;++j)
                    stable=stable && std::isfinite(buffer.getSample(ch,j)) &&
                        std::abs(buffer.getSample(ch,j)-reference[(size_t)ch])<=1.0e-5f;
        }
        expect(stable,"Warm PCM reference");if(!stable){h.transport.stop();return;}
        const auto initial=h.transport.getPosition();
        std::mutex mutex;
        std::condition_variable cv;
        int requested=0,completed=0,publisherFailures=0,published=0;
        bool stop=false;
        std::thread publisher([&]()
        {
            for(int i=0;i<rounds;++i)
            {
                {
                    std::unique_lock<std::mutex> lock(mutex);
                    cv.wait(lock,[&]{return stop || requested>i;});
                    if(stop)return;
                }
                for(int j=0;j<4;++j)
                {
                    const auto& next=((i+j)&1)?negative:positive;
                    if(!h.audioFiles.publishPreparedForClip(id,next).success)++publisherFailures;
                    ++published;
                }
                {std::lock_guard<std::mutex> lock(mutex);completed=i+1;}
                cv.notify_all();
            }
        });
        bool armed=false,hookEntered=false,hookCompleted=false;
        int forced=0,pcmFailures=0,compared=0,roundsDone=0;
        double maxDelta=0.0;
        probe->insideCallbackForTests=[&]()
        {
            if(!armed)return;
            armed=false;hookEntered=true;
            std::unique_lock<std::mutex> lock(mutex);
            const auto target=++requested;
            cv.notify_all();
            hookCompleted=cv.wait_for(lock,std::chrono::seconds(5),[&]{return completed>=target;});
        };
        for(int i=0;i<rounds;++i)
        {
            armed=true;hookEntered=false;hookCompleted=false;
            h.processInto(buffer);
            if(!hookEntered || !hookCompleted)break;
            ++forced;
            for(int ch=0;ch<2;++ch)
                for(int j=0;j<frames;++j)
                    if(!std::isfinite(buffer.getSample(ch,j)))++pcmFailures;
            // Drain hosted latency and any programme PDC before the oracle.
            h.processInto(buffer);
            h.processInto(buffer);
            for(int ch=0;ch<2;++ch)
                for(int j=0;j<frames;++j)
                {
                    const auto actual=buffer.getSample(ch,j);
                    const auto expected=reference[(size_t)ch]*((i&1)?1.f:-1.f);
                    ++compared;
                    if(!std::isfinite(actual) || std::abs(actual-expected)>1.0e-5f)++pcmFailures;
                    if(std::isfinite(actual))maxDelta=std::max(maxDelta,std::abs(double(actual)-expected));
                }
            ++roundsDone;
        }
        probe->insideCallbackForTests={};
        {std::lock_guard<std::mutex> lock(mutex);stop=true;}
        cv.notify_all();publisher.join();
        const auto finalPosition=h.transport.getPosition();h.transport.stop();
        h.audioFiles.collectRetiredAudioOnControlThread();
        expectEquals(forced,rounds);
        expectEquals(roundsDone,rounds);
        expectEquals(published,rounds*4);
        expectEquals(publisherFailures,0);
        expectEquals(compared,rounds*frames*2);
        expectEquals(pcmFailures,0);
        expect(finalPosition==initial+3*rounds*frames);
        logMessage("[PLAYLIST-CONTROLLED-PUBLICATION] rounds=32 forced="+juce::String(forced)
            +" writes="+juce::String(published)+" compared="+juce::String(compared)
            +" max_delta="+juce::String(maxDelta,9)+" publication_failures="+juce::String(publisherFailures)
            +" pcm_failures="+juce::String(pcmFailures));
    }
};
static PlaylistControlledPublicationTests playlistControlledPublicationTests;

class PlaylistDenseGraphStressTests final : public juce::UnitTest
{
public:
    PlaylistDenseGraphStressTests()
        : juce::UnitTest("playlist.routing.dense.stress", "APEX.Arrangement") {}
    void runTest() override
    {
        beginTest("Dense real graph segmented playback, transport and finite PCM");
        constexpr int measured=128, warmup=24, loopLength=192, sourceFrames=65536;
        constexpr double rate=44100.0;
        const auto file=writeStereoWav(0.005f,0.008f,sourceFrames,"dense_graph");
        struct Cleanup { juce::File f; ~Cleanup(){f.getParentDirectory().deleteRecursively();} } cleanup{file};
        expect(file.existsAsFile());if(!file.existsAsFile())return;
        const auto frequency=double(juce::Time::getHighResolutionTicksPerSecond());
        expect(frequency>0.0);if(frequency<=0.0)return;
        for(int tracks:{16,32})
            for(int frames:{64,256,512})
            {
                EngineHarness h;
                auto chains=std::make_shared<AudioEngine::PluginChainSnapshotMap>();
                auto latencies=std::make_shared<AudioEngine::ChainLatencyMap>();
                PlaylistHostedDelayProcessor* probe=nullptr;
                for(int k=0;k<tracks;++k)
                {
                    auto* track=h.addTrack("Dense "+juce::String(k));
                    auto* clip=h.clips.createAudioClip("Dense PCM",file);
                    expect(track && clip);if(!track || !clip)return;
                    const auto loaded=h.audioFiles.loadForClip(clip->getID(),file,true);
                    expect(loaded.success);if(!loaded.success)return;
                    clip->setTrackID(track->getID());clip->setPlaylistId("main");clip->setPlaylistAudible(true);
                    clip->setStartPosition(0);clip->setLength(sourceFrames);
                    clip->setSourceStartSample(0);clip->setSourceEndSample(sourceFrames);
                    if(k==0)
                    {
                        auto chain=std::make_shared<PluginChainCore>();
                        chain->prepare(rate,512);
                        auto plugin=std::make_unique<PlaylistHostedDelayProcessor>();
                        probe=plugin.get();
                        const auto slot=chain->appendPluginInstanceForTesting(std::move(plugin));
                        expectEquals(slot,0);if(slot!=0)return;
                        (*chains)[track->getID()]=chain;
                        (*latencies)[track->getID()]=chain->totalLatencySamples();
                    }
                }
                h.engine.publishPluginChainsSnapshot(chains);
                h.engine.publishChainLatencies(latencies);
                h.engine.markMasterPdcDirty();
                h.transport.play();h.processBlocks(20);
                h.transport.setPosition(0);
                h.transport.setLoopRange(0,loopLength);h.transport.setLooping(true);
                juce::AudioBuffer<float> buffer(2,frames);
                const juce::AudioSourceChannelInfo range(buffer);
                MasterBusEngine master;master.prepare(rate,512);
                master.getCeiling().setMode(MasterCeilingCore::Mode::Off);
                master.getDither().setMode(MasterDitherCore::Mode::Off);
                ClickStateModel clickState;
                ClickEngineCore click;click.setSubsystems(&h.transport,&clickState);click.prepare(rate,512);
                ControlRoomEngine room;room.prepare(rate,512);
                const auto dispatch=[&]{
                    return PlaylistSegmentedMonitorProof::process(h.engine,master,click,room,range,8);
                };
                for(int i=0;i<warmup;++i)expect(dispatch());
                const auto initial=h.transport.getPosition();
                const auto processedBefore=probe->processed;
                const double budget=frames*1.0e6/rate;
                std::array<double,measured> times{};
                int failures=0,nonfinite=0,overruns=0,segments=0;
                float peak=0.0f;
                for(int i=0;i<measured;++i)
                {
                    const auto pos=h.transport.getPosition();
                    if(pos<0 || pos>=loopLength)++failures;
                    segments+=int(1+(pos+frames-1)/loopLength);
                    const auto start=juce::Time::getHighResolutionTicks();
                    const bool ok=dispatch();
                    const auto end=juce::Time::getHighResolutionTicks();
                    const auto us=(end-start)*1.0e6/frequency;
                    times[(size_t)i]=us;
                    if(us>budget)++overruns;
                    if(!ok || h.transport.getPosition()!=(pos+frames)%loopLength)++failures;
                    for(int ch=0;ch<2;++ch)
                        for(int j=0;j<frames;++j)
                        {
                            const auto v=buffer.getSample(ch,j);
                            if(!std::isfinite(v))++nonfinite;
                            else peak=std::max(peak,std::abs(v));
                        }
                }
                expectEquals(failures,0);expectEquals(nonfinite,0);
                expect(peak>1.0e-5f);
                expect(probe->processed==processedBefore+int64_t(measured)*frames);
                expect(h.transport.getPosition()==(initial+int64_t(measured)*frames)%loopLength);
                std::sort(times.begin(),times.end());
                logMessage("[PLAYLIST-DENSE-STRESS] tracks="+juce::String(tracks)+" block="+juce::String(frames)
                    +" callbacks=128 segments="+juce::String(segments)
                    +" p50_us="+juce::String((times[63]+times[64])*0.5,3)
                    +" p99_us="+juce::String(times[126],3)
                    +" max_us="+juce::String(times.back(),3)
                    +" budget_us="+juce::String(budget,3)
                    +" overruns="+juce::String(overruns)+" failures="+juce::String(failures)
                    +" nonfinite="+juce::String(nonfinite)+" peak="+juce::String(peak,9));

                // Separate instrumented pass: the preceding timing sample
                // remains unmodified. Attribute graph+guards together rather
                // than claiming to isolate DSP from publication checks.
                constexpr int profiled=64;
                PlaylistSegmentedMonitorProof::StageProfile totals;
                int64_t wholeTicks=0;
                std::array<int64_t,profiled> fullTicks{}, graphTicks{};
                int worstIndex=0, profileOverruns=0;
                int profileFailures=0, expectedSegments=0;
                const auto beforeProfile=probe->processed;
                const auto profilePosition=h.transport.getPosition();
                for(int i=0;i<profiled;++i)
                {
                    const auto pos=h.transport.getPosition();
                    expectedSegments+=int(1+(pos+frames-1)/loopLength);
                    PlaylistSegmentedMonitorProof::StageProfile profile;
                    const auto start=juce::Time::getHighResolutionTicks();
                    const auto outcome=PlaylistSegmentedMonitorProof::processWithOutcome(
                        h.engine,master,click,room,range,8,&profile);
                    const auto elapsed=juce::Time::getHighResolutionTicks()-start;
                    wholeTicks+=elapsed;
                    fullTicks[static_cast<std::size_t>(i)]=elapsed;
                    graphTicks[static_cast<std::size_t>(i)]=profile.graphAndGuardsTicks;
                    if(elapsed>fullTicks[static_cast<std::size_t>(worstIndex)])worstIndex=i;
                    if(elapsed*1.0e6/frequency>budget)++profileOverruns;
                    if(outcome!=PlaylistSegmentedMonitorProof::Outcome::Completed ||
                       h.transport.getPosition()!=(pos+frames)%loopLength)++profileFailures;
                    totals.segments+=profile.segments;
                    totals.clickTicks+=profile.clickTicks;
                    totals.graphAndGuardsTicks+=profile.graphAndGuardsTicks;
                    totals.masterAndSumTicks+=profile.masterAndSumTicks;
                    totals.monitorTicks+=profile.monitorTicks;
                }
                expectEquals(profileFailures,0);
                expectEquals(totals.segments,expectedSegments);
                expect(probe->processed==beforeProfile+int64_t(profiled)*frames);
                expect(h.transport.getPosition()==(profilePosition+int64_t(profiled)*frames)%loopLength);
                const auto mean=[&](int64_t ticks){return ticks*1.0e6/frequency/profiled;};
                const auto residual=wholeTicks-totals.clickTicks-totals.graphAndGuardsTicks
                    -totals.masterAndSumTicks-totals.monitorTicks;
                logMessage("[PLAYLIST-DENSE-STAGES] tracks="+juce::String(tracks)+" block="+juce::String(frames)
                    +" callbacks=64 segments="+juce::String(totals.segments)
                    +" click_mean_us="+juce::String(mean(totals.clickTicks),3)
                    +" graph_guards_mean_us="+juce::String(mean(totals.graphAndGuardsTicks),3)
                    +" master_sum_mean_us="+juce::String(mean(totals.masterAndSumTicks),3)
                    +" monitor_mean_us="+juce::String(mean(totals.monitorTicks),3)
                    +" residual_mean_us="+juce::String(mean(residual),3)
                    +" total_mean_us="+juce::String(mean(wholeTicks),3)
                    +" failures="+juce::String(profileFailures));
                // Tail attribution uses the same callback's graph interval, not
                // unrelated percentile samples. With 64 observations nearest-rank
                // P99 equals the maximum; also report the more stable P95.
                const auto ticksToUs=[&](int64_t ticks){return ticks*1.0e6/frequency;};
                const auto worst=static_cast<std::size_t>(worstIndex);
                const auto worstTotal=fullTicks[worst];
                const auto worstGraph=graphTicks[worst];
                std::sort(fullTicks.begin(),fullTicks.end());
                std::sort(graphTicks.begin(),graphTicks.end());
                logMessage("[PLAYLIST-DENSE-TAIL] tracks="+juce::String(tracks)
                    +" block="+juce::String(frames)+" callbacks=64"
                    +" total_p95_us="+juce::String(ticksToUs(fullTicks[60]),3)
                    +" total_max_us="+juce::String(ticksToUs(worstTotal),3)
                    +" graph_p95_us="+juce::String(ticksToUs(graphTicks[60]),3)
                    +" graph_at_total_max_us="+juce::String(ticksToUs(worstGraph),3)
                    +" overruns="+juce::String(profileOverruns));
                // Independent substage pass: no change to the original timing
                // samples. Clip render is nested inside route time.
                if(tracks==32 && frames==64)
                {
                    constexpr int count=96;
                    int resetCallbacks=0, steadyCallbacks=0, subFailures=0;
                    int64_t resetTotal=0, steadyTotal=0, resetTicks=0;
                    int64_t routeTicks=0, clipTicks=0;
                    int resets=0, routes=0, renders=0;
                    const auto before=probe->processed;
                    const auto initialPosition=h.transport.getPosition();
                    for(int i=0;i<count;++i)
                    {
                        AudioEngine::PlaylistGraphProfileForTests sub;
                        const auto pos=h.transport.getPosition();
                        h.engine.setPlaylistGraphProfileForTests(&sub);
                        const auto start=juce::Time::getHighResolutionTicks();
                        const bool ok=dispatch();
                        const auto elapsed=juce::Time::getHighResolutionTicks()-start;
                        h.engine.setPlaylistGraphProfileForTests(nullptr);
                        if(!ok || h.transport.getPosition()!=(pos+frames)%loopLength)++subFailures;
                        if(sub.resets>0){++resetCallbacks;resetTotal+=elapsed;}
                        else {++steadyCallbacks;steadyTotal+=elapsed;}
                        resets+=sub.resets;routes+=sub.routes;renders+=sub.clipRenders;
                        resetTicks+=sub.resetTicks;routeTicks+=sub.routeTicks;clipTicks+=sub.clipTicks;
                        for(int ch=0;ch<2;++ch)
                            for(int s=0;s<frames;++s)
                                if(!std::isfinite(buffer.getSample(ch,s)))++subFailures;
                    }
                    expectEquals(subFailures,0);
                    expectEquals(resetCallbacks+steadyCallbacks,count);
                    expect(resetCallbacks>0 && steadyCallbacks>0);
                    expectEquals(routes,count);
                    expectEquals(renders,count*tracks);
                    expect(probe->processed==before+int64_t(count)*frames);
                    expect(h.transport.getPosition()==(initialPosition+int64_t(count)*frames)%loopLength);
                    const auto avg=[&](int64_t ticks,int n){return n>0?ticksToUs(ticks)/n:0.0;};
                    logMessage("[PLAYLIST-GRAPH-SUBSTAGES] tracks=32 block=64 callbacks=96"
                        +juce::String(" resets=")+juce::String(resets)
                        +" reset_callbacks="+juce::String(resetCallbacks)
                        +" steady_callbacks="+juce::String(steadyCallbacks)
                        +" reset_callback_mean_us="+juce::String(avg(resetTotal,resetCallbacks),3)
                        +" steady_callback_mean_us="+juce::String(avg(steadyTotal,steadyCallbacks),3)
                        +" reset_mean_per_callback_us="+juce::String(avg(resetTicks,count),3)
                        +" route_mean_us="+juce::String(avg(routeTicks,count),3)
                        +" clip_mean_us="+juce::String(avg(clipTicks,count),3)
                        +" routes="+juce::String(routes)+" renders="+juce::String(renders)
                        +" failures="+juce::String(subFailures));
                }
                // Paired identity-mode reset reuse proof. Fresh warm-up
                // at the same loop phase for each pass. Keep all original
                // uninstrumented samples and diagnostics above untouched.
                if(tracks==32 && frames==64)
                {
                    constexpr int count=96;
                    std::vector<float> reference(static_cast<std::size_t>(count*frames*2));
                    for(int order=0;order<2;++order)
                    {
                        bool haveReference=false;
                        for(bool reuse:{order==1,order!=1})
                        {
                            h.engine.setPlaylistResetReuseForTests(reuse);
                            for(int i=0;i<24;++i)expect(dispatch());
                            const auto startPosition=h.transport.getPosition();
                            const auto before=probe->processed;
                            AudioEngine::PlaylistGraphProfileForTests counters;
                            int failures=0,overruns=0;
                            float maxDelta=0.f;
                            std::array<double,count> times{};
                            for(int i=0;i<count;++i)
                            {
                                const auto pos=h.transport.getPosition();
                                h.engine.setPlaylistGraphProfileForTests(&counters);
                                const auto start=juce::Time::getHighResolutionTicks();
                                const bool ok=dispatch();
                                const auto duration=juce::Time::getHighResolutionTicks()-start;
                                h.engine.setPlaylistGraphProfileForTests(nullptr);
                                times[static_cast<std::size_t>(i)]=ticksToUs(duration);
                                if(times[static_cast<std::size_t>(i)]>budget)++overruns;
                                if(!ok || h.transport.getPosition()!=(pos+frames)%loopLength)++failures;
                                for(int ch=0;ch<2;++ch)
                                    for(int s=0;s<frames;++s)
                                    {
                                        const auto sample=buffer.getSample(ch,s);
                                        const auto idx=static_cast<std::size_t>((i*2+ch)*frames+s);
                                        if(!std::isfinite(sample))++failures;
                                        else if(haveReference)
                                            maxDelta=std::max(maxDelta,std::abs(sample-reference[idx]));
                                        else reference[idx]=sample;
                                    }
                            }
                            h.engine.setPlaylistResetReuseForTests(false);
                            expectEquals(failures,0);
                            expect(probe->processed==before+int64_t(count)*frames);
                            expect(h.transport.getPosition()==startPosition);
                            expect(counters.timePitchResetRequests>0);
                            expect(reuse ? counters.timePitchResetsSkipped>0 : counters.timePitchResetsSkipped==0);
                            expect(counters.timePitchResetsSkipped<=counters.timePitchResetRequests);
                            if(haveReference)expect(maxDelta<=1.0e-5f);
                            std::sort(times.begin(),times.end());
                            logMessage("[PLAYLIST-RESET-REUSE] tracks=32 block=64 callbacks=96 mode="
                                +juce::String(reuse?"reuse":"legacy")+" order="+juce::String(order==0?"AB":"BA")
                                +" requests="+juce::String(counters.timePitchResetRequests)
                                +" skipped="+juce::String(counters.timePitchResetsSkipped)
                                +" p50_us="+juce::String((times[47]+times[48])*0.5,3)
                                +" p99_us="+juce::String(times[95],3)
                                +" overruns="+juce::String(overruns)
                                +" pcm_compared="+juce::String(haveReference?1:0)
                                +" max_delta="+juce::String(maxDelta,9)+" failures="+juce::String(failures));
                            haveReference=true;
                        }
                    }
                }
                // Separate paired timing with no graph profiling sink.
                // Identity fixture only: active DSP equivalence is tested
                // independently. Repeated AB/BA order limits order bias.
                if(tracks==32 && frames==64)
                {
                    constexpr int count=192;
                    for(int order=0;order<2;++order)
                    {
                        std::vector<float> reference(static_cast<std::size_t>(count*frames*2));
                        bool haveReference=false;
                        for(bool reuse:{order==1,order!=1})
                        {
                            h.engine.setPlaylistResetReuseForTests(reuse);
                            for(int i=0;i<24;++i)expect(dispatch());
                            const auto before=probe->processed;
                            const auto initialPosition=h.transport.getPosition();
                            std::array<double,count> times{};
                            int failures=0,overruns=0;
                            float maxDelta=0.f;
                            for(int i=0;i<count;++i)
                            {
                                const auto pos=h.transport.getPosition();
                                const auto start=juce::Time::getHighResolutionTicks();
                                const bool ok=dispatch();
                                const auto elapsed=juce::Time::getHighResolutionTicks()-start;
                                const auto us=ticksToUs(elapsed);
                                times[static_cast<std::size_t>(i)]=us;
                                if(us>budget)++overruns;
                                if(!ok || h.transport.getPosition()!=(pos+frames)%loopLength)++failures;
                                for(int ch=0;ch<2;++ch)
                                    for(int s=0;s<frames;++s)
                                    {
                                        const auto sample=buffer.getSample(ch,s);
                                        const auto idx=static_cast<std::size_t>((i*2+ch)*frames+s);
                                        if(!std::isfinite(sample))++failures;
                                        else if(haveReference)
                                            maxDelta=std::max(maxDelta,std::abs(sample-reference[idx]));
                                        else reference[idx]=sample;
                                    }
                            }
                            h.engine.setPlaylistResetReuseForTests(false);
                            expectEquals(failures,0);
                            expect(probe->processed==before+int64_t(count)*frames);
                            expect(h.transport.getPosition()==initialPosition);
                            if(haveReference)expect(maxDelta<=1.0e-5f);
                            std::sort(times.begin(),times.end());
                            logMessage("[PLAYLIST-RESET-QUALIFY] tracks=32 block=64 callbacks=192 mode="
                                +juce::String(reuse?"reuse":"legacy")+" order="+juce::String(order==0?"AB":"BA")
                                +" p50_us="+juce::String((times[95]+times[96])*0.5,3)
                                +" p99_us="+juce::String(times[190],3)
                                +" max_us="+juce::String(times.back(),3)
                                +" overruns="+juce::String(overruns)
                                +" pcm_compared="+juce::String(haveReference?1:0)
                                +" max_delta="+juce::String(maxDelta,9)+" failures="+juce::String(failures));
                            haveReference=true;
                        }
                    }
                }
                // Separate lookup-only experiment using the real ClipManager.
                // Warm the scratch first; keep locks and allocations outside
                // the measured interval. This is not a replacement for the
                // full callback or evidence of a production speedup.
                if(tracks==32 && frames==64)
                {
                    juce::ScopedLock lock(h.clips.getLock());
                    const auto& all=h.clips.getAllClips();
                    juce::Array<Clip*> scratch;
                    scratch.ensureStorageAllocated(all.size());
                    constexpr int rounds=256;
                    int lookupFailures=0, matched=0;
                    int64_t lookupTicks=0;
                    expectEquals(all.size(),tracks);
                    for(int i=0;i<rounds;++i)
                        for(auto* clip:all)
                        {
                            const auto t=juce::Time::getHighResolutionTicks();
                            h.clips.getClipsOnTrack(clip->getTrackID(),scratch);
                            lookupTicks+=juce::Time::getHighResolutionTicks()-t;
                            if(scratch.size()!=1 || scratch[0]!=clip)++lookupFailures;
                            else ++matched;
                        }
                    expectEquals(lookupFailures,0);
                    expectEquals(matched,rounds*tracks);
                    logMessage("[PLAYLIST-DENSE-LOOKUP] tracks=32 clips="+juce::String(all.size())
                        +" rounds=256 matched="+juce::String(matched)
                        +" lookup_per_graph_us="+juce::String(ticksToUs(lookupTicks)/rounds,3)
                        +" failures="+juce::String(lookupFailures));
                }
                h.transport.stop();
            }
    }
};
static PlaylistDenseGraphStressTests playlistDenseGraphStressTests;

class PlaylistTimePitchResetReuseTests final : public juce::UnitTest
{
public:
    PlaylistTimePitchResetReuseTests()
        : juce::UnitTest("playlist.timepitch.reset.reuse","APEX.Arrangement") {}
    void runTest() override
    {
        beginTest("Reset reuse is invalidated by prepare, state changes and render");
        ArrangementEditor::TimePitchDSPCore core;
        core.prepare(44100.0,512);
        expect(core.resetIfRequiredForTests());
        expect(!core.resetIfRequiredForTests());
        auto state=core.getState();
        core.setState(state);
        expect(!core.resetIfRequiredForTests());
        state.pitchSemitones=3.0;
        core.setState(state);
        expect(core.resetIfRequiredForTests());
        expect(!core.resetIfRequiredForTests());
        state.pitchSemitones=0.0;
        core.setState(state);
        expect(core.resetIfRequiredForTests());
        std::array<float,64> src{}, dst{};
        src.fill(0.125f);
        ArrangementEditor::TimePitchRenderRequest req;
        req.sourceData=src.data();
        req.sourceTotalSamples=64;
        req.sourceEndSample=64;
        req.outputData=dst.data();
        req.numOutputSamples=64;
        req.state=state;
        core.renderClipSegment(req);
        expect(core.resetIfRequiredForTests());
        expect(!core.resetIfRequiredForTests());
        core.prepare(48000.0,512);
        expect(core.resetIfRequiredForTests());
        expect(!core.resetIfRequiredForTests());
    }
};
static PlaylistTimePitchResetReuseTests playlistTimePitchResetReuseTests;

class PlaylistActiveResetEquivalenceTests final : public juce::UnitTest
{
public:
    PlaylistActiveResetEquivalenceTests()
        : juce::UnitTest("playlist.timepitch.reset.active.equivalence","APEX.Arrangement") {}
    void runTest() override
    {
        beginTest("Repeated clean resets preserve active time-pitch transitions and PCM");
        using namespace ArrangementEditor;
        constexpr int blocks=24, sourceCount=32768;
        std::array<float,sourceCount> source{};
        for(int i=0;i<sourceCount;++i)
            source[static_cast<std::size_t>(i)]=static_cast<float>(
                0.19*std::sin(i*0.071)+0.11*std::cos(i*0.193)
                +0.03*std::sin(i*i*0.000013));
        struct Phase { TimePitchMode mode; double pitch, stretch, formant; bool preserve; };
        const std::array<Phase,8> phases{{
            {TimePitchMode::Resample,0.0,1.0,0.0,false},
            {TimePitchMode::PitchOnly,4.0,1.0,0.0,false},
            {TimePitchMode::Stretch,0.0,1.35,0.0,false},
            {TimePitchMode::Vocal,-5.0,1.0,2.0,true},
            {TimePitchMode::PitchOnly,3.0,0.85,0.0,false},
            {TimePitchMode::Percussion,0.0,1.2,0.0,false},
            {TimePitchMode::Texture,0.0,1.5,0.0,false},
            {TimePitchMode::Resample,0.0,1.0,0.0,false}
        }};
        int cells=0, phaseCount=0, compared=0, requests=0, skipped=0, failures=0;
        double maxDelta=0.0;
        for(double rate:{44100.0,48000.0})
            for(int n:{64,256})
            {
                TimePitchDSPCore legacy, reuse;
                legacy.prepare(rate,512);
                reuse.prepare(rate,512);
                ++cells;
                std::array<float,256> l{},r{};
                for(std::size_t phase=0;phase<phases.size();++phase)
                {
                    const auto& p=phases[phase];
                    TimePitchState state;
                    state.mode=p.mode;state.pitchSemitones=p.pitch;
                    state.stretchRatio=p.stretch;state.formantSemitones=p.formant;
                    state.preserveFormants=p.preserve;
                    state.sourceSampleRate=static_cast<int>(rate);
                    if(phase==2 || phase==5)
                    {
                        const auto quality=phase==2?TimePitchQuality::High:TimePitchQuality::Balanced;
                        legacy.setQuality(quality);reuse.setQuality(quality);
                    }
                    legacy.setState(state);reuse.setState(state);
                    ++phaseCount;
                    for(int block=0;block<blocks;++block)
                    {
                        if(block==0 || block==8 || block==16)
                        {
                            // Simulate a seek or wrap, then duplicate requests
                            // with no render/state mutation between them.
                            for(int rep=0;rep<3;++rep)
                            {
                                legacy.reset();
                                const bool ran=reuse.resetIfRequiredForTests();
                                ++requests;
                                if(!ran)++skipped;
                                if(ran!=(rep==0))++failures;
                            }
                        }
                        TimePitchRenderRequest req;
                        req.sourceData=source.data();req.sourceTotalSamples=sourceCount;
                        req.sourceStartSample=(block%8)*n;
                        req.sourceEndSample=sourceCount;
                        req.numOutputSamples=n;req.state=state;req.outputSampleRate=rate;
                        for(int ch=0;ch<2;++ch)
                        {
                            req.channel=ch;
                            l.fill(123.0f);r.fill(-123.0f);
                            req.outputData=l.data();legacy.renderClipSegment(req);
                            req.outputData=r.data();reuse.renderClipSegment(req);
                            for(int s=0;s<n;++s)
                            {
                                const float x=l[static_cast<std::size_t>(s)];
                                const float y=r[static_cast<std::size_t>(s)];
                                ++compared;
                                if(!std::isfinite(x) || !std::isfinite(y))++failures;
                                else
                                {
                                    const auto delta=std::abs(double(x)-double(y));
                                    maxDelta=std::max(maxDelta,delta);
                                    if(delta>1.0e-5)++failures;
                                }
                            }
                            // The request must write only the active output range.
                            for(int s=n;s<static_cast<int>(l.size());++s)
                                if(l[static_cast<std::size_t>(s)]!=123.0f ||
                                   r[static_cast<std::size_t>(s)]!=-123.0f)++failures;
                            if(legacy.latencySamples()!=reuse.latencySamples() ||
                               legacy.getReportedLatencySamples()!=reuse.getReportedLatencySamples())++failures;
                        }
                    }
                }
            }
        expectEquals(cells,4);
        expectEquals(phaseCount,32);
        expectEquals(requests,288);
        expectEquals(skipped,192);
        expectEquals(compared,245760);
        expectEquals(failures,0);
        logMessage("[PLAYLIST-ACTIVE-RESET] cells="+juce::String(cells)
            +" phases="+juce::String(phaseCount)+" compared="+juce::String(compared)
            +" requests="+juce::String(requests)+" skipped="+juce::String(skipped)
            +" max_delta="+juce::String(maxDelta,9)+" failures="+juce::String(failures));
    }
};
static PlaylistActiveResetEquivalenceTests playlistActiveResetEquivalenceTests;

class PlaylistMixedDspGraphTests final : public juce::UnitTest
{
public:
    PlaylistMixedDspGraphTests()
        : juce::UnitTest("playlist.routing.mixed.dsp.reset","APEX.Arrangement") {}
    void runTest() override
    {
        beginTest("Mixed active and identity clips through real segmented graph");
        constexpr int sourceFrames=65536, callbacks=96, loopLength=1536;
        constexpr double rate=44100.0;
        const auto file=writeStereoWav(0.07f,0.09f,sourceFrames,"mixed_dsp_graph",true);
        struct Cleanup { juce::File f; ~Cleanup(){f.getParentDirectory().deleteRecursively();} } cleanup{file};
        expect(file.existsAsFile());if(!file.existsAsFile())return;
        const auto frequency=double(juce::Time::getHighResolutionTicksPerSecond());
        expect(frequency>0.0);if(frequency<=0.0)return;
        for(int tracks:{8,32,64})
        for(int frames:{64,256,512})
        {
            // Keep the original eight-track matrix and bound the dense cases.
            if(tracks>8 && frames==512)continue;
            std::vector<float> reference(static_cast<std::size_t>(callbacks*frames*2));
            for(bool reuse:{false,true})
            {
                // Fresh engine and hosted processor per path; no DSP state
                // from the preceding route can contaminate the comparison.
                EngineHarness h;
                auto chains=std::make_shared<AudioEngine::PluginChainSnapshotMap>();
                auto latencies=std::make_shared<AudioEngine::ChainLatencyMap>();
                PlaylistHostedDelayProcessor* probe=nullptr;
                std::vector<AudioClip*> clips(static_cast<std::size_t>(tracks),nullptr);
                for(int k=0;k<tracks;++k)
                {
                    auto* track=h.addTrack("Mixed "+juce::String(k));
                    auto* clip=h.clips.createAudioClip("Mixed PCM",file);
                    expect(track && clip);if(!track || !clip)return;
                    clips[static_cast<std::size_t>(k)]=clip;
                    const auto loaded=h.audioFiles.loadForClip(clip->getID(),file,true);
                    expect(loaded.success);if(!loaded.success)return;
                    clip->setTrackID(track->getID());
                    clip->setPlaylistId("main");clip->setPlaylistAudible(true);
                    clip->setStartPosition(0);clip->setLength(sourceFrames);
                    clip->setSourceStartSample(0);clip->setSourceEndSample(sourceFrames);
                    if(k==2){clip->setTimePitchMode(DAW::TimePitchModeIds::PitchOnly);clip->setPitchTargetFromUI(3.0f);}
                    if(k==3){clip->setTimePitchMode(DAW::TimePitchModeIds::Stretch);clip->setTimeStretch(1.25f);}
                    if(k==4){clip->setTimePitchMode(DAW::TimePitchModeIds::Vocal);clip->setPitchTargetFromUI(-4.0f);clip->setPreserveFormants(true);}
                    if(k==5){clip->setTimePitchMode(DAW::TimePitchModeIds::Resample);clip->setPitchTargetFromUI(2.0f);}
                    if(k==6){clip->setTimePitchMode(DAW::TimePitchModeIds::Percussion);clip->setTimeStretch(1.2f);}
                    if(k==0)
                    {
                        auto chain=std::make_shared<PluginChainCore>();chain->prepare(rate,512);
                        auto plugin=std::make_unique<PlaylistHostedDelayProcessor>();
                        probe=plugin.get();
                        const int slot=chain->appendPluginInstanceForTesting(std::move(plugin));
                        expectEquals(slot,0);if(slot!=0)return;
                        (*chains)[track->getID()]=chain;
                        (*latencies)[track->getID()]=chain->totalLatencySamples();
                    }
                }
                h.engine.publishPluginChainsSnapshot(chains);
                h.engine.publishChainLatencies(latencies);
                h.engine.markMasterPdcDirty();
                h.engine.setPlaylistResetReuseForTests(reuse);
                h.transport.play();h.processBlocks(20);
                h.transport.setPosition(0);
                h.transport.setLoopRange(0,loopLength);h.transport.setLooping(true);
                juce::AudioBuffer<float> buffer(2,frames);
                const juce::AudioSourceChannelInfo range(buffer);
                MasterBusEngine master;master.prepare(rate,512);
                master.getCeiling().setMode(MasterCeilingCore::Mode::Off);
                master.getDither().setMode(MasterDitherCore::Mode::Off);
                ClickStateModel clickState;
                ClickEngineCore click;click.setSubsystems(&h.transport,&clickState);click.prepare(rate,512);
                ControlRoomEngine room;room.prepare(rate,512);
                const auto dispatch=[&]{return PlaylistSegmentedMonitorProof::process(h.engine,master,click,room,range,8);};
                for(int i=0;i<24;++i)expect(dispatch());
                const auto before=probe->processed;
                const double budget=frames*1.0e6/rate;
                std::array<double,callbacks> times{};
                int failures=0,overruns=0,compared=0;
                float peak=0.f,maxDelta=0.f;
                for(int i=0;i<callbacks;++i)
                {
                    // Deterministic parameter edits between callbacks, no
                    // concurrent publication or message-thread race claimed.
                    if(i==24)clips[2]->setPitchTargetFromUI(0.0f);
                    if(i==48)clips[3]->setTimeStretch(1.0f);
                    if(i==72){clips[2]->setPitchTargetFromUI(-2.0f);clips[3]->setTimeStretch(1.15f);}
                    const auto pos=h.transport.getPosition();
                    const auto start=juce::Time::getHighResolutionTicks();
                    const bool ok=dispatch();
                    const auto us=(juce::Time::getHighResolutionTicks()-start)*1.0e6/frequency;
                    times[static_cast<std::size_t>(i)]=us;
                    if(us>budget)++overruns;
                    if(!ok || h.transport.getPosition()!=(pos+frames)%loopLength)++failures;
                    for(int ch=0;ch<2;++ch)
                        for(int s=0;s<frames;++s)
                        {
                            const auto v=buffer.getSample(ch,s);
                            const auto idx=static_cast<std::size_t>((i*2+ch)*frames+s);
                            if(!std::isfinite(v)){++failures;continue;}
                            peak=std::max(peak,std::abs(v));
                            if(reuse){++compared;maxDelta=std::max(maxDelta,std::abs(v-reference[idx]));}
                            else reference[idx]=v;
                        }
                }
                // Additional diagnostic pass, outside all timed and PCM
                // comparisons: prove reset reuse is reached in each dense case.
                const auto beforeDiagnostic=probe->processed;
                int diagnosticFailures=0;
                AudioEngine::PlaylistGraphProfileForTests counters;
                for(int i=0;i<24;++i)
                {
                    const auto pos=h.transport.getPosition();
                    h.engine.setPlaylistGraphProfileForTests(&counters);
                    const bool ok=dispatch();
                    h.engine.setPlaylistGraphProfileForTests(nullptr);
                    if(!ok || h.transport.getPosition()!=(pos+frames)%loopLength)
                        ++diagnosticFailures;
                }
                expectEquals(diagnosticFailures,0);
                expect(probe->processed==beforeDiagnostic+int64_t(24)*frames);
                expect(counters.timePitchResetRequests>0);
                expect(counters.timePitchResetsSkipped<=counters.timePitchResetRequests);
                expect(reuse ? counters.timePitchResetsSkipped>0 : counters.timePitchResetsSkipped==0);
                logMessage("[PLAYLIST-MIXED-RESET] tracks="+juce::String(tracks)
                    +" block="+juce::String(frames)+" callbacks=24 mode="+juce::String(reuse?"reuse":"legacy")
                    +" requests="+juce::String(counters.timePitchResetRequests)
                    +" skipped="+juce::String(counters.timePitchResetsSkipped)
                    +" failures="+juce::String(diagnosticFailures));
                h.engine.setPlaylistResetReuseForTests(false);
                h.transport.stop();
                expectEquals(failures,0);
                expect(peak>1.0e-5f);
                expect(beforeDiagnostic==before+int64_t(callbacks)*frames);
                if(reuse){expectEquals(compared,callbacks*frames*2);expect(maxDelta<=1.0e-5f);}
                std::sort(times.begin(),times.end());
                logMessage("[PLAYLIST-MIXED-DSP] tracks="+juce::String(tracks)+" block="+juce::String(frames)
                    +" callbacks=96 mode="+juce::String(reuse?"reuse":"legacy")
                    +" compared="+juce::String(compared)
                    +" p50_us="+juce::String((times[47]+times[48])*0.5,3)
                    +" p99_us="+juce::String(times.back(),3)
                    +" overruns="+juce::String(overruns)
                    +" max_delta="+juce::String(maxDelta,9)+" failures="+juce::String(failures));
            }
        }
    }
};
static PlaylistMixedDspGraphTests playlistMixedDspGraphTests;

class PlaylistActiveTailIsolationTests final : public juce::UnitTest
{
public:
    PlaylistActiveTailIsolationTests()
        : juce::UnitTest("playlist.routing.active.tail.isolation","APEX.Arrangement") {}
    void runTest() override
    {
        beginTest("One active DSP mode at a time in optimized eight-track graph");
        constexpr int tracks=8, callbacks=192, loopLength=1536, sourceFrames=65536;
        constexpr double rate=44100.0;
        const auto file=writeStereoWav(0.07f,0.09f,sourceFrames,"active_tail",true);
        struct Cleanup { juce::File f; ~Cleanup(){f.getParentDirectory().deleteRecursively();} } cleanup{file};
        expect(file.existsAsFile());if(!file.existsAsFile())return;
        const double frequency=double(juce::Time::getHighResolutionTicksPerSecond());
        expect(frequency>0.0);if(frequency<=0.0)return;
        const std::array<const char*,6> names{{"identity","pitch","stretch","vocal","resample","percussion"}};
        for(int frames:{64,256})
            for(int mode=0;mode<static_cast<int>(names.size());++mode)
            {
                EngineHarness h;
                AudioClip* active=nullptr;
                for(int k=0;k<tracks;++k)
                {
                    auto* track=h.addTrack("Isolation "+juce::String(k));
                    auto* clip=h.clips.createAudioClip("Isolation PCM",file);
                    expect(track && clip);if(!track || !clip)return;
                    const auto loaded=h.audioFiles.loadForClip(clip->getID(),file,true);
                    expect(loaded.success);if(!loaded.success)return;
                    clip->setTrackID(track->getID());clip->setPlaylistId("main");clip->setPlaylistAudible(true);
                    clip->setStartPosition(0);clip->setLength(sourceFrames);
                    clip->setSourceStartSample(0);clip->setSourceEndSample(sourceFrames);
                    if(k==2)
                    {
                        active=clip;
                        switch(mode)
                        {
                            case 1: clip->setTimePitchMode(DAW::TimePitchModeIds::PitchOnly);clip->setPitchTargetFromUI(3.0f);break;
                            case 2: clip->setTimePitchMode(DAW::TimePitchModeIds::Stretch);clip->setTimeStretch(1.25f);break;
                            case 3: clip->setTimePitchMode(DAW::TimePitchModeIds::Vocal);clip->setPitchTargetFromUI(-4.0f);clip->setPreserveFormants(true);break;
                            case 4: clip->setTimePitchMode(DAW::TimePitchModeIds::Resample);clip->setPitchTargetFromUI(2.0f);break;
                            case 5: clip->setTimePitchMode(DAW::TimePitchModeIds::Percussion);clip->setTimeStretch(1.2f);break;
                            default:break;
                        }
                    }
                }
                h.engine.setPlaylistResetReuseForTests(true);
                h.transport.play();h.processBlocks(20);h.transport.setPosition(0);
                h.transport.setLoopRange(0,loopLength);h.transport.setLooping(true);
                juce::AudioBuffer<float> buffer(2,frames);
                const juce::AudioSourceChannelInfo range(buffer);
                MasterBusEngine master;master.prepare(rate,512);
                master.getCeiling().setMode(MasterCeilingCore::Mode::Off);
                master.getDither().setMode(MasterDitherCore::Mode::Off);
                ClickStateModel clickState;
                ClickEngineCore click;click.setSubsystems(&h.transport,&clickState);click.prepare(rate,512);
                ControlRoomEngine room;room.prepare(rate,512);
                const auto dispatch=[&]{return PlaylistSegmentedMonitorProof::process(h.engine,master,click,room,range,8);};
                for(int i=0;i<24;++i)expect(dispatch());
                const double budget=frames*1.0e6/rate;
                std::array<double,callbacks> times{};
                int failures=0,overruns=0,wrapOverruns=0,steadyOverruns=0,worstIndex=0;
                int64_t worstPosition=0;
                float peak=0.f;
                for(int i=0;i<callbacks;++i)
                {
                    // The pitch and stretch cases include bypass/re-entry;
                    // other modes remain fixed as control cases.
                    if(i==48 && mode==1)active->setPitchTargetFromUI(0.0f);
                    if(i==96 && mode==1)active->setPitchTargetFromUI(-2.0f);
                    if(i==48 && mode==2)active->setTimeStretch(1.0f);
                    if(i==96 && mode==2)active->setTimeStretch(1.15f);
                    const auto pos=h.transport.getPosition();
                    const auto start=juce::Time::getHighResolutionTicks();
                    const bool ok=dispatch();
                    const double us=(juce::Time::getHighResolutionTicks()-start)*1.0e6/frequency;
                    times[static_cast<std::size_t>(i)]=us;
                    if(us>times[static_cast<std::size_t>(worstIndex)]){worstIndex=i;worstPosition=pos;}
                    if(us>budget)
                    {
                        ++overruns;
                        // In this aligned fixture the first callback at zero
                        // is the post-wrap candidate, not proof of a DSP reset.
                        if(pos==0)++wrapOverruns;else ++steadyOverruns;
                    }
                    if(!ok || h.transport.getPosition()!=(pos+frames)%loopLength)++failures;
                    for(int ch=0;ch<2;++ch)
                        for(int s=0;s<frames;++s)
                        {
                            const auto v=buffer.getSample(ch,s);
                            if(!std::isfinite(v))++failures;
                            else peak=std::max(peak,std::abs(v));
                        }
                }
                // Separate profiled replay: restore initial parameters and
                // timeline, warm up, then measure stage costs. Not used for
                // the original uninstrumented latency distribution.
                if(mode==1)active->setPitchTargetFromUI(3.0f);
                if(mode==2)active->setTimeStretch(1.25f);
                h.transport.setPosition(0);
                for(int i=0;i<24;++i)expect(dispatch());
                AudioEngine::PlaylistGraphProfileForTests totals;
                int64_t worstTicks=0;
                AudioEngine::PlaylistGraphProfileForTests worst;
                int diagnosticFailures=0;
                for(int i=0;i<callbacks;++i)
                {
                    if(i==48 && mode==1)active->setPitchTargetFromUI(0.0f);
                    if(i==96 && mode==1)active->setPitchTargetFromUI(-2.0f);
                    if(i==48 && mode==2)active->setTimeStretch(1.0f);
                    if(i==96 && mode==2)active->setTimeStretch(1.15f);
                    const auto pos=h.transport.getPosition();
                    AudioEngine::PlaylistGraphProfileForTests p;
                    h.engine.setPlaylistGraphProfileForTests(&p);
                    const auto start=juce::Time::getHighResolutionTicks();
                    const bool ok=dispatch();
                    const auto elapsed=juce::Time::getHighResolutionTicks()-start;
                    h.engine.setPlaylistGraphProfileForTests(nullptr);
                    if(elapsed>worstTicks){worstTicks=elapsed;worst=p;}
                    if(!ok || h.transport.getPosition()!=(pos+frames)%loopLength)++diagnosticFailures;
                    totals.independentResets+=p.independentResets;
                    totals.independentCalls+=p.independentCalls;
                    totals.fallbackCalls+=p.fallbackCalls;
                    totals.startupCalls+=p.startupCalls;
                    totals.startupSamples+=p.startupSamples;
                    totals.independentResetTicks+=p.independentResetTicks;
                    totals.inputReadTicks+=p.inputReadTicks;
                    totals.independentTicks+=p.independentTicks;
                    totals.fallbackTicks+=p.fallbackTicks;
                    totals.startupTicks+=p.startupTicks;
                    totals.independentMaxTicks=std::max(totals.independentMaxTicks,p.independentMaxTicks);
                    totals.fallbackMaxTicks=std::max(totals.fallbackMaxTicks,p.fallbackMaxTicks);
                }
                expectEquals(diagnosticFailures,0);
                expect(totals.startupCalls<=totals.independentCalls);
                expect(totals.startupTicks<=totals.independentTicks);
                if(mode==0)expect(totals.independentCalls==0 && totals.fallbackCalls==0);
                const auto us=[&](int64_t ticks){return juce::String(ticks*1.0e6/frequency,3);};
                logMessage("[PLAYLIST-ACTIVE-STAGES] tracks=8 block="+juce::String(frames)
                    +" mode="+juce::String(names[static_cast<std::size_t>(mode)])
                    +" callbacks=192 independent_calls="+juce::String(totals.independentCalls)
                    +" fallback_calls="+juce::String(totals.fallbackCalls)
                    +" startup_calls="+juce::String(totals.startupCalls)
                    +" startup_samples="+juce::String(totals.startupSamples)
                    +" independent_resets="+juce::String(totals.independentResets)
                    +" reset_total_us="+us(totals.independentResetTicks)
                    +" input_total_us="+us(totals.inputReadTicks)
                    +" independent_total_us="+us(totals.independentTicks)
                    +" startup_total_us="+us(totals.startupTicks)
                    +" fallback_total_us="+us(totals.fallbackTicks)
                    +" independent_max_us="+us(totals.independentMaxTicks)
                    +" fallback_max_us="+us(totals.fallbackMaxTicks)
                    +" worst_callback_us="+us(worstTicks)
                    +" worst_reset_us="+us(worst.independentResetTicks)
                    +" worst_input_us="+us(worst.inputReadTicks)
                    +" worst_independent_us="+us(worst.independentTicks)
                    +" worst_startup_us="+us(worst.startupTicks)
                    +" worst_fallback_us="+us(worst.fallbackTicks)
                    +" failures="+juce::String(diagnosticFailures));
                h.engine.setPlaylistResetReuseForTests(false);h.transport.stop();
                expectEquals(failures,0);expect(peak>1.0e-5f);
                expectEquals(overruns,wrapOverruns+steadyOverruns);
                std::sort(times.begin(),times.end());
                logMessage("[PLAYLIST-ACTIVE-TAIL] tracks=8 block="+juce::String(frames)
                    +" mode="+juce::String(names[static_cast<std::size_t>(mode)])
                    +" callbacks=192 p50_us="+juce::String((times[95]+times[96])*0.5,3)
                    +" p99_us="+juce::String(times[190],3)+" max_us="+juce::String(times.back(),3)
                    +" overruns="+juce::String(overruns)+" zero_pos_overruns="+juce::String(wrapOverruns)
                    +" other_pos_overruns="+juce::String(steadyOverruns)
                    +" worst_index="+juce::String(worstIndex)+" worst_pos="+juce::String(worstPosition)
                    +" failures="+juce::String(failures));
            }
    }
};
static PlaylistActiveTailIsolationTests playlistActiveTailIsolationTests;

class PlaylistStartupSeekProofTests final : public juce::UnitTest
{
public:
    PlaylistStartupSeekProofTests()
        : juce::UnitTest("playlist.pitch.startup.seek.proof","APEX.Arrangement") {}
    void runTest() override
    {
        beginTest("Constant pitch factor reuse preserves independent DSP and measures outputSeek");
        using namespace ArrangementEditor;
        constexpr int callbacks=48;
        const auto frequency=double(juce::Time::getHighResolutionTicksPerSecond());
        expect(frequency>0.0);if(frequency<=0.0)return;
        for(double rate:{44100.0,48000.0})
            for(int frames:{64,256})
                for(int mode=0;mode<6;++mode)
                {
                    ClipIndependentPitchCore legacy,reuse;
                    legacy.prepare(rate,512,2);reuse.prepare(rate,512,2);
                    const int length=legacy.maxInputPreRollSamples()+5120;
                    std::vector<float> left(static_cast<std::size_t>(length)),right(left.size());
                    std::array<float,256> l0{},l1{},r0{},r1{},ramp{};
                    const float* input[]{left.data(),right.data()};
                    float* outLegacy[]{l0.data(),l1.data()};
                    float* outReuse[]{r0.data(),r1.data()};
                    ClipStartupSeekProfileForTests oldSeek,newSeek;
                    int64_t oldTicks=0,newTicks=0,oldSteady=0,newSteady=0;
                    int failures=0,compared=0;
                    double maxDelta=0.0;
                    for(int i=0;i<callbacks;++i)
                    {
                        if(i%8==0){legacy.reset();reuse.reset();}
                        for(int j=0;j<length;++j)
                        {
                            left[static_cast<std::size_t>(j)]=float(0.21*std::sin((j+i*frames)*0.037));
                            right[static_cast<std::size_t>(j)]=float(0.17*std::cos((j+i*frames)*0.061));
                        }
                        ClipPitchProcessParams p;
                        p.sampleRate=static_cast<int>(rate);p.channels=2;
                        p.pitchSemitones=mode==1?0.0:(i<24?3.0:-2.0);
                        p.stretchRatio=(mode==1||mode==2)?1.25:1.0;
                        if(mode>=3)
                        {
                            for(int j=0;j<frames;++j)
                                ramp[static_cast<std::size_t>(j)]=float(p.pitchSemitones)
                                    +(mode==3?0.01f*j:mode==4?0.0f:0.125f*(j/16));
                            p.pitchRampData=ramp.data();p.pitchRampLength=frames;
                        }
                        p.startupPreRollSamples=legacy.requiredStartupPreRollSamples(p.stretchRatio);
                        if(p.startupPreRollSamples!=reuse.requiredStartupPreRollSamples(p.stretchRatio))++failures;
                        auto q=p;q.reuseConstantPitchFactorForTests=true;
                        q.reuseRepeatedRampFactorForTests=true;
                        p.startupSeekProfileForTests=&oldSeek;q.startupSeekProfileForTests=&newSeek;
                        auto run=[&](bool optimized)
                        {
                            const auto start=juce::Time::getHighResolutionTicks();
                            if(optimized)reuse.processBlock(input,outReuse,2,frames,q);
                            else legacy.processBlock(input,outLegacy,2,frames,p);
                            const auto elapsed=juce::Time::getHighResolutionTicks()-start;
                            if(optimized){newTicks+=elapsed;if(i%8!=0)newSteady+=elapsed;}
                            else {oldTicks+=elapsed;if(i%8!=0)oldSteady+=elapsed;}
                        };
                        // Alternate execution order to reduce systematic bias.
                        run(i%2!=0);run(i%2==0);
                        for(int ch=0;ch<2;++ch)
                            for(int j=0;j<frames;++j)
                            {
                                const auto x=outLegacy[ch][j],y=outReuse[ch][j];
                                ++compared;
                                if(!std::isfinite(x)||!std::isfinite(y)){++failures;continue;}
                                const double delta=std::abs(double(x)-double(y));
                                maxDelta=std::max(maxDelta,delta);
                                if(mode>=3 ? delta!=0.0 : delta>1.0e-5)++failures;
                            }
                        if(legacy.latencySamples()!=reuse.latencySamples() ||
                           legacy.activeInputLeadSamples()!=reuse.activeInputLeadSamples() ||
                           legacy.getCurrentPitchFactor()!=reuse.getCurrentPitchFactor())++failures;
                    }
                    expectEquals(compared,callbacks*frames*2);
                    expectEquals(failures,0);
                    expectEquals(oldSeek.calls,6);expectEquals(newSeek.calls,6);
                    expect(oldSeek.samples==newSeek.samples);
                    expect(oldSeek.ticks<=oldTicks && newSeek.ticks<=newTicks);
                    const auto us=[&](int64_t ticks){return juce::String(ticks*1.0e6/frequency,3);};
                    logMessage("[PLAYLIST-SEEK-PROOF] rate="+juce::String(static_cast<int>(rate))
                        +" block="+juce::String(frames)+" mode="+juce::String(mode)
                        +" callbacks=48 compared="+juce::String(compared)
                        +" seeks="+juce::String(newSeek.calls)+" samples="+juce::String(newSeek.samples)
                        +" legacy_total_us="+us(oldTicks)+" reuse_total_us="+us(newTicks)
                        +" legacy_seek_us="+us(oldSeek.ticks)+" reuse_seek_us="+us(newSeek.ticks)
                        +" legacy_steady_us="+us(oldSteady)+" reuse_steady_us="+us(newSteady)
                        +" max_delta="+juce::String(maxDelta,9)+" failures="+juce::String(failures));
                }
    }
};
static PlaylistStartupSeekProofTests playlistStartupSeekProofTests;

class PlaylistDirectBufferProofTests final : public juce::UnitTest
{
public:
    PlaylistDirectBufferProofTests()
        : juce::UnitTest("playlist.pitch.steady.direct.buffers","APEX.Arrangement") {}
    void runTest() override
    {
        beginTest("Guarded direct buffers preserve PCM, state and overlapping-buffer fallback");
        using namespace ArrangementEditor;
        constexpr int callbacks=24;
        for(double rate:{44100.0,48000.0})
            for(int frames:{64,128,256})
                for(int chans:{1,2})
                    for(int mode=0;mode<3;++mode)
                        for(bool alias:{false,true})
                        {
                            ClipIndependentPitchCore baseline,candidate;
                            baseline.prepare(rate,512,chans);candidate.prepare(rate,512,chans);
                            const int length=baseline.maxInputPreRollSamples()+5120;
                            std::vector<float> a[2],b[2];
                            for(int ch=0;ch<2;++ch){a[ch].resize(length);b[ch].resize(length);}
                            std::array<float,256> x[2]{},y[2]{},ramp{};
                            const float* inA[]{a[0].data(),a[1].data()};
                            const float* inB[]{b[0].data(),b[1].data()};
                            float* outA[]{alias?a[0].data():x[0].data(),alias?a[1].data():x[1].data()};
                            float* outB[]{alias?b[0].data():y[0].data(),alias?b[1].data():y[1].data()};
                            ClipDirectBufferProfileForTests profile;
                            int failures=0,compared=0;
                            int64_t baselineTicks=0,candidateTicks=0;
                            for(int i=0;i<callbacks;++i)
                            {
                                if(i%12==0){baseline.reset();candidate.reset();}
                                for(int ch=0;ch<chans;++ch)
                                    for(int j=0;j<length;++j)
                                        a[ch][j]=b[ch][j]=float(0.17*std::sin((j+i*frames)*(ch?0.061:0.037)));
                                ClipPitchProcessParams p;
                                p.sampleRate=int(rate);p.channels=chans;
                                p.pitchSemitones=mode==0?0.0:(i<12?3.0:-2.0);
                                p.stretchRatio=mode==0?1.25:1.0;
                                if(mode==2)
                                {
                                    for(int j=0;j<frames;++j)ramp[j]=float(p.pitchSemitones)+0.01f*j;
                                    p.pitchRampData=ramp.data();p.pitchRampLength=frames;
                                }
                                p.startupPreRollSamples=baseline.requiredStartupPreRollSamples(p.stretchRatio);
                                if(p.startupPreRollSamples!=candidate.requiredStartupPreRollSamples(p.stretchRatio))++failures;
                                auto q=p;q.directBuffersForTests=true;q.directBufferProfileForTests=&profile;
                                q.reuseResetScratchClearForTests=true;
                                auto run=[&](bool fast)
                                {
                                    const auto start=juce::Time::getHighResolutionTicks();
                                    if(fast)candidate.processBlock(inB,outB,chans,frames,q);
                                    else baseline.processBlock(inA,outA,chans,frames,p);
                                    if(i%12!=0)
                                    {
                                        const auto ticks=juce::Time::getHighResolutionTicks()-start;
                                        if(fast)candidateTicks+=ticks;else baselineTicks+=ticks;
                                    }
                                };
                                run(i%2!=0);run(i%2==0);
                                for(int ch=0;ch<chans;++ch)
                                    for(int j=0;j<frames;++j)
                                    {
                                        ++compared;
                                        if(!std::isfinite(outA[ch][j])||!std::isfinite(outB[ch][j])
                                            ||outA[ch][j]!=outB[ch][j])++failures;
                                    }
                                if(baseline.getCurrentPitchFactor()!=candidate.getCurrentPitchFactor()
                                    ||baseline.activeInputLeadSamples()!=candidate.activeInputLeadSamples()
                                    ||baseline.latencySamples()!=candidate.latencySamples())++failures;
                            }
                            expectEquals(compared,callbacks*frames*chans);
                            expectEquals(failures,0);
                            if(alias)expect(profile.bufferedCalls>0);
                            else {expect(profile.directCalls>0);expectEquals(profile.bufferedCalls,0);}
                            auto us=[](int64_t ticks){return juce::Time::highResolutionTicksToSeconds(ticks)*1.0e6;};
                            logMessage("[PLAYLIST-DIRECT-BUFFERS] rate="+juce::String(int(rate))
                                +" block="+juce::String(frames)+" channels="+juce::String(chans)
                                +" mode="+juce::String(mode)+" alias="+juce::String(int(alias))
                                +" callbacks="+juce::String(callbacks)+" compared="+juce::String(compared)
                                +" direct="+juce::String(profile.directCalls)+" buffered="+juce::String(profile.bufferedCalls)
                                +" baseline_steady_us="+juce::String(us(baselineTicks),3)
                                +" candidate_steady_us="+juce::String(us(candidateTicks),3)
                                +" failures="+juce::String(failures));
                        }
    }
};
static PlaylistDirectBufferProofTests playlistDirectBufferProofTests;

// V12.22.25: isolate native startup group cost with only reset-clear reuse
// changed. AB/BA paired epochs are diagnostic, not independent machine runs.
class PlaylistResetScratchGroupProofTests final : public juce::UnitTest
{
public:
    PlaylistResetScratchGroupProofTests()
        : juce::UnitTest("playlist.pitch.startup.reset.scratch.groups","APEX.Arrangement") {}
    void runTest() override
    {
        using namespace ArrangementEditor;
        using Core=ClipIndependentPitchCore;
        using Clock=std::chrono::steady_clock;
        constexpr int maxLanes=8,epochs=3,pairs=32;
        for(int rate:{44100,48000})
            for(int frames:{64,128,256})
                for(int lanes:{4,8})
                {
                    beginTest("Native startup group "+juce::String(rate)+"/"+juce::String(frames)+"/"+juce::String(lanes));
                    std::array<std::unique_ptr<Core>,maxLanes> baseline{},candidate{};
                    for(int k=0;k<lanes;++k)
                    {
                        baseline[k]=std::make_unique<Core>();candidate[k]=std::make_unique<Core>();
                        baseline[k]->prepare(rate,512,2);candidate[k]->prepare(rate,512,2);
                    }
                    const int length=baseline[0]->maxInputPreRollSamples()+5120;
                    std::vector<float> left(static_cast<std::size_t>(length)),right(left.size());
                    for(int j=0;j<length;++j)
                    {
                        left[static_cast<std::size_t>(j)]=float(0.17*std::sin(j*0.037));
                        right[static_cast<std::size_t>(j)]=float(0.13*std::cos(j*0.061));
                    }
                    const float* in[]{left.data(),right.data()};
                    std::array<std::array<std::array<float,256>,2>,maxLanes> oldOut{},newOut{};
                    std::array<ClipPitchProcessParams,maxLanes> oldParams{},newParams{};
                    ClipDirectBufferProfileForTests oldProfile{},newProfile{};
                    int failures=0,compared=0;
                    auto compare=[&](int k)
                    {
                        for(int ch=0;ch<2;++ch)
                            for(int j=0;j<frames;++j)
                            {
                                const float a=oldOut[k][ch][j],b=newOut[k][ch][j];
                                ++compared;
                                if(!std::isfinite(a)||!std::isfinite(b)||a!=b)++failures;
                            }
                        if(baseline[k]->getCurrentPitchFactor()!=candidate[k]->getCurrentPitchFactor()
                            ||baseline[k]->activeInputLeadSamples()!=candidate[k]->activeInputLeadSamples()
                            ||baseline[k]->latencySamples()!=candidate[k]->latencySamples())++failures;
                    };
                    const auto quantiles=[](const auto& samples)
                    {
                        auto a=samples;
                        std::sort(a.begin(),a.end());
                        const auto n=a.size();
                        return std::array<double,2>{a[(95*n+99)/100-1],a[(99*n+99)/100-1]};
                    };
                    for(int epoch=0;epoch<epochs;++epoch)
                    {
                        std::array<double,pairs> oldTimes{},newTimes{};
                        for(int rep=0;rep<pairs;++rep)
                        {
                            for(int k=0;k<lanes;++k)
                            {
                                baseline[k]->reset();candidate[k]->reset();
                                ClipPitchProcessParams p;
                                p.sampleRate=rate;p.channels=2;
                                p.pitchSemitones=k%2==0?2.0+k:0.0;
                                p.stretchRatio=k%2==0?1.0:1.15+0.05*k;
                                p.startupPreRollSamples=baseline[k]->requiredStartupPreRollSamples(p.stretchRatio);
                                if(p.startupPreRollSamples<=0||p.startupPreRollSamples!=
                                    candidate[k]->requiredStartupPreRollSamples(p.stretchRatio))++failures;
                                p.directBuffersForTests=true;
                                p.directBufferProfileForTests=&oldProfile;
                                oldParams[k]=p;newParams[k]=p;
                                newParams[k].reuseResetScratchClearForTests=true;
                                newParams[k].directBufferProfileForTests=&newProfile;
                            }
                            const auto run=[&](bool fast)
                            {
                                auto& cores=fast?candidate:baseline;
                                auto& out=fast?newOut:oldOut;
                                auto& params=fast?newParams:oldParams;
                                const auto start=Clock::now();
                                for(int k=0;k<lanes;++k)
                                {
                                    float* dst[]{out[k][0].data(),out[k][1].data()};
                                    cores[k]->processBlock(in,dst,2,frames,params[k]);
                                }
                                return std::chrono::duration<double,std::micro>(Clock::now()-start).count();
                            };
                            if((rep+epoch)%2==0){oldTimes[rep]=run(false);newTimes[rep]=run(true);}
                            else {newTimes[rep]=run(true);oldTimes[rep]=run(false);}
                            for(int k=0;k<lanes;++k)
                            {
                                compare(k);
                                // In-place steady block exercises buffered fallback after
                                // a skipped clear. The just-compared inputs are identical.
                                auto p=oldParams[k],q=newParams[k];
                                p.startupPreRollSamples=0;q.startupPreRollSamples=0;
                                float* a[]{oldOut[k][0].data(),oldOut[k][1].data()};
                                float* b[]{newOut[k][0].data(),newOut[k][1].data()};
                                const float* ia[]{a[0],a[1]};
                                const float* ib[]{b[0],b[1]};
                                baseline[k]->processBlock(ia,a,2,frames,p);
                                candidate[k]->processBlock(ib,b,2,frames,q);
                                compare(k);
                            }
                        }
                        const auto a=quantiles(oldTimes),b=quantiles(newTimes);
                        expect(a[0]>=0.0&&a[0]<=a[1]&&b[0]>=0.0&&b[0]<=b[1]);
                        logMessage("[PLAYLIST-RESET-SCRATCH-GROUP] rate="+juce::String(rate)
                            +" block="+juce::String(frames)+" lanes="+juce::String(lanes)
                            +" epoch="+juce::String(epoch)+" pairs="+juce::String(pairs)
                            +" baseline_p95_us="+juce::String(a[0],3)+" baseline_p99_us="+juce::String(a[1],3)
                            +" candidate_p95_us="+juce::String(b[0],3)+" candidate_p99_us="+juce::String(b[1],3));
                    }
                    expectEquals(failures,0);
                    expectEquals(compared,epochs*pairs*lanes*frames*4);
                    expectEquals(oldProfile.startupClearSkips,0);
                    expectEquals(newProfile.startupClearSkips,epochs*pairs*lanes);
                    expect(oldProfile.directCalls>0&&oldProfile.bufferedCalls>0);
                    expectEquals(oldProfile.directCalls,newProfile.directCalls);
                    expectEquals(oldProfile.bufferedCalls,newProfile.bufferedCalls);
                    logMessage("[PLAYLIST-RESET-SCRATCH-PCM] rate="+juce::String(rate)
                        +" block="+juce::String(frames)+" lanes="+juce::String(lanes)
                        +" compared="+juce::String(compared)+" skipped="+juce::String(newProfile.startupClearSkips)
                        +" failures="+juce::String(failures));
                }
    }
};
static PlaylistResetScratchGroupProofTests playlistResetScratchGroupProofTests;


class PlaylistPreparedStartupProofTests final : public juce::UnitTest
{
public:
    PlaylistPreparedStartupProofTests()
        : juce::UnitTest("playlist.pitch.startup.prepared.proof","APEX.Arrangement") {}
    void runTest() override
    {
        beginTest("Prepared startup preserves PCM and moves exact outputSeek outside measured callback");
        using namespace ArrangementEditor;
        constexpr int callbacks=48;
        const auto frequency=double(juce::Time::getHighResolutionTicksPerSecond());
        expect(frequency>0.0);if(frequency<=0.0)return;
        for(double rate:{44100.0,48000.0})
            for(int frames:{64,256})
                for(int mode=0;mode<4;++mode)
                {
                    ClipIndependentPitchCore legacy,reuse;
                    legacy.prepare(rate,512,2);reuse.prepare(rate,512,2);
                    const int length=legacy.maxInputPreRollSamples()+5120;
                    std::vector<float> left(static_cast<std::size_t>(length)),right(left.size());
                    std::array<float,256> l0{},l1{},r0{},r1{},ramp{};
                    const float* input[]{left.data(),right.data()};
                    float* outLegacy[]{l0.data(),l1.data()};
                    float* outReuse[]{r0.data(),r1.data()};
                    ClipStartupSeekProfileForTests oldSeek,newSeek;
                    int64_t oldTicks=0,newTicks=0,preparedTicks=0;
                    int preparedCalls=0;
                    int64_t legacyStartupMax=0,preparedCallbackMax=0,preparedWorkMax=0;
                    int failures=0,compared=0;
                    double maxDelta=0.0;
                    for(int i=0;i<callbacks;++i)
                    {
                        if(i%8==0){legacy.reset();reuse.reset();}
                        for(int j=0;j<length;++j)
                        {
                            left[static_cast<std::size_t>(j)]=float(0.21*std::sin((j+i*frames)*0.037));
                            right[static_cast<std::size_t>(j)]=float(0.17*std::cos((j+i*frames)*0.061));
                        }
                        ClipPitchProcessParams p;
                        p.sampleRate=static_cast<int>(rate);p.channels=2;
                        p.pitchSemitones=mode==1?0.0:(i<24?3.0:-2.0);
                        p.stretchRatio=(mode==1||mode==2)?1.25:1.0;
                        if(mode==3)
                        {
                            for(int j=0;j<frames;++j)ramp[static_cast<std::size_t>(j)]=float(p.pitchSemitones)+0.01f*j;
                            p.pitchRampData=ramp.data();p.pitchRampLength=frames;
                        }
                        p.startupPreRollSamples=legacy.requiredStartupPreRollSamples(p.stretchRatio);
                        if(p.startupPreRollSamples!=reuse.requiredStartupPreRollSamples(p.stretchRatio))++failures;
                        auto q=p;
                        p.startupSeekProfileForTests=&oldSeek;q.startupSeekProfileForTests=&newSeek;
                        auto run=[&](bool optimized)
                        {
                            const float* preparedInput[]{input[0],input[1]};
                            if(optimized && q.startupPreRollSamples>0)
                            {
                                const auto before=juce::Time::getHighResolutionTicks();
                                const auto lead=reuse.prepareStartupSeekForTests(input,2,q);
                                const auto prepElapsed=juce::Time::getHighResolutionTicks()-before;
                                preparedTicks+=prepElapsed;
                                preparedWorkMax=std::max(preparedWorkMax,prepElapsed);
                                if(lead!=q.startupPreRollSamples)++failures;
                                if(lead>0)
                                {
                                    ++preparedCalls;
                                    preparedInput[0]+=lead;
                                    preparedInput[1]+=lead;
                                    if(reuse.prepareStartupSeekForTests(input,2,q)!=0)++failures;
                                }
                            }
                            const auto start=juce::Time::getHighResolutionTicks();
                            if(optimized)reuse.processBlock(preparedInput,outReuse,2,frames,q);
                            else legacy.processBlock(input,outLegacy,2,frames,p);
                            const auto elapsed=juce::Time::getHighResolutionTicks()-start;
                            if(optimized)newTicks+=elapsed;else oldTicks+=elapsed;
                            if(p.startupPreRollSamples>0)
                            {
                                if(optimized)preparedCallbackMax=std::max(preparedCallbackMax,elapsed);
                                else legacyStartupMax=std::max(legacyStartupMax,elapsed);
                            }
                        };
                        // Alternate execution order to reduce systematic bias.
                        run(i%2!=0);run(i%2==0);
                        for(int ch=0;ch<2;++ch)
                            for(int j=0;j<frames;++j)
                            {
                                const auto x=outLegacy[ch][j],y=outReuse[ch][j];
                                ++compared;
                                if(!std::isfinite(x)||!std::isfinite(y)){++failures;continue;}
                                const double delta=std::abs(double(x)-double(y));
                                maxDelta=std::max(maxDelta,delta);
                                if(delta>1.0e-5)++failures;
                            }
                        if(legacy.latencySamples()!=reuse.latencySamples() ||
                           legacy.activeInputLeadSamples()!=reuse.activeInputLeadSamples() ||
                           legacy.getCurrentPitchFactor()!=reuse.getCurrentPitchFactor())++failures;
                    }
                    expectEquals(compared,callbacks*frames*2);
                    expectEquals(failures,0);
                    expectEquals(oldSeek.calls,6);expectEquals(newSeek.calls,6);
                    expect(oldSeek.samples==newSeek.samples);
                    expectEquals(preparedCalls,6);
                    expect(oldSeek.ticks<=oldTicks && newSeek.ticks<=preparedTicks);
                    const auto us=[&](int64_t ticks){return juce::String(ticks*1.0e6/frequency,3);};
                    logMessage("[PLAYLIST-PREPARED-SEEK] rate="+juce::String(static_cast<int>(rate))
                        +" block="+juce::String(frames)+" mode="+juce::String(mode)
                        +" callbacks=48 compared="+juce::String(compared)
                        +" seeks="+juce::String(newSeek.calls)+" samples="+juce::String(newSeek.samples)
                        +" legacy_total_us="+us(oldTicks)+" reuse_total_us="+us(newTicks)
                        +" legacy_seek_us="+us(oldSeek.ticks)+" reuse_seek_us="+us(newSeek.ticks)
                        +" prepared_us="+us(preparedTicks)+" prepared_calls="+juce::String(preparedCalls)
                        +" legacy_start_max_us="+us(legacyStartupMax)+" prepared_start_max_us="+us(preparedCallbackMax)
                        +" prepared_work_max_us="+us(preparedWorkMax)
                        +" max_delta="+juce::String(maxDelta,9)+" failures="+juce::String(failures));
                }
    }
};
static PlaylistPreparedStartupProofTests playlistPreparedStartupProofTests;

// V12.22.26: isolate exact native seek preparation for groups, without
// publishing a core to the live graph. Both arms use identical DSP flags.
// Report callback, preparation and their combined cost; reset is excluded
// equally from both arms. Epoch and pooled tails are diagnostic only.
class PlaylistPreparedStartupGroupProofTests final : public juce::UnitTest
{
public:
    PlaylistPreparedStartupGroupProofTests()
        : juce::UnitTest("playlist.pitch.startup.prepared.groups","APEX.Arrangement") {}
    void runTest() override
    {
        using namespace ArrangementEditor;
        using Core=ClipIndependentPitchCore;
        using Clock=std::chrono::steady_clock;
        constexpr int frames=128, maxLanes=8, epochs=3, pairs=48, total=epochs*pairs;
        const auto quantiles=[](const auto& samples)
        {
            auto sorted=samples;
            std::sort(sorted.begin(),sorted.end());
            const auto n=sorted.size();
            return std::array<double,2>{sorted[(95*n+99)/100-1],sorted[(99*n+99)/100-1]};
        };
        for(int rate:{44100,48000})
            for(int lanes:{4,8})
            {
                beginTest("Prepared native group "+juce::String(rate)+"/128/"+juce::String(lanes));
                std::array<std::unique_ptr<Core>,maxLanes> oldCores{},newCores{};
                for(int k=0;k<lanes;++k)
                {
                    oldCores[k]=std::make_unique<Core>();newCores[k]=std::make_unique<Core>();
                    oldCores[k]->prepare(rate,512,2);newCores[k]->prepare(rate,512,2);
                }
                const auto length=static_cast<std::size_t>(oldCores[0]->maxInputPreRollSamples()+5120);
                std::vector<float> left(length),right(length);
                for(std::size_t j=0;j<length;++j)
                {
                    left[j]=float(0.19*std::sin(double(j)*0.037));
                    right[j]=float(0.11*std::cos(double(j)*0.061));
                }
                std::array<std::array<std::array<float,frames>,2>,maxLanes> oldOut{},newOut{};
                std::array<std::array<float,frames>,maxLanes> ramps{};
                std::array<ClipPitchProcessParams,maxLanes> params{};
                std::array<int,maxLanes> leads{};
                std::array<double,total> inlinePool{},callbackPool{},preparePool{},combinedPool{};
                int failures=0,compared=0,prepared=0;
                const auto compare=[&](int k)
                {
                    for(int ch=0;ch<2;++ch)
                        for(int j=0;j<frames;++j)
                        {
                            const float a=oldOut[k][ch][j],b=newOut[k][ch][j];
                            ++compared;
                            if(!std::isfinite(a)||!std::isfinite(b)||a!=b)++failures;
                        }
                    if(oldCores[k]->activeInputLeadSamples()!=newCores[k]->activeInputLeadSamples()
                       ||oldCores[k]->latencySamples()!=newCores[k]->latencySamples()
                       ||oldCores[k]->getCurrentPitchFactor()!=newCores[k]->getCurrentPitchFactor())++failures;
                };
                const auto report=[&](int epoch,const auto& a,const auto& b,const auto& c,const auto& d)
                {
                    const auto qa=quantiles(a),qb=quantiles(b),qc=quantiles(c),qd=quantiles(d);
                    expect(qa[0]>=0.0&&qa[0]<=qa[1]&&qb[0]>=0.0&&qb[0]<=qb[1]
                        &&qc[0]>=0.0&&qc[0]<=qc[1]&&qd[0]>=0.0&&qd[0]<=qd[1]);
                    logMessage("[PLAYLIST-PREPARED-GROUP] rate="+juce::String(rate)
                        +" block=128 lanes="+juce::String(lanes)+" epoch="+juce::String(epoch)
                        +" pairs="+juce::String(static_cast<int>(a.size()))
                        +" inline_p95_us="+juce::String(qa[0],3)+" inline_p99_us="+juce::String(qa[1],3)
                        +" callback_p95_us="+juce::String(qb[0],3)+" callback_p99_us="+juce::String(qb[1],3)
                        +" prep_p95_us="+juce::String(qc[0],3)+" prep_p99_us="+juce::String(qc[1],3)
                        +" combined_p95_us="+juce::String(qd[0],3)+" combined_p99_us="+juce::String(qd[1],3));
                };
                for(int epoch=0;epoch<epochs;++epoch)
                {
                    std::array<double,pairs> inlineTimes{},callbackTimes{},prepareTimes{},combinedTimes{};
                    for(int rep=0;rep<pairs;++rep)
                    {
                        const int index=epoch*pairs+rep;
                        const int offset=(index*17)%128;
                        const float* input[]{left.data()+offset,right.data()+offset};
                        for(int k=0;k<lanes;++k)
                        {
                            oldCores[k]->reset();newCores[k]->reset();
                            ClipPitchProcessParams p;
                            p.sampleRate=rate;p.channels=2;
                            p.pitchSemitones=(k%4==1)?0.0:((index%2==0)?3.0:-2.0);
                            p.stretchRatio=(k%4==1||k%4==2)?1.25:1.0;
                            if(k%4==3)
                            {
                                for(int j=0;j<frames;++j)ramps[k][j]=float(p.pitchSemitones)+0.01f*j;
                                p.pitchRampData=ramps[k].data();p.pitchRampLength=frames;
                            }
                            p.directBuffersForTests=true;
                            p.reuseResetScratchClearForTests=true;
                            p.startupPreRollSamples=oldCores[k]->requiredStartupPreRollSamples(p.stretchRatio);
                            if(p.startupPreRollSamples<=0||p.startupPreRollSamples!=
                                newCores[k]->requiredStartupPreRollSamples(p.stretchRatio))++failures;
                            params[k]=p;
                        }
                        const auto inlineRun=[&]()
                        {
                            const auto start=Clock::now();
                            for(int k=0;k<lanes;++k)
                            {
                                float* dst[]{oldOut[k][0].data(),oldOut[k][1].data()};
                                oldCores[k]->processBlock(input,dst,2,frames,params[k]);
                            }
                            return std::chrono::duration<double,std::micro>(Clock::now()-start).count();
                        };
                        const auto preparedRun=[&]()
                        {
                            const auto start=Clock::now();
                            for(int k=0;k<lanes;++k)
                                leads[k]=newCores[k]->prepareStartupSeekForTests(input,2,params[k]);
                            const auto afterPrep=Clock::now();
                            for(int k=0;k<lanes;++k)
                            {
                                const float* src[]{input[0]+leads[k],input[1]+leads[k]};
                                float* dst[]{newOut[k][0].data(),newOut[k][1].data()};
                                newCores[k]->processBlock(src,dst,2,frames,params[k]);
                            }
                            const auto end=Clock::now();
                            prepareTimes[rep]=std::chrono::duration<double,std::micro>(afterPrep-start).count();
                            callbackTimes[rep]=std::chrono::duration<double,std::micro>(end-afterPrep).count();
                            combinedTimes[rep]=std::chrono::duration<double,std::micro>(end-start).count();
                        };
                        if((rep+epoch)%2==0){inlineTimes[rep]=inlineRun();preparedRun();}
                        else {preparedRun();inlineTimes[rep]=inlineRun();}
                        for(int k=0;k<lanes;++k)
                        {
                            if(leads[k]!=params[k].startupPreRollSamples||leads[k]<=0)++failures;
                            else ++prepared;
                            if(newCores[k]->prepareStartupSeekForTests(input,2,params[k])!=0)++failures;
                            compare(k);
                            // Compare the next block too: preparation must preserve
                            // state, not just the first returned PCM block.
                            auto p=params[k];p.startupPreRollSamples=0;
                            const int advance=static_cast<int>(std::llround(double(frames)/p.stretchRatio));
                            const float* next[]{input[0]+leads[k]+advance,input[1]+leads[k]+advance};
                            float* a[]{oldOut[k][0].data(),oldOut[k][1].data()};
                            float* b[]{newOut[k][0].data(),newOut[k][1].data()};
                            oldCores[k]->processBlock(next,a,2,frames,p);
                            newCores[k]->processBlock(next,b,2,frames,p);
                            compare(k);
                        }
                        inlinePool[index]=inlineTimes[rep];callbackPool[index]=callbackTimes[rep];
                        preparePool[index]=prepareTimes[rep];combinedPool[index]=combinedTimes[rep];
                    }
                    report(epoch,inlineTimes,callbackTimes,prepareTimes,combinedTimes);
                }
                // 144 observations per arm: pooled nearest-rank P99 is not
                // the maximum, unlike the smaller per-epoch estimate.
                report(-1,inlinePool,callbackPool,preparePool,combinedPool);
                expectEquals(failures,0);
                expectEquals(prepared,total*lanes);
                expectEquals(compared,total*lanes*frames*4);
                logMessage("[PLAYLIST-PREPARED-GROUP-PCM] rate="+juce::String(rate)
                    +" block=128 lanes="+juce::String(lanes)+" compared="+juce::String(compared)
                    +" prepared="+juce::String(prepared)+" failures="+juce::String(failures));
            }
    }
};
static PlaylistPreparedStartupGroupProofTests playlistPreparedStartupGroupProofTests;

// V12.22.27: time a reusable, tagged group handoff with real native DSP.
// Serial fixture: the worker role is simulated on the test thread. This is
// not a worker-contention or live-graph qualification. Both arms exclude
// reset; admission/claim/publication and owner commit are included.
class PlaylistPreparedGroupAdmissionTimingTests final : public juce::UnitTest
{
public:
    PlaylistPreparedGroupAdmissionTimingTests()
        : juce::UnitTest("playlist.pitch.startup.prepared.group.admission.timing","APEX.Arrangement") {}
    void runTest() override
    {
        using Core=ArrangementEditor::ClipIndependentPitchCore;
        for(int rate:{44100,48000}){
            {PlaylistReusableGroupProof<Core,4> group;exercise(group,rate);}
            {PlaylistReusableGroupProof<Core,8> group;exercise(group,rate);}
        }
    }

private:
    // Explicit member template: array extents must not depend on captured
    // locals in nested generic lambdas (MSVC C2975).
    template<std::size_t lanes>
    void exercise(PlaylistReusableGroupProof<ArrangementEditor::ClipIndependentPitchCore,lanes>& group,int rate)
    {
        using namespace ArrangementEditor;
        using Core=ClipIndependentPitchCore;
        using Group=PlaylistReusableGroupProof<Core,lanes>;
        using Bank=typename Group::Bank;
        using Keys=typename Group::Keys;
        using Result=typename Group::Result;
        using Clock=std::chrono::steady_clock;
        static constexpr int frames=128, epochs=3, pairs=40, total=epochs*pairs;
        const auto us=[](auto a,auto b){return std::chrono::duration<double,std::micro>(b-a).count();};
        const auto tail=[](const auto& a){
            auto sorted=a;std::sort(sorted.begin(),sorted.end());
            const auto n=sorted.size();
            return std::array<double,2>{sorted[(95*n+99)/100-1],sorted[(99*n+99)/100-1]};
        };
        beginTest("Native prepared group admission "+juce::String(rate)+"/128/"+juce::String(int(lanes)));
        Bank oracle{},live{};
        for(std::size_t k=0;k<lanes;++k)
        {
            oracle[k]=std::make_unique<Core>();live[k]=std::make_unique<Core>();
            auto& candidate=group.setupCandidate(k);candidate=std::make_unique<Core>();
            for(auto* c:{oracle[k].get(),live[k].get(),candidate.get()})c->prepare(rate,512,2);
        }
        const auto length=std::size_t(oracle[0]->maxInputPreRollSamples()+5120);
        std::vector<float> left(length),right(length);
        for(std::size_t j=0;j<length;++j){
            left[j]=float(0.19*std::sin(double(j)*0.037));
            right[j]=float(0.11*std::cos(double(j)*0.061));
        }
        std::array<std::array<std::array<float,frames>,2>,lanes> a{},b{};
        std::array<std::array<float,frames>,lanes> ramps{};
        std::array<ClipPitchProcessParams,lanes> params{};
        std::array<int,lanes> leads{};
        std::array<double,total> baseline{},callback{},preparation{},combined{},commit{};
        int failures=0,compared=0,accepted=0,swaps=0;
        const auto compare=[&](std::size_t k){
            for(int ch=0;ch<2;++ch)for(int j=0;j<frames;++j){
                ++compared;
                if(!std::isfinite(a[k][ch][j])||!std::isfinite(b[k][ch][j])||a[k][ch][j]!=b[k][ch][j])++failures;
            }
            if(oracle[k]->activeInputLeadSamples()!=live[k]->activeInputLeadSamples()
               ||oracle[k]->latencySamples()!=live[k]->latencySamples()
               ||oracle[k]->getCurrentPitchFactor()!=live[k]->getCurrentPitchFactor())++failures;
        };
        const auto valid=[&](std::size_t k,const Core& c) noexcept {
            return c.activeInputLeadSamples()==leads[k]&&leads[k]>0
                &&c.requiredStartupPreRollSamples(params[k].stretchRatio)==0;
        };
        for(int i=0;i<total;++i)
        {
            const auto gen=std::uint64_t(i+1);
            const auto offset=(i*17)%128;
            const float* input[]{left.data()+offset,right.data()+offset};
            Keys keys{};
            std::array<Core*,lanes> previous{},candidate{};
            for(std::size_t k=0;k<lanes;++k)
            {
                previous[k]=live[k].get();oracle[k]->reset();
                ClipPitchProcessParams p;
                p.sampleRate=rate;p.channels=2;
                p.pitchSemitones=k%4==1?0.0:(i%2==0?3.0:-2.0);
                p.stretchRatio=k%4==1||k%4==2?1.25:1.0;
                if(k%4==3){
                    for(int j=0;j<frames;++j)ramps[k][j]=float(p.pitchSemitones)+0.01f*j;
                    p.pitchRampData=ramps[k].data();p.pitchRampLength=frames;
                }
                p.directBuffersForTests=true;p.reuseResetScratchClearForTests=true;
                p.startupPreRollSamples=oracle[k]->requiredStartupPreRollSamples(p.stretchRatio);
                if(p.startupPreRollSamples<=0){expect(false);return;}
                params[k]=p;keys[k]={gen,k+1,1,gen,gen,offset};
            }
            const auto conventional=[&](){
                const auto start=Clock::now();
                for(std::size_t k=0;k<lanes;++k){
                    float* dst[]{a[k][0].data(),a[k][1].data()};
                    oracle[k]->processBlock(input,dst,2,frames,params[k]);
                }
                baseline[i]=us(start,Clock::now());
            };
            const auto prepared=[&](){
                const auto admissionStart=Clock::now();
                if(!group.begin(gen))return false;
                if(gen>1&&group.tryBegin(0,gen-1)!=nullptr)return false;
                for(std::size_t k=0;k<lanes;++k){
                    candidate[k]=group.tryBegin(k,gen);
                    if(!candidate[k])return false;
                }
                const auto admissionEnd=Clock::now();
                for(auto* c:candidate)c->reset(); // excluded equally
                const auto prepStart=Clock::now();
                for(std::size_t k=0;k<lanes;++k){
                    leads[k]=candidate[k]->prepareStartupSeekForTests(input,2,params[k]);
                    const bool ok=leads[k]==params[k].startupPreRollSamples&&leads[k]>0;
                    group.finish(k,gen,keys[k],ok);
                    if(!ok)return false;
                }
                const auto boundary=Clock::now();
                if(group.tryCommit(live,keys,valid)!=Result::Accepted)return false;
                const auto afterCommit=Clock::now();
                for(std::size_t k=0;k<lanes;++k){
                    const float* src[]{input[0]+leads[k],input[1]+leads[k]};
                    float* dst[]{b[k][0].data(),b[k][1].data()};
                    live[k]->processBlock(src,dst,2,frames,params[k]);
                }
                const auto end=Clock::now();
                commit[i]=us(boundary,afterCommit);
                callback[i]=us(boundary,end);
                preparation[i]=us(admissionStart,admissionEnd)+us(prepStart,boundary);
                combined[i]=preparation[i]+callback[i];
                return true;
            };
            if((i+i/pairs)%2==0){conventional();if(!prepared()){expect(false);return;}}
            else {if(!prepared()){expect(false);return;}conventional();}
            ++accepted;
            if(!group.drained()||group.tryCommit(live,keys,valid)!=Result::Spent)++failures;
            for(std::size_t k=0;k<lanes;++k)
            {
                if(live[k].get()!=candidate[k]||live[k].get()==previous[k])++failures;
                else ++swaps;
                compare(k);
                auto p=params[k];p.startupPreRollSamples=0;
                const int advance=int(std::llround(double(frames)/p.stretchRatio));
                const float* next[]{input[0]+leads[k]+advance,input[1]+leads[k]+advance};
                float* ao[]{a[k][0].data(),a[k][1].data()};
                float* bo[]{b[k][0].data(),b[k][1].data()};
                oracle[k]->processBlock(next,ao,2,frames,p);
                live[k]->processBlock(next,bo,2,frames,p);
                compare(k);
            }
        }
        // Explicit rejected generations: no owner bank mutation.
        // The prior reusable-group suite exercises real worker cancellation.
        int rejected=0;
        for(int route=0;route<2;++route){
            const auto gen=std::uint64_t(total+route+1);
            Keys keys{};std::array<Core*,lanes> previous{};
            for(std::size_t k=0;k<lanes;++k){
                keys[k]={gen,k+1,1,gen,gen,0};previous[k]=live[k].get();
            }
            if(!group.begin(gen)){expect(false);return;}
            const float* input[]{left.data(),right.data()};
            for(std::size_t k=0;k<lanes;++k){
                if(route==0&&k==lanes-1)break;
                auto* c=group.tryBegin(k,gen);if(!c){expect(false);return;}
                c->reset();
                leads[k]=c->prepareStartupSeekForTests(input,2,params[k]);
                auto key=keys[k];if(route==1&&k==lanes-1)++key.parameterRevision;
                const bool ok=leads[k]==params[k].startupPreRollSamples&&leads[k]>0;
                group.finish(k,gen,key,ok);
                if(!ok){expect(false);return;}
            }
            const auto expected=route==0?Result::Missing:Result::Invalid;
            if(group.tryCommit(live,keys,valid)==expected)++rejected;else ++failures;
            if(!group.drained()||group.tryCommit(live,keys,valid)!=Result::Spent)++failures;
            for(std::size_t k=0;k<lanes;++k)if(previous[k]!=live[k].get())++failures;
        }
        const auto report=[&](int epoch,const auto& aa,const auto& bb,const auto& cc,const auto& dd,const auto& ee){
            const auto x=tail(aa),y=tail(bb),z=tail(cc),w=tail(dd),v=tail(ee);
            expect(x[0]>=0&&x[0]<=x[1]&&y[0]>=0&&y[0]<=y[1]&&z[0]>=0&&z[0]<=z[1]
                &&w[0]>=0&&w[0]<=w[1]&&v[0]>=0&&v[0]<=v[1]);
            logMessage("[PLAYLIST-PREPARED-GROUP-ADMISSION] rate="+juce::String(rate)
                +" block=128 lanes="+juce::String(int(lanes))+" epoch="+juce::String(epoch)
                +" pairs="+juce::String(int(aa.size()))
                +" inline_p95_us="+juce::String(x[0],3)+" inline_p99_us="+juce::String(x[1],3)
                +" callback_p95_us="+juce::String(y[0],3)+" callback_p99_us="+juce::String(y[1],3)
                +" prep_p95_us="+juce::String(z[0],3)+" prep_p99_us="+juce::String(z[1],3)
                +" combined_p95_us="+juce::String(w[0],3)+" combined_p99_us="+juce::String(w[1],3)
                +" commit_p95_us="+juce::String(v[0],3)+" commit_p99_us="+juce::String(v[1],3));
        };
        for(int epoch=0;epoch<epochs;++epoch){
            std::array<double,pairs> aa{},bb{},cc{},dd{},ee{};
            for(int j=0;j<pairs;++j){
                const int i=epoch*pairs+j;
                aa[j]=baseline[i];bb[j]=callback[i];cc[j]=preparation[i];dd[j]=combined[i];ee[j]=commit[i];
            }
            report(epoch,aa,bb,cc,dd,ee);
        }
        report(-1,baseline,callback,preparation,combined,commit);
        expectEquals(accepted,total);expectEquals(swaps,total*int(lanes));
        expectEquals(compared,total*int(lanes)*frames*4);expectEquals(rejected,2);expectEquals(failures,0);
        logMessage("[PLAYLIST-PREPARED-GROUP-ADMISSION-PCM] rate="+juce::String(rate)
            +" block=128 lanes="+juce::String(int(lanes))+" accepted="+juce::String(accepted)
            +" swaps="+juce::String(swaps)+" rejected="+juce::String(rejected)
            +" compared="+juce::String(compared)+" failures="+juce::String(failures));
    }
};
static PlaylistPreparedGroupAdmissionTimingTests playlistPreparedGroupAdmissionTimingTests;

class PlaylistParallelPreparedGroupTimingTests final : public juce::UnitTest
{
public:
    PlaylistParallelPreparedGroupTimingTests()
        : juce::UnitTest("playlist.pitch.startup.parallel.prepared.group.timing","APEX.Arrangement") {}
    void runTest() override
    {
        using Core=ArrangementEditor::ClipIndependentPitchCore;
        for(int rate:{44100,48000}){
            {PlaylistReusableGroupProof<Core,4> group;exercise<false>(group,rate);}
            {PlaylistReusableGroupProof<Core,8> group;exercise<false>(group,rate);}
            {PlaylistReusableGroupProof<Core,4> group;exercise<true>(group,rate);}
            {PlaylistReusableGroupProof<Core,8> group;exercise<true>(group,rate);}
        }
    }

private:
    // Explicit member template: array extents must not depend on captured
    // locals in nested generic lambdas (MSVC C2975).
    template<bool preRender,std::size_t lanes>
    void exercise(PlaylistReusableGroupProof<ArrangementEditor::ClipIndependentPitchCore,lanes>& group,int rate)
    {
        using namespace ArrangementEditor;
        using Core=ClipIndependentPitchCore;
        using Group=PlaylistReusableGroupProof<Core,lanes>;
        using Bank=typename Group::Bank;
        using Keys=typename Group::Keys;
        using Result=typename Group::Result;
        using Clock=std::chrono::steady_clock;
        static constexpr int frames=128, epochs=3, pairs=40, total=epochs*pairs;
        const auto us=[](auto a,auto b){return std::chrono::duration<double,std::micro>(b-a).count();};
        const auto tail=[](const auto& a){
            auto sorted=a;std::sort(sorted.begin(),sorted.end());
            const auto n=sorted.size();
            return std::array<double,2>{sorted[(95*n+99)/100-1],sorted[(99*n+99)/100-1]};
        };
        beginTest(juce::String(preRender?"V12.22.29 native first-block pre-render":"Two persistent native preparation workers")
            +" "+juce::String(rate)+"/128/"+juce::String(int(lanes)));
        Bank oracle{},live{};
        for(std::size_t k=0;k<lanes;++k)
        {
            oracle[k]=std::make_unique<Core>();live[k]=std::make_unique<Core>();
            auto& candidate=group.setupCandidate(k);candidate=std::make_unique<Core>();
            for(auto* c:{oracle[k].get(),live[k].get(),candidate.get()})c->prepare(rate,512,2);
        }
        const auto length=std::size_t(oracle[0]->maxInputPreRollSamples()+5120);
        std::vector<float> left(length),right(length);
        for(std::size_t j=0;j<length;++j){
            left[j]=float(0.19*std::sin(double(j)*0.037));
            right[j]=float(0.11*std::cos(double(j)*0.061));
        }
        std::array<std::array<std::array<float,frames>,2>,lanes> a{},b{},workerPcm{};
        std::array<std::array<float,frames>,lanes> ramps{};
        std::array<ClipPitchProcessParams,lanes> params{};
        std::array<int,lanes> leads{};
        std::array<double,total> baseline{},callback{},preparation{},combined{},commit{};
        int failures=0,compared=0,accepted=0,swaps=0;
        const auto compare=[&](std::size_t k){
            for(int ch=0;ch<2;++ch)for(int j=0;j<frames;++j){
                ++compared;
                if(!std::isfinite(a[k][ch][j])||!std::isfinite(b[k][ch][j])||a[k][ch][j]!=b[k][ch][j])++failures;
            }
            if(oracle[k]->activeInputLeadSamples()!=live[k]->activeInputLeadSamples()
               ||oracle[k]->latencySamples()!=live[k]->latencySamples()
               ||oracle[k]->getCurrentPitchFactor()!=live[k]->getCurrentPitchFactor())++failures;
        };
        const auto valid=[&](std::size_t k,const Core& c) noexcept {
            return c.activeInputLeadSamples()==leads[k]&&leads[k]>0
                &&c.requiredStartupPreRollSamples(params[k].stretchRatio)==0;
        };
        // Two persistent workers prepare disjoint native DSP slots. Job
        // dispatch and readiness waits are fixture/worker-side only; the
        // measured owner boundary below performs no mutex or condition wait.
        // All job descriptors outlive the workers, including early returns.
        struct WorkerFixture {
            std::mutex mutex;
            std::condition_variable cv;
            bool stop=false;
            std::uint64_t generation=0;
            unsigned completed=0;
            bool holdLast=false, lastHeld=false; // controlled late-worker route only
            std::array<std::thread,2> threads{};
            ~WorkerFixture() {
                { std::lock_guard<std::mutex> guard(mutex); stop=true; }
                cv.notify_all();
                for(auto& t:threads)if(t.joinable())t.join();
            }
        };
        Keys jobKeys{};
        std::array<const float*,2> jobInput{};
        std::array<Core*,lanes> workerCandidates{};
        std::array<bool,2> workerOK{};
        WorkerFixture workers;
        for(std::size_t w=0;w<2;++w)workers.threads[w]=std::thread([&,w]{
            std::uint64_t seen=0;
            for(;;) {
                bool holdThisJob=false;
                {
                    std::unique_lock<std::mutex> lock(workers.mutex);
                    workers.cv.wait(lock,[&]{return workers.stop||workers.generation!=seen;});
                    if(workers.stop)return;
                    seen=workers.generation;
                    holdThisJob=workers.holdLast;
                }
                bool ok=true;
                for(std::size_t k=w;k<lanes;k+=2){
                    auto* c=group.tryBegin(k,seen);
                    workerCandidates[k]=c;
                    if(!c){ok=false;continue;}
                    // V12.22.30: hold a real claimed slot before native work.
                    // Only this worker waits; the owner must reject without waiting.
                    if(holdThisJob&&k==lanes-1){
                        std::unique_lock<std::mutex> lock(workers.mutex);
                        workers.lastHeld=true;
                        workers.cv.notify_all();
                        workers.cv.wait(lock,[&]{return workers.stop||!workers.holdLast;});
                    }
                    c->reset();
                    leads[k]=c->prepareStartupSeekForTests(jobInput.data(),2,params[k]);
                    const bool laneOK=leads[k]==params[k].startupPreRollSamples&&leads[k]>0;
                    // V12.22.29: render the complete first block on the worker
                    // before publishing its state. The owner copies only from
                    // the preallocated PCM bank after whole-group admission.
                    if constexpr(preRender){
                        if(laneOK){
                            const float* src[]{jobInput[0]+leads[k],jobInput[1]+leads[k]};
                            float* dst[]{workerPcm[k][0].data(),workerPcm[k][1].data()};
                            c->processBlock(src,dst,2,frames,params[k]);
                        }
                    }
                    group.finish(k,seen,jobKeys[k],laneOK);
                    ok=ok&&laneOK;
                }
                {
                    std::lock_guard<std::mutex> lock(workers.mutex);
                    workerOK[w]=ok;
                    ++workers.completed;
                }
                workers.cv.notify_all();
            }
        });
        for(int i=0;i<total;++i)
        {
            const auto gen=std::uint64_t(i+1);
            const auto offset=(i*17)%128;
            const float* input[]{left.data()+offset,right.data()+offset};
            Keys keys{};
            std::array<Core*,lanes> previous{},candidate{};
            for(std::size_t k=0;k<lanes;++k)
            {
                previous[k]=live[k].get();oracle[k]->reset();
                ClipPitchProcessParams p;
                p.sampleRate=rate;p.channels=2;
                p.pitchSemitones=k%4==1?0.0:(i%2==0?3.0:-2.0);
                p.stretchRatio=k%4==1||k%4==2?1.25:1.0;
                if(k%4==3){
                    for(int j=0;j<frames;++j)ramps[k][j]=float(p.pitchSemitones)+0.01f*j;
                    p.pitchRampData=ramps[k].data();p.pitchRampLength=frames;
                }
                p.directBuffersForTests=true;p.reuseResetScratchClearForTests=true;
                p.startupPreRollSamples=oracle[k]->requiredStartupPreRollSamples(p.stretchRatio);
                if(p.startupPreRollSamples<=0){expect(false);return;}
                params[k]=p;keys[k]={gen,k+1,1,gen,gen,offset};
            }
            const auto conventional=[&](){
                const auto start=Clock::now();
                for(std::size_t k=0;k<lanes;++k){
                    float* dst[]{a[k][0].data(),a[k][1].data()};
                    oracle[k]->processBlock(input,dst,2,frames,params[k]);
                }
                baseline[i]=us(start,Clock::now());
            };
            const auto prepared=[&](){
                const auto admissionStart=Clock::now();
                if(!group.begin(gen))return false;
                if(gen>1&&group.tryBegin(0,gen-1)!=nullptr)return false;
                {
                    std::lock_guard<std::mutex> lock(workers.mutex);
                    jobInput={input[0],input[1]};jobKeys=keys;
                    workers.completed=0;workers.generation=gen;
                }
                workers.cv.notify_all();
                {
                    std::unique_lock<std::mutex> lock(workers.mutex);
                    if(!workers.cv.wait_for(lock,std::chrono::seconds(30),[&]{return workers.completed==2;}))
                        return false;
                    if(!workerOK[0]||!workerOK[1])return false;
                }
                candidate=workerCandidates;
                // No explicit wait, reset or job dispatch in this timed
                // owner section. Allocation behavior needs a separate audit.
                // The protocol still checks every slot/key.
                const auto boundary=Clock::now();
                if(group.tryCommit(live,keys,valid)!=Result::Accepted)return false;
                const auto afterCommit=Clock::now();
                for(std::size_t k=0;k<lanes;++k){
                    if constexpr(preRender){
                        // The acquire of Ready in tryCommit covers both the
                        // advanced DSP state and the associated PCM. Workers
                        // do not touch this bank again until the next dispatch.
                        b[k]=workerPcm[k];
                    }else{
                        const float* src[]{input[0]+leads[k],input[1]+leads[k]};
                        float* dst[]{b[k][0].data(),b[k][1].data()};
                        live[k]->processBlock(src,dst,2,frames,params[k]);
                    }
                }
                const auto end=Clock::now();
                commit[i]=us(boundary,afterCommit);
                callback[i]=us(boundary,end);
                preparation[i]=us(admissionStart,boundary); // wall time, includes worker reset and dispatch
                combined[i]=preparation[i]+callback[i];
                return true;
            };
            if((i+i/pairs)%2==0){conventional();if(!prepared()){expect(false);return;}}
            else {if(!prepared()){expect(false);return;}conventional();}
            ++accepted;
            if(!group.drained()||group.tryCommit(live,keys,valid)!=Result::Spent)++failures;
            for(std::size_t k=0;k<lanes;++k)
            {
                if(live[k].get()!=candidate[k]||live[k].get()==previous[k])++failures;
                else ++swaps;
                compare(k);
                auto p=params[k];p.startupPreRollSamples=0;
                const int advance=int(std::llround(double(frames)/p.stretchRatio));
                const float* next[]{input[0]+leads[k]+advance,input[1]+leads[k]+advance};
                float* ao[]{a[k][0].data(),a[k][1].data()};
                float* bo[]{b[k][0].data(),b[k][1].data()};
                oracle[k]->processBlock(next,ao,2,frames,p);
                live[k]->processBlock(next,bo,2,frames,p);
                compare(k);
            }
        }
        // Explicit rejected generations: no owner bank mutation.
        // Workers are idle here. The prior reusable-group suite exercises
        // real worker cancellation during a claimed slot.
        int rejected=0;
        for(int route=0;route<2;++route){
            const auto gen=std::uint64_t(total+route+1);
            Keys keys{};std::array<Core*,lanes> previous{};
            for(std::size_t k=0;k<lanes;++k){
                keys[k]={gen,k+1,1,gen,gen,0};previous[k]=live[k].get();
            }
            if(!group.begin(gen)){expect(false);return;}
            const float* input[]{left.data(),right.data()};
            for(std::size_t k=0;k<lanes;++k){
                if(route==0&&k==lanes-1)break;
                auto* c=group.tryBegin(k,gen);if(!c){expect(false);return;}
                c->reset();
                leads[k]=c->prepareStartupSeekForTests(input,2,params[k]);
                auto key=keys[k];if(route==1&&k==lanes-1)++key.parameterRevision;
                const bool ok=leads[k]==params[k].startupPreRollSamples&&leads[k]>0;
                group.finish(k,gen,key,ok);
                if(!ok){expect(false);return;}
            }
            const auto expected=route==0?Result::Missing:Result::Invalid;
            if(group.tryCommit(live,keys,valid)==expected)++rejected;else ++failures;
            if(!group.drained()||group.tryCommit(live,keys,valid)!=Result::Spent)++failures;
            for(std::size_t k=0;k<lanes;++k)if(previous[k]!=live[k].get())++failures;
        }
        const auto report=[&](int epoch,const auto& aa,const auto& bb,const auto& cc,const auto& dd,const auto& ee){
            const auto x=tail(aa),y=tail(bb),z=tail(cc),w=tail(dd),v=tail(ee);
            expect(x[0]>=0&&x[0]<=x[1]&&y[0]>=0&&y[0]<=y[1]&&z[0]>=0&&z[0]<=z[1]
                &&w[0]>=0&&w[0]<=w[1]&&v[0]>=0&&v[0]<=v[1]);
            logMessage(juce::String(preRender?"[PLAYLIST-PARALLEL-PRERENDER-GROUP] rate=":"[PLAYLIST-PARALLEL-PREPARED-GROUP] rate=")+juce::String(rate)
                +" block=128 lanes="+juce::String(int(lanes))+" epoch="+juce::String(epoch)
                +" pairs="+juce::String(int(aa.size()))+" workers=2"
                +" callback_overruns="+juce::String(int(std::count_if(bb.begin(),bb.end(),[&](double v){return v>1000000.0*frames/rate;})))
                +" inline_p95_us="+juce::String(x[0],3)+" inline_p99_us="+juce::String(x[1],3)
                +" callback_p95_us="+juce::String(y[0],3)+" callback_p99_us="+juce::String(y[1],3)
                +" prep_p95_us="+juce::String(z[0],3)+" prep_p99_us="+juce::String(z[1],3)
                +" combined_p95_us="+juce::String(w[0],3)+" combined_p99_us="+juce::String(w[1],3)
                +" commit_p95_us="+juce::String(v[0],3)+" commit_p99_us="+juce::String(v[1],3));
        };
        for(int epoch=0;epoch<epochs;++epoch){
            std::array<double,pairs> aa{},bb{},cc{},dd{},ee{};
            for(int j=0;j<pairs;++j){
                const int i=epoch*pairs+j;
                aa[j]=baseline[i];bb[j]=callback[i];cc[j]=preparation[i];dd[j]=combined[i];ee[j]=commit[i];
            }
            report(epoch,aa,bb,cc,dd,ee);
        }
        report(-1,baseline,callback,preparation,combined,commit);
        expectEquals(accepted,total);expectEquals(swaps,total*int(lanes));
        expectEquals(compared,total*int(lanes)*frames*4);expectEquals(rejected,2);expectEquals(failures,0);
        logMessage(juce::String(preRender?"[PLAYLIST-PARALLEL-PRERENDER-GROUP-PCM] rate=":"[PLAYLIST-PARALLEL-PREPARED-GROUP-PCM] rate=")+juce::String(rate)
            +" block=128 lanes="+juce::String(int(lanes))+" accepted="+juce::String(accepted)
            +" swaps="+juce::String(swaps)+" rejected="+juce::String(rejected)
            +" compared="+juce::String(compared)+" failures="+juce::String(failures));
        if constexpr(preRender){
            // V12.22.30: real worker still owns the last lane at the boundary.
            // Deterministic barrier is OUTSIDE the owner measurement. This is
            // a forced-miss native recovery proof, not a device deadline test.
            // Preserve whole-group fallback as the baseline. The subset
            // route differs only at admission and the work of missing lanes.
            for(int route=0;route<2;++route){
            const bool partial=route==1;
            beginTest(juce::String(partial?"V12.22.31 independent ready-lane recovery":
                "V12.22.30 nonwaiting late native group fallback")+" "+juce::String(rate)
                +"/128/"+juce::String(int(lanes)));
            const int initialCompared=compared, initialFailures=failures;
            int missing=0, blockedReuse=0, ownershipOK=0, drainedLate=0, reused=0, rebuilt=0;
            std::array<double,total> lateAdmission{},lateFallback{},lateOwner{},lateDrain{};
            for(int i=0;i<total;++i){
                const auto gen=std::uint64_t(total+3+route*total+i);
                const int offset=(i*23)%128;
                const float* input[]{left.data()+offset,right.data()+offset};
                Keys keys{};
                std::array<Core*,lanes> previous{};
                for(std::size_t k=0;k<lanes;++k){
                    previous[k]=live[k].get();
                    oracle[k]->reset();
                    params[k].startupPreRollSamples=oracle[k]->requiredStartupPreRollSamples(params[k].stretchRatio);
                    keys[k]={gen,k+1,1,gen,gen,offset};
                    if(params[k].startupPreRollSamples<=0){expect(false);return;}
                }
                if(!group.begin(gen)){expect(false);return;}
                {
                    std::lock_guard<std::mutex> lock(workers.mutex);
                    jobInput={input[0],input[1]};jobKeys=keys;
                    workers.completed=0;workers.lastHeld=false;workers.holdLast=true;
                    workers.generation=gen;
                }
                workers.cv.notify_all();
                {
                    std::unique_lock<std::mutex> lock(workers.mutex);
                    if(!workers.cv.wait_for(lock,std::chrono::seconds(30),[&]{
                        return workers.lastHeld&&workers.completed==1;
                    })||!workerOK[0]){expect(false);return;}
                }
                // Last lane remains Working until after this boundary.
                // No mutex, sleep, polling, log, allocation or join here.
                std::array<bool,lanes> transferred{};
                const auto boundary=Clock::now();
                const auto result=partial?group.tryCommitReadySubset(live,keys,transferred,valid):
                    group.tryCommit(live,keys,valid);
                const auto afterAdmission=Clock::now();
                lateAdmission[i]=us(boundary,afterAdmission);
                if(result!=(partial?Result::Accepted:Result::Missing)){expect(false);return;}
                ++missing;
                if(!group.drained()&&!group.begin(gen+1)
                    &&group.tryCommit(live,keys,valid)==Result::Spent)++blockedReuse;
                else ++failures;
                bool correct=true;
                for(std::size_t k=0;k<lanes;++k){
                    const bool expected=partial&&k!=lanes-1;
                    correct=correct&&transferred[k]==expected
                        &&live[k].get()==(expected?workerCandidates[k]:previous[k])
                        &&(!expected||live[k].get()!=previous[k]);
                }
                if(correct)++ownershipOK;else {expect(false);return;}
                // Copy only PCM published with the acquired ready state.
                // Rebuild missing lanes on the existing live bank while
                // the late worker is still blocked. No stale PCM copy.
                // Reset cost is included. The measured sum excludes fixture
                // assertions and deliberately injected worker-gate latency.
                const auto fallbackStart=Clock::now();
                for(std::size_t k=0;k<lanes;++k){
                    if(transferred[k]){
                        b[k]=workerPcm[k];
                    }else{
                        live[k]->reset();
                        float* dst[]{b[k][0].data(),b[k][1].data()};
                        live[k]->processBlock(input,dst,2,frames,params[k]);
                    }
                }
                const auto fallbackEnd=Clock::now();
                lateFallback[i]=us(fallbackStart,fallbackEnd);
                lateOwner[i]=lateAdmission[i]+lateFallback[i];
                for(bool took:transferred){if(took)++reused;else ++rebuilt;}
                // Release and drain outside the owner path. Worker writes
                // candidate PCM/state only, never the live bank or b[].
                {
                    std::lock_guard<std::mutex> lock(workers.mutex);
                    workers.holdLast=false;
                }
                workers.cv.notify_all();
                // Independent oracle and subsequent-block continuity.
                for(std::size_t k=0;k<lanes;++k){
                    float* dst[]{a[k][0].data(),a[k][1].data()};
                    oracle[k]->processBlock(input,dst,2,frames,params[k]);
                    compare(k);
                    auto p=params[k];p.startupPreRollSamples=0;
                    const int advance=int(std::llround(double(frames)/p.stretchRatio));
                    const int lead=oracle[k]->activeInputLeadSamples();
                    const float* next[]{input[0]+lead+advance,input[1]+lead+advance};
                    float* ao[]{a[k][0].data(),a[k][1].data()};
                    float* bo[]{b[k][0].data(),b[k][1].data()};
                    oracle[k]->processBlock(next,ao,2,frames,p);
                    live[k]->processBlock(next,bo,2,frames,p);
                    compare(k);
                }
                {
                    std::unique_lock<std::mutex> lock(workers.mutex);
                    if(!workers.cv.wait_for(lock,std::chrono::seconds(30),[&]{return workers.completed==2;})
                        ||!workerOK[0]||!workerOK[1]){expect(false);return;}
                }
                lateDrain[i]=us(fallbackEnd,Clock::now());
                if(group.drained()&&group.tryCommit(live,keys,valid)==Result::Spent
                    &&group.tryBegin(lanes-1,gen)==nullptr)++drainedLate;
                else ++failures;
            }
            const auto lateReport=[&](int epoch,const auto& aa,const auto& ff,const auto& oo,const auto& dd){
                const auto x=tail(aa),y=tail(ff),z=tail(oo),w=tail(dd);
                expect(x[0]>=0&&x[0]<=x[1]&&y[0]>=0&&y[0]<=y[1]
                    &&z[0]>=0&&z[0]<=z[1]&&w[0]>=0&&w[0]<=w[1]);
                const auto budget=1000000.0*frames/rate;
                logMessage(juce::String(partial?"[PLAYLIST-NATIVE-PARTIAL-FALLBACK] rate=":
                    "[PLAYLIST-NATIVE-LATE-FALLBACK] rate=")+juce::String(rate)
                    +" block=128 lanes="+juce::String(int(lanes))+" epoch="+juce::String(epoch)
                    +" pairs="+juce::String(int(aa.size()))
                    +" admission_p95_us="+juce::String(x[0],3)+" admission_p99_us="+juce::String(x[1],3)
                    +" fallback_p95_us="+juce::String(y[0],3)+" fallback_p99_us="+juce::String(y[1],3)
                    +" owner_sum_p95_us="+juce::String(z[0],3)+" owner_sum_p99_us="+juce::String(z[1],3)
                    +" post_fallback_drain_including_oracle_p95_us="+juce::String(w[0],3)
                    +" post_fallback_drain_including_oracle_p99_us="+juce::String(w[1],3)
                    +" owner_sum_overruns="+juce::String(int(std::count_if(oo.begin(),oo.end(),[&](double v){return v>budget;}))));
            };
            for(int epoch=0;epoch<epochs;++epoch){
                std::array<double,pairs> aa{},ff{},oo{},dd{};
                for(int j=0;j<pairs;++j){
                    const int i=epoch*pairs+j;
                    aa[j]=lateAdmission[i];ff[j]=lateFallback[i];oo[j]=lateOwner[i];dd[j]=lateDrain[i];
                }
                lateReport(epoch,aa,ff,oo,dd);
            }
            lateReport(-1,lateAdmission,lateFallback,lateOwner,lateDrain);
            expectEquals(missing,total);expectEquals(blockedReuse,total);
            expectEquals(ownershipOK,total);expectEquals(drainedLate,total);
            expectEquals(reused,partial?total*(int(lanes)-1):0);
            expectEquals(rebuilt,partial?total:total*int(lanes));
            expectEquals(compared-initialCompared,total*int(lanes)*frames*4);
            expectEquals(failures-initialFailures,0);
            logMessage(juce::String(partial?"[PLAYLIST-NATIVE-PARTIAL-FALLBACK-PCM] rate=":
                "[PLAYLIST-NATIVE-LATE-FALLBACK-PCM] rate=")+juce::String(rate)
                +" block=128 lanes="+juce::String(int(lanes))
                +" missing="+juce::String(missing)+" blocked_reuse="+juce::String(blockedReuse)
                +" unchanged="+juce::String(partial?0:ownershipOK)+" drained="+juce::String(drainedLate)
                +" compared="+juce::String(compared-initialCompared)
                +" failures="+juce::String(failures-initialFailures)
                +" ownership_ok="+juce::String(ownershipOK)+" reused="+juce::String(reused)
                +" rebuilt="+juce::String(rebuilt));
            }
            // Fail closed on stale ready keys, duplicate request identities,
            // and empty snapshots. No live bank mutation or late replay.
            beginTest("V12.22.31 partial admission rejection "+juce::String(rate)
                +"/128/"+juce::String(int(lanes)));
            for(int route=0;route<3;++route){
                const auto gen=std::uint64_t(3*total+3+route);
                Keys keys{};
                std::array<Core*,lanes> previous{};
                std::array<bool,lanes> transferred{};
                transferred.fill(true);
                for(std::size_t k=0;k<lanes;++k){
                    previous[k]=live[k].get();
                    keys[k]={gen,k+1,1,gen,gen,0};
                }
                if(!group.begin(gen)){expect(false);return;}
                if(route!=2){
                    auto* c=group.tryBegin(0,gen);
                    if(!c){expect(false);return;}
                    auto key=keys[0];
                    if(route==0)++key.parameterRevision;
                    group.finish(0,gen,key,true);
                    if(route==1)keys[1].clip=keys[0].clip;
                }
                const auto acceptIdentityOnly=[](std::size_t,const Core&) noexcept{return true;};
                const auto result=group.tryCommitReadySubset(live,keys,transferred,acceptIdentityOnly);
                expect(result==(route==2?Result::Missing:Result::Invalid));
                expect(std::none_of(transferred.begin(),transferred.end(),[](bool v){return v;}));
                expect(group.drained());
                expect(group.tryCommitReadySubset(live,keys,transferred,acceptIdentityOnly)==Result::Spent);
                for(std::size_t k=0;k<lanes;++k)expect(live[k].get()==previous[k]);
            }
        }
    }
};
static PlaylistParallelPreparedGroupTimingTests playlistParallelPreparedGroupTimingTests;



// Isolated, serial model of predictive loop preparation. This does not
// publish a live core or claim to model worker scheduling.
class PlaylistPredictiveLoopProofTests final : public juce::UnitTest
{
public:
    PlaylistPredictiveLoopProofTests()
        : juce::UnitTest("playlist.pitch.startup.predictive.loop","APEX.Arrangement") {}
    void runTest() override
    {
        beginTest("Two cores: valid prediction, stale generation and missing preparation");
        using namespace ArrangementEditor;
        constexpr int loops=6, blocks=8, callbacks=loops*blocks;
        const double frequency=double(juce::Time::getHighResolutionTicksPerSecond());
        expect(frequency>0.0);if(frequency<=0.0)return;
        for(double rate:{44100.0,48000.0})
            for(int frames:{64,256})
                for(int mode=0;mode<4;++mode)
                {
                    ClipIndependentPitchCore baseline;
                    std::array<ClipIndependentPitchCore,2> cores;
                    baseline.prepare(rate,512,2);
                    for(auto& core:cores)core.prepare(rate,512,2);
                    const auto length=static_cast<std::size_t>(baseline.maxInputPreRollSamples()+5120);
                    std::vector<float> left(length),right(length),firstLeft(length),firstRight(length);
                    std::array<float,256> l0{},l1{},r0{},r1{},ramp{},nextRamp{};
                    float* out0[]{l0.data(),l1.data()};
                    float* out1[]{r0.data(),r1.data()};
                    const auto fill=[&](std::vector<float>& a,std::vector<float>& b,int position)
                    {
                        for(std::size_t j=0;j<length;++j)
                        {
                            a[j]=float(0.21*std::sin((double(j)+position)*0.037));
                            b[j]=float(0.17*std::cos((double(j)+position)*0.061));
                        }
                    };
                    fill(firstLeft,firstRight,0);
                    const float* first[]{firstLeft.data(),firstRight.data()};
                    const auto params=[&](int loop,std::array<float,256>& values)
                    {
                        ClipPitchProcessParams p;
                        p.sampleRate=static_cast<int>(rate);p.channels=2;
                        p.pitchSemitones=mode==1?0.0:(loop==2?-2.0:3.0);
                        p.stretchRatio=(mode==1||mode==2)?(loop==2?1.15:1.25):1.0;
                        if(mode==3)
                        {
                            for(int j=0;j<frames;++j)values[static_cast<std::size_t>(j)]=float(p.pitchSemitones)+0.01f*j;
                            p.pitchRampData=values.data();p.pitchRampLength=frames;
                        }
                        return p;
                    };
                    int active=0, candidateLoop=-1, candidateGeneration=-1, candidateLead=0;
                    int hits=0,stale=0,missing=0,prepared=0,failures=0,compared=0;
                    int baselineOverruns=0,predictiveOverruns=0,prepareOverruns=0;
                    ClipStartupSeekProfileForTests oldSeek,newSeek;
                    double maxDelta=0.0,oldWrapMax=0.0,newWrapMax=0.0,prepMax=0.0;
                    double oldHitMax=0.0,newHitMax=0.0;
                    int hitOverruns=0;
                    std::array<double,callbacks> oldTimes{},newTimes{};
                    const double budget=frames*1.0e6/rate;
                    const auto micros=[&](int64_t ticks){return ticks*1.0e6/frequency;};
                    for(int loop=0;loop<loops;++loop)
                        for(int block=0;block<blocks;++block)
                        {
                            fill(left,right,block*frames);
                            const float* in[]{left.data(),right.data()};
                            auto p=params(loop,ramp);
                            auto q=p;
                            p.startupSeekProfileForTests=&oldSeek;
                            q.startupSeekProfileForTests=&newSeek;
                            const auto oldStart=juce::Time::getHighResolutionTicks();
                            if(block==0)baseline.reset();
                            p.startupPreRollSamples=baseline.requiredStartupPreRollSamples(p.stretchRatio);
                            baseline.processBlock(in,out0,2,frames,p);
                            const double oldUs=micros(juce::Time::getHighResolutionTicks()-oldStart);
                            const auto newStart=juce::Time::getHighResolutionTicks();
                            int lead=0;
                            bool usedPrepared=false;
                            if(block==0)
                            {
                                // Loop 2 simulates a control edit after preparation;
                                // loop 3 deliberately has no candidate.
                                const int generation=loop==2?1:0;
                                if(candidateLoop==loop && candidateGeneration==generation && candidateLead>0)
                                {
                                    active=1-active;lead=candidateLead;++hits;usedPrepared=true;
                                }
                                else
                                {
                                    if(candidateLoop==loop)++stale;else ++missing;
                                    cores[active].reset();
                                }
                                candidateLoop=-1;candidateGeneration=-1;candidateLead=0;
                            }
                            auto& core=cores[active];
                            q.startupPreRollSamples=core.requiredStartupPreRollSamples(q.stretchRatio);
                            const float* nextInput[]{in[0]+lead,in[1]+lead};
                            core.processBlock(nextInput,out1,2,frames,q);
                            const double newUs=micros(juce::Time::getHighResolutionTicks()-newStart);
                            oldTimes[static_cast<std::size_t>(loop*blocks+block)]=oldUs;
                            newTimes[static_cast<std::size_t>(loop*blocks+block)]=newUs;
                            if(usedPrepared)
                            {
                                oldHitMax=std::max(oldHitMax,oldUs);newHitMax=std::max(newHitMax,newUs);
                                if(newUs>budget)++hitOverruns;
                            }
                            if(oldUs>budget)++baselineOverruns;
                            if(newUs>budget)++predictiveOverruns;
                            if(block==0){oldWrapMax=std::max(oldWrapMax,oldUs);newWrapMax=std::max(newWrapMax,newUs);}
                            for(int ch=0;ch<2;++ch)
                                for(int j=0;j<frames;++j)
                                {
                                    const float x=out0[ch][j],y=out1[ch][j];
                                    ++compared;
                                    if(!std::isfinite(x)||!std::isfinite(y)){++failures;continue;}
                                    const double delta=std::abs(double(x)-double(y));
                                    maxDelta=std::max(maxDelta,delta);
                                    if(delta>1.0e-5)++failures;
                                }
                            if(baseline.latencySamples()!=core.latencySamples()
                                || baseline.activeInputLeadSamples()!=core.activeInputLeadSamples()
                                || baseline.getCurrentPitchFactor()!=core.getCurrentPitchFactor())++failures;

                            // Prepare the next loop one full callback ahead, on
                            // the inactive core only. Separate timing; serial fixture.
                            if(block==blocks-2 && loop+1<loops && loop+1!=3)
                            {
                                auto& standby=cores[1-active];
                                auto future=params(loop+1==2?1:loop+1,nextRamp);
                                future.startupSeekProfileForTests=&newSeek;
                                const auto prepStart=juce::Time::getHighResolutionTicks();
                                standby.reset();
                                future.startupPreRollSamples=standby.requiredStartupPreRollSamples(future.stretchRatio);
                                candidateLead=standby.prepareStartupSeekForTests(first,2,future);
                                const double prepUs=micros(juce::Time::getHighResolutionTicks()-prepStart);
                                prepMax=std::max(prepMax,prepUs);
                                if(prepUs>budget)++prepareOverruns;
                                if(candidateLead<=0 || candidateLead!=future.startupPreRollSamples)++failures;
                                candidateLoop=loop+1;candidateGeneration=0;++prepared;
                            }
                        }
                    expectEquals(compared,callbacks*frames*2);
                    expectEquals(hits,3);expectEquals(stale,1);expectEquals(missing,2);
                    expectEquals(prepared,4);expectEquals(oldSeek.calls,6);expectEquals(newSeek.calls,7);
                    expectEquals(failures,0);
                    std::sort(oldTimes.begin(),oldTimes.end());std::sort(newTimes.begin(),newTimes.end());
                    // Nearest-rank p99 is the maximum for a 48-block cell.
                    const auto us=[](double v){return juce::String(v,3);};
                    logMessage("[PLAYLIST-PREDICTIVE-LOOP] rate="+juce::String(static_cast<int>(rate))
                        +" block="+juce::String(frames)+" mode="+juce::String(mode)
                        +" callbacks=48 compared="+juce::String(compared)
                        +" hits="+juce::String(hits)+" stale="+juce::String(stale)
                        +" missing="+juce::String(missing)+" prepared="+juce::String(prepared)
                        +" old_overruns="+juce::String(baselineOverruns)+" new_overruns="+juce::String(predictiveOverruns)
                        +" prep_overruns="+juce::String(prepareOverruns)+" hit_overruns="+juce::String(hitOverruns)
                        +" old_p99_us="+us(oldTimes.back())+" new_p99_us="+us(newTimes.back())
                        +" old_hit_max_us="+us(oldHitMax)+" new_hit_max_us="+us(newHitMax)
                        +" old_wrap_max_us="+us(oldWrapMax)+" new_wrap_max_us="+us(newWrapMax)
                        +" prep_max_us="+us(prepMax)+" budget_us="+us(budget)
                        +" max_delta="+juce::String(maxDelta,9)+" failures="+juce::String(failures));
                }
    }
};
static PlaylistPredictiveLoopProofTests playlistPredictiveLoopProofTests;

class PlaylistLockFreeHandoffTests final : public juce::UnitTest
{
public:
    PlaylistLockFreeHandoffTests()
        : juce::UnitTest("playlist.pitch.startup.lockfree.handoff","APEX.Arrangement") {}
    void runTest() override
    {
        using namespace ArrangementEditor;
        struct Payload { std::array<std::uint64_t,32> words{}; };
        using Handoff=ClipPreparedHandoffProof<Payload>;
        using Result=Handoff::Result;
        const auto key=[](std::uint64_t n)
        {return ClipPreparedHandoffKey{n,n/4,n/7,static_cast<std::int64_t>(n*64)};};
        beginTest("Ownership, incomplete publication, cancellation and stale keys");
        Handoff h;
        Payload* out=nullptr;
        expect(h.tryAcquire(0,key(1),out)==Result::Unavailable && out==nullptr);
        auto* p=h.tryBegin(0);
        expect(p!=nullptr);if(!p)return;
        expect(h.tryBegin(0)==nullptr);
        expect(h.tryAcquire(0,key(1),out)==Result::Unavailable && out==nullptr);
        h.cancel(0);
        p=h.tryBegin(0);expect(p!=nullptr);if(!p)return;
        h.publish(0,key(1));
        expect(h.tryBegin(0)==nullptr);
        expect(h.tryAcquire(0,key(1),out)==Result::Acquired && out==p);
        expect(h.tryBegin(0)==nullptr);
        expect(h.tryAcquire(0,key(1),out)==Result::Unavailable && out==nullptr);
        auto* other=h.tryBegin(1);expect(other!=nullptr);if(!other){h.release(0);return;}
        h.publish(1,key(2));
        expect(h.tryAcquire(1,key(3),out)==Result::Stale && out==nullptr);
        expect(h.tryBegin(0)==nullptr);
        h.release(0);
        for(int field=0;field<4;++field)
        {
            p=h.tryBegin(0);expect(p!=nullptr);if(!p)return;
            auto wrong=key(11);
            if(field==0)++wrong.generation;
            if(field==1)++wrong.sourceRevision;
            if(field==2)++wrong.parameterRevision;
            if(field==3)++wrong.position;
            h.publish(0,wrong);
            expect(h.tryAcquire(0,key(11),out)==Result::Stale && out==nullptr);
        }
        beginTest("Concurrent bounded two-slot publication and reuse");
        Handoff pipe;
        constexpr int count=8192;
        std::atomic<bool> stop{false};
        std::atomic<int> published{0};
        int acquired=0,stale=0,failures=0,compared=0;
        const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(15);
        std::thread worker([&]{
            for(int n=0;n<count && !stop.load(std::memory_order_relaxed);++n)
            {
                const auto slot=static_cast<unsigned>(n%2);
                Payload* dst=nullptr;
                while(!(dst=pipe.tryBegin(slot)))
                {
                    if(stop.load(std::memory_order_relaxed)||std::chrono::steady_clock::now()>=deadline)return;
                    std::this_thread::yield();
                }
                for(std::size_t j=0;j<dst->words.size();++j)
                    dst->words[j]=static_cast<std::uint64_t>(n)*131u+j;
                auto k=key(static_cast<std::uint64_t>(n));
                if(n%7==0)++k.parameterRevision;
                pipe.publish(slot,k);
                ++published;
            }
        });
        for(int n=0;n<count;++n)
        {
            const auto slot=static_cast<unsigned>(n%2);
            Result status=Result::Unavailable;
            // Test harness only: audio integration must use a single attempt.
            while((status=pipe.tryAcquire(slot,key(static_cast<std::uint64_t>(n)),out))==Result::Unavailable)
            {
                if(std::chrono::steady_clock::now()>=deadline)break;
                std::this_thread::yield();
            }
            if(status==Result::Unavailable){++failures;break;}
            if(status==Result::Stale){++stale;if(n%7!=0)++failures;continue;}
            ++acquired;
            if(n%7==0||!out)++failures;
            if(out)
                for(std::size_t j=0;j<out->words.size();++j)
                {
                    ++compared;
                    if(out->words[j]!=static_cast<std::uint64_t>(n)*131u+j)++failures;
                }
            pipe.release(slot);
        }
        stop.store(true,std::memory_order_relaxed);worker.join();
        constexpr int staleExpected=(count+6)/7;
        expectEquals(published.load(),count);
        expectEquals(stale,staleExpected);expectEquals(acquired,count-staleExpected);
        expectEquals(compared,(count-staleExpected)*32);expectEquals(failures,0);
        logMessage("[PLAYLIST-HANDOFF] published="+juce::String(published.load())
            +" acquired="+juce::String(acquired)+" stale="+juce::String(stale)
            +" compared="+juce::String(compared)+" failures="+juce::String(failures));

        beginTest("Worker prepares real SignalSmith core; consumer owns DSP until release");
        using Core=ClipIndependentPitchCore;
        using CorePipe=ClipPreparedHandoffProof<Core>;
        constexpr int frames=64,starts=8,blocks=4;
        for(double rate:{44100.0,48000.0})
            for(int mode=0;mode<4;++mode)
            {
                CorePipe cores;
                Core baseline;baseline.prepare(rate,512,2);
                for(unsigned i=0;i<2;++i)cores.setupPayload(i).prepare(rate,512,2);
                const auto size=static_cast<std::size_t>(baseline.maxInputPreRollSamples()+5120);
                std::vector<float> left(size),right(size);
                for(std::size_t i=0;i<size;++i)
                {
                    left[i]=float(0.21*std::sin(double(i)*0.037));
                    right[i]=float(0.17*std::cos(double(i)*0.061));
                }
                const float* input[]{left.data(),right.data()};
                std::array<float,frames> ramp{},l0{},l1{},r0{},r1{};
                for(int i=0;i<frames;++i)ramp[static_cast<std::size_t>(i)]=3.0f+0.01f*i;
                ClipPitchProcessParams params;
                params.sampleRate=static_cast<int>(rate);params.channels=2;
                params.pitchSemitones=mode==1?0.0:3.0;
                params.stretchRatio=(mode==1||mode==2)?1.25:1.0;
                if(mode==3){params.pitchRampData=ramp.data();params.pitchRampLength=frames;}
                std::atomic<bool> abort{false};
                std::atomic<int> workerFailures{0};
                int errors=0,pcm=0,transfers=0;
                double maxDelta=0.0;
                float* oldOut[]{l0.data(),l1.data()};
                float* newOut[]{r0.data(),r1.data()};
                const auto until=std::chrono::steady_clock::now()+std::chrono::seconds(15);
                std::thread producer([&]{
                    for(int n=0;n<starts && !abort.load(std::memory_order_relaxed);++n)
                    {
                        const auto slot=static_cast<unsigned>(n%2);
                        Core* core=nullptr;
                        while(!(core=cores.tryBegin(slot)))
                        {
                            if(abort.load(std::memory_order_relaxed)||std::chrono::steady_clock::now()>=until)return;
                            std::this_thread::yield();
                        }
                        core->reset();
                        auto p=params;
                        p.startupPreRollSamples=core->requiredStartupPreRollSamples(p.stretchRatio);
                        const int lead=core->prepareStartupSeekForTests(input,2,p);
                        if(lead<=0||lead!=p.startupPreRollSamples)
                        {++workerFailures;cores.cancel(slot);return;}
                        cores.publish(slot,key(static_cast<std::uint64_t>(n)));
                    }
                });
                for(int n=0;n<starts;++n)
                {
                    const auto slot=static_cast<unsigned>(n%2);
                    Core* core=nullptr;
                    auto status=CorePipe::Result::Unavailable;
                    while((status=cores.tryAcquire(slot,key(static_cast<std::uint64_t>(n)),core))==CorePipe::Result::Unavailable)
                    {
                        if(std::chrono::steady_clock::now()>=until)break;
                        std::this_thread::yield();
                    }
                    if(status!=CorePipe::Result::Acquired||!core){++errors;break;}
                    ++transfers;
                    baseline.reset();
                    for(int block=0;block<blocks;++block)
                    {
                        auto p=params,q=params;
                        p.startupPreRollSamples=baseline.requiredStartupPreRollSamples(p.stretchRatio);
                        q.startupPreRollSamples=core->requiredStartupPreRollSamples(q.stretchRatio);
                        const int lead=block==0?core->activeInputLeadSamples():0;
                        const float* oldInput[]{input[0]+block*frames,input[1]+block*frames};
                        const float* newInput[]{oldInput[0]+lead,oldInput[1]+lead};
                        baseline.processBlock(oldInput,oldOut,2,frames,p);
                        core->processBlock(newInput,newOut,2,frames,q);
                        for(int ch=0;ch<2;++ch)
                            for(int j=0;j<frames;++j)
                            {
                                ++pcm;
                                const float x=oldOut[ch][j],y=newOut[ch][j];
                                if(!std::isfinite(x)||!std::isfinite(y)){++errors;continue;}
                                const double delta=std::abs(double(x)-double(y));
                                maxDelta=std::max(maxDelta,delta);
                                if(delta>1.0e-5)++errors;
                            }
                        if(baseline.latencySamples()!=core->latencySamples()
                            || baseline.activeInputLeadSamples()!=core->activeInputLeadSamples()
                            || baseline.getCurrentPitchFactor()!=core->getCurrentPitchFactor())++errors;
                    }
                    cores.release(slot);
                }
                abort.store(true,std::memory_order_relaxed);producer.join();
                errors+=workerFailures.load();
                expectEquals(transfers,starts);expectEquals(pcm,starts*blocks*frames*2);expectEquals(errors,0);
                logMessage("[PLAYLIST-HANDOFF-DSP] rate="+juce::String(static_cast<int>(rate))
                    +" mode="+juce::String(mode)+" transfers="+juce::String(transfers)
                    +" compared="+juce::String(pcm)+" max_delta="+juce::String(maxDelta,9)
                    +" failures="+juce::String(errors));
            }
    }
};
static PlaylistLockFreeHandoffTests playlistLockFreeHandoffTests;

class PlaylistPreparedWorkerTests final : public juce::UnitTest
{
public:
    PlaylistPreparedWorkerTests()
        : juce::UnitTest("playlist.pitch.startup.worker.scheduling","APEX.Arrangement") {}
    void runTest() override
    {
        using namespace ArrangementEditor;
        using Queue=ClipPreparedWorkerProof<16>;
        using Admission=Queue::Admission;
        const auto key=[](std::uint64_t n)
        {return ClipPreparedHandoffKey{n,n/4,n/7,static_cast<std::int64_t>(n*64)};};
        beginTest("Bounded FIFO, admission boundaries and overflow-safe slack");
        Queue q;
        ClipPreparedWorkRequest request{key(1),100,20,0},taken;
        expect(!q.tryTake(taken));
        for(unsigned i=0;i<15;++i){request.key=key(i);expect(q.trySubmit(request));}
        expect(!q.trySubmit(request));
        for(unsigned i=0;i<15;++i){expect(q.tryTake(taken));expect(taken.key==key(i));}
        expect(!q.tryTake(taken));
        request={key(1),100,20,0};
        expect(Queue::admit(request,key(1),70,10)==Admission::Accepted);
        expect(Queue::admit(request,key(1),71,10)==Admission::InsufficientSlack);
        expect(Queue::admit(request,key(1),100,0)==Admission::Expired);
        expect(Queue::admit(request,key(2),70,10)==Admission::Stale);
        expect(Queue::admit(request,key(1),0,~std::uint64_t{0})==Admission::InsufficientSlack);
        expect(Queue::canPublish(request,key(1),99));
        expect(!Queue::canPublish(request,key(1),100));
        expect(!Queue::canPublish(request,key(2),99));
        request.slot=2;expect(Queue::admit(request,key(1),0,0)==Admission::Invalid);
        request.slot=0;request.estimatedCost=0;expect(Queue::admit(request,key(1),0,0)==Admission::Invalid);

        beginTest("Concurrent request ring integrity under backpressure");
        Queue pipe;
        constexpr int count=16384;
        std::atomic<bool> abort{false};
        std::atomic<int> submitted{0};
        int received=0,failures=0;
        const auto until=std::chrono::steady_clock::now()+std::chrono::seconds(15);
        std::thread producer([&]{
            for(int n=0;n<count&&!abort.load(std::memory_order_relaxed);++n)
            {
                const auto i=static_cast<std::uint64_t>(n);
                ClipPreparedWorkRequest item{key(i),i+1000,i+1,static_cast<unsigned>(n%2)};
                while(!pipe.trySubmit(item))
                {
                    if(abort.load(std::memory_order_relaxed)||std::chrono::steady_clock::now()>=until)return;
                    std::this_thread::yield();
                }
                ++submitted;
            }
        });
        for(int n=0;n<count;++n)
        {
            ClipPreparedWorkRequest item;
            bool ok=false;
            while(!(ok=pipe.tryTake(item)))
            {
                if(std::chrono::steady_clock::now()>=until)break;
                std::this_thread::yield();
            }
            if(!ok){++failures;break;}
            ++received;
            const auto i=static_cast<std::uint64_t>(n);
            if(!(item.key==key(i))||item.deadline!=i+1000||item.estimatedCost!=i+1
                ||item.slot!=static_cast<unsigned>(n%2))++failures;
        }
        abort.store(true,std::memory_order_relaxed);producer.join();
        expectEquals(submitted.load(),count);expectEquals(received,count);expectEquals(failures,0);
        logMessage("[PLAYLIST-WORKER-QUEUE] submitted="+juce::String(submitted.load())
            +" received="+juce::String(received)+" failures="+juce::String(failures));

        beginTest("Background SignalSmith requests: admit, prepare, revalidate, publish or discard");
        using Core=ClipIndependentPitchCore;
        using CorePipe=ClipPreparedHandoffProof<Core>;
        constexpr int frames=64,jobs=8;
        for(double rate:{44100.0,48000.0})
            for(int mode=0;mode<4;++mode)
            {
                Queue work;
                CorePipe handoff;
                Core baseline;baseline.prepare(rate,512,2);
                for(unsigned i=0;i<2;++i)handoff.setupPayload(i).prepare(rate,512,2);
                const auto length=static_cast<std::size_t>(baseline.maxInputPreRollSamples()+5120);
                std::vector<float> left(length),right(length);
                for(std::size_t i=0;i<length;++i)
                {
                    left[i]=float(0.21*std::sin(double(i)*0.037));
                    right[i]=float(0.17*std::cos(double(i)*0.061));
                }
                const float* input[]{left.data(),right.data()};
                std::array<float,frames> ramp{},l0{},l1{},r0{},r1{};
                for(int i=0;i<frames;++i)ramp[static_cast<std::size_t>(i)]=3.0f+0.01f*i;
                ClipPitchProcessParams params;
                params.sampleRate=static_cast<int>(rate);params.channels=2;
                params.pitchSemitones=mode==1?0.0:3.0;
                params.stretchRatio=(mode==1||mode==2)?1.25:1.0;
                if(mode==3){params.pitchRampData=ramp.data();params.pitchRampLength=frames;}
                std::atomic<bool> stop{false};
                std::atomic<int> completed{0};
                // Counters are worker-owned until join. Logical time scenarios
                // deliberately do not claim real device deadline compliance.
                int admitted=0,published=0,rejected=0,discarded=0,workerErrors=0;
                int acquired=0,missing=0,pcm=0,errors=0;
                double maxDelta=0.0;
                int64_t maxPrepTicks=0;
                const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(15);
                std::thread worker([&]{
                    for(int n=0;n<jobs&&!stop.load(std::memory_order_relaxed);++n)
                    {
                        ClipPreparedWorkRequest item;
                        while(!work.tryTake(item))
                        {
                            if(stop.load(std::memory_order_relaxed)||std::chrono::steady_clock::now()>=deadline)return;
                            std::this_thread::yield();
                        }
                        auto current=key(static_cast<std::uint64_t>(n));
                        if(n==1)++current.sourceRevision;
                        const std::uint64_t now=n==2?100:n==3?85:50;
                        if(Queue::admit(item,current,now,10)!=Admission::Accepted)++rejected;
                        else
                        {
                            ++admitted;
                            auto* core=handoff.tryBegin(item.slot);
                            if(!core)++workerErrors;
                            else
                            {
                                const auto start=juce::Time::getHighResolutionTicks();
                                core->reset();
                                auto p=params;
                                p.startupPreRollSamples=core->requiredStartupPreRollSamples(p.stretchRatio);
                                const int lead=core->prepareStartupSeekForTests(input,2,p);
                                maxPrepTicks=std::max(maxPrepTicks,juce::Time::getHighResolutionTicks()-start);
                                if(lead<=0||lead!=p.startupPreRollSamples)
                                {++workerErrors;handoff.cancel(item.slot);}
                                else
                                {
                                    if(n==4)++current.parameterRevision;
                                    const std::uint64_t finish=n==5?100:80;
                                    if(Queue::canPublish(item,current,finish))
                                    {handoff.publish(item.slot,item.key);++published;}
                                    else{handoff.cancel(item.slot);++discarded;}
                                }
                            }
                        }
                        completed.store(n+1,std::memory_order_release);
                    }
                });
                float* oldOut[]{l0.data(),l1.data()};
                float* newOut[]{r0.data(),r1.data()};
                for(int n=0;n<jobs;++n)
                {
                    const auto k=key(static_cast<std::uint64_t>(n));
                    const auto slot=static_cast<unsigned>(n%2);
                    if(!work.trySubmit({k,100,20,slot})){++errors;break;}
                    // Fixture synchronization only; never a real-time wait.
                    while(completed.load(std::memory_order_acquire)<n+1
                        &&std::chrono::steady_clock::now()<deadline)std::this_thread::yield();
                    if(completed.load(std::memory_order_acquire)<n+1){++errors;break;}
                    Core* core=nullptr;
                    const auto result=handoff.tryAcquire(slot,k,core);
                    const bool expected=n==0||n==6||n==7;
                    if(result!=CorePipe::Result::Acquired)
                    {
                        ++missing;
                        if(expected||result!=CorePipe::Result::Unavailable)++errors;
                        continue;
                    }
                    ++acquired;
                    if(!expected||!core)++errors;
                    if(core)
                    {
                        baseline.reset();
                        auto p=params,q=params;
                        p.startupPreRollSamples=baseline.requiredStartupPreRollSamples(p.stretchRatio);
                        const int lead=core->activeInputLeadSamples();
                        const float* advanced[]{input[0]+lead,input[1]+lead};
                        baseline.processBlock(input,oldOut,2,frames,p);
                        core->processBlock(advanced,newOut,2,frames,q);
                        for(int ch=0;ch<2;++ch)
                            for(int i=0;i<frames;++i)
                            {
                                ++pcm;
                                const float x=oldOut[ch][i],y=newOut[ch][i];
                                if(!std::isfinite(x)||!std::isfinite(y)){++errors;continue;}
                                const double delta=std::abs(double(x)-double(y));
                                maxDelta=std::max(maxDelta,delta);
                                if(delta>1.0e-5)++errors;
                            }
                        if(baseline.latencySamples()!=core->latencySamples()
                            ||baseline.activeInputLeadSamples()!=core->activeInputLeadSamples()
                            ||baseline.getCurrentPitchFactor()!=core->getCurrentPitchFactor())++errors;
                    }
                    handoff.release(slot);
                }
                stop.store(true,std::memory_order_relaxed);worker.join();
                errors+=workerErrors;
                expectEquals(completed.load(),jobs);
                expectEquals(admitted,5);expectEquals(rejected,3);expectEquals(discarded,2);
                expectEquals(published,3);expectEquals(acquired,3);expectEquals(missing,5);
                expectEquals(pcm,3*frames*2);expectEquals(errors,0);
                const double hz=double(juce::Time::getHighResolutionTicksPerSecond());
                expect(hz>0.0);
                logMessage("[PLAYLIST-WORKER-DSP] rate="+juce::String(static_cast<int>(rate))
                    +" mode="+juce::String(mode)+" admitted="+juce::String(admitted)
                    +" rejected="+juce::String(rejected)+" discarded="+juce::String(discarded)
                    +" published="+juce::String(published)+" acquired="+juce::String(acquired)
                    +" missing="+juce::String(missing)+" compared="+juce::String(pcm)
                    +" prep_max_us="+juce::String(hz>0.0?maxPrepTicks*1.0e6/hz:0.0,3)
                    +" max_delta="+juce::String(maxDelta,9)+" failures="+juce::String(errors));
            }
    }
};
static PlaylistPreparedWorkerTests playlistPreparedWorkerTests;

class PlaylistAdaptiveScheduleTests final : public juce::UnitTest
{
public:
    PlaylistAdaptiveScheduleTests()
        : juce::UnitTest("playlist.pitch.startup.adaptive.schedule","APEX.Arrangement") {}
    void runTest() override
    {
        using namespace ArrangementEditor;
        using Scheduler=ClipPreparedScheduleProof<64,8>;
        using Submit=Scheduler::Submit;
        using Select=Scheduler::Select;
        const auto job=[](unsigned track,std::uint64_t generation,std::uint64_t deadline,
                          std::uint64_t cost,unsigned cls=0)
        {
            ClipPreparedScheduleJob j;
            j.track=track;j.costClass=cls;
            j.work={{generation,1,1,0},deadline,cost,track%2};
            return j;
        };
        beginTest("Cost observations, replacement, capacity and deterministic EDF");
        ClipPreparedCostProof<8> costs(20);
        expectEquals(static_cast<int>(costs.estimate(0)),20);
        expect(costs.observe(0,100));expectEquals(static_cast<int>(costs.estimate(0)),100);
        expect(costs.observe(0,20));expectEquals(static_cast<int>(costs.estimate(0)),90);
        expectEquals(static_cast<int>(costs.estimate(1)),20);
        expect(!costs.observe(8,1));expect(!costs.observe(0,0));
        expect(costs.observe(7,~std::uint64_t{0}));
        expect(costs.observe(7,1));expect(costs.estimate(7)>1);
        Scheduler s;
        expect(s.submit(job(0,1,500,20))==Submit::Inserted);
        expect(s.submit(job(0,1,100,20))==Submit::Stale);
        expect(s.submit(job(0,0,100,20))==Submit::Stale);
        expect(s.submit(job(0,2,200,20))==Submit::Replaced);
        expect(s.submit(job(1,1,200,20))==Submit::Inserted);
        expect(s.submit(job(2,1,100,20))==Submit::Inserted);
        ClipPreparedScheduleJob out;
        expect(s.select(0,10,100,costs,out)==Select::Ready && out.track==2);
        expect(s.select(0,10,89,costs,out)==Select::Deferred && s.size()==2);
        expect(s.select(0,10,90,costs,out)==Select::Ready && out.track==0 && out.work.key.generation==2);
        expect(s.select(0,10,90,costs,out)==Select::Ready && out.track==1);
        expect(s.select(0,10,90,costs,out)==Select::Empty);
        expect(s.submit(job(0,1,100,0))==Submit::Invalid);
        expect(s.submit(job(0,1,100,20,8))==Submit::Invalid);
        for(unsigned i=0;i<64;++i)expect(s.submit(job(i,1,1000,20))==Submit::Inserted);
        expect(s.submit(job(64,1,1000,20))==Submit::Full);
        expect(s.submit(job(63,2,1000,20))==Submit::Replaced);
        expectEquals(static_cast<int>(s.size()),64);

        beginTest("8, 32 and 64 tracks: fixed window budget and overload shedding");
        for(unsigned tracks:{8u,32u,64u})
        {
            Scheduler sched;
            ClipPreparedCostProof<8> estimate(20);
            for(unsigned i=tracks;i>0;--i)
            {
                const unsigned track=i-1,group=track%4;
                const std::uint64_t d=group==0?100:group==1?115:group==2?1000:2000;
                expect(sched.submit(job(track,1,d,20))==Submit::Inserted);
            }
            unsigned ready=0,expired=0,insufficient=0,deferred=0,windows=0,failures=0;
            std::uint64_t lastDeadline=0;
            unsigned lastTrack=0;
            for(std::uint64_t window=100;sched.size() && windows<64;window+=40)
            {
                ++windows;
                std::uint64_t budget=40,now=window;
                for(unsigned attempt=0;attempt<=tracks;++attempt)
                {
                    const auto result=sched.select(now,10,budget,estimate,out);
                    if(result==Select::Empty)break;
                    if(result==Select::Deferred){++deferred;break;}
                    if(result==Select::Expired){++expired;continue;}
                    if(result==Select::InsufficientSlack){++insufficient;continue;}
                    if(out.work.deadline<lastDeadline ||
                       (out.work.deadline==lastDeadline && out.track<=lastTrack))++failures;
                    if(out.work.estimatedCost>budget || now+out.work.estimatedCost+10>out.work.deadline)
                    {++failures;break;}
                    lastDeadline=out.work.deadline;lastTrack=out.track;
                    budget-=out.work.estimatedCost;now+=out.work.estimatedCost;++ready;
                }
                if(now-window>40)++failures;
            }
            expectEquals(static_cast<int>(ready),static_cast<int>(tracks/2));
            expectEquals(static_cast<int>(expired),static_cast<int>(tracks/4));
            expectEquals(static_cast<int>(insufficient),static_cast<int>(tracks/4));
            expectEquals(static_cast<int>(deferred),static_cast<int>(tracks/4-1));
            expectEquals(static_cast<int>(sched.size()),0);
            expectEquals(static_cast<int>(failures),0);
            logMessage("[PLAYLIST-ADAPTIVE-SCHEDULE] tracks="+juce::String(static_cast<int>(tracks))
                +" ready="+juce::String(static_cast<int>(ready))
                +" expired="+juce::String(static_cast<int>(expired))
                +" insufficient="+juce::String(static_cast<int>(insufficient))
                +" deferred="+juce::String(static_cast<int>(deferred))
                +" windows="+juce::String(static_cast<int>(windows))
                +" failures="+juce::String(static_cast<int>(failures)));
        }

        beginTest("Measured SignalSmith startup feeds independent adaptive cost classes");
        const auto hz=double(juce::Time::getHighResolutionTicksPerSecond());
        expect(hz>0.0);if(hz<=0.0)return;
        for(double rate:{44100.0,48000.0})
        {
            ClipPreparedCostProof<8> observed(1);
            std::array<ClipIndependentPitchCore,8> cores;
            for(auto& core:cores)core.prepare(rate,512,2);
            const auto length=static_cast<std::size_t>(cores[0].maxInputPreRollSamples()+5120);
            std::vector<float> left(length),right(length);
            for(std::size_t i=0;i<length;++i)
            {
                left[i]=float(0.21*std::sin(double(i)*0.037));
                right[i]=float(0.17*std::cos(double(i)*0.061));
            }
            const float* input[]{left.data(),right.data()};
            std::array<float,64> ramp{};
            for(int i=0;i<64;++i)ramp[static_cast<std::size_t>(i)]=3.0f+0.01f*i;
            for(unsigned mode=0;mode<4;++mode)
            {
                std::uint64_t maxTicks=0;
                int failures=0,prepared=0;
                for(unsigned track=mode;track<cores.size();track+=4)
                    for(int repeat=0;repeat<2;++repeat)
                    {
                        auto& core=cores[track];
                        ClipPitchProcessParams p;
                        p.sampleRate=static_cast<int>(rate);p.channels=2;
                        p.pitchSemitones=mode==1?0.0:3.0;
                        p.stretchRatio=(mode==1||mode==2)?1.25:1.0;
                        if(mode==3){p.pitchRampData=ramp.data();p.pitchRampLength=64;}
                        const auto start=juce::Time::getHighResolutionTicks();
                        core.reset();
                        p.startupPreRollSamples=core.requiredStartupPreRollSamples(p.stretchRatio);
                        const int lead=core.prepareStartupSeekForTests(input,2,p);
                        const auto elapsed=juce::Time::getHighResolutionTicks()-start;
                        if(lead<=0 || lead!=p.startupPreRollSamples || elapsed<=0){++failures;continue;}
                        const auto ticks=static_cast<std::uint64_t>(elapsed);
                        maxTicks=std::max(maxTicks,ticks);
                        const auto prior=observed.estimate(mode);
                        if(!observed.observe(mode,ticks) || observed.estimate(mode)<ticks ||
                           (ticks>=prior && observed.estimate(mode)!=ticks))++failures;
                        ++prepared;
                    }
                expectEquals(prepared,4);expectEquals(failures,0);
                logMessage("[PLAYLIST-ADAPTIVE-COST] rate="+juce::String(static_cast<int>(rate))
                    +" mode="+juce::String(static_cast<int>(mode))+" prepared="+juce::String(prepared)
                    +" max_us="+juce::String(maxTicks*1.0e6/hz,3)
                    +" estimate_us="+juce::String(observed.estimate(mode)*1.0e6/hz,3)
                    +" failures="+juce::String(failures));
            }
        }
    }
};
static PlaylistAdaptiveScheduleTests playlistAdaptiveScheduleTests;

class PlaylistLiveShadowAdmissionTests final : public juce::UnitTest
{
public:
    PlaylistLiveShadowAdmissionTests()
        : juce::UnitTest("playlist.pitch.startup.live.shadow.admission","APEX.Arrangement") {}
    void runTest() override
    {
        using namespace ArrangementEditor;
        using Shadow=ClipPreparedShadowAdmissionProof<64,8>;
        beginTest("Resource and budget limits are distinct in the shadow planner");
        ClipPreparedCostProof<8> costs(700);
        for(int scenario=0;scenario<3;++scenario)
        {
            Shadow::Schedule schedule;
            for(unsigned track=0;track<4;++track)
                expect(schedule.submit({{{1,1,1,0},3000,700,track%2},track,track})
                    ==Shadow::Schedule::Submit::Inserted);
            const auto report=Shadow::inspect(schedule,costs,0,200,
                scenario==1?1000u:2800u,scenario==0?0u:scenario==1?4u:2u);
            expectEquals(static_cast<int>(report.admitted),scenario==0?0:scenario==1?1:2);
            expectEquals(static_cast<int>(report.resourceBlocked),scenario==0?4:scenario==1?0:2);
            expectEquals(static_cast<int>(report.deferred),scenario==1?3:0);
            expect(report.estimatedWork==report.admitted*700u);
        }
        beginTest("Read-only shadow reservations around real graph loop boundaries");
        constexpr int callbacks=48,loopLength=1536,sourceFrames=65536;
        constexpr double rate=44100.0;
        const auto file=writeStereoWav(0.07f,0.09f,sourceFrames,"live_shadow",true);
        struct Cleanup { juce::File f; ~Cleanup(){f.getParentDirectory().deleteRecursively();} } cleanup{file};
        expect(file.existsAsFile());if(!file.existsAsFile())return;
        const double frequency=double(juce::Time::getHighResolutionTicksPerSecond());
        expect(frequency>0.0);if(frequency<=0.0)return;
        for(int tracks:{8,32,64})
            for(int frames:{64,256})
            {
                std::vector<float> reference(static_cast<std::size_t>(callbacks*frames*2));
                for(bool shadow:{false,true})
                {
                    EngineHarness h;
                    for(int k=0;k<tracks;++k)
                    {
                        auto* track=h.addTrack("Shadow "+juce::String(k));
                        auto* clip=h.clips.createAudioClip("Shadow PCM",file);
                        expect(track&&clip);if(!track||!clip)return;
                        const auto loaded=h.audioFiles.loadForClip(clip->getID(),file,true);
                        expect(loaded.success);if(!loaded.success)return;
                        clip->setTrackID(track->getID());clip->setPlaylistId("main");clip->setPlaylistAudible(true);
                        clip->setStartPosition(0);clip->setLength(sourceFrames);
                        clip->setSourceStartSample(0);clip->setSourceEndSample(sourceFrames);
                        if(k==0){clip->setTimePitchMode(DAW::TimePitchModeIds::PitchOnly);clip->setPitchTargetFromUI(3.0f);}
                        if(k==1){clip->setTimePitchMode(DAW::TimePitchModeIds::Stretch);clip->setTimeStretch(1.25f);}
                        if(k==2){clip->setTimePitchMode(DAW::TimePitchModeIds::Vocal);clip->setPitchTargetFromUI(-4.0f);clip->setPreserveFormants(true);}
                        if(k==3){clip->setTimePitchMode(DAW::TimePitchModeIds::Percussion);clip->setTimeStretch(1.2f);}
                    }
                    h.engine.setPlaylistResetReuseForTests(true);
                    h.transport.play();h.processBlocks(20);h.transport.setPosition(0);
                    h.transport.setLoopRange(0,loopLength);h.transport.setLooping(true);
                    juce::AudioBuffer<float> buffer(2,frames);
                    const juce::AudioSourceChannelInfo range(buffer);
                    MasterBusEngine master;master.prepare(rate,512);
                    master.getCeiling().setMode(MasterCeilingCore::Mode::Off);
                    master.getDither().setMode(MasterDitherCore::Mode::Off);
                    ClickStateModel clickState;
                    ClickEngineCore click;click.setSubsystems(&h.transport,&clickState);click.prepare(rate,512);
                    ControlRoomEngine room;room.prepare(rate,512);
                    const auto dispatch=[&]{return PlaylistSegmentedMonitorProof::process(h.engine,master,click,room,range,8);};
                    // Complete loop warmup for both routes.
                    for(int i=0;i<loopLength/frames;++i)expect(dispatch());
                    int predictions=0,admitted=0,resourceBlocked=0,wraps=0,valid=0,stale=0,unplanned=0;
                    int compared=0,failures=0,startups=0,wrapStartups=0;
                    bool pending=false;
                    std::uint64_t predictionVersion=0;
                    std::uint32_t predictionEpoch=0;
                    double maxDelta=0.0,shadowMaxUs=0.0;
                    float peak=0.f;
                    for(int i=0;i<callbacks;++i)
                    {
                        const auto pos=h.transport.getPosition();
                        // Explicit graph publication between first prediction and wrap,
                        // in both reference and shadow runs.
                        if(i==loopLength/frames-1)h.graph.publishSnapshotOnly();
                        const auto graph=h.graph.getSnapshotPublisher().get();
                        const auto epoch=h.transport.playlistTransportEpoch();
                        if(!graph){++failures;break;}
                        if(shadow && pos==0)
                        {
                            ++wraps;
                            if(!pending)++unplanned;
                            else if(predictionVersion!=graph->version||predictionEpoch!=epoch)++stale;
                            else ++valid;
                            pending=false;
                        }
                        if(shadow && pos==loopLength-2*frames)
                        {
                            const auto start=juce::Time::getHighResolutionTicks();
                            const auto preflight=h.engine.inspectPlaylistPreflight(range,8);
                            if(!preflight.planKnown||!preflight.planSupported||!preflight.scratchKnown||!preflight.scratchReady)++failures;
                            Shadow::Schedule schedule;
                            // Candidate list comes from the known fixture, not a
                            // production clip discovery or snapshot lifetime contract.
                            const auto slack=static_cast<std::uint64_t>(2*frames*1.0e6/rate);
                            for(unsigned k=0;k<4;++k)
                            {
                                ClipPreparedScheduleJob j;
                                j.track=k;j.costClass=k;
                                j.work={{epoch,graph->version,1,0},slack,700,k%2};
                                if(schedule.submit(j)!=Shadow::Schedule::Submit::Inserted)++failures;
                            }
                            // Simulated cost/slot budget. No actual DSP reservation.
                            const auto report=Shadow::inspect(schedule,costs,0,200,1600,2);
                            if(report.admitted!=2||report.resourceBlocked!=2||report.estimatedWork!=1400)++failures;
                            ++predictions;admitted+=static_cast<int>(report.admitted);
                            resourceBlocked+=static_cast<int>(report.resourceBlocked);
                            predictionVersion=graph->version;predictionEpoch=epoch;pending=true;
                            if(h.transport.getPosition()!=pos||h.transport.playlistTransportEpoch()!=epoch
                               ||h.graph.getSnapshotPublisher().get()!=graph)++failures;
                            shadowMaxUs=std::max(shadowMaxUs,(juce::Time::getHighResolutionTicks()-start)*1.0e6/frequency);
                        }
                        AudioEngine::PlaylistGraphProfileForTests profile;
                        if(shadow)h.engine.setPlaylistGraphProfileForTests(&profile);
                        const bool ok=dispatch();
                        if(shadow)
                        {
                            h.engine.setPlaylistGraphProfileForTests(nullptr);
                            startups+=profile.startupCalls;
                            if(pos==0)wrapStartups+=profile.startupCalls;
                        }
                        if(!ok||h.transport.getPosition()!=(pos+frames)%loopLength)++failures;
                        for(int ch=0;ch<2;++ch)
                            for(int j=0;j<frames;++j)
                            {
                                const auto v=buffer.getSample(ch,j);
                                const auto idx=static_cast<std::size_t>((i*2+ch)*frames+j);
                                if(!std::isfinite(v)){++failures;continue;}
                                peak=std::max(peak,std::abs(v));
                                if(shadow)
                                {
                                    ++compared;
                                    const double delta=std::abs(double(v)-double(reference[idx]));
                                    maxDelta=std::max(maxDelta,delta);
                                    if(delta>1.0e-5)++failures;
                                }
                                else reference[idx]=v;
                            }
                    }
                    h.engine.setPlaylistResetReuseForTests(false);h.transport.stop();
                    expectEquals(failures,0);expect(peak>1.0e-5f);
                    if(shadow)
                    {
                        expectEquals(compared,callbacks*frames*2);
                        expectEquals(wraps,callbacks*frames/loopLength);
                        expectEquals(predictions,wraps);
                        expectEquals(admitted,2*predictions);expectEquals(resourceBlocked,2*predictions);
                        expectEquals(unplanned,1);expect(stale>=1);
                        expectEquals(valid+stale+unplanned,wraps);
                        expect(wrapStartups<=startups);
                        logMessage("[PLAYLIST-LIVE-SHADOW] tracks="+juce::String(tracks)
                            +" block="+juce::String(frames)+" callbacks=48 compared="+juce::String(compared)
                            +" predictions="+juce::String(predictions)+" admitted="+juce::String(admitted)
                            +" resource_blocked="+juce::String(resourceBlocked)+" wraps="+juce::String(wraps)
                            +" valid="+juce::String(valid)+" stale="+juce::String(stale)
                            +" unplanned="+juce::String(unplanned)+" startups="+juce::String(startups)
                            +" wrap_startups="+juce::String(wrapStartups)+" shadow_max_us="+juce::String(shadowMaxUs,3)
                            +" max_delta="+juce::String(maxDelta,9)+" failures="+juce::String(failures));
                    }
                }
            }
    }
};
static PlaylistLiveShadowAdmissionTests playlistLiveShadowAdmissionTests;

class PlaylistNativeDiscoveryPoolTests final : public juce::UnitTest
{
public:
    PlaylistNativeDiscoveryPoolTests()
        : juce::UnitTest("playlist.pitch.startup.native.discovery.pool","APEX.Arrangement") {}
    void runTest() override
    {
        using namespace ArrangementEditor;
        beginTest("Bounded discovery record never writes beyond capacity");
        AudioEngine::PlaylistNativeDspDiscoveryForTests bounded;
        for(int i=0;i<80;++i)bounded.record(nullptr,i,64);
        expectEquals(static_cast<int>(bounded.count),64);
        expectEquals(static_cast<int>(bounded.overflow),16);
        expectEquals(bounded.entries.back().preRoll,63);

        beginTest("Actual independent clip route discovery over stable graph playback");
        constexpr int callbacks=48,frames=64,loopLength=1536,sourceFrames=65536;
        constexpr double rate=44100.0;
        const auto file=writeStereoWav(0.07f,0.09f,sourceFrames,"native_discovery",true);
        struct Cleanup { juce::File f; ~Cleanup(){f.getParentDirectory().deleteRecursively();} } cleanup{file};
        expect(file.existsAsFile());if(!file.existsAsFile())return;
        for(int tracks:{8,32,64})
        {
            EngineHarness h;
            std::array<const Clip*,4> expected{};
            for(int k=0;k<tracks;++k)
            {
                auto* track=h.addTrack("Native DSP "+juce::String(k));
                auto* clip=h.clips.createAudioClip("Native PCM",file);
                expect(track&&clip);if(!track||!clip)return;
                const auto loaded=h.audioFiles.loadForClip(clip->getID(),file,true);
                expect(loaded.success);if(!loaded.success)return;
                clip->setTrackID(track->getID());clip->setPlaylistId("main");clip->setPlaylistAudible(true);
                clip->setStartPosition(k==6?loopLength*4:0);clip->setLength(sourceFrames);
                clip->setSourceStartSample(0);clip->setSourceEndSample(sourceFrames);
                if(k<4)expected[static_cast<std::size_t>(k)]=clip;
                if(k==0||k==5||k==6){clip->setTimePitchMode(DAW::TimePitchModeIds::PitchOnly);clip->setPitchTargetFromUI(3.0f);}
                if(k==1){clip->setTimePitchMode(DAW::TimePitchModeIds::Stretch);clip->setTimeStretch(1.25f);}
                if(k==2){clip->setTimePitchMode(DAW::TimePitchModeIds::Vocal);clip->setPitchTargetFromUI(-4.0f);clip->setPreserveFormants(true);}
                if(k==3){clip->setTimePitchMode(DAW::TimePitchModeIds::Percussion);clip->setTimeStretch(1.2f);}
                if(k==4){clip->setTimePitchMode(DAW::TimePitchModeIds::Resample);clip->setPitchTargetFromUI(2.0f);}
                if(k==5)clip->setPlaylistAudible(false);
            }
            h.engine.setPlaylistResetReuseForTests(true);
            h.transport.play();h.processBlocks(20);h.transport.setPosition(0);
            h.transport.setLoopRange(0,loopLength);h.transport.setLooping(true);
            juce::AudioBuffer<float> buffer(2,frames);
            const juce::AudioSourceChannelInfo range(buffer);
            MasterBusEngine master;master.prepare(rate,512);
            master.getCeiling().setMode(MasterCeilingCore::Mode::Off);
            master.getDither().setMode(MasterDitherCore::Mode::Off);
            ClickStateModel clickState;
            ClickEngineCore click;click.setSubsystems(&h.transport,&clickState);click.prepare(rate,512);
            ControlRoomEngine room;room.prepare(rate,512);
            const auto dispatch=[&]{return PlaylistSegmentedMonitorProof::process(h.engine,master,click,room,range,8);};
            for(int i=0;i<loopLength/frames;++i)expect(dispatch());
            int calls=0,startups=0,overflow=0,failures=0,matched=0;
            int observedCalls=0,observedStarts=0,observedSamples=0;
            int scopeFailures=0,disabledCallbacks=0;
            std::array<int,4> seen{};
            for(int i=0;i<callbacks;++i)
            {
                const auto pos=h.transport.getPosition();
                AudioEngine::PlaylistNativeDspDiscoveryForTests discovery;
                AudioEngine::PlaylistGraphProfileForTests profile;
                profile.nativeDiscovery=&discovery;
                h.engine.setPlaylistGraphProfileForTests(&profile);
                AudioEngine::PlaylistNativeShadowCounters native;
                AudioEngine::PlaylistNativeShadowCounters untouched;
                bool ok=false;
                {
                    const AudioEngine::ScopedPlaylistNativeShadow outer(h.engine,&untouched);
                    {
                        const AudioEngine::ScopedPlaylistNativeShadow inner(h.engine,&native);
                        ok=dispatch();
                    }
                }
                h.engine.setPlaylistGraphProfileForTests(nullptr);
                if(untouched.independentCalls||untouched.startupCalls||untouched.startupSamples)++scopeFailures;
                if(native.independentCalls!=static_cast<uint32_t>(profile.independentCalls)
                    ||native.startupCalls!=static_cast<uint32_t>(profile.startupCalls)
                    ||native.startupSamples!=static_cast<uint32_t>(profile.startupSamples))++scopeFailures;
                observedCalls+=int(native.independentCalls);observedStarts+=int(native.startupCalls);
                observedSamples+=int(native.startupSamples);
                if(!ok||h.transport.getPosition()!=(pos+frames)%loopLength)++failures;
                calls+=profile.independentCalls;startups+=profile.startupCalls;
                overflow+=static_cast<int>(discovery.overflow);
                if(discovery.count!=static_cast<unsigned>(profile.independentCalls))++failures;
                int localStarts=0;
                for(unsigned j=0;j<discovery.count;++j)
                {
                    const auto& entry=discovery.entries[j];
                    const auto it=std::find(expected.begin(),expected.end(),entry.clip);
                    if(it==expected.end()||entry.frames!=frames||entry.preRoll<0)++failures;
                    else {++matched;++seen[static_cast<std::size_t>(it-expected.begin())];}
                    if(entry.preRoll>0)++localStarts;
                }
                if(localStarts!=profile.startupCalls)++failures;
                for(int ch=0;ch<2;++ch)
                    for(int j=0;j<frames;++j)
                        if(!std::isfinite(buffer.getSample(ch,j)))++failures;
            }
            // Scope exit must restore the null observer; a disabled callback
            // still executes native audio once and leaves prior sinks untouched.
            AudioEngine::PlaylistNativeShadowCounters disabled;
            {
                const AudioEngine::ScopedPlaylistNativeShadow outer(h.engine,&disabled);
                const AudioEngine::ScopedPlaylistNativeShadow inner(h.engine,nullptr);
                if(!dispatch())++scopeFailures;
                ++disabledCallbacks;
            }
            if(disabled.independentCalls||disabled.startupCalls||disabled.startupSamples)++scopeFailures;
            h.engine.setPlaylistResetReuseForTests(false);h.transport.stop();
            expectEquals(scopeFailures,0);expectEquals(observedCalls,calls);
            expectEquals(observedStarts,startups);expect(observedSamples>0);
            expectEquals(disabledCallbacks,1);
            logMessage("[PLAYLIST-PRODUCTION-SHADOW] tracks="+juce::String(tracks)
                +" callbacks=48 calls="+juce::String(observedCalls)+" startups="+juce::String(observedStarts)
                +" startup_samples="+juce::String(observedSamples)+" disabled_callbacks="+juce::String(disabledCallbacks)
                +" scope_failures="+juce::String(scopeFailures));
            expectEquals(overflow,0);expectEquals(failures,0);
            expectEquals(matched,calls);expect(startups>0);
            for(const int n:seen)expect(n>0);
            logMessage("[PLAYLIST-NATIVE-DISCOVERY] tracks="+juce::String(tracks)
                +" callbacks=48 calls="+juce::String(calls)+" matched="+juce::String(matched)
                +" startups="+juce::String(startups)+" overflow="+juce::String(overflow)
                +" failures="+juce::String(failures));
        }

        beginTest("Two real preallocated cores: saturation, release and reuse with PCM parity");
        using Core=ClipIndependentPitchCore;
        using Pool=ClipPreparedHandoffProof<Core>;
        const double hz=double(juce::Time::getHighResolutionTicksPerSecond());
        expect(hz>0.0);if(hz<=0.0)return;
        for(double sr:{44100.0,48000.0})
        {
            Pool pool;
            Core baseline;baseline.prepare(sr,512,2);
            const auto setupStart=juce::Time::getHighResolutionTicks();
            for(unsigned i=0;i<2;++i)pool.setupPayload(i).prepare(sr,512,2);
            const auto setupTicks=juce::Time::getHighResolutionTicks()-setupStart;
            const auto length=static_cast<std::size_t>(baseline.maxInputPreRollSamples()+5120);
            std::vector<float> left(length),right(length);
            for(std::size_t i=0;i<length;++i)
            {
                left[i]=float(0.21*std::sin(double(i)*0.037));
                right[i]=float(0.17*std::cos(double(i)*0.061));
            }
            const float* input[]{left.data(),right.data()};
            std::array<float,64> l0{},l1{},r0{},r1{};
            float* oldOut[]{l0.data(),l1.data()};float* newOut[]{r0.data(),r1.data()};
            int prepared=0,blocked=0,compared=0,failures=0;
            double maxDelta=0.0;
            for(unsigned round=0;round<8;++round)
            {
                for(unsigned slot=0;slot<2;++slot)
                {
                    auto* core=pool.tryBegin(slot);
                    expect(core!=nullptr);if(!core)return;
                    core->reset();
                    ClipPitchProcessParams p;
                    p.sampleRate=static_cast<int>(sr);p.channels=2;
                    p.pitchSemitones=slot==0?3.0:0.0;p.stretchRatio=slot==0?1.0:1.25;
                    p.startupPreRollSamples=core->requiredStartupPreRollSamples(p.stretchRatio);
                    if(core->prepareStartupSeekForTests(input,2,p)!=p.startupPreRollSamples||p.startupPreRollSamples<=0)++failures;
                    pool.publish(slot,{round,1,1,0});++prepared;
                }
                for(unsigned slot=0;slot<2;++slot)
                    if(pool.tryBegin(slot)==nullptr)++blocked;else{++failures;pool.cancel(slot);return;}
                for(unsigned slot=0;slot<2;++slot)
                {
                    Core* core=nullptr;
                    if(pool.tryAcquire(slot,{round,1,1,0},core)!=Pool::Result::Acquired||!core){++failures;continue;}
                    if(pool.tryBegin(slot)==nullptr)++blocked;else{++failures;return;}
                    baseline.reset();
                    ClipPitchProcessParams p;
                    p.sampleRate=static_cast<int>(sr);p.channels=2;
                    p.pitchSemitones=slot==0?3.0:0.0;p.stretchRatio=slot==0?1.0:1.25;
                    p.startupPreRollSamples=baseline.requiredStartupPreRollSamples(p.stretchRatio);
                    const auto lead=core->activeInputLeadSamples();
                    const float* advanced[]{input[0]+lead,input[1]+lead};
                    baseline.processBlock(input,oldOut,2,64,p);
                    auto q=p;q.startupPreRollSamples=0;
                    core->processBlock(advanced,newOut,2,64,q);
                    for(int ch=0;ch<2;++ch)
                        for(int j=0;j<64;++j)
                        {
                            ++compared;
                            const float x=oldOut[ch][j],y=newOut[ch][j];
                            if(!std::isfinite(x)||!std::isfinite(y)){++failures;continue;}
                            const auto delta=std::abs(double(x)-double(y));
                            maxDelta=std::max(maxDelta,delta);
                            if(delta>1.0e-5)++failures;
                        }
                    if(baseline.latencySamples()!=core->latencySamples()||
                       baseline.activeInputLeadSamples()!=core->activeInputLeadSamples()||
                       baseline.getCurrentPitchFactor()!=core->getCurrentPitchFactor())++failures;
                    pool.release(slot);
                }
            }
            expectEquals(prepared,16);expectEquals(blocked,32);expectEquals(compared,2048);expectEquals(failures,0);
            logMessage("[PLAYLIST-NATIVE-POOL] rate="+juce::String(static_cast<int>(sr))
                +" slots=2 prepared="+juce::String(prepared)+" blocked="+juce::String(blocked)
                +" compared="+juce::String(compared)+" inline_bytes="+juce::String(static_cast<juce::int64>(sizeof(Pool)))
                +" setup_us="+juce::String(setupTicks*1.0e6/hz,3)
                +" max_delta="+juce::String(maxDelta,9)+" failures="+juce::String(failures));
        }
    }
};
static PlaylistNativeDiscoveryPoolTests playlistNativeDiscoveryPoolTests;

class PlaylistImmutablePreRollTests final : public juce::UnitTest
{
public:
    PlaylistImmutablePreRollTests()
        : juce::UnitTest("playlist.pitch.startup.immutable.source","APEX.Arrangement") {}
    void runTest() override
    {
        using namespace ArrangementEditor;
        beginTest("Owned cache snapshots, native input plan, reverse and source padding");
        const auto file=writeStereoWav(0.07f,0.09f,65536,"immutable_preroll",true);
        struct Cleanup { juce::File f; ~Cleanup(){f.getParentDirectory().deleteRecursively();} } cleanup{file};
        expect(file.existsAsFile());if(!file.existsAsFile())return;
        AudioFileManager manager;
        const ClipID id="immutable_preroll";
        constexpr int start=97,end=4800;
        for(double rate:{44100.0,48000.0})
            for(int frames:{64,256})
                for(int reverse=0;reverse<2;++reverse)
                    for(int mode=0;mode<2;++mode)
                    {
                        const auto loaded=manager.loadForClip(id,file,true);
                        expect(loaded.success);if(!loaded.success)return;
                        auto source=manager.getCachedAudioSnapshot(id);
                        expect(source!=nullptr);if(!source)return;
                        ClipIndependentPitchCore baseline,prepared;
                        baseline.prepare(rate,512,2);prepared.prepare(rate,512,2);
                        const int capacity=baseline.maxInputPreRollSamples()+5120;
                        juce::AudioBuffer<float> native(2,capacity),workerInput(2,capacity),advanced(2,capacity);
                        std::array<float,256> ramp{},l0{},l1{},r0{},r1{};
                        for(int i=0;i<frames;++i)ramp[static_cast<std::size_t>(i)]=3.0f+0.01f*i;
                        ClipPitchProcessParams p;
                        p.sampleRate=static_cast<int>(rate);p.channels=2;
                        p.pitchSemitones=mode==0?3.0:0.0;
                        p.stretchRatio=mode==0?1.0:1.25;
                        if(mode==0){p.pitchRampData=ramp.data();p.pitchRampLength=frames;}
                        const int offset=mode==0?37:4150;
                        const int preRoll=baseline.requiredStartupPreRollSamples(p.stretchRatio);
                        const int needed=static_cast<int>(std::llround(frames/p.stretchRatio));
                        const int inputCount=needed+preRoll;
                        expect(preRoll>0&&inputCount<=capacity);if(preRoll<=0||inputCount>capacity)return;
                        const int64_t first=std::llround(offset/p.stretchRatio);
                        // Independent integer-position oracle, including zero padding.
                        int padded=0;
                        for(int ch=0;ch<2;++ch)
                            for(int j=0;j<inputCount;++j)
                            {
                                const int64_t index=reverse?end-1-first-j:start+first+j;
                                const bool valid=index>=start&&index<end;
                                if(!valid)++padded;
                                native.setSample(ch,j,valid?source->getBufferRef().getSample(ch,static_cast<int>(index)):0.f);
                            }
                        PlaylistImmutablePreRollProof snapshot;
                        expect(snapshot.capture(manager,id,start,end,offset,reverse!=0,frames,p));
                        if(!snapshot.source)return;
                        expect(snapshot.isCurrent(manager));
                        expect(snapshot.source==source);
                        // Move/copy is safe because params() reconstructs its ramp pointer.
                        auto captured=snapshot;
                        auto referenceParams=captured.params();
                        referenceParams.startupPreRollSamples=preRoll;
                        ramp.fill(-17.0f);
                        if(mode==0)expectEquals(captured.params().pitchRampData[0],3.0f);
                        source.reset();snapshot.source.reset();
                        manager.unloadClip(id);
                        expect(!captured.isCurrent(manager));
                        expect(!manager.getCachedAudioSnapshot(id));
                        bool workerOK=false;
                        SoundEngine::PitchTimeInputPlan plan,advancedPlan;
                        const auto immutable=captured;
                        int lead=0;
                        // Work is allowed for lifetime proof, but publication of this
                        // intentionally stale result must be rejected by the caller.
                        std::thread worker([&]{
                            auto params=immutable.params();
                            params.startupPreRollSamples=preRoll;
                            if(!immutable.read(preRoll,0,workerInput,plan))return;
                            lead=prepared.prepareStartupSeekForTests(workerInput.getArrayOfReadPointers(),2,params);
                            if(lead!=preRoll)return;
                            workerOK=immutable.read(0,lead,advanced,advancedPlan);
                        });
                        worker.join();
                        expect(workerOK);if(!workerOK)return;
                        expect(!immutable.isCurrent(manager));
                        expectEquals(plan.safeInputSamples,inputCount);
                        expectEquals(advancedPlan.safeInputSamples,needed);
                        expect(advancedPlan.inputClipOffset==first+preRoll);
                        int readCompared=0,pcmCompared=0,failures=0;
                        double maxDelta=0.0;
                        for(int ch=0;ch<2;++ch)
                        {
                            for(int j=0;j<inputCount;++j)
                            {
                                ++readCompared;
                                if(native.getSample(ch,j)!=workerInput.getSample(ch,j))++failures;
                            }
                            for(int j=0;j<needed;++j)
                            {
                                ++readCompared;
                                if(native.getSample(ch,j+lead)!=advanced.getSample(ch,j))++failures;
                            }
                        }
                        float* oldOut[]{l0.data(),l1.data()};float* newOut[]{r0.data(),r1.data()};
                        baseline.processBlock(native.getArrayOfReadPointers(),oldOut,2,frames,referenceParams);
                        auto preparedParams=immutable.params();
                        prepared.processBlock(advanced.getArrayOfReadPointers(),newOut,2,frames,preparedParams);
                        for(int ch=0;ch<2;++ch)
                            for(int j=0;j<frames;++j)
                            {
                                ++pcmCompared;
                                const float x=oldOut[ch][j],y=newOut[ch][j];
                                if(!std::isfinite(x)||!std::isfinite(y)){++failures;continue;}
                                const double delta=std::abs(double(x)-double(y));
                                maxDelta=std::max(maxDelta,delta);
                                if(delta>1.0e-5)++failures;
                            }
                        if(baseline.activeInputLeadSamples()!=prepared.activeInputLeadSamples()||
                           baseline.latencySamples()!=prepared.latencySamples()||
                           baseline.getCurrentPitchFactor()!=prepared.getCurrentPitchFactor())++failures;
                        juce::AudioBuffer<float> tiny(2,1);
                        SoundEngine::PitchTimeInputPlan ignored;
                        expect(!immutable.read(preRoll,0,tiny,ignored));
                        expect(!snapshot.capture(manager,id,start,end,offset,reverse!=0,frames,p));
                        expect(!snapshot.source);
                        expectEquals(readCompared,2*(inputCount+needed));
                        expectEquals(pcmCompared,2*frames);
                        expect(padded>0);expectEquals(failures,0);
                        logMessage("[PLAYLIST-IMMUTABLE-PREROLL] rate="+juce::String(static_cast<int>(rate))
                            +" block="+juce::String(frames)+" reverse="+juce::String(reverse)
                            +" mode="+juce::String(mode)+" pre_roll="+juce::String(preRoll)
                            +" read_compared="+juce::String(readCompared)+" pcm_compared="+juce::String(pcmCompared)
                            +" padded="+juce::String(padded)+" stale=1 max_delta="+juce::String(maxDelta,9)
                            +" failures="+juce::String(failures));
                    }
    }
};
static PlaylistImmutablePreRollTests playlistImmutablePreRollTests;
 
// Isolated native-core transfer proof: no production callback changes.
class PlaylistRecoveryNativeStateTests final : public juce::UnitTest
{
public:
    PlaylistRecoveryNativeStateTests()
        : juce::UnitTest("playlist.recovery.native.state","APEX.Arrangement") {}
    void runTest() override
    {
        using namespace ArrangementEditor;
        using namespace playlist_recovery_prototype;
        beginTest("Refuse busy worker, render fallback, then admit native core and compare continuation");
        int compared=0, failures=0;
        for(double rate:{44100.0,48000.0})
            for(int frames:{64,128,256})
                for(double pitch:{-3.0,3.0})
                {
                    using Clock=std::chrono::steady_clock;
                    const auto micros=[](Clock::duration d){return std::chrono::duration<double,std::micro>(d).count();};
                    double workerUs=0.0;
                    Admission gate;
                    const Identity id{1,static_cast<std::uint64_t>(frames),1,1,1,1};
                    auto live=std::make_unique<ClipIndependentPitchCore>();
                    auto standby=std::make_unique<ClipIndependentPitchCore>();
                    ClipIndependentPitchCore reference;
                    live->prepare(rate,512,2);
                    standby->prepare(rate,512,2);
                    reference.prepare(rate,512,2);
                    ClipPitchProcessParams p;
                    p.sampleRate=static_cast<int>(rate);p.channels=2;
                    p.pitchSemitones=pitch;p.stretchRatio=1.0;
                    const int pre=reference.requiredStartupPreRollSamples(p.stretchRatio);
                    expect(pre>0);if(pre<=0)return;
                    p.startupPreRollSamples=pre;
                    juce::AudioBuffer<float> input(2,pre+4096);
                    for(int ch=0;ch<2;++ch)
                        for(int i=0;i<input.getNumSamples();++i)
                            input.setSample(ch,i,static_cast<float>(0.2*std::sin(i*(ch?0.071:0.043))));
                    std::array<float,512> refL{},refR{},workerL{},workerR{};
                    float* refOut[]{refL.data(),refR.data()};
                    float* workerOut[]{workerL.data(),workerR.data()};
                    reference.processBlock(input.getArrayOfReadPointers(),refOut,2,frames,p);
                    std::atomic<bool> started{false}, allow{false};
                    std::thread worker([&] {
                        if(!gate.begin())return;
                        started.store(true,std::memory_order_release);
                        while(!allow.load(std::memory_order_acquire))std::this_thread::yield();
                        const auto workerStart=Clock::now();
                        standby->processBlock(input.getArrayOfReadPointers(),workerOut,2,frames,p);
                        workerUs=micros(Clock::now()-workerStart);
                        gate.publish(id);
                    });
                    struct JoinOnExit {
                        std::thread& thread; std::atomic<bool>& allow;
                        ~JoinOnExit(){allow.store(true,std::memory_order_release);if(thread.joinable())thread.join();}
                    } joinOnExit{worker,allow};
                    // Fixture-only coordination. The admission attempt itself is one CAS.
                    auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(5);
                    while(!started.load(std::memory_order_acquire)&&std::chrono::steady_clock::now()<deadline)
                        std::this_thread::yield();
                    expect(started.load(std::memory_order_acquire));
                    if(!started.load(std::memory_order_acquire))return;
                    expect(!gate.acquire(id));
                    std::array<float,512> fallbackL{},fallbackR{};
                    float* fallbackOut[]{fallbackL.data(),fallbackR.data()};
                    const auto fallbackStart=Clock::now();
                    live->processBlock(input.getArrayOfReadPointers(),fallbackOut,2,frames,p);
                    const double fallbackUs=micros(Clock::now()-fallbackStart);
                    for(int ch=0;ch<2;++ch)
                        for(int j=0;j<frames;++j)
                        {
                            ++compared;
                            const float x=refOut[ch][j],y=fallbackOut[ch][j];
                            if(!std::isfinite(x)||!std::isfinite(y)||x!=y)++failures;
                        }
                    allow.store(true,std::memory_order_release);
                    // Simulate later boundary arrival; polling is in the test harness only.
                    deadline=std::chrono::steady_clock::now()+std::chrono::seconds(5);
                    bool admitted=false;
                    do {
                        admitted=gate.acquire(id);
                        if(!admitted)std::this_thread::yield();
                    } while(!admitted&&std::chrono::steady_clock::now()<deadline);
                    expect(admitted);if(!admitted)return;
                    auto* prepared=standby.get();
                    auto* retired=live.get();
                    const auto swapStart=Clock::now();
                    live.swap(standby); // Preserve old core; no destruction at handoff.
                    const double swapUs=micros(Clock::now()-swapStart);
                    expect(live.get()==prepared && standby.get()==retired);
                    expect(!gate.acquire(id));expect(!gate.begin());
                    auto compare=[&] {
                        for(int ch=0;ch<2;++ch)
                            for(int j=0;j<frames;++j)
                            {
                                const float x=refOut[ch][j], y=workerOut[ch][j];
                                ++compared;
                                if(!std::isfinite(x)||!std::isfinite(y)||x!=y)++failures;
                            }
                    };
                    compare();
                    p.startupPreRollSamples=0;
                    double continuationMaxUs=0.0;
                    for(int block=1;block<=8;++block)
                    {
                        const float* next[]{input.getReadPointer(0)+pre+block*frames,
                                            input.getReadPointer(1)+pre+block*frames};
                        reference.processBlock(next,refOut,2,frames,p);
                        const auto continuationStart=Clock::now();
                        live->processBlock(next,workerOut,2,frames,p);
                        continuationMaxUs=std::max(continuationMaxUs,micros(Clock::now()-continuationStart));
                        compare();
                    }
                    expectEquals(live->activeInputLeadSamples(),reference.activeInputLeadSamples());
                    expectEquals(live->latencySamples(),reference.latencySamples());
                    logMessage("[PLAYLIST-RECOVERY-TIMING] rate="+juce::String(rate,0)
                        +" frames="+juce::String(frames)+" pitch="+juce::String(pitch,1)
                        +" fallback_us="+juce::String(fallbackUs,3)+" worker_us="+juce::String(workerUs,3)
                        +" swap_us="+juce::String(swapUs,3)+" continuation_max_us="+juce::String(continuationMaxUs,3)
                        +" budget_us="+juce::String(1000000.0*frames/rate,3));
                    gate.release();
                    expect(!gate.acquire(id));
                }
        expectEquals(compared,35840);
        expectEquals(failures,0);
        logMessage("[PLAYLIST-RECOVERY-NATIVE] compared="+juce::String(compared)
                   +" failures="+juce::String(failures));
    }
};
static PlaylistRecoveryNativeStateTests playlistRecoveryNativeStateTests;

class PlaylistRecoveryMultiDSPTests final : public juce::UnitTest
{
public:
    PlaylistRecoveryMultiDSPTests():juce::UnitTest("playlist.recovery.multi.dsp","APEX.Arrangement"){}
    void runTest() override
    {
        using namespace ArrangementEditor;
        using Clock=std::chrono::steady_clock;
        using Core=ClipIndependentPitchCore;
        // Coordinator-only dispatch/wait; worker threads survive all scenarios.
        struct PersistentPreparationPool {
            std::mutex mutex;
            std::condition_variable wake,done;
            std::vector<std::thread> threads;
            std::function<void(int)> task;
            unsigned generation=0;
            int remaining=0,limit=0;
            bool stopping=false;
            PersistentPreparationPool(){
                threads.reserve(8);
                try {
                    for(int w=0;w<8;++w)threads.emplace_back([this,w](){
                        unsigned seen=0;
                        std::unique_lock<std::mutex> lock(mutex);
                        for(;;){
                            wake.wait(lock,[&]{return stopping||generation!=seen;});
                            if(stopping)return;
                            seen=generation;
                            if(w>=limit)continue;
                            lock.unlock();
                            task(w);
                            lock.lock();
                            if(--remaining==0)done.notify_one();
                        }
                    });
                } catch (...) { shutdown(); throw; }
            }
            void shutdown(){
                {std::lock_guard<std::mutex> lock(mutex);stopping=true;}
                wake.notify_all();
                for(auto& t:threads)if(t.joinable())t.join();
            }
            ~PersistentPreparationPool(){shutdown();}
            void launch(int n,std::function<void(int)> work){
                std::unique_lock<std::mutex> lock(mutex);
                task=std::move(work);limit=n;remaining=n;++generation;
                wake.notify_all();
            }
            void wait(){
                std::unique_lock<std::mutex> lock(mutex);
                done.wait(lock,[&]{return remaining==0;});
                task={};
            }
            void dispatch(int n,std::function<void(int)> work){launch(n,std::move(work));wait();}
        };
        const auto poolStart=Clock::now();
        PersistentPreparationPool pool;
        const double poolCreationUs=std::chrono::duration<double,std::micro>(Clock::now()-poolStart).count();
        beginTest("Persistent pool generation isolation and exact worker admission");
        std::array<std::atomic<int>,8> visits{};
        int lifecycleJobs=0;
        for(int generation=0;generation<256;++generation){
            const int limit=generation%9;
            for(auto& v:visits)v.store(0,std::memory_order_relaxed);
            pool.dispatch(limit,[&](int w){visits[static_cast<std::size_t>(w)].fetch_add(1,std::memory_order_relaxed);});
            for(int w=0;w<8;++w){
                const int actual=visits[static_cast<std::size_t>(w)].load(std::memory_order_relaxed);
                expectEquals(actual,w<limit?1:0);
                lifecycleJobs+=actual;
            }
        }
        expectEquals(lifecycleJobs,1014);
        beginTest("Zero admission and cooperative stop before pool destruction");
        for(int cycle=0;cycle<16;++cycle){
            PersistentPreparationPool temporary;
            std::atomic<int> entered{0};
            std::atomic<bool> release{false};
            temporary.launch(8,[&](int){
                entered.fetch_add(1,std::memory_order_release);
                while(!release.load(std::memory_order_acquire))std::this_thread::yield();
            });
            const auto deadline=Clock::now()+std::chrono::seconds(5);
            while(entered.load(std::memory_order_acquire)!=8&&Clock::now()<deadline)
                std::this_thread::yield();
            const int observed=entered.load(std::memory_order_acquire);
            release.store(true,std::memory_order_release);
            temporary.wait();
            expectEquals(observed,8);
            expectEquals(entered.load(),8);
            temporary.dispatch(0,[&](int){entered.fetch_add(1);});
            expectEquals(entered.load(),8);
        }
        logMessage("[PLAYLIST-RECOVERY-POOL-LIFECYCLE] generations=256 jobs="+juce::String(lifecycleJobs));
        beginTest("Concurrent native DSP preparation versus sequential fallback and cached continuation");
        for(double rate:{44100.0,48000.0})
            for(int frames:{32,64,128,256})
                for(int count:{1,2,4,8})
                for(int workerCount:{1,2,4,8})
                {
                    ClipPitchProcessParams p;
                    p.sampleRate=static_cast<int>(rate);p.channels=2;
                    p.pitchSemitones=3.0;p.stretchRatio=1.0;
                    std::vector<std::unique_ptr<Core>> live,prepared;
                    for(int k=0;k<count;++k){
                        live.push_back(std::make_unique<Core>());
                        prepared.push_back(std::make_unique<Core>());
                        live.back()->prepare(rate,512,2);
                        prepared.back()->prepare(rate,512,2);
                    }
                    const int pre=live[0]->requiredStartupPreRollSamples(p.stretchRatio);
                    expect(pre>0);if(pre<=0)return;
                    p.startupPreRollSamples=pre;
                    juce::AudioBuffer<float> input(2,pre+65*frames+4096);
                    for(int ch=0;ch<2;++ch)
                        for(int j=0;j<input.getNumSamples();++j)
                            input.setSample(ch,j,static_cast<float>(0.2*std::sin(j*(ch?0.071:0.043))));
                    using Stereo=std::array<std::array<float,512>,2>;
                    std::vector<Stereo> a(count),b(count),cached(count);
                    auto process=[&](Core& core,Stereo& out,const float* const* in){
                        float* dst[]{out[0].data(),out[1].data()};
                        core.processBlock(in,dst,2,frames,p);
                    };
                    auto us=[](Clock::duration d){return std::chrono::duration<double,std::micro>(d).count();};
                    const int activeWorkers=std::min(count,workerCount);
                    const auto* const* sharedInput=input.getArrayOfReadPointers();
                    std::vector<double> workerTimes(static_cast<std::size_t>(activeWorkers),0.0);
                    auto t=Clock::now();
                    pool.dispatch(activeWorkers,[&](int w){
                        const auto started=Clock::now();
                        for(int k=w;k<count;k+=activeWorkers)
                            process(*prepared[k],cached[k],sharedInput);
                        workerTimes[static_cast<std::size_t>(w)]=us(Clock::now()-started);
                    });
                    const double preparation=us(Clock::now()-t);
                    double workerTotal=0.0;
                    for(double elapsed:workerTimes)workerTotal+=elapsed;
                    t=Clock::now();
                    for(int k=0;k<count;++k)process(*live[k],a[k],input.getArrayOfReadPointers());
                    const double fallback=us(Clock::now()-t);
                    t=Clock::now();
                    for(int k=0;k<count;++k)
                        for(int ch=0;ch<2;++ch)
                            std::copy_n(cached[k][ch].data(),frames,b[k][ch].data());
                    const double copy=us(Clock::now()-t);
                    int failures=0,compared=0;
                    auto compare=[&](){
                        for(int k=0;k<count;++k)for(int ch=0;ch<2;++ch)for(int j=0;j<frames;++j){
                            ++compared;
                            if(!std::isfinite(a[k][ch][j])||a[k][ch][j]!=b[k][ch][j])++failures;
                        }
                    };
                    compare();
                    p.startupPreRollSamples=0;
                    double continuation=0;
                    int deadlineMisses=0;
                    const double budgetUs=1000000.0*frames/rate;
                    std::array<double,64> samples{};
                    int sampleIndex=0;
                    for(int block=1;block<=64;++block){
                        const float* next[]{input.getReadPointer(0)+pre+block*frames,input.getReadPointer(1)+pre+block*frames};
                        for(int k=0;k<count;++k)process(*live[k],a[k],next);
                        t=Clock::now();
                        for(int k=0;k<count;++k)process(*prepared[k],b[k],next);
                        const double elapsed=us(Clock::now()-t);
                        samples[static_cast<std::size_t>(sampleIndex++)]=elapsed;
                        continuation=std::max(continuation,elapsed);
                        if(elapsed>budgetUs)++deadlineMisses;
                        compare();
                    }
                    expectEquals(failures,0);
                    expectEquals(compared,count*2*frames*65);
                    // Independent background cores; no shared mutable DSP state.
                    std::vector<std::unique_ptr<Core>> background;
                    std::vector<Stereo> backgroundOut(activeWorkers);
                    for(int w=0;w<activeWorkers;++w){
                        background.push_back(std::make_unique<Core>());
                        background.back()->prepare(rate,512,2);
                    }
                    auto backgroundParams=p;
                    backgroundParams.startupPreRollSamples=pre;
                    for(int w=0;w<activeWorkers;++w){
                        float* dst[]{backgroundOut[w][0].data(),backgroundOut[w][1].data()};
                        background[w]->processBlock(sharedInput,dst,2,frames,backgroundParams);
                    }
                    backgroundParams.startupPreRollSamples=0;
                    const float* bgInput[]{input.getReadPointer(0)+pre+frames,input.getReadPointer(1)+pre+frames};
                    std::atomic<bool> stop{false};
                    std::atomic<int> ready{0};
                    std::atomic<int> admissionLimit{activeWorkers};
                    int admissionChanges=0, quietBlocks=0;
                    std::vector<unsigned long long> jobs(activeWorkers,0);
                    pool.launch(activeWorkers,[&](int w){
                        float* dst[]{backgroundOut[w][0].data(),backgroundOut[w][1].data()};
                        ready.fetch_add(1,std::memory_order_release);
                        while(!stop.load(std::memory_order_acquire)){
                            if(w>=admissionLimit.load(std::memory_order_acquire)){
                                std::this_thread::sleep_for(std::chrono::milliseconds(1));
                                continue;
                            }
                            background[w]->processBlock(bgInput,dst,2,frames,backgroundParams);
                            ++jobs[w];
                        }
                    });
                    while(ready.load(std::memory_order_acquire)!=activeWorkers)std::this_thread::yield();
                    std::array<double,64> loadedSamples{};
                    int loadedMisses=0;
                    for(int block=0;block<64;++block){
                        const float* next[]{input.getReadPointer(0)+pre+block*frames,input.getReadPointer(1)+pre+block*frames};
                        for(int k=0;k<count;++k)process(*live[k],a[k],next);
                        const auto started=Clock::now();
                        for(int k=0;k<count;++k)process(*prepared[k],b[k],next);
                        const double elapsed=us(Clock::now()-started);
                        loadedSamples[static_cast<std::size_t>(block)]=elapsed;
                        if(elapsed>budgetUs)++loadedMisses;
                        const int limit=admissionLimit.load(std::memory_order_relaxed);
                        if(elapsed>budgetUs*0.8){
                            quietBlocks=0;
                            if(limit>0){admissionLimit.store(limit-1,std::memory_order_release);++admissionChanges;}
                        } else if(elapsed<budgetUs*0.5){
                            if(++quietBlocks>=8){
                                quietBlocks=0;
                                if(limit<activeWorkers){admissionLimit.store(limit+1,std::memory_order_release);++admissionChanges;}
                            }
                        } else quietBlocks=0;
                        compare();
                    }
                    stop.store(true,std::memory_order_release);
                    pool.wait();
                    unsigned long long completedJobs=0;
                    for(auto n:jobs)completedJobs+=n;
                    expectEquals(failures,0);
                    expectEquals(compared,count*2*frames*129);
                    std::sort(loadedSamples.begin(),loadedSamples.end());
                    logMessage("[PLAYLIST-RECOVERY-CONTENTION] rate="+juce::String(rate,0)
                        +" frames="+juce::String(frames)+" count="+juce::String(count)
                        +" workers="+juce::String(activeWorkers)
                        +" background_blocks="+juce::String(static_cast<juce::int64>(completedJobs))
                        +" loaded_p50_us="+juce::String(loadedSamples[31],3)
                        +" loaded_p95_us="+juce::String(loadedSamples[60],3)
                        +" loaded_p99_us="+juce::String(loadedSamples[63],3)
                        +" admission_limit="+juce::String(admissionLimit.load())
                        +" admission_changes="+juce::String(admissionChanges)
                        +" loaded_deadline_misses="+juce::String(loadedMisses)
                        +" budget_us="+juce::String(budgetUs,3)
                        +" compared="+juce::String(compared)+" failures="+juce::String(failures));

                    std::sort(samples.begin(),samples.end());
                    logMessage("[PLAYLIST-RECOVERY-MULTI] rate="+juce::String(rate,0)
                        +" frames="+juce::String(frames)+" count="+juce::String(count)
                        +" workers="+juce::String(activeWorkers)
                        +" requested_workers="+juce::String(workerCount)
                        +" pool_creation_us="+juce::String(poolCreationUs,3)
                        +" worker_total_us="+juce::String(workerTotal,3)
                        +" preparation_us="+juce::String(preparation,3)
                        +" fallback_us="+juce::String(fallback,3)+" cached_copy_us="+juce::String(copy,3)
                        +" continuation_max_us="+juce::String(continuation,3)
                        +" continuation_p50_us="+juce::String(samples[31],3)
                        +" continuation_p95_us="+juce::String(samples[60],3)
                        +" continuation_p99_us="+juce::String(samples[63],3)
                        +" deadline_misses="+juce::String(deadlineMisses)
                        +" continuation_samples="+juce::String(sampleIndex)
                        +" fallback_over_budget="+juce::String(fallback>budgetUs?1:0)
                        +" cached_copy_over_budget="+juce::String(copy>budgetUs?1:0)
                        +" budget_us="+juce::String(budgetUs,3)
                        +" compared="+juce::String(compared)+" failures="+juce::String(failures));
                }
    }
};
static PlaylistRecoveryMultiDSPTests playlistRecoveryMultiDSPTests;



// End-to-end isolated pipeline using the native cache/input plan, worker
// admission and fixed ownership pool. The test thread coordinates edits;
// no waits, cache locks or shared_ptr releases are added to audio callbacks.
class PlaylistNativePipelineTests final : public juce::UnitTest
{
public:
    PlaylistNativePipelineTests()
        : juce::UnitTest("playlist.pitch.startup.native.pipeline","APEX.Arrangement") {}
    void runTest() override
    {
        using namespace ArrangementEditor;
        using Core=ClipIndependentPitchCore;
        using Pool=ClipPreparedHandoffProof<Core>;
        using Queue=ClipPreparedWorkerProof<16>;
        using Schedule=ClipPreparedScheduleProof<64,8>;
        beginTest("Native cached PCM through EDF, queue, worker, handoff and fresh fallback");
        const auto original=writeStereoWav(0.07f,0.09f,65536,"pipeline_original",true);
        const auto replacement=writeStereoWav(0.16f,0.12f,65536,"pipeline_replacement",true);
        struct Cleanup { juce::File a,b; ~Cleanup(){a.getParentDirectory().deleteRecursively();b.getParentDirectory().deleteRecursively();} } cleanup{original,replacement};
        expect(original.existsAsFile()&&replacement.existsAsFile());
        if(!original.existsAsFile()||!replacement.existsAsFile())return;
        const auto frequency=juce::Time::getHighResolutionTicksPerSecond();
        expect(frequency>0);if(frequency<=0)return;
        const auto clock=[](){return static_cast<std::uint64_t>(juce::Time::getHighResolutionTicks());};
        for(double rate:{44100.0,48000.0})
            for(int frames:{64,256})
                for(int reverse=0;reverse<2;++reverse)
                {
                    AudioFileManager manager;
                    const ClipID id="native_pipeline";
                    Pool pool;
                    Core baseline,fallback;
                    baseline.prepare(rate,512,2);fallback.prepare(rate,512,2);
                    for(unsigned i=0;i<2;++i)pool.setupPayload(i).prepare(rate,512,2);
                    const int capacity=baseline.maxInputPreRollSamples()+5120;
                    juce::AudioBuffer<float> oldInput(2,capacity),newInput(2,capacity),workerInput(2,capacity);
                    std::array<float,256> ramp{},l0{},l1{},r0{},r1{};
                    for(int i=0;i<frames;++i)ramp[static_cast<std::size_t>(i)]=3.0f+0.01f*i;
                    ClipPitchProcessParams params;
                    params.sampleRate=static_cast<int>(rate);params.channels=2;
                    params.pitchSemitones=3.0;params.stretchRatio=1.25;
                    params.pitchRampData=ramp.data();params.pitchRampLength=frames;
                    ClipPreparedCostProof<8> costs(1);
                    int scheduled=0,prepared=0,published=0,hits=0,staleBefore=0,staleDuring=0,staleAcquire=0,missing=0,compared=0,failures=0;
                    double maxDelta=0.0;
                    std::uint64_t maxWorkerTicks=0,maxAcquireTicks=0;
                    for(int scenario=0;scenario<5;++scenario)
                    {
                        manager.unloadClip(id);
                        const auto load=manager.loadForClip(id,original,true);
                        expect(load.success);if(!load.success)return;
                        PlaylistImmutablePreRollProof snapshot;
                        expect(snapshot.capture(manager,id,97,12000,37,reverse!=0,frames,params));
                        if(!snapshot.source)return;
                        const auto slot=static_cast<unsigned>(scenario%2);
                        const ClipPreparedHandoffKey key{static_cast<std::uint64_t>(scenario+1),snapshot.sourceRevision,1,0};
                        const auto replaceSource=[&]{
                            manager.unloadClip(id);
                            return manager.loadForClip(id,replacement,true).success;
                        };
                        if(scenario==1&&!replaceSource()){++failures;break;}
                        Queue queue;
                        Schedule schedule;
                        // Wide real-clock deadline is a fixture watchdog, not
                        // the audio callback budget; do not claim RT timing.
                        const auto now=clock();
                        const auto deadline=now+static_cast<std::uint64_t>(frequency)*30;
                        if(scenario!=4)
                        {
                            ClipPreparedScheduleJob job{{key,deadline,1,slot},0,0},selected;
                            const auto budget=static_cast<std::uint64_t>(frequency)*10;
                            if(schedule.submit(job)!=Schedule::Submit::Inserted||
                               schedule.select(now,1,budget,costs,selected)!=Schedule::Select::Ready||
                               !queue.trySubmit(selected.work)){++failures;break;}
                            ++scheduled;
                            std::atomic<int> phase{0};
                            std::atomic<bool> abort{false};
                            std::thread worker([&]{
                                ClipPreparedWorkRequest item;
                                if(!queue.tryTake(item)){++failures;return;}
                                auto current=key;current.sourceRevision=manager.getChangeGeneration();
                                const auto admission=Queue::admit(item,current,clock(),1);
                                if(admission==Queue::Admission::Stale){++staleBefore;return;}
                                if(admission!=Queue::Admission::Accepted){++failures;return;}
                                auto* core=pool.tryBegin(item.slot);
                                if(!core){++failures;return;}
                                const auto started=clock();
                                core->reset();
                                auto p=snapshot.params();
                                p.startupPreRollSamples=core->requiredStartupPreRollSamples(p.stretchRatio);
                                SoundEngine::PitchTimeInputPlan plan;
                                if(!snapshot.read(p.startupPreRollSamples,0,workerInput,plan)||
                                   p.startupPreRollSamples<=0||
                                   core->prepareStartupSeekForTests(workerInput.getArrayOfReadPointers(),2,p)!=p.startupPreRollSamples)
                                {++failures;pool.cancel(item.slot);return;}
                                const auto elapsed=clock()-started;
                                maxWorkerTicks=std::max(maxWorkerTicks,elapsed);
                                costs.observe(0,std::max<std::uint64_t>(1,elapsed));
                                ++prepared;
                                if(scenario==2)
                                {
                                    phase.store(1,std::memory_order_release);
                                    while(phase.load(std::memory_order_acquire)!=2&&!abort.load(std::memory_order_relaxed)&&clock()<deadline)
                                        std::this_thread::yield();
                                    if(phase.load(std::memory_order_acquire)!=2||abort.load(std::memory_order_relaxed))
                                    {++failures;pool.cancel(item.slot);return;}
                                }
                                current.sourceRevision=manager.getChangeGeneration();
                                if(!Queue::canPublish(item,current,clock()))
                                {++staleDuring;pool.cancel(item.slot);return;}
                                pool.publish(item.slot,item.key);++published;
                            });
                            bool editOK=true;
                            if(scenario==2)
                            {
                                while(phase.load(std::memory_order_acquire)!=1&&clock()<deadline)
                                    std::this_thread::yield();
                                if(phase.load(std::memory_order_acquire)==1)editOK=replaceSource();
                                else editOK=false;
                                abort.store(!editOK,std::memory_order_relaxed);
                                phase.store(2,std::memory_order_release);
                            }
                            worker.join();
                            if(!editOK){++failures;break;}
                            if(scenario==3&&!replaceSource()){++failures;break;}
                        }
                        PlaylistImmutablePreRollProof currentSnapshot;
                        if(!currentSnapshot.capture(manager,id,97,12000,37,reverse!=0,frames,params))
                        {++failures;break;}
                        auto current=key;current.sourceRevision=currentSnapshot.sourceRevision;
                        if(scenario>=1&&scenario<=3)
                        {
                            if(snapshot.isCurrent(manager)||snapshot.source==currentSnapshot.source)++failures;
                        }
                        else if(!snapshot.isCurrent(manager))++failures;

                        Core* core=nullptr;
                        const auto acquireStart=clock();
                        const auto status=pool.tryAcquire(slot,current,core);
                        maxAcquireTicks=std::max(maxAcquireTicks,clock()-acquireStart);
                        if(status==Pool::Result::Acquired)
                        {++hits;if(scenario!=0||!core)++failures;}
                        else if(status==Pool::Result::Stale)
                        {++staleAcquire;if(scenario!=3)++failures;}
                        else {++missing;if(scenario==0||scenario==3)++failures;}
                        // Both routes render the CURRENT source, never the old
                        // snapshot on fallback. All reads are bounded.
                        baseline.reset();
                        auto p=currentSnapshot.params();
                        p.startupPreRollSamples=baseline.requiredStartupPreRollSamples(p.stretchRatio);
                        SoundEngine::PitchTimeInputPlan oldPlan,newPlan;
                        if(!currentSnapshot.read(p.startupPreRollSamples,0,oldInput,oldPlan))
                        {++failures;if(status==Pool::Result::Acquired)pool.release(slot);break;}
                        float* oldOut[]{l0.data(),l1.data()};float* newOut[]{r0.data(),r1.data()};
                        baseline.processBlock(oldInput.getArrayOfReadPointers(),oldOut,2,frames,p);
                        auto q=currentSnapshot.params();
                        if(status==Pool::Result::Acquired&&core)
                        {
                            if(!currentSnapshot.read(0,core->activeInputLeadSamples(),newInput,newPlan))
                            {++failures;pool.release(slot);break;}
                            core->processBlock(newInput.getArrayOfReadPointers(),newOut,2,frames,q);
                        }
                        else
                        {
                            fallback.reset();core=&fallback;
                            q.startupPreRollSamples=fallback.requiredStartupPreRollSamples(q.stretchRatio);
                            fallback.processBlock(oldInput.getArrayOfReadPointers(),newOut,2,frames,q);
                        }
                        for(int ch=0;ch<2;++ch)
                            for(int j=0;j<frames;++j)
                            {
                                ++compared;
                                const float x=oldOut[ch][j],y=newOut[ch][j];
                                if(!std::isfinite(x)||!std::isfinite(y)){++failures;continue;}
                                const double delta=std::abs(double(x)-double(y));
                                maxDelta=std::max(maxDelta,delta);
                                if(delta>1.0e-5)++failures;
                            }
                        if(baseline.latencySamples()!=core->latencySamples()||
                           baseline.activeInputLeadSamples()!=core->activeInputLeadSamples()||
                           baseline.getCurrentPitchFactor()!=core->getCurrentPitchFactor())++failures;
                        if(status==Pool::Result::Acquired)pool.release(slot);
                    }
                    expectEquals(scheduled,4);expectEquals(prepared,3);expectEquals(published,2);
                    expectEquals(hits,1);expectEquals(staleBefore,1);expectEquals(staleDuring,1);
                    expectEquals(staleAcquire,1);expectEquals(missing,3);
                    expectEquals(compared,5*frames*2);expectEquals(failures,0);
                    const auto us=[&](std::uint64_t ticks){return juce::String(double(ticks)*1.0e6/double(frequency),3);};
                    logMessage("[PLAYLIST-NATIVE-PIPELINE] rate="+juce::String(static_cast<int>(rate))
                        +" block="+juce::String(frames)+" reverse="+juce::String(reverse)
                        +" scheduled="+juce::String(scheduled)+" prepared="+juce::String(prepared)
                        +" published="+juce::String(published)+" hits="+juce::String(hits)
                        +" stale_before="+juce::String(staleBefore)+" stale_during="+juce::String(staleDuring)
                        +" stale_acquire="+juce::String(staleAcquire)+" missing="+juce::String(missing)
                        +" compared="+juce::String(compared)+" worker_max_us="+us(maxWorkerTicks)
                        +" acquire_max_us="+us(maxAcquireTicks)+" max_delta="+juce::String(maxDelta,9)
                        +" failures="+juce::String(failures));
                }
    }
};
static PlaylistNativePipelineTests playlistNativePipelineTests;

class PlaylistAtomicGroupHandoffTests final : public juce::UnitTest
{
public:
    PlaylistAtomicGroupHandoffTests()
        : juce::UnitTest("playlist.pitch.startup.native.atomic.group","APEX.Arrangement") {}
    void runTest() override
    {
        using namespace ArrangementEditor;
        using Core=ClipIndependentPitchCore;
        using Group=PlaylistAtomicGroupHandoffProof<Core,4>;
        beginTest("Owner-only group swap with real DSP and native immutable source");
        const auto file=writeStereoWav(0.07f,0.09f,65536,"atomic_group",true);
        struct Cleanup { juce::File f; ~Cleanup(){f.getParentDirectory().deleteRecursively();} } cleanup{file};
        expect(file.existsAsFile());if(!file.existsAsFile())return;
        constexpr double rate=44100.0;
        constexpr int blocks=4;
        AudioFileManager manager;
        std::array<ClipID,4> ids{};
        for(std::size_t k=0;k<ids.size();++k)
        {
            ids[k]="atomic_group_"+juce::String(int(k));
            const auto loaded=manager.loadForClip(ids[k],file,true);
            expect(loaded.success);if(!loaded.success)return;
        }
        for(int frames:{64,256})
            for(int mode=0;mode<2;++mode)
                for(int route=0;route<3;++route)
                {
                    Group group;
                    Group::Bank live{},oracle{};
                    Group::Keys keys{};
                    std::array<Core*,4> previous{},candidate{};
                    std::array<int,4> lead{};
                    std::array<ClipPitchProcessParams,4> parameters{};
                    int failures=0,prepared=0,published=0,swaps=0,compared=0;
                    double maxDelta=0.0;
                    for(std::size_t k=0;k<live.size();++k)
                    {
                        live[k]=std::make_unique<Core>();oracle[k]=std::make_unique<Core>();
                        group.setupCandidate(k)=std::make_unique<Core>();
                        auto& standby=group.workerCandidate(k);
                        for(auto* core:{live[k].get(),oracle[k].get(),&standby})core->prepare(rate,512,2);
                        previous[k]=live[k].get();candidate[k]=&standby;
                        auto& p=parameters[k];p.sampleRate=int(rate);p.channels=2;
                        p.pitchSemitones=(mode+int(k))%2==0?2.0+double(k):0.0;
                        p.stretchRatio=(mode+int(k))%2==0?1.0:1.15+0.05*double(k);
                        PlaylistImmutablePreRollProof snapshot;
                        if(!snapshot.capture(manager,ids[k],97,12000,0,false,frames,p))
                        {expect(false);return;}
                        keys[k]={1,k+1,snapshot.sourceRevision,1,1,0};
                        auto q=snapshot.params();q.startupPreRollSamples=standby.requiredStartupPreRollSamples(q.stretchRatio);
                        lead[k]=q.startupPreRollSamples;
                        juce::AudioBuffer<float> input(2,standby.maxInputPreRollSamples()+5120);
                        SoundEngine::PitchTimeInputPlan plan;
                        if(lead[k]<=0||!snapshot.read(lead[k],0,input,plan)||
                           standby.prepareStartupSeekForTests(input.getArrayOfReadPointers(),2,q)!=lead[k])
                        {expect(false);return;}
                        ++prepared;
                        // Last slot is deliberately stale or unpublished.
                        if(route==2&&k==3)continue;
                        auto key=keys[k];if(route==1&&k==3)++key.parameterRevision;
                        group.publish(k,key);++published;
                    }
                    const auto validate=[&](std::size_t k,const Core& core) noexcept {
                        return core.activeInputLeadSamples()==lead[k]&&
                            core.requiredStartupPreRollSamples(parameters[k].stretchRatio)==0;
                    };
                    const auto status=group.tryCommit(live,keys,validate);
                    const auto expected=route==0?Group::Result::Accepted:route==1?Group::Result::Invalid:Group::Result::Missing;
                    if(status!=expected)++failures;
                    for(std::size_t k=0;k<live.size();++k)
                    {
                        if(live[k].get()==candidate[k])++swaps;
                        if(live[k].get()!=(route==0?candidate[k]:previous[k]))++failures;
                    }
                    if(route==2){group.publish(3,keys[3]);++published;}
                    const auto replay=group.tryCommit(live,keys,validate);
                    if(replay!=Group::Result::Spent)++failures;
                    for(std::size_t k=0;k<live.size();++k)
                    {
                        if(live[k].get()!=(route==0?candidate[k]:previous[k]))++failures;
                        juce::AudioBuffer<float> a(2,live[k]->maxInputPreRollSamples()+5120);
                        juce::AudioBuffer<float> b(2,oracle[k]->maxInputPreRollSamples()+5120);
                        std::array<float,256> al{},ar{},bl{},br{};
                        float* ao[]{al.data(),ar.data()};float* bo[]{bl.data(),br.data()};
                        for(int block=0;block<blocks;++block)
                        {
                            PlaylistImmutablePreRollProof current;
                            if(!current.capture(manager,ids[k],97,12000,block*frames,false,frames,parameters[k]))
                            {expect(false);return;}
                            auto p=current.params(),q=current.params();
                            p.startupPreRollSamples=live[k]->requiredStartupPreRollSamples(p.stretchRatio);
                            q.startupPreRollSamples=oracle[k]->requiredStartupPreRollSamples(q.stretchRatio);
                            SoundEngine::PitchTimeInputPlan ap,bp;
                            if(!current.read(p.startupPreRollSamples,live[k]->activeInputLeadSamples(),a,ap)
                               ||!current.read(q.startupPreRollSamples,oracle[k]->activeInputLeadSamples(),b,bp))
                            {expect(false);return;}
                            live[k]->processBlock(a.getArrayOfReadPointers(),ao,2,frames,p);
                            oracle[k]->processBlock(b.getArrayOfReadPointers(),bo,2,frames,q);
                            for(int ch=0;ch<2;++ch)
                                for(int j=0;j<frames;++j)
                                {
                                    ++compared;
                                    const auto x=ao[ch][j],y=bo[ch][j];
                                    if(!std::isfinite(x)||!std::isfinite(y)){++failures;continue;}
                                    const auto delta=std::abs(double(x)-double(y));
                                    maxDelta=std::max(maxDelta,delta);
                                    if(delta>1.0e-5)++failures;
                                }
                            if(live[k]->activeInputLeadSamples()!=oracle[k]->activeInputLeadSamples()
                               ||live[k]->latencySamples()!=oracle[k]->latencySamples()
                               ||live[k]->getCurrentPitchFactor()!=oracle[k]->getCurrentPitchFactor())++failures;
                        }
                    }
                    expectEquals(prepared,4);expectEquals(published,4);
                    expectEquals(swaps,route==0?4:0);expectEquals(compared,32*frames);
                    expectEquals(failures,0);
                    logMessage("[PLAYLIST-ATOMIC-GROUP] block="+juce::String(frames)
                        +" mode="+juce::String(mode)+" route="+juce::String(route)
                        +" callbacks=4 prepared="+juce::String(prepared)+" published="+juce::String(published)
                        +" swaps="+juce::String(swaps)
                        +" accepted="+juce::String(int(status==Group::Result::Accepted))
                        +" stale="+juce::String(int(status==Group::Result::Invalid))
                        +" missing="+juce::String(int(status==Group::Result::Missing))
                        +" replay="+juce::String(int(replay==Group::Result::Spent))
                        +" compared="+juce::String(compared)+" max_delta="+juce::String(maxDelta,9)
                        +" failures="+juce::String(failures));
                }
    }
};
static PlaylistAtomicGroupHandoffTests playlistAtomicGroupHandoffTests;

class PlaylistReusableGroupTests final : public juce::UnitTest
{
public:
    PlaylistReusableGroupTests()
        : juce::UnitTest("playlist.pitch.startup.native.reusable.group","APEX.Arrangement") {}
    void runTest() override
    {
        using namespace ArrangementEditor;
        using Core=ClipIndependentPitchCore;
        using Group=PlaylistReusableGroupProof<Core,4>;
        beginTest("Recycled DSP candidates, cancelled running and queued work, fresh recovery");
        const auto file=writeStereoWav(0.07f,0.09f,65536,"reusable_group",true);
        struct Cleanup { juce::File f; ~Cleanup(){f.getParentDirectory().deleteRecursively();} } cleanup{file};
        expect(file.existsAsFile());if(!file.existsAsFile())return;
        AudioFileManager manager;
        std::array<ClipID,4> ids{};
        for(std::size_t k=0;k<ids.size();++k)
        {
            ids[k]="reuse_group_"+juce::String(int(k));
            const auto loaded=manager.loadForClip(ids[k],file,true);
            expect(loaded.success);if(!loaded.success)return;
        }
        for(int frames:{64,256})
            for(int mode=0;mode<2;++mode)
                for(int route=0;route<3;++route)
                {
                    Group group;
                    Group::Bank live{},oracle{};
                    std::array<ClipPitchProcessParams,4> parameters{};
                    std::array<juce::AudioBuffer<float>,4> input{};
                    std::array<int,4> leads{};
                    for(std::size_t k=0;k<4;++k)
                    {
                        live[k]=std::make_unique<Core>();oracle[k]=std::make_unique<Core>();
                        auto& standby=group.setupCandidate(k);standby=std::make_unique<Core>();
                        for(auto* core:{live[k].get(),oracle[k].get(),standby.get()})core->prepare(44100.0,512,2);
                        input[k].setSize(2,standby->maxInputPreRollSamples()+5120);
                    }
                    int failures=0,accepted=0,stale=0,missing=0,cancelled=0,blocked=0,old=0,replays=0,swaps=0,compared=0;
                    double maxDelta=0.0;
                    const auto check=[&](bool ok){if(!ok)++failures;};
                    for(std::uint64_t gen=1;gen<=3;++gen)
                    {
                        Group::Keys keys{};
                        std::array<Core*,4> previous{};
                        for(std::size_t k=0;k<4;++k)
                        {
                            previous[k]=live[k].get();
                            live[k]->reset();oracle[k]->reset();
                            auto& p=parameters[k];p.sampleRate=44100;p.channels=2;
                            p.pitchSemitones=(mode+int(k))%2==0?2.0+double(k)+double(gen):0.0;
                            p.stretchRatio=(mode+int(k))%2==0?1.0:1.15+0.05*double(k)+0.01*double(gen);
                            keys[k]={gen,k+1,manager.getChangeGeneration(),gen,gen,0};
                        }
                        if(!group.begin(gen)){expect(false);return;}
                        if(gen>1)
                        {
                            if(!group.tryBegin(0,gen-1))++old;else {expect(false);return;}
                        }
                        const auto prepare=[&](std::size_t k,Core& core) {
                            core.reset();
                            PlaylistImmutablePreRollProof snap;
                            if(!snap.capture(manager,ids[k],97,12000,0,false,frames,parameters[k]))return false;
                            auto p=snap.params();p.startupPreRollSamples=core.requiredStartupPreRollSamples(p.stretchRatio);
                            leads[k]=p.startupPreRollSamples;
                            SoundEngine::PitchTimeInputPlan plan;
                            return leads[k]>0&&snap.read(leads[k],0,input[k],plan)&&
                                core.prepareStartupSeekForTests(input[k].getArrayOfReadPointers(),2,p)==leads[k];
                        };
                        const bool forceMissing=gen==2&&route==2;
                        for(std::size_t k=0;k<(forceMissing?2u:4u);++k)
                        {
                            auto* core=group.tryBegin(k,gen);
                            if(!core){expect(false);return;}
                            const bool ok=prepare(k,*core);check(ok);
                            auto key=keys[k];if(gen==2&&route==1&&k==3)++key.parameterRevision;
                            group.finish(k,gen,key,ok);
                        }
                        const auto validate=[&](std::size_t k,const Core& core) noexcept {
                            return core.activeInputLeadSamples()==leads[k]&&
                                core.requiredStartupPreRollSamples(parameters[k].stretchRatio)==0;
                        };
                        Group::Result result=Group::Result::Spent;
                        if(forceMissing)
                        {
                            // Real worker owns slot 2; slot 3 remains queued.
                            // The fixture waits only before the simulated boundary.
                            std::atomic<bool> claimed{false},release{false};
                            bool workerOk=false;
                            std::thread worker([&]{
                                auto* core=group.tryBegin(2,gen);
                                claimed.store(true,std::memory_order_release);
                                if(!core)return;
                                while(!release.load(std::memory_order_acquire))std::this_thread::yield();
                                workerOk=prepare(2,*core);
                                group.finish(2,gen,keys[2],workerOk);
                            });
                            const auto limit=std::chrono::steady_clock::now()+std::chrono::seconds(5);
                            while(!claimed.load(std::memory_order_acquire)&&std::chrono::steady_clock::now()<limit)
                                std::this_thread::yield();
                            const bool sawClaim=claimed.load(std::memory_order_acquire);
                            result=group.tryCommit(live,keys,validate);
                            const bool blockedReuse=!group.begin(gen+1);
                            const bool rejectedQueued=group.tryBegin(3,gen)==nullptr;
                            release.store(true,std::memory_order_release);worker.join();
                            check(sawClaim&&workerOk&&rejectedQueued);
                            if(blockedReuse)++blocked;else ++failures;
                            check(group.drained());
                        }
                        else result=group.tryCommit(live,keys,validate);
                        const auto expected=forceMissing?Group::Result::Missing:
                            gen==2&&route==1?Group::Result::Invalid:Group::Result::Accepted;
                        check(result==expected);
                        if(result==Group::Result::Accepted)++accepted;
                        if(result==Group::Result::Invalid)++stale;
                        if(result==Group::Result::Missing)++missing;
                        for(std::size_t k=0;k<4;++k)
                        {
                            const bool moved=live[k].get()!=previous[k];
                            if(moved)++swaps;
                            check(moved==(expected==Group::Result::Accepted));
                        }
                        if(group.tryCommit(live,keys,validate)==Group::Result::Spent)++replays;else ++failures;
                        check(group.drained());
                        for(std::size_t k=0;k<4;++k)
                        {
                            juce::AudioBuffer<float> a(2,input[k].getNumSamples()),b(2,input[k].getNumSamples());
                            std::array<float,256> al{},ar{},bl{},br{};
                            float* ao[]{al.data(),ar.data()};float* bo[]{bl.data(),br.data()};
                            for(int block=0;block<4;++block)
                            {
                                PlaylistImmutablePreRollProof current;
                                if(!current.capture(manager,ids[k],97,12000,block*frames,false,frames,parameters[k]))
                                {expect(false);return;}
                                auto p=current.params(),q=current.params();
                                p.startupPreRollSamples=live[k]->requiredStartupPreRollSamples(p.stretchRatio);
                                q.startupPreRollSamples=oracle[k]->requiredStartupPreRollSamples(q.stretchRatio);
                                SoundEngine::PitchTimeInputPlan ap,bp;
                                if(!current.read(p.startupPreRollSamples,live[k]->activeInputLeadSamples(),a,ap)
                                    ||!current.read(q.startupPreRollSamples,oracle[k]->activeInputLeadSamples(),b,bp))
                                {expect(false);return;}
                                live[k]->processBlock(a.getArrayOfReadPointers(),ao,2,frames,p);
                                oracle[k]->processBlock(b.getArrayOfReadPointers(),bo,2,frames,q);
                                for(int ch=0;ch<2;++ch)for(int j=0;j<frames;++j)
                                {
                                    ++compared;
                                    const auto x=ao[ch][j],y=bo[ch][j];
                                    if(!std::isfinite(x)||!std::isfinite(y)){++failures;continue;}
                                    const auto delta=std::abs(double(x)-double(y));
                                    maxDelta=std::max(maxDelta,delta);check(delta<=1.0e-5);
                                }
                                check(live[k]->activeInputLeadSamples()==oracle[k]->activeInputLeadSamples());
                                check(live[k]->latencySamples()==oracle[k]->latencySamples());
                                check(live[k]->getCurrentPitchFactor()==oracle[k]->getCurrentPitchFactor());
                            }
                        }
                    }
                    if(group.begin(4)&&group.cancel())++cancelled;else ++failures;
                    check(group.drained());check(!group.cancel());check(!group.begin(4));
                    for(std::size_t k=0;k<4;++k)check(group.tryBegin(k,4)==nullptr);
                    expectEquals(accepted,route==0?3:2);expectEquals(stale,route==1?1:0);
                    expectEquals(missing,route==2?1:0);expectEquals(blocked,route==2?1:0);
                    expectEquals(cancelled,1);expectEquals(old,2);expectEquals(replays,3);
                    expectEquals(swaps,4*accepted);expectEquals(compared,96*frames);expectEquals(failures,0);
                    logMessage("[PLAYLIST-REUSABLE-GROUP] block="+juce::String(frames)
                        +" mode="+juce::String(mode)+" route="+juce::String(route)
                        +" callbacks=12 accepted="+juce::String(accepted)+" stale="+juce::String(stale)
                        +" missing="+juce::String(missing)+" cancelled="+juce::String(cancelled)
                        +" blocked="+juce::String(blocked)+" old="+juce::String(old)
                        +" replay="+juce::String(replays)+" swaps="+juce::String(swaps)
                        +" compared="+juce::String(compared)+" max_delta="+juce::String(maxDelta,9)
                        +" failures="+juce::String(failures));
                }
    }
};
static PlaylistReusableGroupTests playlistReusableGroupTests;

class PlaylistPreparedGraphDispatchTests final : public juce::UnitTest
{
public:
    PlaylistPreparedGraphDispatchTests()
        : juce::UnitTest("playlist.pitch.startup.graph.prepared.dispatch","APEX.Arrangement") {}
    void runTest() override
    {
        using namespace ArrangementEditor;
        beginTest("Native graph accepts exact prepared state and rejects changed ticket");
        constexpr int tracks=8,callbacks=48,loopLength=1536,sourceFrames=65536;
        constexpr double rate=44100.0;
        const auto file=writeStereoWav(0.07f,0.09f,sourceFrames,"prepared_graph",true);
        struct Cleanup { juce::File f; ~Cleanup(){f.getParentDirectory().deleteRecursively();} } cleanup{file};
        expect(file.existsAsFile());if(!file.existsAsFile())return;
        const double hz=double(juce::Time::getHighResolutionTicksPerSecond());
        expect(hz>0.0);if(hz<=0.0)return;
        for(int frames:{64,256})
            for(int mode=0;mode<2;++mode)
            {
                std::vector<float> reference(static_cast<std::size_t>(callbacks*frames*2));
                for(int route=0;route<3;++route)
                {
                    EngineHarness h;
                    AudioClip* active=nullptr;
                    for(int k=0;k<tracks;++k)
                    {
                        auto* track=h.addTrack("Prepared graph "+juce::String(k));
                        auto* clip=h.clips.createAudioClip("Prepared PCM",file);
                        expect(track&&clip);if(!track||!clip)return;
                        const auto loaded=h.audioFiles.loadForClip(clip->getID(),file,true);
                        expect(loaded.success);if(!loaded.success)return;
                        clip->setTrackID(track->getID());clip->setPlaylistId("main");clip->setPlaylistAudible(true);
                        clip->setStartPosition(0);clip->setLength(sourceFrames);
                        clip->setSourceStartSample(0);clip->setSourceEndSample(sourceFrames);
                        if(k==0)
                        {
                            active=clip;
                            if(mode==0){clip->setTimePitchMode(DAW::TimePitchModeIds::PitchOnly);clip->setPitchTargetFromUI(3.0f);}
                            else{clip->setTimePitchMode(DAW::TimePitchModeIds::Stretch);clip->setTimeStretch(1.25f);}
                        }
                    }
                    h.engine.setPlaylistResetReuseForTests(true);
                    h.transport.play();h.processBlocks(20);h.transport.setPosition(0);
                    h.transport.setLoopRange(0,loopLength);h.transport.setLooping(true);
                    juce::AudioBuffer<float> buffer(2,frames);
                    const juce::AudioSourceChannelInfo range(buffer);
                    MasterBusEngine master;master.prepare(rate,512);
                    master.getCeiling().setMode(MasterCeilingCore::Mode::Off);
                    master.getDither().setMode(MasterDitherCore::Mode::Off);
                    ClickStateModel clickState;
                    ClickEngineCore click;click.setSubsystems(&h.transport,&clickState);click.prepare(rate,512);
                    ControlRoomEngine room;room.prepare(rate,512);
                    const auto dispatch=[&]{return PlaylistSegmentedMonitorProof::process(h.engine,master,click,room,range,8);};
                    for(int i=0;i<loopLength/frames;++i)expect(dispatch());
                    AudioEngine::PlaylistPreparedGraphDispatchForTests ticket;
                    ticket.target=active;ticket.position=0;
                    if(route)
                    {
                        ticket.standby=std::make_unique<ClipIndependentPitchCore>();
                        ticket.standby->prepare(rate,512,2);
                        ticket.input.setSize(2,ticket.standby->maxInputPreRollSamples());
                        ticket.captureRequested=true;
                    }
                    int compared=0,failures=0,startups=0,followups=0;
                    double maxDelta=0.0,prepareUs=0.0,attemptUs=0.0;
                    float peak=0.f;
                    bool workerPrepared=false;
                    for(int i=0;i<callbacks;++i)
                    {
                        const auto pos=h.transport.getPosition();
                        AudioEngine::PlaylistGraphProfileForTests profile;
                        if(route)profile.preparedDispatch=&ticket;
                        const bool attempting=route&&ticket.armed&&pos==0;
                        h.engine.setPlaylistGraphProfileForTests(&profile);
                        const auto start=juce::Time::getHighResolutionTicks();
                        const bool ok=dispatch();
                        const double elapsed=(juce::Time::getHighResolutionTicks()-start)*1.0e6/hz;
                        h.engine.setPlaylistGraphProfileForTests(nullptr);
                        if(attempting)attemptUs=elapsed;
                        if(!ok||h.transport.getPosition()!=(pos+frames)%loopLength)++failures;
                        startups+=profile.startupCalls;
                        if(ticket.hits>0&&!attempting)++followups;
                        for(int ch=0;ch<2;++ch)
                            for(int j=0;j<frames;++j)
                            {
                                const auto v=buffer.getSample(ch,j);
                                const auto idx=static_cast<std::size_t>((i*2+ch)*frames+j);
                                if(!std::isfinite(v)){++failures;continue;}
                                peak=std::max(peak,std::abs(v));
                                if(route)
                                {
                                    ++compared;
                                    const auto delta=std::abs(double(v)-double(reference[idx]));
                                    maxDelta=std::max(maxDelta,delta);
                                    if(delta>1.0e-5)++failures;
                                }
                                else reference[idx]=v;
                            }
                        if(route&&ticket.captures==1&&!workerPrepared)
                        {
                            int lead=0;
                            std::thread worker([&]{
                                const auto started=juce::Time::getHighResolutionTicks();
                                auto p=ticket.capturedParams();
                                lead=ticket.standby->prepareStartupSeekForTests(ticket.input.getArrayOfReadPointers(),2,p);
                                prepareUs=(juce::Time::getHighResolutionTicks()-started)*1.0e6/hz;
                            });
                            worker.join();
                            if(lead!=ticket.preRoll||lead<=0){++failures;break;}
                            // Corrupt the captured revision after real preparation;
                            // the engine must keep the original DSP in this case.
                            if(route==2)++ticket.sourceRevision;
                            workerPrepared=true;ticket.armed=true;
                        }
                    }
                    h.engine.setPlaylistResetReuseForTests(false);h.transport.stop();
                    expectEquals(failures,0);expect(peak>1.0e-5f);
                    if(route)
                    {
                        expect(workerPrepared);expectEquals(ticket.captures,1);
                        expectEquals(ticket.hits,route==1?1:0);
                        expectEquals(ticket.rejected,route==2?1:0);
                        expect(!ticket.armed);expectEquals(compared,callbacks*frames*2);
                        if(route==1)expect(followups>0);
                    }
                    logMessage("[PLAYLIST-PREPARED-GRAPH] block="+juce::String(frames)
                        +" mode="+juce::String(mode)+" route="+juce::String(route)
                        +" callbacks=48 captures="+juce::String(ticket.captures)
                        +" hits="+juce::String(ticket.hits)+" rejected="+juce::String(ticket.rejected)
                        +" followups="+juce::String(followups)+" startups="+juce::String(startups)
                        +" compared="+juce::String(compared)+" prepare_us="+juce::String(prepareUs,3)
                        +" attempt_us="+juce::String(attemptUs,3)+" max_delta="+juce::String(maxDelta,9)
                        +" failures="+juce::String(failures));
                }
            }
    }
};
static PlaylistPreparedGraphDispatchTests playlistPreparedGraphDispatchTests;

class PlaylistMultiClipPoolTests final : public juce::UnitTest
{
public:
    PlaylistMultiClipPoolTests()
        : juce::UnitTest("playlist.pitch.startup.graph.multiclip.pool","APEX.Arrangement") {}
    void runTest() override
    {
        using namespace ArrangementEditor;
        beginTest("Four independent prepared cores, duplicate and capacity rejection, mixed stale fallback");
        constexpr int tracks=8,activeCount=5,callbacks=48,loopLength=1536,sourceFrames=65536;
        constexpr double rate=44100.0;
        using Pool=AudioEngine::PlaylistPreparedGraphPoolForTests;
        const auto file=writeStereoWav(0.04f,0.05f,sourceFrames,"multiclip_pool",true);
        struct Cleanup { juce::File f; ~Cleanup(){f.getParentDirectory().deleteRecursively();} } cleanup{file};
        expect(file.existsAsFile());if(!file.existsAsFile())return;
        for(int frames:{64,256})
            for(int mode=0;mode<2;++mode)
            {
                std::vector<float> reference(static_cast<std::size_t>(callbacks*frames*2));
                for(int route=0;route<3;++route)
                {
                    EngineHarness h;
                    std::array<AudioClip*,activeCount> active{};
                    for(int k=0;k<tracks;++k)
                    {
                        auto* track=h.addTrack("Multi-clip "+juce::String(k));
                        auto* clip=h.clips.createAudioClip("Multi-clip PCM",file);
                        expect(track&&clip);if(!track||!clip)return;
                        const auto loaded=h.audioFiles.loadForClip(clip->getID(),file,true);
                        expect(loaded.success);if(!loaded.success)return;
                        clip->setTrackID(track->getID());clip->setPlaylistId("main");clip->setPlaylistAudible(true);
                        clip->setStartPosition(0);clip->setLength(sourceFrames);
                        clip->setSourceStartSample(0);clip->setSourceEndSample(sourceFrames);
                        if(k<activeCount)
                        {
                            active[static_cast<std::size_t>(k)]=clip;
                            if((mode+k)%2==0)
                            {
                                clip->setTimePitchMode(DAW::TimePitchModeIds::PitchOnly);
                                clip->setPitchTargetFromUI(2.0f+float(k));
                            }
                            else
                            {
                                clip->setTimePitchMode(DAW::TimePitchModeIds::Stretch);
                                clip->setTimeStretch(1.15f+0.05f*float(k));
                            }
                        }
                    }
                    h.engine.setPlaylistResetReuseForTests(true);
                    h.transport.play();h.processBlocks(20);h.transport.setPosition(0);
                    h.transport.setLoopRange(0,loopLength);h.transport.setLooping(true);
                    juce::AudioBuffer<float> buffer(2,frames);
                    const juce::AudioSourceChannelInfo range(buffer);
                    MasterBusEngine master;master.prepare(rate,512);
                    master.getCeiling().setMode(MasterCeilingCore::Mode::Off);
                    master.getDither().setMode(MasterDitherCore::Mode::Off);
                    ClickStateModel clickState;
                    ClickEngineCore click;click.setSubsystems(&h.transport,&clickState);click.prepare(rate,512);
                    ControlRoomEngine room;room.prepare(rate,512);
                    const auto dispatch=[&]{return PlaylistSegmentedMonitorProof::process(h.engine,master,click,room,range,8);};
                    for(int i=0;i<loopLength/frames;++i)expect(dispatch());
                    Pool pool;
                    int duplicates=0,overflow=0;
                    if(route)
                    {
                        expect(pool.bind(nullptr,0)==nullptr);
                        for(std::size_t k=0;k<Pool::capacity;++k)
                        {
                            auto* t=pool.bind(active[k],0);
                            expect(t!=nullptr);if(!t)return;
                            expect(pool.find(active[k])==t);
                            if(pool.bind(active[k],0)==nullptr)++duplicates;
                            t->standby=std::make_unique<ClipIndependentPitchCore>();
                            t->standby->prepare(rate,512,2);
                            t->input.setSize(2,t->standby->maxInputPreRollSamples());
                            t->captureRequested=true;
                        }
                        if(pool.bind(active.back(),0)==nullptr)++overflow;
                        expect(pool.find(active.back())==nullptr);
                    }
                    int compared=0,failures=0,startups=0,prepared=0;
                    double maxDelta=0.0;
                    float peak=0.f;
                    for(int i=0;i<callbacks;++i)
                    {
                        const auto pos=h.transport.getPosition();
                        AudioEngine::PlaylistGraphProfileForTests profile;
                        if(route)profile.preparedPool=&pool;
                        h.engine.setPlaylistGraphProfileForTests(&profile);
                        const bool ok=dispatch();
                        h.engine.setPlaylistGraphProfileForTests(nullptr);
                        if(!ok||h.transport.getPosition()!=(pos+frames)%loopLength)++failures;
                        startups+=profile.startupCalls;
                        for(int ch=0;ch<2;++ch)
                            for(int j=0;j<frames;++j)
                            {
                                const auto v=buffer.getSample(ch,j);
                                const auto idx=static_cast<std::size_t>((i*2+ch)*frames+j);
                                if(!std::isfinite(v)){++failures;continue;}
                                peak=std::max(peak,std::abs(v));
                                if(route)
                                {
                                    ++compared;
                                    const auto delta=std::abs(double(v)-double(reference[idx]));
                                    maxDelta=std::max(maxDelta,delta);
                                    if(delta>1.0e-5)++failures;
                                }
                                else reference[idx]=v;
                            }
                        if(route&&i==0)
                        {
                            // Deterministic preparation outside graph dispatch.
                            // Concurrent scheduling belongs to V12.16.2.
                            for(std::size_t k=0;k<pool.used;++k)
                            {
                                auto& t=pool.tickets[k];
                                if(t.captures!=1){++failures;continue;}
                                auto p=t.capturedParams();
                                const auto lead=t.standby->prepareStartupSeekForTests(t.input.getArrayOfReadPointers(),2,p);
                                if(lead!=t.preRoll||lead<=0){++failures;continue;}
                                if(route==2&&k==1)++t.sourceRevision;
                                t.armed=true;++prepared;
                            }
                        }
                    }
                    h.engine.setPlaylistResetReuseForTests(false);h.transport.stop();
                    int captures=0,hits=0,rejected=0;
                    for(std::size_t k=0;k<pool.used;++k)
                    {
                        auto& t=pool.tickets[k];
                        captures+=t.captures;hits+=t.hits;rejected+=t.rejected;
                        expectEquals(t.captures,1);
                        expectEquals(t.hits,route==2&&k==1?0:1);
                        expectEquals(t.rejected,route==2&&k==1?1:0);
                        expect(!t.armed&&!t.captureRequested);
                    }
                    expectEquals(failures,0);expect(peak>1.0e-5f);
                    expectEquals(int(pool.used),route?4:0);
                    expectEquals(duplicates,route?4:0);expectEquals(overflow,route?1:0);
                    expectEquals(captures,route?4:0);expectEquals(prepared,route?4:0);
                    expectEquals(hits,route==1?4:route==2?3:0);
                    expectEquals(rejected,route==2?1:0);
                    expectEquals(compared,route?callbacks*frames*2:0);
                    expectEquals(startups,activeCount*callbacks*frames/loopLength-hits);
                    logMessage("[PLAYLIST-MULTICLIP-POOL] block="+juce::String(frames)
                        +" mode="+juce::String(mode)+" route="+juce::String(route)
                        +" callbacks=48 captures="+juce::String(captures)
                        +" prepared="+juce::String(prepared)+" hits="+juce::String(hits)
                        +" rejected="+juce::String(rejected)+" duplicates="+juce::String(duplicates)
                        +" overflow="+juce::String(overflow)+" startups="+juce::String(startups)
                        +" compared="+juce::String(compared)+" max_delta="+juce::String(maxDelta,9)
                        +" failures="+juce::String(failures));
                }
            }
    }
};
static PlaylistMultiClipPoolTests playlistMultiClipPoolTests;

class PlaylistAtomicGraphGroupTests final : public juce::UnitTest
{
public:
    PlaylistAtomicGraphGroupTests()
        : juce::UnitTest("playlist.pitch.startup.graph.multiclip.atomic","APEX.Arrangement") {}
    void runTest() override
    {
        using namespace ArrangementEditor;
        beginTest("Graph shadow validates all candidates before segment-end ownership commit");
        constexpr int tracks=8,activeCount=5,callbacks=48,loopLength=1536,sourceFrames=65536;
        constexpr double rate=44100.0;
        using Pool=AudioEngine::PlaylistPreparedGraphPoolForTests;
        const auto file=writeStereoWav(0.04f,0.05f,sourceFrames,"multiclip_atomic_graph",true);
        struct Cleanup { juce::File f; ~Cleanup(){f.getParentDirectory().deleteRecursively();} } cleanup{file};
        expect(file.existsAsFile());if(!file.existsAsFile())return;
        for(int frames:{64,256})
            for(int mode=0;mode<2;++mode)
            {
                std::vector<float> reference(static_cast<std::size_t>(callbacks*frames*2));
                for(int route=0;route<3;++route)
                {
                    EngineHarness h;
                    std::array<AudioClip*,activeCount> active{};
                    for(int k=0;k<tracks;++k)
                    {
                        auto* track=h.addTrack("Multi-clip "+juce::String(k));
                        auto* clip=h.clips.createAudioClip("Multi-clip PCM",file);
                        expect(track&&clip);if(!track||!clip)return;
                        const auto loaded=h.audioFiles.loadForClip(clip->getID(),file,true);
                        expect(loaded.success);if(!loaded.success)return;
                        clip->setTrackID(track->getID());clip->setPlaylistId("main");clip->setPlaylistAudible(true);
                        clip->setStartPosition(0);clip->setLength(sourceFrames);
                        clip->setSourceStartSample(0);clip->setSourceEndSample(sourceFrames);
                        if(k<activeCount)
                        {
                            active[static_cast<std::size_t>(k)]=clip;
                            if((mode+k)%2==0)
                            {
                                clip->setTimePitchMode(DAW::TimePitchModeIds::PitchOnly);
                                clip->setPitchTargetFromUI(2.0f+float(k));
                            }
                            else
                            {
                                clip->setTimePitchMode(DAW::TimePitchModeIds::Stretch);
                                clip->setTimeStretch(1.15f+0.05f*float(k));
                            }
                        }
                    }
                    h.engine.setPlaylistResetReuseForTests(true);
                    h.transport.play();h.processBlocks(20);h.transport.setPosition(0);
                    h.transport.setLoopRange(0,loopLength);h.transport.setLooping(true);
                    juce::AudioBuffer<float> buffer(2,frames);
                    const juce::AudioSourceChannelInfo range(buffer);
                    MasterBusEngine master;master.prepare(rate,512);
                    master.getCeiling().setMode(MasterCeilingCore::Mode::Off);
                    master.getDither().setMode(MasterDitherCore::Mode::Off);
                    ClickStateModel clickState;
                    ClickEngineCore click;click.setSubsystems(&h.transport,&clickState);click.prepare(rate,512);
                    ControlRoomEngine room;room.prepare(rate,512);
                    const auto dispatch=[&]{return PlaylistSegmentedMonitorProof::process(h.engine,master,click,room,range,8);};
                    for(int i=0;i<loopLength/frames;++i)expect(dispatch());
                    Pool pool;
                    AudioEngine::PlaylistAtomicGraphGroupForTests group;
                    std::array<ClipIndependentPitchCore*,Pool::capacity> candidates{};
                    int duplicates=0,overflow=0;
                    if(route)
                    {
                        expect(pool.bind(nullptr,0)==nullptr);
                        for(std::size_t k=0;k<Pool::capacity;++k)
                        {
                            auto* t=pool.bind(active[k],0);
                            expect(t!=nullptr);if(!t)return;
                            expect(pool.find(active[k])==t);
                            if(pool.bind(active[k],0)==nullptr)++duplicates;
                            t->standby=std::make_unique<ClipIndependentPitchCore>();
                            t->standby->prepare(rate,512,2);
                            candidates[k]=t->standby.get();
                            t->input.setSize(2,t->standby->maxInputPreRollSamples());
                            t->captureRequested=true;
                        }
                        if(pool.bind(active.back(),0)==nullptr)++overflow;
                        expect(pool.find(active.back())==nullptr);
                    }
                    int compared=0,failures=0,startups=0,prepared=0;
                    double maxDelta=0.0;
                    float peak=0.f;
                    for(int i=0;i<callbacks;++i)
                    {
                        const auto pos=h.transport.getPosition();
                        AudioEngine::PlaylistGraphProfileForTests profile;
                        if(route){profile.preparedPool=&pool;profile.atomicGroup=&group;}
                        if(route&&i==loopLength/frames)group.requested=true;
                        h.engine.setPlaylistGraphProfileForTests(&profile);
                        const bool ok=dispatch();
                        h.engine.setPlaylistGraphProfileForTests(nullptr);
                        if(!ok||h.transport.getPosition()!=(pos+frames)%loopLength)++failures;
                        startups+=profile.startupCalls;
                        for(int ch=0;ch<2;++ch)
                            for(int j=0;j<frames;++j)
                            {
                                const auto v=buffer.getSample(ch,j);
                                const auto idx=static_cast<std::size_t>((i*2+ch)*frames+j);
                                if(!std::isfinite(v)){++failures;continue;}
                                peak=std::max(peak,std::abs(v));
                                if(route)
                                {
                                    ++compared;
                                    const auto delta=std::abs(double(v)-double(reference[idx]));
                                    maxDelta=std::max(maxDelta,delta);
                                    if(delta>1.0e-5)++failures;
                                }
                                else reference[idx]=v;
                            }
                        if(route&&i==0)
                        {
                            // Positive and negative controls are prepared off the graph path.
                            for(std::size_t k=0;k<pool.used;++k)
                            {
                                auto& t=pool.tickets[k];
                                if(t.captures!=1){++failures;continue;}
                                auto p=t.capturedParams();
                                const auto lead=t.standby->prepareStartupSeekForTests(t.input.getArrayOfReadPointers(),2,p);
                                if(lead!=t.preRoll||lead<=0){++failures;continue;}
                                if(route==2&&mode==0&&k==Pool::capacity-1)++t.sourceRevision;
                                t.armed=!(route==2&&mode==1&&k==Pool::capacity-1);++prepared;
                            }
                        }
                    }
                    h.engine.setPlaylistResetReuseForTests(false);h.transport.stop();
                    int captures=0,hits=0,rejected=0;
                    for(std::size_t k=0;k<pool.used;++k)
                    {
                        auto& t=pool.tickets[k];
                        captures+=t.captures;hits+=t.hits;rejected+=t.rejected;
                        expectEquals(t.captures,1);
                        expectEquals(t.hits,route==1?1:0);
                        expectEquals(t.rejected,route==2?1:0);
                        expect((t.standby.get()!=candidates[k])==(route==1));
                        expect(!t.armed&&!t.captureRequested);
                    }
                    expectEquals(failures,0);expect(peak>1.0e-5f);
                    expectEquals(int(pool.used),route?4:0);
                    expectEquals(duplicates,route?4:0);expectEquals(overflow,route?1:0);
                    expectEquals(captures,route?4:0);expectEquals(prepared,route?4:0);
                    expectEquals(hits,route==1?4:0);
                    expectEquals(rejected,route==2?4:0);
                    expectEquals(group.attempts,route?1:0);
                    expectEquals(group.commits,route==1?1:0);
                    expectEquals(group.aborts,route==2?1:0);
                    expectEquals(group.shadowRenders,route==1?4:route==2?3:0);
                    expectEquals(group.validated,group.shadowRenders);
                    expect(!group.requested);
                    expectEquals(compared,route?callbacks*frames*2:0);
                    // All boundary PCM is native, even on accepted transactions.
                    expectEquals(startups,activeCount*callbacks*frames/loopLength);
                    logMessage("[PLAYLIST-ATOMIC-GRAPH] block="+juce::String(frames)
                        +" mode="+juce::String(mode)+" route="+juce::String(route)
                        +" callbacks=48 captures="+juce::String(captures)
                        +" prepared="+juce::String(prepared)+" hits="+juce::String(hits)
                        +" rejected="+juce::String(rejected)+" duplicates="+juce::String(duplicates)
                        +" overflow="+juce::String(overflow)+" startups="+juce::String(startups)
                        +" attempts="+juce::String(group.attempts)+" commits="+juce::String(group.commits)
                        +" aborts="+juce::String(group.aborts)+" shadow="+juce::String(group.shadowRenders)
                        +" validated="+juce::String(group.validated)
                        +" compared="+juce::String(compared)+" max_delta="+juce::String(maxDelta,9)
                        +" failures="+juce::String(failures));
                }
            }
    }
};
static PlaylistAtomicGraphGroupTests playlistAtomicGraphGroupTests;

class PlaylistCachedBoundaryGraphTests final : public juce::UnitTest
{
public:
    PlaylistCachedBoundaryGraphTests()
        : juce::UnitTest("playlist.pitch.startup.graph.multiclip.cached.boundary","APEX.Arrangement") {}
    void runTest() override
    {
        using namespace ArrangementEditor;
        beginTest("Cached boundary render: exact group commit, changed tail and corrupted output fallback");
        constexpr int tracks=8,activeCount=5,callbacks=48,loopLength=1536,sourceFrames=65536;
        constexpr double rate=44100.0;
        using Pool=AudioEngine::PlaylistPreparedGraphPoolForTests;
        const auto file=writeStereoWav(0.04f,0.05f,sourceFrames,"multiclip_cached_boundary",true);
        struct Cleanup { juce::File f; ~Cleanup(){f.getParentDirectory().deleteRecursively();} } cleanup{file};
        expect(file.existsAsFile());if(!file.existsAsFile())return;
        for(int frames:{64,256})
            for(int mode=0;mode<2;++mode)
            {
                std::vector<float> reference(static_cast<std::size_t>(callbacks*frames*2));
                for(int route=0;route<3;++route)
                {
                    EngineHarness h;
                    std::array<AudioClip*,activeCount> active{};
                    for(int k=0;k<tracks;++k)
                    {
                        auto* track=h.addTrack("Multi-clip "+juce::String(k));
                        auto* clip=h.clips.createAudioClip("Multi-clip PCM",file);
                        expect(track&&clip);if(!track||!clip)return;
                        const auto loaded=h.audioFiles.loadForClip(clip->getID(),file,true);
                        expect(loaded.success);if(!loaded.success)return;
                        clip->setTrackID(track->getID());clip->setPlaylistId("main");clip->setPlaylistAudible(true);
                        clip->setStartPosition(0);clip->setLength(sourceFrames);
                        clip->setSourceStartSample(0);clip->setSourceEndSample(sourceFrames);
                        if(k<activeCount)
                        {
                            active[static_cast<std::size_t>(k)]=clip;
                            if((mode+k)%2==0)
                            {
                                clip->setTimePitchMode(DAW::TimePitchModeIds::PitchOnly);
                                clip->setPitchTargetFromUI(2.0f+float(k));
                            }
                            else
                            {
                                clip->setTimePitchMode(DAW::TimePitchModeIds::Stretch);
                                clip->setTimeStretch(1.15f+0.05f*float(k));
                            }
                        }
                    }
                    h.engine.setPlaylistResetReuseForTests(true);
                    h.transport.play();h.processBlocks(20);h.transport.setPosition(0);
                    h.transport.setLoopRange(0,loopLength);h.transport.setLooping(true);
                    juce::AudioBuffer<float> buffer(2,frames);
                    const juce::AudioSourceChannelInfo range(buffer);
                    MasterBusEngine master;master.prepare(rate,512);
                    master.getCeiling().setMode(MasterCeilingCore::Mode::Off);
                    master.getDither().setMode(MasterDitherCore::Mode::Off);
                    ClickStateModel clickState;
                    ClickEngineCore click;click.setSubsystems(&h.transport,&clickState);click.prepare(rate,512);
                    ControlRoomEngine room;room.prepare(rate,512);
                    const auto dispatch=[&]{return PlaylistSegmentedMonitorProof::process(h.engine,master,click,room,range,8);};
                    for(int i=0;i<loopLength/frames;++i)expect(dispatch());
                    Pool pool;
                    AudioEngine::PlaylistAtomicGraphGroupForTests group;
                    group.useCachedBoundary=true;
                    std::array<ClipIndependentPitchCore*,Pool::capacity> candidates{};
                    int duplicates=0,overflow=0;
                    if(route)
                    {
                        expect(pool.bind(nullptr,0)==nullptr);
                        for(std::size_t k=0;k<Pool::capacity;++k)
                        {
                            auto* t=pool.bind(active[k],0);
                            expect(t!=nullptr);if(!t)return;
                            expect(pool.find(active[k])==t);
                            if(pool.bind(active[k],0)==nullptr)++duplicates;
                            t->standby=std::make_unique<ClipIndependentPitchCore>();
                            t->standby->prepare(rate,512,2);
                            candidates[k]=t->standby.get();
                            t->input.setSize(2,t->standby->maxInputPreRollSamples()+5120);
                            t->cacheBoundary=true;
                            t->captureRequested=true;
                        }
                        if(pool.bind(active.back(),0)==nullptr)++overflow;
                        expect(pool.find(active.back())==nullptr);
                    }
                    int compared=0,failures=0,startups=0,prepared=0;
                    double maxDelta=0.0,boundaryUs=0.0,prepareMaxUs=0.0;
                    using Clock=std::chrono::steady_clock;
                    float peak=0.f;
                    for(int i=0;i<callbacks;++i)
                    {
                        const auto pos=h.transport.getPosition();
                        AudioEngine::PlaylistGraphProfileForTests profile;
                        if(route){profile.preparedPool=&pool;profile.atomicGroup=&group;}
                        if(route&&i==loopLength/frames)group.requested=true;
                        h.engine.setPlaylistGraphProfileForTests(&profile);
                        const auto started=Clock::now();
                        const bool ok=dispatch();
                        if(i==loopLength/frames)boundaryUs=std::chrono::duration<double,std::micro>(Clock::now()-started).count();
                        h.engine.setPlaylistGraphProfileForTests(nullptr);
                        if(!ok||h.transport.getPosition()!=(pos+frames)%loopLength)++failures;
                        startups+=profile.startupCalls;
                        for(int ch=0;ch<2;++ch)
                            for(int j=0;j<frames;++j)
                            {
                                const auto v=buffer.getSample(ch,j);
                                const auto idx=static_cast<std::size_t>((i*2+ch)*frames+j);
                                if(!std::isfinite(v)){++failures;continue;}
                                peak=std::max(peak,std::abs(v));
                                if(route)
                                {
                                    ++compared;
                                    const auto delta=std::abs(double(v)-double(reference[idx]));
                                    maxDelta=std::max(maxDelta,delta);
                                    if(delta>1.0e-5)++failures;
                                }
                                else reference[idx]=v;
                            }
                        if(route&&i==0)
                        {
                            // Positive and negative controls are prepared off the graph path.
                            for(std::size_t k=0;k<pool.used;++k)
                            {
                                auto& t=pool.tickets[k];
                                if(t.captures!=1){++failures;continue;}
                                const auto started=Clock::now();
                                const bool preparedOK=t.prepareCachedBoundaryForTests();
                                prepareMaxUs=std::max(prepareMaxUs,std::chrono::duration<double,std::micro>(Clock::now()-started).count());
                                if(!preparedOK){++failures;continue;}
                                // Tamper with the last candidate AFTER preparation.
                                // Changed post-preroll input must fail before comparison;
                                // changed output must fail the exact native PCM oracle.
                                if(route==2&&k==Pool::capacity-1)
                                {
                                    if(mode==0)t.input.setSample(0,t.preRoll,t.input.getSample(0,t.preRoll)+1.0f);
                                    else t.cachedLeft[0]+=1.0f;
                                }
                                t.armed=true;++prepared;
                            }
                        }
                    }
                    h.engine.setPlaylistResetReuseForTests(false);h.transport.stop();
                    int captures=0,hits=0,rejected=0;
                    for(std::size_t k=0;k<pool.used;++k)
                    {
                        auto& t=pool.tickets[k];
                        captures+=t.captures;hits+=t.hits;rejected+=t.rejected;
                        expectEquals(t.captures,1);
                        expectEquals(t.hits,route==1?1:0);
                        expectEquals(t.rejected,route==2?1:0);
                        expect((t.standby.get()!=candidates[k])==(route==1));
                        expect(!t.armed&&!t.captureRequested);
                    }
                    expectEquals(failures,0);expect(peak>1.0e-5f);
                    expectEquals(int(pool.used),route?4:0);
                    expectEquals(duplicates,route?4:0);expectEquals(overflow,route?1:0);
                    expectEquals(captures,route?4:0);expectEquals(prepared,route?4:0);
                    expectEquals(hits,route==1?4:0);
                    expectEquals(rejected,route==2?4:0);
                    expectEquals(group.attempts,route?1:0);
                    expectEquals(group.commits,route==1?1:0);
                    expectEquals(group.aborts,route==2?1:0);
                    expectEquals(group.shadowRenders,0);
                    expectEquals(group.cachedChecks,route==1?4:route==2?(mode==0?3:4):0);
                    expectEquals(group.validated,route==1?4:route==2?3:0);
                    expect(boundaryUs>0.0);
                    expect(!group.requested);
                    expectEquals(compared,route?callbacks*frames*2:0);
                    // All boundary PCM is native, even on accepted transactions.
                    expectEquals(startups,activeCount*callbacks*frames/loopLength);
                    logMessage("[PLAYLIST-CACHED-BOUNDARY] block="+juce::String(frames)
                        +" mode="+juce::String(mode)+" route="+juce::String(route)
                        +" callbacks=48 captures="+juce::String(captures)
                        +" prepared="+juce::String(prepared)+" hits="+juce::String(hits)
                        +" rejected="+juce::String(rejected)+" duplicates="+juce::String(duplicates)
                        +" overflow="+juce::String(overflow)+" startups="+juce::String(startups)
                        +" attempts="+juce::String(group.attempts)+" commits="+juce::String(group.commits)
                        +" aborts="+juce::String(group.aborts)+" shadow="+juce::String(group.shadowRenders)
                        +" validated="+juce::String(group.validated)+" cached="+juce::String(group.cachedChecks)
                        +" boundary_us="+juce::String(boundaryUs,3)+" prepare_max_us="+juce::String(prepareMaxUs,3)
                        +" compared="+juce::String(compared)+" max_delta="+juce::String(maxDelta,9)
                        +" failures="+juce::String(failures));
                }
            }
    }
};
static PlaylistCachedBoundaryGraphTests playlistCachedBoundaryGraphTests;

class PlaylistDirectCachedPCMTests final : public juce::UnitTest
{
public:
    PlaylistDirectCachedPCMTests()
        : juce::UnitTest("playlist.pitch.startup.graph.multiclip.cached.direct","APEX.Arrangement") {}
    void runTest() override
    {
        using namespace ArrangementEditor;
        beginTest("Direct cached PCM: native parity, partial fallback, changed tail and corrupted output");
        constexpr int tracks=8,activeCount=5,callbacks=48,loopLength=1536,sourceFrames=65536;
        constexpr double rate=44100.0;
        using Pool=AudioEngine::PlaylistPreparedGraphPoolForTests;
        const auto file=writeStereoWav(0.04f,0.05f,sourceFrames,"multiclip_cached_direct",true);
        struct Cleanup { juce::File f; ~Cleanup(){f.getParentDirectory().deleteRecursively();} } cleanup{file};
        expect(file.existsAsFile());if(!file.existsAsFile())return;
        for(int frames:{64,256})
            for(int mode=0;mode<2;++mode)
            {
                std::vector<float> reference(static_cast<std::size_t>(callbacks*frames*2));
                for(int route=0;route<3;++route)
                {
                    EngineHarness h;
                    std::array<AudioClip*,activeCount> active{};
                    for(int k=0;k<tracks;++k)
                    {
                        auto* track=h.addTrack("Multi-clip "+juce::String(k));
                        auto* clip=h.clips.createAudioClip("Multi-clip PCM",file);
                        expect(track&&clip);if(!track||!clip)return;
                        const auto loaded=h.audioFiles.loadForClip(clip->getID(),file,true);
                        expect(loaded.success);if(!loaded.success)return;
                        clip->setTrackID(track->getID());clip->setPlaylistId("main");clip->setPlaylistAudible(true);
                        clip->setStartPosition(0);clip->setLength(sourceFrames);
                        clip->setSourceStartSample(0);clip->setSourceEndSample(sourceFrames);
                        if(k<activeCount)
                        {
                            active[static_cast<std::size_t>(k)]=clip;
                            if((mode+k)%2==0)
                            {
                                clip->setTimePitchMode(DAW::TimePitchModeIds::PitchOnly);
                                clip->setPitchTargetFromUI(2.0f+float(k));
                            }
                            else
                            {
                                clip->setTimePitchMode(DAW::TimePitchModeIds::Stretch);
                                clip->setTimeStretch(1.15f+0.05f*float(k));
                            }
                        }
                    }
                    h.engine.setPlaylistResetReuseForTests(true);
                    h.transport.play();h.processBlocks(20);h.transport.setPosition(0);
                    h.transport.setLoopRange(0,loopLength);h.transport.setLooping(true);
                    juce::AudioBuffer<float> buffer(2,frames);
                    const juce::AudioSourceChannelInfo range(buffer);
                    MasterBusEngine master;master.prepare(rate,512);
                    master.getCeiling().setMode(MasterCeilingCore::Mode::Off);
                    master.getDither().setMode(MasterDitherCore::Mode::Off);
                    ClickStateModel clickState;
                    ClickEngineCore click;click.setSubsystems(&h.transport,&clickState);click.prepare(rate,512);
                    ControlRoomEngine room;room.prepare(rate,512);
                    const auto dispatch=[&]{return PlaylistSegmentedMonitorProof::process(h.engine,master,click,room,range,8);};
                    for(int i=0;i<loopLength/frames;++i)expect(dispatch());
                    Pool pool;
                    int directHits=0,directRejects=0;
                    std::array<ClipIndependentPitchCore*,Pool::capacity> candidates{};
                    int duplicates=0,overflow=0;
                    if(route)
                    {
                        expect(pool.bind(nullptr,0)==nullptr);
                        for(std::size_t k=0;k<Pool::capacity;++k)
                        {
                            auto* t=pool.bind(active[k],0);
                            expect(t!=nullptr);if(!t)return;
                            expect(pool.find(active[k])==t);
                            if(pool.bind(active[k],0)==nullptr)++duplicates;
                            t->standby=std::make_unique<ClipIndependentPitchCore>();
                            t->standby->prepare(rate,512,2);
                            candidates[k]=t->standby.get();
                            t->input.setSize(2,t->standby->maxInputPreRollSamples()+5120);
                            t->cacheBoundary=true;
                            t->captureRequested=true;
                        }
                        if(pool.bind(active.back(),0)==nullptr)++overflow;
                        expect(pool.find(active.back())==nullptr);
                    }
                    int compared=0,failures=0,startups=0,prepared=0;
                    double maxDelta=0.0,boundaryUs=0.0,prepareMaxUs=0.0;
                    using Clock=std::chrono::steady_clock;
                    float peak=0.f;
                    for(int i=0;i<callbacks;++i)
                    {
                        const auto pos=h.transport.getPosition();
                        AudioEngine::PlaylistGraphProfileForTests profile;
                        if(route){profile.preparedPool=&pool;profile.directCachedPCM=true;}
                        h.engine.setPlaylistGraphProfileForTests(&profile);
                        const auto started=Clock::now();
                        const bool ok=dispatch();
                        if(i==loopLength/frames)boundaryUs=std::chrono::duration<double,std::micro>(Clock::now()-started).count();
                        h.engine.setPlaylistGraphProfileForTests(nullptr);
                        if(!ok||h.transport.getPosition()!=(pos+frames)%loopLength)++failures;
                        startups+=profile.startupCalls;
                        directHits+=profile.directCachedHits;directRejects+=profile.directCachedRejects;
                        for(int ch=0;ch<2;++ch)
                            for(int j=0;j<frames;++j)
                            {
                                const auto v=buffer.getSample(ch,j);
                                const auto idx=static_cast<std::size_t>((i*2+ch)*frames+j);
                                if(!std::isfinite(v)){++failures;continue;}
                                peak=std::max(peak,std::abs(v));
                                if(route)
                                {
                                    ++compared;
                                    const auto delta=std::abs(double(v)-double(reference[idx]));
                                    maxDelta=std::max(maxDelta,delta);
                                    if(delta>1.0e-5)++failures;
                                }
                                else reference[idx]=v;
                            }
                        if(route&&i==0)
                        {
                            // Positive and negative controls are prepared off the graph path.
                            for(std::size_t k=0;k<pool.used;++k)
                            {
                                auto& t=pool.tickets[k];
                                if(t.captures!=1){++failures;continue;}
                                const auto started=Clock::now();
                                const bool preparedOK=t.prepareCachedBoundaryForTests();
                                prepareMaxUs=std::max(prepareMaxUs,std::chrono::duration<double,std::micro>(Clock::now()-started).count());
                                if(!preparedOK){++failures;continue;}
                                // Tamper with the last candidate AFTER preparation.
                                // Changed post-preroll input must fail before comparison;
                                // changed output must fail the diagnostic integrity seal.
                                if(route==2&&k==Pool::capacity-1)
                                {
                                    if(mode==0)t.input.setSample(0,t.preRoll,t.input.getSample(0,t.preRoll)+1.0f);
                                    else t.cachedLeft[0]+=1.0f;
                                }
                                t.armed=true;++prepared;
                            }
                        }
                    }
                    h.engine.setPlaylistResetReuseForTests(false);h.transport.stop();
                    int captures=0,hits=0,rejected=0;
                    for(std::size_t k=0;k<pool.used;++k)
                    {
                        auto& t=pool.tickets[k];
                        captures+=t.captures;hits+=t.hits;rejected+=t.rejected;
                        expectEquals(t.captures,1);
                        const bool rejectedSlot=route==2&&k==Pool::capacity-1;
                        expectEquals(t.hits,rejectedSlot?0:1);
                        expectEquals(t.rejected,rejectedSlot?1:0);
                        expect((t.standby.get()!=candidates[k])==!rejectedSlot);
                        expect(!t.armed&&!t.captureRequested);
                    }
                    expectEquals(failures,0);expect(peak>1.0e-5f);
                    expectEquals(int(pool.used),route?4:0);
                    expectEquals(duplicates,route?4:0);expectEquals(overflow,route?1:0);
                    expectEquals(captures,route?4:0);expectEquals(prepared,route?4:0);
                    const int expectedHits=route==1?4:route==2?3:0;
                    expectEquals(hits,expectedHits);
                    expectEquals(rejected,route==2?1:0);
                    expectEquals(directHits,expectedHits);
                    expectEquals(directRejects,route==2?1:0);
                    expect(boundaryUs>0.0);
                    expectEquals(compared,route?callbacks*frames*2:0);
                    expectEquals(startups,activeCount*callbacks*frames/loopLength-expectedHits);
                    expect(maxDelta==0.0);
                    logMessage("[PLAYLIST-DIRECT-CACHED-PCM] block="+juce::String(frames)
                        +" mode="+juce::String(mode)+" route="+juce::String(route)
                        +" callbacks=48 captures="+juce::String(captures)
                        +" prepared="+juce::String(prepared)+" hits="+juce::String(hits)
                        +" rejected="+juce::String(rejected)+" duplicates="+juce::String(duplicates)
                        +" overflow="+juce::String(overflow)+" startups="+juce::String(startups)
                        +" direct_hits="+juce::String(directHits)+" direct_rejects="+juce::String(directRejects)
                        +" boundary_us="+juce::String(boundaryUs,3)+" prepare_max_us="+juce::String(prepareMaxUs,3)
                        +" compared="+juce::String(compared)+" max_delta="+juce::String(maxDelta,9)
                        +" failures="+juce::String(failures));
                }
            }
    }
};
static PlaylistDirectCachedPCMTests playlistDirectCachedPCMTests;

class PlaylistAdaptiveAtomicGraphTests final : public juce::UnitTest
{
public:
    PlaylistAdaptiveAtomicGraphTests()
        : juce::UnitTest("playlist.pitch.startup.graph.multiclip.adaptive","APEX.Arrangement") {}
    void runTest() override
    {
        using namespace ArrangementEditor;
        beginTest("Budget-admitted variable-size graph groups, bounded saturation and collective rejection");
        constexpr int tracks=16,activeCount=9,callbacks=48,loopLength=1536,sourceFrames=65536;
        constexpr double rate=44100.0;
        using Pool=AudioEngine::PlaylistPreparedGraphPoolForTests;
        {
            Pool p;
            expect(p.configureBudget(9,9,100,100,10));expectEquals(int(p.limit()),0);
            expect(p.configureBudget(9,9,100,0,0));expectEquals(int(p.limit()),0);
            expect(p.configureBudget(9,3,1000,0,10));expectEquals(int(p.limit()),3);
            expect(p.configureBudget(9,9,1000,0,10));expectEquals(int(p.limit()),8);
            expect(p.configureBudget(0,9,1000,0,10));expectEquals(int(p.limit()),0);
        }
        const auto file=writeStereoWav(0.004f,0.005f,sourceFrames,"multiclip_adaptive_graph",true);
        struct Cleanup { juce::File f; ~Cleanup(){f.getParentDirectory().deleteRecursively();} } cleanup{file};
        expect(file.existsAsFile());if(!file.existsAsFile())return;
        for(int frames:{64,256})
            for(int mode=0;mode<2;++mode)
            {
                std::vector<float> reference(static_cast<std::size_t>(callbacks*frames*2));
                for(int route=0;route<3;++route)
                {
                    EngineHarness h;
                    std::array<AudioClip*,activeCount> active{};
                    for(int k=0;k<tracks;++k)
                    {
                        auto* track=h.addTrack("Multi-clip "+juce::String(k));
                        auto* clip=h.clips.createAudioClip("Multi-clip PCM",file);
                        expect(track&&clip);if(!track||!clip)return;
                        const auto loaded=h.audioFiles.loadForClip(clip->getID(),file,true);
                        expect(loaded.success);if(!loaded.success)return;
                        clip->setTrackID(track->getID());clip->setPlaylistId("main");clip->setPlaylistAudible(true);
                        clip->setStartPosition(0);clip->setLength(sourceFrames);
                        clip->setSourceStartSample(0);clip->setSourceEndSample(sourceFrames);
                        if(k<activeCount)
                        {
                            active[static_cast<std::size_t>(k)]=clip;
                            if((mode+k)%2==0)
                            {
                                clip->setTimePitchMode(DAW::TimePitchModeIds::PitchOnly);
                                clip->setPitchTargetFromUI(2.0f+float(k));
                            }
                            else
                            {
                                clip->setTimePitchMode(DAW::TimePitchModeIds::Stretch);
                                clip->setTimeStretch(1.15f+0.05f*float(k));
                            }
                        }
                    }
                    h.engine.setPlaylistResetReuseForTests(true);
                    h.transport.play();h.processBlocks(20);h.transport.setPosition(0);
                    h.transport.setLoopRange(0,loopLength);h.transport.setLooping(true);
                    juce::AudioBuffer<float> buffer(2,frames);
                    const juce::AudioSourceChannelInfo range(buffer);
                    MasterBusEngine master;master.prepare(rate,512);
                    master.getCeiling().setMode(MasterCeilingCore::Mode::Off);
                    master.getDither().setMode(MasterDitherCore::Mode::Off);
                    ClickStateModel clickState;
                    ClickEngineCore click;click.setSubsystems(&h.transport,&clickState);click.prepare(rate,512);
                    ControlRoomEngine room;room.prepare(rate,512);
                    const auto dispatch=[&]{return PlaylistSegmentedMonitorProof::process(h.engine,master,click,room,range,8);};
                    for(int i=0;i<loopLength/frames;++i)expect(dispatch());
                    Pool pool;
                    AudioEngine::PlaylistAtomicGraphGroupForTests group;
                    std::array<ClipIndependentPitchCore*,Pool::maxCapacity> candidates{};
                    const int admitted=route==0?0:mode==0?(route==1?2:4):8;
                    int duplicates=0,overflow=0;
                    if(route)
                    {
                        // Synthetic aggregate cost units are not wall clock.
                        expect(pool.configureBudget(9,9,100+100*admitted,100,100));
                        expectEquals(int(pool.limit()),admitted);
                        expect(pool.bind(nullptr,0)==nullptr);
                        for(std::size_t k=0;k<pool.limit();++k)
                        {
                            auto* t=pool.bind(active[k],0);
                            expect(t!=nullptr);if(!t)return;
                            expect(pool.find(active[k])==t);
                            if(pool.bind(active[k],0)==nullptr)++duplicates;
                            t->standby=std::make_unique<ClipIndependentPitchCore>();
                            t->standby->prepare(rate,512,2);
                            candidates[k]=t->standby.get();
                            t->input.setSize(2,t->standby->maxInputPreRollSamples());
                            t->captureRequested=true;
                        }
                        expect(!pool.configureBudget(9,9,1000,0,1));
                        expectEquals(int(pool.limit()),admitted);
                        for(int k=admitted;k<activeCount;++k)
                        {
                            if(pool.bind(active[static_cast<std::size_t>(k)],0)==nullptr)++overflow;
                            expect(pool.find(active[static_cast<std::size_t>(k)])==nullptr);
                        }
                    }
                    int compared=0,failures=0,startups=0,prepared=0;
                    double maxDelta=0.0;
                    float peak=0.f;
                    for(int i=0;i<callbacks;++i)
                    {
                        const auto pos=h.transport.getPosition();
                        AudioEngine::PlaylistGraphProfileForTests profile;
                        if(route){profile.preparedPool=&pool;profile.atomicGroup=&group;}
                        if(route&&i==loopLength/frames)group.requested=true;
                        h.engine.setPlaylistGraphProfileForTests(&profile);
                        const bool ok=dispatch();
                        h.engine.setPlaylistGraphProfileForTests(nullptr);
                        if(!ok||h.transport.getPosition()!=(pos+frames)%loopLength)++failures;
                        startups+=profile.startupCalls;
                        for(int ch=0;ch<2;++ch)
                            for(int j=0;j<frames;++j)
                            {
                                const auto v=buffer.getSample(ch,j);
                                const auto idx=static_cast<std::size_t>((i*2+ch)*frames+j);
                                if(!std::isfinite(v)){++failures;continue;}
                                peak=std::max(peak,std::abs(v));
                                if(route)
                                {
                                    ++compared;
                                    const auto delta=std::abs(double(v)-double(reference[idx]));
                                    maxDelta=std::max(maxDelta,delta);
                                    if(delta>1.0e-5)++failures;
                                }
                                else reference[idx]=v;
                            }
                        if(route&&i==0)
                        {
                            // Positive and negative controls are prepared off the graph path.
                            for(std::size_t k=0;k<pool.used;++k)
                            {
                                auto& t=pool.tickets[k];
                                if(t.captures!=1){++failures;continue;}
                                auto p=t.capturedParams();
                                const auto lead=t.standby->prepareStartupSeekForTests(t.input.getArrayOfReadPointers(),2,p);
                                if(lead!=t.preRoll||lead<=0){++failures;continue;}
                                if(route==2&&k==pool.used-1)++t.sourceRevision;
                                t.armed=true;++prepared;
                            }
                        }
                    }
                    h.engine.setPlaylistResetReuseForTests(false);h.transport.stop();
                    int captures=0,hits=0,rejected=0;
                    for(std::size_t k=0;k<pool.used;++k)
                    {
                        auto& t=pool.tickets[k];
                        captures+=t.captures;hits+=t.hits;rejected+=t.rejected;
                        expectEquals(t.captures,1);
                        expectEquals(t.hits,route==1?1:0);
                        expectEquals(t.rejected,route==2?1:0);
                        expect((t.standby.get()!=candidates[k])==(route==1));
                        expect(!t.armed&&!t.captureRequested);
                    }
                    expectEquals(failures,0);expect(peak>1.0e-5f);
                    expectEquals(int(pool.used),admitted);
                    expectEquals(duplicates,admitted);expectEquals(overflow,route?activeCount-admitted:0);
                    expectEquals(captures,admitted);expectEquals(prepared,admitted);
                    expectEquals(hits,route==1?admitted:0);
                    expectEquals(rejected,route==2?admitted:0);
                    expectEquals(group.attempts,route?1:0);
                    expectEquals(group.commits,route==1?1:0);
                    expectEquals(group.aborts,route==2?1:0);
                    expectEquals(group.shadowRenders,route==1?admitted:route==2?admitted-1:0);
                    expectEquals(group.validated,group.shadowRenders);
                    expect(!group.requested);
                    expectEquals(compared,route?callbacks*frames*2:0);
                    // All boundary PCM is native, even on accepted transactions.
                    expectEquals(startups,activeCount*callbacks*frames/loopLength);
                    logMessage("[PLAYLIST-ADAPTIVE-GROUP] block="+juce::String(frames)
                        +" mode="+juce::String(mode)+" route="+juce::String(route)
                        +" callbacks=48 admitted="+juce::String(admitted)+" captures="+juce::String(captures)
                        +" prepared="+juce::String(prepared)+" hits="+juce::String(hits)
                        +" rejected="+juce::String(rejected)+" duplicates="+juce::String(duplicates)
                        +" overflow="+juce::String(overflow)+" startups="+juce::String(startups)
                        +" attempts="+juce::String(group.attempts)+" commits="+juce::String(group.commits)
                        +" aborts="+juce::String(group.aborts)+" shadow="+juce::String(group.shadowRenders)
                        +" validated="+juce::String(group.validated)
                        +" compared="+juce::String(compared)+" max_delta="+juce::String(maxDelta,9)
                        +" failures="+juce::String(failures));
                }
            }
    }
};
static PlaylistAdaptiveAtomicGraphTests playlistAdaptiveAtomicGraphTests;

class PlaylistContinuousAtomicGraphTests final : public juce::UnitTest
{
public:
    PlaylistContinuousAtomicGraphTests()
        : juce::UnitTest("playlist.pitch.startup.graph.multiclip.atomic.recycle","APEX.Arrangement") {}
    void runTest() override
    {
        using namespace ArrangementEditor;
        beginTest("Persistent workers recycle graph candidates across five group boundaries");
        constexpr int tracks=8,activeCount=5,loops=6,loopLength=1536,sourceFrames=65536;
        constexpr double rate=44100.0;
        using Pool=AudioEngine::PlaylistPreparedGraphPoolForTests;
        const auto file=writeStereoWav(0.04f,0.05f,sourceFrames,"multiclip_atomic_recycle",true);
        struct Cleanup { juce::File f; ~Cleanup(){f.getParentDirectory().deleteRecursively();} } cleanup{file};
        expect(file.existsAsFile());if(!file.existsAsFile())return;
        for(int frames:{64,256})
            for(int mode=0;mode<2;++mode)
            {
                const int blocksPerLoop=loopLength/frames,callbacks=loops*blocksPerLoop;
                std::vector<float> reference(static_cast<std::size_t>(callbacks*frames*2));
                for(int route=0;route<3;++route)
                {
                    EngineHarness h;
                    std::array<AudioClip*,activeCount> active{};
                    for(int k=0;k<tracks;++k)
                    {
                        auto* track=h.addTrack("Multi-clip "+juce::String(k));
                        auto* clip=h.clips.createAudioClip("Multi-clip PCM",file);
                        expect(track&&clip);if(!track||!clip)return;
                        const auto loaded=h.audioFiles.loadForClip(clip->getID(),file,true);
                        expect(loaded.success);if(!loaded.success)return;
                        clip->setTrackID(track->getID());clip->setPlaylistId("main");clip->setPlaylistAudible(true);
                        clip->setStartPosition(0);clip->setLength(sourceFrames);
                        clip->setSourceStartSample(0);clip->setSourceEndSample(sourceFrames);
                        if(k<activeCount)
                        {
                            active[static_cast<std::size_t>(k)]=clip;
                            if((mode+k)%2==0)
                            {
                                clip->setTimePitchMode(DAW::TimePitchModeIds::PitchOnly);
                                clip->setPitchTargetFromUI(2.0f+float(k));
                            }
                            else
                            {
                                clip->setTimePitchMode(DAW::TimePitchModeIds::Stretch);
                                clip->setTimeStretch(1.15f+0.05f*float(k));
                            }
                        }
                    }
                    h.engine.setPlaylistResetReuseForTests(true);
                    h.transport.play();h.processBlocks(20);h.transport.setPosition(0);
                    h.transport.setLoopRange(0,loopLength);h.transport.setLooping(true);
                    juce::AudioBuffer<float> buffer(2,frames);
                    const juce::AudioSourceChannelInfo range(buffer);
                    MasterBusEngine master;master.prepare(rate,512);
                    master.getCeiling().setMode(MasterCeilingCore::Mode::Off);
                    master.getDither().setMode(MasterDitherCore::Mode::Off);
                    ClickStateModel clickState;
                    ClickEngineCore click;click.setSubsystems(&h.transport,&clickState);click.prepare(rate,512);
                    ControlRoomEngine room;room.prepare(rate,512);
                    const auto dispatch=[&]{return PlaylistSegmentedMonitorProof::process(h.engine,master,click,room,range,8);};
                    for(int i=0;i<loopLength/frames;++i)expect(dispatch());
                    Pool pool;
                    AudioEngine::PlaylistAtomicGraphGroupForTests group;
                    std::array<ClipIndependentPitchCore*,Pool::capacity> candidates{};
                    int duplicates=0,overflow=0;
                    if(route)
                    {
                        expect(pool.bind(nullptr,0)==nullptr);
                        for(std::size_t k=0;k<Pool::capacity;++k)
                        {
                            auto* t=pool.bind(active[k],0);
                            expect(t!=nullptr);if(!t)return;
                            expect(pool.find(active[k])==t);
                            if(pool.bind(active[k],0)==nullptr)++duplicates;
                            t->standby=std::make_unique<ClipIndependentPitchCore>();
                            t->standby->prepare(rate,512,2);
                            candidates[k]=t->standby.get();
                            t->input.setSize(2,t->standby->maxInputPreRollSamples());
                            t->captureRequested=true;
                        }
                        if(pool.bind(active.back(),0)==nullptr)++overflow;
                        expect(pool.find(active.back())==nullptr);
                    }
                    using Clock=std::chrono::steady_clock;
                    struct Lane
                    {
                        std::atomic<int> complete{0};
                        int lead=0,jobs=0;
                        std::thread thread;
                    };
                    struct Workers
                    {
                        std::array<Lane,Pool::capacity> lanes{};
                        std::atomic<int> request{0},permitDelayed{0};
                        std::atomic<bool> stop{false};
                        void drain() noexcept
                        {
                            stop.store(true,std::memory_order_release);
                            for(auto& w:lanes)if(w.thread.joinable())w.thread.join();
                        }
                        ~Workers(){drain();}
                    } workers;
                    if(route)for(std::size_t k=0;k<pool.used;++k)
                    {
                        workers.lanes[k].thread=std::thread([&,k]{
                            auto& w=workers.lanes[k];
                            int handled=0;
                            while(!workers.stop.load(std::memory_order_acquire))
                            {
                                const int gen=workers.request.load(std::memory_order_acquire);
                                if(gen==handled||(route==2&&gen%2==0&&k==Pool::capacity-1&&
                                    workers.permitDelayed.load(std::memory_order_acquire)<gen))
                                {
                                    std::this_thread::sleep_for(std::chrono::microseconds(100));continue;
                                }
                                auto& t=pool.tickets[k];
                                t.standby->reset();
                                auto p=t.capturedParams();
                                w.lead=t.standby->prepareStartupSeekForTests(t.input.getArrayOfReadPointers(),2,p);
                                ++w.jobs;handled=gen;
                                w.complete.store(gen,std::memory_order_release);
                            }
                        });
                    }
                    const auto awaitGeneration=[&](int gen,std::size_t count){
                        const auto limit=Clock::now()+std::chrono::seconds(15);
                        for(;;)
                        {
                            bool complete=true;
                            for(std::size_t k=0;k<count;++k)
                                if(workers.lanes[k].complete.load(std::memory_order_acquire)!=gen)complete=false;
                            if(complete)return true;
                            if(Clock::now()>=limit)return false;
                            std::this_thread::sleep_for(std::chrono::microseconds(100));
                        }
                    };
                    int compared=0,failures=0,startups=0,submitted=0,recycled=0,late=0;
                    int attempts=0,commits=0,aborts=0,shadow=0,validated=0;
                    double boundaryMaxUs=0.0,gateMaxUs=0.0;
                    double maxDelta=0.0;
                    float peak=0.f;
                    for(int i=0;i<callbacks;++i)
                    {
                        const int gen=i/blocksPerLoop;
                        const bool boundary=i%blocksPerLoop==0&&gen>0;
                        const bool delayed=route==2&&gen%2==0;
                        if(route&&boundary)
                        {
                            // Deterministic controls: gate only OUTSIDE dispatch.
                            // A delayed slot remains worker-owned at the boundary.
                            const auto gate=Clock::now();
                            if(!awaitGeneration(gen,delayed?Pool::capacity-1:Pool::capacity))
                            {expect(false);return;}
                            gateMaxUs=std::max(gateMaxUs,std::chrono::duration<double,std::micro>(Clock::now()-gate).count());
                            group=AudioEngine::PlaylistAtomicGraphGroupForTests{};
                            group.requested=true;
                            for(std::size_t k=0;k<pool.used;++k)
                            {
                                auto& t=pool.tickets[k];
                                auto& w=workers.lanes[k];
                                const bool ready=w.complete.load(std::memory_order_acquire)==gen;
                                if(ready)
                                {
                                    if(w.lead!=t.preRoll||w.lead<=0)++failures;
                                    else t.armed=true;
                                    candidates[k]=t.standby.get();
                                }
                                else if(!delayed||k!=Pool::capacity-1)++failures;
                            }
                        }
                        const auto pos=h.transport.getPosition();
                        AudioEngine::PlaylistGraphProfileForTests profile;
                        if(route){profile.preparedPool=&pool;profile.atomicGroup=&group;}
                        h.engine.setPlaylistGraphProfileForTests(&profile);
                        const auto started=Clock::now();
                        const bool ok=dispatch();
                        const auto elapsed=std::chrono::duration<double,std::micro>(Clock::now()-started).count();
                        h.engine.setPlaylistGraphProfileForTests(nullptr);
                        if(boundary)boundaryMaxUs=std::max(boundaryMaxUs,elapsed);
                        if(!ok||h.transport.getPosition()!=(pos+frames)%loopLength)++failures;
                        startups+=profile.startupCalls;
                        for(int ch=0;ch<2;++ch)
                            for(int j=0;j<frames;++j)
                            {
                                const auto v=buffer.getSample(ch,j);
                                const auto idx=static_cast<std::size_t>((i*2+ch)*frames+j);
                                if(!std::isfinite(v)){++failures;continue;}
                                peak=std::max(peak,std::abs(v));
                                if(route)
                                {
                                    ++compared;
                                    const auto delta=std::abs(double(v)-double(reference[idx]));
                                    maxDelta=std::max(maxDelta,delta);
                                    if(delta>1.0e-5)++failures;
                                }
                                else reference[idx]=v;
                            }
                        if(route&&boundary)
                        {
                            attempts+=group.attempts;commits+=group.commits;aborts+=group.aborts;
                            shadow+=group.shadowRenders;validated+=group.validated;
                            if(group.requested||group.attempts!=1||group.commits!=int(!delayed)||
                                group.aborts!=int(delayed)||group.shadowRenders!=(delayed?3:4)||
                                group.validated!=group.shadowRenders)++failures;
                            if(delayed)
                            {
                                workers.permitDelayed.store(gen,std::memory_order_release);
                                const auto gate=Clock::now();
                                if(!awaitGeneration(gen,Pool::capacity)){expect(false);return;}
                                gateMaxUs=std::max(gateMaxUs,std::chrono::duration<double,std::micro>(Clock::now()-gate).count());
                                ++late;
                            }
                            for(std::size_t k=0;k<pool.used;++k)
                            {
                                auto& t=pool.tickets[k];
                                if(t.armed||t.captureRequested)++failures;
                                if((t.standby.get()!=candidates[k])!=!delayed)++failures;
                            }
                            if(gen+1<loops)
                            {
                                // All workers have published completion, and the
                                // owner has finished its group transaction.
                                for(std::size_t k=0;k<pool.used;++k)candidates[k]=pool.tickets[k].standby.get();
                                ++recycled;++submitted;
                                workers.request.store(gen+1,std::memory_order_release);
                            }
                        }
                        if(route&&i==0)
                        {
                            for(std::size_t k=0;k<pool.used;++k)
                                if(pool.tickets[k].captures!=1){expect(false);return;}
                            ++submitted;workers.request.store(1,std::memory_order_release);
                        }
                    }
                    workers.drain();
                    int jobs=0;for(const auto& w:workers.lanes)jobs+=w.jobs;
                    h.engine.setPlaylistResetReuseForTests(false);h.transport.stop();
                    int captures=0,hits=0,rejected=0;
                    for(std::size_t k=0;k<pool.used;++k)
                    {
                        auto& t=pool.tickets[k];
                        captures+=t.captures;hits+=t.hits;rejected+=t.rejected;
                        expectEquals(t.captures,1);
                        expectEquals(t.hits,route==1?5:route==2?3:0);
                        expectEquals(t.rejected,route==2?2:0);
                        expect(!t.armed&&!t.captureRequested);
                    }
                    expectEquals(failures,0);expect(peak>1.0e-5f);
                    expectEquals(int(pool.used),route?4:0);
                    expectEquals(duplicates,route?4:0);expectEquals(overflow,route?1:0);
                    expectEquals(captures,route?4:0);
                    expectEquals(submitted,route?5:0);expectEquals(recycled,route?4:0);
                    expectEquals(jobs,route?20:0);
                    expectEquals(hits,route==1?20:route==2?12:0);
                    expectEquals(rejected,route==2?8:0);
                    expectEquals(attempts,route?5:0);expectEquals(commits,route==1?5:route==2?3:0);
                    expectEquals(aborts,route==2?2:0);expectEquals(late,aborts);
                    expectEquals(shadow,route==1?20:route==2?18:0);expectEquals(validated,shadow);
                    expectEquals(compared,route?callbacks*frames*2:0);
                    // All boundary PCM is native, even on accepted transactions.
                    expectEquals(startups,activeCount*callbacks*frames/loopLength);
                    logMessage("[PLAYLIST-ATOMIC-RECYCLE] block="+juce::String(frames)
                        +" mode="+juce::String(mode)+" route="+juce::String(route)
                        +" callbacks="+juce::String(callbacks)+" loops=6 captures="+juce::String(captures)
                        +" submitted="+juce::String(submitted)+" jobs="+juce::String(jobs)
                        +" recycled="+juce::String(recycled)+" late="+juce::String(late)+" hits="+juce::String(hits)
                        +" rejected="+juce::String(rejected)+" duplicates="+juce::String(duplicates)
                        +" overflow="+juce::String(overflow)+" startups="+juce::String(startups)
                        +" attempts="+juce::String(attempts)+" commits="+juce::String(commits)
                        +" aborts="+juce::String(aborts)+" shadow="+juce::String(shadow)
                        +" validated="+juce::String(validated)
                        +" boundary_max_us="+juce::String(boundaryMaxUs,3)+" gate_max_us="+juce::String(gateMaxUs,3)
                        +" compared="+juce::String(compared)+" max_delta="+juce::String(maxDelta,9)
                        +" failures="+juce::String(failures));
                }
            }
    }
};
static PlaylistContinuousAtomicGraphTests playlistContinuousAtomicGraphTests;

class PlaylistContinuousDirectCachedTests final : public juce::UnitTest
{
public:
    PlaylistContinuousDirectCachedTests()
        : juce::UnitTest("playlist.pitch.startup.graph.multiclip.cached.recycle","APEX.Arrangement") {}
    void runTest() override
    {
        using namespace ArrangementEditor;
        beginTest("Persistent cached PCM workers across five loop boundaries, dense native rate and partial late fallback");
        constexpr int tracks=64,maxActive=8,loops=6,loopLength=1536,sourceFrames=65536;
        for(int rate:{44100,48000})
        {
        using Pool=AudioEngine::PlaylistPreparedGraphPoolForTests;
        const auto file=writeStereoWav(0.04f,0.05f,sourceFrames,"multiclip_direct_recycle",true,rate);
        struct Cleanup { juce::File f; ~Cleanup(){f.getParentDirectory().deleteRecursively();} } cleanup{file};
        expect(file.existsAsFile());if(!file.existsAsFile())return;
        for(int frames:{64,128,256})
            for(int mode=0;mode<2;++mode)
            {
                const int blocksPerLoop=loopLength/frames,callbacks=loops*blocksPerLoop;
                const int activeCount=mode==0?4:8;
                std::vector<float> reference(static_cast<std::size_t>(callbacks*frames*2));
                for(int route=0;route<3;++route)
                {
                    EngineHarness h(rate);
                    std::array<AudioClip*,maxActive> active{};
                    for(int k=0;k<tracks;++k)
                    {
                        auto* track=h.addTrack("Multi-clip "+juce::String(k));
                        auto* clip=h.clips.createAudioClip("Multi-clip PCM",file);
                        expect(track&&clip);if(!track||!clip)return;
                        const auto loaded=h.audioFiles.loadForClip(clip->getID(),file,true);
                        expect(loaded.success);if(!loaded.success)return;
                        clip->setTrackID(track->getID());clip->setPlaylistId("main");clip->setPlaylistAudible(true);
                        clip->setStartPosition(0);clip->setLength(sourceFrames);
                        clip->setSourceStartSample(0);clip->setSourceEndSample(sourceFrames);
                        if(k<activeCount)
                        {
                            active[static_cast<std::size_t>(k)]=clip;
                            if((mode+k)%2==0)
                            {
                                clip->setTimePitchMode(DAW::TimePitchModeIds::PitchOnly);
                                clip->setPitchTargetFromUI(2.0f+float(k));
                            }
                            else
                            {
                                clip->setTimePitchMode(DAW::TimePitchModeIds::Stretch);
                                clip->setTimeStretch(1.15f+0.05f*float(k));
                            }
                        }
                    }
                    h.engine.setPlaylistResetReuseForTests(true);
                    h.transport.play();h.processBlocks(20);h.transport.setPosition(0);
                    h.transport.setLoopRange(0,loopLength);h.transport.setLooping(true);
                    juce::AudioBuffer<float> buffer(2,frames);
                    const juce::AudioSourceChannelInfo range(buffer);
                    MasterBusEngine master;master.prepare(rate,512);
                    master.getCeiling().setMode(MasterCeilingCore::Mode::Off);
                    master.getDither().setMode(MasterDitherCore::Mode::Off);
                    ClickStateModel clickState;
                    ClickEngineCore click;click.setSubsystems(&h.transport,&clickState);click.prepare(rate,512);
                    ControlRoomEngine room;room.prepare(rate,512);
                    const auto dispatch=[&]{return PlaylistSegmentedMonitorProof::process(h.engine,master,click,room,range,8);};
                    for(int i=0;i<loopLength/frames;++i)expect(dispatch());
                    Pool pool;
                    std::array<ClipIndependentPitchCore*,Pool::maxCapacity> candidates{};
                    int duplicates=0,overflow=0;
                    if(route)
                    {
                        expect(pool.bind(nullptr,0)==nullptr);
                        expect(pool.configureBudget(activeCount,activeCount,1000,100,100));
                        expectEquals(int(pool.limit()),activeCount);
                        for(std::size_t k=0;k<pool.limit();++k)
                        {
                            auto* t=pool.bind(active[k],0);
                            expect(t!=nullptr);if(!t)return;
                            expect(pool.find(active[k])==t);
                            if(pool.bind(active[k],0)==nullptr)++duplicates;
                            t->standby=std::make_unique<ClipIndependentPitchCore>();
                            t->standby->prepare(rate,512,2);
                            candidates[k]=t->standby.get();
                            t->input.setSize(2,t->standby->maxInputPreRollSamples()+5120);
                            t->cacheBoundary=true;
                            t->captureRequested=true;
                        }
                        expect(pool.bind(active.back(),0)==nullptr);
                    }
                    using Clock=std::chrono::steady_clock;
                    struct Lane
                    {
                        std::atomic<int> complete{0};
                        bool prepared=false;
                        int jobs=0;
                        std::thread thread;
                    };
                    struct Workers
                    {
                        std::array<Lane,Pool::maxCapacity> lanes{};
                        std::atomic<int> request{0},permitDelayed{0};
                        std::atomic<bool> stop{false};
                        void drain() noexcept
                        {
                            stop.store(true,std::memory_order_release);
                            for(auto& w:lanes)if(w.thread.joinable())w.thread.join();
                        }
                        ~Workers(){drain();}
                    } workers;
                    if(route)for(std::size_t k=0;k<pool.used;++k)
                    {
                        workers.lanes[k].thread=std::thread([&,k]{
                            auto& w=workers.lanes[k];
                            int handled=0;
                            while(!workers.stop.load(std::memory_order_acquire))
                            {
                                const int gen=workers.request.load(std::memory_order_acquire);
                                if(gen==handled||(route==2&&gen%2==0&&k==pool.used-1&&
                                    workers.permitDelayed.load(std::memory_order_acquire)<gen))
                                {
                                    std::this_thread::sleep_for(std::chrono::microseconds(100));continue;
                                }
                                auto& t=pool.tickets[k];
                                t.standby->reset();
                                w.prepared=t.prepareCachedBoundaryForTests();
                                ++w.jobs;handled=gen;
                                w.complete.store(gen,std::memory_order_release);
                            }
                        });
                    }
                    const auto awaitGeneration=[&](int gen,std::size_t count){
                        const auto limit=Clock::now()+std::chrono::seconds(15);
                        for(;;)
                        {
                            bool complete=true;
                            for(std::size_t k=0;k<count;++k)
                                if(workers.lanes[k].complete.load(std::memory_order_acquire)!=gen)complete=false;
                            if(complete)return true;
                            if(Clock::now()>=limit)return false;
                            std::this_thread::sleep_for(std::chrono::microseconds(100));
                        }
                    };
                    int compared=0,failures=0,startups=0,submitted=0,recycled=0,late=0;
                    int directHits=0,directRejects=0,missed=0,boundaryOverruns=0;
                    const double budgetUs=frames*1.0e6/rate;
                    const auto period=std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(double(frames)/rate));
                    auto next=Clock::now();
                    double boundaryMaxUs=0.0,gateMaxUs=0.0;
                    double maxDelta=0.0;
                    float peak=0.f;
                    for(int i=0;i<callbacks;++i)
                    {
                        const int gen=i/blocksPerLoop;
                        const bool boundary=i%blocksPerLoop==0&&gen>0;
                        const bool delayed=route==2&&gen%2==0;
                        if(route&&boundary)
                        {
                            // Deterministic controls: gate only OUTSIDE dispatch.
                            // A delayed slot remains worker-owned at the boundary.
                            const auto gate=Clock::now();
                            if(!awaitGeneration(gen,delayed?pool.used-1:pool.used))
                            {expect(false);return;}
                            gateMaxUs=std::max(gateMaxUs,std::chrono::duration<double,std::micro>(Clock::now()-gate).count());
                            
                            for(std::size_t k=0;k<pool.used;++k)
                            {
                                auto& t=pool.tickets[k];
                                auto& w=workers.lanes[k];
                                const bool ready=w.complete.load(std::memory_order_acquire)==gen;
                                if(ready)
                                {
                                    if(!w.prepared)++failures;
                                    else t.armed=true;
                                    candidates[k]=t.standby.get();
                                }
                                else {++missed;if(!delayed||k!=pool.used-1)++failures;}
                            }
                        }
                        const auto pos=h.transport.getPosition();
                        AudioEngine::PlaylistGraphProfileForTests profile;
                        if(route){profile.preparedPool=&pool;profile.directCachedPCM=true;}
                        h.engine.setPlaylistGraphProfileForTests(&profile);
                        const auto started=Clock::now();
                        const bool ok=dispatch();
                        const auto elapsed=std::chrono::duration<double,std::micro>(Clock::now()-started).count();
                        h.engine.setPlaylistGraphProfileForTests(nullptr);
                        if(boundary){boundaryMaxUs=std::max(boundaryMaxUs,elapsed);if(elapsed>budgetUs)++boundaryOverruns;}
                        directHits+=profile.directCachedHits;directRejects+=profile.directCachedRejects;
                        if(!ok||h.transport.getPosition()!=(pos+frames)%loopLength)++failures;
                        startups+=profile.startupCalls;
                        for(int ch=0;ch<2;++ch)
                            for(int j=0;j<frames;++j)
                            {
                                const auto v=buffer.getSample(ch,j);
                                const auto idx=static_cast<std::size_t>((i*2+ch)*frames+j);
                                if(!std::isfinite(v)){++failures;continue;}
                                peak=std::max(peak,std::abs(v));
                                if(route)
                                {
                                    ++compared;
                                    const auto delta=std::abs(double(v)-double(reference[idx]));
                                    maxDelta=std::max(maxDelta,delta);
                                    if(delta>1.0e-5)++failures;
                                }
                                else reference[idx]=v;
                            }
                        if(route&&boundary)
                        {
                            if(profile.directCachedHits!=activeCount-int(delayed)||profile.directCachedRejects!=0)++failures;
                            if(delayed)
                            {
                                workers.permitDelayed.store(gen,std::memory_order_release);
                                const auto gate=Clock::now();
                                if(!awaitGeneration(gen,pool.used)){expect(false);return;}
                                gateMaxUs=std::max(gateMaxUs,std::chrono::duration<double,std::micro>(Clock::now()-gate).count());
                                ++late;
                            }
                            for(std::size_t k=0;k<pool.used;++k)
                            {
                                auto& t=pool.tickets[k];
                                if(t.armed||t.captureRequested)++failures;
                                const bool expectedSwap=!(delayed&&k==pool.used-1);
                                if((t.standby.get()!=candidates[k])!=expectedSwap)++failures;
                            }
                            if(gen+1<loops)
                            {
                                // All workers have published completion, and the
                                // owner has finished its group transaction.
                                for(std::size_t k=0;k<pool.used;++k)candidates[k]=pool.tickets[k].standby.get();
                                ++recycled;++submitted;
                                workers.request.store(gen+1,std::memory_order_release);
                            }
                        }
                        if(route&&i==0)
                        {
                            for(std::size_t k=0;k<pool.used;++k)
                                if(pool.tickets[k].captures!=1){expect(false);return;}
                            ++submitted;workers.request.store(1,std::memory_order_release);
                        }
                        next+=period;
                        std::this_thread::sleep_until(next);
                    }
                    workers.drain();
                    int jobs=0;for(const auto& w:workers.lanes)jobs+=w.jobs;
                    h.engine.setPlaylistResetReuseForTests(false);h.transport.stop();
                    int captures=0,hits=0,rejected=0;
                    for(std::size_t k=0;k<pool.used;++k)
                    {
                        auto& t=pool.tickets[k];
                        captures+=t.captures;hits+=t.hits;rejected+=t.rejected;
                        expectEquals(t.captures,1);
                        expectEquals(t.hits,loops-1-((route==2&&k==pool.used-1)?2:0));
                        expectEquals(t.rejected,0);
                        expect(!t.armed&&!t.captureRequested);
                    }
                    expectEquals(failures,0);expect(peak>1.0e-5f);
                    expectEquals(int(pool.used),route?activeCount:0);
                    expectEquals(duplicates,route?activeCount:0);expectEquals(overflow,0);
                    expectEquals(captures,route?activeCount:0);
                    expectEquals(submitted,route?loops-1:0);expectEquals(recycled,route?loops-2:0);
                    expectEquals(jobs,route?activeCount*(loops-1):0);
                    const int expectedHits=route?activeCount*(loops-1)-(route==2?2:0):0;
                    expectEquals(hits,expectedHits);expectEquals(directHits,expectedHits);
                    expectEquals(rejected,0);expectEquals(directRejects,0);
                    expectEquals(late,route==2?2:0);expectEquals(missed,late);
                    expectEquals(compared,route?callbacks*frames*2:0);
                    expectEquals(startups,activeCount*loops-expectedHits);
                    expect(maxDelta==0.0);
                    logMessage("[PLAYLIST-CACHED-RECYCLE] rate="+juce::String(rate)+" block="+juce::String(frames)
                        +" mode="+juce::String(mode)+" route="+juce::String(route)
                        +" callbacks="+juce::String(callbacks)+" loops=6 captures="+juce::String(captures)
                        +" submitted="+juce::String(submitted)+" jobs="+juce::String(jobs)
                        +" recycled="+juce::String(recycled)+" late="+juce::String(late)+" hits="+juce::String(hits)
                        +" rejected="+juce::String(rejected)+" duplicates="+juce::String(duplicates)
                        +" overflow="+juce::String(overflow)+" startups="+juce::String(startups)
                        +" direct_hits="+juce::String(directHits)+" direct_rejects="+juce::String(directRejects)
                        +" missed="+juce::String(missed)+" active="+juce::String(activeCount)
                        +" budget_us="+juce::String(budgetUs,3)+" boundary_overruns="+juce::String(boundaryOverruns)
                        +" boundary_max_us="+juce::String(boundaryMaxUs,3)+" gate_max_us="+juce::String(gateMaxUs,3)
                        +" compared="+juce::String(compared)+" max_delta="+juce::String(maxDelta,9)
                        +" failures="+juce::String(failures));
                }
            }
        }
    }
};
static PlaylistContinuousDirectCachedTests playlistContinuousDirectCachedTests;

class PlaylistParallelCachedDeadlineTests final : public juce::UnitTest
{
public:
    PlaylistParallelCachedDeadlineTests()
        : juce::UnitTest("playlist.pitch.startup.graph.multiclip.cached.parallel","APEX.Arrangement") {}
    void runTest() override
    {
        using namespace ArrangementEditor;
        beginTest("Natural deadline cached PCM: serial versus two versus matched worker lanes, no readiness gates");
        constexpr int tracks=64,maxActive=8,loops=6,loopLength=1536,sourceFrames=65536;
        for(int rate:{44100,48000})
        {
        using Pool=AudioEngine::PlaylistPreparedGraphPoolForTests;
        const auto file=writeStereoWav(0.04f,0.05f,sourceFrames,"multiclip_cached_parallel",true,rate);
        struct Cleanup { juce::File f; ~Cleanup(){f.getParentDirectory().deleteRecursively();} } cleanup{file};
        expect(file.existsAsFile());if(!file.existsAsFile())return;
        for(int frames:{64,128,256})
            for(int mode=0;mode<2;++mode)
            {
                const int blocksPerLoop=loopLength/frames,callbacks=loops*blocksPerLoop;
                const int activeCount=mode==0?4:8;
                std::vector<float> reference(static_cast<std::size_t>(callbacks*frames*2));
                for(int route=0;route<4;++route)
                {
                    EngineHarness h(rate);
                    std::array<AudioClip*,maxActive> active{};
                    for(int k=0;k<tracks;++k)
                    {
                        auto* track=h.addTrack("Multi-clip "+juce::String(k));
                        auto* clip=h.clips.createAudioClip("Multi-clip PCM",file);
                        expect(track&&clip);if(!track||!clip)return;
                        const auto loaded=h.audioFiles.loadForClip(clip->getID(),file,true);
                        expect(loaded.success);if(!loaded.success)return;
                        clip->setTrackID(track->getID());clip->setPlaylistId("main");clip->setPlaylistAudible(true);
                        clip->setStartPosition(0);clip->setLength(sourceFrames);
                        clip->setSourceStartSample(0);clip->setSourceEndSample(sourceFrames);
                        if(k<activeCount)
                        {
                            active[static_cast<std::size_t>(k)]=clip;
                            if((mode+k)%2==0)
                            {
                                clip->setTimePitchMode(DAW::TimePitchModeIds::PitchOnly);
                                clip->setPitchTargetFromUI(2.0f+float(k));
                            }
                            else
                            {
                                clip->setTimePitchMode(DAW::TimePitchModeIds::Stretch);
                                clip->setTimeStretch(1.15f+0.05f*float(k));
                            }
                        }
                    }
                    h.engine.setPlaylistResetReuseForTests(true);
                    h.transport.play();h.processBlocks(20);h.transport.setPosition(0);
                    h.transport.setLoopRange(0,loopLength);h.transport.setLooping(true);
                    juce::AudioBuffer<float> buffer(2,frames);
                    const juce::AudioSourceChannelInfo range(buffer);
                    MasterBusEngine master;master.prepare(rate,512);
                    master.getCeiling().setMode(MasterCeilingCore::Mode::Off);
                    master.getDither().setMode(MasterDitherCore::Mode::Off);
                    ClickStateModel clickState;
                    ClickEngineCore click;click.setSubsystems(&h.transport,&clickState);click.prepare(rate,512);
                    ControlRoomEngine room;room.prepare(rate,512);
                    const auto dispatch=[&]{return PlaylistSegmentedMonitorProof::process(h.engine,master,click,room,range,8);};
                    for(int i=0;i<loopLength/frames;++i)expect(dispatch());
                    Pool pool;
                    const int workerCount=route==0?0:route==1?1:route==2?2:activeCount;
                    int duplicates=0,overflow=0;
                    if(route)
                    {
                        expect(pool.bind(nullptr,0)==nullptr);
                        expect(pool.configureBudget(activeCount,activeCount,1000,100,100));
                        expectEquals(int(pool.limit()),activeCount);
                        for(std::size_t k=0;k<pool.limit();++k)
                        {
                            auto* t=pool.bind(active[k],0);
                            expect(t!=nullptr);if(!t)return;
                            expect(pool.find(active[k])==t);
                            if(pool.bind(active[k],0)==nullptr)++duplicates;
                            t->standby=std::make_unique<ClipIndependentPitchCore>();
                            t->standby->prepare(rate,512,2);
                            t->input.setSize(2,t->standby->maxInputPreRollSamples()+5120);
                            t->cacheBoundary=true;
                            t->captureRequested=true;
                        }
                        expect(pool.bind(active.back(),0)==nullptr);
                    }
                    using Clock=std::chrono::steady_clock;
                    struct Lane
                    {
                        std::atomic<int> request{0},complete{0};
                        bool prepared=false;
                        int jobs=0,prepareFailures=0;
                        double workUs=0.0;
                    };
                    struct Workers
                    {
                        std::array<Lane,Pool::maxCapacity> lanes{};
                        std::array<std::thread,Pool::maxCapacity> threads{};
                        std::atomic<bool> stop{false};
                        void drain() noexcept
                        {
                            stop.store(true,std::memory_order_release);
                            for(auto& t:threads)if(t.joinable())t.join();
                        }
                        ~Workers(){drain();}
                    } workers;
                    for(int w=0;w<workerCount;++w)
                    {
                        workers.threads[static_cast<std::size_t>(w)]=std::thread([&,w]{
                            while(!workers.stop.load(std::memory_order_acquire))
                            {
                                bool worked=false;
                                // Disjoint static partitions: no shared queue, no
                                // worker touches another lane or the live graph.
                                for(std::size_t k=static_cast<std::size_t>(w);k<pool.used;k+=static_cast<std::size_t>(workerCount))
                                {
                                    auto& lane=workers.lanes[k];
                                    const int gen=lane.request.load(std::memory_order_acquire);
                                    if(gen==lane.complete.load(std::memory_order_relaxed))continue;
                                    auto& t=pool.tickets[k];
                                    const auto start=Clock::now();
                                    t.standby->reset();
                                    lane.prepared=t.prepareCachedBoundaryForTests();
                                    if(!lane.prepared)++lane.prepareFailures;
                                    ++lane.jobs;
                                    lane.workUs+=std::chrono::duration<double,std::micro>(Clock::now()-start).count();
                                    lane.complete.store(gen,std::memory_order_release);
                                    worked=true;
                                }
                                if(!worked)std::this_thread::sleep_for(std::chrono::microseconds(100));
                            }
                        });
                    }
                    int compared=0,failures=0,startups=0,submitted=0;
                    int directHits=0,directRejects=0,missed=0,readyCount=0,boundaryOverruns=0,overruns=0;
                    double scheduleLagMaxUs=0.0,callbackMaxUs=0.0;
                    const double budgetUs=frames*1.0e6/rate;
                    const auto period=std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(double(frames)/rate));
                    auto next=Clock::now();
                    double boundaryMaxUs=0.0;
                    double maxDelta=0.0;
                    float peak=0.f;
                    for(int i=0;i<callbacks;++i)
                    {
                        const int gen=i/blocksPerLoop;
                        const bool boundary=i%blocksPerLoop==0&&gen>0;
                        const auto started=Clock::now();
                        scheduleLagMaxUs=std::max(scheduleLagMaxUs,
                            std::chrono::duration<double,std::micro>(started-next).count());
                        if(route&&boundary)
                        {
                            for(std::size_t k=0;k<pool.used;++k)
                            {
                                auto& lane=workers.lanes[k];
                                auto& t=pool.tickets[k];
                                // Nonblocking admission. A missed generation is
                                // never armed later, even if its PCM arrives.
                                if(lane.request.load(std::memory_order_relaxed)==gen&&
                                   lane.complete.load(std::memory_order_acquire)==gen&&lane.prepared)
                                {t.armed=true;++readyCount;}
                                else ++missed;
                            }
                        }
                        const auto pos=h.transport.getPosition();
                        AudioEngine::PlaylistGraphProfileForTests profile;
                        if(route){profile.preparedPool=&pool;profile.directCachedPCM=true;}
                        h.engine.setPlaylistGraphProfileForTests(&profile);
                        const bool ok=dispatch();
                        const auto elapsed=std::chrono::duration<double,std::micro>(Clock::now()-started).count();
                        h.engine.setPlaylistGraphProfileForTests(nullptr);
                        callbackMaxUs=std::max(callbackMaxUs,elapsed);
                        if(elapsed>budgetUs)++overruns;
                        if(boundary){boundaryMaxUs=std::max(boundaryMaxUs,elapsed);if(elapsed>budgetUs)++boundaryOverruns;}
                        directHits+=profile.directCachedHits;directRejects+=profile.directCachedRejects;
                        if(!ok||h.transport.getPosition()!=(pos+frames)%loopLength)++failures;
                        startups+=profile.startupCalls;
                        for(int ch=0;ch<2;++ch)
                            for(int j=0;j<frames;++j)
                            {
                                const auto v=buffer.getSample(ch,j);
                                const auto idx=static_cast<std::size_t>((i*2+ch)*frames+j);
                                if(!std::isfinite(v)){++failures;continue;}
                                peak=std::max(peak,std::abs(v));
                                if(route)
                                {
                                    ++compared;
                                    const auto delta=std::abs(double(v)-double(reference[idx]));
                                    maxDelta=std::max(maxDelta,delta);
                                    if(delta>1.0e-5)++failures;
                                }
                                else reference[idx]=v;
                            }
                        // Owner reissues only idle lanes, after dispatch. A
                        // running late job is never reset or overwritten.
                        if(route&&gen+1<loops)
                            for(std::size_t k=0;k<pool.used;++k)
                            {
                                auto& lane=workers.lanes[k];
                                auto& t=pool.tickets[k];
                                const int old=lane.request.load(std::memory_order_relaxed);
                                if(old>=gen+1||lane.complete.load(std::memory_order_acquire)!=old)continue;
                                if(t.captures!=1||t.armed||t.captureRequested){++failures;continue;}
                                lane.request.store(gen+1,std::memory_order_release);
                                ++submitted;
                            }
                        next+=period;
                        std::this_thread::sleep_until(next);
                    }
                    // Drain only after the last measured callback. This is
                    // not a readiness gate on the playback path.
                    const auto drainLimit=Clock::now()+std::chrono::seconds(15);
                    bool drained=false;
                    do
                    {
                        drained=true;
                        for(std::size_t k=0;k<pool.used;++k)
                            if(workers.lanes[k].complete.load(std::memory_order_acquire)!=
                               workers.lanes[k].request.load(std::memory_order_relaxed))drained=false;
                        if(!drained)std::this_thread::sleep_for(std::chrono::microseconds(100));
                    }while(!drained&&Clock::now()<drainLimit);
                    workers.drain();
                    expect(drained);
                    int jobs=0,prepareFailures=0;double workUs=0.0;
                    for(const auto& w:workers.lanes){jobs+=w.jobs;prepareFailures+=w.prepareFailures;workUs+=w.workUs;}
                    h.engine.setPlaylistResetReuseForTests(false);h.transport.stop();
                    int captures=0,hits=0,rejected=0;
                    for(std::size_t k=0;k<pool.used;++k)
                    {
                        auto& t=pool.tickets[k];
                        captures+=t.captures;hits+=t.hits;rejected+=t.rejected;
                        expectEquals(t.captures,1);
                        expect(t.hits>=0&&t.hits<=loops-1);
                        expect(!t.armed&&!t.captureRequested);
                    }
                    expectEquals(failures,0);expect(peak>1.0e-5f);
                    expectEquals(int(pool.used),route?activeCount:0);
                    expectEquals(duplicates,route?activeCount:0);expectEquals(overflow,0);
                    expectEquals(captures,route?activeCount:0);
                    expectEquals(jobs,submitted);
                    expect(submitted<=int(pool.used)*(loops-1));
                    expectEquals(prepareFailures,0);
                    expectEquals(hits,directHits);expectEquals(rejected,directRejects);
                    expectEquals(readyCount,hits+rejected);
                    expectEquals(readyCount+missed,route?activeCount*(loops-1):0);
                    expectEquals(compared,route?callbacks*frames*2:0);
                    expectEquals(startups,activeCount*loops-hits);
                    expect(maxDelta==0.0);
                    logMessage("[PLAYLIST-PARALLEL-CACHED] rate="+juce::String(rate)+" block="+juce::String(frames)
                        +" mode="+juce::String(mode)+" route="+juce::String(route)
                        +" workers="+juce::String(workerCount)+" active="+juce::String(activeCount)
                        +" callbacks="+juce::String(callbacks)+" loops=6 captures="+juce::String(captures)
                        +" submitted="+juce::String(submitted)+" jobs="+juce::String(jobs)
                        +" ready="+juce::String(readyCount)+" missed="+juce::String(missed)
                        +" hits="+juce::String(hits)+" rejected="+juce::String(rejected)
                        +" startups="+juce::String(startups)+" prepare_failures="+juce::String(prepareFailures)
                        +" budget_us="+juce::String(budgetUs,3)+" boundary_overruns="+juce::String(boundaryOverruns)
                        +" overruns="+juce::String(overruns)+" callback_max_us="+juce::String(callbackMaxUs,3)
                        +" boundary_max_us="+juce::String(boundaryMaxUs,3)+" worker_total_us="+juce::String(workUs,3)
                        +" schedule_lag_max_us="+juce::String(scheduleLagMaxUs,3)
                        +" compared="+juce::String(compared)+" max_delta="+juce::String(maxDelta,9)
                        +" failures="+juce::String(failures));
                }
            }
        }
    }
};
static PlaylistParallelCachedDeadlineTests playlistParallelCachedDeadlineTests;

class PlaylistAdaptiveCachedDeadlineTests final : public juce::UnitTest
{
public:
    PlaylistAdaptiveCachedDeadlineTests()
        : juce::UnitTest("playlist.pitch.startup.graph.multiclip.cached.adaptive","APEX.Arrangement") {}
    void runTest() override
    {
        using namespace ArrangementEditor;
        beginTest("Adaptive cached PCM: measured per-lane costs, partition budgets and expired jobs");
        constexpr int tracks=64,maxActive=8,loops=6,loopLength=1536,sourceFrames=65536;
        // Conservative admission, in microseconds. No subtraction of unsigned
        // quantities or reliance on a worker finishing an in-flight job.
        const auto fits=[](double window,double reserve,double committed,double cost) noexcept
        {
            return std::isfinite(window)&&std::isfinite(reserve)&&std::isfinite(committed)&&std::isfinite(cost)
                &&reserve>=0.0&&committed>=0.0&&cost>0.0&&window>reserve
                &&committed<=window-reserve&&cost<=window-reserve-committed;
        };
        expect(fits(10000,1000,3000,6000));
        expect(!fits(10000,1000,3000,6001));
        expect(!fits(1000,1000,0,1));
        expect(!fits(-1,1000,0,1));
        expect(!fits(10000,1000,0,0));
        expect(!fits(10000,1000,-1,1));
        for(int rate:{44100,48000})
        {
        using Pool=AudioEngine::PlaylistPreparedGraphPoolForTests;
        const auto file=writeStereoWav(0.04f,0.05f,sourceFrames,"multiclip_cached_adaptive",true,rate);
        struct Cleanup { juce::File f; ~Cleanup(){f.getParentDirectory().deleteRecursively();} } cleanup{file};
        expect(file.existsAsFile());if(!file.existsAsFile())return;
        for(int frames:{64,128,256})
            for(int mode=0;mode<2;++mode)
            {
                const int blocksPerLoop=loopLength/frames,callbacks=loops*blocksPerLoop;
                const int activeCount=mode==0?4:8;
                std::vector<float> reference(static_cast<std::size_t>(callbacks*frames*2));
                for(int route=0;route<4;++route)
                {
                    EngineHarness h(rate);
                    std::array<AudioClip*,maxActive> active{};
                    for(int k=0;k<tracks;++k)
                    {
                        auto* track=h.addTrack("Multi-clip "+juce::String(k));
                        auto* clip=h.clips.createAudioClip("Multi-clip PCM",file);
                        expect(track&&clip);if(!track||!clip)return;
                        const auto loaded=h.audioFiles.loadForClip(clip->getID(),file,true);
                        expect(loaded.success);if(!loaded.success)return;
                        clip->setTrackID(track->getID());clip->setPlaylistId("main");clip->setPlaylistAudible(true);
                        clip->setStartPosition(0);clip->setLength(sourceFrames);
                        clip->setSourceStartSample(0);clip->setSourceEndSample(sourceFrames);
                        if(k<activeCount)
                        {
                            active[static_cast<std::size_t>(k)]=clip;
                            if((mode+k)%2==0)
                            {
                                clip->setTimePitchMode(DAW::TimePitchModeIds::PitchOnly);
                                clip->setPitchTargetFromUI(2.0f+float(k));
                            }
                            else
                            {
                                clip->setTimePitchMode(DAW::TimePitchModeIds::Stretch);
                                clip->setTimeStretch(1.15f+0.05f*float(k));
                            }
                        }
                    }
                    h.engine.setPlaylistResetReuseForTests(true);
                    h.transport.play();h.processBlocks(20);h.transport.setPosition(0);
                    h.transport.setLoopRange(0,loopLength);h.transport.setLooping(true);
                    juce::AudioBuffer<float> buffer(2,frames);
                    const juce::AudioSourceChannelInfo range(buffer);
                    MasterBusEngine master;master.prepare(rate,512);
                    master.getCeiling().setMode(MasterCeilingCore::Mode::Off);
                    master.getDither().setMode(MasterDitherCore::Mode::Off);
                    ClickStateModel clickState;
                    ClickEngineCore click;click.setSubsystems(&h.transport,&clickState);click.prepare(rate,512);
                    ControlRoomEngine room;room.prepare(rate,512);
                    const auto dispatch=[&]{return PlaylistSegmentedMonitorProof::process(h.engine,master,click,room,range,8);};
                    for(int i=0;i<loopLength/frames;++i)expect(dispatch());
                    Pool pool;
                    const int workerCount=route==0?0:2;
                    const bool adaptive=route>=2;
                    int duplicates=0,overflow=0;
                    if(route)
                    {
                        expect(pool.bind(nullptr,0)==nullptr);
                        expect(pool.configureBudget(activeCount,activeCount,1000,100,100));
                        expectEquals(int(pool.limit()),activeCount);
                        for(std::size_t k=0;k<pool.limit();++k)
                        {
                            auto* t=pool.bind(active[k],0);
                            expect(t!=nullptr);if(!t)return;
                            expect(pool.find(active[k])==t);
                            if(pool.bind(active[k],0)==nullptr)++duplicates;
                            t->standby=std::make_unique<ClipIndependentPitchCore>();
                            t->standby->prepare(rate,512,2);
                            t->input.setSize(2,t->standby->maxInputPreRollSamples()+5120);
                            t->cacheBoundary=true;
                            t->captureRequested=true;
                        }
                        expect(pool.bind(active.back(),0)==nullptr);
                    }
                    using Clock=std::chrono::steady_clock;
                    struct Lane
                    {
                        std::atomic<int> request{0},complete{0};
                        bool prepared=false;
                        int jobs=0,prepareFailures=0;
                        double workUs=0.0,lastUs=0.0;
                    };
                    struct Workers
                    {
                        std::array<Lane,Pool::maxCapacity> lanes{};
                        std::array<std::thread,Pool::maxCapacity> threads{};
                        std::atomic<bool> stop{false};
                        void drain() noexcept
                        {
                            stop.store(true,std::memory_order_release);
                            for(auto& t:threads)if(t.joinable())t.join();
                        }
                        ~Workers(){drain();}
                    } workers;
                    for(int w=0;w<workerCount;++w)
                    {
                        workers.threads[static_cast<std::size_t>(w)]=std::thread([&,w]{
                            while(!workers.stop.load(std::memory_order_acquire))
                            {
                                bool worked=false;
                                // Disjoint static partitions: no shared queue, no
                                // worker touches another lane or the live graph.
                                for(std::size_t k=static_cast<std::size_t>(w);k<pool.used;k+=static_cast<std::size_t>(workerCount))
                                {
                                    auto& lane=workers.lanes[k];
                                    const int gen=lane.request.load(std::memory_order_acquire);
                                    if(gen==lane.complete.load(std::memory_order_relaxed))continue;
                                    auto& t=pool.tickets[k];
                                    const auto start=Clock::now();
                                    t.standby->reset();
                                    lane.prepared=t.prepareCachedBoundaryForTests();
                                    if(!lane.prepared)++lane.prepareFailures;
                                    ++lane.jobs;
                                    lane.lastUs=std::chrono::duration<double,std::micro>(Clock::now()-start).count();
                                    lane.workUs+=lane.lastUs;
                                    lane.complete.store(gen,std::memory_order_release);
                                    worked=true;
                                }
                                if(!worked)std::this_thread::sleep_for(std::chrono::microseconds(100));
                            }
                        });
                    }
                    int compared=0,failures=0,startups=0,submitted=0;
                    int directHits=0,directRejects=0,missed=0,readyCount=0,boundaryOverruns=0,overruns=0;
                    int budgetDeferred=0,expired=0,observed=0;
                    std::array<int,Pool::maxCapacity> observedGeneration{},expiredGeneration{};
                    std::array<double,Pool::maxCapacity> estimate{};
                    estimate.fill(3000.0); // conservative initial guess, not measured
                    double maxEstimate=3000.0;
                    double scheduleLagMaxUs=0.0,callbackMaxUs=0.0;
                    const double budgetUs=frames*1.0e6/rate;
                    const auto period=std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(double(frames)/rate));
                    auto next=Clock::now();
                    double boundaryMaxUs=0.0;
                    double maxDelta=0.0;
                    float peak=0.f;
                    for(int i=0;i<callbacks;++i)
                    {
                        const int gen=i/blocksPerLoop;
                        const bool boundary=i%blocksPerLoop==0&&gen>0;
                        const auto started=Clock::now();
                        scheduleLagMaxUs=std::max(scheduleLagMaxUs,
                            std::chrono::duration<double,std::micro>(started-next).count());
                        if(route&&boundary)
                        {
                            for(std::size_t k=0;k<pool.used;++k)
                            {
                                auto& lane=workers.lanes[k];
                                auto& t=pool.tickets[k];
                                // Nonblocking admission. A missed generation is
                                // never armed later, even if its PCM arrives.
                                if(lane.request.load(std::memory_order_relaxed)==gen&&
                                   lane.complete.load(std::memory_order_acquire)==gen&&lane.prepared)
                                {t.armed=true;++readyCount;}
                                else ++missed;
                            }
                        }
                        const auto pos=h.transport.getPosition();
                        AudioEngine::PlaylistGraphProfileForTests profile;
                        if(route){profile.preparedPool=&pool;profile.directCachedPCM=true;}
                        h.engine.setPlaylistGraphProfileForTests(&profile);
                        const bool ok=dispatch();
                        const auto elapsed=std::chrono::duration<double,std::micro>(Clock::now()-started).count();
                        h.engine.setPlaylistGraphProfileForTests(nullptr);
                        callbackMaxUs=std::max(callbackMaxUs,elapsed);
                        if(elapsed>budgetUs)++overruns;
                        if(boundary){boundaryMaxUs=std::max(boundaryMaxUs,elapsed);if(elapsed>budgetUs)++boundaryOverruns;}
                        directHits+=profile.directCachedHits;directRejects+=profile.directCachedRejects;
                        if(!ok||h.transport.getPosition()!=(pos+frames)%loopLength)++failures;
                        startups+=profile.startupCalls;
                        for(int ch=0;ch<2;++ch)
                            for(int j=0;j<frames;++j)
                            {
                                const auto v=buffer.getSample(ch,j);
                                const auto idx=static_cast<std::size_t>((i*2+ch)*frames+j);
                                if(!std::isfinite(v)){++failures;continue;}
                                peak=std::max(peak,std::abs(v));
                                if(route)
                                {
                                    ++compared;
                                    const auto delta=std::abs(double(v)-double(reference[idx]));
                                    maxDelta=std::max(maxDelta,delta);
                                    if(delta>1.0e-5)++failures;
                                }
                                else reference[idx]=v;
                            }
                        // Learn only after acquire of the completed generation;
                        // owner-side estimates are never read or written by workers.
                        if(route)
                        {
                            std::array<double,Pool::maxCapacity> committed{};
                            for(std::size_t k=0;k<pool.used;++k)
                            {
                                auto& lane=workers.lanes[k];
                                const int old=lane.request.load(std::memory_order_relaxed);
                                const int done=lane.complete.load(std::memory_order_acquire);
                                if(done==old&&done>observedGeneration[k])
                                {
                                    observedGeneration[k]=done;++observed;
                                    // Retain a high-water estimate with a 50% guard.
                                    estimate[k]=std::max(estimate[k],lane.lastUs*1.5);
                                    maxEstimate=std::max(maxEstimate,estimate[k]);
                                }
                                if(done!=old)committed[k%static_cast<std::size_t>(workerCount)]+=estimate[k];
                            }
                            if(gen+1<loops)
                            {
                                const auto due=next+period*(blocksPerLoop-i%blocksPerLoop);
                                const double window=std::chrono::duration<double,std::micro>(due-Clock::now()).count();
                                const double reserve=budgetUs*(route==3?2.0:1.0)+250.0;
                                for(std::size_t k=0;k<pool.used;++k)
                                {
                                    auto& lane=workers.lanes[k];
                                    auto& t=pool.tickets[k];
                                    const int old=lane.request.load(std::memory_order_relaxed);
                                    if(old>=gen+1||lane.complete.load(std::memory_order_acquire)!=old)continue;
                                    if(t.captures!=1||t.armed||t.captureRequested){++failures;continue;}
                                    const auto partition=k%static_cast<std::size_t>(workerCount);
                                    if(adaptive&&window<=reserve)
                                    {
                                        if(expiredGeneration[k]!=gen+1){expiredGeneration[k]=gen+1;++expired;}
                                        continue;
                                    }
                                    if(adaptive&&!fits(window,reserve,committed[partition],estimate[k]))
                                    {++budgetDeferred;continue;}
                                    committed[partition]+=estimate[k];
                                    lane.request.store(gen+1,std::memory_order_release);
                                    ++submitted;
                                }
                            }
                        }
                        next+=period;
                        std::this_thread::sleep_until(next);
                    }
                    // Drain only after the last measured callback. This is
                    // not a readiness gate on the playback path.
                    const auto drainLimit=Clock::now()+std::chrono::seconds(15);
                    bool drained=false;
                    do
                    {
                        drained=true;
                        for(std::size_t k=0;k<pool.used;++k)
                            if(workers.lanes[k].complete.load(std::memory_order_acquire)!=
                               workers.lanes[k].request.load(std::memory_order_relaxed))drained=false;
                        if(!drained)std::this_thread::sleep_for(std::chrono::microseconds(100));
                    }while(!drained&&Clock::now()<drainLimit);
                    workers.drain();
                    expect(drained);
                    int jobs=0,prepareFailures=0;double workUs=0.0;
                    for(const auto& w:workers.lanes){jobs+=w.jobs;prepareFailures+=w.prepareFailures;workUs+=w.workUs;}
                    h.engine.setPlaylistResetReuseForTests(false);h.transport.stop();
                    int captures=0,hits=0,rejected=0;
                    for(std::size_t k=0;k<pool.used;++k)
                    {
                        auto& t=pool.tickets[k];
                        captures+=t.captures;hits+=t.hits;rejected+=t.rejected;
                        expectEquals(t.captures,1);
                        expect(t.hits>=0&&t.hits<=loops-1);
                        expect(!t.armed&&!t.captureRequested);
                    }
                    expectEquals(failures,0);expect(peak>1.0e-5f);
                    expectEquals(int(pool.used),route?activeCount:0);
                    expectEquals(duplicates,route?activeCount:0);expectEquals(overflow,0);
                    expectEquals(captures,route?activeCount:0);
                    expectEquals(jobs,submitted);
                    expect(submitted<=int(pool.used)*(loops-1));
                    expectEquals(prepareFailures,0);
                    expect(observed<=jobs);expect(expired<=int(pool.used)*(loops-1));
                    if(!adaptive){expectEquals(budgetDeferred,0);expectEquals(expired,0);}
                    expectEquals(hits,directHits);expectEquals(rejected,directRejects);
                    expectEquals(readyCount,hits+rejected);
                    expectEquals(readyCount+missed,route?activeCount*(loops-1):0);
                    expectEquals(compared,route?callbacks*frames*2:0);
                    expectEquals(startups,activeCount*loops-hits);
                    expect(maxDelta==0.0);
                    logMessage("[PLAYLIST-ADAPTIVE-CACHED] rate="+juce::String(rate)+" block="+juce::String(frames)
                        +" mode="+juce::String(mode)+" route="+juce::String(route)
                        +" workers="+juce::String(workerCount)+" active="+juce::String(activeCount)
                        +" adaptive="+juce::String(int(adaptive))+" observed="+juce::String(observed)
                        +" deferred="+juce::String(budgetDeferred)+" expired="+juce::String(expired)
                        +" estimate_max_us="+juce::String(maxEstimate,3)
                        +" callbacks="+juce::String(callbacks)+" loops=6 captures="+juce::String(captures)
                        +" submitted="+juce::String(submitted)+" jobs="+juce::String(jobs)
                        +" ready="+juce::String(readyCount)+" missed="+juce::String(missed)
                        +" hits="+juce::String(hits)+" rejected="+juce::String(rejected)
                        +" startups="+juce::String(startups)+" prepare_failures="+juce::String(prepareFailures)
                        +" budget_us="+juce::String(budgetUs,3)+" boundary_overruns="+juce::String(boundaryOverruns)
                        +" overruns="+juce::String(overruns)+" callback_max_us="+juce::String(callbackMaxUs,3)
                        +" boundary_max_us="+juce::String(boundaryMaxUs,3)+" worker_total_us="+juce::String(workUs,3)
                        +" schedule_lag_max_us="+juce::String(scheduleLagMaxUs,3)
                        +" compared="+juce::String(compared)+" max_delta="+juce::String(maxDelta,9)
                        +" failures="+juce::String(failures));
                }
            }
        }
    }
};
static PlaylistAdaptiveCachedDeadlineTests playlistAdaptiveCachedDeadlineTests;

class PlaylistUltraCachedStressTests final : public juce::UnitTest
{
public:
    PlaylistUltraCachedStressTests()
        : juce::UnitTest("playlist.pitch.startup.graph.multiclip.cached.ultra.stress","APEX.Arrangement") {}
    void runTest() override
    {
        using namespace ArrangementEditor;
        beginTest("Ultra cached stress: full owner service and absolute deadlines over 24 loops");
        constexpr int tracks=64,maxActive=8,loops=24,loopLength=1536,sourceFrames=65536;
        // Conservative admission, in microseconds. No subtraction of unsigned
        // quantities or reliance on a worker finishing an in-flight job.
        const auto fits=[](double window,double reserve,double committed,double cost) noexcept
        {
            return std::isfinite(window)&&std::isfinite(reserve)&&std::isfinite(committed)&&std::isfinite(cost)
                &&reserve>=0.0&&committed>=0.0&&cost>0.0&&window>reserve
                &&committed<=window-reserve&&cost<=window-reserve-committed;
        };
        expect(fits(10000,1000,3000,6000));
        expect(!fits(10000,1000,3000,6001));
        expect(!fits(1000,1000,0,1));
        expect(!fits(-1,1000,0,1));
        expect(!fits(10000,1000,0,0));
        expect(!fits(10000,1000,-1,1));
        for(int rate:{44100,48000})
        {
        using Pool=AudioEngine::PlaylistPreparedGraphPoolForTests;
        const auto file=writeStereoWav(0.004f,0.005f,sourceFrames,"multiclip_cached_ultra",true,rate);
        struct Cleanup { juce::File f; ~Cleanup(){f.getParentDirectory().deleteRecursively();} } cleanup{file};
        expect(file.existsAsFile());if(!file.existsAsFile())return;
        for(int frames:{64,128,256})
            for(int mode=0;mode<2;++mode)
            {
                const int blocksPerLoop=loopLength/frames,callbacks=loops*blocksPerLoop;
                const int activeCount=mode==0?4:8;
                std::vector<float> reference(static_cast<std::size_t>(callbacks*frames*2));
                for(int route=0;route<4;++route)
                {
                    EngineHarness h(rate);
                    std::array<AudioClip*,maxActive> active{};
                    for(int k=0;k<tracks;++k)
                    {
                        auto* track=h.addTrack("Multi-clip "+juce::String(k));
                        auto* clip=h.clips.createAudioClip("Multi-clip PCM",file);
                        expect(track&&clip);if(!track||!clip)return;
                        const auto loaded=h.audioFiles.loadForClip(clip->getID(),file,true);
                        expect(loaded.success);if(!loaded.success)return;
                        clip->setTrackID(track->getID());clip->setPlaylistId("main");clip->setPlaylistAudible(true);
                        clip->setStartPosition(0);clip->setLength(sourceFrames);
                        clip->setSourceStartSample(0);clip->setSourceEndSample(sourceFrames);
                        if(k<activeCount)
                        {
                            active[static_cast<std::size_t>(k)]=clip;
                            if((mode+k)%2==0)
                            {
                                clip->setTimePitchMode(DAW::TimePitchModeIds::PitchOnly);
                                clip->setPitchTargetFromUI(2.0f+float(k));
                            }
                            else
                            {
                                clip->setTimePitchMode(DAW::TimePitchModeIds::Stretch);
                                clip->setTimeStretch(1.15f+0.05f*float(k));
                            }
                        }
                    }
                    h.engine.setPlaylistResetReuseForTests(true);
                    h.transport.play();h.processBlocks(20);h.transport.setPosition(0);
                    h.transport.setLoopRange(0,loopLength);h.transport.setLooping(true);
                    juce::AudioBuffer<float> buffer(2,frames);
                    const juce::AudioSourceChannelInfo range(buffer);
                    MasterBusEngine master;master.prepare(rate,512);
                    master.getCeiling().setMode(MasterCeilingCore::Mode::Off);
                    master.getDither().setMode(MasterDitherCore::Mode::Off);
                    ClickStateModel clickState;
                    ClickEngineCore click;click.setSubsystems(&h.transport,&clickState);click.prepare(rate,512);
                    ControlRoomEngine room;room.prepare(rate,512);
                    const auto dispatch=[&]{return PlaylistSegmentedMonitorProof::process(h.engine,master,click,room,range,8);};
                    for(int i=0;i<loopLength/frames;++i)expect(dispatch());
                    Pool pool;
                    const int workerCount=route==0?0:route==3?activeCount:2;
                    const bool adaptive=route>=2;
                    int duplicates=0,overflow=0;
                    if(route)
                    {
                        expect(pool.bind(nullptr,0)==nullptr);
                        expect(pool.configureBudget(activeCount,activeCount,1000,100,100));
                        expectEquals(int(pool.limit()),activeCount);
                        for(std::size_t k=0;k<pool.limit();++k)
                        {
                            auto* t=pool.bind(active[k],0);
                            expect(t!=nullptr);if(!t)return;
                            expect(pool.find(active[k])==t);
                            if(pool.bind(active[k],0)==nullptr)++duplicates;
                            t->standby=std::make_unique<ClipIndependentPitchCore>();
                            t->standby->prepare(rate,512,2);
                            t->input.setSize(2,t->standby->maxInputPreRollSamples()+5120);
                            t->cacheBoundary=true;
                            t->captureRequested=true;
                        }
                        expect(pool.bind(active.back(),0)==nullptr);
                    }
                    using Clock=std::chrono::steady_clock;
                    struct Lane
                    {
                        std::atomic<int> request{0},complete{0};
                        bool prepared=false;
                        int jobs=0,prepareFailures=0;
                        double workUs=0.0,lastUs=0.0;
                    };
                    struct Workers
                    {
                        std::array<Lane,Pool::maxCapacity> lanes{};
                        std::array<std::thread,Pool::maxCapacity> threads{};
                        std::atomic<bool> stop{false};
                        void drain() noexcept
                        {
                            stop.store(true,std::memory_order_release);
                            for(auto& t:threads)if(t.joinable())t.join();
                        }
                        ~Workers(){drain();}
                    } workers;
                    for(int w=0;w<workerCount;++w)
                    {
                        workers.threads[static_cast<std::size_t>(w)]=std::thread([&,w]{
                            while(!workers.stop.load(std::memory_order_acquire))
                            {
                                bool worked=false;
                                // Disjoint static partitions: no shared queue, no
                                // worker touches another lane or the live graph.
                                for(std::size_t k=static_cast<std::size_t>(w);k<pool.used;k+=static_cast<std::size_t>(workerCount))
                                {
                                    auto& lane=workers.lanes[k];
                                    const int gen=lane.request.load(std::memory_order_acquire);
                                    if(gen==lane.complete.load(std::memory_order_relaxed))continue;
                                    auto& t=pool.tickets[k];
                                    const auto start=Clock::now();
                                    t.standby->reset();
                                    lane.prepared=t.prepareCachedBoundaryForTests();
                                    if(!lane.prepared)++lane.prepareFailures;
                                    ++lane.jobs;
                                    lane.lastUs=std::chrono::duration<double,std::micro>(Clock::now()-start).count();
                                    lane.workUs+=lane.lastUs;
                                    lane.complete.store(gen,std::memory_order_release);
                                    worked=true;
                                }
                                if(!worked)std::this_thread::sleep_for(std::chrono::microseconds(100));
                            }
                        });
                    }
                    int compared=0,failures=0,startups=0,submitted=0;
                    int directHits=0,directRejects=0,missed=0,readyCount=0,boundaryOverruns=0,overruns=0;
                    int budgetDeferred=0,expired=0,observed=0;
                    std::array<int,Pool::maxCapacity> observedGeneration{},expiredGeneration{};
                    std::array<double,Pool::maxCapacity> estimate{};
                    estimate.fill(3000.0); // conservative initial guess, not measured
                    double maxEstimate=3000.0;
                    double scheduleLagMaxUs=0.0,callbackMaxUs=0.0,ownerMaxUs=0.0,schedulerMaxUs=0.0;
                    int ownerOverruns=0,absoluteMisses=0,boundaryAbsoluteMisses=0,steadyAbsoluteMisses=0;
                    int consecutiveMisses=0,maxConsecutiveMisses=0;
                    std::vector<double> ownerTimes(static_cast<std::size_t>(callbacks),0.0);
                    const double budgetUs=frames*1.0e6/rate;
                    const auto period=std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(double(frames)/rate));
                    const auto paceStart=Clock::now();
                    auto next=paceStart;
                    double boundaryMaxUs=0.0;
                    double maxDelta=0.0;
                    float peak=0.f;
                    for(int i=0;i<callbacks;++i)
                    {
                        const int gen=i/blocksPerLoop;
                        const bool boundary=i%blocksPerLoop==0&&gen>0;
                        const auto started=Clock::now();
                        scheduleLagMaxUs=std::max(scheduleLagMaxUs,
                            std::chrono::duration<double,std::micro>(started-next).count());
                        if(route&&boundary)
                        {
                            for(std::size_t k=0;k<pool.used;++k)
                            {
                                auto& lane=workers.lanes[k];
                                auto& t=pool.tickets[k];
                                // Nonblocking admission. A missed generation is
                                // never armed later, even if its PCM arrives.
                                if(lane.request.load(std::memory_order_relaxed)==gen&&
                                   lane.complete.load(std::memory_order_acquire)==gen&&lane.prepared)
                                {t.armed=true;++readyCount;}
                                else ++missed;
                            }
                        }
                        const auto pos=h.transport.getPosition();
                        AudioEngine::PlaylistGraphProfileForTests profile;
                        if(route){profile.preparedPool=&pool;profile.directCachedPCM=true;}
                        h.engine.setPlaylistGraphProfileForTests(&profile);
                        const bool ok=dispatch();
                        const auto elapsed=std::chrono::duration<double,std::micro>(Clock::now()-started).count();
                        h.engine.setPlaylistGraphProfileForTests(nullptr);
                        callbackMaxUs=std::max(callbackMaxUs,elapsed);
                        if(elapsed>budgetUs)++overruns;
                        if(boundary){boundaryMaxUs=std::max(boundaryMaxUs,elapsed);if(elapsed>budgetUs)++boundaryOverruns;}
                        directHits+=profile.directCachedHits;directRejects+=profile.directCachedRejects;
                        if(!ok||h.transport.getPosition()!=(pos+frames)%loopLength)++failures;
                        startups+=profile.startupCalls;
                        const auto schedulerStart=Clock::now();
                        // Learn only after acquire of the completed generation;
                        // owner-side estimates are never read or written by workers.
                        if(route)
                        {
                            std::array<double,Pool::maxCapacity> committed{};
                            for(std::size_t k=0;k<pool.used;++k)
                            {
                                auto& lane=workers.lanes[k];
                                const int old=lane.request.load(std::memory_order_relaxed);
                                const int done=lane.complete.load(std::memory_order_acquire);
                                if(done==old&&done>observedGeneration[k])
                                {
                                    observedGeneration[k]=done;++observed;
                                    // Retain a high-water estimate with a 50% guard.
                                    estimate[k]=std::max(estimate[k],lane.lastUs*1.5);
                                    maxEstimate=std::max(maxEstimate,estimate[k]);
                                }
                                if(done!=old)committed[k%static_cast<std::size_t>(workerCount)]+=estimate[k];
                            }
                            if(gen+1<loops)
                            {
                                const auto due=next+period*(blocksPerLoop-i%blocksPerLoop);
                                const double window=std::chrono::duration<double,std::micro>(due-Clock::now()).count();
                                const double reserve=budgetUs*(route==3?2.0:1.0)+250.0;
                                for(std::size_t k=0;k<pool.used;++k)
                                {
                                    auto& lane=workers.lanes[k];
                                    auto& t=pool.tickets[k];
                                    const int old=lane.request.load(std::memory_order_relaxed);
                                    if(old>=gen+1||lane.complete.load(std::memory_order_acquire)!=old)continue;
                                    if(t.captures!=1||t.armed||t.captureRequested){++failures;continue;}
                                    const auto partition=k%static_cast<std::size_t>(workerCount);
                                    if(adaptive&&window<=reserve)
                                    {
                                        if(expiredGeneration[k]!=gen+1){expiredGeneration[k]=gen+1;++expired;}
                                        continue;
                                    }
                                    if(adaptive&&!fits(window,reserve,committed[partition],estimate[k]))
                                    {++budgetDeferred;continue;}
                                    committed[partition]+=estimate[k];
                                    lane.request.store(gen+1,std::memory_order_release);
                                    ++submitted;
                                }
                            }
                        }
                        const auto finished=Clock::now();
                        const double ownerUs=std::chrono::duration<double,std::micro>(finished-started).count();
                        const double schedulerUs=std::chrono::duration<double,std::micro>(finished-schedulerStart).count();
                        ownerTimes[static_cast<std::size_t>(i)]=ownerUs;
                        ownerMaxUs=std::max(ownerMaxUs,ownerUs);
                        schedulerMaxUs=std::max(schedulerMaxUs,schedulerUs);
                        if(ownerUs>budgetUs)++ownerOverruns;
                        if(finished>next+period)
                        {
                            ++absoluteMisses;++consecutiveMisses;
                            maxConsecutiveMisses=std::max(maxConsecutiveMisses,consecutiveMisses);
                            if(boundary)++boundaryAbsoluteMisses;else ++steadyAbsoluteMisses;
                        }
                        else consecutiveMisses=0;
                        // Oracle reads are deliberately excluded from owner service,
                        // but their elapsed time can affect the next paced arrival.
                        for(int ch=0;ch<2;++ch)
                            for(int j=0;j<frames;++j)
                            {
                                const auto v=buffer.getSample(ch,j);
                                const auto idx=static_cast<std::size_t>((i*2+ch)*frames+j);
                                if(!std::isfinite(v)){++failures;continue;}
                                peak=std::max(peak,std::abs(v));
                                if(route)
                                {
                                    ++compared;
                                    const auto delta=std::abs(double(v)-double(reference[idx]));
                                    maxDelta=std::max(maxDelta,delta);
                                    if(delta>1.0e-5)++failures;
                                }
                                else reference[idx]=v;
                            }
                        next+=period;
                        std::this_thread::sleep_until(next);
                    }
                    const double elapsedPacedUs=std::chrono::duration<double,std::micro>(Clock::now()-paceStart).count();
                    const double periodUs=std::chrono::duration<double,std::micro>(period).count();
                    expect(period>Clock::duration::zero());
                    expect(elapsedPacedUs+1.0>=periodUs*callbacks);
                    std::sort(ownerTimes.begin(),ownerTimes.end());
                    const double ownerP99=ownerTimes[static_cast<std::size_t>((99*callbacks+99)/100-1)];
                    // Drain only after the last measured callback. This is
                    // not a readiness gate on the playback path.
                    const auto drainLimit=Clock::now()+std::chrono::seconds(15);
                    bool drained=false;
                    do
                    {
                        drained=true;
                        for(std::size_t k=0;k<pool.used;++k)
                            if(workers.lanes[k].complete.load(std::memory_order_acquire)!=
                               workers.lanes[k].request.load(std::memory_order_relaxed))drained=false;
                        if(!drained)std::this_thread::sleep_for(std::chrono::microseconds(100));
                    }while(!drained&&Clock::now()<drainLimit);
                    workers.drain();
                    expect(drained);
                    int jobs=0,prepareFailures=0;double workUs=0.0;
                    for(const auto& w:workers.lanes){jobs+=w.jobs;prepareFailures+=w.prepareFailures;workUs+=w.workUs;}
                    h.engine.setPlaylistResetReuseForTests(false);h.transport.stop();
                    int captures=0,hits=0,rejected=0;
                    for(std::size_t k=0;k<pool.used;++k)
                    {
                        auto& t=pool.tickets[k];
                        captures+=t.captures;hits+=t.hits;rejected+=t.rejected;
                        expectEquals(t.captures,1);
                        expect(t.hits>=0&&t.hits<=loops-1);
                        expect(!t.armed&&!t.captureRequested);
                    }
                    expectEquals(failures,0);expect(peak>1.0e-5f&&peak<1.0f);
                    expectEquals(boundaryAbsoluteMisses+steadyAbsoluteMisses,absoluteMisses);
                    expect(ownerOverruns>=overruns&&absoluteMisses>=ownerOverruns);
                    expect(ownerP99<=ownerMaxUs&&maxConsecutiveMisses<=absoluteMisses);
                    expectEquals(int(pool.used),route?activeCount:0);
                    expectEquals(duplicates,route?activeCount:0);expectEquals(overflow,0);
                    expectEquals(captures,route?activeCount:0);
                    expectEquals(jobs,submitted);
                    expect(submitted<=int(pool.used)*(loops-1));
                    expectEquals(prepareFailures,0);
                    expect(observed<=jobs);expect(expired<=int(pool.used)*(loops-1));
                    if(!adaptive){expectEquals(budgetDeferred,0);expectEquals(expired,0);}
                    expectEquals(hits,directHits);expectEquals(rejected,directRejects);
                    expectEquals(readyCount,hits+rejected);
                    expectEquals(readyCount+missed,route?activeCount*(loops-1):0);
                    expectEquals(compared,route?callbacks*frames*2:0);
                    expectEquals(startups,activeCount*loops-hits);
                    expect(maxDelta==0.0);
                    logMessage("[PLAYLIST-ULTRA-CACHED] rate="+juce::String(rate)+" block="+juce::String(frames)
                        +" mode="+juce::String(mode)+" route="+juce::String(route)
                        +" workers="+juce::String(workerCount)+" active="+juce::String(activeCount)
                        +" adaptive="+juce::String(int(adaptive))+" observed="+juce::String(observed)
                        +" deferred="+juce::String(budgetDeferred)+" expired="+juce::String(expired)
                        +" estimate_max_us="+juce::String(maxEstimate,3)
                        +" callbacks="+juce::String(callbacks)+" loops=24 captures="+juce::String(captures)
                        +" submitted="+juce::String(submitted)+" jobs="+juce::String(jobs)
                        +" ready="+juce::String(readyCount)+" missed="+juce::String(missed)
                        +" hits="+juce::String(hits)+" rejected="+juce::String(rejected)
                        +" startups="+juce::String(startups)+" prepare_failures="+juce::String(prepareFailures)
                        +" budget_us="+juce::String(budgetUs,3)+" boundary_overruns="+juce::String(boundaryOverruns)
                        +" overruns="+juce::String(overruns)+" callback_max_us="+juce::String(callbackMaxUs,3)
                        +" boundary_max_us="+juce::String(boundaryMaxUs,3)+" worker_total_us="+juce::String(workUs,3)
                        +" schedule_lag_max_us="+juce::String(scheduleLagMaxUs,3)
                        +" owner_max_us="+juce::String(ownerMaxUs,3)+" owner_p99_us="+juce::String(ownerP99,3)
                        +" scheduler_max_us="+juce::String(schedulerMaxUs,3)
                        +" owner_overruns="+juce::String(ownerOverruns)+" absolute_misses="+juce::String(absoluteMisses)
                        +" boundary_misses="+juce::String(boundaryAbsoluteMisses)+" steady_misses="+juce::String(steadyAbsoluteMisses)
                        +" max_consecutive_misses="+juce::String(maxConsecutiveMisses)
                        +" elapsed_paced_us="+juce::String(elapsedPacedUs,3)
                        +" compared="+juce::String(compared)+" max_delta="+juce::String(maxDelta,9)
                        +" failures="+juce::String(failures));
                }
            }
        }
    }
};
static PlaylistUltraCachedStressTests playlistUltraCachedStressTests;

class PlaylistAbsoluteFallbackDeadlineTests final : public juce::UnitTest
{
public:
    PlaylistAbsoluteFallbackDeadlineTests()
        : juce::UnitTest("playlist.pitch.startup.graph.multiclip.cached.absolute.fallback","APEX.Arrangement") {}
    void runTest() override
    {
        using namespace ArrangementEditor;
        beginTest("Absolute deadlines with deliberately withheld direct PCM: native, natural, one-lane and all-lane fallback");
        constexpr int tracks=64,maxActive=8,loops=24,loopLength=1536,sourceFrames=65536;
        // Conservative admission, in microseconds. No subtraction of unsigned
        // quantities or reliance on a worker finishing an in-flight job.
        const auto fits=[](double window,double reserve,double committed,double cost) noexcept
        {
            return std::isfinite(window)&&std::isfinite(reserve)&&std::isfinite(committed)&&std::isfinite(cost)
                &&reserve>=0.0&&committed>=0.0&&cost>0.0&&window>reserve
                &&committed<=window-reserve&&cost<=window-reserve-committed;
        };
        expect(fits(10000,1000,3000,6000));
        expect(!fits(10000,1000,3000,6001));
        expect(!fits(1000,1000,0,1));
        expect(!fits(-1,1000,0,1));
        expect(!fits(10000,1000,0,0));
        expect(!fits(10000,1000,-1,1));
        for(int rate:{44100,48000})
        {
        using Pool=AudioEngine::PlaylistPreparedGraphPoolForTests;
        const auto file=writeStereoWav(0.004f,0.005f,sourceFrames,"multiclip_cached_absolute_fallback",true,rate);
        struct Cleanup { juce::File f; ~Cleanup(){f.getParentDirectory().deleteRecursively();} } cleanup{file};
        expect(file.existsAsFile());if(!file.existsAsFile())return;
        for(int frames:{64,128,256})
            for(int mode=0;mode<2;++mode)
            {
                const int blocksPerLoop=loopLength/frames,callbacks=loops*blocksPerLoop;
                const int activeCount=mode==0?4:8;
                std::vector<float> reference(static_cast<std::size_t>(callbacks*frames*2));
                // Routes 4/5 repeat forced single/all-lane refusal with native DSP candidates.
                for(int route=0;route<8;++route)
                {
                    EngineHarness h(rate);
                    std::array<AudioClip*,maxActive> active{};
                    for(int k=0;k<tracks;++k)
                    {
                        auto* track=h.addTrack("Multi-clip "+juce::String(k));
                        auto* clip=h.clips.createAudioClip("Multi-clip PCM",file);
                        expect(track&&clip);if(!track||!clip)return;
                        const auto loaded=h.audioFiles.loadForClip(clip->getID(),file,true);
                        expect(loaded.success);if(!loaded.success)return;
                        clip->setTrackID(track->getID());clip->setPlaylistId("main");clip->setPlaylistAudible(true);
                        clip->setStartPosition(0);clip->setLength(sourceFrames);
                        clip->setSourceStartSample(0);clip->setSourceEndSample(sourceFrames);
                        if(k<activeCount)
                        {
                            active[static_cast<std::size_t>(k)]=clip;
                            if((mode+k)%2==0)
                            {
                                clip->setTimePitchMode(DAW::TimePitchModeIds::PitchOnly);
                                clip->setPitchTargetFromUI(2.0f+float(k));
                            }
                            else
                            {
                                clip->setTimePitchMode(DAW::TimePitchModeIds::Stretch);
                                clip->setTimeStretch(1.15f+0.05f*float(k));
                            }
                        }
                    }
                    h.engine.setPlaylistResetReuseForTests(true);
                    h.transport.play();h.processBlocks(20);h.transport.setPosition(0);
                    h.transport.setLoopRange(0,loopLength);h.transport.setLooping(true);
                    juce::AudioBuffer<float> buffer(2,frames);
                    const juce::AudioSourceChannelInfo range(buffer);
                    MasterBusEngine master;master.prepare(rate,512);
                    master.getCeiling().setMode(MasterCeilingCore::Mode::Off);
                    master.getDither().setMode(MasterDitherCore::Mode::Off);
                    ClickStateModel clickState;
                    ClickEngineCore click;click.setSubsystems(&h.transport,&clickState);click.prepare(rate,512);
                    ControlRoomEngine room;room.prepare(rate,512);
                    const auto dispatch=[&]{return PlaylistSegmentedMonitorProof::process(h.engine,master,click,room,range,8);};
                    for(int i=0;i<loopLength/frames;++i)expect(dispatch());
                    Pool pool;
                    const int workerCount=route==0?0:2;
                    const bool adaptive=route!=0;
                    const bool optimizeNative=route>=4;
                    int duplicates=0,overflow=0;
                    if(route)
                    {
                        expect(pool.bind(nullptr,0)==nullptr);
                        expect(pool.configureBudget(activeCount,activeCount,1000,100,100));
                        expectEquals(int(pool.limit()),activeCount);
                        for(std::size_t k=0;k<pool.limit();++k)
                        {
                            auto* t=pool.bind(active[k],0);
                            expect(t!=nullptr);if(!t)return;
                            expect(pool.find(active[k])==t);
                            if(pool.bind(active[k],0)==nullptr)++duplicates;
                            t->standby=std::make_unique<ClipIndependentPitchCore>();
                            t->standby->prepare(rate,512,2);
                            t->input.setSize(2,t->standby->maxInputPreRollSamples()+5120);
                            t->cacheBoundary=true;
                            t->captureRequested=true;
                        }
                        expect(pool.bind(active.back(),0)==nullptr);
                    }
                    using Clock=std::chrono::steady_clock;
                    struct Lane
                    {
                        std::atomic<int> request{0},complete{0};
                        bool prepared=false;
                        int jobs=0,prepareFailures=0;
                        double workUs=0.0,lastUs=0.0;
                    };
                    struct Workers
                    {
                        std::array<Lane,Pool::maxCapacity> lanes{};
                        std::array<std::thread,Pool::maxCapacity> threads{};
                        std::atomic<bool> stop{false};
                        void drain() noexcept
                        {
                            stop.store(true,std::memory_order_release);
                            for(auto& t:threads)if(t.joinable())t.join();
                        }
                        ~Workers(){drain();}
                    } workers;
                    for(int w=0;w<workerCount;++w)
                    {
                        workers.threads[static_cast<std::size_t>(w)]=std::thread([&,w]{
                            while(!workers.stop.load(std::memory_order_acquire))
                            {
                                bool worked=false;
                                // Disjoint static partitions: no shared queue, no
                                // worker touches another lane or the live graph.
                                for(std::size_t k=static_cast<std::size_t>(w);k<pool.used;k+=static_cast<std::size_t>(workerCount))
                                {
                                    auto& lane=workers.lanes[k];
                                    const int gen=lane.request.load(std::memory_order_acquire);
                                    if(gen==lane.complete.load(std::memory_order_relaxed))continue;
                                    auto& t=pool.tickets[k];
                                    const auto start=Clock::now();
                                    t.standby->reset();
                                    lane.prepared=t.prepareCachedBoundaryForTests();
                                    if(!lane.prepared)++lane.prepareFailures;
                                    ++lane.jobs;
                                    lane.lastUs=std::chrono::duration<double,std::micro>(Clock::now()-start).count();
                                    lane.workUs+=lane.lastUs;
                                    lane.complete.store(gen,std::memory_order_release);
                                    worked=true;
                                }
                                if(!worked)std::this_thread::sleep_for(std::chrono::microseconds(100));
                            }
                        });
                    }
                    int compared=0,failures=0,startups=0,submitted=0;
                    int directHits=0,directRejects=0,missed=0,readyCount=0,boundaryOverruns=0,overruns=0;
                    int budgetDeferred=0,expired=0,observed=0;
                    int admissionWindows=0,admissionCandidates=0,admissionSkipped=0;
                    int sortedWindows=0,expiredSortBypasses=0;
                    int forced=0,forcedReady=0,naturalMisses=0,forcedBlocks=0;
                    int forcedOwnerOverruns=0,forcedAbsoluteMisses=0;
                    int nativeDirect=0,nativeBuffered=0,forcedNativeDirect=0,forcedStartups=0;
                    int64_t forcedStartupTicks=0;
                    double forcedOwnerMaxUs=0.0;
                    std::array<int,Pool::maxCapacity> observedGeneration{},expiredGeneration{};
                    std::array<double,Pool::maxCapacity> estimate{};
                    estimate.fill(3000.0); // conservative initial guess, not measured
                    double maxEstimate=3000.0;
                    double scheduleLagMaxUs=0.0,callbackMaxUs=0.0,ownerMaxUs=0.0,schedulerMaxUs=0.0;
                    int ownerOverruns=0,absoluteMisses=0,boundaryAbsoluteMisses=0,steadyAbsoluteMisses=0;
                    int consecutiveMisses=0,maxConsecutiveMisses=0;
                    std::vector<double> ownerTimes(static_cast<std::size_t>(callbacks),0.0);
                    std::vector<double> schedulerTimes(static_cast<std::size_t>(callbacks),0.0);
                    const double budgetUs=frames*1.0e6/rate;
                    const auto period=std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(double(frames)/rate));
                    const auto paceStart=Clock::now();
                    auto next=paceStart;
                    double boundaryMaxUs=0.0;
                    double maxDelta=0.0;
                    float peak=0.f;
                    for(int i=0;i<callbacks;++i)
                    {
                        const int gen=i/blocksPerLoop;
                        const bool boundary=i%blocksPerLoop==0&&gen>0;
                        const bool forcedBoundary=boundary&&route>=2&&gen%2==0;
                        if(forcedBoundary)++forcedBlocks;
                        const auto started=Clock::now();
                        scheduleLagMaxUs=std::max(scheduleLagMaxUs,
                            std::chrono::duration<double,std::micro>(started-next).count());
                        if(route&&boundary)
                        {
                            for(std::size_t k=0;k<pool.used;++k)
                            {
                                auto& lane=workers.lanes[k];
                                auto& t=pool.tickets[k];
                                // Nonblocking admission. A missed generation is
                                // never armed later, even if its PCM arrives.
                                const bool ready=lane.request.load(std::memory_order_relaxed)==gen&&
                                   lane.complete.load(std::memory_order_acquire)==gen&&lane.prepared;
                                // Inject a refusal at the owner admission boundary.
                                // Never mutate a worker-owned payload or wait for it.
                                const bool withhold=forcedBoundary&&(route==3||route==5||route==7||k==pool.used-1);
                                if(withhold){++forced;++missed;if(ready)++forcedReady;}
                                else if(ready){t.armed=true;++readyCount;}
                                else {++missed;++naturalMisses;}
                            }
                        }
                        const auto pos=h.transport.getPosition();
                        AudioEngine::PlaylistGraphProfileForTests profile;
                        if(route){profile.preparedPool=&pool;profile.directCachedPCM=true;}
                        profile.optimizeNativeRenderForTests=optimizeNative;
                        h.engine.setPlaylistGraphProfileForTests(&profile);
                        const bool ok=dispatch();
                        const auto elapsed=std::chrono::duration<double,std::micro>(Clock::now()-started).count();
                        h.engine.setPlaylistGraphProfileForTests(nullptr);
                        callbackMaxUs=std::max(callbackMaxUs,elapsed);
                        if(elapsed>budgetUs)++overruns;
                        if(boundary){boundaryMaxUs=std::max(boundaryMaxUs,elapsed);if(elapsed>budgetUs)++boundaryOverruns;}
                        directHits+=profile.directCachedHits;directRejects+=profile.directCachedRejects;
                        if(!ok||h.transport.getPosition()!=(pos+frames)%loopLength)++failures;
                        startups+=profile.startupCalls;
                        nativeDirect+=profile.nativeBufferProfile.directCalls;
                        nativeBuffered+=profile.nativeBufferProfile.bufferedCalls;
                        if(forcedBoundary)
                        {
                            forcedNativeDirect+=profile.nativeBufferProfile.directCalls;
                            forcedStartups+=profile.startupCalls;
                            forcedStartupTicks+=profile.startupTicks;
                        }
                        const auto schedulerStart=Clock::now();
                        // Learn only after acquire of the completed generation;
                        // owner-side estimates are never read or written by workers.
                        if(route)
                        {
                            std::array<double,Pool::maxCapacity> committed{};
                            std::array<std::size_t,Pool::maxCapacity> order{};
                            std::size_t orderCount=0;
                            for(std::size_t k=0;k<pool.used;++k)
                            {
                                auto& lane=workers.lanes[k];
                                const int old=lane.request.load(std::memory_order_relaxed);
                                const int done=lane.complete.load(std::memory_order_acquire);
                                if(done==old&&done>observedGeneration[k])
                                {
                                    observedGeneration[k]=done;++observed;
                                    // Retain a high-water estimate with a 50% guard.
                                    estimate[k]=std::max(estimate[k],lane.lastUs*1.5);
                                    maxEstimate=std::max(maxEstimate,estimate[k]);
                                }
                                if(done!=old)committed[k%static_cast<std::size_t>(workerCount)]+=estimate[k];
                                // Only the owner changes request; an already-issued
                                // generation cannot become eligible again in this window.
                                // Keep pending in-flight lanes: their completion can race
                                // with this scan and is still acquired at admission.
                                if(route<6||old<gen+1)order[orderCount++]=k;
                            }
                            if(gen+1<loops)
                            {
                                const auto due=next+period*(blocksPerLoop-i%blocksPerLoop);
                                const double window=std::chrono::duration<double,std::micro>(due-Clock::now()).count();
                                const double reserve=budgetUs+250.0;
                                // V12.22.23: shortest estimated cost first, restricted
                                // to not-yet-issued lanes. Fixed partition, admission
                                // budget and acquire/release publication are unchanged.
                                ++admissionWindows;
                                admissionCandidates+=int(orderCount);
                                admissionSkipped+=int(pool.used-orderCount);
                                // V12.22.24: sorting cannot improve an already
                                // expired admission window. Keep the same readiness,
                                // ticket checks and expiry accounting in the scan below.
                                if(route>=6&&orderCount>1)
                                {
                                    if(window<=reserve)++expiredSortBypasses;
                                    else
                                    {
                                        ++sortedWindows;
                                        for(std::size_t j=1;j<orderCount;++j)
                                        {
                                            const auto lane=order[j];auto pos=j;
                                            while(pos>0&&estimate[lane]<estimate[order[pos-1]])
                                            {order[pos]=order[pos-1];--pos;}
                                            order[pos]=lane;
                                        }
                                    }
                                }
                                for(std::size_t index=0;index<orderCount;++index)
                                {
                                    const auto k=order[index];
                                    auto& lane=workers.lanes[k];
                                    auto& t=pool.tickets[k];
                                    const int old=lane.request.load(std::memory_order_relaxed);
                                    if(old>=gen+1||lane.complete.load(std::memory_order_acquire)!=old)continue;
                                    if(t.captures!=1||t.armed||t.captureRequested){++failures;continue;}
                                    const auto partition=k%static_cast<std::size_t>(workerCount);
                                    if(adaptive&&window<=reserve)
                                    {
                                        if(expiredGeneration[k]!=gen+1){expiredGeneration[k]=gen+1;++expired;}
                                        continue;
                                    }
                                    if(adaptive&&!fits(window,reserve,committed[partition],estimate[k]))
                                    {++budgetDeferred;continue;}
                                    committed[partition]+=estimate[k];
                                    lane.request.store(gen+1,std::memory_order_release);
                                    ++submitted;
                                }
                            }
                        }
                        const auto finished=Clock::now();
                        const double ownerUs=std::chrono::duration<double,std::micro>(finished-started).count();
                        const double schedulerUs=std::chrono::duration<double,std::micro>(finished-schedulerStart).count();
                        ownerTimes[static_cast<std::size_t>(i)]=ownerUs;
                        schedulerTimes[static_cast<std::size_t>(i)]=schedulerUs;
                        ownerMaxUs=std::max(ownerMaxUs,ownerUs);
                        schedulerMaxUs=std::max(schedulerMaxUs,schedulerUs);
                        if(ownerUs>budgetUs)++ownerOverruns;
                        if(forcedBoundary)
                        {
                            forcedOwnerMaxUs=std::max(forcedOwnerMaxUs,ownerUs);
                            forcedOwnerOverruns+=int(ownerUs>budgetUs);
                            forcedAbsoluteMisses+=int(finished>next+period);
                        }
                        if(finished>next+period)
                        {
                            ++absoluteMisses;++consecutiveMisses;
                            maxConsecutiveMisses=std::max(maxConsecutiveMisses,consecutiveMisses);
                            if(boundary)++boundaryAbsoluteMisses;else ++steadyAbsoluteMisses;
                        }
                        else consecutiveMisses=0;
                        // Oracle reads are deliberately excluded from owner service,
                        // but their elapsed time can affect the next paced arrival.
                        for(int ch=0;ch<2;++ch)
                            for(int j=0;j<frames;++j)
                            {
                                const auto v=buffer.getSample(ch,j);
                                const auto idx=static_cast<std::size_t>((i*2+ch)*frames+j);
                                if(!std::isfinite(v)){++failures;continue;}
                                peak=std::max(peak,std::abs(v));
                                if(route)
                                {
                                    ++compared;
                                    const auto delta=std::abs(double(v)-double(reference[idx]));
                                    maxDelta=std::max(maxDelta,delta);
                                    if(delta>1.0e-5)++failures;
                                }
                                else reference[idx]=v;
                            }
                        next+=period;
                        std::this_thread::sleep_until(next);
                    }
                    const double elapsedPacedUs=std::chrono::duration<double,std::micro>(Clock::now()-paceStart).count();
                    const double periodUs=std::chrono::duration<double,std::micro>(period).count();
                    expect(period>Clock::duration::zero());
                    expect(elapsedPacedUs+1.0>=periodUs*callbacks);
                    // V12.22.22: three disjoint eight-loop measurement epochs,
                    // with identical callback counts across routes. Sort only
                    // after the paced callback loop; no new callback work.
                    constexpr int epochs=3;
                    static_assert(loops%epochs==0,"complete loop epochs");
                    const int epochSamples=callbacks/epochs;
                    // Attribute the owner tail to forced recovery versus all other
                    // callbacks, and the scheduler separately. Allocate and sort
                    // only after the paced loop; no extra clock read in the callback.
                    std::vector<double> forcedOwnerTimes,nonforcedOwnerTimes;
                    forcedOwnerTimes.reserve(static_cast<std::size_t>(forcedBlocks));
                    nonforcedOwnerTimes.reserve(static_cast<std::size_t>(callbacks-forcedBlocks));
                    for(int i=0;i<callbacks;++i)
                    {
                        const int gen=i/blocksPerLoop;
                        const bool isForced=i%blocksPerLoop==0&&gen>0&&route>=2&&gen%2==0;
                        (isForced?forcedOwnerTimes:nonforcedOwnerTimes).push_back(ownerTimes[static_cast<std::size_t>(i)]);
                    }
                    const auto quantiles=[](std::vector<double>& times)
                    {
                        if(times.empty())return std::array<double,2>{0.0,0.0};
                        std::sort(times.begin(),times.end());
                        const auto count=times.size();
                        return std::array<double,2>{times[(95*count+99)/100-1],times[(99*count+99)/100-1]};
                    };
                    const auto forcedOwnerQ=quantiles(forcedOwnerTimes);
                    const auto nonforcedOwnerQ=quantiles(nonforcedOwnerTimes);
                    std::array<double,epochs> epochP95{},epochP99{},schedulerEpochP95{},schedulerEpochP99{};
                    for(int e=0;e<epochs;++e)
                    {
                        auto first=ownerTimes.begin()+e*epochSamples;
                        std::sort(first,first+epochSamples);
                        epochP95[static_cast<std::size_t>(e)]=first[(95*epochSamples+99)/100-1];
                        epochP99[static_cast<std::size_t>(e)]=first[(99*epochSamples+99)/100-1];
                        auto schedulerFirst=schedulerTimes.begin()+e*epochSamples;
                        std::sort(schedulerFirst,schedulerFirst+epochSamples);
                        schedulerEpochP95[static_cast<std::size_t>(e)]=schedulerFirst[(95*epochSamples+99)/100-1];
                        schedulerEpochP99[static_cast<std::size_t>(e)]=schedulerFirst[(99*epochSamples+99)/100-1];
                    }
                    const auto schedulerQ=quantiles(schedulerTimes);
                    std::sort(ownerTimes.begin(),ownerTimes.end());
                    const double ownerP95=ownerTimes[static_cast<std::size_t>((95*callbacks+99)/100-1)];
                    const double ownerP99=ownerTimes[static_cast<std::size_t>((99*callbacks+99)/100-1)];
                    // Drain only after the last measured callback. This is
                    // not a readiness gate on the playback path.
                    const auto drainLimit=Clock::now()+std::chrono::seconds(15);
                    bool drained=false;
                    do
                    {
                        drained=true;
                        for(std::size_t k=0;k<pool.used;++k)
                            if(workers.lanes[k].complete.load(std::memory_order_acquire)!=
                               workers.lanes[k].request.load(std::memory_order_relaxed))drained=false;
                        if(!drained)std::this_thread::sleep_for(std::chrono::microseconds(100));
                    }while(!drained&&Clock::now()<drainLimit);
                    workers.drain();
                    expect(drained);
                    int jobs=0,prepareFailures=0;double workUs=0.0;
                    for(const auto& w:workers.lanes){jobs+=w.jobs;prepareFailures+=w.prepareFailures;workUs+=w.workUs;}
                    h.engine.setPlaylistResetReuseForTests(false);h.transport.stop();
                    int captures=0,hits=0,rejected=0;
                    for(std::size_t k=0;k<pool.used;++k)
                    {
                        auto& t=pool.tickets[k];
                        captures+=t.captures;hits+=t.hits;rejected+=t.rejected;
                        expectEquals(t.captures,1);
                        expect(t.hits>=0&&t.hits<=loops-1);
                        expect(!t.armed&&!t.captureRequested);
                    }
                    expectEquals(failures,0);expect(peak>1.0e-5f&&peak<1.0f);
                    expectEquals(boundaryAbsoluteMisses+steadyAbsoluteMisses,absoluteMisses);
                    expect(ownerOverruns>=overruns&&absoluteMisses>=ownerOverruns);
                    expect(ownerP95>=0.0&&ownerP95<=ownerP99&&ownerP99<=ownerMaxUs&&maxConsecutiveMisses<=absoluteMisses);
                    for(int e=0;e<epochs;++e)
                        expect(epochP95[e]>=0.0&&epochP95[e]<=epochP99[e]&&epochP99[e]<=ownerMaxUs);
                    expectEquals(int(pool.used),route?activeCount:0);
                    expectEquals(duplicates,route?activeCount:0);expectEquals(overflow,0);
                    expectEquals(captures,route?activeCount:0);
                    expectEquals(jobs,submitted);
                    expectEquals(admissionWindows,route?(loops-1)*blocksPerLoop:0);
                    expectEquals(admissionCandidates+admissionSkipped,admissionWindows*int(pool.used));
                    expect(admissionCandidates>=submitted);
                    if(route<6)expectEquals(admissionSkipped,0);
                    expect(sortedWindows>=0&&expiredSortBypasses>=0&&sortedWindows+expiredSortBypasses<=admissionWindows);
                    if(route<6)expectEquals(sortedWindows+expiredSortBypasses,0);
                    expectEquals(int(forcedOwnerTimes.size()),forcedBlocks);
                    expectEquals(int(nonforcedOwnerTimes.size())+int(forcedOwnerTimes.size()),callbacks);
                    expect(forcedOwnerQ[0]>=0.0&&forcedOwnerQ[0]<=forcedOwnerQ[1]&&forcedOwnerQ[1]<=forcedOwnerMaxUs);
                    expect(nonforcedOwnerQ[0]>=0.0&&nonforcedOwnerQ[0]<=nonforcedOwnerQ[1]&&nonforcedOwnerQ[1]<=ownerMaxUs);
                    expect(schedulerQ[0]>=0.0&&schedulerQ[0]<=schedulerQ[1]&&schedulerQ[1]<=schedulerMaxUs);
                    for(int e=0;e<epochs;++e)
                        expect(schedulerEpochP95[e]>=0.0&&schedulerEpochP95[e]<=schedulerEpochP99[e]&&schedulerEpochP99[e]<=schedulerMaxUs);
                    expect(submitted<=int(pool.used)*(loops-1));
                    expectEquals(prepareFailures,0);
                    expect(observed<=jobs);expect(expired<=int(pool.used)*(loops-1));
                    if(!adaptive){expectEquals(budgetDeferred,0);expectEquals(expired,0);}
                    expectEquals(hits,directHits);expectEquals(rejected,directRejects);
                    expectEquals(readyCount,hits+rejected);
                    expectEquals(readyCount+missed,route?activeCount*(loops-1):0);
                    expectEquals(forcedBlocks,route>=2?11:0);
                    expectEquals(forced,(route==2||route==4||route==6)?11:(route==3||route==5||route==7)?11*activeCount:0);
                    expect(forcedStartups>=forced);
                    if(optimizeNative){expect(nativeDirect>0);expect(forcedNativeDirect>0);}
                    else {expectEquals(nativeDirect,0);expectEquals(nativeBuffered,0);}
                    expectEquals(missed,forced+naturalMisses);
                    expect(forcedReady<=forced);
                    expect(forcedOwnerOverruns<=forcedBlocks&&forcedAbsoluteMisses<=forcedBlocks);
                    expect(forcedOwnerOverruns<=forcedAbsoluteMisses);
                    expect(forcedOwnerMaxUs<=ownerMaxUs);
                    expectEquals(compared,route?callbacks*frames*2:0);
                    expectEquals(startups,activeCount*loops-hits);
                    expect(maxDelta==0.0);
                    if(route<4)logMessage("[PLAYLIST-ABSOLUTE-FALLBACK] rate="+juce::String(rate)+" block="+juce::String(frames)
                        +" mode="+juce::String(mode)+" route="+juce::String(route)
                        +" workers="+juce::String(workerCount)+" active="+juce::String(activeCount)
                        +" adaptive="+juce::String(int(adaptive))+" observed="+juce::String(observed)
                        +" deferred="+juce::String(budgetDeferred)+" expired="+juce::String(expired)
                        +" estimate_max_us="+juce::String(maxEstimate,3)
                        +" callbacks="+juce::String(callbacks)+" loops=24 captures="+juce::String(captures)
                        +" submitted="+juce::String(submitted)+" jobs="+juce::String(jobs)
                        +" ready="+juce::String(readyCount)+" missed="+juce::String(missed)
                        +" hits="+juce::String(hits)+" rejected="+juce::String(rejected)
                        +" startups="+juce::String(startups)+" prepare_failures="+juce::String(prepareFailures)
                        +" budget_us="+juce::String(budgetUs,3)+" boundary_overruns="+juce::String(boundaryOverruns)
                        +" overruns="+juce::String(overruns)+" callback_max_us="+juce::String(callbackMaxUs,3)
                        +" boundary_max_us="+juce::String(boundaryMaxUs,3)+" worker_total_us="+juce::String(workUs,3)
                        +" schedule_lag_max_us="+juce::String(scheduleLagMaxUs,3)
                        +" owner_max_us="+juce::String(ownerMaxUs,3)+" owner_p99_us="+juce::String(ownerP99,3)
                        +" scheduler_max_us="+juce::String(schedulerMaxUs,3)
                        +" owner_overruns="+juce::String(ownerOverruns)+" absolute_misses="+juce::String(absoluteMisses)
                        +" boundary_misses="+juce::String(boundaryAbsoluteMisses)+" steady_misses="+juce::String(steadyAbsoluteMisses)
                        +" max_consecutive_misses="+juce::String(maxConsecutiveMisses)
                        +" elapsed_paced_us="+juce::String(elapsedPacedUs,3)
                        +" compared="+juce::String(compared)+" max_delta="+juce::String(maxDelta,9)
                        +" failures="+juce::String(failures)
                        +" forced_blocks="+juce::String(forcedBlocks)+" forced="+juce::String(forced)
                        +" forced_ready="+juce::String(forcedReady)+" natural_misses="+juce::String(naturalMisses)
                        +" forced_owner_overruns="+juce::String(forcedOwnerOverruns)
                        +" forced_absolute_misses="+juce::String(forcedAbsoluteMisses)
                        +" forced_owner_max_us="+juce::String(forcedOwnerMaxUs,3));
                    if(route>=2)logMessage("[PLAYLIST-NATIVE-FALLBACK-OPT] rate="+juce::String(rate)
                        +" block="+juce::String(frames)+" active="+juce::String(activeCount)
                        +" route="+juce::String(route)+" optimized="+juce::String(int(optimizeNative))
                        +" callbacks="+juce::String(callbacks)+" forced_blocks="+juce::String(forcedBlocks)
                        +" forced="+juce::String(forced)+" forced_ready="+juce::String(forcedReady)
                        +" forced_startups="+juce::String(forcedStartups)
                        +" forced_startup_us="+juce::String(juce::Time::highResolutionTicksToSeconds(forcedStartupTicks)*1.0e6,3)
                        +" native_direct="+juce::String(nativeDirect)+" native_buffered="+juce::String(nativeBuffered)
                        +" forced_native_direct="+juce::String(forcedNativeDirect)
                        +" forced_owner_overruns="+juce::String(forcedOwnerOverruns)
                        +" forced_absolute_misses="+juce::String(forcedAbsoluteMisses)
                        +" forced_owner_max_us="+juce::String(forcedOwnerMaxUs,3)
                        +" admission_windows="+juce::String(admissionWindows)
                        +" admission_candidates="+juce::String(admissionCandidates)
                        +" admission_skipped="+juce::String(admissionSkipped)
                        +" sorted_windows="+juce::String(sortedWindows)
                        +" expired_sort_bypasses="+juce::String(expiredSortBypasses)
                        +" scheduler_p95_us="+juce::String(schedulerQ[0],3)
                        +" scheduler_p99_us="+juce::String(schedulerQ[1],3)
                        +" scheduler_max_us="+juce::String(schedulerMaxUs,3)
                        +" scheduler_epoch0_p95_us="+juce::String(schedulerEpochP95[0],3)+" scheduler_epoch0_p99_us="+juce::String(schedulerEpochP99[0],3)
                        +" scheduler_epoch1_p95_us="+juce::String(schedulerEpochP95[1],3)+" scheduler_epoch1_p99_us="+juce::String(schedulerEpochP99[1],3)
                        +" scheduler_epoch2_p95_us="+juce::String(schedulerEpochP95[2],3)+" scheduler_epoch2_p99_us="+juce::String(schedulerEpochP99[2],3)
                        +" forced_owner_p95_us="+juce::String(forcedOwnerQ[0],3)+" forced_owner_p99_us="+juce::String(forcedOwnerQ[1],3)
                        +" nonforced_owner_p95_us="+juce::String(nonforcedOwnerQ[0],3)+" nonforced_owner_p99_us="+juce::String(nonforcedOwnerQ[1],3)
                        +" owner_p95_us="+juce::String(ownerP95,3)
                        +" owner_p99_us="+juce::String(ownerP99,3)
                        +" owner_max_us="+juce::String(ownerMaxUs,3)
                        +" epoch_samples="+juce::String(epochSamples)
                        +" epoch0_p95_us="+juce::String(epochP95[0],3)+" epoch0_p99_us="+juce::String(epochP99[0],3)
                        +" epoch1_p95_us="+juce::String(epochP95[1],3)+" epoch1_p99_us="+juce::String(epochP99[1],3)
                        +" epoch2_p95_us="+juce::String(epochP95[2],3)+" epoch2_p99_us="+juce::String(epochP99[2],3)
                        +" absolute_misses="+juce::String(absoluteMisses)
                        +" compared="+juce::String(compared)+" max_delta="+juce::String(maxDelta,9)
                        +" failures="+juce::String(failures));
                }
            }
        }
    }
};
static PlaylistAbsoluteFallbackDeadlineTests playlistAbsoluteFallbackDeadlineTests;

class PlaylistPrimedBoundaryStressTests final : public juce::UnitTest
{
public:
    PlaylistPrimedBoundaryStressTests()
        : juce::UnitTest("playlist.pitch.startup.graph.multiclip.cached.primed","APEX.Arrangement") {}
    void runTest() override
    {
        using namespace ArrangementEditor;
        beginTest("Primed initial boundary: matched prior loop capture, natural repeated deadlines and residual stage attribution");
        constexpr int tracks=64,maxActive=8,loops=6,loopLength=1536,sourceFrames=65536;
        // Conservative admission, in microseconds. No subtraction of unsigned
        // quantities or reliance on a worker finishing an in-flight job.
        const auto fits=[](double window,double reserve,double committed,double cost) noexcept
        {
            return std::isfinite(window)&&std::isfinite(reserve)&&std::isfinite(committed)&&std::isfinite(cost)
                &&reserve>=0.0&&committed>=0.0&&cost>0.0&&window>reserve
                &&committed<=window-reserve&&cost<=window-reserve-committed;
        };
        expect(fits(10000,1000,3000,6000));
        expect(!fits(10000,1000,3000,6001));
        expect(!fits(1000,1000,0,1));
        expect(!fits(-1,1000,0,1));
        expect(!fits(10000,1000,0,0));
        expect(!fits(10000,1000,-1,1));
        for(int rate:{44100,48000})
        {
        using Pool=AudioEngine::PlaylistPreparedGraphPoolForTests;
        const auto file=writeStereoWav(0.004f,0.005f,sourceFrames,"multiclip_cached_primed",true,rate);
        struct Cleanup { juce::File f; ~Cleanup(){f.getParentDirectory().deleteRecursively();} } cleanup{file};
        expect(file.existsAsFile());if(!file.existsAsFile())return;
        for(int frames:{64,128,256})
            for(int mode=0;mode<2;++mode)
            {
                const int blocksPerLoop=loopLength/frames,callbacks=loops*blocksPerLoop;
                const int activeCount=mode==0?4:8;
                std::vector<float> reference(static_cast<std::size_t>(callbacks*frames*2));
                // Preserve routes 0-2 for existing evidence; routes 3-4 are
                // paired contention diagnostics with the same primed PCM oracle.
                for(int route=0;route<5;++route)
                {
                    EngineHarness h(rate);
                    std::array<AudioClip*,maxActive> active{};
                    for(int k=0;k<tracks;++k)
                    {
                        auto* track=h.addTrack("Multi-clip "+juce::String(k));
                        auto* clip=h.clips.createAudioClip("Multi-clip PCM",file);
                        expect(track&&clip);if(!track||!clip)return;
                        const auto loaded=h.audioFiles.loadForClip(clip->getID(),file,true);
                        expect(loaded.success);if(!loaded.success)return;
                        clip->setTrackID(track->getID());clip->setPlaylistId("main");clip->setPlaylistAudible(true);
                        clip->setStartPosition(0);clip->setLength(sourceFrames);
                        clip->setSourceStartSample(0);clip->setSourceEndSample(sourceFrames);
                        if(k<activeCount)
                        {
                            active[static_cast<std::size_t>(k)]=clip;
                            if((mode+k)%2==0)
                            {
                                clip->setTimePitchMode(DAW::TimePitchModeIds::PitchOnly);
                                clip->setPitchTargetFromUI(2.0f+float(k));
                            }
                            else
                            {
                                clip->setTimePitchMode(DAW::TimePitchModeIds::Stretch);
                                clip->setTimeStretch(1.15f+0.05f*float(k));
                            }
                        }
                    }
                    h.engine.setPlaylistResetReuseForTests(true);
                    h.transport.play();h.processBlocks(20);h.transport.setPosition(0);
                    h.transport.setLoopRange(0,loopLength);h.transport.setLooping(true);
                    juce::AudioBuffer<float> buffer(2,frames);
                    const juce::AudioSourceChannelInfo range(buffer);
                    MasterBusEngine master;master.prepare(rate,512);
                    master.getCeiling().setMode(MasterCeilingCore::Mode::Off);
                    master.getDither().setMode(MasterDitherCore::Mode::Off);
                    ClickStateModel clickState;
                    ClickEngineCore click;click.setSubsystems(&h.transport,&clickState);click.prepare(rate,512);
                    ControlRoomEngine room;room.prepare(rate,512);
                    const auto dispatch=[&]{return PlaylistSegmentedMonitorProof::process(h.engine,master,click,room,range,8);};
                    for(int i=0;i<loopLength/frames;++i)expect(dispatch());
                    Pool pool;
                    const int workerCount=route==0?0:route==3?1:2;
                    const bool backoff=route==4;
                    const bool adaptive=route!=0;
                    const bool primed=route>=2;
                    int duplicates=0,overflow=0;
                    if(route)
                    {
                        expect(pool.bind(nullptr,0)==nullptr);
                        expect(pool.configureBudget(activeCount,activeCount,1000,100,100));
                        expectEquals(int(pool.limit()),activeCount);
                        for(std::size_t k=0;k<pool.limit();++k)
                        {
                            auto* t=pool.bind(active[k],0);
                            expect(t!=nullptr);if(!t)return;
                            expect(pool.find(active[k])==t);
                            if(pool.bind(active[k],0)==nullptr)++duplicates;
                            t->standby=std::make_unique<ClipIndependentPitchCore>();
                            t->standby->prepare(rate,512,2);
                            t->input.setSize(2,t->standby->maxInputPreRollSamples()+5120);
                            t->cacheBoundary=true;
                            t->captureRequested=true;
                        }
                        expect(pool.bind(active.back(),0)==nullptr);
                    }
                    using Clock=std::chrono::steady_clock;
                    // All routes run an identical additional live warmup loop.
                    // Only the primed route captures its first block. This
                    // is a prior-loop reuse experiment, NOT cold-start proof.
                    const auto preflightStart=Clock::now();
                    for(int warm=0;warm<blocksPerLoop;++warm)
                    {
                        AudioEngine::PlaylistGraphProfileForTests preflight;
                        if(primed&&warm==0){preflight.preparedPool=&pool;h.engine.setPlaylistGraphProfileForTests(&preflight);}
                        const bool ok=dispatch();
                        h.engine.setPlaylistGraphProfileForTests(nullptr);
                        expect(ok);if(!ok)return;
                    }
                    double initialPrepareUs=0.0;
                    int primedCandidates=0;
                    if(primed)
                    {
                        const auto start=Clock::now();
                        for(std::size_t k=0;k<pool.used;++k)
                        {
                            auto& t=pool.tickets[k];
                            expectEquals(t.captures,1);
                            if(t.captures!=1||!t.prepareCachedBoundaryForTests()){expect(false);return;}
                            t.armed=true;++primedCandidates;
                        }
                        initialPrepareUs=std::chrono::duration<double,std::micro>(Clock::now()-start).count();
                    }
                    const double preflightUs=std::chrono::duration<double,std::micro>(Clock::now()-preflightStart).count();
                    struct Lane
                    {
                        std::atomic<int> request{0},complete{0};
                        bool prepared=false;
                        int jobs=0,prepareFailures=0;
                        double workUs=0.0,lastUs=0.0;
                    };
                    struct Workers
                    {
                        std::array<Lane,Pool::maxCapacity> lanes{};
                        std::array<std::thread,Pool::maxCapacity> threads{};
                        std::atomic<bool> stop{false};
                        // One writer per worker, read only after join.
                        struct alignas(64) PollMetrics { uint64_t scans=0,idle=0,sleepRequestedUs=0; };
                        std::array<PollMetrics,Pool::maxCapacity> polls{};
                        void drain() noexcept
                        {
                            stop.store(true,std::memory_order_release);
                            for(auto& t:threads)if(t.joinable())t.join();
                        }
                        ~Workers(){drain();}
                    } workers;
                    for(int w=0;w<workerCount;++w)
                    {
                        workers.threads[static_cast<std::size_t>(w)]=std::thread([&,w]{
                            auto& polls=workers.polls[static_cast<std::size_t>(w)];
                            int idleDelayUs=100;
                            while(!workers.stop.load(std::memory_order_acquire))
                            {
                                ++polls.scans;
                                bool worked=false;
                                // Disjoint static partitions: no shared queue, no
                                // worker touches another lane or the live graph.
                                for(std::size_t k=static_cast<std::size_t>(w);k<pool.used;k+=static_cast<std::size_t>(workerCount))
                                {
                                    auto& lane=workers.lanes[k];
                                    const int gen=lane.request.load(std::memory_order_acquire);
                                    if(gen==lane.complete.load(std::memory_order_relaxed))continue;
                                    auto& t=pool.tickets[k];
                                    const auto start=Clock::now();
                                    t.standby->reset();
                                    lane.prepared=t.prepareCachedBoundaryForTests();
                                    if(!lane.prepared)++lane.prepareFailures;
                                    ++lane.jobs;
                                    lane.lastUs=std::chrono::duration<double,std::micro>(Clock::now()-start).count();
                                    lane.workUs+=lane.lastUs;
                                    lane.complete.store(gen,std::memory_order_release);
                                    worked=true;
                                }
                                if(!worked)
                                {
                                    ++polls.idle;
                                    polls.sleepRequestedUs+=static_cast<uint64_t>(idleDelayUs);
                                    std::this_thread::sleep_for(std::chrono::microseconds(idleDelayUs));
                                    if(backoff)idleDelayUs=std::min(400,idleDelayUs*2);
                                }
                                else idleDelayUs=100;
                            }
                        });
                    }
                    int compared=0,failures=0,startups=0,submitted=0;
                    int directHits=0,directRejects=0,missed=0,readyCount=0,boundaryOverruns=0,overruns=0;
                    int initialHits=0,initialRejects=0;
                    struct Attribution
                    {
                        int blocks=0,over=0,absolute=0,startups=0,worstIndex=-1;
                        double maxUs=0.0,graphUs=0.0,readUs=0.0,resetUs=0.0,
                            startupUs=0.0,independentUs=0.0,fallbackUs=0.0,clickUs=0.0,masterUs=0.0,monitorUs=0.0;
                    };
                    std::array<Attribution,4> attribution{};
                    const auto ticksUs=[](int64_t t){return juce::Time::highResolutionTicksToSeconds(t)*1.0e6;};
                    int budgetDeferred=0,expired=0,observed=0;
                    std::array<int,Pool::maxCapacity> observedGeneration{},expiredGeneration{};
                    std::array<double,Pool::maxCapacity> estimate{};
                    estimate.fill(3000.0); // conservative initial guess, not measured
                    double maxEstimate=3000.0;
                    double scheduleLagMaxUs=0.0,callbackMaxUs=0.0,ownerMaxUs=0.0,schedulerMaxUs=0.0;
                    int ownerOverruns=0,absoluteMisses=0,boundaryAbsoluteMisses=0,steadyAbsoluteMisses=0;
                    int consecutiveMisses=0,maxConsecutiveMisses=0;
                    std::vector<double> ownerTimes(static_cast<std::size_t>(callbacks),0.0);
                    const double budgetUs=frames*1.0e6/rate;
                    const auto period=std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(double(frames)/rate));
                    const auto paceStart=Clock::now();
                    auto next=paceStart;
                    double boundaryMaxUs=0.0;
                    double maxDelta=0.0;
                    float peak=0.f;
                    for(int i=0;i<callbacks;++i)
                    {
                        const int gen=i/blocksPerLoop;
                        const bool boundary=i%blocksPerLoop==0&&gen>0;
                        const auto started=Clock::now();
                        scheduleLagMaxUs=std::max(scheduleLagMaxUs,
                            std::chrono::duration<double,std::micro>(started-next).count());
                        if(route&&boundary)
                        {
                            for(std::size_t k=0;k<pool.used;++k)
                            {
                                auto& lane=workers.lanes[k];
                                auto& t=pool.tickets[k];
                                // Nonblocking admission. A missed generation is
                                // never armed later, even if its PCM arrives.
                                if(lane.request.load(std::memory_order_relaxed)==gen&&
                                   lane.complete.load(std::memory_order_acquire)==gen&&lane.prepared)
                                {t.armed=true;++readyCount;}
                                else ++missed;
                            }
                        }
                        const auto pos=h.transport.getPosition();
                        AudioEngine::PlaylistGraphProfileForTests profile;
                        if(route){profile.preparedPool=&pool;profile.directCachedPCM=true;}
                        h.engine.setPlaylistGraphProfileForTests(&profile);
                        PlaylistSegmentedMonitorProof::StageProfile stages;
                        const bool ok=PlaylistSegmentedMonitorProof::processWithOutcome(
                            h.engine,master,click,room,range,8,&stages)==PlaylistSegmentedMonitorProof::Outcome::Completed;
                        const auto elapsed=std::chrono::duration<double,std::micro>(Clock::now()-started).count();
                        h.engine.setPlaylistGraphProfileForTests(nullptr);
                        callbackMaxUs=std::max(callbackMaxUs,elapsed);
                        if(elapsed>budgetUs)++overruns;
                        if(boundary){boundaryMaxUs=std::max(boundaryMaxUs,elapsed);if(elapsed>budgetUs)++boundaryOverruns;}
                        if(i==0){initialHits=profile.directCachedHits;initialRejects=profile.directCachedRejects;}
                        else {directHits+=profile.directCachedHits;directRejects+=profile.directCachedRejects;}
                        if(stages.segments!=1)++failures;
                        if(!ok||h.transport.getPosition()!=(pos+frames)%loopLength)++failures;
                        startups+=profile.startupCalls;
                        const auto schedulerStart=Clock::now();
                        // Learn only after acquire of the completed generation;
                        // owner-side estimates are never read or written by workers.
                        if(route)
                        {
                            std::array<double,Pool::maxCapacity> committed{};
                            for(std::size_t k=0;k<pool.used;++k)
                            {
                                auto& lane=workers.lanes[k];
                                const int old=lane.request.load(std::memory_order_relaxed);
                                const int done=lane.complete.load(std::memory_order_acquire);
                                if(done==old&&done>observedGeneration[k])
                                {
                                    observedGeneration[k]=done;++observed;
                                    // Retain a high-water estimate with a 50% guard.
                                    estimate[k]=std::max(estimate[k],lane.lastUs*1.5);
                                    maxEstimate=std::max(maxEstimate,estimate[k]);
                                }
                                if(done!=old)committed[k%static_cast<std::size_t>(workerCount)]+=estimate[k];
                            }
                            if(gen+1<loops)
                            {
                                const auto due=next+period*(blocksPerLoop-i%blocksPerLoop);
                                const double window=std::chrono::duration<double,std::micro>(due-Clock::now()).count();
                                const double reserve=budgetUs+250.0;
                                for(std::size_t k=0;k<pool.used;++k)
                                {
                                    auto& lane=workers.lanes[k];
                                    auto& t=pool.tickets[k];
                                    const int old=lane.request.load(std::memory_order_relaxed);
                                    if(old>=gen+1||lane.complete.load(std::memory_order_acquire)!=old)continue;
                                    if(t.captures!=1||t.armed||t.captureRequested){++failures;continue;}
                                    const auto partition=k%static_cast<std::size_t>(workerCount);
                                    if(adaptive&&window<=reserve)
                                    {
                                        if(expiredGeneration[k]!=gen+1){expiredGeneration[k]=gen+1;++expired;}
                                        continue;
                                    }
                                    if(adaptive&&!fits(window,reserve,committed[partition],estimate[k]))
                                    {++budgetDeferred;continue;}
                                    committed[partition]+=estimate[k];
                                    lane.request.store(gen+1,std::memory_order_release);
                                    ++submitted;
                                }
                            }
                        }
                        const auto finished=Clock::now();
                        const double ownerUs=std::chrono::duration<double,std::micro>(finished-started).count();
                        const double schedulerUs=std::chrono::duration<double,std::micro>(finished-schedulerStart).count();
                        ownerTimes[static_cast<std::size_t>(i)]=ownerUs;
                        ownerMaxUs=std::max(ownerMaxUs,ownerUs);
                        schedulerMaxUs=std::max(schedulerMaxUs,schedulerUs);
                        if(ownerUs>budgetUs)++ownerOverruns;
                        if(finished>next+period)
                        {
                            ++absoluteMisses;++consecutiveMisses;
                            maxConsecutiveMisses=std::max(maxConsecutiveMisses,consecutiveMisses);
                            if(boundary)++boundaryAbsoluteMisses;else ++steadyAbsoluteMisses;
                        }
                        else consecutiveMisses=0;
                        // First block, repeated boundary, other startup, steady.
                        const auto kind=static_cast<std::size_t>(i==0?0:boundary?1:profile.startupCalls>0?2:3);
                        auto& row=attribution[kind];
                        ++row.blocks;row.over+=int(ownerUs>budgetUs);
                        row.absolute+=int(finished>next+period);row.startups+=profile.startupCalls;
                        if(ownerUs>row.maxUs)
                        {
                            row.maxUs=ownerUs;row.worstIndex=i;
                            row.graphUs=ticksUs(stages.graphAndGuardsTicks);
                            row.readUs=ticksUs(profile.inputReadTicks);
                            row.resetUs=ticksUs(profile.independentResetTicks);
                            row.startupUs=ticksUs(profile.startupTicks);
                            row.independentUs=ticksUs(profile.independentTicks);
                            row.fallbackUs=ticksUs(profile.fallbackTicks);
                            row.clickUs=ticksUs(stages.clickTicks);
                            row.masterUs=ticksUs(stages.masterAndSumTicks);
                            row.monitorUs=ticksUs(stages.monitorTicks);
                        }
                        // Oracle reads are deliberately excluded from owner service,
                        // but their elapsed time can affect the next paced arrival.
                        for(int ch=0;ch<2;++ch)
                            for(int j=0;j<frames;++j)
                            {
                                const auto v=buffer.getSample(ch,j);
                                const auto idx=static_cast<std::size_t>((i*2+ch)*frames+j);
                                if(!std::isfinite(v)){++failures;continue;}
                                peak=std::max(peak,std::abs(v));
                                if(route)
                                {
                                    ++compared;
                                    const auto delta=std::abs(double(v)-double(reference[idx]));
                                    maxDelta=std::max(maxDelta,delta);
                                    if(delta>1.0e-5)++failures;
                                }
                                else reference[idx]=v;
                            }
                        next+=period;
                        std::this_thread::sleep_until(next);
                    }
                    const double elapsedPacedUs=std::chrono::duration<double,std::micro>(Clock::now()-paceStart).count();
                    const double periodUs=std::chrono::duration<double,std::micro>(period).count();
                    expect(period>Clock::duration::zero());
                    expect(elapsedPacedUs+1.0>=periodUs*callbacks);
                    std::sort(ownerTimes.begin(),ownerTimes.end());
                    const double ownerP99=ownerTimes[static_cast<std::size_t>((99*callbacks+99)/100-1)];
                    // Drain only after the last measured callback. This is
                    // not a readiness gate on the playback path.
                    const auto drainLimit=Clock::now()+std::chrono::seconds(15);
                    bool drained=false;
                    do
                    {
                        drained=true;
                        for(std::size_t k=0;k<pool.used;++k)
                            if(workers.lanes[k].complete.load(std::memory_order_acquire)!=
                               workers.lanes[k].request.load(std::memory_order_relaxed))drained=false;
                        if(!drained)std::this_thread::sleep_for(std::chrono::microseconds(100));
                    }while(!drained&&Clock::now()<drainLimit);
                    workers.drain();
                    expect(drained);
                    int jobs=0,prepareFailures=0;double workUs=0.0;
                    for(const auto& w:workers.lanes){jobs+=w.jobs;prepareFailures+=w.prepareFailures;workUs+=w.workUs;}
                    h.engine.setPlaylistResetReuseForTests(false);h.transport.stop();
                    int captures=0,hits=0,rejected=0;
                    for(std::size_t k=0;k<pool.used;++k)
                    {
                        auto& t=pool.tickets[k];
                        captures+=t.captures;hits+=t.hits;rejected+=t.rejected;
                        expectEquals(t.captures,1);
                        expect(t.hits>=0&&t.hits<=loops);
                        expect(!t.armed&&!t.captureRequested);
                    }
                    expectEquals(failures,0);expect(peak>1.0e-5f&&peak<1.0f);
                    expectEquals(boundaryAbsoluteMisses+steadyAbsoluteMisses,absoluteMisses);
                    expect(ownerOverruns>=overruns&&absoluteMisses>=ownerOverruns);
                    expect(ownerP99<=ownerMaxUs&&maxConsecutiveMisses<=absoluteMisses);
                    expectEquals(int(pool.used),route?activeCount:0);
                    expectEquals(duplicates,route?activeCount:0);expectEquals(overflow,0);
                    expectEquals(captures,route?activeCount:0);
                    expectEquals(jobs,submitted);
                    expect(submitted<=int(pool.used)*(loops-1));
                    expectEquals(prepareFailures,0);
                    expect(observed<=jobs);expect(expired<=int(pool.used)*(loops-1));
                    if(!adaptive){expectEquals(budgetDeferred,0);expectEquals(expired,0);}
                    expectEquals(hits,directHits+initialHits);expectEquals(rejected,directRejects+initialRejects);
                    expectEquals(primedCandidates,primed?activeCount:0);
                    expectEquals(initialHits,primed?activeCount:0);expectEquals(initialRejects,0);
                    int classified=0,classifiedOver=0,classifiedAbsolute=0,classifiedStartups=0;
                    for(const auto& row:attribution){classified+=row.blocks;classifiedOver+=row.over;classifiedAbsolute+=row.absolute;classifiedStartups+=row.startups;}
                    expectEquals(classified,callbacks);expectEquals(classifiedOver,ownerOverruns);
                    expectEquals(classifiedAbsolute,absoluteMisses);expectEquals(classifiedStartups,startups);
                    expectEquals(attribution[0].blocks,1);expectEquals(attribution[1].blocks,loops-1);
                    // readyCount excludes the synchronously primed first boundary.
                    expectEquals(readyCount,directHits+directRejects);
                    expectEquals(readyCount+primedCandidates,hits+rejected);
                    expectEquals(readyCount+missed,route?activeCount*(loops-1):0);
                    expectEquals(compared,route?callbacks*frames*2:0);
                    expectEquals(startups,activeCount*loops-hits);
                    expect(maxDelta==0.0);
                    if(route<3)logMessage("[PLAYLIST-PRIMED-CACHED] rate="+juce::String(rate)+" block="+juce::String(frames)
                        +" mode="+juce::String(mode)+" route="+juce::String(route)
                        +" workers="+juce::String(workerCount)+" active="+juce::String(activeCount)
                        +" adaptive="+juce::String(int(adaptive))+" observed="+juce::String(observed)
                        +" deferred="+juce::String(budgetDeferred)+" expired="+juce::String(expired)
                        +" estimate_max_us="+juce::String(maxEstimate,3)
                        +" callbacks="+juce::String(callbacks)+" loops=6 captures="+juce::String(captures)
                        +" submitted="+juce::String(submitted)+" jobs="+juce::String(jobs)
                        +" ready="+juce::String(readyCount)+" missed="+juce::String(missed)
                        +" hits="+juce::String(hits)+" rejected="+juce::String(rejected)
                        +" startups="+juce::String(startups)+" prepare_failures="+juce::String(prepareFailures)
                        +" budget_us="+juce::String(budgetUs,3)+" boundary_overruns="+juce::String(boundaryOverruns)
                        +" overruns="+juce::String(overruns)+" callback_max_us="+juce::String(callbackMaxUs,3)
                        +" boundary_max_us="+juce::String(boundaryMaxUs,3)+" worker_total_us="+juce::String(workUs,3)
                        +" schedule_lag_max_us="+juce::String(scheduleLagMaxUs,3)
                        +" owner_max_us="+juce::String(ownerMaxUs,3)+" owner_p99_us="+juce::String(ownerP99,3)
                        +" scheduler_max_us="+juce::String(schedulerMaxUs,3)
                        +" owner_overruns="+juce::String(ownerOverruns)+" absolute_misses="+juce::String(absoluteMisses)
                        +" boundary_misses="+juce::String(boundaryAbsoluteMisses)+" steady_misses="+juce::String(steadyAbsoluteMisses)
                        +" max_consecutive_misses="+juce::String(maxConsecutiveMisses)
                        +" elapsed_paced_us="+juce::String(elapsedPacedUs,3)
                        +" compared="+juce::String(compared)+" max_delta="+juce::String(maxDelta,9)
                        +" failures="+juce::String(failures)
                        +" primed="+juce::String(primedCandidates)+" initial_hits="+juce::String(initialHits)
                        +" initial_rejects="+juce::String(initialRejects)
                        +" initial_prepare_us="+juce::String(initialPrepareUs,3)+" preflight_us="+juce::String(preflightUs,3));
                    if(primed)
                    {
                        uint64_t scans=0,idle=0,requestedSleep=0;
                        for(const auto& p:workers.polls)
                        { scans+=p.scans;idle+=p.idle;requestedSleep+=p.sleepRequestedUs; }
                        expect(idle<=scans);
                        logMessage("[PLAYLIST-WORKER-CONTENTION] rate="+juce::String(rate)
                            +" block="+juce::String(frames)+" active="+juce::String(activeCount)
                            +" route="+juce::String(route)+" workers="+juce::String(workerCount)
                            +" backoff="+juce::String(int(backoff))+" scans="+juce::String(static_cast<juce::int64>(scans))
                            +" idle="+juce::String(static_cast<juce::int64>(idle))
                            +" requested_sleep_us="+juce::String(static_cast<juce::int64>(requestedSleep))
                            +" callbacks="+juce::String(callbacks)+" submitted="+juce::String(submitted)
                            +" jobs="+juce::String(jobs)+" ready="+juce::String(readyCount)+" missed="+juce::String(missed)
                            +" owner_max_us="+juce::String(ownerMaxUs,3)+" owner_p99_us="+juce::String(ownerP99,3)
                            +" scheduler_max_us="+juce::String(schedulerMaxUs,3)
                            +" owner_overruns="+juce::String(ownerOverruns)+" absolute_misses="+juce::String(absoluteMisses)
                            +" steady_overruns="+juce::String(attribution[3].over)
                            +" boundary_misses="+juce::String(boundaryAbsoluteMisses)
                            +" compared="+juce::String(compared)+" max_delta="+juce::String(maxDelta,9)
                            +" failures="+juce::String(failures));
                    }
                    if(route<3)for(std::size_t k=0;k<attribution.size();++k)
                    {
                        const auto& row=attribution[k];
                        logMessage("[PLAYLIST-RESIDUAL-STAGES] rate="+juce::String(rate)+" block="+juce::String(frames)
                            +" mode="+juce::String(mode)+" route="+juce::String(route)+" kind="+juce::String(int(k))
                            +" blocks="+juce::String(row.blocks)+" overruns="+juce::String(row.over)
                            +" absolute_misses="+juce::String(row.absolute)+" startups="+juce::String(row.startups)
                            +" worst_index_plus_one="+juce::String(row.worstIndex+1)+" owner_us="+juce::String(row.maxUs,3)
                            +" graph_us="+juce::String(row.graphUs,3)+" read_us="+juce::String(row.readUs,3)
                            +" reset_us="+juce::String(row.resetUs,3)+" startup_us="+juce::String(row.startupUs,3)
                            +" independent_us="+juce::String(row.independentUs,3)+" fallback_us="+juce::String(row.fallbackUs,3)
                            +" click_us="+juce::String(row.clickUs,3)+" master_us="+juce::String(row.masterUs,3)
                            +" monitor_us="+juce::String(row.monitorUs,3));
                    }
                }
            }
        }
    }
};
static PlaylistPrimedBoundaryStressTests playlistPrimedBoundaryStressTests;

class PlaylistMultiClipConcurrentTests final : public juce::UnitTest
{
public:
    PlaylistMultiClipConcurrentTests()
        : juce::UnitTest("playlist.pitch.startup.graph.multiclip.concurrent","APEX.Arrangement") {}
    void runTest() override
    {
        using namespace ArrangementEditor;
        beginTest("Four concurrent workers, bounded readiness polling and forced partial deadline miss");
        constexpr int tracks=8,activeCount=5,callbacks=48,loopLength=1536,sourceFrames=65536;
        constexpr double rate=44100.0;
        using Pool=AudioEngine::PlaylistPreparedGraphPoolForTests;
        const auto file=writeStereoWav(0.04f,0.05f,sourceFrames,"multiclip_concurrent",true);
        struct Cleanup { juce::File f; ~Cleanup(){f.getParentDirectory().deleteRecursively();} } cleanup{file};
        expect(file.existsAsFile());if(!file.existsAsFile())return;
        for(int frames:{64,256})
            for(int mode=0;mode<2;++mode)
            {
                std::vector<float> reference(static_cast<std::size_t>(callbacks*frames*2));
                for(int route=0;route<3;++route)
                {
                    EngineHarness h;
                    std::array<AudioClip*,activeCount> active{};
                    for(int k=0;k<tracks;++k)
                    {
                        auto* track=h.addTrack("Multi-clip "+juce::String(k));
                        auto* clip=h.clips.createAudioClip("Multi-clip PCM",file);
                        expect(track&&clip);if(!track||!clip)return;
                        const auto loaded=h.audioFiles.loadForClip(clip->getID(),file,true);
                        expect(loaded.success);if(!loaded.success)return;
                        clip->setTrackID(track->getID());clip->setPlaylistId("main");clip->setPlaylistAudible(true);
                        clip->setStartPosition(0);clip->setLength(sourceFrames);
                        clip->setSourceStartSample(0);clip->setSourceEndSample(sourceFrames);
                        if(k<activeCount)
                        {
                            active[static_cast<std::size_t>(k)]=clip;
                            if((mode+k)%2==0)
                            {
                                clip->setTimePitchMode(DAW::TimePitchModeIds::PitchOnly);
                                clip->setPitchTargetFromUI(2.0f+float(k));
                            }
                            else
                            {
                                clip->setTimePitchMode(DAW::TimePitchModeIds::Stretch);
                                clip->setTimeStretch(1.15f+0.05f*float(k));
                            }
                        }
                    }
                    h.engine.setPlaylistResetReuseForTests(true);
                    h.transport.play();h.processBlocks(20);h.transport.setPosition(0);
                    h.transport.setLoopRange(0,loopLength);h.transport.setLooping(true);
                    juce::AudioBuffer<float> buffer(2,frames);
                    const juce::AudioSourceChannelInfo range(buffer);
                    MasterBusEngine master;master.prepare(rate,512);
                    master.getCeiling().setMode(MasterCeilingCore::Mode::Off);
                    master.getDither().setMode(MasterDitherCore::Mode::Off);
                    ClickStateModel clickState;
                    ClickEngineCore click;click.setSubsystems(&h.transport,&clickState);click.prepare(rate,512);
                    ControlRoomEngine room;room.prepare(rate,512);
                    const auto dispatch=[&]{return PlaylistSegmentedMonitorProof::process(h.engine,master,click,room,range,8);};
                    for(int i=0;i<loopLength/frames;++i)expect(dispatch());
                    Pool pool;
                    int duplicates=0,overflow=0;
                    if(route)
                    {
                        expect(pool.bind(nullptr,0)==nullptr);
                        for(std::size_t k=0;k<Pool::capacity;++k)
                        {
                            auto* t=pool.bind(active[k],0);
                            expect(t!=nullptr);if(!t)return;
                            expect(pool.find(active[k])==t);
                            if(pool.bind(active[k],0)==nullptr)++duplicates;
                            t->standby=std::make_unique<ClipIndependentPitchCore>();
                            t->standby->prepare(rate,512,2);
                            t->input.setSize(2,t->standby->maxInputPreRollSamples());
                            t->captureRequested=true;
                        }
                        if(pool.bind(active.back(),0)==nullptr)++overflow;
                        expect(pool.find(active.back())==nullptr);
                    }
                    using Clock=std::chrono::steady_clock;
                    // One immutable job per slot, threads created before playback.
                    // No worker accesses graph state, or a slot after publishing done.
                    struct Lane
                    {
                        std::atomic<bool> requested{false},allowed{false},done{false};
                        int lead=0;
                        double workUs=0.0;
                        std::thread thread;
                    };
                    struct Workers
                    {
                        std::array<Lane,Pool::capacity> lanes{};
                        std::atomic<bool> stop{false};
                        void drain() noexcept
                        {
                            stop.store(true,std::memory_order_release);
                            for(auto& lane:lanes)lane.allowed.store(true,std::memory_order_release);
                            for(auto& lane:lanes)if(lane.thread.joinable())lane.thread.join();
                        }
                        ~Workers(){drain();}
                    } workers;
                    if(route)
                        for(std::size_t k=0;k<pool.used;++k)
                        {
                            auto& lane=workers.lanes[k];
                            lane.allowed.store(route!=2||k<2,std::memory_order_relaxed);
                            lane.thread=std::thread([&,k]{
                                auto& w=workers.lanes[k];
                                while(!w.requested.load(std::memory_order_acquire))
                                {
                                    if(workers.stop.load(std::memory_order_acquire))return;
                                    std::this_thread::sleep_for(std::chrono::microseconds(50));
                                }
                                while(!w.allowed.load(std::memory_order_acquire))
                                    std::this_thread::sleep_for(std::chrono::microseconds(50));
                                auto& t=pool.tickets[k];
                                const auto start=Clock::now();
                                auto p=t.capturedParams();
                                w.lead=t.standby->prepareStartupSeekForTests(t.input.getArrayOfReadPointers(),2,p);
                                w.workUs=std::chrono::duration<double,std::micro>(Clock::now()-start).count();
                                w.done.store(true,std::memory_order_release);
                            });
                        }
                    int compared=0,failures=0,startups=0,submitted=0,ready=0,missed=0,overlap=0,overruns=0;
                    const double budget=frames*1.0e6/rate;
                    const auto period=std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(frames/rate));
                    auto next=Clock::now();
                    std::array<double,callbacks> times{};
                    double gateUs=0.0,boundaryUs=0.0;
                    std::array<bool,Pool::capacity> admitted{};
                    double maxDelta=0.0;
                    float peak=0.f;
                    for(int i=0;i<callbacks;++i)
                    {
                        const auto pos=h.transport.getPosition();
                        const bool boundary=i==loopLength/frames;
                        if(route&&boundary)
                        {
                            // Forced positive controls wait only OUTSIDE the timed
                            // owner path, while slots 2/3 cannot finish by design.
                            if(route==2)
                            {
                                const auto start=Clock::now();
                                const auto limit=start+std::chrono::seconds(15);
                                while((!workers.lanes[0].done.load(std::memory_order_acquire)
                                    ||!workers.lanes[1].done.load(std::memory_order_acquire))&&Clock::now()<limit)
                                    std::this_thread::sleep_for(std::chrono::microseconds(100));
                                gateUs=std::chrono::duration<double,std::micro>(Clock::now()-start).count();
                            }
                        }
                        const auto start=Clock::now();
                        if(route&&boundary)
                        {
                            if(pos!=0)++failures;
                            for(std::size_t k=0;k<pool.used;++k)
                            {
                                auto& w=workers.lanes[k];
                                auto& t=pool.tickets[k];
                                if(w.done.load(std::memory_order_acquire))
                                {
                                    ++ready;admitted[k]=true;
                                    if(w.lead!=t.preRoll||w.lead<=0)++failures;
                                    else t.armed=true;
                                }
                                else ++missed;
                            }
                        }
                        if(route&&i>0)
                        {
                            bool pending=false;
                            for(std::size_t k=0;k<pool.used;++k)
                                pending=pending||!workers.lanes[k].done.load(std::memory_order_acquire);
                            if(pending)++overlap;
                        }
                        AudioEngine::PlaylistGraphProfileForTests profile;
                        if(route)profile.preparedPool=&pool;
                        h.engine.setPlaylistGraphProfileForTests(&profile);
                        const bool ok=dispatch();
                        h.engine.setPlaylistGraphProfileForTests(nullptr);
                        const auto us=std::chrono::duration<double,std::micro>(Clock::now()-start).count();
                        times[static_cast<std::size_t>(i)]=us;
                        if(us>budget)++overruns;
                        if(boundary)
                        {
                            boundaryUs=us;
                            if(route==2)
                                for(auto& w:workers.lanes)w.allowed.store(true,std::memory_order_release);
                        }
                        if(!ok||h.transport.getPosition()!=(pos+frames)%loopLength)++failures;
                        startups+=profile.startupCalls;
                        for(int ch=0;ch<2;++ch)
                            for(int j=0;j<frames;++j)
                            {
                                const auto v=buffer.getSample(ch,j);
                                const auto idx=static_cast<std::size_t>((i*2+ch)*frames+j);
                                if(!std::isfinite(v)){++failures;continue;}
                                peak=std::max(peak,std::abs(v));
                                if(route)
                                {
                                    ++compared;
                                    const auto delta=std::abs(double(v)-double(reference[idx]));
                                    maxDelta=std::max(maxDelta,delta);
                                    if(delta>1.0e-5)++failures;
                                }
                                else reference[idx]=v;
                            }
                        if(route&&i==0)
                        {
                            for(std::size_t k=0;k<pool.used;++k)
                            {
                                auto& t=pool.tickets[k];
                                if(t.captures!=1){++failures;t.captureRequested=false;continue;}
                                workers.lanes[k].requested.store(true,std::memory_order_release);
                                ++submitted;
                            }
                        }
                        next+=period;
                        std::this_thread::sleep_until(next);
                    }
                    workers.drain();
                    int completed=0,late=0;
                    double workerMaxUs=0.0;
                    for(std::size_t k=0;k<pool.used;++k)
                    {
                        const auto& w=workers.lanes[k];
                        if(w.done.load(std::memory_order_acquire))
                        {
                            ++completed;if(!admitted[k])++late;
                            if(w.lead<=0||w.lead!=pool.tickets[k].preRoll)++failures;
                            workerMaxUs=std::max(workerMaxUs,w.workUs);
                        }
                    }
                    std::sort(times.begin(),times.end());
                    h.engine.setPlaylistResetReuseForTests(false);h.transport.stop();
                    int captures=0,hits=0,rejected=0;
                    for(std::size_t k=0;k<pool.used;++k)
                    {
                        auto& t=pool.tickets[k];
                        captures+=t.captures;hits+=t.hits;rejected+=t.rejected;
                        expectEquals(t.captures,1);
                        expectEquals(t.hits,admitted[k]?1:0);
                        expectEquals(t.rejected,0);
                        expect(!t.armed&&!t.captureRequested);
                    }
                    expectEquals(failures,0);expect(peak>1.0e-5f);
                    expectEquals(int(pool.used),route?4:0);
                    expectEquals(duplicates,route?4:0);expectEquals(overflow,route?1:0);
                    expectEquals(captures,route?4:0);expectEquals(submitted,route?4:0);
                    expectEquals(completed,submitted);expectEquals(ready+missed,submitted);
                    expectEquals(hits,ready);expectEquals(rejected,0);expectEquals(late,missed);
                    if(route==2){expectEquals(ready,2);expectEquals(missed,2);expect(overlap>0);}
                    expectEquals(compared,route?callbacks*frames*2:0);
                    expectEquals(startups,activeCount*callbacks*frames/loopLength-hits);
                    logMessage("[PLAYLIST-MULTICLIP-CONCURRENT] block="+juce::String(frames)
                        +" mode="+juce::String(mode)+" route="+juce::String(route)
                        +" callbacks=48 captures="+juce::String(captures)
                        +" submitted="+juce::String(submitted)+" completed="+juce::String(completed)
                        +" ready="+juce::String(ready)+" missed="+juce::String(missed)
                        +" late="+juce::String(late)+" overlap="+juce::String(overlap)
                        +" hits="+juce::String(hits)
                        +" rejected="+juce::String(rejected)+" duplicates="+juce::String(duplicates)
                        +" overflow="+juce::String(overflow)+" startups="+juce::String(startups)
                        +" compared="+juce::String(compared)+" worker_max_us="+juce::String(workerMaxUs,3)
                        +" boundary_us="+juce::String(boundaryUs,3)+" p99_us="+juce::String(times.back(),3)
                        +" budget_us="+juce::String(budget,3)+" gate_us="+juce::String(gateUs,3)
                        +" overruns="+juce::String(overruns)+" max_delta="+juce::String(maxDelta,9)
                        +" failures="+juce::String(failures));
                }
            }
    }
};
static PlaylistMultiClipConcurrentTests playlistMultiClipConcurrentTests;

class Playlist64TrackPredictiveStressTests final : public juce::UnitTest
{
public:
    Playlist64TrackPredictiveStressTests()
        : juce::UnitTest("playlist.pitch.startup.graph.multiclip.stress64","APEX.Arrangement") {}
    void runTest() override
    {
        using namespace ArrangementEditor;
        beginTest("64-track paced graph: matched and saturated predictive pool, startup versus steady callback costs");
        constexpr int tracks=64,maxActive=8,callbacks=96,loopLength=1536,sourceFrames=65536;
        constexpr double rate=44100.0;
        using Pool=AudioEngine::PlaylistPreparedGraphPoolForTests;
        const auto file=writeStereoWav(0.004f,0.005f,sourceFrames,"multiclip_stress64",true);
        struct Cleanup { juce::File f; ~Cleanup(){f.getParentDirectory().deleteRecursively();} } cleanup{file};
        expect(file.existsAsFile());if(!file.existsAsFile())return;
        for(int frames:{64,256})
            for(int mode=0;mode<2;++mode)
            {
                const int activeCount=mode==0?4:8;
                std::vector<float> reference(static_cast<std::size_t>(callbacks*frames*2));
                for(int route=0;route<3;++route)
                {
                    EngineHarness h;
                    std::array<AudioClip*,maxActive> active{};
                    for(int k=0;k<tracks;++k)
                    {
                        auto* track=h.addTrack("Multi-clip "+juce::String(k));
                        auto* clip=h.clips.createAudioClip("Multi-clip PCM",file);
                        expect(track&&clip);if(!track||!clip)return;
                        const auto loaded=h.audioFiles.loadForClip(clip->getID(),file,true);
                        expect(loaded.success);if(!loaded.success)return;
                        clip->setTrackID(track->getID());clip->setPlaylistId("main");clip->setPlaylistAudible(true);
                        clip->setStartPosition(0);clip->setLength(sourceFrames);
                        clip->setSourceStartSample(0);clip->setSourceEndSample(sourceFrames);
                        if(k<activeCount)
                        {
                            active[static_cast<std::size_t>(k)]=clip;
                            if((mode+k)%2==0)
                            {
                                clip->setTimePitchMode(DAW::TimePitchModeIds::PitchOnly);
                                clip->setPitchTargetFromUI(2.0f+float(k));
                            }
                            else
                            {
                                clip->setTimePitchMode(DAW::TimePitchModeIds::Stretch);
                                clip->setTimeStretch(1.15f+0.05f*float(k));
                            }
                        }
                    }
                    h.engine.setPlaylistResetReuseForTests(true);
                    h.transport.play();h.processBlocks(20);h.transport.setPosition(0);
                    h.transport.setLoopRange(0,loopLength);h.transport.setLooping(true);
                    juce::AudioBuffer<float> buffer(2,frames);
                    const juce::AudioSourceChannelInfo range(buffer);
                    MasterBusEngine master;master.prepare(rate,512);
                    master.getCeiling().setMode(MasterCeilingCore::Mode::Off);
                    master.getDither().setMode(MasterDitherCore::Mode::Off);
                    ClickStateModel clickState;
                    ClickEngineCore click;click.setSubsystems(&h.transport,&clickState);click.prepare(rate,512);
                    ControlRoomEngine room;room.prepare(rate,512);
                    const auto dispatch=[&]{return PlaylistSegmentedMonitorProof::process(h.engine,master,click,room,range,8);};
                    for(int i=0;i<loopLength/frames;++i)expect(dispatch());
                    Pool pool;
                    int duplicates=0,overflow=0;
                    if(route)
                    {
                        expect(pool.bind(nullptr,0)==nullptr);
                        for(std::size_t k=0;k<Pool::capacity;++k)
                        {
                            auto* t=pool.bind(active[k],0);
                            expect(t!=nullptr);if(!t)return;
                            expect(pool.find(active[k])==t);
                            if(pool.bind(active[k],0)==nullptr)++duplicates;
                            t->standby=std::make_unique<ClipIndependentPitchCore>();
                            t->standby->prepare(rate,512,2);
                            t->input.setSize(2,t->standby->maxInputPreRollSamples());
                            t->captureRequested=true;
                        }
                        for(int k=int(Pool::capacity);k<activeCount;++k)
                        {
                            if(pool.bind(active[static_cast<std::size_t>(k)],0)==nullptr)++overflow;
                            expect(pool.find(active[static_cast<std::size_t>(k)])==nullptr);
                        }
                    }
                    using Clock=std::chrono::steady_clock;
                    // One immutable job per slot, threads created before playback.
                    // No worker accesses graph state, or a slot after publishing done.
                    struct Lane
                    {
                        std::atomic<bool> requested{false},allowed{false},done{false};
                        int lead=0;
                        double workUs=0.0;
                        std::thread thread;
                    };
                    struct Workers
                    {
                        std::array<Lane,Pool::capacity> lanes{};
                        std::atomic<bool> stop{false};
                        void drain() noexcept
                        {
                            stop.store(true,std::memory_order_release);
                            for(auto& lane:lanes)lane.allowed.store(true,std::memory_order_release);
                            for(auto& lane:lanes)if(lane.thread.joinable())lane.thread.join();
                        }
                        ~Workers(){drain();}
                    } workers;
                    if(route)
                        for(std::size_t k=0;k<pool.used;++k)
                        {
                            auto& lane=workers.lanes[k];
                            lane.allowed.store(route!=2||k<2,std::memory_order_relaxed);
                            lane.thread=std::thread([&,k]{
                                auto& w=workers.lanes[k];
                                while(!w.requested.load(std::memory_order_acquire))
                                {
                                    if(workers.stop.load(std::memory_order_acquire))return;
                                    std::this_thread::sleep_for(std::chrono::microseconds(50));
                                }
                                while(!w.allowed.load(std::memory_order_acquire))
                                    std::this_thread::sleep_for(std::chrono::microseconds(50));
                                auto& t=pool.tickets[k];
                                const auto start=Clock::now();
                                auto p=t.capturedParams();
                                w.lead=t.standby->prepareStartupSeekForTests(t.input.getArrayOfReadPointers(),2,p);
                                w.workUs=std::chrono::duration<double,std::micro>(Clock::now()-start).count();
                                w.done.store(true,std::memory_order_release);
                            });
                        }
                    int compared=0,failures=0,startups=0,submitted=0,ready=0,missed=0,overlap=0,overruns=0;
                    const double budget=frames*1.0e6/rate;
                    const auto period=std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(frames/rate));
                    auto next=Clock::now();
                    std::array<double,callbacks> times{};
                    double gateUs=0.0,boundaryUs=0.0,otherStartupMaxUs=0.0,steadyMaxUs=0.0;
                    int startupBlocks=0,startupOver=0,steadyOver=0;
                    std::array<bool,Pool::capacity> admitted{};
                    double maxDelta=0.0;
                    float peak=0.f;
                    for(int i=0;i<callbacks;++i)
                    {
                        const auto pos=h.transport.getPosition();
                        const bool boundary=i==loopLength/frames;
                        if(route&&boundary)
                        {
                            // Forced positive controls wait only OUTSIDE the timed
                            // owner path, while slots 2/3 cannot finish by design.
                            if(route==2)
                            {
                                const auto start=Clock::now();
                                const auto limit=start+std::chrono::seconds(15);
                                while((!workers.lanes[0].done.load(std::memory_order_acquire)
                                    ||!workers.lanes[1].done.load(std::memory_order_acquire))&&Clock::now()<limit)
                                    std::this_thread::sleep_for(std::chrono::microseconds(100));
                                gateUs=std::chrono::duration<double,std::micro>(Clock::now()-start).count();
                            }
                        }
                        const auto start=Clock::now();
                        if(route&&boundary)
                        {
                            if(pos!=0)++failures;
                            for(std::size_t k=0;k<pool.used;++k)
                            {
                                auto& w=workers.lanes[k];
                                auto& t=pool.tickets[k];
                                if(w.done.load(std::memory_order_acquire))
                                {
                                    ++ready;admitted[k]=true;
                                    if(w.lead!=t.preRoll||w.lead<=0)++failures;
                                    else t.armed=true;
                                }
                                else ++missed;
                            }
                        }
                        if(route&&i>0)
                        {
                            bool pending=false;
                            for(std::size_t k=0;k<pool.used;++k)
                                pending=pending||!workers.lanes[k].done.load(std::memory_order_acquire);
                            if(pending)++overlap;
                        }
                        AudioEngine::PlaylistGraphProfileForTests profile;
                        if(route)profile.preparedPool=&pool;
                        h.engine.setPlaylistGraphProfileForTests(&profile);
                        const bool ok=dispatch();
                        h.engine.setPlaylistGraphProfileForTests(nullptr);
                        const auto us=std::chrono::duration<double,std::micro>(Clock::now()-start).count();
                        times[static_cast<std::size_t>(i)]=us;
                        if(us>budget)++overruns;
                        if(profile.startupCalls>0)
                        {
                            ++startupBlocks;if(us>budget)++startupOver;
                            if(!boundary)otherStartupMaxUs=std::max(otherStartupMaxUs,us);
                        }
                        else
                        {
                            if(us>budget)++steadyOver;
                            steadyMaxUs=std::max(steadyMaxUs,us);
                        }
                        if(profile.independentCalls!=activeCount)++failures;
                        if(boundary)
                        {
                            boundaryUs=us;
                            if(route==2)
                                for(auto& w:workers.lanes)w.allowed.store(true,std::memory_order_release);
                        }
                        if(!ok||h.transport.getPosition()!=(pos+frames)%loopLength)++failures;
                        startups+=profile.startupCalls;
                        for(int ch=0;ch<2;++ch)
                            for(int j=0;j<frames;++j)
                            {
                                const auto v=buffer.getSample(ch,j);
                                const auto idx=static_cast<std::size_t>((i*2+ch)*frames+j);
                                if(!std::isfinite(v)){++failures;continue;}
                                peak=std::max(peak,std::abs(v));
                                if(route)
                                {
                                    ++compared;
                                    const auto delta=std::abs(double(v)-double(reference[idx]));
                                    maxDelta=std::max(maxDelta,delta);
                                    if(delta>1.0e-5)++failures;
                                }
                                else reference[idx]=v;
                            }
                        if(route&&i==0)
                        {
                            for(std::size_t k=0;k<pool.used;++k)
                            {
                                auto& t=pool.tickets[k];
                                if(t.captures!=1){++failures;t.captureRequested=false;continue;}
                                workers.lanes[k].requested.store(true,std::memory_order_release);
                                ++submitted;
                            }
                        }
                        next+=period;
                        std::this_thread::sleep_until(next);
                    }
                    workers.drain();
                    int completed=0,late=0;
                    double workerMaxUs=0.0;
                    for(std::size_t k=0;k<pool.used;++k)
                    {
                        const auto& w=workers.lanes[k];
                        if(w.done.load(std::memory_order_acquire))
                        {
                            ++completed;if(!admitted[k])++late;
                            if(w.lead<=0||w.lead!=pool.tickets[k].preRoll)++failures;
                            workerMaxUs=std::max(workerMaxUs,w.workUs);
                        }
                    }
                    std::sort(times.begin(),times.end());
                    h.engine.setPlaylistResetReuseForTests(false);h.transport.stop();
                    int captures=0,hits=0,rejected=0;
                    for(std::size_t k=0;k<pool.used;++k)
                    {
                        auto& t=pool.tickets[k];
                        captures+=t.captures;hits+=t.hits;rejected+=t.rejected;
                        expectEquals(t.captures,1);
                        expectEquals(t.hits,admitted[k]?1:0);
                        expectEquals(t.rejected,0);
                        expect(!t.armed&&!t.captureRequested);
                    }
                    expectEquals(failures,0);expect(peak>1.0e-5f);
                    expectEquals(int(pool.used),route?4:0);
                    expectEquals(duplicates,route?4:0);expectEquals(overflow,route?activeCount-4:0);
                    expectEquals(captures,route?4:0);expectEquals(submitted,route?4:0);
                    expectEquals(completed,submitted);expectEquals(ready+missed,submitted);
                    expectEquals(hits,ready);expectEquals(rejected,0);expectEquals(late,missed);
                    if(route==2){expectEquals(ready,2);expectEquals(missed,2);expect(overlap>0);}
                    expectEquals(compared,route?callbacks*frames*2:0);
                    expectEquals(startups,activeCount*callbacks*frames/loopLength-hits);
                    expectEquals(startupBlocks,callbacks*frames/loopLength-int(hits==activeCount));
                    expectEquals(startupOver+steadyOver,overruns);
                    expect(peak<1.0f); // keep the parity comparison out of hard clipping
                    expect(steadyMaxUs>0.0);
                    logMessage("[PLAYLIST-STRESS64] block="+juce::String(frames)
                        +" mode="+juce::String(mode)+" route="+juce::String(route)
                        +" callbacks=96 tracks=64 active="+juce::String(activeCount)+" captures="+juce::String(captures)
                        +" submitted="+juce::String(submitted)+" completed="+juce::String(completed)
                        +" ready="+juce::String(ready)+" missed="+juce::String(missed)
                        +" late="+juce::String(late)+" overlap="+juce::String(overlap)
                        +" hits="+juce::String(hits)
                        +" rejected="+juce::String(rejected)+" duplicates="+juce::String(duplicates)
                        +" overflow="+juce::String(overflow)+" startups="+juce::String(startups)
                        +" compared="+juce::String(compared)+" worker_max_us="+juce::String(workerMaxUs,3)
                        +" boundary_us="+juce::String(boundaryUs,3)
                        +" startup_other_max_us="+juce::String(otherStartupMaxUs,3)
                        +" steady_max_us="+juce::String(steadyMaxUs,3)
                        +" p50_us="+juce::String((times[47]+times[48])*0.5,3)
                        +" p95_us="+juce::String(times[91],3)
                        +" p99_us="+juce::String(times.back(),3)
                        +" startup_blocks="+juce::String(startupBlocks)
                        +" startup_over="+juce::String(startupOver)+" steady_over="+juce::String(steadyOver)
                        +" budget_us="+juce::String(budget,3)+" gate_us="+juce::String(gateUs,3)
                        +" overruns="+juce::String(overruns)+" max_delta="+juce::String(maxDelta,9)
                        +" failures="+juce::String(failures));
                }
            }
    }
};
static Playlist64TrackPredictiveStressTests playlist64TrackPredictiveStressTests;

class PlaylistExtendedPredictiveStressTests final : public juce::UnitTest
{
public:
    PlaylistExtendedPredictiveStressTests()
        : juce::UnitTest("playlist.pitch.startup.graph.multiclip.extended.stress","APEX.Arrangement") {}
    void runTest() override
    {
        using namespace ArrangementEditor;
        beginTest("64-track paced graph at native 44.1/48 kHz, 64/128/256 samples and 4/8 workers");
        constexpr int tracks=64,maxActive=8,callbacks=96,loopLength=1536,sourceFrames=65536;
        using Pool=AudioEngine::PlaylistPreparedGraphPoolForTests;
        for(int rate:{44100,48000})
        {
        const auto file=writeStereoWav(0.004f,0.005f,sourceFrames,"multiclip_extended_stress",true,rate);
        struct Cleanup { juce::File f; ~Cleanup(){f.getParentDirectory().deleteRecursively();} } cleanup{file};
        expect(file.existsAsFile());if(!file.existsAsFile())return;
        for(int frames:{64,128,256})
            for(int mode=0;mode<2;++mode)
            {
                const int activeCount=mode==0?4:8;
                std::vector<float> reference(static_cast<std::size_t>(callbacks*frames*2));
                for(int route=0;route<3;++route)
                {
                    EngineHarness h(rate);
                    std::array<AudioClip*,maxActive> active{};
                    for(int k=0;k<tracks;++k)
                    {
                        auto* track=h.addTrack("Multi-clip "+juce::String(k));
                        auto* clip=h.clips.createAudioClip("Multi-clip PCM",file);
                        expect(track&&clip);if(!track||!clip)return;
                        const auto loaded=h.audioFiles.loadForClip(clip->getID(),file,true);
                        expect(loaded.success);if(!loaded.success)return;
                        clip->setTrackID(track->getID());clip->setPlaylistId("main");clip->setPlaylistAudible(true);
                        clip->setStartPosition(0);clip->setLength(sourceFrames);
                        clip->setSourceStartSample(0);clip->setSourceEndSample(sourceFrames);
                        if(k<activeCount)
                        {
                            active[static_cast<std::size_t>(k)]=clip;
                            if((mode+k)%2==0)
                            {
                                clip->setTimePitchMode(DAW::TimePitchModeIds::PitchOnly);
                                clip->setPitchTargetFromUI(2.0f+float(k));
                            }
                            else
                            {
                                clip->setTimePitchMode(DAW::TimePitchModeIds::Stretch);
                                clip->setTimeStretch(1.15f+0.05f*float(k));
                            }
                        }
                    }
                    h.engine.setPlaylistResetReuseForTests(true);
                    h.transport.play();h.processBlocks(20);h.transport.setPosition(0);
                    h.transport.setLoopRange(0,loopLength);h.transport.setLooping(true);
                    juce::AudioBuffer<float> buffer(2,frames);
                    const juce::AudioSourceChannelInfo range(buffer);
                    MasterBusEngine master;master.prepare(rate,512);
                    master.getCeiling().setMode(MasterCeilingCore::Mode::Off);
                    master.getDither().setMode(MasterDitherCore::Mode::Off);
                    ClickStateModel clickState;
                    ClickEngineCore click;click.setSubsystems(&h.transport,&clickState);click.prepare(rate,512);
                    ControlRoomEngine room;room.prepare(rate,512);
                    const auto dispatch=[&]{return PlaylistSegmentedMonitorProof::process(h.engine,master,click,room,range,8);};
                    for(int i=0;i<loopLength/frames;++i)expect(dispatch());
                    Pool pool;
                    int duplicates=0,overflow=0;
                    if(route)
                    {
                        expect(pool.bind(nullptr,0)==nullptr);
                        expect(pool.configureBudget(activeCount,activeCount,1000,100,100));
                        expectEquals(int(pool.limit()),activeCount);
                        for(std::size_t k=0;k<pool.limit();++k)
                        {
                            auto* t=pool.bind(active[k],0);
                            expect(t!=nullptr);if(!t)return;
                            expect(pool.find(active[k])==t);
                            if(pool.bind(active[k],0)==nullptr)++duplicates;
                            t->standby=std::make_unique<ClipIndependentPitchCore>();
                            t->standby->prepare(rate,512,2);
                            t->input.setSize(2,t->standby->maxInputPreRollSamples());
                            t->captureRequested=true;
                        }
                        for(int k=int(pool.limit());k<activeCount;++k)
                        {
                            if(pool.bind(active[static_cast<std::size_t>(k)],0)==nullptr)++overflow;
                            expect(pool.find(active[static_cast<std::size_t>(k)])==nullptr);
                        }
                    }
                    using Clock=std::chrono::steady_clock;
                    // One immutable job per slot, threads created before playback.
                    // No worker accesses graph state, or a slot after publishing done.
                    struct Lane
                    {
                        std::atomic<bool> requested{false},allowed{false},done{false};
                        int lead=0;
                        double workUs=0.0;
                        std::thread thread;
                    };
                    struct Workers
                    {
                        std::array<Lane,Pool::maxCapacity> lanes{};
                        std::atomic<bool> stop{false};
                        void drain() noexcept
                        {
                            stop.store(true,std::memory_order_release);
                            for(auto& lane:lanes)lane.allowed.store(true,std::memory_order_release);
                            for(auto& lane:lanes)if(lane.thread.joinable())lane.thread.join();
                        }
                        ~Workers(){drain();}
                    } workers;
                    if(route)
                        for(std::size_t k=0;k<pool.used;++k)
                        {
                            auto& lane=workers.lanes[k];
                            lane.allowed.store(route!=2||k<pool.used/2,std::memory_order_relaxed);
                            lane.thread=std::thread([&,k]{
                                auto& w=workers.lanes[k];
                                while(!w.requested.load(std::memory_order_acquire))
                                {
                                    if(workers.stop.load(std::memory_order_acquire))return;
                                    std::this_thread::sleep_for(std::chrono::microseconds(50));
                                }
                                while(!w.allowed.load(std::memory_order_acquire))
                                    std::this_thread::sleep_for(std::chrono::microseconds(50));
                                auto& t=pool.tickets[k];
                                const auto start=Clock::now();
                                auto p=t.capturedParams();
                                w.lead=t.standby->prepareStartupSeekForTests(t.input.getArrayOfReadPointers(),2,p);
                                w.workUs=std::chrono::duration<double,std::micro>(Clock::now()-start).count();
                                w.done.store(true,std::memory_order_release);
                            });
                        }
                    int compared=0,failures=0,startups=0,submitted=0,ready=0,missed=0,overlap=0,overruns=0;
                    const double budget=frames*1.0e6/rate;
                    // Both operands are integral in the dual-rate matrix.
                    const auto period=std::chrono::duration_cast<Clock::duration>(
                        std::chrono::duration<double>(static_cast<double>(frames)/rate));
                    const double periodUs=std::chrono::duration<double,std::micro>(period).count();
                    expect(period>Clock::duration::zero());
                    expect(std::abs(periodUs-budget)<1.0);
                    const auto paceStart=Clock::now();
                    auto next=paceStart;
                    double maxScheduleLagUs=0.0, boundaryGraphUs=0.0;
                    double startupGraphMaxUs=0.0, steadyGraphMaxUs=0.0;
                    double boundaryClickUs=0.0,boundaryMasterUs=0.0,boundaryMonitorUs=0.0;
                    const auto tickFrequency=juce::Time::getHighResolutionTicksPerSecond();
                    const auto ticksToUs=[&](int64_t ticks){return ticks*1.0e6/tickFrequency;};
                    std::array<double,callbacks> times{};
                    double gateUs=0.0,boundaryUs=0.0,otherStartupMaxUs=0.0,steadyMaxUs=0.0;
                    int startupBlocks=0,startupOver=0,steadyOver=0;
                    std::array<bool,Pool::maxCapacity> admitted{};
                    double maxDelta=0.0;
                    float peak=0.f;
                    for(int i=0;i<callbacks;++i)
                    {
                        const auto pos=h.transport.getPosition();
                        maxScheduleLagUs=std::max(maxScheduleLagUs,
                            std::chrono::duration<double,std::micro>(Clock::now()-next).count());
                        const bool boundary=i==loopLength/frames;
                        if(route&&boundary)
                        {
                            // Forced positive controls wait only OUTSIDE the timed
                            // owner path, while slots 2/3 cannot finish by design.
                            if(route==2)
                            {
                                const auto start=Clock::now();
                                const auto limit=start+std::chrono::seconds(15);
                                for(;;)
                                {
                                    bool all=true;
                                    for(std::size_t k=0;k<pool.used/2;++k)
                                        if(!workers.lanes[k].done.load(std::memory_order_acquire))all=false;
                                    if(all||Clock::now()>=limit)break;
                                    std::this_thread::sleep_for(std::chrono::microseconds(100));
                                }
                                gateUs=std::chrono::duration<double,std::micro>(Clock::now()-start).count();
                            }
                        }
                        const auto start=Clock::now();
                        if(route&&boundary)
                        {
                            if(pos!=0)++failures;
                            for(std::size_t k=0;k<pool.used;++k)
                            {
                                auto& w=workers.lanes[k];
                                auto& t=pool.tickets[k];
                                if(w.done.load(std::memory_order_acquire))
                                {
                                    ++ready;admitted[k]=true;
                                    if(w.lead!=t.preRoll||w.lead<=0)++failures;
                                    else t.armed=true;
                                }
                                else ++missed;
                            }
                        }
                        if(route&&i>0)
                        {
                            bool pending=false;
                            for(std::size_t k=0;k<pool.used;++k)
                                pending=pending||!workers.lanes[k].done.load(std::memory_order_acquire);
                            if(pending)++overlap;
                        }
                        AudioEngine::PlaylistGraphProfileForTests profile;
                        if(route)profile.preparedPool=&pool;
                        h.engine.setPlaylistGraphProfileForTests(&profile);
                        PlaylistSegmentedMonitorProof::StageProfile stages;
                        const bool ok=PlaylistSegmentedMonitorProof::processWithOutcome(
                            h.engine,master,click,room,range,8,&stages)
                            ==PlaylistSegmentedMonitorProof::Outcome::Completed;
                        h.engine.setPlaylistGraphProfileForTests(nullptr);
                        const auto us=std::chrono::duration<double,std::micro>(Clock::now()-start).count();
                        times[static_cast<std::size_t>(i)]=us;
                        const double graphUs=ticksToUs(stages.graphAndGuardsTicks);
                        if(profile.startupCalls>0)startupGraphMaxUs=std::max(startupGraphMaxUs,graphUs);
                        else steadyGraphMaxUs=std::max(steadyGraphMaxUs,graphUs);
                        if(boundary)
                        {
                            boundaryGraphUs=graphUs;
                            boundaryClickUs=ticksToUs(stages.clickTicks);
                            boundaryMasterUs=ticksToUs(stages.masterAndSumTicks);
                            boundaryMonitorUs=ticksToUs(stages.monitorTicks);
                        }
                        if(stages.segments!=1||graphUs<0.0)++failures;
                        if(us>budget)++overruns;
                        if(profile.startupCalls>0)
                        {
                            ++startupBlocks;if(us>budget)++startupOver;
                            if(!boundary)otherStartupMaxUs=std::max(otherStartupMaxUs,us);
                        }
                        else
                        {
                            if(us>budget)++steadyOver;
                            steadyMaxUs=std::max(steadyMaxUs,us);
                        }
                        if(profile.independentCalls!=activeCount)++failures;
                        if(boundary)
                        {
                            boundaryUs=us;
                            if(route==2)
                                for(auto& w:workers.lanes)w.allowed.store(true,std::memory_order_release);
                        }
                        if(!ok||h.transport.getPosition()!=(pos+frames)%loopLength)++failures;
                        startups+=profile.startupCalls;
                        for(int ch=0;ch<2;++ch)
                            for(int j=0;j<frames;++j)
                            {
                                const auto v=buffer.getSample(ch,j);
                                const auto idx=static_cast<std::size_t>((i*2+ch)*frames+j);
                                if(!std::isfinite(v)){++failures;continue;}
                                peak=std::max(peak,std::abs(v));
                                if(route)
                                {
                                    ++compared;
                                    const auto delta=std::abs(double(v)-double(reference[idx]));
                                    maxDelta=std::max(maxDelta,delta);
                                    if(delta>1.0e-5)++failures;
                                }
                                else reference[idx]=v;
                            }
                        if(route&&i==0)
                        {
                            for(std::size_t k=0;k<pool.used;++k)
                            {
                                auto& t=pool.tickets[k];
                                if(t.captures!=1){++failures;t.captureRequested=false;continue;}
                                workers.lanes[k].requested.store(true,std::memory_order_release);
                                ++submitted;
                            }
                        }
                        next+=period;
                        std::this_thread::sleep_until(next);
                    }
                    const auto pacedElapsedUs=std::chrono::duration<double,std::micro>(Clock::now()-paceStart).count();
                    expect(pacedElapsedUs+1.0>=periodUs*callbacks);
                    workers.drain();
                    int completed=0,late=0;
                    double workerMaxUs=0.0;
                    for(std::size_t k=0;k<pool.used;++k)
                    {
                        const auto& w=workers.lanes[k];
                        if(w.done.load(std::memory_order_acquire))
                        {
                            ++completed;if(!admitted[k])++late;
                            if(w.lead<=0||w.lead!=pool.tickets[k].preRoll)++failures;
                            workerMaxUs=std::max(workerMaxUs,w.workUs);
                        }
                    }
                    std::sort(times.begin(),times.end());
                    h.engine.setPlaylistResetReuseForTests(false);h.transport.stop();
                    int captures=0,hits=0,rejected=0;
                    for(std::size_t k=0;k<pool.used;++k)
                    {
                        auto& t=pool.tickets[k];
                        captures+=t.captures;hits+=t.hits;rejected+=t.rejected;
                        expectEquals(t.captures,1);
                        expectEquals(t.hits,admitted[k]?1:0);
                        expectEquals(t.rejected,0);
                        expect(!t.armed&&!t.captureRequested);
                    }
                    expectEquals(failures,0);expect(peak>1.0e-5f);
                    expectEquals(int(pool.used),route?activeCount:0);
                    expectEquals(duplicates,route?activeCount:0);expectEquals(overflow,0);
                    expectEquals(captures,route?activeCount:0);expectEquals(submitted,route?activeCount:0);
                    expectEquals(completed,submitted);expectEquals(ready+missed,submitted);
                    expectEquals(hits,ready);expectEquals(rejected,0);expectEquals(late,missed);
                    if(route==2){expectEquals(ready,activeCount/2);expectEquals(missed,activeCount/2);expect(overlap>0);}
                    expectEquals(compared,route?callbacks*frames*2:0);
                    expectEquals(startups,activeCount*callbacks*frames/loopLength-hits);
                    expectEquals(startupBlocks,callbacks*frames/loopLength-int(hits==activeCount));
                    expectEquals(startupOver+steadyOver,overruns);
                    expect(peak<1.0f); // keep the parity comparison out of hard clipping
                    expect(steadyMaxUs>0.0);
                    // Separate marker preserves the existing strict evidence parser.
                    logMessage("[PLAYLIST-STARTUP-ATTRIBUTION] rate="+juce::String(rate)
                        +" block="+juce::String(frames)+" mode="+juce::String(mode)
                        +" route="+juce::String(route)+" callbacks="+juce::String(callbacks)
                        +" period_us="+juce::String(periodUs,3)
                        +" elapsed_us="+juce::String(pacedElapsedUs,3)
                        +" schedule_lag_max_us="+juce::String(maxScheduleLagUs,3)
                        +" boundary_graph_us="+juce::String(boundaryGraphUs,3)
                        +" boundary_click_us="+juce::String(boundaryClickUs,3)
                        +" boundary_master_us="+juce::String(boundaryMasterUs,3)
                        +" boundary_monitor_us="+juce::String(boundaryMonitorUs,3)
                        +" startup_graph_max_us="+juce::String(startupGraphMaxUs,3)
                        +" steady_graph_max_us="+juce::String(steadyGraphMaxUs,3));
                    logMessage("[PLAYLIST-EXTENDED-STRESS] rate="+juce::String(rate)+" block="+juce::String(frames)
                        +" mode="+juce::String(mode)+" route="+juce::String(route)
                        +" callbacks=96 tracks=64 active="+juce::String(activeCount)+" captures="+juce::String(captures)
                        +" submitted="+juce::String(submitted)+" completed="+juce::String(completed)
                        +" ready="+juce::String(ready)+" missed="+juce::String(missed)
                        +" late="+juce::String(late)+" overlap="+juce::String(overlap)
                        +" hits="+juce::String(hits)
                        +" rejected="+juce::String(rejected)+" duplicates="+juce::String(duplicates)
                        +" overflow="+juce::String(overflow)+" startups="+juce::String(startups)
                        +" compared="+juce::String(compared)+" worker_max_us="+juce::String(workerMaxUs,3)
                        +" boundary_us="+juce::String(boundaryUs,3)
                        +" startup_other_max_us="+juce::String(otherStartupMaxUs,3)
                        +" steady_max_us="+juce::String(steadyMaxUs,3)
                        +" p50_us="+juce::String((times[47]+times[48])*0.5,3)
                        +" p95_us="+juce::String(times[91],3)
                        +" p99_us="+juce::String(times.back(),3)
                        +" startup_blocks="+juce::String(startupBlocks)
                        +" startup_over="+juce::String(startupOver)+" steady_over="+juce::String(steadyOver)
                        +" budget_us="+juce::String(budget,3)+" gate_us="+juce::String(gateUs,3)
                        +" overruns="+juce::String(overruns)+" max_delta="+juce::String(maxDelta,9)
                        +" failures="+juce::String(failures));
                }
            }
        }
    }
};
static PlaylistExtendedPredictiveStressTests playlistExtendedPredictiveStressTests;

class PlaylistAsyncGraphWorkerTests final : public juce::UnitTest
{
public:
    PlaylistAsyncGraphWorkerTests()
        : juce::UnitTest("playlist.pitch.startup.graph.async.worker","APEX.Arrangement") {}
    void runTest() override
    {
        using namespace ArrangementEditor;
        beginTest("Paced graph playback with concurrent pre-roll and deterministic late fallback");
        constexpr int tracks=8,callbacks=48,loopLength=1536,sourceFrames=65536;
        constexpr double rate=44100.0;
        const auto file=writeStereoWav(0.07f,0.09f,sourceFrames,"async_graph_worker",true);
        struct Cleanup { juce::File f; ~Cleanup(){f.getParentDirectory().deleteRecursively();} } cleanup{file};
        expect(file.existsAsFile());if(!file.existsAsFile())return;
        const double hz=double(juce::Time::getHighResolutionTicksPerSecond());
        expect(hz>0.0);if(hz<=0.0)return;
        for(int frames:{64,256})
            for(int mode=0;mode<2;++mode)
            {
                std::vector<float> reference(static_cast<std::size_t>(callbacks*frames*2));
                for(int route=0;route<3;++route)
                {
                    EngineHarness h;
                    AudioClip* active=nullptr;
                    for(int k=0;k<tracks;++k)
                    {
                        auto* track=h.addTrack("Prepared graph "+juce::String(k));
                        auto* clip=h.clips.createAudioClip("Prepared PCM",file);
                        expect(track&&clip);if(!track||!clip)return;
                        const auto loaded=h.audioFiles.loadForClip(clip->getID(),file,true);
                        expect(loaded.success);if(!loaded.success)return;
                        clip->setTrackID(track->getID());clip->setPlaylistId("main");clip->setPlaylistAudible(true);
                        clip->setStartPosition(0);clip->setLength(sourceFrames);
                        clip->setSourceStartSample(0);clip->setSourceEndSample(sourceFrames);
                        if(k==0)
                        {
                            active=clip;
                            if(mode==0){clip->setTimePitchMode(DAW::TimePitchModeIds::PitchOnly);clip->setPitchTargetFromUI(3.0f);}
                            else{clip->setTimePitchMode(DAW::TimePitchModeIds::Stretch);clip->setTimeStretch(1.25f);}
                        }
                    }
                    h.engine.setPlaylistResetReuseForTests(true);
                    h.transport.play();h.processBlocks(20);h.transport.setPosition(0);
                    h.transport.setLoopRange(0,loopLength);h.transport.setLooping(true);
                    juce::AudioBuffer<float> buffer(2,frames);
                    const juce::AudioSourceChannelInfo range(buffer);
                    MasterBusEngine master;master.prepare(rate,512);
                    master.getCeiling().setMode(MasterCeilingCore::Mode::Off);
                    master.getDither().setMode(MasterDitherCore::Mode::Off);
                    ClickStateModel clickState;
                    ClickEngineCore click;click.setSubsystems(&h.transport,&clickState);click.prepare(rate,512);
                    ControlRoomEngine room;room.prepare(rate,512);
                    const auto dispatch=[&]{return PlaylistSegmentedMonitorProof::process(h.engine,master,click,room,range,8);};
                    for(int i=0;i<loopLength/frames;++i)expect(dispatch());
                    AudioEngine::PlaylistPreparedGraphDispatchForTests ticket;
                    ticket.target=active;ticket.position=0;
                    if(route)
                    {
                        ticket.standby=std::make_unique<ClipIndependentPitchCore>();
                        ticket.standby->prepare(rate,512,2);
                        ticket.input.setSize(2,ticket.standby->maxInputPreRollSamples());
                        ticket.captureRequested=true;
                    }
                    int compared=0,failures=0,startups=0,overruns=0,overlapCallbacks=0;
                    int readyAtBoundary=0,missedBoundary=0;
                    double maxDelta=0.0,prepareUs=0.0,boundaryUs=0.0;
                    std::array<double,callbacks> times{};
                    float peak=0.f;
                    std::atomic<bool> requested{false},allowWork{route!=2},done{false},stop{false};
                    int lead=0;
                    std::thread worker;
                    // The worker is alive across actual graph callbacks. Only
                    // the fixture sleeps to emulate device cadence; dispatch()
                    // never waits for the worker. Ticket capture data is
                    // immutable after requested release; the standby is worker
                    // owned until done acquire. No graph pointers on the worker.
                    if(route)
                        worker=std::thread([&]{
                            while((!requested.load(std::memory_order_acquire)||
                                   !allowWork.load(std::memory_order_acquire))&&
                                  !stop.load(std::memory_order_relaxed))
                                std::this_thread::yield();
                            if(!requested.load(std::memory_order_acquire)||
                               !allowWork.load(std::memory_order_acquire))return;
                            const auto started=juce::Time::getHighResolutionTicks();
                            auto p=ticket.capturedParams();
                            lead=ticket.standby->prepareStartupSeekForTests(ticket.input.getArrayOfReadPointers(),2,p);
                            prepareUs=(juce::Time::getHighResolutionTicks()-started)*1.0e6/hz;
                            done.store(true,std::memory_order_release);
                        });
                    const auto period=std::chrono::duration_cast<std::chrono::steady_clock::duration>(
                        std::chrono::duration<double>(frames/rate));
                    const double budget=frames*1.0e6/rate;
                    auto next=std::chrono::steady_clock::now();
                    for(int i=0;i<callbacks;++i)
                    {
                        const auto pos=h.transport.getPosition();
                        const bool boundary=i==loopLength/frames;
                        if(route&&boundary)
                        {
                            // Exactly one acquire attempt for this intended loop.
                            // A late result is never applied at another boundary.
                            if(done.load(std::memory_order_acquire)&&lead==ticket.preRoll&&lead>0)
                            {++readyAtBoundary;ticket.armed=true;}
                            else ++missedBoundary;
                        }
                        if(route&&requested.load(std::memory_order_relaxed)&&!done.load(std::memory_order_acquire))
                            ++overlapCallbacks;
                        AudioEngine::PlaylistGraphProfileForTests profile;
                        if(route)profile.preparedDispatch=&ticket;
                        h.engine.setPlaylistGraphProfileForTests(&profile);
                        const auto start=juce::Time::getHighResolutionTicks();
                        const bool ok=dispatch();
                        const double elapsed=(juce::Time::getHighResolutionTicks()-start)*1.0e6/hz;
                        h.engine.setPlaylistGraphProfileForTests(nullptr);
                        times[static_cast<std::size_t>(i)]=elapsed;
                        if(elapsed>budget)++overruns;
                        if(boundary)
                        {
                            boundaryUs=elapsed;
                            if(pos!=0)++failures;
                            if(route==2)allowWork.store(true,std::memory_order_release);
                        }
                        if(!ok||h.transport.getPosition()!=(pos+frames)%loopLength)++failures;
                        startups+=profile.startupCalls;
                        for(int ch=0;ch<2;++ch)
                            for(int j=0;j<frames;++j)
                            {
                                const auto v=buffer.getSample(ch,j);
                                const auto idx=static_cast<std::size_t>((i*2+ch)*frames+j);
                                if(!std::isfinite(v)){++failures;continue;}
                                peak=std::max(peak,std::abs(v));
                                if(route)
                                {
                                    ++compared;
                                    const auto delta=std::abs(double(v)-double(reference[idx]));
                                    maxDelta=std::max(maxDelta,delta);
                                    if(delta>1.0e-5)++failures;
                                }
                                else reference[idx]=v;
                            }
                        if(route&&ticket.captures==1&&!requested.load(std::memory_order_relaxed))
                            requested.store(true,std::memory_order_release);
                        next+=period;
                        std::this_thread::sleep_until(next);
                    }
                    stop.store(true,std::memory_order_relaxed);
                    if(worker.joinable())worker.join();
                    std::sort(times.begin(),times.end());
                    h.engine.setPlaylistResetReuseForTests(false);h.transport.stop();
                    expectEquals(failures,0);expect(peak>1.0e-5f);
                    if(route)
                    {
                        expect(done.load(std::memory_order_acquire));expect(lead>0&&lead==ticket.preRoll);
                        expectEquals(ticket.captures,1);
                        expectEquals(readyAtBoundary+missedBoundary,1);
                        expectEquals(ticket.hits,readyAtBoundary);
                        expectEquals(ticket.rejected,0);
                        expect(!ticket.armed);expectEquals(compared,callbacks*frames*2);
                        if(route==2)
                        {
                            expectEquals(missedBoundary,1);expectEquals(ticket.hits,0);
                            expect(overlapCallbacks>0);
                        }
                        // An ordinary worker miss is a measured scheduling
                        // outcome, not a correctness failure on shared CI.
                    }
                    logMessage("[PLAYLIST-ASYNC-GRAPH] block="+juce::String(frames)
                        +" mode="+juce::String(mode)+" route="+juce::String(route)
                        +" callbacks=48 captures="+juce::String(ticket.captures)
                        +" ready="+juce::String(readyAtBoundary)+" missed="+juce::String(missedBoundary)
                        +" hits="+juce::String(ticket.hits)+" rejected="+juce::String(ticket.rejected)
                        +" overlap="+juce::String(overlapCallbacks)+" startups="+juce::String(startups)
                        +" compared="+juce::String(compared)+" prepare_us="+juce::String(prepareUs,3)
                        +" boundary_us="+juce::String(boundaryUs,3)+" p99_us="+juce::String(times.back(),3)
                        +" budget_us="+juce::String(budget,3)+" overruns="+juce::String(overruns)
                        +" max_delta="+juce::String(maxDelta,9)+" failures="+juce::String(failures));
                }
            }
    }
};
static PlaylistAsyncGraphWorkerTests playlistAsyncGraphWorkerTests;

class PlaylistContinuousRefillTests final : public juce::UnitTest
{
public:
    PlaylistContinuousRefillTests()
        : juce::UnitTest("playlist.pitch.startup.graph.continuous.refill","APEX.Arrangement") {}
    void runTest() override
    {
        using namespace ArrangementEditor;
        beginTest("Persistent worker, repeated graph swaps and safe recycling after missed loops");
        constexpr int tracks=8,loops=6,loopLength=1536,sourceFrames=65536;
        constexpr double rate=44100.0;
        const auto file=writeStereoWav(0.07f,0.09f,sourceFrames,"continuous_refill",true);
        struct Cleanup { juce::File f; ~Cleanup(){f.getParentDirectory().deleteRecursively();} } cleanup{file};
        expect(file.existsAsFile());if(!file.existsAsFile())return;
        const double hz=double(juce::Time::getHighResolutionTicksPerSecond());
        expect(hz>0.0);if(hz<=0.0)return;
        for(int frames:{64,256})
            for(int mode=0;mode<2;++mode)
            {
                const int callbacks=loops*loopLength/frames;
                std::vector<float> reference(static_cast<std::size_t>(callbacks*frames*2));
                for(int route=0;route<3;++route)
                {
                    EngineHarness h;
                    AudioClip* active=nullptr;
                    for(int k=0;k<tracks;++k)
                    {
                        auto* track=h.addTrack("Prepared graph "+juce::String(k));
                        auto* clip=h.clips.createAudioClip("Prepared PCM",file);
                        expect(track&&clip);if(!track||!clip)return;
                        const auto loaded=h.audioFiles.loadForClip(clip->getID(),file,true);
                        expect(loaded.success);if(!loaded.success)return;
                        clip->setTrackID(track->getID());clip->setPlaylistId("main");clip->setPlaylistAudible(true);
                        clip->setStartPosition(0);clip->setLength(sourceFrames);
                        clip->setSourceStartSample(0);clip->setSourceEndSample(sourceFrames);
                        if(k==0)
                        {
                            active=clip;
                            if(mode==0){clip->setTimePitchMode(DAW::TimePitchModeIds::PitchOnly);clip->setPitchTargetFromUI(3.0f);}
                            else{clip->setTimePitchMode(DAW::TimePitchModeIds::Stretch);clip->setTimeStretch(1.25f);}
                        }
                    }
                    h.engine.setPlaylistResetReuseForTests(true);
                    h.transport.play();h.processBlocks(20);h.transport.setPosition(0);
                    h.transport.setLoopRange(0,loopLength);h.transport.setLooping(true);
                    juce::AudioBuffer<float> buffer(2,frames);
                    const juce::AudioSourceChannelInfo range(buffer);
                    MasterBusEngine master;master.prepare(rate,512);
                    master.getCeiling().setMode(MasterCeilingCore::Mode::Off);
                    master.getDither().setMode(MasterDitherCore::Mode::Off);
                    ClickStateModel clickState;
                    ClickEngineCore click;click.setSubsystems(&h.transport,&clickState);click.prepare(rate,512);
                    ControlRoomEngine room;room.prepare(rate,512);
                    const auto dispatch=[&]{return PlaylistSegmentedMonitorProof::process(h.engine,master,click,room,range,8);};
                    for(int i=0;i<loopLength/frames;++i)expect(dispatch());
                    AudioEngine::PlaylistPreparedGraphDispatchForTests ticket;
                    ticket.target=active;ticket.position=0;
                    if(route)
                    {
                        ticket.standby=std::make_unique<ClipIndependentPitchCore>();
                        ticket.standby->prepare(rate,512,2);
                        ticket.input.setSize(2,ticket.standby->maxInputPreRollSamples());
                        ticket.captureRequested=true;
                    }
                    int compared=0,failures=0,startups=0,overruns=0,overlap=0;
                    int issued=0,settled=0,submitted=0,ready=0,missed=0,late=0,recycled=0,consumed=0;
                    double maxDelta=0.0,maxWorkerUs=0.0,maxBoundaryUs=0.0;
                    std::vector<double> times(static_cast<std::size_t>(callbacks));
                    float peak=0.f;
                    static_assert(std::atomic<int>::is_always_lock_free,"Lock-free generation required");
                    std::atomic<int> request{0},complete{0};
                    std::atomic<bool> permitFirst{route!=2},stop{false};
                    int lead=0,workerJobs=0;
                    std::thread worker;
                    // Only the owner thread swaps ticket.standby. Worker
                    // touches it exclusively between request and completion.
                    // A generation may be used only at its intended loop.
                    if(route)
                        worker=std::thread([&]{
                            int handled=0;
                            while(!stop.load(std::memory_order_acquire))
                            {
                                const int target=request.load(std::memory_order_acquire);
                                if(target==handled||(target==1&&!permitFirst.load(std::memory_order_acquire)))
                                {
                                    std::this_thread::sleep_for(std::chrono::microseconds(100));
                                    continue;
                                }
                                const auto started=juce::Time::getHighResolutionTicks();
                                ticket.standby->reset();
                                auto p=ticket.capturedParams();
                                lead=ticket.standby->prepareStartupSeekForTests(ticket.input.getArrayOfReadPointers(),2,p);
                                maxWorkerUs=std::max(maxWorkerUs,(juce::Time::getHighResolutionTicks()-started)*1.0e6/hz);
                                ++workerJobs;
                                handled=target;
                                complete.store(target,std::memory_order_release);
                            }
                        });
                    const int blocksPerLoop=loopLength/frames;
                    const auto period=std::chrono::duration_cast<std::chrono::steady_clock::duration>(
                        std::chrono::duration<double>(frames/rate));
                    const double budget=frames*1.0e6/rate;
                    auto next=std::chrono::steady_clock::now();
                    for(int i=0;i<callbacks;++i)
                    {
                        const int loop=i/blocksPerLoop;
                        const bool boundary=i%blocksPerLoop==0&&loop>0;
                        const auto pos=h.transport.getPosition();
                        bool attempted=false;
                        const ClipIndependentPitchCore* beforeSwap=nullptr;
                        if(route&&boundary)
                        {
                            if(issued==loop&&settled!=issued&&complete.load(std::memory_order_acquire)==issued)
                            {
                                if(lead!=ticket.preRoll||lead<=0)++failures;
                                else
                                {
                                    ++ready;attempted=true;ticket.armed=true;
                                    beforeSwap=ticket.standby.get();
                                }
                                consumed=issued;
                            }
                            if(!attempted)++missed;
                        }
                        if(route&&issued!=settled&&complete.load(std::memory_order_acquire)!=issued)++overlap;
                        const int hitsBefore=ticket.hits;
                        AudioEngine::PlaylistGraphProfileForTests profile;
                        if(route)profile.preparedDispatch=&ticket;
                        h.engine.setPlaylistGraphProfileForTests(&profile);
                        const auto start=juce::Time::getHighResolutionTicks();
                        const bool ok=dispatch();
                        const double elapsed=(juce::Time::getHighResolutionTicks()-start)*1.0e6/hz;
                        h.engine.setPlaylistGraphProfileForTests(nullptr);
                        times[static_cast<std::size_t>(i)]=elapsed;
                        if(elapsed>budget)++overruns;
                        if(boundary)
                        {
                            maxBoundaryUs=std::max(maxBoundaryUs,elapsed);
                            if(pos!=0)++failures;
                            if(route==2&&loop==1)permitFirst.store(true,std::memory_order_release);
                        }
                        if(attempted)
                        {
                            if(ticket.armed||ticket.hits!=hitsBefore+1||ticket.standby.get()==beforeSwap)++failures;
                            ticket.armed=false;
                        }
                        if(!ok||h.transport.getPosition()!=(pos+frames)%loopLength)++failures;
                        startups+=profile.startupCalls;
                        for(int ch=0;ch<2;++ch)
                            for(int j=0;j<frames;++j)
                            {
                                const auto v=buffer.getSample(ch,j);
                                const auto idx=static_cast<std::size_t>((i*2+ch)*frames+j);
                                if(!std::isfinite(v)){++failures;continue;}
                                peak=std::max(peak,std::abs(v));
                                if(route)
                                {
                                    ++compared;
                                    const auto delta=std::abs(double(v)-double(reference[idx]));
                                    maxDelta=std::max(maxDelta,delta);
                                    if(delta>1.0e-5)++failures;
                                }
                                else reference[idx]=v;
                            }
                        // Retire only after completion AND after the target
                        // boundary. On a hit the old active core is now
                        // standby. On a miss the late core is never armed.
                        if(route&&issued!=settled&&issued<=loop&&complete.load(std::memory_order_acquire)==issued)
                        {
                            if(consumed!=issued){++late;if(lead!=ticket.preRoll||lead<=0)++failures;}
                            settled=issued;
                        }
                        if(route&&ticket.captures==1&&issued==settled&&loop+1<loops)
                        {
                            if(issued!=0)++recycled;
                            issued=loop+1;++submitted;
                            request.store(issued,std::memory_order_release);
                        }
                        next+=period;
                        std::this_thread::sleep_until(next);
                    }
                    stop.store(true,std::memory_order_release);
                    if(worker.joinable())worker.join();
                    if(route&&issued!=settled&&complete.load(std::memory_order_acquire)==issued)
                    {
                        if(consumed!=issued){++late;if(lead!=ticket.preRoll||lead<=0)++failures;}
                        settled=issued;
                    }
                    std::sort(times.begin(),times.end());
                    const auto p99Index=static_cast<std::size_t>((99*callbacks+99)/100-1);
                    h.engine.setPlaylistResetReuseForTests(false);h.transport.stop();
                    expectEquals(failures,0);expect(peak>1.0e-5f);
                    if(route)
                    {
                        expectEquals(ticket.captures,1);
                        expectEquals(ready+missed,loops-1);
                        expectEquals(ticket.hits,ready);
                        expectEquals(ticket.rejected,0);
                        expect(!ticket.armed);expectEquals(compared,callbacks*frames*2);
                        expect(submitted>0&&submitted<=loops-1);
                        expectEquals(recycled,submitted-1);
                        expect(workerJobs<=submitted);
                        expect(late<=missed);
                        if(route==2){expect(missed>=1);expect(overlap>0);}
                        // Timing and successful refill counts are descriptive:
                        // an oversubscribed runner may miss every opportunity.
                    }
                    logMessage("[PLAYLIST-CONTINUOUS-REFILL] block="+juce::String(frames)
                        +" mode="+juce::String(mode)+" route="+juce::String(route)
                        +" callbacks="+juce::String(callbacks)+" loops=6 submitted="+juce::String(submitted)
                        +" worker_jobs="+juce::String(workerJobs)+" recycled="+juce::String(recycled)
                        +" hits="+juce::String(ticket.hits)+" missed="+juce::String(missed)
                        +" late="+juce::String(late)+" overlap="+juce::String(overlap)
                        +" startups="+juce::String(startups)+" compared="+juce::String(compared)
                        +" worker_max_us="+juce::String(maxWorkerUs,3)+" boundary_max_us="+juce::String(maxBoundaryUs,3)
                        +" p99_us="+juce::String(times[p99Index],3)+" max_us="+juce::String(times.back(),3)
                        +" budget_us="+juce::String(budget,3)+" overruns="+juce::String(overruns)
                        +" max_delta="+juce::String(maxDelta,9)+" failures="+juce::String(failures));
                }
            }
    }
};
static PlaylistContinuousRefillTests playlistContinuousRefillTests;

class PlaylistDynamicInvalidationTests final : public juce::UnitTest
{
public:
    PlaylistDynamicInvalidationTests()
        : juce::UnitTest("playlist.pitch.startup.graph.dynamic.invalidation","APEX.Arrangement") {}
    void runTest() override
    {
        using namespace ArrangementEditor;
        beginTest("Live pitch/stretch edits and transport epoch invalidation with worker recovery");
        constexpr int tracks=8,loops=8,loopLength=1536,sourceFrames=65536;
        constexpr double rate=44100.0;
        const auto file=writeStereoWav(0.07f,0.09f,sourceFrames,"dynamic_invalidation",true);
        struct Cleanup { juce::File f; ~Cleanup(){f.getParentDirectory().deleteRecursively();} } cleanup{file};
        expect(file.existsAsFile());if(!file.existsAsFile())return;
        const double hz=double(juce::Time::getHighResolutionTicksPerSecond());
        expect(hz>0.0);if(hz<=0.0)return;
        for(int frames:{64,256})
            for(int mode=0;mode<2;++mode)
            {
                const int callbacks=loops*loopLength/frames;
                std::vector<float> reference(static_cast<std::size_t>(callbacks*frames*2));
                for(int route=0;route<3;++route)
                {
                    EngineHarness h;
                    AudioClip* active=nullptr;
                    for(int k=0;k<tracks;++k)
                    {
                        auto* track=h.addTrack("Prepared graph "+juce::String(k));
                        auto* clip=h.clips.createAudioClip("Prepared PCM",file);
                        expect(track&&clip);if(!track||!clip)return;
                        const auto loaded=h.audioFiles.loadForClip(clip->getID(),file,true);
                        expect(loaded.success);if(!loaded.success)return;
                        clip->setTrackID(track->getID());clip->setPlaylistId("main");clip->setPlaylistAudible(true);
                        clip->setStartPosition(0);clip->setLength(sourceFrames);
                        clip->setSourceStartSample(0);clip->setSourceEndSample(sourceFrames);
                        if(k==0)
                        {
                            active=clip;
                            if(mode==0){clip->setTimePitchMode(DAW::TimePitchModeIds::PitchOnly);clip->setPitchTargetFromUI(3.0f);}
                            else{clip->setTimePitchMode(DAW::TimePitchModeIds::Stretch);clip->setTimeStretch(1.25f);}
                        }
                    }
                    h.engine.setPlaylistResetReuseForTests(true);
                    h.transport.play();h.processBlocks(20);h.transport.setPosition(0);
                    h.transport.setLoopRange(0,loopLength);h.transport.setLooping(true);
                    juce::AudioBuffer<float> buffer(2,frames);
                    const juce::AudioSourceChannelInfo range(buffer);
                    MasterBusEngine master;master.prepare(rate,512);
                    master.getCeiling().setMode(MasterCeilingCore::Mode::Off);
                    master.getDither().setMode(MasterDitherCore::Mode::Off);
                    ClickStateModel clickState;
                    ClickEngineCore click;click.setSubsystems(&h.transport,&clickState);click.prepare(rate,512);
                    ControlRoomEngine room;room.prepare(rate,512);
                    const auto dispatch=[&]{return PlaylistSegmentedMonitorProof::process(h.engine,master,click,room,range,8);};
                    for(int i=0;i<loopLength/frames;++i)expect(dispatch());
                    AudioEngine::PlaylistPreparedGraphDispatchForTests ticket;
                    ticket.target=active;ticket.position=0;
                    if(route)
                    {
                        ticket.standby=std::make_unique<ClipIndependentPitchCore>();
                        ticket.standby->prepare(rate,512,2);
                        ticket.input.setSize(2,ticket.standby->maxInputPreRollSamples());
                        ticket.captureRequested=false;
                    }
                    int compared=0,failures=0,overruns=0,submitted=0,missed=0,attempts=0,late=0,edits=0;
                    int issued=0,settled=0,consumed=0,workerJobs=0,lead=0;
                    double maxDelta=0.0,maxWorkerUs=0.0,maxBoundaryUs=0.0,maxGateUs=0.0;
                    float peak=0.f;
                    std::vector<double> times(static_cast<std::size_t>(callbacks));
                    std::atomic<int> request{0},complete{0};
                    std::atomic<bool> stop{false};
                    std::thread worker;
                    // Only one outstanding generation. Capture data and the
                    // standby are immutable to the graph owner until completion.
                    if(route)
                        worker=std::thread([&]{
                            int handled=0;
                            while(!stop.load(std::memory_order_acquire))
                            {
                                const int target=request.load(std::memory_order_acquire);
                                if(target==handled)
                                {
                                    std::this_thread::sleep_for(std::chrono::microseconds(100));
                                    continue;
                                }
                                const auto started=juce::Time::getHighResolutionTicks();
                                ticket.standby->reset();
                                auto p=ticket.capturedParams();
                                lead=ticket.standby->prepareStartupSeekForTests(ticket.input.getArrayOfReadPointers(),2,p);
                                maxWorkerUs=std::max(maxWorkerUs,(juce::Time::getHighResolutionTicks()-started)*1.0e6/hz);
                                ++workerJobs;
                                handled=target;
                                complete.store(target,std::memory_order_release);
                            }
                        });
                    const int blocksPerLoop=loopLength/frames;
                    const auto period=std::chrono::duration_cast<std::chrono::steady_clock::duration>(
                        std::chrono::duration<double>(frames/rate));
                    const double budget=frames*1.0e6/rate;
                    auto next=std::chrono::steady_clock::now();
                    for(int i=0;i<callbacks;++i)
                    {
                        const int loop=i/blocksPerLoop;
                        const bool boundary=i%blocksPerLoop==0;
                        const bool intended=boundary&&(loop%2==1);
                        if(intended&&(loop==1||loop==5))
                        {
                            if(mode==0)active->setPitchTargetFromUI(loop==1?-2.0f:5.0f);
                            else active->setTimeStretch(loop==1?1.15f:1.35f);
                            ++edits;
                        }
                        if(intended&&loop==3)
                        {
                            const auto epoch=h.transport.playlistTransportEpoch();
                            h.transport.setPosition(0);
                            if(h.transport.playlistTransportEpoch()==epoch)++failures;
                            ++edits;
                        }
                        const auto pos=h.transport.getPosition();
                        bool attempted=false,capturing=false;
                        const int capturesBefore=ticket.captures;
                        const int hitsBefore=ticket.hits,rejectedBefore=ticket.rejected;
                        if(route&&intended)
                        {
                            // Route 2 is a deterministic correctness control:
                            // wait OUTSIDE dispatch, never in the audio callback.
                            // Route 1 remains paced and never waits for readiness.
                            if(route==2&&issued==loop&&settled!=issued)
                            {
                                const auto gateStart=juce::Time::getHighResolutionTicks();
                                const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(15);
                                while(complete.load(std::memory_order_acquire)!=issued&&std::chrono::steady_clock::now()<deadline)
                                    std::this_thread::sleep_for(std::chrono::microseconds(100));
                                maxGateUs=std::max(maxGateUs,(juce::Time::getHighResolutionTicks()-gateStart)*1.0e6/hz);
                            }
                            if(issued==loop&&settled!=issued&&complete.load(std::memory_order_acquire)==issued)
                            {
                                consumed=issued;
                                if(lead!=ticket.preRoll||lead<=0)++failures;
                                else{ticket.armed=true;attempted=true;++attempts;}
                            }
                            if(!attempted)++missed;
                        }
                        if(route&&boundary&&loop%2==0&&issued==settled)
                        {
                            ticket.captureRequested=true;
                            capturing=true;
                        }
                        AudioEngine::PlaylistGraphProfileForTests profile;
                        if(route)profile.preparedDispatch=&ticket;
                        h.engine.setPlaylistGraphProfileForTests(&profile);
                        const auto start=juce::Time::getHighResolutionTicks();
                        const bool ok=dispatch();
                        const double elapsed=(juce::Time::getHighResolutionTicks()-start)*1.0e6/hz;
                        h.engine.setPlaylistGraphProfileForTests(nullptr);
                        times[static_cast<std::size_t>(i)]=elapsed;
                        if(elapsed>budget)++overruns;
                        if(boundary)
                        {
                            maxBoundaryUs=std::max(maxBoundaryUs,elapsed);
                            if(pos!=0)++failures;
                        }
                        if(attempted)
                        {
                            const bool valid=loop==7;
                            if(ticket.armed||ticket.hits!=hitsBefore+(valid?1:0)
                               ||ticket.rejected!=rejectedBefore+(valid?0:1))++failures;
                            ticket.armed=false;
                        }
                        if(!ok||h.transport.getPosition()!=(pos+frames)%loopLength)++failures;
                        for(int ch=0;ch<2;++ch)
                            for(int j=0;j<frames;++j)
                            {
                                const auto v=buffer.getSample(ch,j);
                                const auto idx=static_cast<std::size_t>((i*2+ch)*frames+j);
                                if(!std::isfinite(v)){++failures;continue;}
                                peak=std::max(peak,std::abs(v));
                                if(route)
                                {
                                    ++compared;
                                    const auto delta=std::abs(double(v)-double(reference[idx]));
                                    maxDelta=std::max(maxDelta,delta);
                                    if(delta>1.0e-5)++failures;
                                }
                                else reference[idx]=v;
                            }
                        if(route&&issued!=settled&&issued<=loop&&complete.load(std::memory_order_acquire)==issued)
                        {
                            if(consumed!=issued){++late;if(lead!=ticket.preRoll||lead<=0)++failures;}
                            settled=issued;
                        }
                        if(capturing)
                        {
                            ticket.captureRequested=false;
                            if(ticket.captures==capturesBefore+1)
                            {
                                issued=loop+1;++submitted;
                                request.store(issued,std::memory_order_release);
                            }
                            else if(route==2)++failures;
                        }
                        next+=period;
                        if(route!=2)std::this_thread::sleep_until(next);
                    }
                    stop.store(true,std::memory_order_release);
                    if(worker.joinable())worker.join();
                    if(route&&issued!=settled&&complete.load(std::memory_order_acquire)==issued)
                    {
                        if(consumed!=issued){++late;if(lead!=ticket.preRoll||lead<=0)++failures;}
                        settled=issued;
                    }
                    std::sort(times.begin(),times.end());
                    const auto p99Index=static_cast<std::size_t>((99*callbacks+99)/100-1);
                    h.engine.setPlaylistResetReuseForTests(false);h.transport.stop();
                    expectEquals(failures,0);expect(peak>1.0e-5f);
                    expectEquals(edits,3);
                    if(route)
                    {
                        expectEquals(ticket.captures,submitted);
                        expectEquals(attempts+missed,4);
                        expectEquals(ticket.hits+ticket.rejected,attempts);
                        expect(!ticket.armed);expectEquals(compared,callbacks*frames*2);
                        expect(workerJobs<=submitted);expect(late<=missed);
                        if(route==2)
                        {
                            expectEquals(submitted,4);expectEquals(workerJobs,4);
                            expectEquals(ticket.rejected,3);expectEquals(ticket.hits,1);
                            expectEquals(missed,0);expectEquals(late,0);
                        }
                    }
                    logMessage("[PLAYLIST-DYNAMIC-INVALIDATION] block="+juce::String(frames)
                        +" mode="+juce::String(mode)+" route="+juce::String(route)
                        +" callbacks="+juce::String(callbacks)+" edits="+juce::String(edits)
                        +" submitted="+juce::String(submitted)+" worker_jobs="+juce::String(workerJobs)
                        +" hits="+juce::String(ticket.hits)+" rejected="+juce::String(ticket.rejected)
                        +" missed="+juce::String(missed)+" late="+juce::String(late)
                        +" compared="+juce::String(compared)+" worker_max_us="+juce::String(maxWorkerUs,3)
                        +" boundary_max_us="+juce::String(maxBoundaryUs,3)
                        +" p99_us="+juce::String(times[p99Index],3)+" budget_us="+juce::String(budget,3)
                        +" gate_max_us="+juce::String(maxGateUs,3)+" overruns="+juce::String(overruns)
                        +" max_delta="+juce::String(maxDelta,9)+" failures="+juce::String(failures));
                }
            }
    }
};
static PlaylistDynamicInvalidationTests playlistDynamicInvalidationTests;

class PlaylistDynamicDirectInvalidationTests final : public juce::UnitTest
{
public:
    PlaylistDynamicDirectInvalidationTests()
        : juce::UnitTest("playlist.pitch.startup.graph.multiclip.cached.dynamic.invalidation","APEX.Arrangement") {}
    void runTest() override
    {
        using namespace ArrangementEditor;
        beginTest("Direct cached PCM: live pitch/stretch edits and epoch rejection, exact PCM and worker recovery");
        constexpr int tracks=64,loops=8,loopLength=1536,sourceFrames=65536;
        for(int rate:{44100,48000})
        {
        const auto file=writeStereoWav(0.004f,0.005f,sourceFrames,"dynamic_direct_invalidation",true,rate);
        struct Cleanup { juce::File f; ~Cleanup(){f.getParentDirectory().deleteRecursively();} } cleanup{file};
        expect(file.existsAsFile());if(!file.existsAsFile())return;
        const double hz=double(juce::Time::getHighResolutionTicksPerSecond());
        expect(hz>0.0);if(hz<=0.0)return;
        for(int frames:{64,128,256})
            for(int mode=0;mode<2;++mode)
            {
                const int callbacks=loops*loopLength/frames;
                std::vector<float> reference(static_cast<std::size_t>(callbacks*frames*2));
                for(int route=0;route<3;++route)
                {
                    EngineHarness h(rate);
                    AudioClip* active=nullptr;
                    for(int k=0;k<tracks;++k)
                    {
                        auto* track=h.addTrack("Prepared graph "+juce::String(k));
                        auto* clip=h.clips.createAudioClip("Prepared PCM",file);
                        expect(track&&clip);if(!track||!clip)return;
                        const auto loaded=h.audioFiles.loadForClip(clip->getID(),file,true);
                        expect(loaded.success);if(!loaded.success)return;
                        clip->setTrackID(track->getID());clip->setPlaylistId("main");clip->setPlaylistAudible(true);
                        clip->setStartPosition(0);clip->setLength(sourceFrames);
                        clip->setSourceStartSample(0);clip->setSourceEndSample(sourceFrames);
                        if(k==0)
                        {
                            active=clip;
                            if(mode==0){clip->setTimePitchMode(DAW::TimePitchModeIds::PitchOnly);clip->setPitchTargetFromUI(3.0f);}
                            else{clip->setTimePitchMode(DAW::TimePitchModeIds::Stretch);clip->setTimeStretch(1.25f);}
                        }
                    }
                    h.engine.setPlaylistResetReuseForTests(true);
                    h.transport.play();h.processBlocks(20);h.transport.setPosition(0);
                    h.transport.setLoopRange(0,loopLength);h.transport.setLooping(true);
                    juce::AudioBuffer<float> buffer(2,frames);
                    const juce::AudioSourceChannelInfo range(buffer);
                    MasterBusEngine master;master.prepare(rate,512);
                    master.getCeiling().setMode(MasterCeilingCore::Mode::Off);
                    master.getDither().setMode(MasterDitherCore::Mode::Off);
                    ClickStateModel clickState;
                    ClickEngineCore click;click.setSubsystems(&h.transport,&clickState);click.prepare(rate,512);
                    ControlRoomEngine room;room.prepare(rate,512);
                    const auto dispatch=[&]{return PlaylistSegmentedMonitorProof::process(h.engine,master,click,room,range,8);};
                    for(int i=0;i<loopLength/frames;++i)expect(dispatch());
                    AudioEngine::PlaylistPreparedGraphDispatchForTests ticket;
                    ticket.target=active;ticket.position=0;
                    if(route)
                    {
                        ticket.standby=std::make_unique<ClipIndependentPitchCore>();
                        ticket.standby->prepare(rate,512,2);
                        ticket.input.setSize(2,ticket.standby->maxInputPreRollSamples()+5120);
                        ticket.cacheBoundary=true;
                        ticket.captureRequested=false;
                    }
                    int compared=0,failures=0,overruns=0,submitted=0,missed=0,attempts=0,late=0,edits=0;
                    int issued=0,settled=0,consumed=0,workerJobs=0;
                    int directHits=0,directRejects=0,parameterRejects=0,epochRejects=0;
                    bool prepared=false;
                    double maxDelta=0.0,maxWorkerUs=0.0,maxBoundaryUs=0.0,maxGateUs=0.0;
                    float peak=0.f;
                    std::vector<double> times(static_cast<std::size_t>(callbacks));
                    std::atomic<int> request{0},complete{0};
                    std::atomic<bool> stop{false};
                    std::thread worker;
                    // Only one outstanding generation. Capture data and the
                    // standby are immutable to the graph owner until completion.
                    if(route)
                        worker=std::thread([&]{
                            int handled=0;
                            while(!stop.load(std::memory_order_acquire))
                            {
                                const int target=request.load(std::memory_order_acquire);
                                if(target==handled)
                                {
                                    std::this_thread::sleep_for(std::chrono::microseconds(100));
                                    continue;
                                }
                                const auto started=juce::Time::getHighResolutionTicks();
                                ticket.standby->reset();
                                prepared=ticket.prepareCachedBoundaryForTests();
                                maxWorkerUs=std::max(maxWorkerUs,(juce::Time::getHighResolutionTicks()-started)*1.0e6/hz);
                                ++workerJobs;
                                handled=target;
                                complete.store(target,std::memory_order_release);
                            }
                        });
                    const int blocksPerLoop=loopLength/frames;
                    const auto period=std::chrono::duration_cast<std::chrono::steady_clock::duration>(
                        std::chrono::duration<double>(double(frames)/rate));
                    const double budget=frames*1.0e6/rate;
                    auto next=std::chrono::steady_clock::now();
                    for(int i=0;i<callbacks;++i)
                    {
                        const int loop=i/blocksPerLoop;
                        const bool boundary=i%blocksPerLoop==0;
                        const bool intended=boundary&&(loop%2==1);
                        if(intended&&(loop==1||loop==5))
                        {
                            if(mode==0)active->setPitchTargetFromUI(loop==1?-2.0f:5.0f);
                            else active->setTimeStretch(loop==1?1.15f:1.35f);
                            ++edits;
                        }
                        if(intended&&loop==3)
                        {
                            const auto epoch=h.transport.playlistTransportEpoch();
                            h.transport.setPosition(0);
                            if(h.transport.playlistTransportEpoch()==epoch)++failures;
                            ++edits;
                        }
                        const auto pos=h.transport.getPosition();
                        bool attempted=false,capturing=false;
                        const int capturesBefore=ticket.captures;
                        const int hitsBefore=ticket.hits,rejectedBefore=ticket.rejected;
                        if(route&&intended)
                        {
                            // Route 2 is a deterministic correctness control:
                            // wait OUTSIDE dispatch, never in the audio callback.
                            // Route 1 remains paced and never waits for readiness.
                            if(route==2&&issued==loop&&settled!=issued)
                            {
                                const auto gateStart=juce::Time::getHighResolutionTicks();
                                const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(15);
                                while(complete.load(std::memory_order_acquire)!=issued&&std::chrono::steady_clock::now()<deadline)
                                    std::this_thread::sleep_for(std::chrono::microseconds(100));
                                maxGateUs=std::max(maxGateUs,(juce::Time::getHighResolutionTicks()-gateStart)*1.0e6/hz);
                            }
                            if(issued==loop&&settled!=issued&&complete.load(std::memory_order_acquire)==issued)
                            {
                                consumed=issued;
                                if(!prepared)++failures;
                                else{ticket.armed=true;attempted=true;++attempts;}
                            }
                            if(!attempted)++missed;
                        }
                        if(route&&boundary&&loop%2==0&&issued==settled)
                        {
                            ticket.captureRequested=true;
                            capturing=true;
                        }
                        AudioEngine::PlaylistGraphProfileForTests profile;
                        if(route){profile.preparedDispatch=&ticket;profile.directCachedPCM=true;}
                        h.engine.setPlaylistGraphProfileForTests(&profile);
                        const auto start=juce::Time::getHighResolutionTicks();
                        const bool ok=dispatch();
                        const double elapsed=(juce::Time::getHighResolutionTicks()-start)*1.0e6/hz;
                        h.engine.setPlaylistGraphProfileForTests(nullptr);
                        times[static_cast<std::size_t>(i)]=elapsed;
                        if(elapsed>budget)++overruns;
                        if(boundary)
                        {
                            maxBoundaryUs=std::max(maxBoundaryUs,elapsed);
                            if(pos!=0)++failures;
                        }
                        directHits+=profile.directCachedHits;directRejects+=profile.directCachedRejects;
                        if(attempted)
                        {
                            const bool valid=loop==7;
                            if(ticket.armed||ticket.hits!=hitsBefore+(valid?1:0)
                               ||ticket.rejected!=rejectedBefore+(valid?0:1)||ticket.cachedReady)++failures;
                            if(!valid&&profile.directCachedRejects==1)
                            {
                                if(loop==3)++epochRejects;else ++parameterRejects;
                            }
                            ticket.armed=false;
                        }
                        if(!ok||h.transport.getPosition()!=(pos+frames)%loopLength)++failures;
                        for(int ch=0;ch<2;++ch)
                            for(int j=0;j<frames;++j)
                            {
                                const auto v=buffer.getSample(ch,j);
                                const auto idx=static_cast<std::size_t>((i*2+ch)*frames+j);
                                if(!std::isfinite(v)){++failures;continue;}
                                peak=std::max(peak,std::abs(v));
                                if(route)
                                {
                                    ++compared;
                                    const auto delta=std::abs(double(v)-double(reference[idx]));
                                    maxDelta=std::max(maxDelta,delta);
                                    if(delta>1.0e-5)++failures;
                                }
                                else reference[idx]=v;
                            }
                        if(route&&issued!=settled&&issued<=loop&&complete.load(std::memory_order_acquire)==issued)
                        {
                            if(consumed!=issued){++late;if(!prepared)++failures;}
                            settled=issued;
                        }
                        if(capturing)
                        {
                            ticket.captureRequested=false;
                            if(ticket.captures==capturesBefore+1)
                            {
                                issued=loop+1;++submitted;
                                request.store(issued,std::memory_order_release);
                            }
                            else if(route==2)++failures;
                        }
                        next+=period;
                        if(route!=2)std::this_thread::sleep_until(next);
                    }
                    stop.store(true,std::memory_order_release);
                    if(worker.joinable())worker.join();
                    if(route&&issued!=settled&&complete.load(std::memory_order_acquire)==issued)
                    {
                        if(consumed!=issued){++late;if(!prepared)++failures;}
                        settled=issued;
                    }
                    std::sort(times.begin(),times.end());
                    const auto p99Index=static_cast<std::size_t>((99*callbacks+99)/100-1);
                    h.engine.setPlaylistResetReuseForTests(false);h.transport.stop();
                    expectEquals(failures,0);expect(peak>1.0e-5f&&peak<1.0f);expect(maxDelta==0.0);
                    expectEquals(directHits,ticket.hits);expectEquals(directRejects,ticket.rejected);
                    expectEquals(parameterRejects+epochRejects,directRejects);
                    expectEquals(edits,3);
                    if(route)
                    {
                        expectEquals(ticket.captures,submitted);
                        expectEquals(attempts+missed,4);
                        expectEquals(ticket.hits+ticket.rejected,attempts);
                        expect(!ticket.armed);expectEquals(compared,callbacks*frames*2);
                        expect(workerJobs<=submitted);expect(late<=missed);
                        if(route==2)
                        {
                            expectEquals(submitted,4);expectEquals(workerJobs,4);
                            expectEquals(ticket.rejected,3);expectEquals(ticket.hits,1);
                            expectEquals(missed,0);expectEquals(late,0);
                            expectEquals(parameterRejects,2);expectEquals(epochRejects,1);
                        }
                    }
                    logMessage("[PLAYLIST-DYNAMIC-DIRECT] rate="+juce::String(rate)+" block="+juce::String(frames)
                        +" mode="+juce::String(mode)+" route="+juce::String(route)
                        +" callbacks="+juce::String(callbacks)+" edits="+juce::String(edits)
                        +" submitted="+juce::String(submitted)+" worker_jobs="+juce::String(workerJobs)
                        +" hits="+juce::String(ticket.hits)+" rejected="+juce::String(ticket.rejected)
                        +" missed="+juce::String(missed)+" late="+juce::String(late)
                        +" direct_hits="+juce::String(directHits)+" direct_rejects="+juce::String(directRejects)
                        +" parameter_rejects="+juce::String(parameterRejects)+" epoch_rejects="+juce::String(epochRejects)
                        +" compared="+juce::String(compared)+" worker_max_us="+juce::String(maxWorkerUs,3)
                        +" boundary_max_us="+juce::String(maxBoundaryUs,3)
                        +" p99_us="+juce::String(times[p99Index],3)+" budget_us="+juce::String(budget,3)
                        +" gate_max_us="+juce::String(maxGateUs,3)+" overruns="+juce::String(overruns)
                        +" max_delta="+juce::String(maxDelta,9)+" failures="+juce::String(failures));
                }
            }
        }
    }
};
static PlaylistDynamicDirectInvalidationTests playlistDynamicDirectInvalidationTests;

class PlaylistHostedLatencyTests final : public juce::UnitTest
{
public:
    PlaylistHostedLatencyTests():juce::UnitTest("playlist.hosted.latency.v1","APEX.Arrangement"){}
    void runTest() override
    {
        beginTest("Actual hosted processor delays nonuniform stereo without segment resets");
        auto chain=std::make_shared<PluginChainCore>();
        chain->prepare(44100.0,512);
        auto plugin=std::make_unique<PlaylistHostedDelayProcessor>();
        auto* probe=plugin.get();
        const int slot=chain->appendPluginInstanceForTesting(std::move(plugin));
        expectEquals(slot,0);if(slot!=0)return;
        expectEquals(chain->totalLatencySamples(),73);
        const auto signal=[](int i,int ch)
        {return i<0?0.f:static_cast<float>((i*(ch?13:7)+ch*19)%127-63)/64.f;};
        int offset=0;
        for(int repeat=0;repeat<12;++repeat)
            for(int count:{31,173,64,244})
            {
                juce::AudioBuffer<float> b(2,count);
                for(int ch=0;ch<2;++ch)
                    for(int i=0;i<count;++i)b.setSample(ch,i,signal(offset+i,ch));
                chain->processBlock(b,count);
                for(int ch=0;ch<2;++ch)
                    for(int i=0;i<count;++i)
                        expectWithinAbsoluteError(b.getSample(ch,i),signal(offset+i-73,ch),1.0e-6f);
                offset+=count;
            }
        expect(probe->processed==offset);
        beginTest("Real graph invokes the hosted latency processor once per planned segment");
        EngineHarness h;
        auto* track=h.addTrack("Hosted latency");
        expect(track!=nullptr);if(!track)return;
        auto chains=std::make_shared<AudioEngine::PluginChainSnapshotMap>();
        (*chains)[track->getID()]=chain;
        auto latencies=std::make_shared<AudioEngine::ChainLatencyMap>();
        (*latencies)[track->getID()]=chain->totalLatencySamples();
        h.engine.publishPluginChainsSnapshot(chains);
        h.engine.publishChainLatencies(latencies);
        h.engine.markMasterPdcDirty();
        h.transport.setPosition(1024);h.transport.play();
        h.transport.setLoopRange(1024,1216);h.transport.setLooping(true);
        juce::AudioBuffer<float> out(2,512);
        const juce::AudioSourceChannelInfo range(out);
        const auto before=probe->processed;
        expect(!h.engine.processPlaylistLoopForTests(range,2));
        expect(probe->processed==before);
        expect(h.engine.processPlaylistLoopForTests(range,3));
        expect(probe->processed==before+512);
        expect(h.transport.getPosition()==1152);
        beginTest("Explicit transport command during first segment prevents further QA dispatch");
        h.transport.setPosition(1024);
        for(int ch=0;ch<2;++ch)
            for(int i=0;i<512;++i)out.setSample(ch,i,-0.75f);
        const auto restartBefore=probe->processed;
        probe->restartTransportOnNextBlock=&h.transport;
        expect(!h.engine.processPlaylistLoopForTests(range,3));
        expect(probe->processed==restartBefore+192);
        expect(h.transport.getPosition()==1024);
        for(int ch=0;ch<2;++ch)
            for(int i=192;i<512;++i)expectEquals(out.getSample(ch,i),-0.75f);
        beginTest("Same-object chain publication in before stage invalidates callback before graph DSP");
        h.transport.setPosition(1024);
        for(int ch=0;ch<2;++ch)
            for(int i=0;i<512;++i)out.setSample(ch,i,-0.75f);
        const auto prior=probe->processed;
        int beforeCalls=0,afterCalls=0;
        expect(!h.engine.processPlaylistLoopWithStagesForTests(range,3,
            [&](int64_t,int)
            {
                ++beforeCalls;
                // Deterministic control-plane publication on another thread.
                // Join belongs only to this fixture, never to a device callback.
                std::thread publisher([&]{h.engine.publishPluginChainsSnapshot(chains);});
                publisher.join();
            },
            [&](const juce::AudioSourceChannelInfo&,int){++afterCalls;}));
        expectEquals(beforeCalls,1);expectEquals(afterCalls,0);
        expect(probe->processed==prior);
        expect(h.transport.getPosition()==1024);
        for(int ch=0;ch<2;++ch)
            for(int i=0;i<512;++i)expectEquals(out.getSample(ch,i),-0.75f);

        beginTest("Same-object latency publication after first slice invalidates remaining dispatch");
        expect(!h.engine.processPlaylistLoopWithStagesForTests(range,3,
            [](int64_t,int){},
            [&](const juce::AudioSourceChannelInfo&,int)
            {
                std::thread publisher([&]{h.engine.publishChainLatencies(latencies);});
                publisher.join();
            }));
        expect(probe->processed==prior+192);
        for(int ch=0;ch<2;++ch)
            for(int i=192;i<512;++i)expectEquals(out.getSample(ch,i),-0.75f);
        h.transport.setPosition(1024);
        expect(h.engine.processPlaylistLoopForTests(range,3));
        expect(probe->processed==prior+192+512);
        expect(h.transport.getPosition()==1152);
        h.transport.stop();
        h.engine.publishPluginChainsSnapshot(nullptr);
    }
};
static PlaylistHostedLatencyTests playlistHostedLatencyTests;

// Independent PCM oracle for the click tail on actual short blocks.
class PlaylistMasterClickProofTests final : public juce::UnitTest
{
public:
    PlaylistMasterClickProofTests():juce::UnitTest("playlist.master.click.proof.v1","APEX.Arrangement"){}
    void runTest() override
    {
        beginTest("Click tail follows active length, not prepared capacity");
        ClickRoutingCore click;
        click.prepare(512);
        std::array<float,1103> impulse{};
        for(int i=0;i<static_cast<int>(impulse.size());++i)
            impulse[i]=static_cast<float>((i%127)-63)/128.f;
        int cursor=0;
        for(int n:{31,173,64,244,17,512,62,128})
        {
            click.clear(n);
            click.carryTailIntoBlock();
            if(cursor==0)click.addClickAtOffset(7,impulse.data(),static_cast<int>(impulse.size()),0.5f);
            std::array<float,512> left{},right{},ramp{};
            for(int i=0;i<n;++i)ramp[i]=static_cast<float>(i+1)/static_cast<float>(n);
            click.sumIntoOutput(left.data(),right.data(),n,ramp.data());
            for(int i=0;i<n;++i)
            {
                const int source=cursor+i-7;
                const float expected=source>=0 && source<static_cast<int>(impulse.size())
                    ? impulse[source]*0.5f*ramp[i]:0.f;
                expectWithinAbsoluteError(left[i],expected,1.0e-7f);
                expectWithinAbsoluteError(right[i],expected,1.0e-7f);
            }
            cursor+=n;
        }

        beginTest("Overlapping clicks match independent chronological PCM at every frame");
        for(int capacity:{1,7,31,192,512})
        {
            ClickRoutingCore overlapping;
            overlapping.prepare(capacity,1103);
            constexpr int total=8192;
            std::vector<float> oracle(total+1103,0.f);
            std::array<float,1103> accent{};
            std::array<float,971> regular{};
            for(int i=0;i<1103;++i)accent[i]=static_cast<float>((i%97)-48)/512.f;
            for(int i=0;i<971;++i)regular[i]=static_cast<float>((i%73)-36)/512.f;
            int absolute=0,block=0;
            while(absolute<total)
            {
                const int n=std::min(total-absolute,1+(block*37)%capacity);
                overlapping.clear(n);
                overlapping.carryTailIntoBlock();
                overlapping.carryTailIntoBlock(); // idempotent within the active block
                for(int event=0;event<2;++event)
                {
                    const int at=event==0?0:n-1;
                    const bool accented=(block+event)%2==0;
                    const float* source=accented?accent.data():regular.data();
                    const int length=accented?1103:971;
                    const float gain=event==0?0.125f:0.25f;
                    overlapping.addClickAtOffset(at,source,length,gain);
                    for(int i=0;i<length;++i)oracle[absolute+at+i]+=source[i]*gain;
                }
                std::array<float,512> left{},right{};
                overlapping.sumIntoOutput(left.data(),right.data(),n);
                for(int i=0;i<n;++i)
                {
                    expectWithinAbsoluteError(left[i],oracle[absolute+i],2.0e-5f);
                    expectWithinAbsoluteError(right[i],oracle[absolute+i],2.0e-5f);
                }
                absolute+=n;++block;
            }
            // Invalid block does not consume future samples.
            overlapping.clear(capacity+1);
            overlapping.carryTailIntoBlock();
            for(int tail=0;tail<1103;)
            {
                const int n=std::min(capacity,1103-tail);
                overlapping.clear(n);overlapping.carryTailIntoBlock();
                std::array<float,512> left{},right{};
                overlapping.sumIntoOutput(left.data(),right.data(),n);
                for(int i=0;i<n;++i)
                {
                    expectWithinAbsoluteError(left[i],oracle[total+tail+i],2.0e-5f);
                    expectWithinAbsoluteError(right[i],oracle[total+tail+i],2.0e-5f);
                }
                tail+=n;
            }
            overlapping.prepare(capacity,1103);
            overlapping.clear(1);overlapping.carryTailIntoBlock();
            expect(!overlapping.hasContent());
        }

        beginTest("Master render tap preserves callback offsets and rejects invalid ranges");
        MasterBusEngine master;
        master.prepare(44100.0,512);
        master.getDither().setMode(MasterDitherCore::Mode::Off);
        std::array<float,512> l{},r{};
        for(int i=0;i<512;++i){l[i]=0.1f+0.0001f*i;r[i]=-0.2f+0.0001f*i;}
        int offset=0;
        for(int n:{192,192,128})
        {
            master.processBlock(l.data()+offset,r.data()+offset,n,offset);
            offset+=n;
        }
        const auto& tap=master.getRenderSource().getRenderBuffer();
        for(int i=0;i<512;++i)
        {
            expectEquals(tap.getSample(0,i),l[i]);
            expectEquals(tap.getSample(1,i),r[i]);
        }
        std::array<float,2> bad{9.f,9.f};
        master.getRenderSource().captureBlock(bad.data(),bad.data(),2,511);
        master.getRenderSource().captureBlock(bad.data(),bad.data(),2,-1);
        expectEquals(tap.getSample(0,511),l[511]);
        expectEquals(tap.getSample(0,0),l[0]);


        beginTest("Segmented meters equal full callback with actual pre/post/final PCM");
        MasterBusEngine wholeMeter, splitMeter;
        for(auto* bus:{&wholeMeter,&splitMeter})
        {
            bus->prepare(44100.0,512);
            bus->getCeiling().setMode(MasterCeilingCore::Mode::Off);
            bus->getDither().setMode(MasterDitherCore::Mode::Off);
            bus->getState().masterGain.store(0.5f);
            bus->getGainRamp().setTargetGain(0.5f);
            bus->getGainRamp().reset();
        }
        const auto compareChannel=[&](const MeteringFacadeCore::ChannelMetrics& a,
                                      const MeteringFacadeCore::ChannelMetrics& b)
        {
            expectWithinAbsoluteError(a.samplePeak,b.samplePeak,1.0e-6f);
            expectWithinAbsoluteError(a.truePeak,b.truePeak,1.0e-6f);
            expectWithinAbsoluteError(a.rms,b.rms,1.0e-6f);
            const auto checkLufs=[&](float x,float y)
            {
                if(std::isinf(x) || std::isinf(y))expectEquals(x,y);
                else expectWithinAbsoluteError(x,y,1.0e-5f);
            };
            checkLufs(a.momentaryLufs,b.momentaryLufs);
            checkLufs(a.shortTermLufs,b.shortTermLufs);
            checkLufs(a.integratedLufs,b.integratedLufs);
        };
        for(int block=0;block<96;++block)
        {
            std::array<float,512> wholeL{},wholeR{},splitL{},splitR{};
            for(int i=0;i<512;++i)
            {
                wholeL[i]=splitL[i]=i<192?0.9f*std::sin(float(i+block*512)*0.37f):0.02f;
                wholeR[i]=splitR[i]=i<192?0.7f*std::cos(float(i+block*512)*0.51f):-0.03f;
            }
            wholeMeter.processBlock(wholeL.data(),wholeR.data(),512);
            const float prior=splitMeter.getMeter().getPeakL();
            expect(splitMeter.beginSegmentedMeterBlock(512));
            expect(!splitMeter.beginSegmentedMeterBlock(512));
            int pos=0;
            for(int n:{192,192,128})
            {
                splitMeter.processBlock(splitL.data()+pos,splitR.data()+pos,n,pos);
                expectEquals(splitMeter.getMeter().getPeakL(),prior);
                pos+=n;
            }
            expect(splitMeter.finishSegmentedMeterBlock());
            expectWithinAbsoluteError(splitMeter.getMeter().getPeakL(),wholeMeter.getMeter().getPeakL(),1.0e-6f);
            expectWithinAbsoluteError(splitMeter.getMeter().getPeakR(),wholeMeter.getMeter().getPeakR(),1.0e-6f);
            const auto preA=wholeMeter.getPreMeter().getPreFaderMetrics();
            const auto preB=splitMeter.getPreMeter().getPreFaderMetrics();
            const auto postA=wholeMeter.getPostMeter().getPostFaderMetrics();
            const auto postB=splitMeter.getPostMeter().getPostFaderMetrics();
            compareChannel(preA.left,preB.left);compareChannel(preA.right,preB.right);
            compareChannel(postA.left,postB.left);compareChannel(postA.right,postB.right);
            for(int i=0;i<512;++i)
            {
                expectWithinAbsoluteError(splitL[i],wholeL[i],1.0e-6f);
                expectWithinAbsoluteError(splitR[i],wholeR[i],1.0e-6f);
            }
        }
        beginTest("Incomplete or duplicate meter coverage cannot publish");
        const float lastPeak=splitMeter.getMeter().getPeakL();
        expect(!splitMeter.beginSegmentedMeterBlock(513));
        expect(!splitMeter.beginSegmentedMeterBlock(0));
        std::array<float,32> rejectL{},rejectR{};
        expect(splitMeter.beginSegmentedMeterBlock(64));
        splitMeter.processBlock(rejectL.data(),rejectR.data(),32,0);
        expect(!splitMeter.finishSegmentedMeterBlock());
        expectEquals(splitMeter.getMeter().getPeakL(),lastPeak);
        expect(splitMeter.beginSegmentedMeterBlock(64));
        splitMeter.processBlock(rejectL.data(),rejectR.data(),32,0);
        splitMeter.processBlock(rejectL.data(),rejectR.data(),32,0);
        expect(!splitMeter.finishSegmentedMeterBlock());
        expectEquals(splitMeter.getMeter().getPeakL(),lastPeak);
        expect(splitMeter.beginSegmentedMeterBlock(32));
        splitMeter.cancelSegmentedMeterBlock();
        expect(!splitMeter.finishSegmentedMeterBlock());
        expectEquals(splitMeter.getMeter().getPeakL(),lastPeak);


        beginTest("Count-in clock is invariant to callback partitions and time-signature denominator");
        for(int unit:{4,8,16})
        {
            constexpr double sr=44100.0,bpm=137.0;
            constexpr int bars=2,beats=7;
            const double beat=60.0/bpm*sr*4.0/unit;
            const auto total=static_cast<int64_t>(std::llround(beat*bars*beats));
            for(int cap:{31,192,512,1024})
            {
                CountInCore clock;
                clock.prepare(sr);
                clock.begin(bars,bpm,beats,unit);
                std::vector<std::pair<int64_t,bool>> hits;
                int64_t elapsed=0;
                int block=0,finished=0;
                while(clock.isActive())
                {
                    const int n=1+(block++*37)%cap;
                    const auto step=clock.advance(n);
                    expect(step.elapsed==elapsed);
                    expect(step.count>0 && step.count<=n);
                    CountInCore::forEachBeat(step,[&](int offset,bool accent)
                    {hits.emplace_back(elapsed+offset,accent);});
                    elapsed+=step.count;
                    if(step.finished)++finished;
                }
                expect(elapsed==total);expectEquals(finished,1);
                expectEquals(static_cast<int>(hits.size()),bars*beats);
                for(int i=0;i<static_cast<int>(hits.size());++i)
                {
                    expect(hits[i].first==std::llround(i*beat));
                    expect(hits[i].second==(i%beats==0));
                }
                expect(!clock.advance(512).finished);
                expectEquals(clock.getProgress(),1.f);
                clock.begin(1,bpm,beats,unit);
                clock.advance(31);
                clock.cancel();
                expect(!clock.isActive());expectEquals(clock.advance(31).count,0);
                clock.begin(1,bpm,beats,unit);
                expect(clock.advance(1).elapsed==0);
                clock.prepare(sr);
                expect(!clock.isActive());
                clock.begin(1,0.0,beats,unit);
                expect(!clock.isActive());
            }
        }

        beginTest("Actual ClickEngine count-in audio ignores stationary project cursor");
        {
            EngineHarness countHarness;
            ClickStateModel countStateA,countStateB;
            countStateA.beatsPerBar.store(3);countStateB.beatsPerBar.store(3);
            countStateA.beatUnit.store(8);countStateB.beatUnit.store(8);
            ClickEngineCore clickA,clickB;
            clickA.setSubsystems(&countHarness.transport,&countStateA);
            clickB.setSubsystems(&countHarness.transport,&countStateB);
            clickA.prepare(44100.0,512);clickB.prepare(44100.0,512);
            clickA.beginCountIn();clickB.beginCountIn();
            std::array<float,512> leftA{},rightA{},leftB{},rightB{};
            int audible=0,ends=0;
            for(int block=0;block<200 && clickA.isCountInActive();++block)
            {
                leftA.fill(0.f);rightA.fill(0.f);leftB.fill(0.f);rightB.fill(0.f);
                const bool a=clickA.processBlock(0,512);
                const bool b=clickB.processBlock(1234567,512);
                expect(a==b);if(a)++ends;
                clickA.sumIntoOutput(leftA.data(),rightA.data(),512);
                clickB.sumIntoOutput(leftB.data(),rightB.data(),512);
                for(int i=0;i<512;++i)
                {
                    expectEquals(leftA[i],leftB[i]);expectEquals(rightA[i],rightB[i]);
                    if(std::abs(leftA[i])>1.0e-5f)++audible;
                }
            }
            expectEquals(ends,1);expect(audible>0);expect(!clickB.isCountInActive());
        }

        beginTest("Real graph, hosted master chain and click stages preserve callback ownership");
        EngineHarness h;
        auto* track=h.addTrack("Master click proof");
        expect(track!=nullptr);if(!track)return;
        MasterBusEngine liveMaster;
        liveMaster.prepare(44100.0,512);
        auto chain=std::make_shared<PluginChainCore>();
        chain->prepare(44100.0,512);
        auto plugin=std::make_unique<PlaylistHostedDelayProcessor>();
        auto* probe=plugin.get();
        const auto slot=chain->appendPluginInstanceForTesting(std::move(plugin));
        expectEquals(slot,0);if(slot!=0)return;
        liveMaster.setPluginChain(chain.get());
        ClickStateModel state;
        state.activeMode.store(static_cast<int>(ClickActiveMode::Always));
        ClickEngineCore metronome;
        metronome.setSubsystems(&h.transport,&state);
        metronome.prepare(44100.0,512);
        h.transport.play();
        h.processBlocks(20);
        h.transport.setPosition(0);
        h.transport.setLoopRange(0,192);
        h.transport.setLooping(true);
        juce::AudioBuffer<float> out(2,544);
        for(int ch=0;ch<2;++ch)
            for(int i=0;i<544;++i)out.setSample(ch,i,-0.75f);
        const juce::AudioSourceChannelInfo range(&out,16,512);
        int stages=0,frames=0;
        const auto before=[&](int64_t pos,int n)
        {
            expect(pos==0);
            expect(!metronome.processBlock(pos,n));
        };
        const auto after=[&](const juce::AudioSourceChannelInfo& slice,int relative)
        {
            expectEquals(relative,frames);
            auto* left=slice.buffer->getWritePointer(0,slice.startSample);
            auto* right=slice.buffer->getWritePointer(1,slice.startSample);
            liveMaster.processBlock(left,right,slice.numSamples,relative);
            metronome.sumIntoOutput(left,right,slice.numSamples,
                                    h.engine.getTransportFadeRamp(slice.numSamples));
            frames+=slice.numSamples;++stages;
        };
        const auto processed=probe->processed;
        expect(!h.engine.processPlaylistLoopWithStagesForTests(range,2,before,after));
        expectEquals(stages,0);expect(probe->processed==processed);
        expect(liveMaster.beginSegmentedMeterBlock(512));
        expect(h.engine.processPlaylistLoopWithStagesForTests(range,3,before,after));
        expect(liveMaster.finishSegmentedMeterBlock());
        expectEquals(stages,3);expectEquals(frames,512);
        expect(probe->processed==processed+512);
        expect(h.transport.getPosition()==128);
        const auto& render=liveMaster.getRenderSource().getRenderBuffer();
        for(int ch=0;ch<2;++ch)
        {
            for(int i=0;i<16;++i)expectEquals(out.getSample(ch,i),-0.75f);
            for(int i=528;i<544;++i)expectEquals(out.getSample(ch,i),-0.75f);
            for(int i=0;i<512;++i)
            {
                expect(std::isfinite(out.getSample(ch,16+i)));
                expectWithinAbsoluteError(render.getSample(ch,i),0.f,1.0e-6f);
            }
            expect(out.getMagnitude(ch,16,512)>0.001f,"Click audible but not captured in master render tap");
        }
        h.transport.stop();
        liveMaster.setPluginChain(nullptr);

        beginTest("Composed graph/master/click/control-room path keeps monitor DSP out of render");
        const auto monitorFile=writeStereoWav(0.2f,0.65f,65536,"playlist_control_room_proof");
        {
            EngineHarness mh;
            auto* source=mh.addTrack("Control room stereo source");
            expect(source!=nullptr);if(!source)return;
            auto* clip=mh.clips.createAudioClip("Monitor source",monitorFile);
            expect(clip!=nullptr);if(!clip)return;
            const auto load=mh.audioFiles.loadForClip(clip->getID(),monitorFile,true);
            expect(load.success);if(!load.success)return;
            clip->setTrackID(source->getID());
            clip->setPlaylistId("main");clip->setPlaylistAudible(true);
            clip->setStartPosition(0);clip->setLength(65536);
            clip->setSourceStartSample(0);clip->setSourceEndSample(65536);
            mh.transport.play();mh.processBlocks(20);
            mh.transport.setPosition(0);
            mh.transport.setLoopRange(0,192);mh.transport.setLooping(true);

            MasterBusEngine bus;
            bus.prepare(44100.0,512);
            bus.getCeiling().setMode(MasterCeilingCore::Mode::Off);
            bus.getDither().setMode(MasterDitherCore::Mode::Off);
            ClickStateModel cs;
            cs.activeMode.store(static_cast<int>(ClickActiveMode::Off));
            ClickEngineCore clk;
            clk.setSubsystems(&mh.transport,&cs);clk.prepare(44100.0,512);
            ControlRoomEngine room;
            room.prepare(44100.0,512);
            room.getState().monoActive.store(true);
            room.getState().dimActive.store(true);
            room.getState().dimAmountDb.store(-6.0f);

            juce::AudioBuffer<float> hw(2,544);
            const juce::AudioSourceChannelInfo hwRange(&hw,16,512);
            const auto fillSentinel=[&]()
            {
                for(int ch=0;ch<2;++ch)
                    for(int i=0;i<544;++i)hw.setSample(ch,i,-0.75f);
            };
            const auto checkSentinels=[&]()
            {
                for(int ch=0;ch<2;++ch)
                {
                    for(int i=0;i<16;++i)expectEquals(hw.getSample(ch,i),-0.75f);
                    for(int i=528;i<544;++i)expectEquals(hw.getSample(ch,i),-0.75f);
                }
            };

            fillSentinel();
            const auto phaseBefore=room.getPhaseWidth().getCorrelation().getCorrelation();
            expect(!PlaylistSegmentedMonitorProof::process(mh.engine,bus,clk,room,hwRange,2));
            expect(mh.transport.getPosition()==0);
            expectEquals(room.getPhaseWidth().getCorrelation().getCorrelation(),phaseBefore);
            for(int ch=0;ch<2;++ch)
                for(int i=0;i<544;++i)expectEquals(hw.getSample(ch,i),-0.75f);
            clk.beginCountIn();
            expect(clk.isCountInActive());
            expect(!PlaylistSegmentedMonitorProof::process(mh.engine,bus,clk,room,hwRange,4));
            expect(mh.transport.getPosition()==0);
            expect(clk.isCountInActive());
            expectEquals(clk.getCountInProgress(),0.f);
            clk.cancelCountIn();

            // Let the existing 15 ms monitor gain ramp settle, then compare
            // every hardware sample with an independent mono/dim PCM oracle.
            for(int block=0;block<4;++block)
            {
                fillSentinel();
                expect(PlaylistSegmentedMonitorProof::process(mh.engine,bus,clk,room,hwRange,4));
                checkSentinels();
            }
            const auto& captured=bus.getRenderSource().getRenderBuffer();
            expect(captured.getMagnitude(0,0,512)>0.01f);
            expect(captured.getMagnitude(1,0,512)>0.01f);
            expect(captured.getMagnitude(1,0,512)>captured.getMagnitude(0,0,512));
            float expectedPeak=0.f;
            const float dim=std::pow(10.0f,-6.0f/20.0f);
            for(int i=0;i<512;++i)
            {
                const float expected=(captured.getSample(0,i)+captured.getSample(1,i))*0.5f*dim;
                expectWithinAbsoluteError(hw.getSample(0,16+i),expected,1.0e-6f);
                expectWithinAbsoluteError(hw.getSample(1,16+i),expected,1.0e-6f);
                expectedPeak=std::max(expectedPeak,std::abs(expected));
            }
            expectWithinAbsoluteError(room.getState().meterPeakL.load(),expectedPeak,1.0e-6f);
            expectWithinAbsoluteError(room.getState().meterPeakR.load(),expectedPeak,1.0e-6f);

            room.getState().muteActive.store(true);
            cs.activeMode.store(static_cast<int>(ClickActiveMode::Always));
            for(int block=0;block<4;++block)
            {
                fillSentinel();
                expect(PlaylistSegmentedMonitorProof::process(mh.engine,bus,clk,room,hwRange,4));
                checkSentinels();
            }
            expect(hw.getMagnitude(0,16,512)<1.0e-6f);
            expect(hw.getMagnitude(1,16,512)<1.0e-6f);
            expect(captured.getMagnitude(0,0,512)>0.01f);
            expect(captured.getMagnitude(1,0,512)>0.01f);
            expectEquals(room.getState().meterPeakL.load(),0.f);
            expectEquals(room.getState().meterPeakR.load(),0.f);
            mh.transport.stop();
        }
        monitorFile.getParentDirectory().deleteRecursively();

        beginTest("Production admission fails closed across every callback eligibility combination");
        {
            using Policy=PlaylistCallbackSafetyCore;
            using Admission=Policy::Admission;
            int silence=0,legacy=0,candidate=0;
            for(unsigned mask=0;mask<2048;++mask)
            {
                const auto bit=[&](unsigned n){return (mask&(1u<<n))!=0;};
                const Policy::AdmissionFacts facts{
                    bit(0),bit(1),bit(2),bit(3),bit(4),bit(5),
                    bit(6),bit(7),bit(8),bit(9),bit(10)};
                const auto expected=(mask&7u)!=7u ? Admission::OuterSilence :
                    mask==2047u ? Admission::SegmentedCandidate : Admission::LegacyOnly;
                const auto actual=Policy::classifyCandidate(facts);
                expect(actual==expected);
                if(actual==Admission::OuterSilence)++silence;
                else if(actual==Admission::LegacyOnly)++legacy;
                else ++candidate;
                const auto production=Policy::productionAdmission(facts);
                expect(production==(expected==Admission::OuterSilence ?
                    Admission::OuterSilence : Admission::LegacyOnly));
            }
            expectEquals(silence,1792);
            expectEquals(legacy,255);
            expectEquals(candidate,1);
            expect(Policy::classifyCandidate({})==Admission::OuterSilence);
        }

        beginTest("Shadow admission distinguishes blocked, unknown and proven facts");
        {
            using Policy=PlaylistCallbackSafetyCore;
            using Result=Policy::ShadowResult;
            int outer=0,legacy=0,incomplete=0,candidate=0;
            // Every ternary assignment: unknown, observed false, observed true.
            for(unsigned code=0;code<177147u;++code)
            {
                unsigned remaining=code;
                Policy::ShadowObservation observation;
                bool outerFailed=false,otherFailed=false,unknown=false;
                for(unsigned i=0;i<11;++i)
                {
                    const auto state=remaining%3u; remaining/=3u;
                    if(state==0){unknown=true;continue;}
                    observation.observe(static_cast<Policy::ShadowFact>(1u<<i),state==2);
                    if(state==1){if(i<3)outerFailed=true;else otherFailed=true;}
                }
                const auto expected=outerFailed?Result::OuterBlocked:
                    otherFailed?Result::KnownLegacy:unknown?Result::Incomplete:Result::Candidate;
                const auto actual=observation.result();
                expect(actual==expected);
                if(actual==Result::OuterBlocked)++outer;
                else if(actual==Result::KnownLegacy)++legacy;
                else if(actual==Result::Incomplete)++incomplete;
                else ++candidate;
            }
            expectEquals(outer,124659);
            expectEquals(legacy,50440);
            expectEquals(incomplete,2047);
            expectEquals(candidate,1);
            Policy::ShadowObservation changed;
            changed.observe(Policy::Realtime,false);
            expect(changed.result()==Result::OuterBlocked);
            changed.observe(Policy::Realtime,true);
            expect(changed.result()==Result::Incomplete);
            expect(!Policy::productionEnabled);
        }

        beginTest("Production gate stays disabled and dispatch outcomes prohibit double DSP");
        using Safety=PlaylistCallbackSafetyCore;
        expect(!Safety::productionEnabled);
        Safety::DispatchAudit audit;
        expect(audit.failure()==Safety::Outcome::RejectedBeforeDispatch);
        expect(Safety::actionFor(audit.failure())==Safety::Action::UseLegacyOnce);
        audit.markStarted();
        expect(audit.failure()==Safety::Outcome::InterruptedAfterDispatch);
        expect(Safety::actionFor(audit.failure())==Safety::Action::SilenceWithoutReplay);
        audit.markStarted();
        expect(audit.failure()==Safety::Outcome::InterruptedAfterDispatch);
        expect(Safety::actionFor(Safety::Outcome::Completed)==Safety::Action::AcceptOutput);
        expect(Safety::actionFor(static_cast<Safety::Outcome>(99))==Safety::Action::SilenceWithoutReplay);

        beginTest("Full callback variable partitions, failure preflight and monitor reference");
        const auto certFile=writeStereoWav(0.25f,0.6f,65536,"playlist_callback_cert");
        {
            EngineHarness cert;
            auto* source=cert.addTrack("Certification source");
            expect(source!=nullptr);if(!source)return;
            auto* clip=cert.clips.createAudioClip("Certification PCM",certFile);
            expect(clip!=nullptr);if(!clip)return;
            const auto loaded=cert.audioFiles.loadForClip(clip->getID(),certFile,true);
            expect(loaded.success);if(!loaded.success)return;
            clip->setTrackID(source->getID());
            clip->setPlaylistId("main");clip->setPlaylistAudible(true);
            clip->setStartPosition(0);clip->setLength(65536);
            clip->setSourceStartSample(0);clip->setSourceEndSample(65536);
            cert.transport.play();cert.processBlocks(20);
            MasterBusEngine master;
            master.prepare(44100.0,512);
            master.getCeiling().setMode(MasterCeilingCore::Mode::Off);
            master.getDither().setMode(MasterDitherCore::Mode::Off);
            auto hosted=std::make_shared<PluginChainCore>();
            hosted->prepare(44100.0,512);
            auto delay=std::make_unique<PlaylistHostedDelayProcessor>();
            auto* counter=delay.get();
            const auto slot=hosted->appendPluginInstanceForTesting(std::move(delay));
            expectEquals(slot,0);if(slot!=0)return;
            master.setPluginChain(hosted.get());
            ClickStateModel clickState;
            clickState.activeMode.store(static_cast<int>(ClickActiveMode::Off));
            ClickEngineCore click;
            click.setSubsystems(&cert.transport,&clickState);click.prepare(44100.0,512);
            ControlRoomEngine monitor,reference;
            monitor.prepare(44100.0,512);reference.prepare(44100.0,512);
            for(auto* cr:{&monitor,&reference})
            {
                cr->getState().monitorGain.store(0.7f);
                cr->getPhaseWidth().getMonoCheck().setEnabled(true);
            }
            juce::AudioBuffer<float> device(2,544),expected(2,512);
            const auto sentinel=[&]()
            {
                for(int ch=0;ch<2;++ch)
                    for(int i=0;i<544;++i)device.setSample(ch,i,-0.875f);
            };
            const auto untouched=[&]()
            {
                for(int ch=0;ch<2;++ch)
                    for(int i=0;i<544;++i)expectEquals(device.getSample(ch,i),-0.875f);
            };
            cert.transport.setPosition(0);
            cert.transport.setLoopRange(0,192);cert.transport.setLooping(true);
            const juce::AudioSourceChannelInfo full(&device,16,512);
            sentinel();
            const auto initial=counter->processed;
            ControlRoomEngine undersized;
            undersized.prepare(44100.0,64);
            expect(PlaylistSegmentedMonitorProof::processWithOutcome(cert.engine,master,click,undersized,full,32)
                   ==Safety::Outcome::RejectedBeforeDispatch);
            untouched();expect(counter->processed==initial);
            click.prepare(44100.0,64);
            expect(!PlaylistSegmentedMonitorProof::process(cert.engine,master,click,monitor,full,32));
            untouched();expect(counter->processed==initial);
            click.prepare(44100.0,512);
            juce::AudioBuffer<float> input(1,512);
            cert.engine.setLiveInputBuffer(&input,512,1);
            expect(!PlaylistSegmentedMonitorProof::process(cert.engine,master,click,monitor,full,32));
            untouched();expect(counter->processed==initial);
            cert.engine.clearLiveInputBuffer();
            cert.engine.setPostFaderRecordCaptureEnabled(true);
            expect(!PlaylistSegmentedMonitorProof::process(cert.engine,master,click,monitor,full,32));
            untouched();expect(counter->processed==initial);
            cert.engine.setPostFaderRecordCaptureEnabled(false);
            expect(cert.transport.getPosition()==0);

            int64_t totalFrames=0;
            int callbacks=0;
            for(int loopLength:{32,192,509})
            {
                cert.transport.setPosition(0);
                cert.transport.setLoopRange(0,loopLength);
                int cursor=0;
                for(int block=0;block<32;++block)
                {
                    const int n=1+(block*73+loopLength)%512;
                    const int offset=1+(block*7)%16;
                    sentinel();
                    const juce::AudioSourceChannelInfo range(&device,offset,n);
                    const auto before=counter->processed;
                    expect(PlaylistSegmentedMonitorProof::process(cert.engine,master,click,monitor,range,32));
                    cursor=(cursor+n)%loopLength;
                    expect(cert.transport.getPosition()==cursor);
                    expect(counter->processed==before+n);
                    const auto& tap=master.getRenderSource().getRenderBuffer();
                    for(int ch=0;ch<2;++ch)
                        expected.copyFrom(ch,0,tap,ch,0,n);
                    reference.processBlock(juce::AudioSourceChannelInfo(&expected,0,n));
                    for(int ch=0;ch<2;++ch)
                    {
                        for(int i=0;i<offset;++i)expectEquals(device.getSample(ch,i),-0.875f);
                        for(int i=offset+n;i<544;++i)expectEquals(device.getSample(ch,i),-0.875f);
                        for(int i=0;i<n;++i)
                        {
                            expect(std::isfinite(tap.getSample(ch,i)));
                            expectWithinAbsoluteError(device.getSample(ch,offset+i),expected.getSample(ch,i),1.0e-6f);
                        }
                    }
                    expectEquals(monitor.getState().meterPeakL.load(),reference.getState().meterPeakL.load());
                    expectEquals(monitor.getState().meterPeakR.load(),reference.getState().meterPeakR.load());
                    expectEquals(monitor.getPhaseWidth().getCorrelation().getCorrelation(),
                                 reference.getPhaseWidth().getCorrelation().getCorrelation());
                    expectEquals(monitor.getPhaseWidth().getWidth().getWidthPercent(),
                                 reference.getPhaseWidth().getWidth().getWidthPercent());
                    totalFrames+=n;++callbacks;
                }
            }
            expectEquals(callbacks,96);
            expect(counter->processed==initial+totalFrames);
            expect(master.getRenderSource().getRenderBuffer().getMagnitude(1,0,1)>0.001f);

            beginTest("Mid-dispatch transport invalidation cannot commit master or monitor meters");
            cert.transport.setPosition(0);cert.transport.setLoopRange(0,192);
            sentinel();
            const auto oldMaster=master.getMeter().getPeakL();
            const auto oldMonitor=monitor.getState().meterPeakL.load();
            const auto oldPhase=monitor.getPhaseWidth().getCorrelation().getCorrelation();
            const auto before=counter->processed;
            counter->restartTransportOnNextBlock=&cert.transport;
            expect(PlaylistSegmentedMonitorProof::processWithOutcome(cert.engine,master,click,monitor,full,3)
                   ==Safety::Outcome::InterruptedAfterDispatch);
            expect(counter->processed==before+192);
            expectEquals(master.getMeter().getPeakL(),oldMaster);
            expectEquals(monitor.getState().meterPeakL.load(),oldMonitor);
            expectEquals(monitor.getPhaseWidth().getCorrelation().getCorrelation(),oldPhase);
            for(int ch=0;ch<2;++ch)
                for(int i=208;i<544;++i)expectEquals(device.getSample(ch,i),-0.875f);
            // Partial DSP cannot be rolled back. Explicit reposition and a new
            // callback verify transaction recovery, not a bit-exact replay.
            cert.transport.setPosition(0);
            sentinel();
            expect(PlaylistSegmentedMonitorProof::processWithOutcome(cert.engine,master,click,monitor,full,3)
                   ==Safety::Outcome::Completed);
            expect(counter->processed==before+192+512);
            expect(cert.transport.getPosition()==128);
            cert.transport.stop();
            master.setPluginChain(nullptr);
        }
        certFile.getParentDirectory().deleteRecursively();
    }
};
static PlaylistMasterClickProofTests playlistMasterClickProofTests;

 // Timing measurements are diagnostic, not pass/fail realtime thresholds.
 // CI scheduling, debug instrumentation and device drivers are not equivalent.
#if JUCE_ENABLE_ALLOCATION_HOOKS
// APEXTests already supplies JUCE's global new/delete replacements. Use
// its scoped checker in an isolated diagnostic runner rather than replacing
// the allocator twice or turning known candidate allocations into CI failures.
// This is a callback incidence probe, not an allocation/byte counter.
class PlaylistAllocationProbe final : public juce::UnitTest
{
public:
    PlaylistAllocationProbe(int count, std::function<bool()> callback)
        : juce::UnitTest("playlist.allocation.probe.internal"),
          count_(count), callback_(std::move(callback)) {}
    void runTest() override
    {
        for(int i=0;i<count_;++i)
        {
            beginTest("callback "+juce::String(i));
            bool ok=false;
            {
                juce::UnitTestAllocationChecker checker(*this);
                ok=callback_();
            }
            if(!ok)++dispatchFailures;
        }
    }
    int dispatchFailures=0;
private:
    int count_;
    std::function<bool()> callback_;
};
class PlaylistAllocationProbeRunner final : public juce::UnitTestRunner
{
    void logMessage(const juce::String&) override {}
};
#endif

class PlaylistCachedAllocationAuditTests final : public juce::UnitTest
{
public:
    PlaylistCachedAllocationAuditTests()
        : juce::UnitTest("playlist.pitch.startup.graph.multiclip.cached.allocation","APEX.Arrangement") {}
    void runTest() override
    {
        using namespace ArrangementEditor;
        beginTest("Allocation interception controls");
#if !JUCE_ENABLE_ALLOCATION_HOOKS
        expect(false,"Cached allocation evidence unavailable: JUCE_ENABLE_ALLOCATION_HOOKS");
        return;
#else
        const auto countDirty=[&](int count,const std::function<bool()>& callback)
        {
            PlaylistAllocationProbe test(count,callback);
            PlaylistAllocationProbeRunner runner;
            runner.setAssertOnFailure(false);
            juce::Array<juce::UnitTest*> tests;
            tests.add(&test);
            runner.runTests(tests,12345);
            if(runner.getNumResults()!=count||test.dispatchFailures!=0)return -1;
            int dirty=0;
            for(int j=0;j<count;++j)
            {
                const auto* result=runner.getResult(j);
                if(!result||result->passes+result->failures!=1)return -1;
                if(result->failures!=0)++dirty;
            }
            return dirty;
        };
        const int cleanControl=countDirty(2,[](){return true;});
        const int positiveControl=countDirty(2,[](){
            void* (*volatile allocate)(std::size_t)=&::operator new;
            void (*volatile release)(void*)=&::operator delete;
            auto* ptr=allocate(32);release(ptr);return true;
        });
        expectEquals(cleanControl,0);expectEquals(positiveControl,2);
        if(cleanControl!=0||positiveControl!=2)return;
        beginTest("Callback allocation incidence: native, cached commit and corrupted fallback");
        constexpr int tracks=8,activeCount=5,callbacks=48,loopLength=1536,sourceFrames=65536;
        constexpr double rate=44100.0;
        using Pool=AudioEngine::PlaylistPreparedGraphPoolForTests;
        const auto file=writeStereoWav(0.04f,0.05f,sourceFrames,"multiclip_cached_allocation",true);
        struct Cleanup { juce::File f; ~Cleanup(){f.getParentDirectory().deleteRecursively();} } cleanup{file};
        expect(file.existsAsFile());if(!file.existsAsFile())return;
        for(int frames:{64,256})
            for(int mode=0;mode<2;++mode)
            {
                std::vector<float> reference(static_cast<std::size_t>(callbacks*frames*2));
                for(int route=0;route<3;++route)
                {
                    EngineHarness h;
                    std::array<AudioClip*,activeCount> active{};
                    for(int k=0;k<tracks;++k)
                    {
                        auto* track=h.addTrack("Multi-clip "+juce::String(k));
                        auto* clip=h.clips.createAudioClip("Multi-clip PCM",file);
                        expect(track&&clip);if(!track||!clip)return;
                        const auto loaded=h.audioFiles.loadForClip(clip->getID(),file,true);
                        expect(loaded.success);if(!loaded.success)return;
                        clip->setTrackID(track->getID());clip->setPlaylistId("main");clip->setPlaylistAudible(true);
                        clip->setStartPosition(0);clip->setLength(sourceFrames);
                        clip->setSourceStartSample(0);clip->setSourceEndSample(sourceFrames);
                        if(k<activeCount)
                        {
                            active[static_cast<std::size_t>(k)]=clip;
                            if((mode+k)%2==0)
                            {
                                clip->setTimePitchMode(DAW::TimePitchModeIds::PitchOnly);
                                clip->setPitchTargetFromUI(2.0f+float(k));
                            }
                            else
                            {
                                clip->setTimePitchMode(DAW::TimePitchModeIds::Stretch);
                                clip->setTimeStretch(1.15f+0.05f*float(k));
                            }
                        }
                    }
                    h.engine.setPlaylistResetReuseForTests(true);
                    h.transport.play();h.processBlocks(20);h.transport.setPosition(0);
                    h.transport.setLoopRange(0,loopLength);h.transport.setLooping(true);
                    juce::AudioBuffer<float> buffer(2,frames);
                    const juce::AudioSourceChannelInfo range(buffer);
                    MasterBusEngine master;master.prepare(rate,512);
                    master.getCeiling().setMode(MasterCeilingCore::Mode::Off);
                    master.getDither().setMode(MasterDitherCore::Mode::Off);
                    ClickStateModel clickState;
                    ClickEngineCore click;click.setSubsystems(&h.transport,&clickState);click.prepare(rate,512);
                    ControlRoomEngine room;room.prepare(rate,512);
                    const auto dispatch=[&]{return PlaylistSegmentedMonitorProof::process(h.engine,master,click,room,range,8);};
                    for(int i=0;i<loopLength/frames;++i)expect(dispatch());
                    Pool pool;
                    AudioEngine::PlaylistAtomicGraphGroupForTests group;
                    group.useCachedBoundary=true;
                    std::array<ClipIndependentPitchCore*,Pool::capacity> candidates{};
                    int duplicates=0,overflow=0;
                    if(route)
                    {
                        expect(pool.bind(nullptr,0)==nullptr);
                        for(std::size_t k=0;k<Pool::capacity;++k)
                        {
                            auto* t=pool.bind(active[k],0);
                            expect(t!=nullptr);if(!t)return;
                            expect(pool.find(active[k])==t);
                            if(pool.bind(active[k],0)==nullptr)++duplicates;
                            t->standby=std::make_unique<ClipIndependentPitchCore>();
                            t->standby->prepare(rate,512,2);
                            candidates[k]=t->standby.get();
                            t->input.setSize(2,t->standby->maxInputPreRollSamples()+5120);
                            t->cacheBoundary=true;
                            t->captureRequested=true;
                        }
                        if(pool.bind(active.back(),0)==nullptr)++overflow;
                        expect(pool.find(active.back())==nullptr);
                    }
                    int compared=0,failures=0,startups=0,prepared=0;
                    double maxDelta=0.0;
                    int captureBlocks=0,boundaryBlocks=0,startupBlocks=0,steadyBlocks=0;
                    int dirtyCapture=0,dirtyBoundary=0,dirtyStartup=0,dirtySteady=0,dirty=0;
                    float peak=0.f;
                    for(int i=0;i<callbacks;++i)
                    {
                        const auto pos=h.transport.getPosition();
                        AudioEngine::PlaylistGraphProfileForTests profile;
                        if(route){profile.preparedPool=&pool;profile.atomicGroup=&group;}
                        if(route&&i==loopLength/frames)group.requested=true;
                        h.engine.setPlaylistGraphProfileForTests(&profile);
                        // Only dispatch is inside the allocation checker. The
                        // nested runner, fixture preparation and PCM inspection
                        // are deliberately outside that scope.
                        const int observed=countDirty(1,dispatch);
                        h.engine.setPlaylistGraphProfileForTests(nullptr);
                        if(observed<0||h.transport.getPosition()!=(pos+frames)%loopLength)
                        {expect(false,"Invalid allocation probe or dispatch");return;}
                        dirty+=observed;
                        if(i==0){++captureBlocks;dirtyCapture+=observed;}
                        else if(i==loopLength/frames){++boundaryBlocks;dirtyBoundary+=observed;}
                        else if(profile.startupCalls>0){++startupBlocks;dirtyStartup+=observed;}
                        else {++steadyBlocks;dirtySteady+=observed;}
                        startups+=profile.startupCalls;
                        for(int ch=0;ch<2;++ch)
                            for(int j=0;j<frames;++j)
                            {
                                const auto v=buffer.getSample(ch,j);
                                const auto idx=static_cast<std::size_t>((i*2+ch)*frames+j);
                                if(!std::isfinite(v)){++failures;continue;}
                                peak=std::max(peak,std::abs(v));
                                if(route)
                                {
                                    ++compared;
                                    const auto delta=std::abs(double(v)-double(reference[idx]));
                                    maxDelta=std::max(maxDelta,delta);
                                    if(delta>1.0e-5)++failures;
                                }
                                else reference[idx]=v;
                            }
                        if(route&&i==0)
                        {
                            // Positive and negative controls are prepared off the graph path.
                            for(std::size_t k=0;k<pool.used;++k)
                            {
                                auto& t=pool.tickets[k];
                                if(t.captures!=1){++failures;continue;}
                                const bool preparedOK=t.prepareCachedBoundaryForTests();
                                if(!preparedOK){++failures;continue;}
                                // Tamper with the last candidate AFTER preparation.
                                // Changed post-preroll input must fail before comparison;
                                // changed output must fail the exact native PCM oracle.
                                if(route==2&&k==Pool::capacity-1)
                                {
                                    if(mode==0)t.input.setSample(0,t.preRoll,t.input.getSample(0,t.preRoll)+1.0f);
                                    else t.cachedLeft[0]+=1.0f;
                                }
                                t.armed=true;++prepared;
                            }
                        }
                    }
                    h.engine.setPlaylistResetReuseForTests(false);h.transport.stop();
                    int captures=0,hits=0,rejected=0;
                    for(std::size_t k=0;k<pool.used;++k)
                    {
                        auto& t=pool.tickets[k];
                        captures+=t.captures;hits+=t.hits;rejected+=t.rejected;
                        expectEquals(t.captures,1);
                        expectEquals(t.hits,route==1?1:0);
                        expectEquals(t.rejected,route==2?1:0);
                        expect((t.standby.get()!=candidates[k])==(route==1));
                        expect(!t.armed&&!t.captureRequested);
                    }
                    expectEquals(failures,0);expect(peak>1.0e-5f);
                    expectEquals(int(pool.used),route?4:0);
                    expectEquals(duplicates,route?4:0);expectEquals(overflow,route?1:0);
                    expectEquals(captures,route?4:0);expectEquals(prepared,route?4:0);
                    expectEquals(hits,route==1?4:0);
                    expectEquals(rejected,route==2?4:0);
                    expectEquals(group.attempts,route?1:0);
                    expectEquals(group.commits,route==1?1:0);
                    expectEquals(group.aborts,route==2?1:0);
                    expectEquals(group.shadowRenders,0);
                    expectEquals(group.cachedChecks,route==1?4:route==2?(mode==0?3:4):0);
                    expectEquals(group.validated,route==1?4:route==2?3:0);
                    expectEquals(captureBlocks,1);expectEquals(boundaryBlocks,1);
                    expectEquals(startupBlocks,callbacks*frames/loopLength-2);
                    expectEquals(steadyBlocks,callbacks-captureBlocks-boundaryBlocks-startupBlocks);
                    expectEquals(dirty,dirtyCapture+dirtyBoundary+dirtyStartup+dirtySteady);
                    expect(dirty>=0&&dirty<=callbacks);
                    expect(!group.requested);
                    expectEquals(compared,route?callbacks*frames*2:0);
                    // All boundary PCM is native, even on accepted transactions.
                    expectEquals(startups,activeCount*callbacks*frames/loopLength);
                    logMessage("[PLAYLIST-CACHED-ALLOC] block="+juce::String(frames)
                        +" mode="+juce::String(mode)+" route="+juce::String(route)
                        +" callbacks=48 captures="+juce::String(captures)
                        +" prepared="+juce::String(prepared)+" hits="+juce::String(hits)
                        +" rejected="+juce::String(rejected)+" duplicates="+juce::String(duplicates)
                        +" overflow="+juce::String(overflow)+" startups="+juce::String(startups)
                        +" attempts="+juce::String(group.attempts)+" commits="+juce::String(group.commits)
                        +" aborts="+juce::String(group.aborts)+" shadow="+juce::String(group.shadowRenders)
                        +" validated="+juce::String(group.validated)+" cached="+juce::String(group.cachedChecks)
                        +" control_clean="+juce::String(cleanControl)+" control_positive="+juce::String(positiveControl)
                        +" capture_blocks="+juce::String(captureBlocks)+" boundary_blocks="+juce::String(boundaryBlocks)
                        +" startup_blocks="+juce::String(startupBlocks)+" steady_blocks="+juce::String(steadyBlocks)
                        +" dirty_capture="+juce::String(dirtyCapture)+" dirty_boundary="+juce::String(dirtyBoundary)
                        +" dirty_startup="+juce::String(dirtyStartup)+" dirty_steady="+juce::String(dirtySteady)
                        +" dirty="+juce::String(dirty)+" clean="+juce::String(callbacks-dirty)
                        +" compared="+juce::String(compared)+" max_delta="+juce::String(maxDelta,9)
                        +" failures="+juce::String(failures));
                }
            }
#endif
    }
};
static PlaylistCachedAllocationAuditTests playlistCachedAllocationAuditTests;

class PlaylistContinuousDirectAllocationTests final : public juce::UnitTest
{
public:
    PlaylistContinuousDirectAllocationTests()
        : juce::UnitTest("playlist.pitch.startup.graph.multiclip.cached.continuous.allocation","APEX.Arrangement") {}
    void runTest() override
    {
        using namespace ArrangementEditor;
        beginTest("Current-thread allocation interception controls");
#if !JUCE_ENABLE_ALLOCATION_HOOKS
        expect(false,"Continuous direct allocation evidence unavailable: JUCE_ENABLE_ALLOCATION_HOOKS");
        return;
#else
        const auto countDirty=[&](int count,const std::function<bool()>& callback)
        {
            PlaylistAllocationProbe test(count,callback);
            PlaylistAllocationProbeRunner runner;
            runner.setAssertOnFailure(false);
            juce::Array<juce::UnitTest*> tests;
            tests.add(&test);
            runner.runTests(tests,12345);
            if(runner.getNumResults()!=count||test.dispatchFailures!=0)return -1;
            int dirty=0;
            for(int j=0;j<count;++j)
            {
                const auto* result=runner.getResult(j);
                if(!result||result->passes+result->failures!=1)return -1;
                if(result->failures!=0)++dirty;
            }
            return dirty;
        };
        const int cleanControl=countDirty(2,[](){return true;});
        const int positiveControl=countDirty(2,[](){
            void* (*volatile allocate)(std::size_t)=&::operator new;
            void (*volatile release)(void*)=&::operator delete;
            auto* ptr=allocate(32);release(ptr);return true;
        });
        expectEquals(cleanControl,0);expectEquals(positiveControl,2);
        if(cleanControl!=0||positiveControl!=2)return;
        beginTest("Continuous direct PCM allocation incidence, corrupted and delayed fallback");
        constexpr int tracks=64,maxActive=8,loops=6,loopLength=1536,sourceFrames=65536;
        for(int rate:{44100,48000})
        {
        using Pool=AudioEngine::PlaylistPreparedGraphPoolForTests;
        const auto file=writeStereoWav(0.04f,0.05f,sourceFrames,"multiclip_continuous_allocation",true,rate);
        struct Cleanup { juce::File f; ~Cleanup(){f.getParentDirectory().deleteRecursively();} } cleanup{file};
        expect(file.existsAsFile());if(!file.existsAsFile())return;
        for(int frames:{64,128,256})
            for(int mode=0;mode<2;++mode)
            {
                const int blocksPerLoop=loopLength/frames,callbacks=loops*blocksPerLoop;
                const int activeCount=mode==0?4:8;
                std::vector<float> reference(static_cast<std::size_t>(callbacks*frames*2));
                for(int route=0;route<4;++route)
                {
                    EngineHarness h(rate);
                    std::array<AudioClip*,maxActive> active{};
                    for(int k=0;k<tracks;++k)
                    {
                        auto* track=h.addTrack("Multi-clip "+juce::String(k));
                        auto* clip=h.clips.createAudioClip("Multi-clip PCM",file);
                        expect(track&&clip);if(!track||!clip)return;
                        const auto loaded=h.audioFiles.loadForClip(clip->getID(),file,true);
                        expect(loaded.success);if(!loaded.success)return;
                        clip->setTrackID(track->getID());clip->setPlaylistId("main");clip->setPlaylistAudible(true);
                        clip->setStartPosition(0);clip->setLength(sourceFrames);
                        clip->setSourceStartSample(0);clip->setSourceEndSample(sourceFrames);
                        if(k<activeCount)
                        {
                            active[static_cast<std::size_t>(k)]=clip;
                            if((mode+k)%2==0)
                            {
                                clip->setTimePitchMode(DAW::TimePitchModeIds::PitchOnly);
                                clip->setPitchTargetFromUI(2.0f+float(k));
                            }
                            else
                            {
                                clip->setTimePitchMode(DAW::TimePitchModeIds::Stretch);
                                clip->setTimeStretch(1.15f+0.05f*float(k));
                            }
                        }
                    }
                    h.engine.setPlaylistResetReuseForTests(true);
                    h.transport.play();h.processBlocks(20);h.transport.setPosition(0);
                    h.transport.setLoopRange(0,loopLength);h.transport.setLooping(true);
                    juce::AudioBuffer<float> buffer(2,frames);
                    const juce::AudioSourceChannelInfo range(buffer);
                    MasterBusEngine master;master.prepare(rate,512);
                    master.getCeiling().setMode(MasterCeilingCore::Mode::Off);
                    master.getDither().setMode(MasterDitherCore::Mode::Off);
                    ClickStateModel clickState;
                    ClickEngineCore click;click.setSubsystems(&h.transport,&clickState);click.prepare(rate,512);
                    ControlRoomEngine room;room.prepare(rate,512);
                    const auto dispatch=[&]{return PlaylistSegmentedMonitorProof::process(h.engine,master,click,room,range,8);};
                    for(int i=0;i<loopLength/frames;++i)expect(dispatch());
                    Pool pool;
                    std::array<ClipIndependentPitchCore*,Pool::maxCapacity> candidates{};
                    int duplicates=0,overflow=0;
                    if(route)
                    {
                        expect(pool.bind(nullptr,0)==nullptr);
                        expect(pool.configureBudget(activeCount,activeCount,1000,100,100));
                        expectEquals(int(pool.limit()),activeCount);
                        for(std::size_t k=0;k<pool.limit();++k)
                        {
                            auto* t=pool.bind(active[k],0);
                            expect(t!=nullptr);if(!t)return;
                            expect(pool.find(active[k])==t);
                            if(pool.bind(active[k],0)==nullptr)++duplicates;
                            t->standby=std::make_unique<ClipIndependentPitchCore>();
                            t->standby->prepare(rate,512,2);
                            candidates[k]=t->standby.get();
                            t->input.setSize(2,t->standby->maxInputPreRollSamples()+5120);
                            t->cacheBoundary=true;
                            t->captureRequested=true;
                        }
                        expect(pool.bind(active.back(),0)==nullptr);
                    }
                    using Clock=std::chrono::steady_clock;
                    struct Lane
                    {
                        std::atomic<int> complete{0};
                        bool prepared=false;
                        int jobs=0;
                        std::thread thread;
                    };
                    struct Workers
                    {
                        std::array<Lane,Pool::maxCapacity> lanes{};
                        std::atomic<int> request{0},permitDelayed{0};
                        std::atomic<bool> stop{false};
                        void drain() noexcept
                        {
                            stop.store(true,std::memory_order_release);
                            for(auto& w:lanes)if(w.thread.joinable())w.thread.join();
                        }
                        ~Workers(){drain();}
                    } workers;
                    if(route)for(std::size_t k=0;k<pool.used;++k)
                    {
                        workers.lanes[k].thread=std::thread([&,k]{
                            auto& w=workers.lanes[k];
                            int handled=0;
                            while(!workers.stop.load(std::memory_order_acquire))
                            {
                                const int gen=workers.request.load(std::memory_order_acquire);
                                if(gen==handled||(route==3&&gen%2==0&&k==pool.used-1&&
                                    workers.permitDelayed.load(std::memory_order_acquire)<gen))
                                {
                                    std::this_thread::sleep_for(std::chrono::microseconds(100));continue;
                                }
                                auto& t=pool.tickets[k];
                                t.standby->reset();
                                w.prepared=t.prepareCachedBoundaryForTests();
                                ++w.jobs;handled=gen;
                                w.complete.store(gen,std::memory_order_release);
                            }
                        });
                    }
                    const auto awaitGeneration=[&](int gen,std::size_t count){
                        const auto limit=Clock::now()+std::chrono::seconds(15);
                        for(;;)
                        {
                            bool complete=true;
                            for(std::size_t k=0;k<count;++k)
                                if(workers.lanes[k].complete.load(std::memory_order_acquire)!=gen)complete=false;
                            if(complete)return true;
                            if(Clock::now()>=limit)return false;
                            std::this_thread::sleep_for(std::chrono::microseconds(100));
                        }
                    };
                    int compared=0,failures=0,startups=0,submitted=0,recycled=0,late=0;
                    int directHits=0,directRejects=0,missed=0;
                    int dirty=0,dirtyDispatch=0,dirtyScheduler=0,dirtyOverlap=0;
                    std::array<int,5> classBlocks{},classDirty{};
                    double maxDelta=0.0;
                    float peak=0.f;
                    for(int i=0;i<callbacks;++i)
                    {
                        const int gen=i/blocksPerLoop;
                        const bool boundary=i%blocksPerLoop==0&&gen>0;
                        const bool delayed=route==3&&gen%2==0;
                        const bool corrupt=route==2&&gen%2==0;
                        // Deterministic readiness gate is outside the allocation
                        // scope. No timing or natural-readiness claim is made.
                        if(route&&boundary&&!awaitGeneration(gen,delayed?pool.used-1:pool.used))
                        {expect(false);return;}
                        if(corrupt&&boundary)pool.tickets[pool.used-1].cachedLeft[0]+=1.0f;
                        const auto pos=h.transport.getPosition();
                        AudioEngine::PlaylistGraphProfileForTests profile;
                        const int dispatchDirty=countDirty(1,[&]{
                            if(route&&boundary)
                                for(std::size_t k=0;k<pool.used;++k)
                                {
                                    auto& t=pool.tickets[k];
                                    auto& w=workers.lanes[k];
                                    if(w.complete.load(std::memory_order_acquire)==gen)
                                    {
                                        if(!w.prepared)++failures;
                                        else t.armed=true;
                                        candidates[k]=t.standby.get();
                                    }
                                    else {++missed;if(!delayed||k!=pool.used-1)++failures;}
                                }
                            if(route){profile.preparedPool=&pool;profile.directCachedPCM=true;}
                            h.engine.setPlaylistGraphProfileForTests(&profile);
                            const bool ok=dispatch();
                            h.engine.setPlaylistGraphProfileForTests(nullptr);
                            return ok;
                        });
                        if(dispatchDirty<0){expect(false,"Invalid dispatch allocation probe");return;}
                        directHits+=profile.directCachedHits;directRejects+=profile.directCachedRejects;
                        if(h.transport.getPosition()!=(pos+frames)%loopLength)++failures;
                        startups+=profile.startupCalls;
                        for(int ch=0;ch<2;++ch)
                            for(int j=0;j<frames;++j)
                            {
                                const auto v=buffer.getSample(ch,j);
                                const auto idx=static_cast<std::size_t>((i*2+ch)*frames+j);
                                if(!std::isfinite(v)){++failures;continue;}
                                peak=std::max(peak,std::abs(v));
                                if(route)
                                {
                                    ++compared;
                                    const auto delta=std::abs(double(v)-double(reference[idx]));
                                    maxDelta=std::max(maxDelta,delta);
                                    if(delta>1.0e-5)++failures;
                                }
                                else reference[idx]=v;
                            }
                        if(route&&boundary)
                        {
                            if(profile.directCachedHits!=activeCount-int(delayed||corrupt)||profile.directCachedRejects!=int(corrupt))++failures;
                            if(delayed)
                            {
                                workers.permitDelayed.store(gen,std::memory_order_release);
                                if(!awaitGeneration(gen,pool.used)){expect(false);return;}
                                ++late;
                            }
                            for(std::size_t k=0;k<pool.used;++k)
                            {
                                auto& t=pool.tickets[k];
                                if(t.armed||t.captureRequested)++failures;
                                const bool expectedSwap=!((delayed||corrupt)&&k==pool.used-1);
                                if((t.standby.get()!=candidates[k])!=expectedSwap)++failures;
                            }
                        }
                        // Probe owner-side recycling and publication independently;
                        // the intentional late-worker drain and PCM oracle are not
                        // part of the callback allocation scope.
                        const int schedulerDirty=countDirty(1,[&]{
                            if(route&&boundary&&gen+1<loops)
                            {
                                for(std::size_t k=0;k<pool.used;++k)candidates[k]=pool.tickets[k].standby.get();
                                ++recycled;++submitted;
                                workers.request.store(gen+1,std::memory_order_release);
                            }
                            if(route&&i==0)
                            {
                                for(std::size_t k=0;k<pool.used;++k)
                                    if(pool.tickets[k].captures!=1)return false;
                                ++submitted;workers.request.store(1,std::memory_order_release);
                            }
                            return true;
                        });
                        if(schedulerDirty<0){expect(false,"Invalid scheduler allocation probe");return;}
                        const int anyDirty=int(dispatchDirty!=0||schedulerDirty!=0);
                        dirty+=anyDirty;dirtyDispatch+=dispatchDirty;dirtyScheduler+=schedulerDirty;
                        dirtyOverlap+=int(dispatchDirty!=0&&schedulerDirty!=0);
                        const auto kind=static_cast<std::size_t>(i==0?0:boundary?(route&&(delayed||corrupt)?2:1):profile.startupCalls>0?3:4);
                        ++classBlocks[kind];classDirty[kind]+=anyDirty;
                    }
                    workers.drain();
                    int jobs=0;for(const auto& w:workers.lanes)jobs+=w.jobs;
                    h.engine.setPlaylistResetReuseForTests(false);h.transport.stop();
                    int captures=0,hits=0,rejected=0;
                    for(std::size_t k=0;k<pool.used;++k)
                    {
                        auto& t=pool.tickets[k];
                        captures+=t.captures;hits+=t.hits;rejected+=t.rejected;
                        expectEquals(t.captures,1);
                        expectEquals(t.hits,loops-1-((route>=2&&k==pool.used-1)?2:0));
                        expectEquals(t.rejected,(route==2&&k==pool.used-1)?2:0);
                        expect(!t.armed&&!t.captureRequested);
                    }
                    expectEquals(failures,0);expect(peak>1.0e-5f);
                    expectEquals(int(pool.used),route?activeCount:0);
                    expectEquals(duplicates,route?activeCount:0);expectEquals(overflow,0);
                    expectEquals(captures,route?activeCount:0);
                    expectEquals(submitted,route?loops-1:0);expectEquals(recycled,route?loops-2:0);
                    expectEquals(jobs,route?activeCount*(loops-1):0);
                    const int expectedHits=route?activeCount*(loops-1)-(route>=2?2:0):0;
                    expectEquals(hits,expectedHits);expectEquals(directHits,expectedHits);
                    expectEquals(rejected,route==2?2:0);expectEquals(directRejects,rejected);
                    expectEquals(late,route==3?2:0);expectEquals(missed,late);
                    int classified=0,classifiedDirty=0;
                    for(std::size_t k=0;k<classBlocks.size();++k)
                    {
                        classified+=classBlocks[k];classifiedDirty+=classDirty[k];
                        expect(classDirty[k]>=0&&classDirty[k]<=classBlocks[k]);
                    }
                    expectEquals(classified,callbacks);expectEquals(classifiedDirty,dirty);
                    expectEquals(dirty,dirtyDispatch+dirtyScheduler-dirtyOverlap);
                    expectEquals(classBlocks[0],1);expectEquals(classBlocks[2],route>=2?2:0);
                    expectEquals(classBlocks[1]+classBlocks[2],loops-1);
                    expectEquals(compared,route?callbacks*frames*2:0);
                    expectEquals(startups,activeCount*loops-expectedHits);
                    expect(maxDelta==0.0);
                    logMessage("[PLAYLIST-CONTINUOUS-DIRECT-ALLOC] rate="+juce::String(rate)+" block="+juce::String(frames)
                        +" mode="+juce::String(mode)+" route="+juce::String(route)
                        +" callbacks="+juce::String(callbacks)+" loops=6 captures="+juce::String(captures)
                        +" submitted="+juce::String(submitted)+" jobs="+juce::String(jobs)
                        +" recycled="+juce::String(recycled)+" late="+juce::String(late)+" hits="+juce::String(hits)
                        +" rejected="+juce::String(rejected)+" duplicates="+juce::String(duplicates)
                        +" overflow="+juce::String(overflow)+" startups="+juce::String(startups)
                        +" direct_hits="+juce::String(directHits)+" direct_rejects="+juce::String(directRejects)
                        +" missed="+juce::String(missed)+" active="+juce::String(activeCount)
                        +" control_clean="+juce::String(cleanControl)+" control_positive="+juce::String(positiveControl)
                        +" capture_blocks="+juce::String(classBlocks[0])+" boundary_blocks="+juce::String(classBlocks[1])
                        +" fallback_blocks="+juce::String(classBlocks[2])+" startup_blocks="+juce::String(classBlocks[3])
                        +" steady_blocks="+juce::String(classBlocks[4])+" dirty_capture="+juce::String(classDirty[0])
                        +" dirty_boundary="+juce::String(classDirty[1])+" dirty_fallback="+juce::String(classDirty[2])
                        +" dirty_startup="+juce::String(classDirty[3])+" dirty_steady="+juce::String(classDirty[4])
                        +" dirty_dispatch="+juce::String(dirtyDispatch)+" dirty_scheduler="+juce::String(dirtyScheduler)
                        +" dirty_overlap="+juce::String(dirtyOverlap)+" dirty="+juce::String(dirty)+" clean="+juce::String(callbacks-dirty)
                        +" compared="+juce::String(compared)+" max_delta="+juce::String(maxDelta,9)
                        +" failures="+juce::String(failures));
                }
            }
        }
#endif
    }
};
static PlaylistContinuousDirectAllocationTests playlistContinuousDirectAllocationTests;

class PlaylistCallbackPerformanceTests final : public juce::UnitTest
{
public:
    PlaylistCallbackPerformanceTests()
        :juce::UnitTest("playlist.callback.performance.v1","APEX.Arrangement"){}

    void runTest() override
    {
        beginTest("Warm playback callback comparison with bounded timing capture");
        constexpr int measured=256, warmup=24;
        constexpr double rate=44100.0;
        const auto file=writeStereoWav(0.20f,0.35f,65536,"playlist_performance");
        expect(file.existsAsFile());if(!file.existsAsFile())return;
        const auto ticksPerSecond=static_cast<double>(juce::Time::getHighResolutionTicksPerSecond());
        expect(ticksPerSecond>0.0);if(ticksPerSecond<=0.0)return;
#if JUCE_ENABLE_ALLOCATION_HOOKS
        beginTest("Allocation interception positive and negative controls");
        const auto countDirty=[&](int count,const std::function<bool()>& callback)
        {
            PlaylistAllocationProbe probeTest(count,callback);
            PlaylistAllocationProbeRunner runner;
            runner.setAssertOnFailure(false);
            juce::Array<juce::UnitTest*> tests;
            tests.add(&probeTest);
            runner.runTests(tests,12345);
            expectEquals(runner.getNumResults(),count);
            expectEquals(probeTest.dispatchFailures,0);
            int dirty=0;
            for(int i=0;i<runner.getNumResults();++i)
            {
                const auto* result=runner.getResult(i);
                if(!result){expect(false);continue;}
                expect(result->passes+result->failures==1);
                if(result->failures!=0)++dirty;
            }
            return dirty;
        };
        const auto cleanControl=countDirty(2,[](){return true;});
        const auto dirtyControl=countDirty(2,[]()
        {
            // Indirect volatile calls avoid optimization of a new/delete pair.
            void* (*volatile allocate)(std::size_t)=&::operator new;
            void (*volatile release)(void*)=&::operator delete;
            auto* p=allocate(32);
            release(p);
            return true;
        });
        expectEquals(cleanControl,0);
        expectEquals(dirtyControl,2);
        const bool allocationProbeReady=cleanControl==0 && dirtyControl==2;
        logMessage("[PLAYLIST-ALLOC-CONTROL] clean_dirty="+juce::String(cleanControl)+
                   " positive_dirty="+juce::String(dirtyControl)+" expected=2");
        beginTest("Warm playback callback comparison and allocation incidence");
#else
        logMessage("[PLAYLIST-ALLOC-CONTROL] unavailable=JUCE_ENABLE_ALLOCATION_HOOKS");
#endif
        for(int tracks:{1,8})
            for(int n:{64,128,256,512})
                for(bool segmented:{false,true})
                {
                    EngineHarness h;
                    auto chains=std::make_shared<AudioEngine::PluginChainSnapshotMap>();
                    auto latencies=std::make_shared<AudioEngine::ChainLatencyMap>();
                    PlaylistHostedDelayProcessor* probe=nullptr;
                    for(int k=0;k<tracks;++k)
                    {
                        auto* track=h.addTrack("Perf "+juce::String(k));
                        expect(track!=nullptr);if(!track)return;
                        auto* clip=h.clips.createAudioClip("Perf PCM",file);
                        expect(clip!=nullptr);if(!clip)return;
                        const auto loaded=h.audioFiles.loadForClip(clip->getID(),file,true);
                        expect(loaded.success);if(!loaded.success)return;
                        clip->setTrackID(track->getID());
                        clip->setPlaylistId("main");clip->setPlaylistAudible(true);
                        clip->setStartPosition(0);clip->setLength(65536);
                        clip->setSourceStartSample(0);clip->setSourceEndSample(65536);
                        if(k==0)
                        {
                            auto chain=std::make_shared<PluginChainCore>();
                            chain->prepare(rate,512);
                            auto plugin=std::make_unique<PlaylistHostedDelayProcessor>();
                            probe=plugin.get();
                            const auto slot=chain->appendPluginInstanceForTesting(std::move(plugin));
                            expectEquals(slot,0);if(slot!=0)return;
                            (*chains)[track->getID()]=chain;
                            (*latencies)[track->getID()]=chain->totalLatencySamples();
                        }
                    }
                    h.engine.publishPluginChainsSnapshot(chains);
                    h.engine.publishChainLatencies(latencies);
                    h.engine.markMasterPdcDirty();
                    MasterBusEngine master;
                    master.prepare(rate,512);
                    master.getCeiling().setMode(MasterCeilingCore::Mode::Off);
                    master.getDither().setMode(MasterDitherCore::Mode::Off);
                    ClickStateModel clickState;
                    clickState.activeMode.store(static_cast<int>(ClickActiveMode::Always));
                    ClickEngineCore click;
                    click.setSubsystems(&h.transport,&clickState);click.prepare(rate,512);
                    ControlRoomEngine room;
                    room.prepare(rate,512);
                    juce::AudioBuffer<float> buffer(2,n);
                    const juce::AudioSourceChannelInfo range(buffer);
                    h.transport.play();h.processBlocks(20);
                    h.transport.setPosition(0);
                    h.transport.setLoopRange(0,192);h.transport.setLooping(true);
                    auto process=[&]()
                    {
                        if(segmented)
                            return PlaylistSegmentedMonitorProof::process(h.engine,master,click,room,range,8);
                        // Existing callback stage order; deliberately no device,
                        // recorder, input copy or ApplicationCore outer overhead.
                        click.processBlock(h.transport.getPosition(),n);
                        h.engine.process(range);
                        auto* l=buffer.getWritePointer(0);
                        auto* r=buffer.getWritePointer(1);
                        master.processBlock(l,r,n);
                        click.sumIntoOutput(l,r,n,h.engine.getTransportFadeRamp(n));
                        room.processBlock(range);
                        return true;
                    };
                    for(int i=0;i<warmup;++i)expect(process());
                    const auto initial=probe->processed;
                    const auto period=computeCallbackPeriodTicks(n,rate,ticksPerSecond);
                    expect(period>0);
                    std::array<int64_t,measured> elapsed{};
                    CallbackAuditAccumulator audit;
                    int failures=0,nonFinite=0;
                    for(int i=0;i<measured;++i)
                    {
                        const auto start=juce::Time::getHighResolutionTicks();
                        const bool ok=process();
                        const auto end=juce::Time::getHighResolutionTicks();
                        elapsed[static_cast<std::size_t>(i)]=end-start;
                        CallbackAuditRecord record;
                        record.sequence=static_cast<uint64_t>(i);
                        record.numSamples=n;record.periodTicks=period;
                        record.durationTicks=end-start;
                        record.deadlineMiss=record.durationTicks>period?1:0;
                        audit.add(record);
                        if(!ok)++failures;
                        for(int ch=0;ch<2;++ch)
                            for(int s=0;s<n;++s)
                                if(!std::isfinite(buffer.getSample(ch,s)))++nonFinite;
                    }
                    const auto stats=audit.snapshot(0);
                    std::sort(elapsed.begin(),elapsed.end());
                    const auto us=[&](int64_t ticks){return 1.0e6*ticks/ticksPerSecond;};
                    const auto percentile=[&](double p)
                    {
                        const auto index=static_cast<std::size_t>(std::ceil(p*measured))-1;
                        return us(elapsed[index]);
                    };
                    juce::String line="[PLAYLIST-PERF] path="+juce::String(segmented?"segmented":"legacy");
                    line+=" tracks="+juce::String(tracks)+" block="+juce::String(n);
                    line+=" callbacks="+juce::String(measured)+" rate=44100";
                    line+=" p50_us="+juce::String(percentile(0.50),3);
                    line+=" p95_us="+juce::String(percentile(0.95),3);
                    line+=" p99_us="+juce::String(percentile(0.99),3);
                    line+=" max_us="+juce::String(us(elapsed.back()),3);
                    line+=" budget_us="+juce::String(us(period),3);
                    line+=" overruns="+juce::String(static_cast<juce::int64>(stats.engineOverruns));
                    line+=" failures="+juce::String(failures);
                    logMessage(line);
                    expectEquals(failures,0);
                    expectEquals(nonFinite,0);
                    expect(probe->processed==initial+static_cast<int64_t>(measured)*n);
                    expect(stats.callbacks==static_cast<uint64_t>(measured));
                    expect(stats.engineOverruns==stats.deadlineMisses);
                    expect(elapsed.front()>=0);
                    // Separate instrumented pass: preserve historical uninstrumented
                    // [PLAYLIST-PERF] rows and never gate CI on wall-clock speed.
                    if (segmented)
                    {
                        constexpr int profileCallbacks=64;
                        PlaylistSegmentedMonitorProof::StageProfile totals;
                        int64_t totalTicks=0;
                        int expectedSegments=0;
                        int profileFailures=0;
                        const auto processedBefore=probe->processed;
                        for (int i=0;i<profileCallbacks;++i)
                        {
                            const auto position=h.transport.getPosition();
                            expect(position>=0 && position<192);
                            expectedSegments+=static_cast<int>(1+(position+n-1)/192);
                            PlaylistSegmentedMonitorProof::StageProfile profile;
                            const auto start=juce::Time::getHighResolutionTicks();
                            const auto result=PlaylistSegmentedMonitorProof::processWithOutcome(
                                h.engine,master,click,room,range,8,&profile);
                            const auto duration=juce::Time::getHighResolutionTicks()-start;
                            if (result!=PlaylistSegmentedMonitorProof::Outcome::Completed)
                                ++profileFailures;
                            expect(profile.segments==1+(position+n-1)/192);
                            expect(profile.clickTicks>=0 && profile.graphAndGuardsTicks>=0 &&
                                   profile.masterAndSumTicks>=0 && profile.monitorTicks>=0);
                            expect(duration>=profile.clickTicks+profile.graphAndGuardsTicks+
                                   profile.masterAndSumTicks+profile.monitorTicks);
                            totals.segments+=profile.segments;
                            totals.clickTicks+=profile.clickTicks;
                            totals.graphAndGuardsTicks+=profile.graphAndGuardsTicks;
                            totals.masterAndSumTicks+=profile.masterAndSumTicks;
                            totals.monitorTicks+=profile.monitorTicks;
                            totalTicks+=duration;
                        }
                        expectEquals(profileFailures,0);
                        expectEquals(totals.segments,expectedSegments);
                        expect(probe->processed==processedBefore+static_cast<int64_t>(profileCallbacks)*n);
                        const auto meanUs=[&](int64_t ticks){return us(ticks)/profileCallbacks;};
                        const auto residual=totalTicks-totals.clickTicks-totals.graphAndGuardsTicks-
                            totals.masterAndSumTicks-totals.monitorTicks;
                        juce::String profileLine="[PLAYLIST-STAGES] tracks="+juce::String(tracks);
                        profileLine+=" block="+juce::String(n)+" callbacks="+juce::String(profileCallbacks);
                        profileLine+=" segments="+juce::String(totals.segments);
                        profileLine+=" click_mean_us="+juce::String(meanUs(totals.clickTicks),3);
                        profileLine+=" graph_guards_mean_us="+juce::String(meanUs(totals.graphAndGuardsTicks),3);
                        profileLine+=" master_sum_mean_us="+juce::String(meanUs(totals.masterAndSumTicks),3);
                        profileLine+=" monitor_mean_us="+juce::String(meanUs(totals.monitorTicks),3);
                        profileLine+=" residual_mean_us="+juce::String(meanUs(residual),3);
                        profileLine+=" total_mean_us="+juce::String(meanUs(totalTicks),3);
                        profileLine+=" failures="+juce::String(profileFailures);
                        logMessage(profileLine);
                    }
#if JUCE_ENABLE_ALLOCATION_HOOKS
                    if(allocationProbeReady)
                    {
                        constexpr int allocationCallbacks=32;
                        const auto processedBefore=probe->processed;
                        const auto dirty=countDirty(allocationCallbacks,process);
                        expect(probe->processed==processedBefore+static_cast<int64_t>(allocationCallbacks)*n);
                        logMessage("[PLAYLIST-ALLOC] mode=wrap path="+juce::String(segmented?"segmented":"legacy")+
                            " tracks="+juce::String(tracks)+" block="+juce::String(n)+
                            " callbacks="+juce::String(allocationCallbacks)+
                            " dirty_callbacks="+juce::String(dirty)+
                            " clean_callbacks="+juce::String(allocationCallbacks-dirty)+
                            " scope=juce_new_delete_current_thread");
                    }
#endif
                    h.transport.stop();
                    h.engine.publishPluginChainsSnapshot(nullptr);
                }
        beginTest("Matched no-wrap callback comparison with independent AB/BA fixtures");
        constexpr int matchedCallbacks=64;
        // Each order uses fresh fixtures, not two simultaneously live engines:
        // automation singletons and engine ownership must not overlap.
        for(int tracks:{1,8,32})
            for(int n:{64,128,256,512})
                for(int trial=0;trial<2;++trial)
                {
                    if(tracks==32 && n!=64 && n!=256)continue;
                    std::vector<float> reference(static_cast<std::size_t>(2*n*matchedCallbacks));
                    bool haveReference=false;
                    for(bool segmented:{trial==1,trial!=1})
                    {
                        EngineHarness h;
                        auto chains=std::make_shared<AudioEngine::PluginChainSnapshotMap>();
                        auto latencies=std::make_shared<AudioEngine::ChainLatencyMap>();
                        PlaylistHostedDelayProcessor* probe=nullptr;
                        for(int k=0;k<tracks;++k)
                        {
                            auto* track=h.addTrack("Perf "+juce::String(k));
                            expect(track!=nullptr);if(!track)return;
                            auto* clip=h.clips.createAudioClip("Perf PCM",file);
                            expect(clip!=nullptr);if(!clip)return;
                            const auto loaded=h.audioFiles.loadForClip(clip->getID(),file,true);
                            expect(loaded.success);if(!loaded.success)return;
                            clip->setTrackID(track->getID());
                            clip->setPlaylistId("main");clip->setPlaylistAudible(true);
                            clip->setStartPosition(0);clip->setLength(65536);
                            clip->setSourceStartSample(0);clip->setSourceEndSample(65536);
                            if(k==0)
                            {
                                auto chain=std::make_shared<PluginChainCore>();
                                chain->prepare(rate,512);
                                auto plugin=std::make_unique<PlaylistHostedDelayProcessor>();
                                probe=plugin.get();
                                const auto slot=chain->appendPluginInstanceForTesting(std::move(plugin));
                                expectEquals(slot,0);if(slot!=0)return;
                                (*chains)[track->getID()]=chain;
                                (*latencies)[track->getID()]=chain->totalLatencySamples();
                            }
                        }
                        h.engine.publishPluginChainsSnapshot(chains);
                        h.engine.publishChainLatencies(latencies);
                        h.engine.markMasterPdcDirty();
                        MasterBusEngine master;
                        master.prepare(rate,512);
                        master.getCeiling().setMode(MasterCeilingCore::Mode::Off);
                        master.getDither().setMode(MasterDitherCore::Mode::Off);
                        ClickStateModel clickState;
                        clickState.activeMode.store(static_cast<int>(ClickActiveMode::Always));
                        ClickEngineCore click;
                        click.setSubsystems(&h.transport,&clickState);click.prepare(rate,512);
                        ControlRoomEngine room;
                        room.prepare(rate,512);
                        juce::AudioBuffer<float> buffer(2,n);
                        const juce::AudioSourceChannelInfo range(buffer);
                        h.transport.play();h.processBlocks(20);
                        h.transport.setPosition(0);
                        h.transport.setLoopRange(0,65536);h.transport.setLooping(true);
                        auto process=[&]()
                        {
                            if(segmented)
                                return PlaylistSegmentedMonitorProof::process(h.engine,master,click,room,range,8);
                            // Existing callback stage order; deliberately no device,
                            // recorder, input copy or ApplicationCore outer overhead.
                            click.processBlock(h.transport.getPosition(),n);
                            h.engine.process(range);
                            auto* l=buffer.getWritePointer(0);
                            auto* r=buffer.getWritePointer(1);
                            master.processBlock(l,r,n);
                            click.sumIntoOutput(l,r,n,h.engine.getTransportFadeRamp(n));
                            room.processBlock(range);
                            return true;
                        };
                        for(int i=0;i<warmup;++i)expect(process());
                        const auto initial=probe->processed;
                        expect(h.transport.getPosition()==static_cast<int64_t>(warmup)*n);
                        const auto period=computeCallbackPeriodTicks(n,rate,ticksPerSecond);
                        expect(period>0);
                        std::array<int64_t,matchedCallbacks> elapsed{};
                        int failures=0,overruns=0,nonFinite=0;
                        float maxDelta=0.f,peak=0.f;
                        for(int i=0;i<matchedCallbacks;++i)
                        {
                            const auto expectedPosition=static_cast<int64_t>(warmup+i)*n;
                            expect(h.transport.getPosition()==expectedPosition);
                            expect(expectedPosition+n<65536);
                            const auto startTick=juce::Time::getHighResolutionTicks();
                            const bool ok=process();
                            const auto duration=juce::Time::getHighResolutionTicks()-startTick;
                            elapsed[static_cast<std::size_t>(i)]=duration;
                            if(!ok)++failures;
                            if(duration>period)++overruns;
                            expect(h.transport.getPosition()==expectedPosition+n);
                            for(int ch=0;ch<2;++ch)
                                for(int sample=0;sample<n;++sample)
                                {
                                    const auto value=buffer.getSample(ch,sample);
                                    const auto index=static_cast<std::size_t>((i*2+ch)*n+sample);
                                    if(!std::isfinite(value))++nonFinite;
                                    else
                                    {
                                        peak=std::max(peak,std::abs(value));
                                        if(haveReference)
                                            maxDelta=std::max(maxDelta,std::abs(value-reference[index]));
                                        else reference[index]=value;
                                    }
                                }
                        }
                        expectEquals(failures,0);
                        expectEquals(nonFinite,0);
                        expect(peak>0.001f);
                        expect(probe->processed==initial+static_cast<int64_t>(matchedCallbacks)*n);
                        if(haveReference)expectWithinAbsoluteError(maxDelta,0.f,1.0e-5f);
                        std::sort(elapsed.begin(),elapsed.end());
                        expect(elapsed.front()>=0);
                        const auto us=[&](int64_t ticks){return 1.0e6*ticks/ticksPerSecond;};
                        const auto percentile=[&](double p)
                        {
                            return us(elapsed[static_cast<std::size_t>(std::ceil(p*matchedCallbacks))-1]);
                        };
                        juce::String line="[PLAYLIST-MATCHED] path="+juce::String(segmented?"segmented":"legacy");
                        line+=" order="+juce::String(trial==0?"AB":"BA");
                        line+=" tracks="+juce::String(tracks)+" block="+juce::String(n);
                        line+=" callbacks="+juce::String(matchedCallbacks)+" segments_per_callback=1 rate=44100";
                        line+=" p50_us="+juce::String(percentile(0.50),3);
                        line+=" p95_us="+juce::String(percentile(0.95),3);
                        line+=" p99_us="+juce::String(percentile(0.99),3);
                        line+=" max_us="+juce::String(us(elapsed.back()),3);
                        line+=" budget_us="+juce::String(us(period),3);
                        line+=" overruns="+juce::String(overruns)+" failures="+juce::String(failures);
                        line+=" pcm_compared="+juce::String(haveReference?1:0);
                        line+=" pcm_max_delta="+juce::String(maxDelta,9);
                        logMessage(line);
                        haveReference=true;
#if JUCE_ENABLE_ALLOCATION_HOOKS
                        if(allocationProbeReady)
                        {
                            constexpr int allocationCallbacks=32;
                            // Maximum (24+64+32)*512=61440, below the loop end.
                            const auto positionBefore=h.transport.getPosition();
                            const auto processedBefore=probe->processed;
                            expect(positionBefore+allocationCallbacks*n<65536);
                            const auto dirty=countDirty(allocationCallbacks,process);
                            expect(h.transport.getPosition()==positionBefore+allocationCallbacks*n);
                            expect(probe->processed==processedBefore+static_cast<int64_t>(allocationCallbacks)*n);
                            logMessage("[PLAYLIST-ALLOC] mode=no_wrap path="+juce::String(segmented?"segmented":"legacy")+
                                " order="+juce::String(trial==0?"AB":"BA")+
                                " tracks="+juce::String(tracks)+" block="+juce::String(n)+
                                " callbacks="+juce::String(allocationCallbacks)+
                                " dirty_callbacks="+juce::String(dirty)+
                                " clean_callbacks="+juce::String(allocationCallbacks-dirty)+
                                " scope=juce_new_delete_current_thread");
                        }
#endif
                        h.transport.stop();
                        h.engine.publishPluginChainsSnapshot(nullptr);
                    }
                }
        file.getParentDirectory().deleteRecursively();
    }
};
static PlaylistCallbackPerformanceTests playlistCallbackPerformanceTests;
#endif

class PlaylistSegmentPdcProofTests final : public juce::UnitTest
{
public:
    PlaylistSegmentPdcProofTests()
        :juce::UnitTest("playlist.segment.pdc.proof.v1","APEX.Arrangement"){}
    void runTest() override
    {
        beginTest("Master PDC sample oracle across variable segments and repeated ring wraps");
        RoutingSnapshot graph;
        graph.nodes.push_back({"fast-node","fast-track",RoutingNodeType::Track,true});
        graph.nodes.push_back({"slow-node","slow-track",RoutingNodeType::Track,true});
        graph.nodeIndexById.emplace("fast-node",0);
        graph.nodeIndexById.emplace("slow-node",1);
        RoutingSnapshot::EdgeSnapshot fast;
        fast.id="fast-edge";fast.sourceNodeId="fast-node";fast.destNodeId="master";
        auto slow=fast;slow.id="slow-edge";slow.sourceNodeId="slow-node";
        graph.edges.push_back(fast);graph.edges.push_back(slow);
        constexpr int frames=100000;
        const auto signal=[](int i,int ch) noexcept
        {
            return i<0?0.f:static_cast<float>((i*(ch?23:17)+ch*11)%251-125)/128.f;
        };
        for(int delay:{1,73,733,4097})
        {
            MasterPdcCore pdc;
            pdc.prepare(44100.0,512);
            const std::map<TrackID,int> latency{{"fast-track",0},{"slow-track",delay}};
            pdc.sync(graph,&latency,512);
            expectEquals(pdc.getEdgeDelay("fast-edge"),delay);
            expectEquals(pdc.getEdgeDelay("slow-edge"),0);
            int offset=0,part=0;
            constexpr int sizes[]={1,17,31,64,173,256,512,127,1024};
            std::array<float,1024> left{},right{};
            int bad=0;
            while(offset<frames)
            {
                const int count=std::min(sizes[part++%9],frames-offset);
                for(int i=0;i<count;++i)
                {
                    left[i]=signal(offset+i,0);
                    right[i]=signal(offset+i,1);
                }
                pdc.processEdge("fast-edge",left.data(),right.data(),count);
                for(int i=0;i<count;++i)
                    if(left[i]!=signal(offset+i-delay,0) ||
                       right[i]!=signal(offset+i-delay,1))++bad;
                offset+=count;
            }
            expectEquals(bad,0,"Independent delayed-sample oracle, delay="+juce::String(delay));
            expectEquals(offset,frames);
            expect(pdc.getRealtimeUnpreparedEdgeCount()==0);
        }

        beginTest("Real routed loop segments preserve nonzero legacy master compensation");
        const auto file=writeStereoWav(0.25f,0.75f,65536,"playlist_segment_pdc");
        {
            EngineHarness h;
            auto* source=h.addTrack("Fast source");
            auto* silent=h.addTrack("Silent latency reference");
            expect(source!=nullptr && silent!=nullptr);
            if(!source || !silent)return;
            auto latencies=std::make_shared<AudioEngine::ChainLatencyMap>();
            (*latencies)[source->getID()]=0;
            (*latencies)[silent->getID()]=73;
            h.engine.publishChainLatencies(latencies);
            // Reserve the actual master compensation ring on the control thread.
            h.engine.prepare(44100.0,512);
            h.engine.markMasterPdcDirty();
            h.transport.play();
            h.processBlocks(20); // silent, steady transport and routing ramps
            const auto start=h.transport.getPosition();
            auto* clip=h.clips.createAudioClip("Delayed source",file);
            expect(clip!=nullptr);if(!clip)return;
            const auto loaded=h.audioFiles.loadForClip(clip->getID(),file,true);
            expect(loaded.success);if(!loaded.success)return;
            clip->setTrackID(source->getID());
            clip->setPlaylistId("main");clip->setPlaylistAudible(true);
            clip->setStartPosition(start);clip->setLength(65536);
            clip->setSourceStartSample(0);clip->setSourceEndSample(65536);
            h.transport.setLoopRange(start,start+192);
            h.transport.setLooping(true);
            juce::AudioBuffer<float> out(2,512);
            out.clear();
            const juce::AudioSourceChannelInfo range(out);
            expect(h.engine.processPlaylistLoopForTests(range,3));
            expect(h.transport.getPosition()==start+128);
            for(int ch=0;ch<2;++ch)
                expect(out.getMagnitude(ch,0,73)<1.0e-6f,
                       "First 73 samples must retain the pre-loop silent PDC history");
            expect(out.getMagnitude(1,73,119)>0.01f,
                   "Compensated source arrives within first segment");
            expect(out.getMagnitude(1,192,192)>0.01f,
                   "Compensated source continues after a loop wrap");
            for(int ch=0;ch<2;++ch)
                for(int i=0;i<512;++i)expect(std::isfinite(out.getSample(ch,i)));
            h.transport.stop();
        }
        file.getParentDirectory().deleteRecursively();
    }
};
static PlaylistSegmentPdcProofTests playlistSegmentPdcProofTests;

class PlaylistGraphDispatchProofTests final : public juce::UnitTest
{
public:
    PlaylistGraphDispatchProofTests()
        :juce::UnitTest("playlist.graph.dispatch.proof.v1","APEX.Arrangement"){}
    void runTest() override
    {
        beginTest("Bounded segmented graph writes only the selected output range");
        const auto file=writeStereoWav(0.25f,0.75f,65536,"playlist_graph_dispatch");
        {
            EngineHarness h;
            auto* track=h.addTrack("Loop graph proof");
            expect(track!=nullptr);if(!track)return;
            auto* clip=h.clips.createAudioClip("Loop source",file);
            expect(clip!=nullptr);if(!clip)return;
            const auto loaded=h.audioFiles.loadForClip(clip->getID(),file,true);
            expect(loaded.success);if(!loaded.success)return;
            clip->setTrackID(track->getID());
            clip->setPlaylistId("main");clip->setPlaylistAudible(true);
            clip->setStartPosition(0);clip->setLength(65536);
            clip->setSourceStartSample(0);clip->setSourceEndSample(65536);
            h.transport.setPosition(1024);
            h.transport.play();
            h.processBlocks(20);
            const auto start=h.transport.getPosition();
            h.transport.setLoopRange(start-128,start+192);
            h.transport.setLooping(true);
            juce::AudioBuffer<float> output(2,544);
            for(int ch=0;ch<2;++ch)
                for(int i=0;i<544;++i)output.setSample(ch,i,-0.75f);
            const juce::AudioSourceChannelInfo range(&output,16,512);
            expect(!h.engine.processPlaylistLoopForTests(range,1));
            expect(h.transport.getPosition()==start);
            for(int ch=0;ch<2;++ch)
                for(int i=0;i<544;++i)expectEquals(output.getSample(ch,i),-0.75f);
            expect(h.engine.processPlaylistLoopForTests(range,2));
            expect(h.transport.getPosition()==start-128);
            for(int ch=0;ch<2;++ch)
            {
                for(int i=0;i<16;++i)expectEquals(output.getSample(ch,i),-0.75f);
                for(int i=528;i<544;++i)expectEquals(output.getSample(ch,i),-0.75f);
                for(int i=16;i<528;++i)
                {
                    expect(std::isfinite(output.getSample(ch,i)));
                    expect(output.getSample(ch,i)>=0.f);
                }
            }
            expect(output.getMagnitude(0,16,192)>0.05f);
            expect(output.getMagnitude(1,208,320)>0.05f);
            beginTest("Multiple short wraps and unsupported recording reject before dispatch");
            h.transport.setLoopRange(start-128,start-96);
            expect(h.engine.processPlaylistLoopForTests(range,16));
            expect(h.transport.getPosition()==start-128);
            juce::AudioBuffer<float> input(1,512);
            h.engine.setLiveInputBuffer(&input,512,1);
            expect(!h.engine.processPlaylistLoopForTests(range,16));
            h.engine.clearLiveInputBuffer();
            h.engine.setPostFaderRecordCaptureEnabled(true);
            expect(!h.engine.processPlaylistLoopForTests(range,16));
            h.engine.setPostFaderRecordCaptureEnabled(false);
            h.transport.stop();
        }
        file.getParentDirectory().deleteRecursively();
    }
};
static PlaylistGraphDispatchProofTests playlistGraphDispatchProofTests;

class PlaylistSegmentTimelineTests final : public juce::UnitTest
{
public:
    PlaylistSegmentTimelineTests()
        :juce::UnitTest("playlist.segment.timeline.v1","APEX.Arrangement"){}
    void runTest() override
    {
        beginTest("Real callbacks publish matching plugin and native automation timeline");
        PluginPlayheadInfoCore playhead;
        EngineHarness h;
        h.engine.setPluginPlayheadInfoCore(&playhead);
        auto& clock=apex::automation::AutomationSystem::getInstance().getClock();
        h.transport.setTempo(137.0);
        h.transport.setPosition(8192);
        h.transport.play();
        auto check=[&](int count,bool playing)
        {
            const auto start=h.transport.getPosition();
            juce::AudioBuffer<float> output(2,count);
            h.processInto(output);
            const auto info=playhead.getPlayhead()->getPosition();
            expect(static_cast<bool>(info));
            if(!info)return;
            const auto samples=info->getTimeInSamples();
            const auto ppq=info->getPpqPosition();
            const auto bpm=info->getBpm();
            expect(static_cast<bool>(samples) && static_cast<bool>(ppq) && static_cast<bool>(bpm));
            if(!samples || !ppq || !bpm)return;
            expect(*samples==start);
            expectWithinAbsoluteError(*bpm,h.transport.getTempo(),1.0e-12);
            const double expected=(static_cast<double>(start)/44100.0/60.0)*(*bpm);
            expectWithinAbsoluteError(*ppq,expected,1.0e-12);
            expectWithinAbsoluteError(clock.captureInputPPQ(),*ppq,1.0e-12);
            expect(info->getIsPlaying()==playing);
            expect(clock.isTransportRollingRT()==playing);
        };
        for(int count:{31,177,304})check(count,true);
        h.transport.setTempo(93.5);
        check(128,true);
        beginTest("Exact loop boundary publishes wrapped PPQ on following callback");
        const auto pos=h.transport.getPosition();
        h.transport.setLoopRange(pos-256,pos+64);
        h.transport.setLooping(true);
        check(64,true);
        expect(h.transport.getPosition()==pos-256);
        check(128,true);
        h.transport.setLooping(false);
        h.transport.setPosition(1024);
        check(64,true);
        beginTest("Stop fade preserves stopped plugin and automation timeline");
        h.transport.stop();
        check(128,false);
        check(64,false);
        h.engine.setPluginPlayheadInfoCore(nullptr);
    }
};
static PlaylistSegmentTimelineTests playlistSegmentTimelineTests;

class PlaylistLiveInputWindowTests final : public juce::UnitTest
{
public:
    PlaylistLiveInputWindowTests()
        :juce::UnitTest("playlist.live.input.window.v1","APEX.Arrangement"){}
    void runTest() override
    {
        beginTest("Nonuniform hardware input windows preserve routed samples and channel mapping");
        for(bool mono:{true,false})
        {
            EngineHarness h;
            auto* track=h.addTrack("Segmented monitoring");
            expect(track!=nullptr);if(!track)return;
            track->setArmed(true);
            track->setInputSource(0,mono);
            juce::AudioBuffer<float> input(2,512),reference(2,512);
            for(int i=0;i<512;++i)
            {
                input.setSample(0,i,0.15f+0.5f*static_cast<float>(i)/511.f);
                input.setSample(1,i,0.7f-0.4f*static_cast<float>(i)/511.f);
            }
            for(int i=0;i<40;++i)
            {
                h.engine.setLiveInputBuffer(&input,512,2);
                h.processInto(reference);
            }
            expect(reference.getMagnitude(0,0,512)>0.1f);
            expect(std::abs(reference.getSample(0,0)-reference.getSample(0,511))>0.05f);
            if(!mono)expect(std::abs(reference.getSample(0,0)-reference.getSample(1,0))>0.05f);
            int offset=0;
            for(int count:{173,177,162})
            {
                juce::AudioBuffer<float> output(2,count);
                expect(h.engine.setLiveInputBufferWindow(&input,512,2,offset,count));
                h.processInto(output);
                for(int ch=0;ch<2;++ch)
                    for(int i=0;i<count;++i)
                        expectWithinAbsoluteError(output.getSample(ch,i),
                            reference.getSample(ch,offset+i),1.0e-5f);
                offset+=count;
            }
            expectEquals(offset,512);
            beginTest("Invalid window and missing physical channels do not read stale input");
            juce::AudioBuffer<float> out(2,32);
            expect(!h.engine.setLiveInputBufferWindow(&input,512,2,500,32));
            h.processInto(out);
            expect(out.getMagnitude(0,0,32)<1.0e-6f);
            expect(!h.engine.setLiveInputBufferWindow(&input,513,2,0,32));
            expect(!h.engine.setLiveInputBufferWindow(&input,512,2,-1,32));
            expect(!h.engine.setLiveInputBufferWindow(&input,512,2,0,0));
            expect(!h.engine.setLiveInputBufferWindow(nullptr,512,2,0,32));
            expect(!h.engine.setLiveInputBufferWindow(&input,64,2,48,32));
            expect(h.engine.setLiveInputBufferWindow(&input,512,0,128,32));
            h.processInto(out);
            expect(out.getMagnitude(0,0,32)<1.0e-6f);
            if(!mono)
            {
                expect(h.engine.setLiveInputBufferWindow(&input,512,1,128,32));
                h.processInto(out);
                expect(out.getMagnitude(0,0,32)<1.0e-6f);
            }
            beginTest("Full-buffer setter clears old segment offset");
            expect(h.engine.setLiveInputBufferWindow(&input,512,2,128,32));
            h.engine.setLiveInputBuffer(&input,512,2);
            h.processInto(reference);
            expect(reference.getMagnitude(0,0,512)>0.1f);
            h.engine.clearLiveInputBuffer();
            h.processInto(out);
            expect(out.getMagnitude(0,0,32)<1.0e-6f);
        }
    }
};
static PlaylistLiveInputWindowTests playlistLiveInputWindowTests;

class PlaylistEngineEligibilityTests final : public juce::UnitTest
{
public:
    PlaylistEngineEligibilityTests()
        :juce::UnitTest("playlist.engine.eligibility.v1","APEX.Arrangement"){}
    void runTest() override
    {
        using Status=SoundEngine::PlaylistAuditSession::Status;
        const auto file=writeStereoWav(0.25f,0.75f,65536,"playlist_eligibility");
        {
            EngineHarness h;
            auto* track=h.addTrack("Eligibility");
            expect(track!=nullptr);if(!track)return;
            auto* clip=h.clips.createAudioClip("Identity",file);
            expect(clip!=nullptr);if(!clip)return;
            const auto loaded=h.audioFiles.loadForClip(clip->getID(),file,true);
            expect(loaded.success);if(!loaded.success)return;
            clip->setTrackID(track->getID());
            clip->setPlaylistId("main");
            clip->setPlaylistAudible(true);
            clip->setLength(65536);clip->setStartPosition(0);
            clip->setSourceStartSample(0);clip->setSourceEndSample(65536);
            clip->setGain(1.f);
            expect(h.engine.configurePlaylistAuditSessionForTests(track->getID(),512));
            beginTest("No ramp state inspection without callback drain");
            expect(h.engine.tickDrainedPlaylistAuditForTests(0,false,true)==Status::Suspended);
            expect(h.engine.tickDrainedPlaylistAuditForTests(0,true,false)==Status::Suspended);
            beginTest("Unsettled initial ordinary clip gain rejects capture");
            expect(h.engine.tickDrainedPlaylistAuditForTests(0,true,true)==Status::InvalidCapture);
            // Real callback warmup (no device thread exists in this harness).
            h.transport.play();
            h.processBlocks(40);
            expect(h.engine.tickDrainedPlaylistAuditForTests(0,true,true)==Status::Published);
            beginTest("Gain edit invalidates settled eligibility until the real ramp catches up");
            clip->setGain(0.5f);
            expect(h.engine.tickDrainedPlaylistAuditForTests(0,true,true)==Status::InvalidCapture);
            h.processBlocks(40);
            expect(h.engine.tickDrainedPlaylistAuditForTests(0,true,true)==Status::Published);
            beginTest("Connected unrelated processing does not reject an identity clip");
            DAW::AutomationManagerCore automation;
            DAW::ClipRegionPluginCore regionPlugins;
            h.engine.setAutomationManager(&automation);
            h.engine.setClipRegionPluginCore(&regionPlugins);
            automation.setLaneEnabled(track->getID(),
                DAW::AutomationLaneCore::makeClipGainParameterId("unrelated"),true);
            expect(h.engine.tickDrainedPlaylistAuditForTests(4,true,true)==Status::Published);
            beginTest("Own clip automation and legacy track Tape Stop reject capture");
            const auto parameter=DAW::AutomationLaneCore::makeClipPanParameterId(clip->getID());
            automation.setLaneEnabled(track->getID(),parameter,false);
            expect(h.engine.tickDrainedPlaylistAuditForTests(4,true,true)==Status::InvalidCapture);
            automation.clearLane(track->getID(),parameter);
            expect(h.engine.tickDrainedPlaylistAuditForTests(4,true,true)==Status::Published);
            automation.setLaneEnabled(track->getID(),DAW::AutomationLaneCore::trackTapeStopParameterId,true);
            expect(h.engine.tickDrainedPlaylistAuditForTests(4,true,true)==Status::InvalidCapture);
            automation.clearLane(track->getID(),DAW::AutomationLaneCore::trackTapeStopParameterId);
            expect(h.engine.tickDrainedPlaylistAuditForTests(4,true,true)==Status::Published);
            expect(h.engine.tickDrainedPlaylistAuditForTests(4,true,true)==Status::Idle);
            // A lane on another clip cannot spuriously invalidate the
            // already eligible track if nothing else changed.
            automation.setLaneEnabled(track->getID(),
                DAW::AutomationLaneCore::makeClipPanParameterId("other"),true);
            expect(h.engine.tickDrainedPlaylistAuditForTests(4,true,true)==Status::Idle);
            beginTest("Managed audit suspension and recovery leave real routed master unchanged");
            juce::AudioBuffer<float> reference(2,512),suspended(2,512),resumed(2,512);
            const auto prior=h.engine.playlistAuditCountsForTests();
            h.processInto(reference);
            const auto active=h.engine.playlistAuditCountsForTests();
            expect(reference.getMagnitude(0,0,512)>0.01f);
            expect(active.compared==prior.compared+1);
            expect(active.mismatched==prior.mismatched);
            // Disabled automation still makes the descriptor ineligible,
            // but the legacy output must remain identical.
            automation.setLaneEnabled(track->getID(),parameter,false);
            expect(h.engine.tickDrainedPlaylistAuditForTests(4,true,true)==Status::InvalidCapture);
            h.processInto(suspended);
            const auto inactive=h.engine.playlistAuditCountsForTests();
            expect(inactive.compared==active.compared);
            automation.clearLane(track->getID(),parameter);
            expect(h.engine.tickDrainedPlaylistAuditForTests(4,true,true)==Status::Published);
            h.processInto(resumed);
            const auto recovered=h.engine.playlistAuditCountsForTests();
            expect(recovered.compared==active.compared+1);
            expect(recovered.mismatched==active.mismatched);
            expect(recovered.transitions==active.transitions);
            for(int ch=0;ch<2;++ch)
                for(int sample=0;sample<512;++sample)
                {
                    expectWithinAbsoluteError(suspended.getSample(ch,sample),
                        reference.getSample(ch,sample),1.0e-6f);
                    expectWithinAbsoluteError(resumed.getSample(ch,sample),
                        reference.getSample(ch,sample),1.0e-6f);
                }
            beginTest("Direct clip render edits invalidate even without editor revision");
            auto tick=[&]{return h.engine.tickDrainedPlaylistAuditForTests(4,true,true);};
            clip->setName("Display only rename");
            expect(tick()==Status::Idle);
            clip->setStartPosition(64);
            expect(tick()==Status::Published);
            expect(tick()==Status::Idle);
            clip->setFadeInLength(32);
            expect(tick()==Status::Published);
            clip->setReversed(true);
            expect(tick()==Status::Published);
            clip->setPitchTargetFromUI(1.f);
            expect(tick()==Status::InvalidCapture);
            expect(tick()==Status::InvalidCapture);
            clip->setPitchTargetFromUI(0.f);
            expect(tick()==Status::Published);
            clip->setMuted(true);
            expect(tick()==Status::Published);
            expect(tick()==Status::Idle);
            clip->setMuted(false);
            expect(tick()==Status::Published);
            clip->setPlaylistAudible(false);
            expect(tick()==Status::Published);
            clip->setPlaylistAudible(true);
            expect(tick()==Status::Published);
            expect(tick()==Status::Idle);
            h.engine.setAutomationManager(nullptr);
            h.engine.setClipRegionPluginCore(nullptr);
            h.transport.stop();
            h.engine.setPlaylistCallbackAuditForTests(nullptr);
        }
        file.getParentDirectory().deleteRecursively();
    }
};
static PlaylistEngineEligibilityTests playlistEngineEligibilityTests;




} // namespace

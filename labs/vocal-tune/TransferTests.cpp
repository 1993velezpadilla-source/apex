// Headless regression runner. Link JUCE core, events and data structures
// with the same VocalTuneCore sources used by the VST3 (no editor required).
#include "VocalTuneCore/ApexTuneTransferState.h"
#include "VocalTuneCore/ApexTuneSourceScan.h"
#include "VocalTuneCore/ApexTuneRenderCore.h"
#include <cstdio>
#include <cstdlib>

#define CHECK(...) do { if (!(__VA_ARGS__)) { std::fprintf(stderr, "Failed on line %d: %s\n", __LINE__, #__VA_ARGS__); std::abort(); } } while (0)

using namespace apex::vocaltune;

static void audioChecks()
{
    using namespace transfer;
    CHECK(capacity(48000.) == 11520000 && capacity(192000.) == maxSamples);
    CHECK(!validRate(NAN) && !validPosition(maxPosition));
    float l[] = {1.f, .25f, -.5f, 0.f}, r[] = {0.f, .25f, .5f, -1.f};
    Capture take(48000.);
    take.audio.samples.resize(10);
    CHECK(take.append(l, r, 4, 0, false, 48000.) && take.count.load() == 0);
    CHECK(take.append(l, r, 4, -2, true, 48000.) && take.audio.start == -2);
    CHECK(take.audio.samples[0] == .5f && take.audio.samples[2] == 0.f);
    CHECK(!take.append(l, r, 4, -2, true, 48000.) && take.count.load() == 4); // loop
    CHECK(!take.append(l, r, 4, 2, false, 48000.) && take.count.load() == 4);
    CHECK(!take.append(l, r, 4, 2, true, 96000.) && take.count.load() == 4);
    CHECK(take.append(l, nullptr, 4, 2, true, 48000.));
    CHECK(!take.append(l, r, 4, 6, true, 48000.) && take.count.load() == 10);
    CHECK(take.audio.samples[4] == 1.f && take.audio.samples[9] == .25f);

    Playback playback;
    const Audio correction{48000., 11, {.25f, -.5f}};
    playback.process(&correction, l, r, 4, 10, 48000., false);
    CHECK(l[0] == 1.f && r[0] == 0.f && l[3] == 0.f && r[3] == -1.f);
    CHECK(l[1] == .5f && r[1] == .5f && l[2] == -1.f && r[2] == 0.f);
    float mono[4]{};
    playback.process(&correction, mono, nullptr, 4, 22, 96000., false);
    CHECK(mono[0] == .25f && mono[1] == -.125f && mono[2] == -.5f);
    playback.process(&correction, mono, nullptr, 4, maxPosition, 48000., false);
    CHECK(mono[0] == .25f);

    // A newly published correction ramps over 144 samples at 48 kHz,
    // including when the ramp spans several callbacks.
    const Audio wet{48000., 0, std::vector<float>(160, .5f)};
    float out[192]{};
    playback.process(nullptr, out, nullptr, 2, 0, 48000., false);
    playback.process(&wet, out + 2, nullptr, 48, 2, 48000., false);
    playback.process(&wet, out + 50, nullptr, 100, 50, 48000., false);
    CHECK(out[2] == 0.f && out[74] == .25f && out[146] == .5f);
    playback.process(nullptr, out + 150, nullptr, 42, 150, 48000., false);
    CHECK(out[150] == .5f && out[159] > 0.f && out[160] == 0.f && out[191] == 0.f);
    playback.process(&wet, out, nullptr, 1, 0, 48000., false);
    CHECK(out[0] == .5f); // Seek cancels the ramp.
    playback.process(nullptr, out + 1, nullptr, 1, 1, 48000., true);
    CHECK(out[1] == 0.f); // No bypass tail in an offline bounce.
}

static void slicedCaptureAndSave()
{
    using namespace transfer;
    SliceClock clock;
    Capture active(48000.);
    State previous = State::fromTake(std::make_shared<Audio>(Audio{48000., 8, std::vector<float>(3000, .1f)}));
    CHECK(previous.forSave(&active).source == previous.source);
    float samples[64];
    for (int block = 0; block < 4; ++block)
    {
        const auto time = 1000 + 512 * block;
        for (int offset = 0; offset < 512; offset += 64)
        {
            const SliceClock::Scope scope(&clock, offset);
            CHECK(clock.position(maxPosition) == maxPosition && clock.position(time) == time + offset);
            std::fill_n(samples, 64, (time + offset) * .0001f);
            CHECK(active.append(samples, nullptr, 64, clock.position(time), true, 48000.));
        }
        CHECK(clock.position(time) == time);
    }
    auto snapshot = previous.forSave(&active);
    CHECK(snapshot.source->start == 1000 && snapshot.source->samples.size() == 2048);
    CHECK(active.append(samples, nullptr, 64, 3048, true, 48000.));
    juce::MemoryBlock saved;
    snapshot.write(saved);
    State restored;
    CHECK(State::read(saved.getData(), static_cast<int>(saved.getSize()), restored));
    CHECK(restored.source->start == 1000 && restored.source->samples.size() == 2048);
    CHECK(restored.edit.useOriginalAudio && !restored.edit.followProjectScale);
    Playback playback;
    for (int offset = 0; offset < 512; offset += 64)
    {
        const SliceClock::Scope scope(&clock, offset);
        std::fill_n(samples, 64, 0.f);
        playback.process(restored.source.get(), samples, nullptr, 64, clock.position(1000), 48000., false);
        CHECK(std::abs(samples[0] - (1000 + offset) * .0001f) < 1.e-6f);
    }
    active.discarded = true;
    CHECK(previous.forSave(&active).source == previous.source);
}

int main()
{
    audioChecks();
    slicedCaptureAndSave();
    using namespace transfer;
    for (const int rate : {44100, 48000, 96000})
    {
        auto source = std::make_shared<Audio>();
        source->start = 12345678901LL;
        source->rate = rate;
        for (int i = 0; i < rate / 3 + 5; ++i)
            source->samples.push_back(static_cast<float>(.35 * std::sin(i * (220. * 6.283185307179586 / rate))));
        const auto& pcm = source->samples;
        const int n = static_cast<int>(pcm.size());
        std::atomic<bool> cancelled{true};
        ApexPitchDetectionCore::Params p;
        p.cancel = &cancelled;
        CHECK(ApexPitchDetectionCore::analyzeOffline(pcm.data(), n, rate, p).frames.empty());
        CHECK(!ApexTuneSourceScan::acquire({}, pcm, rate, {}, &cancelled));
        cancelled.store(false);
        const auto scan = ApexTuneSourceScan::acquire({}, pcm, rate, {}, &cancelled);
        CHECK(scan && !scan->originalNotes.empty());
        State s;
        s.source = source;
        s.edit.clipId = "Transfer";
        s.edit.analyzed = true;
        s.edit.followProjectScale = false;
        s.edit.notes = scan->originalNotes;
        for (auto& note : s.edit.notes) note.targetMidi = note.detectedMidi + 3.f;
        s.edit.notes.front().pitchAnchors[256] = .25f;
        const auto rendered = ApexTuneRenderCore::renderClipMono(pcm.data(), n, rate, scan->analysis,
                                                                s.edit.notes, scan->sibilants);
        CHECK(rendered.success && rendered.audio.size() == pcm.size());
        auto delta = std::make_shared<Audio>(*source);
        double change = 0.;
        for (size_t i = 0; i < pcm.size(); ++i)
        {
            delta->samples[i] = rendered.audio[i] - pcm[i];
            change += std::abs(delta->samples[i]);
        }
        CHECK(change > 1.);
        s.correction = delta;
        juce::MemoryBlock saved;
        s.write(saved);
        State loaded;
        CHECK(State::read(saved.getData(), static_cast<int>(saved.getSize()), loaded));
        CHECK(loaded.source->start == source->start && loaded.source->samples == pcm);
        CHECK(loaded.correction->samples == delta->samples && !loaded.edit.followProjectScale);
        CHECK(loaded.edit.notes.size() == s.edit.notes.size() && loaded.edit.notes.front().pitchAnchors.at(256) == .25f);
        CHECK(!State::read(saved.getData(), static_cast<int>(saved.getSize()) - 1, loaded));
        CHECK(loaded.correction->samples == delta->samples);
        for (const int block : {1, 64, 257, 2048})
        {
            Playback playback;
            auto output = pcm;
            for (int i = 0; i < n; i += block)
                playback.process(loaded.correction.get(), output.data() + i, nullptr,
                                 std::min(n - i, block), source->start + i, rate, true);
            for (size_t i = 0; i < output.size(); ++i)
                CHECK(std::abs(output[i] - rendered.audio[i]) < 1.e-6f);
        }
        State{}.write(saved);
        CHECK(saved.getSize() == 8 && State::read(saved.getData(), 8, loaded) && !loaded.source);
    }
    std::puts("PASS Transfer: sliced automation, immediate save, contiguous capture, stereo side, click ramp, timeline, cancellation, scan, render, state restore, 3 rates x 4 blocks");
}

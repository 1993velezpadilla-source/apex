#pragma once
#include "TrackFreezeEdits.h"
#include "../RoutingCore/RoutingSnapshot.h"
#include <cmath>
#include <memory>
#include <new>

namespace DAW {

// A session-only clip or insert-boundary snapshot. The original clips,
// parameter state and routing stay in the project. No files are read on RT.
struct TrackFreezeAudio
{
    struct Input
    {
        TrackID track;
        juce::String node;
        size_t bucket = 0;
        uint64_t revision = 0;
        float trim = 0.f, volume = 0.f, pan = 0.f;
        bool muted = false, inverted = false, automationMuted = false;
        int role = 0;
    };
    TrackID target;
    // Zero captures the whole rack including the dry/wet blend. Positive
    // boundaries are one-based and stop before the chain's dry/wet blend.
    int through = 0;
    // For a track without inserts, cache the isolated clips before input
    // summation, trim and metering. Buses still use the post-rack tap.
    bool clipsOnly = false;
    std::vector<uint64_t> insertRevisions;
    std::vector<Input> inputs;
    struct ClipStamp { size_t bucket; uint64_t revision; };
    std::vector<ClipStamp> clipStamps;
    mutable std::atomic<uint64_t> checkedClipGeneration { TrackFreezeEdits::clipFxGeneration() };
    void observeClip(const ClipID& id)
    {
        const auto bucket = TrackFreezeEdits::index(id);
        clipStamps.push_back({bucket, TrackFreezeEdits::clipFxRevision(bucket)});
    }
    std::shared_ptr<const RoutingSnapshot> graph;
    double rate = 0., tempo = 0.;
    uint64_t media = 0, automation = 0, lanes = 0;
    int64_t frames = 0, written = 0;
    mutable std::atomic<uint64_t> replayed { 0 };
    std::atomic<bool> valid { true };

    bool allocate(int64_t length, size_t budget)
    {
        if (length <= 0 || static_cast<uint64_t>(length) > budget / (sizeof(float) * 2))
            return false;
        samples.reset(new (std::nothrow) float[static_cast<size_t>(length) * 2]);
        if (!samples) return false;
        frames = length;
        return true;
    }
    size_t bytes() const noexcept { return static_cast<size_t>(frames) * 2 * sizeof(float); }
    bool complete() const noexcept { return frames > 0 && written == frames && valid.load(); }
    bool currentEdits() const noexcept
    {
        const auto generation = TrackFreezeEdits::clipFxGeneration();
        if (generation != checkedClipGeneration.load(std::memory_order_acquire))
        {
            for (const auto& clip : clipStamps)
                if (TrackFreezeEdits::clipFxRevision(clip.bucket) != clip.revision)
                    return false;
            checkedClipGeneration.store(generation, std::memory_order_release);
        }
        for (const auto& input : inputs)
        {
            if (through > 0 && input.track == target)
            {
                if (TrackFreezeEdits::inputRevision(input.bucket) != input.revision)
                    return false;
                for (size_t i=0; i<insertRevisions.size(); ++i)
                    if (TrackFreezeEdits::slotRevision(input.bucket, i) != insertRevisions[i])
                        return false;
            }
            else if (TrackFreezeEdits::revision(input.bucket) != input.revision)
                return false;
        }
        return true;
    }
    bool dependsOn(const TrackID& id) const noexcept
    {
        for (const auto& input : inputs) if (id == input.track) return true;
        return false;
    }
    // Offline only. Never publish a partially captured, missing or non-finite pass.
    void append(const juce::AudioBuffer<float>& buffer, int64_t position, int count) noexcept
    {
        if (!valid.load() || position != written || count <= 0 ||
            count > frames - written || buffer.getNumChannels() < 2 || buffer.getNumSamples() < count)
        {
            valid.store(false);
            return;
        }
        for (int ch=0; ch<2; ++ch)
        {
            const auto* from = buffer.getReadPointer(ch);
            for (int i=0; i<count; ++i)
                if (!std::isfinite(from[i])) { valid.store(false); return; }
            juce::FloatVectorOperations::copy(samples.get()+ch*frames+written, from, count);
        }
        written += count;
    }
    bool copyTo(juce::AudioBuffer<float>& out, int64_t position, int count, bool rolling) const noexcept
    {
        if (count <= 0 || count > out.getNumSamples() || out.getNumChannels() < 2 || position < 0)
            return false;
        const int available = rolling && position < frames
            ? static_cast<int>(std::min<int64_t>(frames - position, count)) : 0;
        for (int ch=0; ch<2; ++ch)
        {
            if (available) out.copyFrom(ch, 0, samples.get()+ch*frames+position, available);
            if (available < count) out.clear(ch, available, count-available);
        }
        if (available > 0) replayed.fetch_add(static_cast<uint64_t>(available), std::memory_order_relaxed);
        return true;
    }
private:
    std::unique_ptr<float[]> samples;
};

// Non-owning and valid for this block only. A render worker owns capture;
// a playback caller holds the bank pin until all slices of the suffix finish.
struct TrackFreezeInsertPass
{
    TrackFreezeAudio* capture = nullptr;
    const TrackFreezeAudio* replay = nullptr;
    int64_t start = 0;
    bool rolling = false;
};

// Only the message thread publishes/removes. Readers pin the entire bank
// with one counter around lookup + copy. Retired buffers are reclaimed on
// the control thread after the last reader leaves, never by the callback.
class TrackFreezeStore
{
public:
    static constexpr size_t capacity = 32;
    static constexpr size_t byteLimit = size_t(
       #if JUCE_ANDROID || JUCE_IOS
        160
       #else
        512
       #endif
    ) * 1024 * 1024;

    bool isFrozen(const TrackID& id) const noexcept
    {
        for (const auto& entry : owned)
            if (entry && entry->target == id && entry->valid.load() && entry->currentEdits())
                return true;
        return false;
    }
    int frozenThrough(const TrackID& id) const noexcept
    {
        for (const auto& entry : owned)
            if (entry && entry->target == id && entry->valid.load() && entry->currentEdits())
                return entry->through;
        return 0;
    }
    uint64_t replayedFrames(const TrackID& id) const noexcept
    {
        for (const auto& entry : owned)
            if (entry && entry->target == id) return entry->replayed.load(std::memory_order_relaxed);
        return 0;
    }
    void remove(const TrackID& id)
    {
        for (auto& entry : owned)
            if (entry && entry->target == id) entry->valid.store(false);
        collect();
    }
    void clear()
    {
        for (auto& entry : owned) if (entry) entry->valid.store(false);
        collect();
    }
    void collect()
    {
        if (!any.load() && retired.empty()) return;
        bool live = false, clipSources = false;
        for (size_t i=0; i<capacity; ++i)
        {
            auto& slot = owned[i];
            if (!slot) continue;
            if (slot->valid.load() && slot->currentEdits())
            {
                live = true;
                clipSources |= slot->clipsOnly;
                continue;
            }
            view[i].store(nullptr);
            retired.push_back(std::move(slot));
        }
        anyClips.store(clipSources);
        any.store(live);
        if (readers.load() == 0) retired.clear();
    }
    size_t remaining() const noexcept
    {
        size_t used = 0;
        for (const auto& slot : owned) if (slot) used += slot->bytes();
        for (const auto& slot : retired) used += slot->bytes();
        return used < byteLimit ? byteLimit - used : 0;
    }
    bool publish(std::unique_ptr<TrackFreezeAudio> asset)
    {
        if (!asset || !asset->complete() || !asset->currentEdits() ||
            asset->target.isEmpty() || isFrozen(asset->target)) return false;
        collect();
        if (asset->bytes() > remaining()) return false;
        for (size_t i=0; i<capacity; ++i)
            if (!owned[i])
            {
                owned[i] = std::move(asset);
                view[i].store(owned[i].get());
                if (owned[i]->clipsOnly) anyClips.store(true);
                any.store(true);
                return true;
            }
        return false;
    }
    template<class Matches, class Replay>
    bool replay(const TrackID& id, Matches&& matches, Replay&& emit, bool clipsOnly = false)
    {
        if (!(clipsOnly ? anyClips : any).load(std::memory_order_acquire)) return false;
        readers.fetch_add(1);
        struct Release { std::atomic<int>& n; ~Release() { n.fetch_sub(1); } } release { readers };
        bool hit = false;
        for (auto& cell : view)
        {
            auto* asset = cell.load();
            if (!asset || asset->clipsOnly != clipsOnly || asset->target != id || !asset->valid.load()) continue;
            if (!asset->currentEdits() || !matches(*asset))
                asset->valid.store(false);
            else
                hit = emit(*asset);
            break;
        }
        return hit;
    }
    TrackFreezeStore() { for (auto& cell : view) cell.store(nullptr); }
private:
    std::array<std::unique_ptr<TrackFreezeAudio>,capacity> owned {};
    std::vector<std::unique_ptr<TrackFreezeAudio>> retired;
    std::array<std::atomic<TrackFreezeAudio*>,capacity> view {};
    std::atomic<int> readers { 0 };
    std::atomic<bool> any { false }, anyClips { false };
};
}

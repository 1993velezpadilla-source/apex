#pragma once
#include <JuceHeader.h>
#include "../RoutingCore/RoutingSnapshot.h"
#include <unordered_map>
#include <cstddef>
#include <cstdint>

namespace DAW::SoundEngine {

// reserve() may shrink/rebuild a hash table even when capacity is adequate.
// Keep prepared buckets until actual growth is needed. This is not an
// allocation-free insertion guarantee: new map entries still allocate.
template <typename Map>
void reserveRoutingMapAtLeast(Map& map, std::size_t requested)
{
    const auto capacity = static_cast<long double>(map.bucket_count())
                        * static_cast<long double>(map.max_load_factor());
    if (static_cast<long double>(requested) > capacity)
        map.reserve(requested);
}

class ApexRoutingBufferCore final
{
public:
    ApexRoutingBufferCore() = default;
    // Prepared views refer to this bank's map entries, not another owner.
    ApexRoutingBufferCore(const ApexRoutingBufferCore&) = delete;
    ApexRoutingBufferCore& operator=(const ApexRoutingBufferCore&) = delete;

    // Counts allocation-capable operations, not allocator calls or bytes.
    // Access only from the owner thread or after its writer has drained.
    struct SyncActivity
    {
        std::uint64_t calls = 0;
        std::uint64_t reserveRequests = 0;
        std::uint64_t insertions = 0; // logical audio/sidechain buffers
        std::uint64_t mapInsertions = 0; // physical paired entries
        std::uint64_t resizeRequests = 0;
        std::uint64_t destinationReserveRequests = 0;
    };
    SyncActivity getSyncActivityForTests() const noexcept { return syncActivity_; }

	void prepare(int blockSize, int expectedNodeCount)
	{
		blockSize_ = juce::jmax(1, blockSize);
		// Pre-allocate to 4x expected node count to prevent rehash during topology changes.
		reserve(expectedNodeCount * 4);
        preparedDestinations_.clear();
        preparedDestinations_.reserve(static_cast<size_t>(juce::jmax(8, expectedNodeCount)));
	}

	void releaseResources()
	{
		preparedDestinations_.clear();
		buffers_.clear();
		blockSize_ = 512;
	}

	void syncFromSnapshot(const RoutingSnapshot& snapshot, int numSamples)
	{
		const int capacity = juce::jmax(juce::jmax(1, numSamples), blockSize_);
        ++syncActivity_.calls;
        // Count explicit reserve calls; insertion can still allocate or rehash.
        const size_t nodeCount = (size_t) snapshot.nodes.size() + 4;
        const auto reserveTracked = [&](auto& map)
        {
            const auto buckets = map.bucket_count();
            const auto capacity = static_cast<long double>(buckets)
                                * static_cast<long double>(map.max_load_factor());
            if (static_cast<long double>(nodeCount * 2) > capacity)
                ++syncActivity_.reserveRequests;
            reserveRoutingMapAtLeast(map, nodeCount * 2);
        };
        reserveTracked(buffers_);
        // Sync already owns this bank. Rebuild slots here, never in dispatch.
        preparedDestinations_.clear();
        if (preparedDestinations_.capacity() < snapshot.nodes.size())
            ++syncActivity_.destinationReserveRequests;
        preparedDestinations_.resize(snapshot.nodes.size());

        for (size_t slot = 0; slot < snapshot.nodes.size(); ++slot)
        {
            const auto& node = snapshot.nodes[slot];
			if (node.id.isEmpty())
				continue;

            auto result = buffers_.try_emplace(node.id);
            if (result.second)
            {
                ++syncActivity_.mapInsertions;
                syncActivity_.insertions += 2;
            }
            const auto syncBuffer = [&](auto& buffer)
            {
                if (buffer.getNumChannels() < 2 || buffer.getNumSamples() < capacity)
                    ++syncActivity_.resizeRequests;
                ensureStereoCapacity(buffer, capacity);
            };
            syncBuffer(result.first->second.audio);
            syncBuffer(result.first->second.sidechain);
            preparedDestinations_[slot] = {&result.first->first,
                {&result.first->second.audio, &result.first->second.sidechain}};
		}
	}

    struct PreparedCapacity
    {
        bool validRequest = false;
        std::size_t missing = 0;
        std::size_t undersized = 0;
        bool ready() const noexcept { return validRequest && missing == 0 && undersized == 0; }
    };

    // Read-only readiness probe. Caller must own the buffer bank or have
    // drained its writer; this is not a concurrent publication mechanism.
    // Match syncFromSnapshot's full prepared capacity, not just a short slice.
    PreparedCapacity inspectPreparedCapacity(const RoutingSnapshot& snapshot, int numSamples) const noexcept
    {
        PreparedCapacity result;
        if (numSamples <= 0 || snapshot.nodes.empty()) return result;
        result.validRequest = true;
        const int capacity = juce::jmax(numSamples, blockSize_);
        for (const auto& node : snapshot.nodes)
        {
            if (node.id.isEmpty()) { result.validRequest = false; continue; }
            const auto it = buffers_.find(node.id);
            if (it == buffers_.end()) { result.missing += 2; continue; }
            const auto inspect = [&](const auto& buffer)
            {
                if (buffer.getNumChannels() < 2 || buffer.getNumSamples() < capacity)
                    ++result.undersized;
            };
            inspect(it->second.audio);
            inspect(it->second.sidechain);
        }
        return result;
    }

	void clearSnapshotAudio(const RoutingSnapshot& snapshot, int numSamples) noexcept
	{
		for (const auto& nodeId : snapshot.processingOrder)
		{
            const auto it = buffers_.find(nodeId);
            if (it == buffers_.end()) continue;
            it->second.audio.clear(0, numSamples);
            it->second.sidechain.clear(0, numSamples);
		}
	}

	void clearAllAudio() noexcept
	{
        for (auto& entry : buffers_)
        {
            entry.second.audio.clear();
            entry.second.sidechain.clear();
        }
	}

    // Borrowed owner-thread view. No allocation, no additional ownership,
    // and no cache across callbacks. The buffer objects remain distinct.
    // Valid while the bank is retained; releaseResources invalidates views.
    struct BufferView
    {
        juce::AudioBuffer<float>* audio = nullptr;
        juce::AudioBuffer<float>* sidechain = nullptr;
    };

    BufferView findBufferPair(const juce::String& nodeId) noexcept
    {
        const auto it = buffers_.find(nodeId);
        if (it == buffers_.end()) return {};
        return {&it->second.audio, &it->second.sidechain};
    }

    // Exact ID validation also handles a different graph with the same
    // version, reordered slots, unindexed fixtures and removed destinations
    // whose buffers remain retained. The legacy lookup is authoritative
    // whenever the prepared slot cannot prove identity.
    BufferView findDestinationBuffers(const RoutingSnapshot::EdgeSnapshot& edge) noexcept
    {
        const auto slot = edge.preparedDestinationIndex;
        if (slot < preparedDestinations_.size())
        {
            const auto& prepared = preparedDestinations_[slot];
            if (prepared.id != nullptr && *prepared.id == edge.destNodeId)
                return prepared.view;
        }
        return findBufferPair(edge.destNodeId);
    }

	juce::AudioBuffer<float>* findNodeBuffer(const juce::String& nodeId) noexcept
	{
        const auto it = buffers_.find(nodeId);
        return it != buffers_.end() ? &it->second.audio : nullptr;
	}

	juce::AudioBuffer<float>* findSidechainBuffer(const juce::String& nodeId) noexcept
	{
        const auto it = buffers_.find(nodeId);
        return it != buffers_.end() ? &it->second.sidechain : nullptr;
	}

private:
	struct JuceStringHash
	{
		size_t operator()(const juce::String& value) const noexcept { return (size_t) value.hashCode64(); }
	};

	static void ensureStereoCapacity(juce::AudioBuffer<float>& buffer, int capacity)
	{
		if (buffer.getNumChannels() < 2 || buffer.getNumSamples() < capacity)
			buffer.setSize(2, capacity, false, false, true);
	}

	void reserve(int expectedNodeCount)
	{
		const auto capacity = (size_t) juce::jmax(8, expectedNodeCount);
        reserveRoutingMapAtLeast(buffers_, capacity);
	}

    SyncActivity syncActivity_;
	int blockSize_ = 512;
    // One stable map entry per node; audio and detector storage are still
    // independent. Rehash preserves references to entries. Entries remain
    // retained until releaseResources under the existing drained-owner gate.
    struct BufferPair
    {
        juce::AudioBuffer<float> audio;
        juce::AudioBuffer<float> sidechain;
    };
    std::unordered_map<juce::String, BufferPair, JuceStringHash> buffers_;
    struct PreparedDestination
    {
        const juce::String* id = nullptr;
        BufferView view;
    };
    // Map references survive rehash; clear before destroying the map entries.
    std::vector<PreparedDestination> preparedDestinations_;
};

} // namespace DAW::SoundEngine

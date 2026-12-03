#pragma once
#include <JuceHeader.h>
#include "../RoutingCore/RoutingSnapshot.h"
#include <unordered_map>
#include <cstddef>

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
	void prepare(int blockSize, int expectedNodeCount)
	{
		blockSize_ = juce::jmax(1, blockSize);
		// Pre-allocate to 4x expected node count to prevent rehash during topology changes.
		reserve(expectedNodeCount * 4);
	}

	void releaseResources()
	{
		nodeBuffers_.clear();
		sidechainBuffers_.clear();
		blockSize_ = 512;
	}

	void syncFromSnapshot(const RoutingSnapshot& snapshot, int numSamples)
	{
		const int capacity = juce::jmax(juce::jmax(1, numSamples), blockSize_);
		// Reserve extra capacity to prevent rehash. Should not allocate after initial prepare().
		const size_t nodeCount = (size_t) snapshot.nodes.size() + 4;
		reserveRoutingMapAtLeast(nodeBuffers_, nodeCount * 2);
		reserveRoutingMapAtLeast(sidechainBuffers_, nodeCount * 2);

		for (const auto& node : snapshot.nodes)
		{
			if (node.id.isEmpty())
				continue;

			auto& nodeBuffer = nodeBuffers_[node.id];
			ensureStereoCapacity(nodeBuffer, capacity);

			auto& sidechainBuffer = sidechainBuffers_[node.id];
			ensureStereoCapacity(sidechainBuffer, capacity);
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
            const auto inspect = [&](const auto& buffers)
            {
                const auto it = buffers.find(node.id);
                if (it == buffers.end()) ++result.missing;
                else if (it->second.getNumChannels() < 2 || it->second.getNumSamples() < capacity)
                    ++result.undersized;
            };
            inspect(nodeBuffers_);
            inspect(sidechainBuffers_);
        }
        return result;
    }

	void clearSnapshotAudio(const RoutingSnapshot& snapshot, int numSamples) noexcept
	{
		for (const auto& nodeId : snapshot.processingOrder)
		{
			if (auto* buffer = findNodeBuffer(nodeId))
				buffer->clear(0, numSamples);

			if (auto* buffer = findSidechainBuffer(nodeId))
				buffer->clear(0, numSamples);
		}
	}

	void clearAllAudio() noexcept
	{
		for (auto& entry : nodeBuffers_)
			entry.second.clear();

		for (auto& entry : sidechainBuffers_)
			entry.second.clear();
	}

	juce::AudioBuffer<float>* findNodeBuffer(const juce::String& nodeId) noexcept
	{
		auto it = nodeBuffers_.find(nodeId);
		return it != nodeBuffers_.end() ? &it->second : nullptr;
	}

	juce::AudioBuffer<float>* findSidechainBuffer(const juce::String& nodeId) noexcept
	{
		auto it = sidechainBuffers_.find(nodeId);
		return it != sidechainBuffers_.end() ? &it->second : nullptr;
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
		reserveRoutingMapAtLeast(nodeBuffers_, capacity);
		reserveRoutingMapAtLeast(sidechainBuffers_, capacity);
	}

	int blockSize_ = 512;
	std::unordered_map<juce::String, juce::AudioBuffer<float>, JuceStringHash> nodeBuffers_;
	std::unordered_map<juce::String, juce::AudioBuffer<float>, JuceStringHash> sidechainBuffers_;
};

} // namespace DAW::SoundEngine

#pragma once
#include <JuceHeader.h>
#include "../UtilityCore/Types.h"
#include "../PluginHostCore/PluginChainCore.h"
#include <map>
#include <memory>
#include <cstdint>
#include <limits>

namespace DAW::SoundEngine {

struct PluginPdcLatencyPair
{
	int sourceLatencySamples = 0;
	int destinationLatencySamples = 0;
	int delaySamples = 0;
};

class ApexPluginPdcContractCore final
{
public:
	using PluginChainMap = std::map<TrackID, std::unique_ptr<PluginChainCore>>;

	static int getTrackLatencySamples(const PluginChainMap* chains, const TrackID& trackId) noexcept
	{
		if (chains == nullptr || trackId.isEmpty())
			return 0;

		auto it = chains->find(trackId);
		if (it == chains->end() || it->second == nullptr)
			return 0;

		return juce::jmax(0, it->second->totalLatencySamples());
	}

	static int computeSidechainDelaySamples(int sourceLatencySamples, int destinationLatencySamples) noexcept
	{
		return juce::jmax(0, sourceLatencySamples - destinationLatencySamples);
	}

	static int computeDelayLineCapacity(int delaySamples, int numSamples) noexcept
	{
		const int safeSamples = juce::jmax(1, numSamples);
		return juce::jmax(safeSamples * 4, juce::jmax(0, delaySamples) + safeSamples * 2);
	}

    // Diagnostic counterpart to computeDelayLineCapacity. Avoid signed
    // overflow and reject sizes the existing ring index arithmetic cannot
    // represent (read() adds capacity * 4 to an offset plus sample index).
    static bool tryPreparedDelayLineCapacity(int delaySamples, int numSamples,
                                             int& capacity) noexcept
    {
        capacity = 0;
        if (delaySamples < 0 || numSamples <= 0) return false;
        const auto frames = static_cast<std::int64_t>(numSamples);
        const auto required = juce::jmax(frames * 4,
                                         static_cast<std::int64_t>(delaySamples) + frames * 2);
        // Conservative bound for write position + sample index + 4 * capacity.
        if (required > (std::numeric_limits<int>::max)() / 6) return false;
        capacity = static_cast<int>(required);
        return true;
    }

    enum class PreparedLineStatus { InvalidRequest, Missing, Undersized, DelayMismatch, Ready };

    static PreparedLineStatus inspectPreparedLine(int delaySamples, int numSamples,
                                                   bool exists, int actualCapacity,
                                                   int actualDelay) noexcept
    {
        int required = 0;
        if (!tryPreparedDelayLineCapacity(delaySamples, numSamples, required))
            return PreparedLineStatus::InvalidRequest;
        if (!exists) return PreparedLineStatus::Missing;
        if (actualCapacity < required || actualCapacity > (std::numeric_limits<int>::max)() / 6)
            return PreparedLineStatus::Undersized;
        if (actualDelay != delaySamples) return PreparedLineStatus::DelayMismatch;
        return PreparedLineStatus::Ready;
    }

	static PluginPdcLatencyPair makeSidechainLatencyPair(const PluginChainMap* chains,
														 const TrackID& sourceTrackId,
														 const TrackID& destinationTrackId) noexcept
	{
		PluginPdcLatencyPair pair;
		pair.sourceLatencySamples = getTrackLatencySamples(chains, sourceTrackId);
		pair.destinationLatencySamples = getTrackLatencySamples(chains, destinationTrackId);
		pair.delaySamples = computeSidechainDelaySamples(pair.sourceLatencySamples, pair.destinationLatencySamples);
		return pair;
	}
};

} // namespace DAW::SoundEngine

#pragma once

#include <JuceHeader.h>
#include <cmath>

namespace DAW::DeviceCapability {

/**
    Pure device-capability selection logic (2026-07-25 sample-rate /
    32-sample-buffer expansion).

    The device/driver is the authority for selectable sample rates and
    buffer sizes (Brain §3: the result of negotiation is authoritative).
    These functions contain NO device types (juce_audio_devices is not
    required) so they are unit-testable in the console test project;
    DevicePanelModelCore / DeviceSessionCore forward to them.
*/

/** Professional rates APEX may offer, ascending. */
inline juce::Array<double> professionalSampleRates()
{
    return { 32000.0, 44100.0, 48000.0, 88200.0, 96000.0, 176400.0, 192000.0 };
}

inline constexpr int minimumBufferSize = 32;

/** Buffer sizes APEX may offer, ascending (32 is ultra-low-latency). */
inline juce::Array<int> supportedBufferSizeLadder()
{
    return { minimumBufferSize, 64, 128, 256, 512, 1024, 2048 };
}

/** Keep timing when switching routes. With no reported choices leave the
    pending value for normal validation. A tie keeps the first listed choice. */
template <typename Number>
inline Number timingForRouteChange(Number pending, const juce::Array<Number>& choices)
{
    if (choices.isEmpty())
        return pending;

    auto nearest = choices.getFirst();
    for (const auto value : choices)
        if (std::abs(static_cast<double>(value) - pending)
              < std::abs(static_cast<double>(nearest) - pending))
            nearest = value;
    return nearest;
}

/** Resolve an ASIO open or recovery on the message thread. Respect the
    driver's actual sizes (including nonstandard values). Return zero only
    when an explicit capability list offers no usable size. */
inline int chooseAsioBufferSize(const juce::Array<int>& available, int driverDefault,
                                int requested) noexcept
{
    constexpr int safeDefault = 512;
    if (available.isEmpty())
    {
        if (requested >= minimumBufferSize) return requested;
        if (requested > 0 && driverDefault >= minimumBufferSize) return driverDefault;
        return driverDefault > safeDefault ? driverDefault : safeDefault;
    }

    const int fallback = driverDefault > safeDefault ? driverDefault : safeDefault;
    const int target = requested > 0 ? requested : fallback;
    int best = 0;
    for (const int n : available)
        if (n >= minimumBufferSize && (best == 0 || std::abs(n - target) < std::abs(best - target)))
            best = n;
    return best;
}

/** deviceRates ∩ professional set, ascending by professional-set order, deduped.
    Match tolerance is 0.01 Hz: JUCE enumerations carry the exact probed
    values; a device reporting 48000.5 is NOT offering 48000. */
inline juce::Array<double> intersectProfessionalRates(const juce::Array<double>& deviceRates)
{
    juce::Array<double> out;
    for (const double professional : professionalSampleRates())
        for (const double deviceRate : deviceRates)
            if (std::abs (deviceRate - professional) < 0.01 && ! out.contains (professional))
                out.add (professional);
    return out;
}

/** deviceSizes ∩ supported ladder, ascending by ladder order, deduped. */
inline juce::Array<int> filterSupportedBufferSizes(const juce::Array<int>& deviceSizes)
{
    juce::Array<int> out;
    for (const int ladder : supportedBufferSizeLadder())
        if (deviceSizes.contains (ladder) && ! out.contains (ladder))
            out.add (ladder);
    return out;
}

/** Android Oboe advertises burst-aligned buffers and route-specific rates.
    Keep the reported values within the live range, including non-powers
    of two. Do not manufacture capabilities or modify the desktop policy. */
inline juce::Array<double> androidReportedSampleRates(const juce::Array<double>& deviceRates)
{
    juce::Array<double> out;
    for (const auto rate : deviceRates)
        if (std::isfinite (rate) && rate > 0.0 && std::floor (rate) == rate)
            out.addIfNotAlreadyThere (rate);
    out.sort();
    return out;
}

inline juce::Array<int> androidReportedBufferSizes(const juce::Array<int>& deviceSizes)
{
    juce::Array<int> out;
    for (const auto size : deviceSizes)
        if (size >= minimumBufferSize)
            out.addIfNotAlreadyThere (size);
    out.sort();
    return out;
}

/** 32 samples is EXPERIMENTAL_ULTRA_LOW_LATENCY until Apollo Solo hardware
    validation passes. It must only ever be offered when the driver reports it. */
inline bool isExperimentalUltraLowLatency(int bufferSize) noexcept
{
    return bufferSize == 32;
}

inline juce::String formatBufferSizeLabel(int bufferSize)
{
    return isExperimentalUltraLowLatency (bufferSize)
        ? juce::String (bufferSize) + " (experimental)"
        : juce::String (bufferSize);
}

/** The requested input-channel count is an upper bound for the device mask,
    not a promise that the hardware exposes that many channels. Once a device
    has granted any input channels, do not restart it just because the actual
    count is below that upper bound. */
inline bool shouldRepairMissingInputChannels(bool inputDeviceSelected,
                                             int requestedChannelCapacity,
                                             int activeChannelCount) noexcept
{
    return inputDeviceSelected
        && requestedChannelCapacity > 0
        && activeChannelCount <= 0;
}

struct CapabilityCheckResult
{
    bool ok = true;
    const char* reason = "";
};

/** Empty lists disable membership checks. The application minimum
    still applies to explicit requests, including custom combo text. */
inline CapabilityCheckResult checkAgainstSupportedConfig(double sampleRate, int bufferSize,
                                                         const juce::Array<double>& rates,
                                                         const juce::Array<int>& sizes)
{
    if (bufferSize < minimumBufferSize)
        return { false, "Select a buffer size of at least 32 samples." };

    if (! rates.isEmpty())
    {
        bool found = false;
        for (const double supported : rates)
            if (std::abs (supported - sampleRate) < 0.01)
                found = true;
        if (! found)
            return { false, "Selected sample rate is not supported by this device." };
    }

    if (! sizes.isEmpty() && ! sizes.contains (bufferSize))
        return { false, "Selected buffer size is not supported by this device." };

    return { true, "" };
}

} // namespace DAW::DeviceCapability

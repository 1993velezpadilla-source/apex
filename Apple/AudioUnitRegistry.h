#pragma once

#include <juce_core/juce_core.h>
#include <AudioToolbox/AudioToolbox.h>
#include <functional>
#include <memory>
#include <vector>

namespace DAW::ios
{
// A snapshot must outlive the autorelease pool and the registry it came from.
// Do not require another Component Manager lookup to read the same metadata.
struct AudioUnitRegistration
{
    AudioComponentDescription description {};
    juce::String name, vendor, version;
};
std::vector<AudioUnitRegistration> registeredAudioUnits();

// Release this handle on the message thread to cancel pending callbacks.
class AudioUnitRegistrationWatch;
std::shared_ptr<AudioUnitRegistrationWatch> observeAudioUnitRegistrations(std::function<void()>);
}

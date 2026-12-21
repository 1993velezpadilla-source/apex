#pragma once
#include <functional>

namespace juce { class AudioDeviceManager; }

namespace DAW::ios
{
// Message thread only. JUCE 8.0.12 RuntimePermissions is a stub on iOS.
bool microphoneGranted();
int activeInputChannels(const juce::AudioDeviceManager& manager);
void resolveMicrophoneAccess(std::function<void(bool)> completion);
}

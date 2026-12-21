#pragma once
#include <functional>

namespace DAW::ios
{
// Message thread only. JUCE 8.0.12 RuntimePermissions is a stub on iOS.
bool microphoneGranted();
void resolveMicrophoneAccess(std::function<void(bool)> completion);
}

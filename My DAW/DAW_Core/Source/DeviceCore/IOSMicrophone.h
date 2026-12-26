#pragma once
#include <functional>
#include <string>
#include <vector>

namespace juce { class AudioDeviceManager; }

namespace DAW::ios
{
// Message thread only. JUCE 8.0.12 RuntimePermissions is a stub on iOS.
struct InputRoute
{
    std::string port, source, name;
};
struct AudioRoute
{
    std::string output;
    std::vector<InputRoute> inputs;
    int current = -1;
};
AudioRoute audioRoute();
std::string selectInput(const InputRoute&);
std::string restoreSystemOutput();
void watchHeadphoneRemoval(std::function<void()>);
bool microphoneGranted();
int activeInputChannels(const juce::AudioDeviceManager& manager);
void resolveMicrophoneAccess(std::function<void(bool)> completion);
}

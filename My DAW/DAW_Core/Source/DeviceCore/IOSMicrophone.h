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
enum class OutputPath { unavailable, builtIn, external };

// iOS can report an empty route during an unplug, or omit the old route.
// Cut monitoring on the first loss, before the speaker fallback completes.
constexpr bool shouldStopMonitoring(OutputPath previous, OutputPath current, bool deviceRemoved) noexcept
{
    return current != OutputPath::external
        && (previous == OutputPath::external || deviceRemoved);
}

AudioRoute audioRoute();
std::string selectInput(const InputRoute&);
std::string restoreSystemOutput();
void watchHeadphoneRemoval(std::function<void()>);
bool microphoneGranted();
int activeInputChannels(const juce::AudioDeviceManager& manager);
void resolveMicrophoneAccess(std::function<void(bool)> completion);
}

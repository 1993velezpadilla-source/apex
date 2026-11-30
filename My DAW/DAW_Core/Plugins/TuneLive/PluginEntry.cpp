#include "../../Source/TuneLiveCore/ApexTuneLiveProcessor.h"

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new APEX::TuneLive::Processor(APEX::TuneLive::Processor::Engine::Studio);
}

#include "../../Source/TuneLiveCore/ApexTuneLiveProcessor.h"

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
   #if defined(APEX_TUNE_TRACKING_VST)
    // Same causal whole-voiced replacement renderer as the existing Windows
    // native Tracking insert. No Android spectral fallback in this module.
    return new APEX::TuneLive::Processor(APEX::TuneLive::Processor::Engine::Tracking, false);
   #else
    return new APEX::TuneLive::Processor(APEX::TuneLive::Processor::Engine::Studio);
   #endif
}

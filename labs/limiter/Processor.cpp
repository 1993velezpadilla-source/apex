#include <JuceHeader.h>
#include "ApexLimiterProcessor.h"
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new APEX::Limiter::Processor();
}

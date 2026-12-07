#include "../../Source/ParametricEQCore/ParametricEQProcessor.h"

// Benchmark-only VST3 entry point: instantiate the unmodified production DSP.
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new APEX::ParametricEQ::Processor();
}

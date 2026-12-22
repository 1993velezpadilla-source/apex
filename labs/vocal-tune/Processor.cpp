#include "VocalTuneCore/ApexTuneProcessor.h"

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return apex::vocaltune::ApexTuneProcessor::create().release();
}

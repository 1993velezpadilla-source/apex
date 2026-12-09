#include <JuceHeader.h>
#include "ApexBubblegumDelayProcessor.h"
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter(){return new APEX::Delay::Processor();}

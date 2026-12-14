#pragma once
#include <juce_audio_formats/juce_audio_formats.h>

namespace DAW::AudioImport
{
// Register once, on a control thread. Readers are opened by the import/media
// worker, never by the realtime callback. Basic JUCE formats remain first.
void registerFormats(juce::AudioFormatManager&);
juce::String wildcard();
juce::String lastError();
}

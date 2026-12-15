#pragma once
#include <JuceHeader.h>

namespace DAW {
// Project documents and the arranger use these same 24 values.
inline juce::String projectKeyName(int index) {
    static constexpr const char* roots[]{"C","C#","D","D#","E","F","F#","G","G#","A","A#","B"};
    if (index < 0 || index >= 24) return {};
    return juce::String(roots[index % 12]) + (index < 12 ? " Maj" : " Min");
}
}

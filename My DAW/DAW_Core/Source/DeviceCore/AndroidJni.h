#pragma once
#include <JuceHeader.h>

// JUCE 8's native JNI declarations have no separate include guard. Multiple
// panels can be included in one translation unit, including the benchmark app.
#if JUCE_ANDROID && !JUCE_CORE_INCLUDE_JNI_HELPERS
 #include <jni.h>
 #include <juce_core/native/juce_JNIHelpers_android.h>
#endif

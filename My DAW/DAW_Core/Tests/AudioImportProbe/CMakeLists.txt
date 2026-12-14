cmake_minimum_required(VERSION 3.22)
project(ApexAudioImportProbe LANGUAGES C CXX)
if(NOT IS_DIRECTORY "${JUCE_ROOT}/modules")
    message(FATAL_ERROR "Pass the pinned JUCE 8.0.12 directory as JUCE_ROOT")
endif()
if(NOT ANDROID)
    add_subdirectory("${JUCE_ROOT}" "${CMAKE_BINARY_DIR}/juce" EXCLUDE_FROM_ALL)
endif()
add_executable(ApexAudioImportProbe ../AudioImportFormatProbe.cpp
    ../../Source/AudioEngineCore/AudioImportFormatsCore.cpp)
target_compile_features(ApexAudioImportProbe PRIVATE cxx_std_17)
target_compile_definitions(ApexAudioImportProbe PRIVATE
    JUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1 JUCE_STANDALONE_APPLICATION=1 JUCE_USE_CURL=0)
if(ANDROID)
    # Build the actual readers as a command-line NDK probe. Local filesystem
    # streams and NDK MediaCodec do not require a GUI or an Activity.
    target_include_directories(ApexAudioImportProbe PRIVATE "${JUCE_ROOT}/modules"
        "${CMAKE_ANDROID_NDK}/sources/android/cpufeatures")
    target_compile_definitions(ApexAudioImportProbe PRIVATE
        JUCE_ANDROID=1 JUCE_ANDROID_API_VERSION=26 JUCE_USE_MP3AUDIOFORMAT=1)
    target_sources(ApexAudioImportProbe PRIVATE
        "${JUCE_ROOT}/modules/juce_core/juce_core.cpp"
        "${JUCE_ROOT}/modules/juce_core/juce_core_CompilationTime.cpp"
        "${JUCE_ROOT}/modules/juce_audio_basics/juce_audio_basics.cpp"
        "${JUCE_ROOT}/modules/juce_audio_formats/juce_audio_formats.cpp"
        "${CMAKE_ANDROID_NDK}/sources/android/cpufeatures/cpu-features.c")
    target_link_libraries(ApexAudioImportProbe PRIVATE android log mediandk z dl)
else()
    target_link_libraries(ApexAudioImportProbe PRIVATE juce::juce_audio_formats)
endif()

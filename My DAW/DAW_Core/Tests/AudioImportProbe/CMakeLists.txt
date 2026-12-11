cmake_minimum_required(VERSION 3.22)
project(ApexAudioImportProbe LANGUAGES C CXX)
if(NOT IS_DIRECTORY "${JUCE_ROOT}/modules")
    message(FATAL_ERROR "Pass the pinned JUCE 8.0.12 directory as JUCE_ROOT")
endif()
add_subdirectory("${JUCE_ROOT}" "${CMAKE_BINARY_DIR}/juce" EXCLUDE_FROM_ALL)
add_executable(ApexAudioImportProbe ../AudioImportFormatProbe.cpp
    ../../Source/AudioEngineCore/AudioImportFormatsCore.cpp)
target_compile_features(ApexAudioImportProbe PRIVATE cxx_std_17)
target_compile_definitions(ApexAudioImportProbe PRIVATE
    JUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1 JUCE_STANDALONE_APPLICATION=1 JUCE_USE_CURL=0)
target_link_libraries(ApexAudioImportProbe PRIVATE juce::juce_audio_formats)

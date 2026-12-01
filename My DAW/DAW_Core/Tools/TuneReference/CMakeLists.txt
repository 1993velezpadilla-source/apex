cmake_minimum_required(VERSION 3.22)
project(ApexTuneReference VERSION 0.1.0 LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT EXISTS "${JUCE_SOURCE_DIR}/modules/juce_audio_processors_headless/juce_audio_processors_headless.h")
    message(FATAL_ERROR "Set JUCE_SOURCE_DIR to the pinned JUCE 8.0.12 source")
endif()
# Module-only build: no GUI helpers, device driver or vendor binary required.
include("${JUCE_SOURCE_DIR}/extras/Build/CMake/JUCEModuleSupport.cmake")
juce_add_modules(INSTALL_PATH . ALIAS_NAMESPACE juce
    "${JUCE_SOURCE_DIR}/modules/juce_core"
    "${JUCE_SOURCE_DIR}/modules/juce_events"
    "${JUCE_SOURCE_DIR}/modules/juce_audio_basics"
    "${JUCE_SOURCE_DIR}/modules/juce_audio_formats"
    "${JUCE_SOURCE_DIR}/modules/juce_audio_processors_headless"
    "${JUCE_SOURCE_DIR}/modules/juce_cryptography")
add_executable(ApexTuneReference main.cpp)
target_compile_definitions(ApexTuneReference PRIVATE
    JUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1 JUCE_STANDALONE_APPLICATION=1
    JUCE_USE_CURL=0 JUCE_WEB_BROWSER=0 JUCE_PLUGINHOST_VST3=1
    JUCE_PLUGINHOST_VST=0 JUCE_USE_FLAC=0 JUCE_USE_OGGVORBIS=0)
target_link_libraries(ApexTuneReference PRIVATE juce::juce_audio_processors_headless
    juce::juce_audio_formats juce::juce_cryptography)
if(MSVC)
    set_property(TARGET ApexTuneReference PROPERTY
        MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    target_compile_options(ApexTuneReference PRIVATE /bigobj /utf-8 /W4)
else()
    target_compile_options(ApexTuneReference PRIVATE -Wall -Wextra -Wpedantic)
endif()

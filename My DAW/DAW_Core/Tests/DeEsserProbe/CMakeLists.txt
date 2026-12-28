cmake_minimum_required(VERSION 3.22)
project(ApexDeEsserProbe VERSION 1.0.0 LANGUAGES C CXX)
option(APEX_LITE "Exercise the APEX Lite De-Esser audio path" OFF)
if(NOT IS_DIRECTORY "${JUCE_ROOT}/modules")
    message(FATAL_ERROR "Pass JUCE 8.0.12 as JUCE_ROOT")
endif()
add_subdirectory("${JUCE_ROOT}" "${CMAKE_BINARY_DIR}/juce" EXCLUDE_FROM_ALL)
juce_add_console_app(ApexDeEsserProbe PRODUCT_NAME "APEX De-Esser regression")
target_sources(ApexDeEsserProbe PRIVATE DeEsserProbe.cpp)
target_compile_features(ApexDeEsserProbe PRIVATE cxx_std_17)
target_include_directories(ApexDeEsserProbe PRIVATE ../../JuceLibraryCode)
target_compile_definitions(ApexDeEsserProbe PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0
    JUCE_PLUGINHOST_VST3=0 JUCE_DONT_DECLARE_PROJECTINFO=1
    $<$<BOOL:${APEX_LITE}>:APEX_LITE=1>)
target_link_libraries(ApexDeEsserProbe PRIVATE juce::juce_audio_processors
    juce::juce_audio_utils juce::juce_recommended_config_flags)
if(APEX_LITE)
    target_compile_definitions(ApexDeEsserProbe PRIVATE APEX_ENABLE_TEST_HOOKS=1)
    target_sources(ApexDeEsserProbe PRIVATE
        ../../../../Android/Tests/LiteDeEsserBusTests.cpp
        ../../Source/PluginHostCore/PluginInstanceCore.cpp
        ../../Source/PluginHostCore/PluginEditorWindowWin32Patch.cpp
        ../../Source/PluginSafetyCore/PluginSehGuardCore.cpp)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        target_compile_options(ApexDeEsserProbe PRIVATE -ffunction-sections -fdata-sections)
        target_link_options(ApexDeEsserProbe PRIVATE -Wl,--gc-sections)
    endif()
endif()

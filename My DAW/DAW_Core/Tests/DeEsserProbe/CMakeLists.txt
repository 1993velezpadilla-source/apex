cmake_minimum_required(VERSION 3.22)
project(ApexDeEsserProbe VERSION 1.0.0 LANGUAGES C CXX)
if(NOT IS_DIRECTORY "${JUCE_ROOT}/modules")
    message(FATAL_ERROR "Pass JUCE 8.0.12 as JUCE_ROOT")
endif()
add_subdirectory("${JUCE_ROOT}" "${CMAKE_BINARY_DIR}/juce" EXCLUDE_FROM_ALL)
juce_add_console_app(ApexDeEsserProbe PRODUCT_NAME "APEX De-Esser regression")
target_sources(ApexDeEsserProbe PRIVATE DeEsserProbe.cpp)
target_compile_features(ApexDeEsserProbe PRIVATE cxx_std_17)
target_include_directories(ApexDeEsserProbe PRIVATE ../../JuceLibraryCode)
target_compile_definitions(ApexDeEsserProbe PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0
    JUCE_PLUGINHOST_VST3=0 JUCE_DONT_DECLARE_PROJECTINFO=1)
target_link_libraries(ApexDeEsserProbe PRIVATE juce::juce_audio_processors
    juce::juce_audio_utils juce::juce_recommended_config_flags)

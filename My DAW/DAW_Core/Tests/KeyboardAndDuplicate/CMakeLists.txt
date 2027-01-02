cmake_minimum_required(VERSION 3.22)
project(ApexKeyboardAndDuplicate VERSION 1.0.0 LANGUAGES C CXX)
add_subdirectory("${JUCE_ROOT}" juce EXCLUDE_FROM_ALL)
juce_add_console_app(ApexKeyboardAndDuplicate PRODUCT_NAME "APEX keyboard and track duplication")
juce_generate_juce_header(ApexKeyboardAndDuplicate)
target_compile_features(ApexKeyboardAndDuplicate PRIVATE cxx_std_17)
target_compile_definitions(ApexKeyboardAndDuplicate PRIVATE
    DONT_SET_USING_JUCE_NAMESPACE=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0
    JUCE_MODAL_LOOPS_PERMITTED=1 JUCE_PLUGINHOST_VST3=0)
target_include_directories(ApexKeyboardAndDuplicate PRIVATE ../../Source/ThirdParty
    ../../Source/ThirdParty/signalsmith-stretch)
target_sources(ApexKeyboardAndDuplicate PRIVATE main.cpp
    ../../Source/ThemeCore/Theme.cpp
    ../../Source/ParametricEQCore/ParametricEQProcessor.cpp
    ../../Source/TrackCore/Track.cpp
    ../../Source/UtilityCore/Types.cpp
    ../../Source/MidiCore/MidiTrackCore.cpp
    ../../Source/PluginHostCore/PluginChainCore.cpp
    ../../Source/PluginHostCore/PluginInstanceCore.cpp
    ../../Source/PluginHostCore/PluginEditorWindowWin32Patch.cpp
    ../../Source/PluginSafetyCore/PluginSehGuardCore.cpp)
target_link_libraries(ApexKeyboardAndDuplicate PRIVATE juce::juce_audio_utils)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_compile_options(ApexKeyboardAndDuplicate PRIVATE -ffunction-sections -fdata-sections)
    target_link_options(ApexKeyboardAndDuplicate PRIVATE -Wl,--gc-sections)
endif()
if(MSVC)
    target_compile_options(ApexKeyboardAndDuplicate PRIVATE /bigobj /utf-8)
endif()

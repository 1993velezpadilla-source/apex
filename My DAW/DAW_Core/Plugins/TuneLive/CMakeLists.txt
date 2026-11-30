cmake_minimum_required(VERSION 3.22)
project(ApexTuneLivePlugin VERSION 0.1.0 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
file(TO_CMAKE_PATH "${JUCE_SOURCE_DIR}" JUCE_SOURCE_DIR)
if(NOT EXISTS "${JUCE_SOURCE_DIR}/CMakeLists.txt")
    message(FATAL_ERROR "Set JUCE_SOURCE_DIR to a real JUCE 8.0.12 checkout")
endif()
add_subdirectory("${JUCE_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/_juce" EXCLUDE_FROM_ALL)

# Reuse the existing native Studio processor, editor and stable parameter IDs.
# Fixed 40-ms Studio path; this package makes no live-monitor latency claim.
juce_add_plugin(ApexTuneLive
    COMPANY_NAME "APEX"
    BUNDLE_ID "com.xziel.apex.tunelive"
    PLUGIN_MANUFACTURER_CODE ApXL
    PLUGIN_CODE AtL1
    FORMATS VST3
    PRODUCT_NAME "APEX Tune Live"
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    COPY_PLUGIN_AFTER_BUILD FALSE
    VST3_CATEGORIES Fx PitchShift)
juce_add_plugin(ApexTuneTracking
    COMPANY_NAME "APEX"
    BUNDLE_ID "com.xziel.apex.tunelivetracking"
    PLUGIN_MANUFACTURER_CODE ApXL
    PLUGIN_CODE AtL2
    FORMATS VST3
    PRODUCT_NAME "APEX Tune Live Tracking"
    IS_SYNTH FALSE NEEDS_MIDI_INPUT FALSE NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE COPY_PLUGIN_AFTER_BUILD FALSE
    VST3_CATEGORIES Fx PitchShift)
target_compile_definitions(ApexTuneTracking PRIVATE APEX_TUNE_TRACKING_VST=1)
foreach(pitch_target IN ITEMS ApexTuneLive ApexTuneTracking)
    juce_generate_juce_header(${pitch_target})
    target_sources(${pitch_target} PRIVATE PluginEntry.cpp)
    target_include_directories(${pitch_target} PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/../../Source/ThirdParty"
        "${CMAKE_CURRENT_SOURCE_DIR}/../../Source/ThirdParty/signalsmith-stretch")
    target_compile_definitions(${pitch_target} PUBLIC
        JUCE_USE_CURL=0 JUCE_WEB_BROWSER=0 JUCE_VST3_CAN_REPLACE_VST2=0)
    target_link_libraries(${pitch_target} PRIVATE juce::juce_audio_utils
        juce::juce_recommended_config_flags)
    if(MSVC)
        target_compile_options(${pitch_target} PRIVATE /bigobj /utf-8)
    endif()
endforeach()

# Load the built VST3 through JUCE's real VST3 host, not the native factory.
juce_add_console_app(PitchPluginHost PRODUCT_NAME "APEX Pitch Plugin Host Test")
juce_generate_juce_header(PitchPluginHost)
target_sources(PitchPluginHost PRIVATE test_vst3_host.cpp)
target_compile_definitions(PitchPluginHost PRIVATE
    JUCE_USE_CURL=0 JUCE_WEB_BROWSER=0 JUCE_PLUGINHOST_VST3=1)
target_link_libraries(PitchPluginHost PRIVATE juce::juce_audio_utils
    juce::juce_recommended_config_flags)
if(MSVC)
    target_compile_options(ApexTuneLive PRIVATE /bigobj /utf-8)
    target_compile_options(PitchPluginHost PRIVATE /bigobj /utf-8)
endif()

# Compile the actual native manual editor and integration, then inject real JUCE
# pointer/key events. This is not a replacement UI or a model-only gesture test.
juce_add_console_app(VocalTuneGestureRegression PRODUCT_NAME "APEX Manual Timing Gesture Test")
juce_generate_juce_header(VocalTuneGestureRegression)
file(GLOB manual_core_sources CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/../../Source/VocalTuneCore/*.cpp")
target_sources(VocalTuneGestureRegression PRIVATE test_manual_timing_gestures.cpp
    ${manual_core_sources}
    ../../Source/VocalTuneUI/ApexTuneEditorComponent.cpp
    ../../Source/VocalTuneUI/ApexTunePitchTraceComponent.cpp
    ../../Source/VocalTuneUI/ApexTunePianoGridComponent.cpp
    ../../Source/VocalTuneUI/ApexTuneToolBarComponent.cpp
    ../../Source/VocalTuneUI/ApexTuneStandaloneLauncher.cpp)
target_include_directories(VocalTuneGestureRegression PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/../../Source/ThirdParty"
    "${CMAKE_CURRENT_SOURCE_DIR}/../../Source/ThirdParty/signalsmith-stretch")
target_compile_definitions(VocalTuneGestureRegression PRIVATE JUCE_USE_CURL=0 JUCE_WEB_BROWSER=0)
target_link_libraries(VocalTuneGestureRegression PRIVATE juce::juce_audio_utils juce::juce_recommended_config_flags)
if(MSVC)
    target_compile_options(VocalTuneGestureRegression PRIVATE /bigobj /utf-8)
endif()

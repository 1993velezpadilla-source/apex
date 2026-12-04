cmake_minimum_required(VERSION 3.22)
project(ApexVocalTuneRenderRegression LANGUAGES CXX)
enable_testing()
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
file(TO_CMAKE_PATH "${JUCE_SOURCE_DIR}" JUCE_SOURCE_DIR)
if(NOT EXISTS "${JUCE_SOURCE_DIR}/modules/juce_core/juce_core.cpp")
    message(FATAL_ERROR "Set JUCE_SOURCE_DIR to the pinned JUCE 8.0.12 checkout")
endif()
# Compile real JUCE Core directly; no GUI or juceaide is needed for this worker.
add_library(vocal_tune_juce_core STATIC
    "${JUCE_SOURCE_DIR}/modules/juce_core/juce_core.cpp"
    "${JUCE_SOURCE_DIR}/modules/juce_core/juce_core_CompilationTime.cpp"
    "${JUCE_SOURCE_DIR}/modules/juce_audio_basics/juce_audio_basics.cpp"
    "${JUCE_SOURCE_DIR}/modules/juce_data_structures/juce_data_structures.cpp"
    "${JUCE_SOURCE_DIR}/modules/juce_events/juce_events.cpp")
target_include_directories(vocal_tune_juce_core PUBLIC "${JUCE_SOURCE_DIR}/modules")
target_compile_definitions(vocal_tune_juce_core PUBLIC
    JUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1 JUCE_USE_CURL=0 JUCE_WEB_BROWSER=0)
if(UNIX AND NOT APPLE)
    target_link_libraries(vocal_tune_juce_core PUBLIC pthread dl rt)
endif()
add_executable(VocalTuneRenderRegression test_render_alignment.cpp
    ../../Source/VocalTuneCore/ApexTuneRenderCore.cpp
    ../../Source/VocalTuneCore/ApexPitchCurveCore.cpp
    ../../Source/VocalTuneCore/ApexFormantCore.cpp)
target_include_directories(VocalTuneRenderRegression PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}")
target_include_directories(VocalTuneRenderRegression SYSTEM PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/../../Source/ThirdParty"
    "${CMAKE_CURRENT_SOURCE_DIR}/../../Source/ThirdParty/signalsmith-stretch")
target_link_libraries(VocalTuneRenderRegression PRIVATE vocal_tune_juce_core)
add_test(NAME vocal-tune-render COMMAND VocalTuneRenderRegression)
add_executable(VocalTuneNoteEditRegression test_note_split.cpp)
target_include_directories(VocalTuneNoteEditRegression PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(VocalTuneNoteEditRegression PRIVATE vocal_tune_juce_core)
add_test(NAME vocal-tune-note-edit COMMAND VocalTuneNoteEditRegression)
add_executable(VocalTuneEditContinuityRegression test_edit_continuity.cpp
    ../../Source/VocalTuneCore/ApexFormantCore.cpp)
target_include_directories(VocalTuneEditContinuityRegression PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(VocalTuneEditContinuityRegression PRIVATE vocal_tune_juce_core)
add_test(NAME vocal-tune-edit-continuity COMMAND VocalTuneEditContinuityRegression)
if(MSVC)
    target_compile_options(VocalTuneRenderRegression PRIVATE /W4 /utf-8)
else()
    target_compile_options(VocalTuneRenderRegression PRIVATE -Wall -Wextra -Werror)
endif()

add_executable(VocalTuneTimeMapRegression test_time_map.cpp
    ../../Source/VocalTuneCore/ApexTuneRenderCore.cpp
    ../../Source/VocalTuneCore/ApexPitchCurveCore.cpp
    ../../Source/VocalTuneCore/ApexFormantCore.cpp
    ../../Source/VocalTuneCore/ApexTuneProjectStateCore.cpp)
target_include_directories(VocalTuneTimeMapRegression PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_include_directories(VocalTuneTimeMapRegression SYSTEM PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/../../Source/ThirdParty"
    "${CMAKE_CURRENT_SOURCE_DIR}/../../Source/ThirdParty/signalsmith-stretch")
target_link_libraries(VocalTuneTimeMapRegression PRIVATE vocal_tune_juce_core)
add_test(NAME vocal-tune-time-map COMMAND VocalTuneTimeMapRegression)

add_executable(VocalTuneVoiceProbe render_timing_voice.cpp
    ../../Source/VocalTuneCore/ApexTuneRenderCore.cpp
    ../../Source/VocalTuneCore/ApexPitchCurveCore.cpp
    ../../Source/VocalTuneCore/ApexFormantCore.cpp
    ../../Source/VocalTuneCore/ApexPitchDetectionCore.cpp
    ../../Source/VocalTuneCore/ApexNoteSegmentationCore.cpp
    ../../Source/VocalTuneCore/ApexSibilantDetectorCore.cpp)
target_include_directories(VocalTuneVoiceProbe PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_include_directories(VocalTuneVoiceProbe SYSTEM PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/../../Source/ThirdParty"
    "${CMAKE_CURRENT_SOURCE_DIR}/../../Source/ThirdParty/signalsmith-stretch")
target_link_libraries(VocalTuneVoiceProbe PRIVATE vocal_tune_juce_core)

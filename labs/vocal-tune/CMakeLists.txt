cmake_minimum_required(VERSION 3.22)
project(ApexVocalTune VERSION 1.0.0 LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
include(FetchContent)
FetchContent_Declare(JUCE GIT_REPOSITORY https://github.com/juce-framework/JUCE.git GIT_TAG 8.0.12 GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(JUCE)

juce_add_plugin(ApexVocalTune
    COMPANY_NAME APEX
    BUNDLE_ID "audio.apex.vocaltune"
    PLUGIN_MANUFACTURER_CODE Apxx
    PLUGIN_CODE AvTn
    FORMATS VST3
    PRODUCT_NAME "APEX Vocal Tune"
    VST3_CATEGORIES Fx "Pitch Shift"
    EDITOR_WANTS_KEYBOARD_FOCUS TRUE)
juce_generate_juce_header(ApexVocalTune)

set(src "${CMAKE_CURRENT_SOURCE_DIR}/../../My DAW/DAW_Core/Source")
set(tune_dsp
    "${src}/VocalTuneCore/ApexFormantCore.cpp"
    "${src}/VocalTuneCore/ApexNoteSegmentationCore.cpp"
    "${src}/VocalTuneCore/ApexPitchCurveCore.cpp"
    "${src}/VocalTuneCore/ApexPitchDetectionCore.cpp"
    "${src}/VocalTuneCore/ApexScaleSnapCore.cpp"
    "${src}/VocalTuneCore/ApexSibilantDetectorCore.cpp"
    "${src}/VocalTuneCore/ApexTuneProjectStateCore.cpp"
    "${src}/VocalTuneCore/ApexTuneRenderCore.cpp")

target_sources(ApexVocalTune PRIVATE Processor.cpp "${src}/ThemeCore/Theme.cpp" ${tune_dsp}
    "${src}/VocalTuneCore/ApexTuneSessionCore.cpp"
    "${src}/VocalTuneUI/ApexTuneEditorComponent.cpp"
    "${src}/VocalTuneUI/ApexTunePianoGridComponent.cpp"
    "${src}/VocalTuneUI/ApexTunePitchTraceComponent.cpp"
    "${src}/VocalTuneUI/ApexTuneToolBarComponent.cpp")

# Exercise the actual engine, state and timeline helpers with no editor,
# external DAW, hardware audio driver or system plug-in registration.
enable_testing()
juce_add_console_app(ApexTransferTests PRODUCT_NAME "ApexTransferTests")
juce_generate_juce_header(ApexTransferTests)
target_sources(ApexTransferTests PRIVATE TransferTests.cpp ${tune_dsp})
target_link_libraries(ApexTransferTests PRIVATE juce::juce_audio_basics juce::juce_data_structures)
add_test(NAME VocalTuneTransfer COMMAND ApexTransferTests)

foreach(target IN ITEMS ApexVocalTune ApexTransferTests)
    target_include_directories(${target} PRIVATE "${src}" "${src}/ThirdParty"
        "${src}/ThirdParty/signalsmith-stretch" "${src}/ThirdParty/signalsmith-linear")
    target_compile_definitions(${target} PUBLIC DONT_SET_USING_JUCE_NAMESPACE=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0)
    if(MSVC)
        target_compile_options(${target} PRIVATE /bigobj /utf-8)
    endif()
    target_link_libraries(${target} PRIVATE juce::juce_recommended_config_flags)
endforeach()
target_compile_definitions(ApexVocalTune PUBLIC JUCE_VST3_CAN_REPLACE_VST2=0)
target_link_libraries(ApexVocalTune PRIVATE juce::juce_audio_utils)

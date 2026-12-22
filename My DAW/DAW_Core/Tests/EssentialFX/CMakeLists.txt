cmake_minimum_required(VERSION 3.22)
project(ApexEssentialFXTests VERSION 1.0.0 LANGUAGES C CXX)
add_subdirectory("${JUCE_ROOT}" JUCE)
juce_add_console_app(ApexEssentialFXProbe PRODUCT_NAME "ApexEssentialFXProbe")
juce_generate_juce_header(ApexEssentialFXProbe)
target_sources(ApexEssentialFXProbe PRIVATE main.cpp GenesisTests.cpp NativeCatalog.cpp AutoKeyAndSpace.cpp Restoration.cpp
    ../../Source/G10Core/G10Processor.cpp
    ../../Source/G10UI/G10Editor.cpp
    ../../Source/G10UI/G10EyeHandleComponent.cpp
    ../../Source/G10UI/G10SpectrumAnalyzerComponent.cpp
    ../../Source/G10UI/G10RotaryKnobComponent.cpp
    ../../Source/G10UI/G10BandFaderComponent.cpp
    ../../Source/ThemeCore/Theme.cpp
    ../../Source/VocalTuneCore/ApexFormantCore.cpp
    ../../Source/VocalTuneCore/ApexNoteSegmentationCore.cpp
    ../../Source/VocalTuneCore/ApexPitchCurveCore.cpp
    ../../Source/VocalTuneCore/ApexPitchDetectionCore.cpp
    ../../Source/VocalTuneCore/ApexScaleSnapCore.cpp
    ../../Source/VocalTuneCore/ApexSibilantDetectorCore.cpp
    ../../Source/VocalTuneCore/ApexTuneProjectStateCore.cpp
    ../../Source/VocalTuneCore/ApexTuneRenderCore.cpp
    ../../Source/VocalTuneCore/ApexTuneSessionCore.cpp
    ../../Source/VocalTuneUI/ApexTuneEditorComponent.cpp
    ../../Source/VocalTuneUI/ApexTunePianoGridComponent.cpp
    ../../Source/VocalTuneUI/ApexTunePitchTraceComponent.cpp
    ../../Source/VocalTuneUI/ApexTuneToolBarComponent.cpp
    ../../Source/C4Core/C4Processor.cpp
    ../../Source/ParametricEQCore/ParametricEQProcessor.cpp)
target_include_directories(ApexEssentialFXProbe PRIVATE ../../Source/ThirdParty
    ../../Source/ThirdParty/signalsmith-stretch)
target_compile_features(ApexEssentialFXProbe PRIVATE cxx_std_17)
target_compile_definitions(ApexEssentialFXProbe PRIVATE DONT_SET_USING_JUCE_NAMESPACE=1
    JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_MODAL_LOOPS_PERMITTED=1 JUCE_PLUGINHOST_VST3=0)
target_link_libraries(ApexEssentialFXProbe PRIVATE juce::juce_audio_processors juce::juce_recommended_config_flags)
if(MSVC)
    target_compile_options(ApexEssentialFXProbe PRIVATE /bigobj /utf-8)
endif()

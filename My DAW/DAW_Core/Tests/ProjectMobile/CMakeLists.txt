cmake_minimum_required(VERSION 3.22)
project(ApexProjectMobile VERSION 1.0.0 LANGUAGES C CXX)
add_subdirectory("${JUCE_ROOT}" JUCE)
juce_add_console_app(ApexProjectMobile PRODUCT_NAME "APEX Project Mobile")
juce_generate_juce_header(ApexProjectMobile)
target_sources(ApexProjectMobile PRIVATE main.cpp
    ../../Source/ThemeCore/Theme.cpp
    ../../Source/UICore/CrashRecoveryDialogComponent.cpp
    ../../Source/AutomationSequence/AutomationSequenceDialogComponent.cpp)
target_compile_features(ApexProjectMobile PRIVATE cxx_std_17)
target_compile_definitions(ApexProjectMobile PRIVATE DONT_SET_USING_JUCE_NAMESPACE=1
    JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_MODAL_LOOPS_PERMITTED=1 JUCE_PLUGINHOST_VST3=0
    APEX_ENABLE_TEST_HOOKS=1)
target_link_libraries(ApexProjectMobile PRIVATE juce::juce_gui_extra juce::juce_audio_basics juce::juce_recommended_config_flags)
if(MSVC)
 target_compile_options(ApexProjectMobile PRIVATE /bigobj /utf-8)
endif()
if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
    juce_add_gui_app(ApexTransferProbe PRODUCT_NAME ApexTransferProbe
        BUNDLE_ID com.xziel.apex.transferprobe TARGETED_DEVICE_FAMILY "1,2")
    juce_generate_juce_header(ApexTransferProbe)
    target_sources(ApexTransferProbe PRIVATE MobileTransfer.cpp)
    target_compile_features(ApexTransferProbe PRIVATE cxx_std_17)
    target_compile_definitions(ApexTransferProbe PRIVATE JUCE_USE_CURL=0 JUCE_WEB_BROWSER=0)
    target_link_libraries(ApexTransferProbe PRIVATE juce::juce_gui_basics juce::juce_data_structures)
endif()

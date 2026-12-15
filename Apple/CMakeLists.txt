cmake_minimum_required(VERSION 3.22)
project(APEX VERSION 1.0.0 LANGUAGES C CXX OBJCXX)
if(NOT APPLE)
    message(FATAL_ERROR "Configure this target with an Apple SDK")
endif()
set(core "${CMAKE_CURRENT_SOURCE_DIR}/../My DAW/DAW_Core")
find_package(Python3 REQUIRED COMPONENTS Interpreter)
execute_process(COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/source_files.py" "${core}/DAW_Core.jucer"
    OUTPUT_VARIABLE sources OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
string(REPLACE "\n" ";" sources "${sources}")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${core}/DAW_Core.jucer")
add_subdirectory("${JUCE_ROOT}" JUCE)
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/ProjectDocuments.plist" documents)
juce_add_gui_app(APEX PRODUCT_NAME APEX COMPANY_NAME Xziel BUNDLE_ID com.xziel.apex
    MICROPHONE_PERMISSION_ENABLED TRUE MICROPHONE_PERMISSION_TEXT "APEX uses the microphone to record audio tracks."
    TARGETED_DEVICE_FAMILY "1,2" FILE_SHARING_ENABLED TRUE PLIST_TO_MERGE "${documents}")
juce_generate_juce_header(APEX)
target_sources(APEX PRIVATE ${sources})
target_compile_features(APEX PRIVATE cxx_std_17)
target_include_directories(APEX PRIVATE "${core}/Source" "${core}/Source/ThirdParty" "${core}/Source/ThirdParty/signalsmith-stretch"
    "${core}/Source/ThirdParty/signalsmith-linear"
    "${JUCE_ROOT}/modules/juce_audio_processors_headless/format_types/VST3_SDK")
target_compile_definitions(APEX PRIVATE DONT_SET_USING_JUCE_NAMESPACE=1 JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0
    JUCE_ASIO=0 JUCE_STRICT_REFCOUNTEDPOINTER=1 APEX_ENABLE_PLUGIN_SANDBOX=0
    APEX_ENABLE_EXPERIMENTAL_GRAPH_PDC_PREFLIGHT=1 APEX_ENABLE_EXPERIMENTAL_HOST_DRY_PDC=1 APEX_PDC_V2_PRODUCTION_CANDIDATE=1)
if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
    get_filename_component(entry "${core}/Source/Main.cpp" ABSOLUTE)
    set_source_files_properties("${entry}" PROPERTIES LANGUAGE OBJCXX)
    target_compile_definitions(APEX PRIVATE JUCE_PLUGINHOST_VST3=0 APEX_IOS_FILES_DELEGATE=1)
else()
    target_compile_definitions(APEX PRIVATE JUCE_PLUGINHOST_VST3=1)
endif()
target_link_libraries(APEX PRIVATE juce::juce_audio_utils juce::juce_gui_extra juce::juce_recommended_config_flags)

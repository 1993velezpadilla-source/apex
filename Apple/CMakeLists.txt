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
if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
    set(ios_juce "${CMAKE_CURRENT_BINARY_DIR}/ios-juce")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/prepare_ios_juce.py"
        "${CMAKE_CURRENT_SOURCE_DIR}/juce-ios-pencil.patch"
        "${CMAKE_CURRENT_SOURCE_DIR}/juce-ios-au-host.patch"
        "${CMAKE_CURRENT_SOURCE_DIR}/sign_auv3_host.py"
        "${CMAKE_CURRENT_SOURCE_DIR}/ApexPencilContact.h")
    execute_process(COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/prepare_ios_juce.py"
        "${JUCE_ROOT}" "${ios_juce}" COMMAND_ERROR_IS_FATAL ANY)
    set(JUCE_ROOT "${ios_juce}")
endif()
add_subdirectory("${JUCE_ROOT}" JUCE)
set(CMAKE_POLICY_VERSION_MINIMUM 3.5)
add_subdirectory("${core}/Dependencies/AudioImportCodecs" codecs)
set(apple_documents "${CMAKE_CURRENT_SOURCE_DIR}/ProjectDocuments.plist")
# One resizable app for both families. UIKit filters rotations unsupported
# by the hardware. JUCE 8.0.12's defaults omit reverse portrait on iPad.
set(apex_mobile_orientations
    UIInterfaceOrientationPortrait UIInterfaceOrientationPortraitUpsideDown
    UIInterfaceOrientationLandscapeLeft UIInterfaceOrientationLandscapeRight)
set(apex_au_host FALSE)
set(apex_identifier "com.xziel.apex")
if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
    set(apex_au_host TRUE)
    set(APEX_IOS_TEAM_ID "" CACHE STRING "Apple development team for local device signing")
    set(APEX_IOS_BUNDLE_ID "com.xziel.apex" CACHE STRING "App identifier registered with this team")
    if(APEX_IOS_TEAM_ID)
        if(NOT CMAKE_GENERATOR STREQUAL "Xcode" OR CMAKE_OSX_SYSROOT MATCHES "[Ss]imulator"
                OR (DEFINED CMAKE_XCODE_ATTRIBUTE_CODE_SIGNING_ALLOWED
                    AND NOT CMAKE_XCODE_ATTRIBUTE_CODE_SIGNING_ALLOWED))
            message(FATAL_ERROR "A development team requires a signing-enabled Xcode device build")
        endif()
        if(NOT APEX_IOS_BUNDLE_ID MATCHES "^[a-zA-Z0-9-]+([.][a-zA-Z0-9-]+)+$")
            message(FATAL_ERROR "The device app needs an explicit bundle identifier")
        endif()
        set(apex_identifier "${APEX_IOS_BUNDLE_ID}")
    endif()
endif()
juce_add_gui_app(APEX PRODUCT_NAME APEX COMPANY_NAME Xziel BUNDLE_ID "${apex_identifier}"
    PLUGINHOST_AU ${apex_au_host}
    ICON_BIG "${core}/Assets/Brand/Apex.png"
    MICROPHONE_PERMISSION_ENABLED TRUE MICROPHONE_PERMISSION_TEXT "APEX uses the microphone to record audio tracks."
    TARGETED_DEVICE_FAMILY "1,2" FILE_SHARING_ENABLED TRUE
    IPHONE_SCREEN_ORIENTATIONS ${apex_mobile_orientations}
    IPAD_SCREEN_ORIENTATIONS ${apex_mobile_orientations})
if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
    # CI disables Xcode signing. Hand its actual JUCE host request to the
    # packaging step outside the app so a local signer can also inspect it.
    get_target_property(host_entitlements APEX XCODE_ATTRIBUTE_CODE_SIGN_ENTITLEMENTS)
    execute_process(COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/sign_auv3_host.py"
        request "${host_entitlements}" COMMAND_ERROR_IS_FATAL ANY)
    configure_file("${host_entitlements}" "${CMAKE_CURRENT_BINARY_DIR}/APEX.entitlements" COPYONLY)
    if(APEX_IOS_TEAM_ID)
        # Keep the entitlement on the app target only. Ask Xcode to provision
        # the real host instead of passing its binary through a second signer.
        set_target_properties(APEX PROPERTIES
            XCODE_GENERATE_SCHEME TRUE
            XCODE_ATTRIBUTE_DEVELOPMENT_TEAM "${APEX_IOS_TEAM_ID}"
            XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER "${apex_identifier}"
            XCODE_ATTRIBUTE_CODE_SIGN_STYLE Automatic
            XCODE_ATTRIBUTE_CODE_SIGN_IDENTITY "Apple Development"
            XCODE_ATTRIBUTE_CODE_SIGN_ENTITLEMENTS "${CMAKE_CURRENT_BINARY_DIR}/APEX.entitlements"
            XCODE_ATTRIBUTE_CODE_SIGNING_ALLOWED YES
            XCODE_ATTRIBUTE_CODE_SIGNING_REQUIRED YES)
    endif()
endif()
# Merge after JUCE creates the SDK-specific template, before Xcode's plist processing and signing.
get_target_property(bundle_plist APEX MACOSX_BUNDLE_INFO_PLIST)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${apple_documents}" "${CMAKE_CURRENT_SOURCE_DIR}/project_bundle.py")
execute_process(COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/project_bundle.py"
    merge "${bundle_plist}" "${apple_documents}" COMMAND_ERROR_IS_FATAL ANY)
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
    include(LinkAudio.cmake)
    target_sources(APEX PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/MicrophonePermission.mm"
        "${CMAKE_CURRENT_SOURCE_DIR}/AudioUnitEditor.mm")
    target_link_libraries(APEX PRIVATE "-framework AVFoundation")
    get_filename_component(entry "${core}/Source/Main.cpp" ABSOLUTE)
    set_source_files_properties("${entry}" PROPERTIES LANGUAGE OBJCXX)
    target_compile_definitions(APEX PRIVATE JUCE_PLUGINHOST_VST3=0 APEX_IOS_FILES_DELEGATE=1 JUCE_CONTENT_SHARING=1)
else()
    target_sources(APEX PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/ProjectShare.mm")
    target_compile_definitions(APEX PRIVATE JUCE_PLUGINHOST_VST3=1)
    add_custom_command(TARGET APEX POST_BUILD
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/../tools/link_audio/package_tools.py"
            mac "$<TARGET_BUNDLE_DIR:APEX>/Contents/Resources/LinkTools" VERBATIM)
endif()
target_link_libraries(APEX PRIVATE ApexImportOpus juce::juce_audio_utils juce::juce_gui_extra juce::juce_recommended_config_flags)

foreach(dep IN ITEMS opus ogg opusfile)
    set(license "${CMAKE_CURRENT_BINARY_DIR}/codec-licenses/${dep}.txt")
    configure_file("${FETCHCONTENT_BASE_DIR}/${dep}-src/COPYING" "${license}" COPYONLY)
    set_source_files_properties("${license}" PROPERTIES MACOSX_PACKAGE_LOCATION Resources/codec-licenses)
    target_sources(APEX PRIVATE "${license}")
endforeach()
if(NOT CMAKE_SYSTEM_NAME STREQUAL "iOS")
    add_executable(ApexAppleAudioProbe "${core}/Tests/AudioImportFormatProbe.cpp"
        "${core}/Source/AudioEngineCore/AudioImportFormatsCore.cpp")
    target_compile_features(ApexAppleAudioProbe PRIVATE cxx_std_17)
    target_compile_definitions(ApexAppleAudioProbe PRIVATE JUCE_GLOBAL_MODULE_SETTINGS_INCLUDED=1 JUCE_USE_CURL=0)
    target_link_libraries(ApexAppleAudioProbe PRIVATE ApexImportOpus juce::juce_audio_formats)
endif()

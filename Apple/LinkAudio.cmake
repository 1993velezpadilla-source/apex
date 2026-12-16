include(FetchContent)
set(link_root "${CMAKE_CURRENT_BINARY_DIR}/link-audio")
file(MAKE_DIRECTORY "${link_root}")
function(link_asset name url digest)
    set(archive "${link_root}/${name}")
    file(DOWNLOAD "${url}" "${archive}" EXPECTED_HASH "SHA256=${digest}" TLS_VERIFY ON)
    file(ARCHIVE_EXTRACT INPUT "${archive}" DESTINATION "${link_root}")
endfunction()
if(NOT EXISTS "${link_root}/Python.xcframework/Info.plist")
    link_asset(python.tar.gz "https://github.com/beeware/Python-Apple-support/releases/download/3.13-b19/Python-3.13-iOS-support.b19.tar.gz"
        f1d27dc103e12726381d23e564dca490ebd5ded1ef3d207dce8cdd2deff1dbb7)
endif()
if(NOT EXISTS "${link_root}/lame-3.100/configure")
    link_asset(lame.tar.gz "https://deb.debian.org/debian/pool/main/l/lame/lame_3.100.orig.tar.gz"
        ddfe36cab873794038ae2c1210557ad34857a4b6bdc515785d1da9e175b1da1e)
endif()
if(NOT EXISTS "${link_root}/libopusenc-0.2.1/include/opusenc.h")
    link_asset(opusenc.tar.gz "https://downloads.xiph.org/releases/opus/libopusenc-0.2.1.tar.gz"
        8298db61a8d3d63e41c1a80705baa8ce9ff3f50452ea7ec1c19a564fe106cbb9)
endif()
set(ope "${link_root}/libopusenc-0.2.1")
add_library(ApexLinkOpus STATIC
    "${ope}/src/ogg_packer.c" "${ope}/src/opus_header.c" "${ope}/src/opusenc.c"
    "${ope}/src/picture.c" "${ope}/src/resample.c" "${ope}/src/unicode_support.c")
target_include_directories(ApexLinkOpus PUBLIC "${ope}/include")
target_compile_definitions(ApexLinkOpus PRIVATE OUTSIDE_SPEEX FLOATING_POINT RANDOM_PREFIX=libopusenc
    PACKAGE_NAME="libopusenc" PACKAGE_VERSION="0.2.1")
target_link_libraries(ApexLinkOpus PUBLIC opus)
target_link_libraries(APEX PRIVATE ApexLinkOpus "-framework AudioToolbox")
set(packages "${link_root}/LinkPackages")
if(NOT EXISTS "${packages}/yt_dlp/version.py" OR NOT EXISTS "${packages}/certifi/cacert.pem")
    execute_process(COMMAND "${Python3_EXECUTABLE}" -m pip install --no-deps --no-compile
        --target "${packages}" --only-binary=:all: --require-hashes -r "${CMAKE_CURRENT_SOURCE_DIR}/link-requirements.txt"
        COMMAND_ERROR_IS_FATAL ANY)
endif()
configure_file("${CMAKE_CURRENT_SOURCE_DIR}/apex_link_audio.py" "${packages}/apex_link_audio.py" COPYONLY)
if(CMAKE_OSX_SYSROOT MATCHES "[Ss]imulator")
    set(sdk iphonesimulator)
    set(slice ios-arm64_x86_64-simulator)
else()
    set(sdk iphoneos)
    set(slice ios-arm64)
endif()
set(archs "${CMAKE_OSX_ARCHITECTURES}")
if(NOT archs)
    set(archs arm64)
endif()
execute_process(COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/build_link_lame.sh"
    "${link_root}/lame-3.100" "${link_root}/lame-${sdk}" "${sdk}" ${archs} COMMAND_ERROR_IS_FATAL ANY)
target_sources(APEX PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/LinkAudio.mm")
target_include_directories(APEX PRIVATE "${link_root}/lame-3.100/include")
target_compile_options(APEX PRIVATE "-F${link_root}/Python.xcframework/${slice}")
target_link_libraries(APEX PRIVATE "${link_root}/Python.xcframework/${slice}/Python.framework/Python"
    "${link_root}/lame-${sdk}/libmp3lame.a")
set_property(TARGET APEX APPEND PROPERTY BUILD_RPATH "@executable_path/Frameworks")
set_target_properties(APEX PROPERTIES XCODE_ATTRIBUTE_LD_RUNPATH_SEARCH_PATHS "@executable_path/Frameworks")
add_custom_command(TARGET APEX POST_BUILD COMMAND bash "${CMAKE_CURRENT_SOURCE_DIR}/embed_link_python.sh"
    "${link_root}" "$<TARGET_BUNDLE_DIR:APEX>" VERBATIM)

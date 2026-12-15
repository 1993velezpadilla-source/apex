cmake_minimum_required(VERSION 3.22)
project(ApexAudioImportCodecs LANGUAGES C)
include(FetchContent)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(BUILD_TESTING OFF CACHE BOOL "" FORCE)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(OPUS_BUILD_PROGRAMS OFF CACHE BOOL "" FORCE)
set(OPUS_BUILD_TESTING OFF CACHE BOOL "" FORCE)
set(INSTALL_DOCS OFF CACHE BOOL "" FORCE)
FetchContent_Declare(ogg GIT_REPOSITORY https://github.com/xiph/ogg.git
    GIT_TAG e1774cd77f471443541596e09078e78fdc342e4f)
FetchContent_Declare(opus GIT_REPOSITORY https://github.com/xiph/opus.git
    GIT_TAG ddbe48383984d56acd9e1ab6a090c54ca6b735a6)
FetchContent_Declare(opusfile GIT_REPOSITORY https://github.com/xiph/opusfile.git
    GIT_TAG a55c164e9891a9326188b7d4d216ec9a88373739)
FetchContent_MakeAvailable(ogg opus opusfile)
if(APPLE)
    # Embed the decoder in the signed app on macOS/iOS.
    set(opus_library_kind STATIC)
else()
    set(opus_library_kind SHARED)
endif()
add_library(ApexImportOpus ${opus_library_kind}
    ${opusfile_SOURCE_DIR}/src/info.c ${opusfile_SOURCE_DIR}/src/internal.c
    ${opusfile_SOURCE_DIR}/src/opusfile.c ${opusfile_SOURCE_DIR}/src/stream.c)
target_include_directories(ApexImportOpus PRIVATE ${opusfile_SOURCE_DIR}/include
    ${opus_SOURCE_DIR}/include ${ogg_SOURCE_DIR}/include ${ogg_BINARY_DIR}/include)
if(APPLE)
    target_include_directories(ApexImportOpus INTERFACE ${opusfile_SOURCE_DIR}/include
        ${opus_SOURCE_DIR}/include ${ogg_SOURCE_DIR}/include ${ogg_BINARY_DIR}/include)
    target_compile_definitions(ApexImportOpus INTERFACE APEX_LINKED_OPUSFILE=1)
endif()
target_compile_definitions(ApexImportOpus PRIVATE OP_DISABLE_HTTP=1)
target_link_libraries(ApexImportOpus PRIVATE opus ogg)
if(NOT WIN32)
    target_link_libraries(ApexImportOpus PRIVATE m)
endif()
set_target_properties(ApexImportOpus PROPERTIES WINDOWS_EXPORT_ALL_SYMBOLS ON)
install(TARGETS ApexImportOpus RUNTIME DESTINATION . COMPONENT ApexRuntime
    LIBRARY DESTINATION . COMPONENT ApexRuntime)
install(FILES ${opus_SOURCE_DIR}/COPYING DESTINATION codec-licenses RENAME opus.txt COMPONENT ApexRuntime)
install(FILES ${ogg_SOURCE_DIR}/COPYING DESTINATION codec-licenses RENAME ogg.txt COMPONENT ApexRuntime)
install(FILES ${opusfile_SOURCE_DIR}/COPYING DESTINATION codec-licenses RENAME opusfile.txt COMPONENT ApexRuntime)

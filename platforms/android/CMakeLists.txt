# SPDX-License-Identifier: GPL-3.0-or-later
# Open-rFactor native Android/Termux ARM64 build (Milestone: engine + null renderer)
cmake_minimum_required(VERSION 3.25)
project(rfandroid C)
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_EXTENSIONS ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

get_filename_component(RFPC_REPO_DIR "${CMAKE_SOURCE_DIR}/../.." ABSOLUTE)
set(RFPC_DIST "${RFPC_REPO_DIR}/dist/rfandroid-${CMAKE_BUILD_TYPE}")

find_package(PkgConfig REQUIRED)
pkg_check_modules(SDL3 REQUIRED IMPORTED_TARGET sdl3)
find_package(ZLIB QUIET)

include("${RFPC_REPO_DIR}/cmake/lua.cmake")
add_library(rfpc_lua STATIC ${RFV_LUA_SOURCES})
target_include_directories(rfpc_lua PUBLIC "${RFV_LUA_INCLUDE}")
target_compile_options(rfpc_lua PRIVATE -O2 -w)

if(NOT ZLIB_FOUND)
  include(FetchContent)
  FetchContent_Declare(zlib
    URL https://github.com/madler/zlib/releases/download/v1.3.2/zlib-1.3.2.tar.gz
    URL_HASH SHA256=bb329a0a2cd0274d05519d61c667c062e06990d72e125ee2dfa8de64f0119d16
    SOURCE_SUBDIR none)
  FetchContent_MakeAvailable(zlib)
  add_library(rfpc_zlib STATIC
    ${zlib_SOURCE_DIR}/adler32.c ${zlib_SOURCE_DIR}/compress.c ${zlib_SOURCE_DIR}/crc32.c ${zlib_SOURCE_DIR}/deflate.c
    ${zlib_SOURCE_DIR}/gzclose.c ${zlib_SOURCE_DIR}/gzlib.c ${zlib_SOURCE_DIR}/gzread.c ${zlib_SOURCE_DIR}/gzwrite.c
    ${zlib_SOURCE_DIR}/infback.c ${zlib_SOURCE_DIR}/inffast.c ${zlib_SOURCE_DIR}/inflate.c ${zlib_SOURCE_DIR}/inftrees.c
    ${zlib_SOURCE_DIR}/trees.c ${zlib_SOURCE_DIR}/uncompr.c ${zlib_SOURCE_DIR}/zutil.c)
  target_include_directories(rfpc_zlib PUBLIC ${zlib_SOURCE_DIR})
  target_compile_options(rfpc_zlib PRIVATE -O2 -w)
else()
  add_library(rfpc_zlib INTERFACE)
  target_link_libraries(rfpc_zlib INTERFACE ZLIB::ZLIB)
endif()

set(RFV_SRC_DIR "${RFPC_REPO_DIR}/game")
include("${RFPC_REPO_DIR}/cmake/sources.cmake")

set(RFPC_BUILD_ID_H "${CMAKE_BINARY_DIR}/gen/build_id.h")
add_custom_target(rfpc_build_id
  COMMAND ${CMAKE_COMMAND} "-DSRC_DIR=${RFV_SRC_DIR}" "-DLISTS=${CMAKE_SOURCE_DIR}/CMakeLists.txt"
    "-DVITAGL=${CMAKE_SOURCE_DIR}/../pc/src/gfx/gfx_null.c" "-DOUT=${RFPC_BUILD_ID_H}"
    "-DCATALOG_PLATFORM=${CMAKE_SOURCE_DIR}/src/platform/plat_android_fs.c"
    -P "${RFPC_REPO_DIR}/cmake/build_id.cmake"
  BYPRODUCTS "${RFPC_BUILD_ID_H}"
  WORKING_DIRECTORY "${RFPC_REPO_DIR}"
  COMMENT "build_id.h (cache identities)")

set(RF_ANDROID_PLATFORM
  ${CMAKE_SOURCE_DIR}/src/platform/plat_android.c
  ${CMAKE_SOURCE_DIR}/src/platform/plat_android_fs.c
  ${CMAKE_SOURCE_DIR}/src/platform/plat_android_input.c
  ${CMAKE_SOURCE_DIR}/src/platform/plat_android_net.c
)

set(RF_ANDROID_GFX
  ${CMAKE_SOURCE_DIR}/src/gfx/gfx_android_stub.c
  ${CMAKE_SOURCE_DIR}/../pc/src/gfx/gfx_pc.c
  ${CMAKE_SOURCE_DIR}/../pc/src/gfx/gfx_null.c
)

add_executable(rfactor ${RFV_SOURCES_COMMON} ${RF_ANDROID_PLATFORM} ${RF_ANDROID_GFX}
  ${RFV_SOURCES_VIDEO_NONE} ${RFV_SOURCES_CARTOOL_PUBLIC} ${RFV_SOURCES_DEDICATED_PUBLIC})
add_dependencies(rfactor rfpc_build_id)

target_include_directories(rfactor PRIVATE
  ${RFV_SRC_DIR}
  ${CMAKE_SOURCE_DIR}/src/platform
  ${CMAKE_SOURCE_DIR}/src/gfx
  ${CMAKE_SOURCE_DIR}/../pc/src/gfx
  ${CMAKE_BINARY_DIR}/gen
)

target_compile_definitions(rfactor PRIVATE ${RFV_DEFINITIONS_PC} RF_ANDROID=1)
target_compile_options(rfactor PRIVATE -O2 -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -Wno-sign-compare -Wno-unused-function)
target_link_libraries(rfactor PRIVATE rfpc_lua rfpc_zlib PkgConfig::SDL3 m dl pthread)

set_target_properties(rfactor PROPERTIES
  RUNTIME_OUTPUT_DIRECTORY "${RFPC_DIST}"
  OUTPUT_NAME "Open-rFactor")

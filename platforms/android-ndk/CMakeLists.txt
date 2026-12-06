cmake_minimum_required(VERSION 3.22)
project(OpenRFactorAndroidNDK C)
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_EXTENSIONS ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

get_filename_component(RFPC_REPO_DIR "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${RFPC_REPO_DIR}/dist/android-ndk")

find_package(SDL3 REQUIRED CONFIG)
# zlib is provided by Android NDK
find_library(ANDROID_LOG_LIB log)
find_library(ANDROID_ZLIB z)

include("${RFPC_REPO_DIR}/cmake/lua.cmake")
add_library(rfpc_lua STATIC ${RFV_LUA_SOURCES})
target_include_directories(rfpc_lua PUBLIC "${RFV_LUA_INCLUDE}")
target_compile_options(rfpc_lua PRIVATE -O2 -fPIC -w)

set(RFV_SRC_DIR "${RFPC_REPO_DIR}/game")
include("${RFPC_REPO_DIR}/cmake/sources.cmake")

set(RFPC_BUILD_ID_H "${CMAKE_BINARY_DIR}/gen/build_id.h")
add_custom_target(rfpc_build_id
  COMMAND ${CMAKE_COMMAND} "-DSRC_DIR=${RFV_SRC_DIR}" "-DLISTS=${CMAKE_CURRENT_LIST_DIR}/CMakeLists.txt"
    "-DVITAGL=${RFPC_REPO_DIR}/platforms/pc/src/gfx/gfx_null.c" "-DOUT=${RFPC_BUILD_ID_H}"
    "-DCATALOG_PLATFORM=${RFPC_REPO_DIR}/platforms/android/src/platform/plat_android_fs.c"
    -P "${RFPC_REPO_DIR}/cmake/build_id.cmake"
  BYPRODUCTS "${RFPC_BUILD_ID_H}"
  WORKING_DIRECTORY "${RFPC_REPO_DIR}"
  COMMENT "build_id.h (cache identities)")

set(RF_ANDROID_PLATFORM
  ${RFPC_REPO_DIR}/platforms/android/src/platform/plat_android.c
  ${RFPC_REPO_DIR}/platforms/android/src/platform/plat_android_fs.c
  ${RFPC_REPO_DIR}/platforms/android/src/platform/plat_android_input.c
  ${RFPC_REPO_DIR}/platforms/android/src/platform/plat_android_net.c
  ${RFPC_REPO_DIR}/platforms/android/src/platform/android_entry.c
)
set(RF_ANDROID_GFX
  ${RFPC_REPO_DIR}/platforms/android/src/gfx/gfx_android_stub.c
  ${RFPC_REPO_DIR}/platforms/android/src/gfx/gfx_gles_android.c
  ${RFPC_REPO_DIR}/platforms/pc/src/gfx/gfx_pc.c
  ${RFPC_REPO_DIR}/platforms/pc/src/gfx/gfx_null.c
)

add_library(Open-rFactor SHARED
  ${RFV_SOURCES_COMMON}
  ${RF_ANDROID_PLATFORM}
  ${RF_ANDROID_GFX}
  ${RFV_SOURCES_VIDEO_NONE}
  ${RFV_SOURCES_CARTOOL_PUBLIC}
  ${RFV_SOURCES_DEDICATED_PUBLIC})
add_dependencies(Open-rFactor rfpc_build_id)
set_target_properties(Open-rFactor PROPERTIES OUTPUT_NAME "Open-rFactor")

target_include_directories(Open-rFactor PRIVATE
  ${RFV_SRC_DIR}
  ${RFPC_REPO_DIR}/platforms/android/src/platform
  ${RFPC_REPO_DIR}/platforms/android/src/gfx
  ${RFPC_REPO_DIR}/platforms/pc/src/gfx
  ${CMAKE_BINARY_DIR}/gen)

target_compile_definitions(Open-rFactor PRIVATE ${RFV_DEFINITIONS_PC} RF_ANDROID=1)
if(MF_BUILD_SHA)
  target_compile_definitions(Open-rFactor PRIVATE MF_BUILD_SHA="${MF_BUILD_SHA}")
endif()
target_compile_options(Open-rFactor PRIVATE -O2 -fPIC -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -Wno-sign-compare -Wno-unused-function)
find_library(ANDROID_GLESV2_LIB GLESv2)
target_link_libraries(Open-rFactor PRIVATE rfpc_lua SDL3::SDL3 ${ANDROID_ZLIB} m dl ${ANDROID_LOG_LIB} ${ANDROID_GLESV2_LIB})

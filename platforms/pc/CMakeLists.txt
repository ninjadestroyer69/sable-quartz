# SPDX-License-Identifier: GPL-3.0-or-later
# Open-rFactor, the PC version (x64, Vulkan). Built by platforms/pc/build_pc.ps1 (docs/PORTING_PC.md, "Build"), from the
# repository's root:
#   cmake -G Ninja -S platforms/pc -DCMAKE_TOOLCHAIN_FILE=platforms/pc/cmake/zig-toolchain.cmake
#     -DCMAKE_BUILD_TYPE=Release -B build/pc/release
# The game's code is game/ (cmake/sources.cmake gives its lists: the common sources, drawing's logic included); this
# project adds the PC's platform layer (platforms/pc/src/platform) and its renderers behind game/gfx.h
# (platforms/pc/src/gfx: the choice and the null renderer of Headless=1; platforms/pc/src/vulkan: Vulkan). The Vita's
# vitaGL sources (RFV_SOURCES_VITAGL) and its Vita platform (RFV_SOURCES_VITA) are never compiled here.
cmake_minimum_required(VERSION 3.25)

project(rfpc C)
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_EXTENSIONS ON)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

# The repository's root: the common code (game/), the build pieces both platforms read (cmake/), the packs (packs/).
get_filename_component(RFPC_REPO_DIR "${CMAKE_SOURCE_DIR}/../.." ABSOLUTE)

# Where rfpc.exe goes: dist/rfpc (Release) or dist/rfpc-debug (Debug) at the repository's root, next to its rfpc.ini
# (RFPC_DIST: elsewhere).
if(NOT RFPC_DIST)
  if(CMAKE_BUILD_TYPE STREQUAL "Debug")
    set(RFPC_DIST "${RFPC_REPO_DIR}/dist/rfpc-debug")
  else()
    set(RFPC_DIST "${RFPC_REPO_DIR}/dist/rfpc")
  endif()
endif()

include(FetchContent)

# ---- dependencies, each at one version, its archive checked by its hash ----

# zlib 1.3.2: the game's archives (MAS), replays, the catalogue. Its sources are compiled here as one static library
# (its own CMake builds programs and a DLL the game does not need).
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

# Lua 5.4.8: the menu themes' scripts (cmake/lua.cmake, shared with the Vita's build): its core and the five libraries of
# a theme's sandbox, as one static library.
include("${RFPC_REPO_DIR}/cmake/lua.cmake")
add_library(rfpc_lua STATIC ${RFV_LUA_SOURCES})
target_include_directories(rfpc_lua PUBLIC "${RFV_LUA_INCLUDE}")
target_compile_options(rfpc_lua PRIVATE -O2 -w)

# SDL 3.4.18: the window, the keyboard, the mouse, the pad of the menus, the sound output, and the XInput pads among
# the game's controllers (port choice ~XInput Pads: platforms/pc/src/platform/plat_pc_xinput.c). Linked statically:
# rfpc.exe needs no DLL of its own. The game's other controllers and force feedback are DirectInput 8's (dinput8,
# dxguid: the system's), read and driven as the game does (platforms/pc/src/platform/plat_pc_dinput.c).
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
set(SDL_TESTS OFF CACHE BOOL "" FORCE)
set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
set(SDL_INSTALL OFF CACHE BOOL "" FORCE)
set(SDL_CAMERA OFF CACHE BOOL "" FORCE)
set(SDL_RENDER OFF CACHE BOOL "" FORCE)
set(SDL_GPU OFF CACHE BOOL "" FORCE)
FetchContent_Declare(SDL3
  URL https://github.com/libsdl-org/SDL/releases/download/release-3.4.18/SDL3-3.4.18.tar.gz
  URL_HASH SHA256=9c75cf16330322c217dedd2e0609f1124f1b54b8633e763467b4684d0f4334a3)
FetchContent_MakeAvailable(SDL3)

# FFmpeg 7.1.5: the game's Bink videos (cmake/ffmpeg.cmake, shared with the Vita: the official release, its
# SHA-256 checked; only the bink demuxer and the bink and binkaudio decoders; LGPL 2.1, docs/PORTING_PC.md "Bink
# videos"). Configured by its own configure (Git's shell; about a minute, once per build folder) for zig cc, x86_64
# Windows, without nasm (no x86 assembly file), then built here into three static libraries.
if(NOT RFPC_ZIG)
  set(RFPC_ZIG "$ENV{RFPC_ZIG}")
endif()
if(NOT RFPC_ZIG)
  execute_process(
    COMMAND python -c "import ziglang, os; print(os.path.join(os.path.dirname(ziglang.__file__), 'zig.exe'))"
    OUTPUT_VARIABLE RFPC_ZIG OUTPUT_STRIP_TRAILING_WHITESPACE)
endif()
get_filename_component(_rfpc_zig_dir "${RFPC_ZIG}" DIRECTORY)

# Vulkan: the headers of the SDK (C:\VulkanSDK\1.4.363.1, VULKAN_SDK); the loader is the system's vulkan-1.dll, opened
# by SDL at run time (nothing links against vulkan-1.lib).
if(DEFINED ENV{VULKAN_SDK})
  set(RFPC_VULKAN_SDK "$ENV{VULKAN_SDK}" CACHE PATH "Vulkan SDK")
else()
  set(RFPC_VULKAN_SDK "C:/VulkanSDK/1.4.363.1" CACHE PATH "Vulkan SDK")
endif()
if(NOT EXISTS "${RFPC_VULKAN_SDK}/Include/vulkan/vulkan.h")
  message(FATAL_ERROR "Vulkan SDK not found in ${RFPC_VULKAN_SDK} (set VULKAN_SDK)")
endif()

# ---- the game's code (game/) ----

set(RFV_SRC_DIR "${RFPC_REPO_DIR}/game")
include("${RFPC_REPO_DIR}/cmake/sources.cmake")
include("${RFPC_REPO_DIR}/cmake/ffmpeg.cmake")
rfv_ffmpeg(PATH "${_rfpc_zig_dir}" CONFIGURE
  --enable-cross-compile --target-os=mingw32 --arch=x86_64
  "--cc=zig cc -target x86_64-windows-gnu" "--host-cc=zig cc -target x86_64-windows-gnu"
  "--ar=zig ar" "--ranlib=zig ranlib" --nm=false --disable-x86asm)

# build_id.h: the identities the caches are keyed with, made by the common script, cmake/build_id.cmake (the renderer's
# identity: the Vulkan programs' source on the PC, whose own SPIR-V cache is keyed by each text and glslang's version;
# the catalogue's: its sources and the PC's file layer, whose folder listings give the dates).
set(RFPC_BUILD_ID_H "${CMAKE_BINARY_DIR}/gen/build_id.h")
add_custom_target(rfpc_build_id
  COMMAND "${CMAKE_COMMAND}" "-DSRC_DIR=${RFV_SRC_DIR}" "-DLISTS=${CMAKE_SOURCE_DIR}/CMakeLists.txt"
    "-DVITAGL=${CMAKE_SOURCE_DIR}/src/vulkan/vk_prog.c" "-DOUT=${RFPC_BUILD_ID_H}"
    "-DCATALOG_PLATFORM=${CMAKE_SOURCE_DIR}/src/platform/plat_pc_fs.c"
    -P "${RFPC_REPO_DIR}/cmake/build_id.cmake"
  BYPRODUCTS "${RFPC_BUILD_ID_H}"
  VERBATIM)

# The common code: GNU C11 as on the Vita, full optimisation, and no contraction of a*b+c into a fused multiply-add:
# the Vita's VFPv3 has none, and the simulation must compute as the console does (the physics harness is built the
# same way). The target is x86-64's baseline (SSE2: no FMA instruction either), whatever the machine that builds.
# rfpc_game_objects: an object library of game/ built so (rfpc_game, and Car Tool's pieces below).
function(rfpc_game_objects name)
  add_library(${name} OBJECT ${ARGN})
  add_dependencies(${name} rfpc_build_id)
  # FFmpeg's public headers (bink.c).
  target_link_libraries(${name} PRIVATE rfv_ffmpeg)
  target_include_directories(${name} PRIVATE "${RFV_SRC_DIR}" "${CMAKE_BINARY_DIR}/gen" "${zlib_SOURCE_DIR}" "${RFV_LUA_INCLUDE}")
  # The PC's column of the build choices (game/port.h, cmake/sources.cmake), as the game: the multibody and the
  # player's car in double, the AI's files evaluated at 53 bits; and the re-simulation's copy, the server's judge (the
  # PC's only).
  target_compile_definitions(${name} PRIVATE ${RFV_DEFINITIONS_PC} ${RFV_DEFINITIONS_RESIM})
  target_compile_options(${name} PRIVATE
    -O3 -ffp-contract=off -fno-math-errno
    -include "${CMAKE_SOURCE_DIR}/src/platform/pc_compat.h"
    -Wall -Wno-unused-function -Wno-unused-variable -Wno-unused-but-set-variable -Wno-missing-braces
    -Wno-pointer-sign -Wno-format-truncation -Wno-char-subscripts)
  if(CMAKE_BUILD_TYPE STREQUAL "Debug")
    target_compile_options(${name} PRIVATE -g)
  endif()
endfunction()
rfpc_game_objects(rfpc_game ${RFV_SOURCES_COMMON} ${RFV_SOURCES_RESIM})
# Car Tool's public piece (cmake/sources.cmake: the interface main.c calls, Car Tool absent): rfpc.exe's and
# dedicated.exe's.
rfpc_game_objects(rfpc_cartool_public ${RFV_SOURCES_CARTOOL_PUBLIC})
# The dedicated server's public piece (cmake/sources.cmake: the interface main.c and net.c call, the dedicated server
# absent): rfpc.exe's and cartool.exe's.
rfpc_game_objects(rfpc_dedicated_public ${RFV_SOURCES_DEDICATED_PUBLIC})
# The videos' player: bink.c with FFmpeg, rfpc.exe's; bink_none.c, none, cartool.exe's and dedicated.exe's
# (cmake/sources.cmake).
rfpc_game_objects(rfpc_video ${RFV_SOURCES_VIDEO})
rfpc_game_objects(rfpc_video_none ${RFV_SOURCES_VIDEO_NONE})

# The version (the repository's VERSION and, in a git checkout, its revision: cmake/version.cmake), written at each
# build when it changed: rfpc names it first in its log, then the project's mention (plat_pc.c, game/main.c), and in
# the force feedback's recordings (plat_pc.c); the launcher shows it.
set(ORF_VERSION_H "${CMAKE_BINARY_DIR}/gen/orf_version.h")
add_custom_target(orf_version
  COMMAND "${CMAKE_COMMAND}" "-DREPO=${RFPC_REPO_DIR}" "-DOUT=${ORF_VERSION_H}" -P "${CMAKE_SOURCE_DIR}/cmake/version.cmake"
  BYPRODUCTS "${ORF_VERSION_H}"
  VERBATIM)

# ---- the PC's own code ----

# The platform layer and the renderers (rfpc.exe's, and cartool.exe's and dedicated.exe's where they are built, below).
add_library(rfpc_platform OBJECT
  src/platform/plat_pc.c
  src/platform/plat_pc_fs.c
  src/platform/plat_pc_input.c
  src/platform/plat_pc_dinput.c
  src/platform/plat_pc_xinput.c
  src/platform/plat_pc_vidmode.c
  src/platform/plat_pc_net.c
  shared/orf_vidmode.c
  shared/orf_config.c
  shared/orf_wheels.c
  src/gfx/gfx_pc.c
  src/gfx/gfx_null.c
  src/vulkan/vk_core.c
  src/vulkan/vk_mem.c
  src/vulkan/vk_frame.c
  src/vulkan/vk_tex.c
  src/vulkan/vk_prog.c
  src/vulkan/vk_hlsl.c
  src/vulkan/vk_tone.c
  src/vulkan/vk_post.c
  src/vulkan/vk_rain.c
  src/vulkan/vk_glass.c)
target_include_directories(rfpc_platform PRIVATE
  "${RFV_SRC_DIR}" "${CMAKE_SOURCE_DIR}/src/gfx" "${CMAKE_SOURCE_DIR}/shared" "${CMAKE_BINARY_DIR}/gen" "${zlib_SOURCE_DIR}" "${RFPC_VULKAN_SDK}/Include")
target_compile_options(rfpc_platform PRIVATE -O2 -Wall)
if(CMAKE_BUILD_TYPE STREQUAL "Debug")
  # The Khronos validation layer on by default (rfpc.ini Validation=0 turns it off).
  target_compile_definitions(rfpc_platform PRIVATE RFPC_DEBUG=1)
  target_compile_options(rfpc_platform PRIVATE -g)
endif()
# SDL3's headers (the program links it below).
target_link_libraries(rfpc_platform PRIVATE SDL3::SDL3-static)
add_dependencies(rfpc_platform orf_version)

# rfpc_program: a program of the engine, rfpc.exe, cartool.exe or dedicated.exe, in dist/rfpc: the platform layer, the game's objects
# and the objects given; the same libraries and options, FFmpeg's added by the program that plays the videos (rfpc).
function(rfpc_program name)
  add_executable(${name} $<TARGET_OBJECTS:rfpc_platform> $<TARGET_OBJECTS:rfpc_game> ${ARGN})
  target_link_libraries(${name} PRIVATE SDL3::SDL3-static rfpc_zlib rfpc_lua shell32 winmm dinput8 dxguid gdi32 ws2_32 bcrypt iphlpapi)
  # A window program (Windows' GUI subsystem): no console opens beside the game. zig cc ignores -mwindows, hence the
  # linker's own option. Its output still goes to the file or the pipe it is given, else to the console it was started
  # from (plat_pc.c console_attach).
  target_link_options(${name} PRIVATE -Wl,--subsystem,windows)
  set_target_properties(${name} PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${RFPC_DIST}")
  foreach(cfg Debug Release RelWithDebInfo MinSizeRel)
    string(TOUPPER ${cfg} CFG)
    set_target_properties(${name} PROPERTIES RUNTIME_OUTPUT_DIRECTORY_${CFG} "${RFPC_DIST}")
  endforeach()
endfunction()
rfpc_program(rfpc $<TARGET_OBJECTS:rfpc_cartool_public> $<TARGET_OBJECTS:rfpc_dedicated_public> $<TARGET_OBJECTS:rfpc_video>)
target_link_libraries(rfpc PRIVATE rfv_ffmpeg)

# glslang.dll (the Vulkan SDK's, a library, not an asset of the game): the programs are written as GLSL and the mods'
# HLSL compiled at run time; it is loaded from rfpc.exe's folder (LoadLibrary: a library built by MSVC, called through
# its C interface only).
if(NOT EXISTS "${RFPC_VULKAN_SDK}/Bin/glslang.dll")
  message(FATAL_ERROR "glslang.dll not found in ${RFPC_VULKAN_SDK}/Bin (Vulkan SDK)")
endif()
add_custom_command(TARGET rfpc POST_BUILD
  COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${RFPC_VULKAN_SDK}/Bin/glslang.dll" "${RFPC_DIST}/glslang.dll"
  VERBATIM)

# The licences and notices, beside the program in licenses/ (cmake/notices.cmake: the program's GPL-3.0, the list of
# THIRD_PARTY_NOTICES.md, the code kept in game/third_party and game/simmath.c's musl), then what the PC links or
# ships: FFmpeg (LGPL 2.1: cmake/ffmpeg.cmake), SDL3 and zlib (their fetched sources), zig's runtime pieces (mingw-w64's
# start-up code, zig's compiler_rt, LLVM's libunwind), glslang.dll (the notices of the Vulkan SDK's glslang headers).
include("${RFPC_REPO_DIR}/cmake/notices.cmake")
rfv_license(FFmpeg-NOTICE.txt "${RFV_FFMPEG_NOTICE}")
rfv_license(COPYING.LGPLv2.1 "${RFV_FFMPEG_LICENSE}")
rfv_license(SDL3-LICENSE.txt "${sdl3_SOURCE_DIR}/LICENSE.txt")
rfv_license(zlib-LICENSE.txt "${zlib_SOURCE_DIR}/LICENSE")
rfv_license(Lua-LICENSE.txt "${RFV_LUA_LICENSE}")
rfv_license(mingw-w64-COPYING.txt "${_rfpc_zig_dir}/lib/libc/mingw/COPYING")
rfv_license(zig-LICENSE.txt "${_rfpc_zig_dir}/LICENSE")
rfv_license(libunwind-LICENSE.txt "${_rfpc_zig_dir}/lib/libunwind/LICENSE.TXT")
# GT7's tone curve in vk_tone.c (port choice ~Tone Mapping): Polyphony Digital's sample, MIT.
rfv_license(GT7-tone-mapping-LICENSE.txt "${CMAKE_SOURCE_DIR}/src/vulkan/GT7-tone-mapping-LICENSE.txt")
file(GLOB_RECURSE RFPC_GLSLANG_HEADERS "${RFPC_VULKAN_SDK}/Include/glslang/*.h")
list(SORT RFPC_GLSLANG_HEADERS)
rfv_license_notes(glslang-NOTICES.txt
  TITLE "glslang (https://github.com/KhronosGroup/glslang), the Vulkan SDK's glslang.dll, shipped beside rfpc.exe and loaded at run time: it compiles the programs' GLSL and the mods' HLSL."
  NOTE "glslang is under BSD-3-Clause for its core, with BSD-2-Clause, MIT, Apache-2.0 and NVIDIA's and Khronos' permissive notices for parts, and GPL-3.0 with the Bison exception for its parser's skeleton. The complete text is glslang's LICENSE.txt (https://github.com/KhronosGroup/glslang/blob/main/LICENSE.txt). Below, the notices of the SDK's glslang headers, as they are written."
  HEADERS ${RFPC_GLSLANG_HEADERS})
# The animated pit crew's pack (packs/pitcrew, its licences in packs/pitcrew/LICENSE.md): dist/rfpc/pitcrew, the
# default PitCrewDir (plat_pc.c). Each set's crew.ini, both models and its credits, with the pack's licence file.
set(RFPC_PITCREW "${RFPC_REPO_DIR}/packs/pitcrew")
if(EXISTS "${RFPC_PITCREW}/LICENSE.md")
  set(RFPC_PITCREW_COPY
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${RFPC_DIST}/pitcrew"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${RFPC_PITCREW}/LICENSE.md" "${RFPC_DIST}/pitcrew/LICENSE.md")
  file(GLOB RFPC_PITCREW_SETS LIST_DIRECTORIES true CONFIGURE_DEPENDS "${RFPC_PITCREW}/*")
  list(SORT RFPC_PITCREW_SETS)
  foreach(set_dir IN LISTS RFPC_PITCREW_SETS)
    get_filename_component(set_name "${set_dir}" NAME)
    if(IS_DIRECTORY "${set_dir}" AND EXISTS "${set_dir}/crew.ini")
      set(set_files)
      foreach(f crew.ini crew.glb crew_low.glb CREDITS.txt)
        if(EXISTS "${set_dir}/${f}")
          list(APPEND set_files "${set_dir}/${f}")
        endif()
      endforeach()
      list(APPEND RFPC_PITCREW_COPY
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${RFPC_DIST}/pitcrew/${set_name}"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different ${set_files} "${RFPC_DIST}/pitcrew/${set_name}")
    endif()
  endforeach()
  add_custom_command(TARGET rfpc POST_BUILD ${RFPC_PITCREW_COPY} VERBATIM)
endif()
# The menu themes (themes/, port choice ~Menu Theme; cmake/themes.cmake: each theme's files and the fonts its FONTS.txt
# names): dist/rfpc/themes, the default ThemesDir (plat_pc.c), made again at each build so that a file gone from a theme
# does not stay.
include("${RFPC_REPO_DIR}/cmake/themes.cmake")
set(RFPC_THEMES_COPY COMMAND "${CMAKE_COMMAND}" -E rm -rf "${RFPC_DIST}/themes")
set(_rfpc_themes ${RFV_THEME_FILES})
while(_rfpc_themes)
  list(POP_FRONT _rfpc_themes _src _rel)
  get_filename_component(_rel_dir "${RFPC_DIST}/themes/${_rel}" DIRECTORY)
  list(APPEND RFPC_THEMES_COPY COMMAND "${CMAKE_COMMAND}" -E make_directory "${_rel_dir}"
       COMMAND "${CMAKE_COMMAND}" -E copy "${_src}" "${RFPC_DIST}/themes/${_rel}")
endwhile()
add_custom_command(TARGET rfpc POST_BUILD ${RFPC_THEMES_COPY} VERBATIM)
# The port's weather sounds (packs/weather, its licence in packs/weather/LICENSE.md): dist/rfpc/weather, the default
# WeatherDir (plat_pc.c).
set(RFPC_WEATHER "${RFPC_REPO_DIR}/packs/weather")
if(EXISTS "${RFPC_WEATHER}/LICENSE.md")
  file(GLOB RFPC_WEATHER_FILES CONFIGURE_DEPENDS "${RFPC_WEATHER}/*.wav")
  list(SORT RFPC_WEATHER_FILES)
  add_custom_command(TARGET rfpc POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${RFPC_DIST}/weather"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${RFPC_WEATHER}/LICENSE.md" ${RFPC_WEATHER_FILES} "${RFPC_DIST}/weather"
    VERBATIM)
endif()
# The steering pack of the game's cars (packs/steering, its licence in packs/steering/LICENSE.md): dist/rfpc/steeringpack
# (game/steerfile.h's STEER_PACK_DIR; another name than the player's Steering folder), the folder rebuilt at each build
# so that a file renamed in the pack does not stay. One .steering.ini per HDV, at the HDV's path under GameData/Vehicles.
set(RFPC_STEERPACK "${RFPC_REPO_DIR}/packs/steering")
if(EXISTS "${RFPC_STEERPACK}/LICENSE.md")
  file(GLOB_RECURSE RFPC_STEERPACK_FILES RELATIVE "${RFPC_STEERPACK}" CONFIGURE_DEPENDS "${RFPC_STEERPACK}/*.ini" "${RFPC_STEERPACK}/*.md")
  list(SORT RFPC_STEERPACK_FILES)
  set(RFPC_STEERPACK_COPY COMMAND "${CMAKE_COMMAND}" -E rm -rf "${RFPC_DIST}/steeringpack")
  foreach(f IN LISTS RFPC_STEERPACK_FILES)
    get_filename_component(f_dir "${RFPC_DIST}/steeringpack/${f}" DIRECTORY)
    list(APPEND RFPC_STEERPACK_COPY
      COMMAND "${CMAKE_COMMAND}" -E make_directory "${f_dir}"
      COMMAND "${CMAKE_COMMAND}" -E copy "${RFPC_STEERPACK}/${f}" "${f_dir}")
  endforeach()
  add_custom_target(rfpc_steeringpack ALL ${RFPC_STEERPACK_COPY} VERBATIM)
endif()

# The wheels pack (packs/wheels, its licence in packs/wheels/LICENSE.md): dist/rfpc/wheels (shared/orf_wheels.h's
# ORF_WHEELS_DIR), the folder rebuilt at each build: one INI file per maker, its README the sources.
set(RFPC_WHEELPACK "${RFPC_REPO_DIR}/packs/wheels")
if(EXISTS "${RFPC_WHEELPACK}/LICENSE.md")
  file(GLOB RFPC_WHEELPACK_FILES CONFIGURE_DEPENDS "${RFPC_WHEELPACK}/*.ini" "${RFPC_WHEELPACK}/*.md")
  list(SORT RFPC_WHEELPACK_FILES)
  add_custom_target(rfpc_wheelpack ALL
    COMMAND "${CMAKE_COMMAND}" -E rm -rf "${RFPC_DIST}/wheels"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${RFPC_DIST}/wheels"
    COMMAND "${CMAKE_COMMAND}" -E copy ${RFPC_WHEELPACK_FILES} "${RFPC_DIST}/wheels"
    VERBATIM)
endif()

# Open-rFactor.exe beside rfpc.exe, the installation and the launcher: a separate program, closed, built here when its
# sources are in the checkout (the working repository; docs/PORTING_PC.md, "Installer and launcher"). The public
# repository holds the engine alone: rfpc.exe and what it needs build without it, and without Rust.
if(EXISTS "${CMAKE_SOURCE_DIR}/launcher/launcher.cmake")
  include("${CMAKE_SOURCE_DIR}/launcher/launcher.cmake")
else()
  message(STATUS "Open-rFactor.exe: its sources are not in this checkout (the engine alone): rfpc.exe is built")
endif()

# Car Tool, cartool.exe beside rfpc.exe: a closed program of Open-rFactor's releases (the author's decision of
# 5 December 2026; its licence the launcher's, launcher/LICENSE.txt), which the launcher's Tools page opens
# (docs/CAR_TOOL.md): the engine's objects (rfpc_game) and Car Tool's own files (cmake/sources.cmake,
# RFV_SOURCES_CARTOOL), built where they are (the working repository), with rfpc.exe's libraries, options and icon.
# rfpc.exe links Car Tool's public piece instead (Car Tool absent), so that it is exactly what the public sources build.
if(EXISTS "${RFV_SRC_DIR}/cartool.c")
  rfpc_game_objects(rfpc_cartool ${RFV_SOURCES_CARTOOL})
  # (no FFmpeg: bink_none.c, Car Tool plays no video; a closed program links no LGPL library: docs/RELEASING.md)
  rfpc_program(cartool $<TARGET_OBJECTS:rfpc_cartool> $<TARGET_OBJECTS:rfpc_dedicated_public> $<TARGET_OBJECTS:rfpc_video_none> ${RFPC_CARTOOL_SHARED})
  if(TARGET rfpc_res)
    target_link_options(cartool PRIVATE "${CMAKE_BINARY_DIR}/gen/rfpc.res")
    set_property(TARGET cartool APPEND PROPERTY LINK_DEPENDS "${CMAKE_BINARY_DIR}/gen/rfpc.res")
    add_dependencies(cartool rfpc_res)
  endif()
  if(EXISTS "${CMAKE_SOURCE_DIR}/launcher/LICENSE.txt" AND NOT "Open-rFactor-launcher-LICENSE.txt" IN_LIST RFV_LICENSES)
    rfv_license(Open-rFactor-launcher-LICENSE.txt "${CMAKE_SOURCE_DIR}/launcher/LICENSE.txt")
  endif()
else()
  message(STATUS "cartool.exe: Car Tool's sources are not in this checkout (the engine alone): rfpc.exe is built")
endif()

# The dedicated server, dedicated.exe beside rfpc.exe: a closed program of Open-rFactor's releases (the author's
# decision of 5 December 2026; its licence the launcher's, launcher/LICENSE.txt), which the launcher's Dedicated server
# page starts (docs/MULTIPLAYER.md, "Step 5: the dedicated server, a closed program"): the engine's objects
# (rfpc_game), its own files (cmake/sources.cmake, RFV_SOURCES_DEDICATED) and its window, built where they are (the
# working repository), with rfpc.exe's libraries, options and icon. rfpc.exe links its public piece instead (the
# dedicated server absent).
if(EXISTS "${RFV_SRC_DIR}/dedicated.c")
  rfpc_game_objects(rfpc_dedicated ${RFV_SOURCES_DEDICATED})
  # (no FFmpeg: bink_none.c, the dedicated program plays no video; a closed program links no LGPL library:
  # docs/RELEASING.md)
  rfpc_program(dedicated $<TARGET_OBJECTS:rfpc_dedicated> $<TARGET_OBJECTS:rfpc_cartool_public> $<TARGET_OBJECTS:rfpc_video_none>
    ${RFPC_DEDICATED_WINDOW})
  if(TARGET rfpc_res)
    target_link_options(dedicated PRIVATE "${CMAKE_BINARY_DIR}/gen/rfpc.res")
    set_property(TARGET dedicated APPEND PROPERTY LINK_DEPENDS "${CMAKE_BINARY_DIR}/gen/rfpc.res")
    add_dependencies(dedicated rfpc_res)
  endif()
  if(EXISTS "${CMAKE_SOURCE_DIR}/launcher/LICENSE.txt" AND NOT "Open-rFactor-launcher-LICENSE.txt" IN_LIST RFV_LICENSES)
    rfv_license(Open-rFactor-launcher-LICENSE.txt "${CMAKE_SOURCE_DIR}/launcher/LICENSE.txt")
  endif()
else()
  message(STATUS "dedicated.exe: the dedicated server's sources are not in this checkout (the engine alone): rfpc.exe is built")
endif()

# The licences, beside the program in licenses/: those above, and the launcher's when it is built.
set(RFPC_LICENSE_COPY COMMAND "${CMAKE_COMMAND}" -E make_directory "${RFPC_DIST}/licenses")
while(RFV_LICENSES)
  list(POP_FRONT RFV_LICENSES _name _file)
  list(APPEND RFPC_LICENSE_COPY COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${_file}" "${RFPC_DIST}/licenses/${_name}")
endwhile()
add_custom_command(TARGET rfpc POST_BUILD ${RFPC_LICENSE_COPY} VERBATIM)

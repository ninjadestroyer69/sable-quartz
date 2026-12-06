# SPDX-License-Identifier: GPL-3.0-or-later
# FFmpeg, only what reads the game's Bink videos: the bink demuxer and the bink, binkaudio_rdft and binkaudio_dct
# decoders, in libavformat, libavcodec and libavutil (docs/PORTING.md, "Bink videos"). Shared by the Vita's build
# (platforms/vita/CMakeLists.txt) and the PC's (platforms/pc/CMakeLists.txt): one version, one archive, one list of
# options.
#
# The archive is FFmpeg's official release, fetched at build time and checked by its SHA-256 (as the PC's SDL3 and
# zlib): nothing of FFmpeg is kept in the repositories. It is configured by its own configure (a POSIX shell: Git's
# on Windows) for the machine's compiler, then built here: the machines that build the port have no GNU make, so
# ffmpeg_objs.py reads FFmpeg's Makefiles for the objects make would build, and CMake compiles them with FFmpeg's own
# flags into three static libraries. LGPL 2.1 or later (never --enable-gpl nor --enable-nonfree): see the manuals for
# what that asks (notice, source, relinking).
#
#   rfv_ffmpeg(PATH <dir>... CONFIGURE <option>...)
# configures for the machine (CONFIGURE: its target and compiler; PATH: folders configure must find them in) and makes
# the targets rfv_avformat, rfv_avcodec, rfv_avutil and rfv_ffmpeg (an interface target: the three in link order and
# the include folders of FFmpeg's public headers); RFV_FFMPEG_NOTICE and RFV_FFMPEG_LICENSE name the two files to ship
# beside the program (the notice, FFmpeg's COPYING.LGPLv2.1).

if(CMAKE_VERSION VERSION_LESS 3.18)
  message(FATAL_ERROR "FFmpeg's build needs CMake 3.18 or later")
endif()
include(FetchContent)

set(RFV_FFMPEG_VERSION 7.1.5)
set(RFV_FFMPEG_URL "https://ffmpeg.org/releases/ffmpeg-${RFV_FFMPEG_VERSION}.tar.xz")
# ffmpeg-7.1.5.tar.xz, 11 050 340 bytes, released on 20 June 2026; its signature (ffmpeg-7.1.5.tar.xz.asc) checked
# with FFmpeg's release key FCF9 86EA 15E6 E293 A564 4F10 B432 2F04 D676 58D8 when this hash was taken.
set(RFV_FFMPEG_SHA256 de668509caf9e35e3cd162473441fdb29538c6d96ed080292b3cf9e6fc5d558f)
# Every component off, then only Bink's; no program, no documentation, no network, no threads (the decoders are
# called from one thread at a time: bink.c), nothing detected on the machine (iconv included). Debugging symbols are
# not turned off here: --disable-debug makes configure link its test programs with -Wl,--pic-executable on Windows,
# which zig's linker refuses (every function test then fails); the -g it adds is left out of the flags below.
set(RFV_FFMPEG_OPTIONS
  --disable-everything --disable-autodetect --disable-iconv
  --disable-programs --disable-doc --disable-network
  --disable-avdevice --disable-avfilter --disable-swscale --disable-swresample --disable-postproc
  --disable-pthreads --disable-w32threads --disable-os2threads
  --enable-static --disable-shared
  --enable-demuxer=bink --enable-decoder=bink,binkaudio_rdft,binkaudio_dct)

function(rfv_ffmpeg)
  cmake_parse_arguments(F "" "" "PATH;CONFIGURE" ${ARGN})
  set(_extract)
  if(NOT CMAKE_VERSION VERSION_LESS 3.24)
    set(_extract DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
  endif()
  FetchContent_Declare(rfv_ffmpeg
    URL "${RFV_FFMPEG_URL}"
    URL_HASH SHA256=${RFV_FFMPEG_SHA256}
    ${_extract}
    SOURCE_SUBDIR none)
  FetchContent_MakeAvailable(rfv_ffmpeg)
  set(src "${rfv_ffmpeg_SOURCE_DIR}")
  set(bld "${CMAKE_BINARY_DIR}/ffmpeg")
  if(src MATCHES " ")
    message(FATAL_ERROR "FFmpeg's configure cannot build out of a folder with spaces: ${src}")
  endif()

  # configure, once for a given version and option list (configure.stamp keeps their hash).
  string(SHA256 _key "${RFV_FFMPEG_VERSION};${F_CONFIGURE};${RFV_FFMPEG_OPTIONS}")
  set(_stamp "${bld}/configure.stamp")
  set(_old "")
  if(EXISTS "${_stamp}")
    file(READ "${_stamp}" _old)
  endif()
  if(NOT _old STREQUAL _key OR NOT EXISTS "${bld}/ffbuild/config.mak")
    # A POSIX shell and its tools: Git's on Windows (usr/bin holds sh, awk, sed, grep, tr...), else the system's.
    set(_hints)
    if(CMAKE_HOST_WIN32)
      find_package(Git QUIET)
      if(GIT_EXECUTABLE)
        get_filename_component(_git "${GIT_EXECUTABLE}" DIRECTORY)
        list(APPEND _hints "${_git}/../usr/bin" "${_git}/../../usr/bin")
      endif()
      list(APPEND _hints "$ENV{ProgramFiles}/Git/usr/bin" "C:/msys64/usr/bin")
    endif()
    find_program(RFV_SH sh HINTS ${_hints} NO_CACHE)
    if(NOT RFV_SH)
      message(FATAL_ERROR "FFmpeg's configure needs a POSIX shell (sh): Git for Windows brings one")
    endif()
    get_filename_component(_shdir "${RFV_SH}" DIRECTORY)
    message(STATUS "FFmpeg ${RFV_FFMPEG_VERSION}: configure (${RFV_SH}), about a minute")
    file(REMOVE_RECURSE "${bld}")
    file(MAKE_DIRECTORY "${bld}/tmp")
    # Its temporary files under the build folder; the shell's tools and the machine's compiler on its PATH.
    set(_dirs "${_shdir}" ${F_PATH})
    set(_path "")
    foreach(d ${_dirs})
      file(TO_NATIVE_PATH "${d}" _n)
      if(CMAKE_HOST_WIN32)
        string(APPEND _path "${_n};")
      else()
        string(APPEND _path "${_n}:")
      endif()
    endforeach()
    set(_save_path "$ENV{PATH}")
    set(_save_tmp "$ENV{TMPDIR}")
    set(ENV{PATH} "${_path}$ENV{PATH}")
    set(ENV{TMPDIR} "${bld}/tmp")
    execute_process(
      COMMAND "${RFV_SH}" "${src}/configure" ${F_CONFIGURE} ${RFV_FFMPEG_OPTIONS}
      WORKING_DIRECTORY "${bld}"
      RESULT_VARIABLE _r
      OUTPUT_FILE "${bld}/configure.log"
      ERROR_FILE "${bld}/configure.log")
    set(ENV{PATH} "${_save_path}")
    set(ENV{TMPDIR} "${_save_tmp}")
    if(NOT _r EQUAL 0)
      message(FATAL_ERROR "FFmpeg's configure failed (${_r}): ${bld}/configure.log, ${bld}/ffbuild/config.log")
    endif()
    file(READ "${bld}/configure.log" _log)
    if(NOT _log MATCHES "License: LGPL version 2.1 or later")
      message(FATAL_ERROR "FFmpeg's configure did not give the LGPL 2.1 licence: ${bld}/configure.log")
    endif()
    # Its function tests link programs: when none links (a linker that refuses a flag), every function reads as
    # missing and FFmpeg's own stand-ins clash with the C library's. getenv is in every C library the port uses.
    file(READ "${bld}/config.h" _h)
    if(_h MATCHES "define getenv\\(x\\) NULL")
      message(FATAL_ERROR "FFmpeg's configure could not link its test programs: ${bld}/ffbuild/config.log")
    endif()
    file(WRITE "${_stamp}" "${_key}")
  endif()

  # libavutil/ffversion.h, which FFmpeg's make writes from the release's VERSION file (ffbuild/version.sh).
  file(STRINGS "${src}/VERSION" _ver LIMIT_COUNT 1)
  set(_ffv "/* Automatically generated by version.sh, do not manually edit! */\n#ifndef AVUTIL_FFVERSION_H\n#define AVUTIL_FFVERSION_H\n#define FFMPEG_VERSION \"${_ver}\"\n#endif /* AVUTIL_FFVERSION_H */\n")
  set(_old "")
  if(EXISTS "${bld}/libavutil/ffversion.h")
    file(READ "${bld}/libavutil/ffversion.h" _old)
  endif()
  if(NOT _old STREQUAL _ffv)
    file(WRITE "${bld}/libavutil/ffversion.h" "${_ffv}")
  endif()
  # The public headers' include folders: the tree, and a folder with only the generated avconfig.h (not the build
  # folder itself, whose config.h is FFmpeg's private one).
  configure_file("${bld}/libavutil/avconfig.h" "${bld}/include/libavutil/avconfig.h" COPYONLY)

  # The objects, as FFmpeg's Makefiles choose them for this configuration.
  find_package(Python3 COMPONENTS Interpreter REQUIRED)
  execute_process(
    COMMAND "${Python3_EXECUTABLE}" -I "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/ffmpeg_objs.py" "${src}" "${bld}" avutil avcodec avformat
    OUTPUT_VARIABLE _lists
    RESULT_VARIABLE _r)
  if(NOT _r EQUAL 0)
    message(FATAL_ERROR "ffmpeg_objs.py failed (${_r})")
  endif()
  string(REPLACE "\n" ";" _lines "${_lists}")
  foreach(l ${_lines})
    if(l MATCHES "^([A-Za-z]+)\\|(.*)$")
      set(_v_${CMAKE_MATCH_1} "${CMAKE_MATCH_2}")
    endif()
  endforeach()
  # FFmpeg's flags for this compiler, its warnings and debugging symbols left out (-w: the port's build shows none of
  # FFmpeg's warnings).
  separate_arguments(_cflags UNIX_COMMAND "${_v_CFLAGS}")
  separate_arguments(_cppflags UNIX_COMMAND "${_v_CPPFLAGS}")
  separate_arguments(_asflags UNIX_COMMAND "${_v_ASFLAGS}")
  set(_copts)
  foreach(f ${_cflags})
    if(NOT f MATCHES "^-W" AND NOT f MATCHES "^-fdiagnostics-color" AND NOT f MATCHES "^-g")
      list(APPEND _copts "${f}")
    endif()
  endforeach()
  list(APPEND _copts -w)
  # GCC 14 and later make errors of faults FFmpeg 7.1 still has (an enum's address passed for an int's, opt.c): back
  # to warnings, silenced with the others. The enums are int-sized on both machines (the Vita: -fno-short-enums).
  if(CMAKE_C_COMPILER_ID STREQUAL "GNU" AND NOT CMAKE_C_COMPILER_VERSION VERSION_LESS 14)
    list(APPEND _copts -Wno-error=incompatible-pointer-types -Wno-error=int-conversion)
  endif()
  set(_defs)
  set(_incs "${bld}" "${src}")
  foreach(f ${_cppflags})
    if(f MATCHES "^-D(.*)$")
      list(APPEND _defs "${CMAKE_MATCH_1}")
    elseif(f MATCHES "^-I(.*)$")
      list(APPEND _incs "${CMAKE_MATCH_1}")
    elseif(f MATCHES "^-U")
      list(APPEND _copts "${f}")
    endif()
  endforeach()

  foreach(lib avutil avcodec avformat)
    set(_srcs)
    separate_arguments(_items UNIX_COMMAND "${_v_${lib}}")
    foreach(s ${_items})
      if(s MATCHES "^@(.*)$")
        list(APPEND _srcs "${bld}/${CMAKE_MATCH_1}")
      else()
        list(APPEND _srcs "${src}/${s}")
      endif()
    endforeach()
    if(NOT _srcs)
      message(FATAL_ERROR "ffmpeg_objs.py gave no source for lib${lib}")
    endif()
    add_library(rfv_${lib} STATIC ${_srcs})
    target_include_directories(rfv_${lib} PRIVATE ${_incs})
    target_compile_definitions(rfv_${lib} PRIVATE HAVE_AV_CONFIG_H BUILDING_${lib} ${_defs})
    target_compile_options(rfv_${lib} PRIVATE "$<$<COMPILE_LANGUAGE:C>:${_copts}>" "$<$<COMPILE_LANGUAGE:ASM>:${_asflags}>")
    # The system's libraries configure found it needs (EXTRALIBS-<library>: Windows' bcrypt and user32, the maths).
    separate_arguments(_libs UNIX_COMMAND "${_v_LIBS${lib}}")
    foreach(l ${_libs})
      if(l MATCHES "^-l(.+)$")
        target_link_libraries(rfv_${lib} INTERFACE "${CMAKE_MATCH_1}")
      endif()
    endforeach()
  endforeach()
  add_library(rfv_ffmpeg INTERFACE)
  target_include_directories(rfv_ffmpeg INTERFACE "${src}" "${bld}/include")
  target_link_libraries(rfv_ffmpeg INTERFACE rfv_avformat rfv_avcodec rfv_avutil)

  # The LGPL's asks for a program that links FFmpeg statically, shipped beside the program (the PC's folder, the VPK):
  # the notice that FFmpeg is in it, under which licence, built how, where its source is, and how to link the program
  # again with another FFmpeg; and the licence's text, FFmpeg's own COPYING.LGPLv2.1.
  string(REPLACE ";" " " _opts "${RFV_FFMPEG_OPTIONS}")
  file(WRITE "${bld}/FFmpeg-NOTICE.txt"
    "This program uses FFmpeg (https://ffmpeg.org) ${RFV_FFMPEG_VERSION} to read the game's Bink videos:\n"
    "libavformat (the bink demuxer), libavcodec (the bink, binkaudio_rdft and binkaudio_dct decoders) and libavutil,\n"
    "linked statically. FFmpeg is free software under the GNU Lesser General Public License, version 2.1 or later\n"
    "(the licence's text: COPYING.LGPLv2.1 beside this file). FFmpeg's source was not modified; two of libavutil's\n"
    "lists of transforms (those of doubles and of 32-bit integers, which Bink does not use) are replaced at the link by\n"
    "empty ones (game/bink.c), so that their files are not linked.\n"
    "\n"
    "FFmpeg's source: ${RFV_FFMPEG_URL}\n"
    "(SHA-256 ${RFV_FFMPEG_SHA256}), configured with:\n"
    "  ${_opts}\n"
    "and the machine's own options (cmake/ffmpeg.cmake and the CMakeLists.txt that call it).\n"
    "\n"
    "Linking again with another FFmpeg: the program's whole source is public (https://github.com/retromodding90/Open-rFactor,\n"
    "the Vita and the PC versions). Change RFV_FFMPEG_URL and RFV_FFMPEG_SHA256 in\n"
    "cmake/ffmpeg.cmake (or the FFmpeg tree it extracts in the build folder, _deps/rfv_ffmpeg-src) and build again\n"
    "(platforms/vita/build_vpk.ps1, or platforms/pc/build_pc.ps1): the program is linked with the FFmpeg so built.\n"
    "\n"
    "FFmpeg is a trademark of Fabrice Bellard, originator of the FFmpeg project.\n")
  set(RFV_FFMPEG_NOTICE "${bld}/FFmpeg-NOTICE.txt" PARENT_SCOPE)
  set(RFV_FFMPEG_LICENSE "${src}/COPYING.LGPLv2.1" PARENT_SCOPE)
  set(RFV_FFMPEG_SOURCE_DIR "${src}" PARENT_SCOPE)
endfunction()

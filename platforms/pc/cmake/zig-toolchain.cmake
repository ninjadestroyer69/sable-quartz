# SPDX-License-Identifier: GPL-3.0-or-later
# The PC build's toolchain: zig cc 0.16 (clang, mingw-w64 headers, the system's UCRT), target x86_64-windows-gnu.
# Chosen because the common code (game/) is GNU C (__atomic_*, __sync_*, attributes, strings.h, unistd.h)
# and step A1 already compiled it for Windows x64 with zig cc; MSVC's cl.exe has none of these, and the Build Tools
# installed here carry no clang-cl. See docs/PORTING_PC.md, "Toolchain".
#
# zig is the one of the Python package ziglang (python -m ziglang), found once here; RFPC_ZIG may name another
# zig.exe. CMake needs single programs for the compiler, the archiver and the resource compiler: small .cmd wrappers
# are written once into build/pc/zig (at the repository's root), with zig's absolute path.

set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_PROCESSOR AMD64)

get_filename_component(_rfpc_root "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)
set(_rfpc_wrap "${_rfpc_root}/build/pc/zig")

if(NOT EXISTS "${_rfpc_wrap}/cc.cmd")
  if(NOT RFPC_ZIG)
    set(RFPC_ZIG "$ENV{RFPC_ZIG}")
  endif()
  if(NOT RFPC_ZIG)
    execute_process(
      COMMAND python -c "import ziglang, os; print(os.path.join(os.path.dirname(ziglang.__file__), 'zig.exe'))"
      OUTPUT_VARIABLE RFPC_ZIG OUTPUT_STRIP_TRAILING_WHITESPACE RESULT_VARIABLE _rfpc_py)
  endif()
  if(NOT RFPC_ZIG OR NOT EXISTS "${RFPC_ZIG}")
    message(FATAL_ERROR "zig not found: pip install ziglang==0.16.0, or set RFPC_ZIG to zig.exe")
  endif()
  file(TO_NATIVE_PATH "${RFPC_ZIG}" _rfpc_zig_native)
  file(MAKE_DIRECTORY "${_rfpc_wrap}")
  file(WRITE "${_rfpc_wrap}/cc.cmd" "@\"${_rfpc_zig_native}\" cc -target x86_64-windows-gnu %*\r\n")
  file(WRITE "${_rfpc_wrap}/c++.cmd" "@\"${_rfpc_zig_native}\" c++ -target x86_64-windows-gnu %*\r\n")
  file(WRITE "${_rfpc_wrap}/ar.cmd" "@\"${_rfpc_zig_native}\" ar %*\r\n")
  file(WRITE "${_rfpc_wrap}/ranlib.cmd" "@\"${_rfpc_zig_native}\" ranlib %*\r\n")
  file(WRITE "${_rfpc_wrap}/rc.cmd" "@\"${_rfpc_zig_native}\" rc %*\r\n")
endif()

set(CMAKE_C_COMPILER "${_rfpc_wrap}/cc.cmd")
set(CMAKE_CXX_COMPILER "${_rfpc_wrap}/c++.cmd")
set(CMAKE_AR "${_rfpc_wrap}/ar.cmd" CACHE FILEPATH "zig ar")
set(CMAKE_RANLIB "${_rfpc_wrap}/ranlib.cmd" CACHE FILEPATH "zig ranlib")
set(CMAKE_RC_COMPILER "${_rfpc_wrap}/rc.cmd")

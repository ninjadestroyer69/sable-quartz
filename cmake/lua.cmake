# SPDX-License-Identifier: GPL-3.0-or-later
# Lua 5.4 (https://www.lua.org, MIT licence), the menu themes' scripts (game/theme.c, theme_api.c; docs/MODDING_THEMES.md):
# the official release fetched at a fixed version and checked by its SHA-256 (lua.org's own), shared by the PC's build and
# the Vita's. Only the core and the five libraries a theme's sandbox opens are built (base, string, table, math, utf8,
# with lauxlib): no io, os, package (loadlib), debug, coroutine, no lua.c nor luac.c.
#   RFV_LUA_SOURCES   the C files to compile (into a library of the platform's, with its own flags)
#   RFV_LUA_INCLUDE   the folder of lua.h, lauxlib.h, lualib.h (the common sources that use Lua include it)
#   RFV_LUA_LICENSE   a file with Lua's licence (licenses/Lua-LICENSE.txt)
include(FetchContent)
FetchContent_Declare(lua
  URL https://www.lua.org/ftp/lua-5.4.8.tar.gz
  URL_HASH SHA256=4f18ddae154e793e46eeab727c59ef1c0c0c2b744e7b94219710d76f530629ae
  DOWNLOAD_EXTRACT_TIMESTAMP TRUE)
FetchContent_MakeAvailable(lua)
set(RFV_LUA_INCLUDE "${lua_SOURCE_DIR}/src")
set(RFV_LUA_SOURCES)
foreach(f lapi lcode lctype ldebug ldo ldump lfunc lgc llex lmem lobject lopcodes lparser lstate lstring ltable ltm lundump lvm lzio
          lauxlib lbaselib lstrlib ltablib lmathlib lutf8lib)
  list(APPEND RFV_LUA_SOURCES "${lua_SOURCE_DIR}/src/${f}.c")
endforeach()
# The release's licence is the end of lua.h (its copyright notice): written out for licenses/ at configure time.
file(READ "${lua_SOURCE_DIR}/src/lua.h" _rfv_lua_h)
string(FIND "${_rfv_lua_h}" "Copyright (C) 1994" _rfv_lua_at)
if(_rfv_lua_at LESS 0)
  message(FATAL_ERROR "lua.h: its copyright notice was not found")
endif()
string(SUBSTRING "${_rfv_lua_h}" ${_rfv_lua_at} -1 _rfv_lua_notice)
string(FIND "${_rfv_lua_notice}" "*/" _rfv_lua_end)
if(_rfv_lua_end GREATER 0)
  string(SUBSTRING "${_rfv_lua_notice}" 0 ${_rfv_lua_end} _rfv_lua_notice)
endif()
set(RFV_LUA_LICENSE "${CMAKE_BINARY_DIR}/licenses/Lua-LICENSE.txt")
file(WRITE "${RFV_LUA_LICENSE}" "Lua 5.4.8 (https://www.lua.org), lua-5.4.8.tar.gz, SHA-256 4f18ddae154e793e46eeab727c59ef1c0c0c2b744e7b94219710d76f530629ae: the menu themes' scripts. MIT licence, as lua.h gives it:\n\n${_rfv_lua_notice}")

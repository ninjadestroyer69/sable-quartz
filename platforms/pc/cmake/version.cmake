# SPDX-License-Identifier: GPL-3.0-or-later
# The version of rfpc and of the launcher: the repository's VERSION (MAJOR.MINOR.PATCH, the release's tag v<VERSION>)
# and, when the sources are a git checkout, its revision; written into OUT only when it changed
# (cmake -DREPO=<repository> -DOUT=<header> -P version.cmake). docs/PORTING_PC.md, "The version and the project's
# mention".
#   ORF_VERSION_NUMBER  "0.1.0"
#   ORF_VERSION_TAG     "v0.1.0", the tag of the public repository that holds this version's sources
#   ORF_VERSION_TEXT    "0.1.0 (1a2b3c4d)", or "0.1.0" outside git
set(_num "0.0.0")
if(EXISTS "${REPO}/VERSION")
  file(STRINGS "${REPO}/VERSION" _lines LIMIT_COUNT 1)
  string(STRIP "${_lines}" _lines)
  if(_lines MATCHES "^[0-9]+\\.[0-9]+\\.[0-9]+$")
    set(_num "${_lines}")
  endif()
endif()
set(_rev "")
find_program(_git git)
if(_git AND EXISTS "${REPO}/.git")
  execute_process(COMMAND "${_git}" -C "${REPO}" rev-parse --short HEAD OUTPUT_VARIABLE _rev OUTPUT_STRIP_TRAILING_WHITESPACE
    RESULT_VARIABLE _res ERROR_QUIET)
  if(NOT _res EQUAL 0)
    set(_rev "")
  endif()
endif()
if(_rev)
  set(_full "${_num} (${_rev})")
else()
  set(_full "${_num}")
endif()
set(_text "#define ORF_VERSION_NUMBER \"${_num}\"\n#define ORF_VERSION_TAG \"v${_num}\"\n#define ORF_VERSION_TEXT \"${_full}\"\n")
if(EXISTS "${OUT}")
  file(READ "${OUT}" _old)
else()
  set(_old "")
endif()
if(NOT _old STREQUAL _text)
  file(WRITE "${OUT}" "${_text}")
endif()

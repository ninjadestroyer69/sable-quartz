# SPDX-License-Identifier: GPL-3.0-or-later
# The licences and notices shipped with the program: licenses/ beside rfpc.exe (platforms/pc/CMakeLists.txt) and
# app0:licenses/ in the VPK (platforms/vita/CMakeLists.txt). THIRD_PARTY_NOTICES.md lists every component; this folder
# carries, for each one linked into the program or shipped beside it, its notice and its licence's text, taken from the
# component's own files (its fetched source, the SDK's headers, zig's) or, for code kept in this repository, from
# game/third_party. Shared by both builds; each adds its own components.
#
#   rfv_license(<name> <file>)                       licenses/<name> is a copy of <file>
#   rfv_license_notes(<name> TITLE <text> [NOTE <text>]... [HEADERS <header>...])
#                                                    licenses/<name> made at configure time by cmake/notices.py: the
#                                                    title, the notes, then the notices at the top of the headers
# Both append to RFV_LICENSES, a list of name;file pairs the platform copies into licenses/.

get_filename_component(RFV_NOTICES_REPO "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
set(RFV_LICENSES)

macro(rfv_license name file)
  if(NOT EXISTS "${file}")
    message(FATAL_ERROR "a licence shipped with the program was not found: ${file}")
  endif()
  list(APPEND RFV_LICENSES "${name}" "${file}")
endmacro()

function(rfv_license_notes name)
  cmake_parse_arguments(N "" "TITLE" "NOTE;HEADERS" ${ARGN})
  set(out "${CMAKE_BINARY_DIR}/licenses/${name}")
  set(args --title "${N_TITLE}")
  foreach(n IN LISTS N_NOTE)
    list(APPEND args --note "${n}")
  endforeach()
  foreach(h IN LISTS N_HEADERS)
    if(NOT EXISTS "${h}")
      message(FATAL_ERROR "a header whose notice is shipped was not found: ${h}")
    endif()
  endforeach()
  find_package(Python3 COMPONENTS Interpreter QUIET)
  set(py python)
  if(Python3_EXECUTABLE)
    set(py "${Python3_EXECUTABLE}")
  endif()
  execute_process(COMMAND "${py}" -I "${RFV_NOTICES_REPO}/cmake/notices.py" "${out}" ${args} ${N_HEADERS}
    RESULT_VARIABLE rc)
  if(NOT rc EQUAL 0)
    message(FATAL_ERROR "cmake/notices.py could not write ${name}")
  endif()
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${RFV_NOTICES_REPO}/cmake/notices.py" ${N_HEADERS})
  set(RFV_LICENSES ${RFV_LICENSES} "${name}" "${out}" PARENT_SCOPE)
endfunction()

# What both versions ship: the program's own licence (GPL-3.0, also the text the LGPL-3.0 builds on) and its additional
# terms (NOTICE), the list of every component, and the notices of the code kept in this repository (game/third_party;
# game/simmath.c from musl).
rfv_license(Open-rFactor-LICENSE.txt "${RFV_NOTICES_REPO}/LICENSE")
rfv_license(Open-rFactor-NOTICE.txt "${RFV_NOTICES_REPO}/NOTICE")
rfv_license(THIRD_PARTY_NOTICES.md "${RFV_NOTICES_REPO}/THIRD_PARTY_NOTICES.md")
rfv_license(cgltf-LICENSE.txt "${RFV_NOTICES_REPO}/game/third_party/cgltf-LICENSE.txt")
rfv_license(dr_mp3-LICENSE.txt "${RFV_NOTICES_REPO}/game/third_party/dr_mp3-LICENSE.txt")
rfv_license(DirectXTex-LICENSE.txt "${RFV_NOTICES_REPO}/game/third_party/DirectXTex-LICENSE.txt")
rfv_license(musl-COPYRIGHT.txt "${RFV_NOTICES_REPO}/game/third_party/musl-COPYRIGHT.txt")
rfv_license(LZMA-SDK-LICENSE.txt "${RFV_NOTICES_REPO}/game/third_party/lzma/LZMA-SDK-LICENSE.txt")
rfv_license(Monocypher-LICENCE.txt "${RFV_NOTICES_REPO}/game/third_party/monocypher/monocypher-LICENCE.md")
rfv_license(stb_truetype-LICENSE.txt "${RFV_NOTICES_REPO}/game/third_party/stb_truetype-LICENSE.txt")

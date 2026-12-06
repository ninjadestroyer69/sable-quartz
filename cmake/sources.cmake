# SPDX-License-Identifier: GPL-3.0-or-later
# The port's sources in three lists, and the PC's re-simulation copy (below; PORTING "Platform layer and the port's
# choices per platform"). Read by
# platforms/vita/CMakeLists.txt and by the PC version's CMake (platforms/pc/CMakeLists.txt), so that no list is copied:
#   RFV_SOURCES_COMMON  the game and the port's own logic in standard C, the drawing's logic included: no sce* call, no
#                       vitaGL, only plat.h and gfx.h for the machine (they also compile for the PC);
#   RFV_SOURCES_VITA    the platform layer on the Vita (plat.h): the only files with sce* calls besides the drawing;
#   RFV_SOURCES_VITAGL  the rendering interface (gfx.h) over vitaGL: the only files with gl*, vgl* and GXM calls (step A2
#                       of the PC version, PORTING "Rendering interface"); the PC brings its Vulkan one instead.
# Paths are absolute, under RFV_SRC_DIR (the common code, game/, unless the includer sets it first) and RFV_VITA_SRC_DIR
# (the Vita's platform layer and vitaGL drawing, platforms/vita/src/). The videos' player (RFV_SOURCES_VIDEO, bink.c)
# needs FFmpeg's headers and libraries: ffmpeg.cmake builds them for either machine (rfv_ffmpeg).
if(NOT DEFINED RFV_SRC_DIR)
  get_filename_component(RFV_SRC_DIR "${CMAKE_CURRENT_LIST_DIR}/../game" ABSOLUTE)
endif()
if(NOT DEFINED RFV_VITA_SRC_DIR)
  get_filename_component(RFV_VITA_SRC_DIR "${CMAKE_CURRENT_LIST_DIR}/../platforms/vita/src" ABSOLUTE)
endif()

# The choices of the port's table (port.h) that are types, so made by the build: the definitions the PC's build gives
# the common sources (the Vita's gives none). MB_DOUBLE: the multibody's reals in double, as the game
# (PORT_MULTIBODY_FLOAT 0 on the PC, mbody.h); PHYS_DOUBLE: the rest of the player's car and the free objects in double
# where the game keeps double (PORT_PLAYER_FLOAT 0 on the PC, simreal.h); AI_EVAL_DOUBLE: the float expressions of
# physics.c and ai.c evaluated in double and rounded where stored, as the game's x87 at 53 bits (PORT_AI_FLOAT_EVAL 0
# on the PC).
set(RFV_DEFINITIONS_PC MB_DOUBLE PHYS_DOUBLE AI_EVAL_DOUBLE)

set(RFV_SOURCES_COMMON
  ${RFV_SRC_DIR}/common.c
  ${RFV_SRC_DIR}/port.c
  ${RFV_SRC_DIR}/prof.c
  ${RFV_SRC_DIR}/jobs.c
  ${RFV_SRC_DIR}/fsutil.c
  ${RFV_SRC_DIR}/modfs.c
  ${RFV_SRC_DIR}/modarc.c
  ${RFV_SRC_DIR}/stocklist.c
  ${RFV_SRC_DIR}/stocklist_names.c
  ${RFV_SRC_DIR}/simthread.c
  ${RFV_SRC_DIR}/mas.c
  ${RFV_SRC_DIR}/matreg.c
  ${RFV_SRC_DIR}/vidstats.c
  ${RFV_SRC_DIR}/osc.c
  ${RFV_SRC_DIR}/lang.c
  ${RFV_SRC_DIR}/image.c
  ${RFV_SRC_DIR}/d3dxdxt.c
  ${RFV_SRC_DIR}/d3dxdxt.h
  ${RFV_SRC_DIR}/d3dxdxt_core.h
  ${RFV_SRC_DIR}/jpeg.c
  ${RFV_SRC_DIR}/png.c
  ${RFV_SRC_DIR}/menu.c
  ${RFV_SRC_DIR}/content.c
  ${RFV_SRC_DIR}/gmt.c
  ${RFV_SRC_DIR}/gmtcrypt.c
  ${RFV_SRC_DIR}/hat.c
  ${RFV_SRC_DIR}/vehrefs.c
  ${RFV_SRC_DIR}/rfm.c
  ${RFV_SRC_DIR}/career.c
  ${RFV_SRC_DIR}/season.c
  ${RFV_SRC_DIR}/opponents.c
  ${RFV_SRC_DIR}/profile.c
  ${RFV_SRC_DIR}/credits.c
  ${RFV_SRC_DIR}/apps.c
  ${RFV_SRC_DIR}/ui.c
  ${RFV_SRC_DIR}/display.c
  ${RFV_SRC_DIR}/intro.c
  ${RFV_SRC_DIR}/loadbar.c
  ${RFV_SRC_DIR}/movie.c
  ${RFV_SRC_DIR}/settings.c
  ${RFV_SRC_DIR}/objects.c
  ${RFV_SRC_DIR}/deform.c
  ${RFV_SRC_DIR}/soft.c
  ${RFV_SRC_DIR}/physics.c
  ${RFV_SRC_DIR}/upfile.c
  ${RFV_SRC_DIR}/mbody.c
  ${RFV_SRC_DIR}/simmath.c
  ${RFV_SRC_DIR}/ai.c
  ${RFV_SRC_DIR}/garage.c
  ${RFV_SRC_DIR}/controls.c
  ${RFV_SRC_DIR}/stepin.c
  ${RFV_SRC_DIR}/shot.c
  ${RFV_SRC_DIR}/ffb.c
  ${RFV_SRC_DIR}/ffbmodel.c
  ${RFV_SRC_DIR}/padsteer.c
  ${RFV_SRC_DIR}/ffbrec.c
  ${RFV_SRC_DIR}/steerfile.c
  ${RFV_SRC_DIR}/steering.c
  ${RFV_SRC_DIR}/wiperfile.c
  ${RFV_SRC_DIR}/carlist.c
  ${RFV_SRC_DIR}/cartree.c
  ${RFV_SRC_DIR}/inputtest.c
  ${RFV_SRC_DIR}/race.c
  ${RFV_SRC_DIR}/rearview.c
  ${RFV_SRC_DIR}/results.c
  ${RFV_SRC_DIR}/weather.c
  ${RFV_SRC_DIR}/water.c
  ${RFV_SRC_DIR}/weather_fx.c
  ${RFV_SRC_DIR}/sky.c
  ${RFV_SRC_DIR}/grade.c
  ${RFV_SRC_DIR}/splash.c
  ${RFV_SRC_DIR}/rainfx.c
  ${RFV_SRC_DIR}/rainfx_expo.c
  ${RFV_SRC_DIR}/rainfx_car.c
  ${RFV_SRC_DIR}/rainfx_maps.c
  ${RFV_SRC_DIR}/rainfx_glass.c
  ${RFV_SRC_DIR}/rainfx_lens.c
  ${RFV_SRC_DIR}/rainfx_drips.c
  ${RFV_SRC_DIR}/vfx.c
  ${RFV_SRC_DIR}/replay.c
  ${RFV_SRC_DIR}/nethash.c
  ${RFV_SRC_DIR}/netauth.c
  ${RFV_SRC_DIR}/netdl.c
  ${RFV_SRC_DIR}/srvnote.c
  ${RFV_SRC_DIR}/srvcopy.c
  ${RFV_SRC_DIR}/netflow.c
  ${RFV_SRC_DIR}/netwire.c
  ${RFV_SRC_DIR}/netzip.c
  ${RFV_SRC_DIR}/netarc.c
  ${RFV_SRC_DIR}/netsvm.c
  ${RFV_SRC_DIR}/porttext.c
  ${RFV_SRC_DIR}/netdht.c
  ${RFV_SRC_DIR}/netfind.c
  ${RFV_SRC_DIR}/netgate.c
  ${RFV_SRC_DIR}/netproto.c
  ${RFV_SRC_DIR}/netrel.c
  ${RFV_SRC_DIR}/netcar.c
  ${RFV_SRC_DIR}/netcheat.c
  ${RFV_SRC_DIR}/netrpwin.c
  ${RFV_SRC_DIR}/netreplay.c
  ${RFV_SRC_DIR}/net.c
  ${RFV_SRC_DIR}/studio.c
  ${RFV_SRC_DIR}/hud.c
  ${RFV_SRC_DIR}/sndfmt.c
  ${RFV_SRC_DIR}/audio.c
  ${RFV_SRC_DIR}/sound.c
  ${RFV_SRC_DIR}/spotter.c
  ${RFV_SRC_DIR}/theme.c
  ${RFV_SRC_DIR}/theme_api.c
  ${RFV_SRC_DIR}/themefont.c
  ${RFV_SRC_DIR}/themestore.c
  ${RFV_SRC_DIR}/third_party/stb_truetype.c
  ${RFV_SRC_DIR}/third_party/dr_mp3.c
  ${RFV_SRC_DIR}/third_party/cgltf.c
  ${RFV_SRC_DIR}/third_party/monocypher/monocypher.c
  ${RFV_SRC_DIR}/third_party/monocypher/monocypher-ed25519.c
  ${RFV_SRC_DIR}/third_party/lzma/7zArcIn.c
  ${RFV_SRC_DIR}/third_party/lzma/7zBuf.c
  ${RFV_SRC_DIR}/third_party/lzma/7zCrc.c
  ${RFV_SRC_DIR}/third_party/lzma/7zCrcOpt.c
  ${RFV_SRC_DIR}/third_party/lzma/7zDec.c
  ${RFV_SRC_DIR}/third_party/lzma/7zStream.c
  ${RFV_SRC_DIR}/third_party/lzma/Bcj2.c
  ${RFV_SRC_DIR}/third_party/lzma/Bra.c
  ${RFV_SRC_DIR}/third_party/lzma/Bra86.c
  ${RFV_SRC_DIR}/third_party/lzma/BraIA64.c
  ${RFV_SRC_DIR}/third_party/lzma/CpuArch.c
  ${RFV_SRC_DIR}/third_party/lzma/Delta.c
  ${RFV_SRC_DIR}/third_party/lzma/Lzma2Dec.c
  ${RFV_SRC_DIR}/third_party/lzma/LzmaDec.c
  ${RFV_SRC_DIR}/main.c
  ${RFV_SRC_DIR}/nav.c
  ${RFV_SRC_DIR}/menumouse.c
  ${RFV_SRC_DIR}/uikeys.c
  ${RFV_SRC_DIR}/textinput.c
  ${RFV_SRC_DIR}/trace.c
  ${RFV_SRC_DIR}/occl.c
  ${RFV_SRC_DIR}/texcache.c
  ${RFV_SRC_DIR}/glview.c
  ${RFV_SRC_DIR}/shaders.c
  ${RFV_SRC_DIR}/asm.c
  ${RFV_SRC_DIR}/hlsl.c
  ${RFV_SRC_DIR}/particles.c
  ${RFV_SRC_DIR}/lights.c
  ${RFV_SRC_DIR}/shadows.c
  ${RFV_SRC_DIR}/omni.c
  ${RFV_SRC_DIR}/cockpit.c
  ${RFV_SRC_DIR}/texanim.c
  ${RFV_SRC_DIR}/pylon.c
  ${RFV_SRC_DIR}/camera.c
  ${RFV_SRC_DIR}/drone.c
  ${RFV_SRC_DIR}/cinema.c
  ${RFV_SRC_DIR}/kiosk.c
  ${RFV_SRC_DIR}/track.c
  ${RFV_SRC_DIR}/spin.c
  ${RFV_SRC_DIR}/crew.c
)

# The re-simulation's copy of the player's physics (physics.c and mbody.c compiled again, their names renamed:
# physrp_names.h), which the server's judge runs (netreplay.c; docs/MULTIPLAYER.md, "Cheating: the re-simulation"): the
# PC's only, with RFV_DEFINITIONS_RESIM, which tells netreplay.c it is there. The Vita never hosts (~MP Cheat Checks 0)
# and keeps the memory its code and tables would take (2.2 MiB); its recorder answers a server's asks all the same.
set(RFV_SOURCES_RESIM
  ${RFV_SRC_DIR}/physrp.c
  ${RFV_SRC_DIR}/physrp_mb.c
)
set(RFV_DEFINITIONS_RESIM RFV_RESIM_COPY)

# Car Tool (game/cartool.h; docs/CAR_TOOL.md): a closed program of Open-rFactor's releases, cartool.exe beside rfpc.exe,
# opened by the launcher (the author's decision of 5 December 2026). rfpc.exe, in the working repository too, and the
# Vita link its public piece (RFV_SOURCES_CARTOOL_PUBLIC: the interface main.c calls, Car Tool absent, said once in the
# log at +cartool or +wipertool); the PC's build makes cartool.exe of the engine's objects and Car Tool's own files
# (RFV_SOURCES_CARTOOL) where they are (platforms/pc/CMakeLists.txt).
# The game's Bink videos: bink.c reads them with FFmpeg (LGPL 2.1), for rfpc.exe and the Vita (RFV_SOURCES_VIDEO);
# cartool.exe and dedicated.exe, closed, link bink_none.c instead (RFV_SOURCES_VIDEO_NONE): they carry no FFmpeg and
# play no video, which Car Tool's studio never shows and the dedicated program never plays (docs/RELEASING.md).
set(RFV_SOURCES_VIDEO
  ${RFV_SRC_DIR}/bink.c
)
set(RFV_SOURCES_VIDEO_NONE
  ${RFV_SRC_DIR}/bink_none.c
)
set(RFV_SOURCES_CARTOOL_PUBLIC
  ${RFV_SRC_DIR}/cartool_public.c
)

# The dedicated server (game/dedicated.h; docs/MULTIPLAYER.md, "Step 5: the dedicated server, a closed program"): a
# closed program of Open-rFactor's releases, dedicated.exe beside rfpc.exe, which the launcher's Dedicated server page
# starts (the author's decision of 5 December 2026). rfpc.exe, in the working repository too, Car Tool and the Vita link
# its public piece (RFV_SOURCES_DEDICATED_PUBLIC: the interface main.c and net.c call, the dedicated server absent: the
# game's word +dedicated answered in the log and a box); the PC's build makes dedicated.exe of the engine's objects, its
# own files (RFV_SOURCES_DEDICATED) and its window (platforms/pc/CMakeLists.txt) where they are, without FFmpeg
# (RFV_SOURCES_VIDEO_NONE: it plays no video). The engine keeps what a server without a car of its own is and what a
# player's game needs of a dedicated server (net.c, race.c, apps.c).
set(RFV_SOURCES_DEDICATED_PUBLIC
  ${RFV_SRC_DIR}/dedicated_public.c
)

set(RFV_SOURCES_VITA
  ${RFV_VITA_SRC_DIR}/plat_vita.c
  ${RFV_VITA_SRC_DIR}/plat_vita_fs.c
)

set(RFV_SOURCES_VITAGL
  ${RFV_VITA_SRC_DIR}/gfx_vitagl.c
  ${RFV_VITA_SRC_DIR}/gfx_vitagl_prog.c
)

# The catalogue's cache (content.c) is keyed with its own sources (build_id.cmake): what reads the VEH, GDB, HDV and
# GEN files and stamps them, the mod archives' layer (modfs.c, modarc.c: an archive's names and dates in the listings),
# and the platform's file layer, whose listings of folders give the dates (the Vita's here;
# the PC passes its own: build_id.cmake's CATALOG_PLATFORM).
set(RFV_CATALOG_COMMON
  ${RFV_SRC_DIR}/content.c
  ${RFV_SRC_DIR}/content.h
  ${RFV_SRC_DIR}/vehrefs.c
  ${RFV_SRC_DIR}/vehrefs.h
  ${RFV_SRC_DIR}/fsutil.c
  ${RFV_SRC_DIR}/fsutil.h
  ${RFV_SRC_DIR}/modfs.c
  ${RFV_SRC_DIR}/modarc.c
)
# The multiplayer's network identity (docs/MULTIPLAYER.md, "The decisions": the version and a hash of the code that
# touches the simulation and of the simulation-changing port choices; build_id.cmake's RFV_NET_ID): two builds whose
# simulation could differ never race together. The protocol's own files are in it too.
set(RFV_NET_IDENTITY
  ${RFV_SRC_DIR}/physics.c
  ${RFV_SRC_DIR}/physics.h
  ${RFV_SRC_DIR}/mbody.c
  ${RFV_SRC_DIR}/mbody.h
  ${RFV_SRC_DIR}/simmath.c
  ${RFV_SRC_DIR}/simmath.h
  ${RFV_SRC_DIR}/simreal.h
  ${RFV_SRC_DIR}/simeval.h
  ${RFV_SRC_DIR}/simeval_end.h
  ${RFV_SRC_DIR}/ai.c
  ${RFV_SRC_DIR}/ai.h
  ${RFV_SRC_DIR}/weather.c
  ${RFV_SRC_DIR}/water.c
  ${RFV_SRC_DIR}/objects.c
  ${RFV_SRC_DIR}/deform.c
  ${RFV_SRC_DIR}/soft.c
  ${RFV_SRC_DIR}/upfile.c
  ${RFV_SRC_DIR}/port.c
  ${RFV_SRC_DIR}/port.h
  ${RFV_SRC_DIR}/netproto.c
  ${RFV_SRC_DIR}/netproto.h
  ${RFV_SRC_DIR}/netrel.c
  ${RFV_SRC_DIR}/netcar.c
  ${RFV_SRC_DIR}/physrp.c
  ${RFV_SRC_DIR}/physrp_mb.c
  ${RFV_SRC_DIR}/physrp.h
  ${RFV_SRC_DIR}/physrp_names.h
  ${RFV_SRC_DIR}/physrp_keys.h
  ${RFV_SRC_DIR}/netrpwin.c
  ${RFV_SRC_DIR}/netrpwin.h
  ${RFV_SRC_DIR}/netreplay.c
)
set(RFV_CATALOG_VITA
  ${RFV_VITA_SRC_DIR}/plat_vita_fs.c
)
# D3DX's encoder sets the rounding mode around its loops (d3dxdxt.c): no float folded or moved as if it never changed.
if(NOT CMAKE_SCRIPT_MODE_FILE)
  set_source_files_properties("${RFV_SRC_DIR}/d3dxdxt.c" PROPERTIES COMPILE_OPTIONS "-frounding-math")
endif()

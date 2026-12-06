/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

/* Included first in every file of the common code (game/) on the PC, by the compiler (-include,
   platforms/pc/CMakeLists.txt), never by the PC's own files (docs/PORTING_PC.md, "The PC platform layer
   (`src/platform`)").

   fopen and gzopen: the common code opens a few files through the C library rather than plat_open (replay.c's
   recorder and .Vcr files, the test pictures of cockpit.c and occl.c, autotest.txt), all under the port's own folder.
   Their paths are UTF-8, as every path of the port: they are opened by their UTF-16 form (_wfopen, gzopen_w;
   plat_pc_fs.c), which the C library's fopen, reading the system's code page, would not do. */

#include <stdio.h>
#include <stdlib.h>

FILE *rfpc_fopen(const char *path, const char *mode);
#define fopen rfpc_fopen

/* zlib.h is included after this file: its prototype of gzopen becomes rfpc_gzopen's (same arguments, gzFile result),
   defined in plat_pc_fs.c, which calls zlib's own. */
#define gzopen rfpc_gzopen

/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Compat shim when reusing PC vulkan/platform code on Android/Termux. */
#pragma once
#include <stdint.h>
#include <string.h>
#include <strings.h>
#include <stdlib.h>
#include <stdio.h>
#include <stdarg.h>
#include <ctype.h>
#include <math.h>
#include <errno.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <dirent.h>
#include <time.h>
#include <pthread.h>
#include <limits.h>

#ifndef MAX_PATH
#define MAX_PATH PATH_MAX
#endif
#ifndef _stricmp
#define _stricmp strcasecmp
#endif
#ifndef _strnicmp
#define _strnicmp strncasecmp
#endif
#ifndef _snprintf
#define _snprintf snprintf
#endif
#ifndef _wfopen
static inline FILE *_wfopen(const void *p, const void *m) { (void)p; (void)m; return NULL; }
#endif

/* windows types sometimes leak */
typedef void* HWND;
typedef unsigned long DWORD;
typedef int BOOL;
#define TRUE 1
#define FALSE 0

/* for vk_core win32 includes we will guard in source patch; this is fallback */

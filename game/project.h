/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

/* The project's mention, as the licence's additional terms ask (NOTICE, section 7(b) and (c); docs/PORTING_PC.md, "The
   version and the project's mention"): every machine's log names it at its start (main.c), and the launcher's page
   "About" shows it. A modified version keeps PROJECT_MENTION and PROJECT_URL and puts its own name in
   PROJECT_MODIFIED (for example "MyFork, modified by someone"), so that its log says it is a modified version. */
#define PROJECT_NAME "Open-rFactor"
#define PROJECT_AUTHOR "retromodding90"
#define PROJECT_MENTION PROJECT_NAME ", by " PROJECT_AUTHOR
#define PROJECT_URL "https://github.com/retromodding90/Open-rFactor"
#define PROJECT_LICENCE "GPL-3.0-or-later, with the additional terms of its NOTICE"
/* Empty: the original. */
#define PROJECT_MODIFIED ""

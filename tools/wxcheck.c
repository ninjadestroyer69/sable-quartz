/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The weather's mode 4 on a weather file, with the port's own weather.c (port tool, not shipped; PORTING "Small
   systems of the game", tools). It replaces the local m4test of the weather work: the session's block read from the
   file (its steps), the start, then ten minutes of 1/60 s frames with the session clock at 0.

   Build (Git Bash, from the repository; the harness's flags):
     python -m ziglang cc -O1 -ffp-contract=off -DPHYS_HARNESS -I game tools/wxcheck.c game/weather.c
         game/simmath.c game/common.c -o wxcheck.exe
   Run: wxcheck.exe <...weather.txt> [session 0..7, 7 by default]
   A file of the game or of the port (UserData\<track>weather.txt, as the game writes it). */
#include "weather.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(int argc, char **argv) {
    static char txt[1 << 20];
    FILE *f;
    size_t n;
    WeatherSetup su;
    int s = argc > 2 ? atoi(argv[2]) : 7, k;
    if (argc < 2 || !(f = fopen(argv[1], "rb"))) {
        fprintf(stderr, "usage: wxcheck <weather.txt> [session]\n");
        return 1;
    }
    n = fread(txt, 1, sizeof(txt) - 1, f);
    txt[n] = 0;
    fclose(f);
    memset(&su, 0, sizeof(su));
    su.have_block = weather_text_block(txt, s, &su.block);
    printf("block %d: %d, conditions %.3f air %.2f track %.2f, %d steps\n", s, su.have_block, su.block.cond, su.block.air,
           su.block.track, su.block.nsteps);
    for (k = 0; k < su.block.nsteps; k++) {
        printf("  step %.0f s conditions %.3f air %.2f\n", su.block.step[k].t, su.block.step[k].cond, su.block.step[k].air);
    }
    su.mode = 4;
    su.start = 14 * 3600.0;
    su.scale = 5;
    su.session = s;
    weather_restart(&su);
    printf("start air %.2f track %.2f\n", weather_air(), weather_track());
    for (k = 1; k <= 60 * 600; k++) {
        weather_frame(1.0f / 60.0f, 0.0, 13);
        if (k % 3600 == 0) printf("  %d s (session clock 0) air %.2f track %.2f\n", k / 60, weather_air(), weather_track());
    }
    return 0;
}

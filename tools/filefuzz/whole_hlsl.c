/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The fuzz target of a mod's HLSL shaders (hlsl_read: the conditionals of its defines, the globals, the registers, the
   inputs and outputs, the port's entries around the mod's), hlsl.c itself built into tools/filefuzz; its vertex and
   pixel shader texts are the input (filefuzz's shaders_read_file). */
#include "../../game/hlsl.c"

int ff_hlsl(void) {
    static char defs[] = "#define FUZZ 1\n";
    ShDef d;
    HlslShader *s;
    memset(&d, 0, sizeof(d));
    str_copy(d.name, sizeof(d.name), "Fuzz");
    str_copy(d.vs_entry, sizeof(d.vs_entry), "vs_main");
    str_copy(d.ps_entry, sizeof(d.ps_entry), "ps_main");
    str_copy(d.vs_file, sizeof(d.vs_file), "fuzz.vsh");
    str_copy(d.ps_file, sizeof(d.ps_file), "fuzz.psh");
    d.vs_hlsl = d.ps_hlsl = 1;
    d.vs_defs = d.ps_defs = defs;
    s = hlsl_read(&d);
    if (s) hlsl_free(s);
    return s != 0;
}

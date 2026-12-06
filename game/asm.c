/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "asm.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* Direct3D's shader assembler (vs.1.1, ps.1.1 to ps.1.4) as HLSL text: see asm.h. The translation is written from the
   instruction set's documented behaviour; each instruction becomes statements on float4 values. */

typedef struct Out {
    char *p;
    size_t n, cap;
} Out;

static void put(Out *o, const char *fmt, ...) {
    va_list ap;
    int k;
    if (o->n + 512 > o->cap) {
        o->cap = o->cap ? o->cap * 2 : 8192;
        o->p = xrealloc(o->p, o->cap);
    }
    va_start(ap, fmt);
    k = vsnprintf(o->p + o->n, o->cap - o->n, fmt, ap);
    va_end(ap);
    if (k > 0) o->n += (size_t)k < o->cap - o->n ? (size_t)k : o->cap - o->n - 1;
}

typedef struct Asm {
    int pixel, minor;            /* ps.1.<minor> / vs.1.1 */
    Out body;
    int tc_used[8];              /* pixel: TEXCOORDn read */
    int tc_w[8];                 /* pixel: TEXCOORDn's w read (texm3x3vspec) */
    int sampler_used[8];
    int sampler_3d[8];           /* sampled with three coordinates */
    int color_used[2];
    int def_k[96];               /* a def gave the constant its value */
    float def_v[96][4];
    int max_c;                   /* highest constant named + 1 */
    char dcl[16][24];            /* vertex: the input's semantic */
    int vin_used[16];            /* vertex: the input read */
    int out_used[16];            /* vertex: 0 oPos, 1 oD0, 2 oD1, 3..10 oT0..7, 11 oFog, 12 oPts */
    int m3_reg, m3_n;            /* texm3x2 / texm3x3 in progress: their first register and the dots so far */
    const int8_t *stype;
    char err[160];
} Asm;

static const char *k_sem[] = {"position", "blendweight", "blendindices", "normal", "psize", "texcoord", "tangent", "binormal", "tessfactor",
                              "color", "fog", "depth", "sample"};
static const char *k_hsem[] = {"POSITION", "BLENDWEIGHT", "BLENDINDICES", "NORMAL", "PSIZE", "TEXCOORD", "TANGENT", "BINORMAL", "TESSFACTOR",
                               "COLOR", "FOG", "DEPTH", "SAMPLE"};

static int fail(Asm *a, const char *fmt, ...) {
    va_list ap;
    if (a->err[0]) return 0;
    va_start(ap, fmt);
    vsnprintf(a->err, sizeof(a->err), fmt, ap);
    va_end(ap);
    return 0;
}

/* ---- operands ---- */

typedef struct Operand {
    char reg;        /* r t v c a o (vertex outputs), 0 none */
    int index;       /* register number; -1 with a0 relative: c[a0.x + index] */
    int rel;         /* c[a0.x + n] */
    char oname[8];   /* vertex output: oPos, oD0, oT3, oFog, oPts */
    char swz[5];     /* xyzw form, 4 components */
    int mask;        /* destination write mask, bits x y z w */
    int neg, invert, bias, bx2, x2, dz, dw;
} Operand;

static int swz_comp(char c) {
    switch (c) {
    case 'x': case 'r': return 0;
    case 'y': case 'g': return 1;
    case 'z': case 'b': return 2;
    case 'w': case 'a': return 3;
    default: return -1;
    }
}

static int parse_operand(Asm *a, const char *s, Operand *op, int dest) {
    const char *p = s;
    char name[32];
    size_t k = 0;
    memset(op, 0, sizeof(*op));
    strcpy(op->swz, "xyzw");
    op->mask = 15;
    while (*p == ' ' || *p == '\t') p++;
    if (p[0] == '-') {
        op->neg = 1;
        p++;
    }
    if (p[0] == '1' && p[1] == '-') {
        op->invert = 1;
        p += 2;
    }
    while (*p == ' ' || *p == '\t') p++;
    while (*p && (isalnum((unsigned char)*p)) && k + 1 < sizeof(name)) name[k++] = (char)tolower((unsigned char)*p++);
    name[k] = 0;
    if (!k) return fail(a, "operand '%s' not understood", s);
    if (name[0] == 'o' && !a->pixel) {
        static const char *const outs[] = {"opos", "od0", "od1", "ot0", "ot1", "ot2", "ot3", "ot4", "ot5", "ot6", "ot7", "ofog", "opts"};
        static const char *const hl[] = {"oPos", "oD0", "oD1", "oT0", "oT1", "oT2", "oT3", "oT4", "oT5", "oT6", "oT7", "oFog", "oPts"};
        size_t i;
        for (i = 0; i < sizeof(outs) / sizeof(outs[0]); i++) {
            if (strcmp(name, outs[i]) == 0) {
                op->reg = 'o';
                op->index = (int)i;
                str_copy(op->oname, sizeof(op->oname), hl[i]);
                a->out_used[i] = 1;
                break;
            }
        }
        if (!op->reg) return fail(a, "register '%s' not understood", name);
    } else if (strcmp(name, "c") == 0 && *p == '[') {
        /* c[a0.x + n] */
        const char *q = strchr(p, ']');
        const char *plus = strchr(p, '+');
        if (!q) return fail(a, "operand '%s' not understood", s);
        op->reg = 'c';
        op->rel = 1;
        op->index = plus && plus < q ? atoi(plus + 1) : 0;
        p = q + 1;
    } else if (strchr("rtvca", name[0]) && isdigit((unsigned char)name[1])) {
        op->reg = name[0];
        op->index = atoi(name + 1);
    } else {
        return fail(a, "register '%s' not understood", name);
    }
    if (op->reg == 'c' && !op->rel && op->index + 1 > a->max_c) a->max_c = op->index + 1;
    /* source modifiers, then the selector or the mask */
    while (*p == '_') {
        char m[8];
        size_t j = 0;
        p++;
        while (*p && isalnum((unsigned char)*p) && j + 1 < sizeof(m)) m[j++] = (char)tolower((unsigned char)*p++);
        m[j] = 0;
        if (strcmp(m, "bias") == 0) op->bias = 1;
        else if (strcmp(m, "bx2") == 0) op->bx2 = 1;
        else if (strcmp(m, "x2") == 0) op->x2 = 1;
        else if (strcmp(m, "dz") == 0 || strcmp(m, "db") == 0) op->dz = 1;
        else if (strcmp(m, "dw") == 0 || strcmp(m, "da") == 0) op->dw = 1;
        else return fail(a, "source modifier _%s not understood", m);
    }
    if (*p == '.') {
        char c[5];
        int n = 0, i;
        p++;
        while (*p && swz_comp((char)tolower((unsigned char)*p)) >= 0 && n < 4) c[n++] = (char)tolower((unsigned char)*p++);
        if (!n) return fail(a, "selector of '%s' not understood", s);
        if (dest) {
            op->mask = 0;
            for (i = 0; i < n; i++) op->mask |= 1 << swz_comp(c[i]);
        } else {
            for (i = 0; i < 4; i++) op->swz[i] = "xyzw"[swz_comp(c[i < n ? i : n - 1])];
        }
    }
    return 1;
}

/* A source operand's value as a float4 expression. */
static void source(Asm *a, const Operand *op, char *out, size_t cap) {
    char base[64];
    switch (op->reg) {
    case 'r': snprintf(base, sizeof(base), "r%d", op->index); break;
    case 't': snprintf(base, sizeof(base), "t%d", op->index); break;
    case 'v':
        if (a->pixel) {
            snprintf(base, sizeof(base), "v%d", op->index);
            if (op->index < 2) a->color_used[op->index] = 1;
        } else {
            snprintf(base, sizeof(base), "v%d", op->index);
            if (op->index >= 0 && op->index < 16) a->vin_used[op->index] = 1;
        }
        break;
    case 'c':
        if (op->rel) snprintf(base, sizeof(base), "C[(int)a0.x + %d]", op->index);
        else if (op->index < 96 && a->def_k[op->index]) snprintf(base, sizeof(base), "k%d", op->index);
        else if (a->pixel) snprintf(base, sizeof(base), "clamp(C[%d], -1.0, 1.0)", op->index);
        else snprintf(base, sizeof(base), "C[%d]", op->index);
        break;
    case 'a': snprintf(base, sizeof(base), "a0"); break;
    case 'o': snprintf(base, sizeof(base), op->index >= 11 ? "float4(o.%s, 0.0, 0.0, 0.0)" : "o.%s", op->oname); break;
    default: snprintf(base, sizeof(base), "float4(0.0, 0.0, 0.0, 0.0)"); break;
    }
    {
        char v[160];
        if (strcmp(op->swz, "xyzw") == 0) snprintf(v, sizeof(v), "%s", base);
        else snprintf(v, sizeof(v), "(%s).%s", base, op->swz);
        if (op->bias) snprintf(base, sizeof(base), "%s", "");
        if (op->bx2) {
            char w[200];
            snprintf(w, sizeof(w), "(%s * 2.0 - 1.0)", v);
            str_copy(v, sizeof(v), w);
        } else if (op->bias) {
            char w[200];
            snprintf(w, sizeof(w), "(%s - 0.5)", v);
            str_copy(v, sizeof(v), w);
        } else if (op->x2) {
            char w[200];
            snprintf(w, sizeof(w), "(%s * 2.0)", v);
            str_copy(v, sizeof(v), w);
        }
        if (op->invert) {
            char w[200];
            snprintf(w, sizeof(w), "(1.0 - %s)", v);
            str_copy(v, sizeof(v), w);
        }
        if (op->neg) snprintf(out, cap, "(-%s)", v);
        else snprintf(out, cap, "%s", v);
    }
}

/* The destination's name and its write: dst.mask = (value).mask. */
static void dest_write(Asm *a, const Operand *d, const char *value, const char *mods) {
    char name[40], m[5];
    int i, n = 0;
    for (i = 0; i < 4; i++) {
        if (d->mask & (1 << i)) m[n++] = "xyzw"[i];
    }
    m[n] = 0;
    switch (d->reg) {
    case 'r': snprintf(name, sizeof(name), "r%d", d->index); break;
    case 't': snprintf(name, sizeof(name), "t%d", d->index); break;
    case 'a': snprintf(name, sizeof(name), "a0"); break;
    case 'o': snprintf(name, sizeof(name), "o.%s", d->oname); break;
    default:
        fail(a, "destination register not writable");
        return;
    }
    if (d->reg == 'a') {
        /* vs.1.1: the address register takes the value floored. */
        put(&a->body, " a0 = floor(%s);\n", value);
        return;
    }
    if (d->reg == 'o' && d->index >= 11) {
        put(&a->body, " %s = (%s%s).x;\n", name, value, mods);
        return;
    }
    if (n == 4) put(&a->body, " %s = %s%s;\n", name, value, mods);
    else put(&a->body, " %s.%s = (%s%s).%s;\n", name, m, value, mods, m);
}

/* ---- textures (pixel) ---- */

static void sample(Asm *a, int stage, const char *coords3, char *out, size_t cap) {
    int cube = a->stype && stage < 8 && (a->stype[stage] == 11 || a->stype[stage] == 4);
    if (stage < 0 || stage > 7) stage = 0;
    a->sampler_used[stage] = 1;
    if (cube) {
        a->sampler_3d[stage] = 1;
        snprintf(out, cap, "texCUBE(s%d, (%s).xyz)", stage, coords3);
    } else {
        snprintf(out, cap, "tex2D(s%d, (%s).xy)", stage, coords3);
    }
}

static const char *tc(Asm *a, int n) {
    static char buf[4][24];
    static int k;
    char *b = buf[k++ & 3];
    if (n < 0 || n > 7) n = 0;
    a->tc_used[n] = 1;
    snprintf(b, 24, "In.T%d", n);
    return b;
}

/* ---- one instruction ---- */

static int split_operands(char *s, char ops[6][96]) {
    int n = 0;
    char *p = s;
    while (*p && n < 6) {
        size_t k = 0;
        int depth = 0;
        while (*p == ' ' || *p == '\t') p++;
        while (*p && (depth || *p != ',') && k + 1 < 96) {
            if (*p == '[') depth++;
            if (*p == ']') depth--;
            ops[n][k++] = *p++;
        }
        while (k > 0 && (ops[n][k - 1] == ' ' || ops[n][k - 1] == '\t')) k--;
        ops[n][k] = 0;
        if (k) n++;
        if (*p == ',') p++;
    }
    return n;
}

static int instruction(Asm *a, const char *op0, char ops[6][96], int nops) {
    char op[32], mods[64] = "", src[4][200], v[600];
    Operand d, s[4];
    int i, sat = 0;
    const char *u;
    float scale = 1.0f;
    str_copy(op, sizeof(op), op0);
    for (i = 0; op[i]; i++) op[i] = (char)tolower((unsigned char)op[i]);
    if (strncmp(op, "dcl", 3) != 0) {
        /* instruction modifiers: _sat and the result's scale */
        char *m = strchr(op, '_');
        if (m) {
            char rest[32], *tok;
            str_copy(rest, sizeof(rest), m + 1);
            *m = 0;
            for (tok = strtok(rest, "_"); tok; tok = strtok(0, "_")) {
                if (strcmp(tok, "sat") == 0) sat = 1;
                else if (strcmp(tok, "x2") == 0) scale = 2.0f;
                else if (strcmp(tok, "x4") == 0) scale = 4.0f;
                else if (strcmp(tok, "x8") == 0) scale = 8.0f;
                else if (strcmp(tok, "d2") == 0) scale = 0.5f;
                else if (strcmp(tok, "d4") == 0) scale = 0.25f;
                else if (strcmp(tok, "d8") == 0) scale = 0.125f;
                else if (strcmp(tok, "pp") == 0) {
                    /* partial precision: none on the port's machines */
                } else return fail(a, "instruction modifier _%s not understood", tok);
            }
        }
    }
    if (scale != 1.0f) snprintf(mods, sizeof(mods), " * %.4f", (double)scale);
    if (strcmp(op, "nop") == 0 || strcmp(op, "phase") == 0) return 1;
    if (strcmp(op, "def") == 0) {
        Operand c;
        if (nops < 5 || !parse_operand(a, ops[0], &c, 1) || c.reg != 'c' || c.index < 0 || c.index >= 96) return fail(a, "def not understood");
        a->def_k[c.index] = 1;
        for (i = 0; i < 4; i++) a->def_v[c.index][i] = (float)atof(ops[i + 1]);
        return 1;
    }
    if (strncmp(op, "dcl", 3) == 0) {
        /* dcl_<usage>[n] vN (vertex) / dcl tN (ps 2.0, not here) */
        Operand r;
        char usage[24];
        size_t j;
        int idx = 0, found = -1;
        if (a->pixel) return 1;
        if (nops < 1 || !parse_operand(a, ops[0], &r, 1) || r.reg != 'v' || r.index < 0 || r.index > 15) return fail(a, "dcl not understood");
        str_copy(usage, sizeof(usage), op[3] == '_' ? op + 4 : "position");
        j = strlen(usage);
        while (j > 0 && isdigit((unsigned char)usage[j - 1])) j--;
        if (usage[j]) idx = atoi(usage + j);
        usage[j] = 0;
        for (j = 0; j < sizeof(k_sem) / sizeof(k_sem[0]); j++) {
            if (strcmp(usage, k_sem[j]) == 0) found = (int)j;
        }
        if (found < 0) return fail(a, "dcl usage %s not understood", usage);
        snprintf(a->dcl[r.index], sizeof(a->dcl[0]), "%s%d", k_hsem[found], idx);
        return 1;
    }
    if (nops < 1) return fail(a, "%s without operands", op);
    if (!parse_operand(a, ops[0], &d, 1)) return 0;
    for (i = 1; i < nops && i < 5; i++) {
        if (!parse_operand(a, ops[i], &s[i - 1], 0)) return 0;
        source(a, &s[i - 1], src[i - 1], sizeof(src[0]));
    }
    /* ---- texture addressing (pixel 1.1 to 1.3, and 1.4's texld / texcrd) ---- */
    if (a->pixel) {
        char c3[200], smp[260];
        int n = d.index;
        if (strcmp(op, "tex") == 0 || (strcmp(op, "texld") == 0 && a->minor < 4)) {
            sample(a, n, tc(a, n), smp, sizeof(smp));
            put(&a->body, " t%d = %s;\n", n, smp);
            return 1;
        }
        if (strcmp(op, "texld") == 0) {
            /* ps.1.4: texld rN, tM / rM, the sampler of stage N. */
            if (nops < 2) return fail(a, "texld without source");
            if (s[0].reg == 't') snprintf(c3, sizeof(c3), "%s", tc(a, s[0].index));
            else source(a, &s[0], c3, sizeof(c3));
            if (s[0].dz) {
                char w[240];
                snprintf(w, sizeof(w), "((%s) / (%s).z)", c3, c3);
                str_copy(c3, sizeof(c3), w);
            } else if (s[0].dw) {
                char w[240];
                snprintf(w, sizeof(w), "((%s) / (%s).w)", c3, c3);
                str_copy(c3, sizeof(c3), w);
            }
            sample(a, n, c3, smp, sizeof(smp));
            dest_write(a, &d, smp, "");
            return 1;
        }
        if (strcmp(op, "texcrd") == 0) {
            if (nops < 2 || s[0].reg != 't') return fail(a, "texcrd not understood");
            snprintf(v, sizeof(v), "float4((%s).xyz, 1.0)", tc(a, s[0].index));
            dest_write(a, &d, v, "");
            return 1;
        }
        if (strcmp(op, "texcoord") == 0) {
            put(&a->body, " t%d = float4(saturate(%s.xyz), 1.0);\n", n, tc(a, n));
            return 1;
        }
        if (strcmp(op, "texkill") == 0) {
            if (d.reg == 't') put(&a->body, " clip(%s.xyz);\n", tc(a, n));
            else put(&a->body, " clip(r%d.xyz);\n", n);
            return 1;
        }
        if (strcmp(op, "texreg2ar") == 0 || strcmp(op, "texreg2gb") == 0 || strcmp(op, "texreg2rgb") == 0) {
            snprintf(c3, sizeof(c3), op[7] == 'a' ? "float4((%s).a, (%s).r, 0.0, 0.0)" : op[7] == 'g' ? "float4((%s).g, (%s).b, 0.0, 0.0)" :
                                                                                       "float4((%s).rgb, 0.0)%s",
                     src[0], op[7] == 'r' ? "" : src[0]);
            if (op[7] == 'r') {
                a->sampler_3d[n] = 1;
                snprintf(c3, sizeof(c3), "float4((%s).rgb, 0.0)", src[0]);
            }
            sample(a, n, c3, smp, sizeof(smp));
            put(&a->body, " t%d = %s;\n", n, smp);
            return 1;
        }
        if (strcmp(op, "texdp3") == 0 || strcmp(op, "texdp3tex") == 0) {
            snprintf(c3, sizeof(c3), "dot(%s.xyz, (%s).xyz)", tc(a, n), src[0]);
            if (op[6] == 't') {
                char c2[260];
                snprintf(c2, sizeof(c2), "float4(%s, 0.0, 0.0, 0.0)", c3);
                sample(a, n, c2, smp, sizeof(smp));
                put(&a->body, " t%d = %s;\n", n, smp);
            } else {
                put(&a->body, " t%d = %s.xxxx;\n", n, c3);
            }
            return 1;
        }
        if (strcmp(op, "texm3x2pad") == 0 || strcmp(op, "texm3x3pad") == 0) {
            if (a->m3_n == 0) a->m3_reg = n;
            put(&a->body, " float m3_%d = dot(%s.xyz, (%s).xyz);\n", a->m3_n, tc(a, n), src[0]);
            a->m3_n++;
            return 1;
        }
        if (strcmp(op, "texm3x2tex") == 0 || strcmp(op, "texm3x2depth") == 0) {
            if (op[7] == 'd') return fail(a, "texm3x2depth is not translated");
            put(&a->body, " float m3_%d = dot(%s.xyz, (%s).xyz);\n", a->m3_n, tc(a, n), src[0]);
            snprintf(c3, sizeof(c3), "float4(m3_0, m3_1, 0.0, 0.0)");
            sample(a, n, c3, smp, sizeof(smp));
            put(&a->body, " t%d = %s;\n", n, smp);
            a->m3_n = 0;
            return 1;
        }
        if (strncmp(op, "texm3x3", 7) == 0) {
            const char *kind = op + 7;
            put(&a->body, " float m3_%d = dot(%s.xyz, (%s).xyz);\n", a->m3_n, tc(a, n), src[0]);
            if (!*kind) {
                put(&a->body, " t%d = float4(m3_0, m3_1, m3_2, 1.0);\n", n);
            } else if (strcmp(kind, "tex") == 0) {
                a->sampler_3d[n] = 1;
                sample(a, n, "float4(m3_0, m3_1, m3_2, 0.0)", smp, sizeof(smp));
                put(&a->body, " t%d = %s;\n", n, smp);
            } else if (strcmp(kind, "spec") == 0 || strcmp(kind, "vspec") == 0) {
                /* The eye: a constant (spec) or the w of the three coordinates (vspec); R = 2 N (N.E) / (N.N) - E. */
                char e[200];
                if (kind[0] == 's') {
                    if (nops < 3) return fail(a, "texm3x3spec without its eye");
                    snprintf(e, sizeof(e), "(%s).xyz", src[1]);
                } else {
                    int r0 = a->m3_reg;
                    a->tc_w[r0] = a->tc_w[r0 + 1] = a->tc_w[n] = 1;
                    snprintf(e, sizeof(e), "float3(%s.w, %s.w, %s.w)", tc(a, r0), tc(a, r0 + 1), tc(a, n));
                }
                put(&a->body, " {\n  float3 nn = float3(m3_0, m3_1, m3_2), ee = %s;\n  float4 rr = float4(2.0 * nn * dot(nn, ee) / dot(nn, nn) - ee, 0.0);\n", e);
                a->sampler_3d[n] = 1;
                sample(a, n, "rr", smp, sizeof(smp));
                put(&a->body, "  t%d = %s;\n }\n", n, smp);
            } else {
                return fail(a, "%s is not translated", op);
            }
            a->m3_n = 0;
            return 1;
        }
        if (strncmp(op, "texbem", 6) == 0 || strcmp(op, "bem") == 0)
            return fail(a, "%s is not translated (the stage's bump matrix is not a register the game fills)", op);
    }
    /* ---- arithmetic ---- */
    {
        const char *A = src[0], *B = src[1], *Cc = src[2];
        int scalar_rep = 0;
        char m[160];
        snprintf(m, sizeof(m), "%s", mods);
        if (strcmp(op, "mov") == 0) snprintf(v, sizeof(v), "%s", A);
        else if (strcmp(op, "add") == 0) snprintf(v, sizeof(v), "(%s + %s)", A, B);
        else if (strcmp(op, "sub") == 0) snprintf(v, sizeof(v), "(%s - %s)", A, B);
        else if (strcmp(op, "mul") == 0) snprintf(v, sizeof(v), "(%s * %s)", A, B);
        else if (strcmp(op, "mad") == 0) snprintf(v, sizeof(v), "(%s * %s + %s)", A, B, Cc);
        else if (strcmp(op, "lrp") == 0) snprintf(v, sizeof(v), "lerp(%s, %s, %s)", Cc, B, A);
        else if (strcmp(op, "dp3") == 0) snprintf(v, sizeof(v), "dot((%s).xyz, (%s).xyz).xxxx", A, B);
        else if (strcmp(op, "dp4") == 0) snprintf(v, sizeof(v), "dot(%s, %s).xxxx", A, B);
        else if (strcmp(op, "cnd") == 0) {
            /* ps.1.1-1.3: the condition is r0.a; ps.1.4: per component; > 0.5 picks the second operand. */
            if (a->minor < 4) snprintf(v, sizeof(v), "lerp(%s, %s, step((%s).w, 0.5))", B, Cc, A);
            else snprintf(v, sizeof(v), "lerp(%s, %s, step(%s, 0.5))", B, Cc, A);
        } else if (strcmp(op, "cmp") == 0) snprintf(v, sizeof(v), "lerp(%s, %s, step(0.0, %s))", Cc, B, A);
        else if (strcmp(op, "min") == 0) snprintf(v, sizeof(v), "min(%s, %s)", A, B);
        else if (strcmp(op, "max") == 0) snprintf(v, sizeof(v), "max(%s, %s)", A, B);
        else if (strcmp(op, "slt") == 0) snprintf(v, sizeof(v), "(1.0 - step(%s, %s))", B, A);
        else if (strcmp(op, "sge") == 0) snprintf(v, sizeof(v), "step(%s, %s)", B, A);
        else if (strcmp(op, "frc") == 0) snprintf(v, sizeof(v), "frac(%s)", A);
        else if (strcmp(op, "rcp") == 0) {
            snprintf(v, sizeof(v), "(1.0 / (%s).w).xxxx", A);
            scalar_rep = 1;
        } else if (strcmp(op, "rsq") == 0) {
            snprintf(v, sizeof(v), "(1.0 / sqrt(abs((%s).w))).xxxx", A);
            scalar_rep = 1;
        } else if (strcmp(op, "exp") == 0 || strcmp(op, "expp") == 0) {
            snprintf(v, sizeof(v), "exp2((%s).w).xxxx", A);
            scalar_rep = 1;
        } else if (strcmp(op, "log") == 0 || strcmp(op, "logp") == 0) {
            snprintf(v, sizeof(v), "log2(abs((%s).w)).xxxx", A);
            scalar_rep = 1;
        } else if (strcmp(op, "lit") == 0) {
            snprintf(v, sizeof(v),
                     "float4(1.0, max((%s).x, 0.0), (%s).x > 0.0 ? exp2(clamp((%s).w, -128.0, 128.0) * log2(max((%s).y, 1e-30))) : 0.0, 1.0)", A, A,
                     A, A);
        } else if (strcmp(op, "dst") == 0) snprintf(v, sizeof(v), "float4(1.0, (%s).y * (%s).y, (%s).z, (%s).w)", A, B, A, B);
        else if (op[0] == 'm' && op[2] == 'x' && isdigit((unsigned char)op[1]) && isdigit((unsigned char)op[3])) {
            /* mAxB: B rows (constants s1, s1 + 1, ...) of A components each. */
            int na = op[1] - '0', nb = op[3] - '0', r;
            char row[6][120];
            if (s[1].reg != 'c') return fail(a, "%s with a matrix not in the constants", op);
            for (r = 0; r < nb && r < 4; r++) {
                Operand rr = s[1];
                char e[160];
                rr.index += r;
                if (!rr.rel && rr.index + 1 > a->max_c) a->max_c = rr.index + 1;
                strcpy(rr.swz, "xyzw");
                source(a, &rr, e, sizeof(e));
                if (na == 4) snprintf(row[r], sizeof(row[r]), "dot(%s, %s)", A, e);
                else snprintf(row[r], sizeof(row[r]), "dot((%s).xyz, (%s).xyz)", A, e);
            }
            for (; r < 4; r++) snprintf(row[r], sizeof(row[r]), "0.0");
            snprintf(v, sizeof(v), "float4(%s, %s, %s, %s)", row[0], row[1], row[2], row[3]);
        } else {
            return fail(a, "instruction %s is not translated", op);
        }
        (void)scalar_rep;
        if (sat) {
            char w[700];
            snprintf(w, sizeof(w), "saturate(%s%s)", v, m);
            dest_write(a, &d, w, "");
        } else {
            dest_write(a, &d, v, m);
        }
        (void)u;
    }
    return 1;
}

/* ---- the text ---- */

char *asm_to_hlsl(const char *text, const char *entry, const int8_t stage_type[8], char *err, size_t errcap) {
    Asm *a = xmalloc(sizeof(Asm));
    Out o = {0};
    const char *p = text;
    char line[512];
    int i, have_version = 0;
    memset(a, 0, sizeof(*a));
    a->stype = stage_type;
    while (*p && !a->err[0]) {
        size_t n = 0;
        char *q, *c;
        while (*p && *p != '\n' && n + 1 < sizeof(line)) line[n++] = *p++;
        while (*p && *p != '\n') p++;
        if (*p) p++;
        line[n] = 0;
        /* comments: // and ; */
        if ((c = strstr(line, "//")) != 0) *c = 0;
        if ((c = strchr(line, ';')) != 0) *c = 0;
        q = str_trim(line);
        if (!*q || *q == '#') continue;
        if (!have_version) {
            char v[16];
            size_t k = 0;
            while (q[k] && !isspace((unsigned char)q[k]) && k + 1 < sizeof(v)) {
                v[k] = (char)tolower((unsigned char)q[k]);
                k++;
            }
            v[k] = 0;
            if ((v[0] == 'p' || v[0] == 'v') && v[1] == 's' && (v[2] == '.' || v[2] == '_') && v[3] == '1') {
                a->pixel = v[0] == 'p';
                a->minor = v[5] - '0';
                if (!a->pixel && a->minor != 1) fail(a, "vertex shader version %s is not translated", v);
                if (a->pixel && (a->minor < 0 || a->minor > 4)) fail(a, "pixel shader version %s is not translated", v);
                have_version = 1;
                continue;
            }
            fail(a, "no shader version before '%s'", q);
            break;
        }
        {
            char opname[32], ops[6][96];
            size_t k = 0;
            int nops;
            if (*q == '+') q = str_trim(q + 1); /* co-issued: run after the one before (they may not depend on it) */
            while (*q && !isspace((unsigned char)*q) && k + 1 < sizeof(opname)) opname[k++] = *q++;
            opname[k] = 0;
            nops = split_operands(q, ops);
            instruction(a, opname, ops, nops);
        }
    }
    if (!a->err[0] && !have_version) fail(a, "no shader version");
    if (a->err[0]) {
        str_copy(err, errcap, a->err);
        free(a->body.p);
        free(a);
        return 0;
    }
    /* the declarations */
    if (a->pixel) {
        put(&o, "float4 C[8] : register(c0);\n");
        for (i = 0; i < 8; i++) {
            if (!a->sampler_used[i]) continue;
            if (a->sampler_3d[i] || (stage_type && (stage_type[i] == 11 || stage_type[i] == 4))) put(&o, "samplerCUBE s%d : register(s%d);\n", i, i);
            else put(&o, "sampler2D s%d : register(s%d);\n", i, i);
        }
        {
            int any = 0;
            for (i = 0; i < 2; i++) any |= a->color_used[i];
            for (i = 0; i < 8; i++) any |= a->tc_used[i];
            if (any) {
                put(&o, "struct ASM_PS_IN {\n");
                for (i = 0; i < 2; i++) {
                    if (a->color_used[i]) put(&o, " float4 v%d : COLOR%d;\n", i, i);
                }
                for (i = 0; i < 8; i++) {
                    if (a->tc_used[i]) put(&o, " float4 T%d : TEXCOORD%d;\n", i, i);
                }
                put(&o, "};\nfloat4 %s(ASM_PS_IN In) : COLOR0\n{\n", entry);
            } else {
                put(&o, "float4 %s() : COLOR0\n{\n", entry);
            }
        }
        put(&o, " float4 r0 = float4(0.0, 0.0, 0.0, 0.0), r1 = r0, r2 = r0, r3 = r0, r4 = r0, r5 = r0;\n"
                " float4 t0 = r0, t1 = r0, t2 = r0, t3 = r0, t4 = r0, t5 = r0;\n");
        for (i = 0; i < 2; i++) {
            if (a->color_used[i]) put(&o, " float4 v%d = saturate(In.v%d);\n", i, i);
        }
    } else {
        /* The inputs, as the entry's parameters (the mods' path binds them by their semantic): by their dcl, else at
           DirectX 8's fixed places. */
        static const char *const k_dx8[16] = {"POSITION0", "BLENDWEIGHT0", "BLENDINDICES0", "NORMAL0", "PSIZE0", "COLOR0", "COLOR1", "TEXCOORD0",
                                              "TEXCOORD1", "TEXCOORD2", "TEXCOORD3", "TEXCOORD4", "TEXCOORD5", "TEXCOORD6", "TEXCOORD7", "TANGENT0"};
        int any_dcl = 0, j, first = 1;
        for (j = 0; j < 16; j++) any_dcl |= a->dcl[j][0] != 0;
        put(&o, "float4 C[96] : register(c0);\n");
        put(&o, "struct ASM_VS_OUT {\n float4 oPos : POSITION;\n");
        if (a->out_used[1]) put(&o, " float4 oD0 : COLOR0;\n");
        if (a->out_used[2]) put(&o, " float4 oD1 : COLOR1;\n");
        for (i = 0; i < 8; i++) {
            if (a->out_used[3 + i]) put(&o, " float4 oT%d : TEXCOORD%d;\n", i, i);
        }
        if (a->out_used[11]) put(&o, " float oFog : FOG;\n");
        if (a->out_used[12]) put(&o, " float oPts : PSIZE;\n");
        put(&o, "};\n");
        put(&o, "ASM_VS_OUT %s(", entry);
        for (i = 0; i < 16; i++) {
            const char *sem = any_dcl ? a->dcl[i] : k_dx8[i];
            if (!(any_dcl ? a->dcl[i][0] != 0 : a->vin_used[i])) continue;
            put(&o, "%sfloat4 v%d : %s", first ? "" : ", ", i, sem);
            first = 0;
        }
        put(&o, ")\n{\n ASM_VS_OUT o = (ASM_VS_OUT)0;\n");
        put(&o, " float4 r0 = float4(0.0, 0.0, 0.0, 0.0), r1 = r0, r2 = r0, r3 = r0, r4 = r0, r5 = r0, r6 = r0, r7 = r0, r8 = r0, r9 = r0, r10 = r0, r11 = r0;\n"
                " float4 a0 = r0;\n");
    }
    for (i = 0; i < 96; i++) {
        if (a->def_k[i]) put(&o, " float4 k%d = float4(%.9g, %.9g, %.9g, %.9g);\n", i, (double)a->def_v[i][0], (double)a->def_v[i][1],
                             (double)a->def_v[i][2], (double)a->def_v[i][3]);
    }
    put(&o, "%s", a->body.p ? a->body.p : "");
    put(&o, a->pixel ? " return r0;\n}\n" : " return o;\n}\n");
    free(a->body.p);
    free(a);
    return o.p;
}

/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "hlsl.h"
#include "asm.h"
#include "omni.h"

#include "glview.h"
#include "port.h"
#include "shaders.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/*
 * A mod's DX9 shader (HLSL 2.0 .VSH / .PSH named by its GFX block), read and analysed in common code (hlsl.h). Nothing
 * of the shader is kept in the port: the player's files are read when a material asks for the shader. The analysis
 * finds what every backend needs to translate it (gfx_vitagl_prog.c: CG for the console's compiler; the PC: glslang):
 *  - the conditionals resolved with the GFX Define=(NAME, value) lines, the integer registers made constants;
 *  - each global "type name : register(cN)" of either stage, which the port fills by register with what the game puts
 *    there (spec_shaders 13.2), and each "sampler2D s : register(sN)", which reads stage N of the material's level on
 *    unit N;
 *  - the vertex entry's inputs, bound by their semantic to the port's arrays (POSITION, NORMAL, COLOR0, TEXCOORD0-3,
 *    TANGENT, BINORMAL);
 *  - the port's entries around the mod's: the alpha test and the fixed fog Direct3D applies after the pixel shader,
 *    and (PORT_MOD_DEPTH_VERTEX) a pixel shader's depth given to the vertices.
 * The register values for each draw are computed here too (hlsl_modelview, hlsl_material).
 */

int hlsl_ident_char(char c) {
    return isalnum((unsigned char)c) || c == '_';
}

/* Registers a type spans as a shader constant. */
static int type_regs(const char *type) {
    if (strstr(type, "4x4") || strstr(type, "3x4")) return 4;
    if (strstr(type, "4x3") || strstr(type, "3x3")) return 3;
    return 1;
}

static int semantic_attr(const char *sem) {
    char s[24];
    size_t i;
    for (i = 0; sem[i] && i + 1 < sizeof(s); i++) s[i] = (char)toupper((unsigned char)sem[i]);
    s[i] = 0;
    if (strcmp(s, "POSITION") == 0 || strcmp(s, "POSITION0") == 0) return 0;
    if (strcmp(s, "NORMAL") == 0 || strcmp(s, "NORMAL0") == 0) return 1;
    if (strcmp(s, "COLOR") == 0 || strcmp(s, "COLOR0") == 0) return 2;
    if (strncmp(s, "TEXCOORD", 8) == 0) {
        int n = s[8] ? atoi(s + 8) : 0;
        return n >= 0 && n < 4 ? 3 + n : -1;
    }
    if (strncmp(s, "TANGENT", 7) == 0) return 7;
    if (strncmp(s, "BINORMAL", 8) == 0) return 8;
    return -1;
}

int hlsl_global(const char *line, HlslGlobal *g) {
    const char *s = line, *colon, *r;
    int k = 0;
    memset(g, 0, sizeof(*g));
    g->count = 1;
    while (*s == ' ' || *s == '\t') s++;
    if (strncmp(s, "static", 6) == 0 || strncmp(s, "struct", 6) == 0) return 0;
    colon = strchr(s, ':');
    r = colon ? strstr(colon, "register") : 0;
    if (!r) return 0;
    r = strchr(r, '(');
    if (!r) return 0;
    r++;
    while (*r == ' ') r++;
    g->kind = (char)tolower((unsigned char)*r);
    if (g->kind != 'c' && g->kind != 's') return 0;
    g->reg = atoi(r + 1);
    if (strncmp(s, "const", 5) == 0 && !hlsl_ident_char(s[5])) s += 5;
    while (*s == ' ' || *s == '\t') s++;
    while (*s && !isspace((unsigned char)*s) && k + 1 < (int)sizeof(g->type)) g->type[k++] = *s++;
    g->type[k] = 0;
    while (*s == ' ' || *s == '\t') s++;
    k = 0;
    while (hlsl_ident_char(*s) && k + 1 < (int)sizeof(g->name)) g->name[k++] = *s++;
    g->name[k] = 0;
    if (!g->type[0] || !g->name[0]) return 0;
    if (*s == '[') g->count = atoi(s + 1);
    if (g->count < 1) g->count = 1;
    return 1;
}

void hlsl_inputs(char *text, const char *entry, void (*fn)(void *ctx, const char *name, const char *sem, char *colon, char *end), void *ctx) {
    char *at = text;
    size_t elen = strlen(entry);
    while ((at = strstr(at, entry)) != 0) {
        char *q = at + elen, *end;
        if ((at > text && hlsl_ident_char(at[-1])) || hlsl_ident_char(*q)) {
            at = q;
            continue;
        }
        while (*q == ' ' || *q == '\t' || *q == '\r' || *q == '\n') q++;
        if (*q != '(') {
            at = q;
            continue;
        }
        end = strchr(q, ')');
        if (!end) return;
        /* each parameter */
        {
            char *param = q + 1;
            while (param < end) {
                char *comma = param, *colon;
                while (comma < end && *comma != ',') comma++;
                colon = param;
                while (colon < comma && *colon != ':') colon++;
                if (colon < comma) {
                    char sem[24], name[48];
                    char *n1 = colon, *n0;
                    int k = 0, out = 0;
                    char *w;
                    for (w = param; w < colon; w++) {
                        if ((strncmp(w, "out", 3) == 0 || strncmp(w, "inout", 5) == 0) && (w == param || !hlsl_ident_char(w[-1]))) out = 1;
                        if (strncmp(w, "uniform", 7) == 0 && (w == param || !hlsl_ident_char(w[-1]))) out = 1;
                    }
                    while (n1 > param && !hlsl_ident_char(n1[-1])) n1--;
                    n0 = n1;
                    while (n0 > param && hlsl_ident_char(n0[-1])) n0--;
                    if (!out && n1 - n0 > 0 && n1 - n0 < (int)sizeof(name)) {
                        char *sp = colon + 1;
                        memcpy(name, n0, (size_t)(n1 - n0));
                        name[n1 - n0] = 0;
                        while (sp < comma && (*sp == ' ' || *sp == '\t')) sp++;
                        while (sp < comma && hlsl_ident_char(*sp) && k + 1 < (int)sizeof(sem)) sem[k++] = *sp++;
                        sem[k] = 0;
                        fn(ctx, name, sem, colon, comma);
                    }
                }
                param = comma + 1;
            }
        }
        at = end;
    }
}

/* An input recorded with the port's array its semantic names. */
static void record_input(void *ctx, const char *name, const char *sem, char *colon, char *end) {
    HlslShader *s = ctx;
    (void)colon;
    (void)end;
    if (s->attrs < 16) {
        str_copy(s->attr_name[s->attrs], sizeof(s->attr_name[0]), name);
        s->attr_index[s->attrs] = semantic_attr(sem);
        s->attrs++;
    }
}

/* The register constants of one stage: the globals outside any brace. */
static void record_constants(HlslShader *s, const char *text, int pixel) {
    const char *line, *next;
    int depth = 0;
    for (line = text; line && *line; line = next) {
        const char *nl = strchr(line, '\n'), *c;
        size_t n = nl ? (size_t)(nl - line + 1) : strlen(line);
        next = nl ? nl + 1 : 0;
        if (depth == 0) {
            char *tmp = xmalloc(n + 1);
            HlslGlobal g;
            int is_global;
            memcpy(tmp, line, n);
            tmp[n] = 0;
            is_global = strstr(tmp, "register") && hlsl_global(tmp, &g);
            free(tmp);
            if (is_global) {
                if (s->count < HL_CONSTS) {
                    HlslConst *k = &s->c[s->count++];
                    str_copy(k->name, sizeof(k->name), g.name);
                    k->reg = g.reg;
                    k->regs = type_regs(g.type) * g.count;
                    k->pixel = pixel;
                    k->sampler = g.kind == 's';
                    k->comps = type_regs(g.type) >= 3 ? 16 : strstr(g.type, "4") ? 4 : strstr(g.type, "3") ? 3 : strstr(g.type, "2") ? 2 : 1;
                }
                continue;
            }
        }
        for (c = line; c < line + n; c++) {
            if (*c == '{') depth++;
            else if (*c == '}') depth--;
        }
    }
}

static char *text_of(const uint8_t *data, size_t size) {
    char *t = xmalloc(size + 1);
    memcpy(t, data, size);
    t[size] = 0;
    return t;
}

/* ---- the conditionals ----
   The lines of the branches the GFX's defines leave out are blanked (the line count is kept, for the compilers'
   messages), the conditional lines too; #define lines stay for the compiler. Object-like macros only in the
   conditions (the shaders installed test NAME == n, NAME > n, ||, &&, #ifdef); anything else gives 0: the text is then
   used as read, without the port's entries. The object-like macros are also replaced in the lines kept, as the
   compiler's preprocessor does before it reads them (D3DXCompileShader): the text the analysis reads is the one the
   game compiles, its entry included when a macro names it (the SRPL and ANT blocks' "MAINFUNCTION", set by
   Define=(MAINFUNCTION, <entry>)). */

typedef struct PpMacro {
    char name[48], value[64];
    int fn;    /* a function-like macro: not evaluated, left to the compiler */
    int whole; /* its value was read whole (not cut, no line continuation): it may be replaced in the text */
} PpMacro;

typedef struct Pp {
    PpMacro m[96];
    int n, bad;
} Pp;

typedef struct PpEx {
    const Pp *pp;
    const char *p;
    int depth, bad;
} PpEx;

static const PpMacro *pp_find(const Pp *pp, const char *name) {
    int i;
    for (i = pp->n - 1; i >= 0; i--) {
        if (strcmp(pp->m[i].name, name) == 0) return &pp->m[i];
    }
    return 0;
}

static void pp_undef(Pp *pp, const char *name) {
    int i;
    for (i = 0; i < pp->n; i++) {
        if (strcmp(pp->m[i].name, name) == 0) pp->m[i].name[0] = 0;
    }
}

/* "NAME value" after #define. */
static void pp_define(Pp *pp, const char *rest) {
    PpMacro *m;
    size_t k = 0;
    while (*rest == ' ' || *rest == '\t') rest++;
    if (!hlsl_ident_char(*rest) || pp->n >= (int)(sizeof(pp->m) / sizeof(pp->m[0]))) {
        pp->bad = 1;
        return;
    }
    m = &pp->m[pp->n];
    memset(m, 0, sizeof(*m));
    while (hlsl_ident_char(*rest) && k + 1 < sizeof(m->name)) m->name[k++] = *rest++;
    m->name[k] = 0;
    pp_undef(pp, m->name);
    if (*rest == '(') m->fn = 1;
    while (*rest == ' ' || *rest == '\t') rest++;
    k = 0;
    while (*rest && *rest != '\r' && *rest != '\n' && k + 1 < sizeof(m->value)) {
        if (rest[0] == '/' && (rest[1] == '/' || rest[1] == '*')) break;
        m->value[k++] = *rest++;
    }
    m->whole = !(*rest && *rest != '\r' && *rest != '\n' && !(rest[0] == '/' && (rest[1] == '/' || rest[1] == '*')));
    while (k > 0 && (m->value[k - 1] == ' ' || m->value[k - 1] == '\t')) k--;
    if (k > 0 && m->value[k - 1] == '\\') m->whole = 0;
    m->value[k] = 0;
    pp->n++;
}

/* The output of pp_run: a text that grows. */
typedef struct PpOut {
    char *p;
    size_t n, cap;
} PpOut;

static void pp_put(PpOut *o, const char *s, size_t n) {
    if (o->n + n + 1 > o->cap) {
        size_t cap = o->cap ? o->cap * 2 : 4096;
        while (cap < o->n + n + 1) cap *= 2;
        o->p = xrealloc(o->p, cap);
        o->cap = cap;
    }
    memcpy(o->p + o->n, s, n);
    o->n += n;
    o->p[o->n] = 0;
}

/* [s, end) with its object-like macros replaced, the replacement read again without the names being replaced (the C
   preprocessor's rule); numbers, strings and comments copied as they are. *in_comment: a block comment open at the
   start, and at the end. */
static void pp_expand(const Pp *pp, const char *s, const char *end, PpOut *o, int *in_comment, const char **busy, int depth) {
    while (s < end) {
        if (*in_comment) {
            const char *c = s;
            while (c < end && !(c[0] == '*' && c + 1 < end && c[1] == '/')) c++;
            if (c < end) {
                c += 2;
                *in_comment = 0;
            }
            pp_put(o, s, (size_t)(c - s));
            s = c;
        } else if (s[0] == '/' && s + 1 < end && s[1] == '/') {
            pp_put(o, s, (size_t)(end - s));
            s = end;
        } else if (s[0] == '/' && s + 1 < end && s[1] == '*') {
            pp_put(o, s, 2);
            s += 2;
            *in_comment = 1;
        } else if (*s == '"') {
            const char *c = s + 1;
            while (c < end && *c != '"') c += c[0] == '\\' && c + 1 < end ? 2 : 1;
            if (c < end) c++;
            pp_put(o, s, (size_t)(c - s));
            s = c;
        } else if (isdigit((unsigned char)*s) || (*s == '.' && s + 1 < end && isdigit((unsigned char)s[1]))) {
            /* a number with its suffix and exponent (1.0f, 2e-3): no name inside */
            const char *c = s + 1;
            while (c < end && (hlsl_ident_char(*c) || *c == '.' || ((*c == '+' || *c == '-') && (c[-1] == 'e' || c[-1] == 'E')))) c++;
            pp_put(o, s, (size_t)(c - s));
            s = c;
        } else if (hlsl_ident_char(*s)) {
            const char *c = s;
            char name[48];
            const PpMacro *m;
            int k, painted = 0;
            while (c < end && hlsl_ident_char(*c)) c++;
            if ((size_t)(c - s) < sizeof(name)) {
                memcpy(name, s, (size_t)(c - s));
                name[c - s] = 0;
                for (k = 0; k < depth; k++) painted |= strcmp(busy[k], name) == 0;
                m = painted || depth >= 8 ? 0 : pp_find(pp, name);
                if (m && !m->fn && m->whole) {
                    int inner = 0;
                    busy[depth] = m->name;
                    pp_expand(pp, m->value, m->value + strlen(m->value), o, &inner, busy, depth + 1);
                    s = c;
                    continue;
                }
            }
            pp_put(o, s, (size_t)(c - s));
            s = c;
        } else {
            pp_put(o, s, 1);
            s++;
        }
    }
}

static long pp_or(PpEx *e);

/* The #if arithmetic wraps as the machine's two's complement does: a long's overflow is undefined in C, and a mod's text
   can reach it ("- 9999999999999999998", found by the CI's fuzzing on 4 December 2026); the smallest value divided by -1
   wraps the same way. A shader whose #if stays in range reads exactly as before. */
static long pp_wrap_add(long a, long b) {
    return (long)((unsigned long)a + (unsigned long)b);
}
static long pp_wrap_sub(long a, long b) {
    return (long)((unsigned long)a - (unsigned long)b);
}
static long pp_wrap_mul(long a, long b) {
    return (long)((unsigned long)a * (unsigned long)b);
}

static void pp_ws(PpEx *e) {
    while (*e->p == ' ' || *e->p == '\t') e->p++;
}

static long pp_primary(PpEx *e) {
    pp_ws(e);
    if (*e->p == '(') {
        long v;
        e->p++;
        v = pp_or(e);
        pp_ws(e);
        if (*e->p == ')') e->p++;
        else e->bad = 1;
        return v;
    }
    if (isdigit((unsigned char)*e->p)) {
        char *end;
        long v = strtol(e->p, &end, 0);
        if (*end == '.') {
            end++;
            while (isdigit((unsigned char)*end)) end++;
        }
        while (*end == 'f' || *end == 'F' || *end == 'u' || *end == 'U' || *end == 'l' || *end == 'L') end++;
        e->p = end;
        return v;
    }
    if (hlsl_ident_char(*e->p)) {
        char name[48];
        size_t k = 0;
        const PpMacro *m;
        while (hlsl_ident_char(*e->p)) {
            if (k + 1 < sizeof(name)) name[k++] = *e->p;
            e->p++;
        }
        name[k] = 0;
        if (strcmp(name, "defined") == 0) {
            int paren = 0;
            pp_ws(e);
            if (*e->p == '(') {
                paren = 1;
                e->p++;
                pp_ws(e);
            }
            k = 0;
            while (hlsl_ident_char(*e->p)) {
                if (k + 1 < sizeof(name)) name[k++] = *e->p;
                e->p++;
            }
            name[k] = 0;
            pp_ws(e);
            if (paren) {
                if (*e->p == ')') e->p++;
                else e->bad = 1;
            }
            return pp_find(e->pp, name) != 0;
        }
        m = pp_find(e->pp, name);
        if (!m) return 0; /* an identifier that is no macro reads 0 */
        if (m->fn || !m->value[0] || e->depth > 16) {
            e->bad = 1;
            return 0;
        }
        {
            PpEx sub;
            long v;
            sub.pp = e->pp;
            sub.p = m->value;
            sub.depth = e->depth + 1;
            sub.bad = 0;
            v = pp_or(&sub);
            pp_ws(&sub);
            if (sub.bad || *sub.p) e->bad = 1;
            return v;
        }
    }
    e->bad = 1;
    return 0;
}

static long pp_unary(PpEx *e) {
    pp_ws(e);
    if (*e->p == '!') {
        e->p++;
        return !pp_unary(e);
    }
    if (*e->p == '-') {
        e->p++;
        return pp_wrap_sub(0, pp_unary(e));
    }
    if (*e->p == '+') {
        e->p++;
        return pp_unary(e);
    }
    return pp_primary(e);
}

static long pp_mul(PpEx *e) {
    long v = pp_unary(e);
    for (;;) {
        pp_ws(e);
        if (*e->p == '*') {
            e->p++;
            v = pp_wrap_mul(v, pp_unary(e));
        } else if (*e->p == '/' && e->p[1] != '/' && e->p[1] != '*') {
            long d;
            e->p++;
            d = pp_unary(e);
            if (!d) e->bad = 1;
            else if (d == -1) v = pp_wrap_sub(0, v);
            else v /= d;
        } else if (*e->p == '%') {
            long d;
            e->p++;
            d = pp_unary(e);
            if (!d) e->bad = 1;
            else if (d == -1) v = 0;
            else v %= d;
        } else {
            return v;
        }
    }
}

static long pp_add(PpEx *e) {
    long v = pp_mul(e);
    for (;;) {
        pp_ws(e);
        if (*e->p == '+') {
            e->p++;
            v = pp_wrap_add(v, pp_mul(e));
        } else if (*e->p == '-') {
            e->p++;
            v = pp_wrap_sub(v, pp_mul(e));
        } else {
            return v;
        }
    }
}

static long pp_rel(PpEx *e) {
    long v = pp_add(e);
    for (;;) {
        pp_ws(e);
        if (e->p[0] == '<' && e->p[1] == '=') {
            e->p += 2;
            v = v <= pp_add(e);
        } else if (e->p[0] == '>' && e->p[1] == '=') {
            e->p += 2;
            v = v >= pp_add(e);
        } else if (e->p[0] == '<' && e->p[1] != '<') {
            e->p++;
            v = v < pp_add(e);
        } else if (e->p[0] == '>' && e->p[1] != '>') {
            e->p++;
            v = v > pp_add(e);
        } else {
            return v;
        }
    }
}

static long pp_eq(PpEx *e) {
    long v = pp_rel(e);
    for (;;) {
        pp_ws(e);
        if (e->p[0] == '=' && e->p[1] == '=') {
            e->p += 2;
            v = v == pp_rel(e);
        } else if (e->p[0] == '!' && e->p[1] == '=') {
            e->p += 2;
            v = v != pp_rel(e);
        } else {
            return v;
        }
    }
}

static long pp_and(PpEx *e) {
    long v = pp_eq(e);
    for (;;) {
        pp_ws(e);
        if (e->p[0] == '&' && e->p[1] == '&') {
            long r;
            e->p += 2;
            r = pp_eq(e);
            v = v && r;
        } else {
            return v;
        }
    }
}

static long pp_or(PpEx *e) {
    long v = pp_and(e);
    for (;;) {
        pp_ws(e);
        if (e->p[0] == '|' && e->p[1] == '|') {
            long r;
            e->p += 2;
            r = pp_and(e);
            v = v || r;
        } else {
            return v;
        }
    }
}

/* The value of a condition (the rest of an #if line, its comment cut). */
static int pp_condition(Pp *pp, const char *text) {
    char buf[256];
    size_t k = 0;
    PpEx e;
    long v;
    while (*text && *text != '\r' && *text != '\n' && k + 1 < sizeof(buf)) {
        if (text[0] == '/' && (text[1] == '/' || text[1] == '*')) break;
        buf[k++] = *text++;
    }
    buf[k] = 0;
    e.pp = pp;
    e.p = buf;
    e.depth = 0;
    e.bad = 0;
    v = pp_or(&e);
    pp_ws(&e);
    if (e.bad || *e.p) pp->bad = 1;
    return v != 0;
}

/* The directive of a line ("if", "define"...) and what follows it; 0 when the line is none. */
static const char *pp_directive(const char *line, const char *end, char *word, size_t cap) {
    const char *p = line;
    size_t k = 0;
    while (p < end && (*p == ' ' || *p == '\t')) p++;
    if (p >= end || *p != '#') return 0;
    p++;
    while (p < end && (*p == ' ' || *p == '\t')) p++;
    while (p < end && isalpha((unsigned char)*p)) {
        if (k + 1 < cap) word[k++] = *p;
        p++;
    }
    word[k] = 0;
    return p;
}

/* `text` with its conditionals resolved under the macros of `defs` (#define lines) and its own; 0 when a line cannot
   be evaluated. */
static char *pp_run(const char *defs, const char *text) {
    Pp *pp = xmalloc(sizeof(Pp));
    struct {
        uint8_t parent, taken, active;
    } st[32];
    int depth = 0, active = 1, in_comment = 0;
    PpOut o = {0};
    const char *busy[8];
    char *out;
    const char *line, *next;
    memset(pp, 0, sizeof(*pp));
    pp_put(&o, "", 0);
    for (line = defs; line && *line; line = next) {
        const char *nl = strchr(line, '\n'), *rest;
        char word[16];
        next = nl ? nl + 1 : 0;
        rest = pp_directive(line, nl ? nl : line + strlen(line), word, sizeof(word));
        if (rest && strcmp(word, "define") == 0) pp_define(pp, rest);
    }
    for (line = text; line && *line && !pp->bad; line = next) {
        const char *nl = strchr(line, '\n'), *end = nl ? nl : line + strlen(line), *rest = 0, *c;
        char word[16];
        int keep = active;
        next = nl ? nl + 1 : 0;
        if (!in_comment) rest = pp_directive(line, end, word, sizeof(word));
        if (rest) {
            if (strcmp(word, "if") == 0 || strcmp(word, "ifdef") == 0 || strcmp(word, "ifndef") == 0) {
                int cond = 0;
                if (depth >= 32) {
                    pp->bad = 1;
                    break;
                }
                if (active) {
                    if (word[2] == 0) {
                        cond = pp_condition(pp, rest);
                    } else {
                        char name[48];
                        size_t k = 0;
                        while (rest < end && (*rest == ' ' || *rest == '\t')) rest++;
                        while (rest < end && hlsl_ident_char(*rest)) {
                            if (k + 1 < sizeof(name)) name[k++] = *rest;
                            rest++;
                        }
                        name[k] = 0;
                        cond = pp_find(pp, name) != 0;
                        if (word[2] == 'n') cond = !cond;
                    }
                }
                st[depth].parent = (uint8_t)active;
                st[depth].taken = (uint8_t)(active && cond);
                st[depth].active = (uint8_t)(active && cond);
                active = st[depth].active;
                depth++;
                keep = 0;
            } else if (strcmp(word, "elif") == 0 || strcmp(word, "else") == 0) {
                if (!depth) {
                    pp->bad = 1;
                    break;
                }
                if (!st[depth - 1].parent || st[depth - 1].taken) {
                    active = 0;
                } else {
                    active = word[2] == 's' ? 1 : pp_condition(pp, rest);
                    if (active) st[depth - 1].taken = 1;
                }
                st[depth - 1].active = (uint8_t)active;
                keep = 0;
            } else if (strcmp(word, "endif") == 0) {
                if (!depth) {
                    pp->bad = 1;
                    break;
                }
                depth--;
                active = st[depth].parent;
                keep = 0;
            } else if (active && strcmp(word, "define") == 0) {
                pp_define(pp, rest);
            } else if (active && strcmp(word, "undef") == 0) {
                char name[48];
                size_t k = 0;
                while (rest < end && (*rest == ' ' || *rest == '\t')) rest++;
                while (rest < end && hlsl_ident_char(*rest)) {
                    if (k + 1 < sizeof(name)) name[k++] = *rest;
                    rest++;
                }
                name[k] = 0;
                pp_undef(pp, name);
            }
        }
        if (keep && !rest) {
            /* a line of code: its macros replaced (a block comment that runs over the line's end is followed: its
               lines are no directives) */
            pp_expand(pp, line, end, &o, &in_comment, busy, 0);
        } else if (keep) {
            /* a directive kept for the compiler (#define, #pragma), as written */
            pp_put(&o, line, (size_t)(end - line));
            for (c = line; c < end; c++) {
                if (in_comment) {
                    if (c[0] == '*' && c + 1 < end && c[1] == '/') {
                        in_comment = 0;
                        c++;
                    }
                } else if (c[0] == '/' && c + 1 < end && c[1] == '/') {
                    break;
                } else if (c[0] == '/' && c + 1 < end && c[1] == '*') {
                    in_comment = 1;
                    c++;
                }
            }
        }
        if (nl) pp_put(&o, "\n", 1);
    }
    out = o.p;
    if (pp->bad || depth) {
        free(out);
        out = 0;
    }
    free(pp);
    return out;
}

/* ---- the structs and the entry of a text whose conditionals are resolved ---- */

typedef struct HMember {
    char type[24], name[48], sem[24];
} HMember;

typedef struct HStruct {
    char name[48];
    HMember m[40];
    int n;
} HStruct;

typedef struct HParam {
    char type[48], name[48], sem[24];
    int out;
} HParam;

typedef struct HEntry {
    char ret[48], ret_sem[24];
    HParam p[20];
    int np;
    const char *par0, *par1; /* the parameter list as written, between its parentheses */
} HEntry;

typedef struct HParse {
    HStruct st[24];
    int nst;
} HParse;

static const char *h_skip(const char *p) {
    for (;;) {
        while (*p && isspace((unsigned char)*p)) p++;
        if (p[0] == '/' && p[1] == '/') {
            while (*p && *p != '\n') p++;
        } else if (p[0] == '/' && p[1] == '*') {
            const char *e = strstr(p + 2, "*/");
            p = e ? e + 2 : p + strlen(p);
        } else if (p[0] == '#') {
            while (*p && *p != '\n') p++;
        } else {
            return p;
        }
    }
}

static const char *h_ident(const char *p, char *out, size_t cap) {
    size_t k = 0;
    while (hlsl_ident_char(*p)) {
        if (k + 1 < cap) out[k++] = *p;
        p++;
    }
    out[k] = 0;
    return p;
}

/* "[qualifiers] type name [n] [: SEM]" in [a, b). */
static void h_decl(const char *a, const char *b, char *type, size_t tcap, char *name, size_t ncap, char *sem, size_t scap, int *out) {
    char tok[12][48];
    int n = 0, i, colon = -1, first = 0, end;
    const char *p = a;
    type[0] = name[0] = sem[0] = 0;
    if (out) *out = 0;
    while (p < b && n < 12) {
        p = h_skip(p);
        if (p >= b) break;
        if (hlsl_ident_char(*p)) {
            p = h_ident(p, tok[n], sizeof(tok[0]));
            n++;
        } else if (*p == ':') {
            colon = n;
            p++;
        } else if (*p == '[') {
            while (p < b && *p != ']') p++;
            if (p < b) p++;
        } else {
            p++;
        }
    }
    if (colon >= 0 && colon < n) str_copy(sem, scap, tok[colon]);
    end = colon >= 0 ? colon : n;
    for (i = 0; i < end; i++) {
        if (strcmp(tok[i], "in") == 0 || strcmp(tok[i], "uniform") == 0 || strcmp(tok[i], "const") == 0 || strcmp(tok[i], "static") == 0) {
            first = i + 1;
        } else if (strcmp(tok[i], "out") == 0 || strcmp(tok[i], "inout") == 0) {
            if (out) *out = 1;
            first = i + 1;
        }
    }
    if (end - first >= 2) {
        str_copy(type, tcap, tok[first]);
        str_copy(name, ncap, tok[end - 1]);
    }
}

static void h_structs(const char *text, HParse *ps) {
    const char *p = text;
    ps->nst = 0;
    while ((p = strstr(p, "struct")) != 0) {
        const char *q;
        HStruct *s;
        if ((p > text && hlsl_ident_char(p[-1])) || hlsl_ident_char(p[6])) {
            p += 6;
            continue;
        }
        q = h_skip(p + 6);
        if (!hlsl_ident_char(*q) || ps->nst >= (int)(sizeof(ps->st) / sizeof(ps->st[0]))) {
            p += 6;
            continue;
        }
        s = &ps->st[ps->nst];
        memset(s, 0, sizeof(*s));
        q = h_ident(q, s->name, sizeof(s->name));
        q = h_skip(q);
        if (*q != '{') {
            p = q;
            continue;
        }
        q = h_skip(q + 1);
        while (*q && *q != '}') {
            const char *e = strchr(q, ';'), *close = strchr(q, '}');
            if (!e || (close && close < e)) break;
            if (s->n < (int)(sizeof(s->m) / sizeof(s->m[0]))) {
                HMember *m = &s->m[s->n];
                h_decl(q, e, m->type, sizeof(m->type), m->name, sizeof(m->name), m->sem, sizeof(m->sem), 0);
                if (m->name[0]) s->n++;
            }
            q = h_skip(e + 1);
        }
        ps->nst++;
        p = q;
    }
}

static const HStruct *h_struct(const HParse *ps, const char *name) {
    int i;
    for (i = 0; i < ps->nst; i++) {
        if (strcmp(ps->st[i].name, name) == 0) return &ps->st[i];
    }
    return 0;
}

/* 1 when sem is `base` or `base`0 (COLOR and COLOR0), whatever the case. */
static int h_sem(const char *sem, const char *base) {
    size_t n = strlen(base);
    return strncasecmp(sem, base, n) == 0 && (!sem[n] || (sem[n] == '0' && !sem[n + 1]));
}

static const HMember *h_member(const HStruct *s, const char *sem) {
    int i;
    for (i = 0; s && i < s->n; i++) {
        if (h_sem(s->m[i].sem, sem)) return &s->m[i];
    }
    return 0;
}

/* The definition of `entry`: its return type, its parameters. */
static int h_entry(const char *text, const char *entry, HEntry *e) {
    const char *p = text;
    size_t el = strlen(entry);
    memset(e, 0, sizeof(*e));
    while ((p = strstr(p, entry)) != 0) {
        const char *open, *close, *q, *r, *a;
        int depth = 0;
        if ((p > text && hlsl_ident_char(p[-1])) || hlsl_ident_char(p[el])) {
            p += el;
            continue;
        }
        open = h_skip(p + el);
        if (*open != '(') {
            p += el;
            continue;
        }
        for (close = open; *close; close++) {
            if (*close == '(') depth++;
            else if (*close == ')' && --depth == 0) break;
        }
        if (!*close) return 0;
        q = h_skip(close + 1);
        e->ret_sem[0] = 0;
        if (*q == ':') {
            q = h_ident(h_skip(q + 1), e->ret_sem, sizeof(e->ret_sem));
            q = h_skip(q);
        }
        if (*q != '{') {
            p = close;
            continue;
        }
        r = p;
        while (r > text && isspace((unsigned char)r[-1])) r--;
        {
            const char *t1 = r;
            while (r > text && hlsl_ident_char(r[-1])) r--;
            if (t1 == r || (size_t)(t1 - r) >= sizeof(e->ret)) return 0;
            memcpy(e->ret, r, (size_t)(t1 - r));
            e->ret[t1 - r] = 0;
        }
        e->par0 = open + 1;
        e->par1 = close;
        for (a = open + 1; a < close && e->np < (int)(sizeof(e->p) / sizeof(e->p[0]));) {
            const char *c = a;
            HParam *pa = &e->p[e->np];
            while (c < close && *c != ',') c++;
            h_decl(a, c, pa->type, sizeof(pa->type), pa->name, sizeof(pa->name), pa->sem, sizeof(pa->sem), &pa->out);
            if (pa->name[0]) e->np++;
            a = c + 1;
        }
        return 1;
    }
    return 0;
}

/* The parameters' names, comma separated (the call of the entry from the port's). */
static void h_args(const HEntry *e, char *out, size_t cap) {
    int i;
    size_t n = 0;
    out[0] = 0;
    for (i = 0; i < e->np; i++) n += (size_t)snprintf(out + n, n < cap ? cap - n : 0, "%s%s", i ? ", " : "", e->p[i].name);
}

/* ---- the integer and boolean registers ----
   "type name : register(iN);" (a global) made "static const type name = value;": i0 as the game sets it in a scene
   without omni lights, (0, 0, 1, 0) (spec_shaders 13.2); any other 0. An array is left to the backend. */
static char *int_registers(char *text, int vertex) {
    size_t cap = strlen(text) + 1024, n = 0;
    char *out = xmalloc(cap);
    const char *line, *next;
    int depth = 0;
    for (line = text; line && *line; line = next) {
        const char *nl = strchr(line, '\n'), *end = nl ? nl : line + strlen(line), *c, *reg = 0;
        size_t len = (size_t)(end - line) + (nl ? 1 : 0);
        next = nl ? nl + 1 : 0;
        if (depth == 0) {
            for (c = line; c + 8 < end; c++) {
                if (strncmp(c, "register", 8) == 0 && (c == line || !hlsl_ident_char(c[-1]))) {
                    const char *q = c + 8;
                    while (q < end && (*q == ' ' || *q == '\t')) q++;
                    if (q < end && *q == '(') {
                        q++;
                        while (q < end && (*q == ' ' || *q == '\t')) q++;
                        if (q < end && (*q == 'i' || *q == 'I' || *q == 'b' || *q == 'B') && q + 1 < end && isdigit((unsigned char)q[1])) reg = q;
                    }
                }
            }
        }
        if (reg) {
            char type[24], name[48], sem[24], decl[200];
            const char *colon = line, *semi;
            while (colon < end && *colon != ':') colon++;
            semi = colon;
            while (semi < end && *semi != ';') semi++;
            h_decl(line, colon, type, sizeof(type), name, sizeof(name), sem, sizeof(sem), 0);
            if (type[0] && name[0] && semi < end && !memchr(line, '[', (size_t)(colon - line))) {
                int four = strstr(type, "4") != 0, i0 = tolower((unsigned char)reg[0]) == 'i' && atoi(reg + 1) == 0;
                int dn;
                if (four && i0 && vertex)
                    /* The vertex shader's i0: the count of the omni loop, which the engine writes for a shader with
                       OmniLight constants (hlsl_omni): a float register of the port's, read as integers. */
                    dn = snprintf(decl, sizeof(decl), "float4 rfv_i0 : register(c%d);\n#define %s ((%s)rfv_i0)", HLSL_VS_I0, name, type);
                else if (four && i0) dn = snprintf(decl, sizeof(decl), "static const %s %s = %s(0, 0, 1, 0);", type, name, type);
                else dn = snprintf(decl, sizeof(decl), "static const %s %s = 0;", type, name);
                if (n + (size_t)dn + len + 2 > cap) {
                    cap = (n + (size_t)dn + len) * 2 + 1024;
                    out = xrealloc(out, cap);
                }
                memcpy(out + n, decl, (size_t)dn);
                n += (size_t)dn;
                /* what follows the ';' (a comment), and the line's end */
                memcpy(out + n, semi + 1, (size_t)(line + len - (semi + 1)));
                n += (size_t)(line + len - (semi + 1));
                continue;
            }
        }
        for (c = line; c < end; c++) {
            if (*c == '{') depth++;
            else if (*c == '}') depth--;
        }
        if (n + len + 1 > cap) {
            cap = (n + len) * 2 + 1024;
            out = xrealloc(out, cap);
        }
        memcpy(out + n, line, len);
        n += len;
    }
    out[n] = 0;
    free(text);
    return out;
}

/* ---- the port's entries around the mod's ---- */

static char *text_append(char *text, const char *more) {
    size_t a = strlen(text), b = strlen(more);
    text = xrealloc(text, a + b + 1);
    memcpy(text + a, more, b + 1);
    return text;
}

/* The pixel entry of the port: the mod's, then what Direct3D 9 does after a pixel shader (spec_shaders 13.4, 6.2):
   the alpha test (">=" the reference: a pixel under it is not drawn), the fixed fog when the vertex shader writes FOG.
   0 when the entry's colour cannot be found (the text is left as read). */
static int wrap_pixel(HlslShader *s, const HParse *vparse, const HEntry *ventry) {
    HParse *ps = xmalloc(sizeof(HParse));
    HEntry e;
    char color[80], fogv[80] = "", args[512], *w;
    const HStruct *ret;
    const HMember *m;
    int i, fog = 0, extra = 0, ok = 0;
    size_t cap, n, plen;
    h_structs(s->ps, ps);
    if (!h_entry(s->ps, s->def->ps_entry, &e)) goto done;
    ret = h_struct(ps, e.ret);
    if (ret) {
        m = h_member(ret, "COLOR");
        if (!m) goto done;
        snprintf(color, sizeof(color), "rfv_o.%s", m->name);
    } else if (h_sem(e.ret_sem, "COLOR") && strstr(e.ret, "4")) {
        snprintf(color, sizeof(color), "rfv_o");
    } else {
        goto done;
    }
    /* the vertex shader writes FOG: the factor reaches the pixel entry */
    {
        const HStruct *vret = h_struct(vparse, ventry->ret);
        if (h_member(vret, "FOG")) fog = 1;
        for (i = 0; i < ventry->np; i++) {
            if (ventry->p[i].out && h_sem(ventry->p[i].sem, "FOG")) fog = 1;
        }
    }
    if (fog) {
        for (i = 0; i < e.np && !fogv[0]; i++) {
            const HStruct *in = h_struct(ps, e.p[i].type);
            if (e.p[i].out) continue;
            if (h_sem(e.p[i].sem, "FOG")) snprintf(fogv, sizeof(fogv), "%s", e.p[i].name);
            else if ((m = h_member(in, "FOG")) != 0) snprintf(fogv, sizeof(fogv), "%s.%s", e.p[i].name, m->name);
        }
        if (!fogv[0]) {
            snprintf(fogv, sizeof(fogv), "rfv_f");
            extra = 1;
        }
    }
    h_args(&e, args, sizeof(args));
    plen = (size_t)(e.par1 - e.par0);
    cap = plen + strlen(args) + 1200;
    w = xmalloc(cap);
    n = (size_t)snprintf(w, cap, "\nfloat4 rfv_fog : register(c%d);\nfloat rfv_test : register(c%d);\n%s rfv_ps(", HLSL_PS_FOG, HLSL_PS_TEST, e.ret);
    memcpy(w + n, e.par0, plen);
    n += plen;
    n += (size_t)snprintf(w + n, cap - n, "%s)%s\n{\n  %s rfv_o = %s(%s);\n  clip(%s.a - rfv_test);\n", extra ? (e.np ? ", float rfv_f : FOG" : "float rfv_f : FOG") : "",
                          ret ? "" : " : COLOR0", e.ret, s->def->ps_entry, args, color);
    if (fog)
        n += (size_t)snprintf(w + n, cap - n, "  %s.rgb = lerp(%s.rgb, lerp(rfv_fog.rgb, saturate(%s.rgb), saturate(%s)), rfv_fog.a);\n", color, color, color,
                              fogv);
    snprintf(w + n, cap - n, "  return rfv_o;\n}\n");
    s->ps = text_append(s->ps, w);
    free(w);
    str_copy(s->ps_inner, sizeof(s->ps_inner), s->def->ps_entry);
    str_copy(s->ps_entry, sizeof(s->ps_entry), "rfv_ps");
    s->fog = fog;
    ok = 1;
done:
    free(ps);
    return ok;
}

/* The DEPTH output of the pixel entry: the value it copies from one of its inputs, as "<statement>.<member> = <param>.
   <input member>;" writes it; sem takes that input's semantic (TEXCOORD1). 0 without such an output, 1 when it is
   computed otherwise, 2 when it is such a copy. */
static int pixel_depth(const char *text, const char *entry, char *sem, size_t cap) {
    HParse *ps = xmalloc(sizeof(HParse));
    HEntry e;
    const HStruct *ret;
    const HMember *d;
    int found = 0, i;
    h_structs(text, ps);
    if (!h_entry(text, entry, &e)) goto done;
    ret = h_struct(ps, e.ret);
    d = h_member(ret, "DEPTH");
    if (!d) {
        if (h_sem(e.ret_sem, "DEPTH")) found = 1;
        for (i = 0; i < e.np; i++) {
            if (e.p[i].out && h_sem(e.p[i].sem, "DEPTH")) found = 1;
        }
        goto done;
    }
    found = 1;
    {
        char pat[64];
        const char *at = e.par1;
        snprintf(pat, sizeof(pat), ".%s", d->name);
        while ((at = strstr(at, pat)) != 0) {
            const char *q = at + strlen(pat);
            char a[48], b[48];
            if (hlsl_ident_char(*q)) {
                at = q;
                continue;
            }
            q = h_skip(q);
            if (*q != '=' || q[1] == '=') {
                at = q;
                continue;
            }
            q = h_ident(h_skip(q + 1), a, sizeof(a));
            q = h_skip(q);
            if (*q != '.') break;
            q = h_ident(h_skip(q + 1), b, sizeof(b));
            q = h_skip(q);
            if (*q != ';') break;
            for (i = 0; i < e.np; i++) {
                const HStruct *in = h_struct(ps, e.p[i].type);
                int k;
                if (strcmp(e.p[i].name, a) != 0) continue;
                for (k = 0; in && k < in->n; k++) {
                    if (strcmp(in->m[k].name, b) == 0 && strncasecmp(in->m[k].sem, "TEXCOORD", 8) == 0) {
                        str_copy(sem, cap, in->m[k].sem);
                        found = 2;
                    }
                }
            }
            break;
        }
    }
done:
    free(ps);
    return found;
}

/* The vertex entry of the port (PORT_MOD_DEPTH_VERTEX): the mod's, then the depth its pixel shader would write (the
   value the vertex shader computed and passes on in `sem`) given to the position: z = that depth x w, so that each
   vertex has the depth the game's pixels take there. 0 when the vertex shader's output has no such members. */
static int wrap_vertex(HlslShader *s, const HParse *vparse, const HEntry *e, const char *sem) {
    const HStruct *ret = h_struct(vparse, e->ret);
    const HMember *pos = h_member(ret, "POSITION"), *dep = 0;
    char args[512], *w;
    int i;
    size_t cap, n, plen;
    for (i = 0; ret && i < ret->n; i++) {
        if (strcasecmp(ret->m[i].sem, sem) == 0) dep = &ret->m[i];
    }
    if (!pos || !dep) return 0;
    h_args(e, args, sizeof(args));
    plen = (size_t)(e->par1 - e->par0);
    cap = plen + strlen(args) + 600;
    w = xmalloc(cap);
    n = (size_t)snprintf(w, cap, "\n%s rfv_vs(", e->ret);
    memcpy(w + n, e->par0, plen);
    n += plen;
    snprintf(w + n, cap - n, ")\n{\n  %s rfv_o = %s(%s);\n  rfv_o.%s.z = rfv_o.%s%s * rfv_o.%s.w;\n  return rfv_o;\n}\n", e->ret, s->def->vs_entry, args, pos->name,
             dep->name, strcmp(dep->type, "float") == 0 || strcmp(dep->type, "half") == 0 ? "" : ".x", pos->name);
    s->vs = text_append(s->vs, w);
    free(w);
    str_copy(s->vs_inner, sizeof(s->vs_inner), s->def->vs_entry);
    str_copy(s->vs_entry, sizeof(s->vs_entry), "rfv_vs");
    return 1;
}

/* The instructions Direct3D 9's shader models 1 to 3 compile these functions into take the absolute value of their
   argument (pow: abs(a)^b; log: log2|a|; rsq: 1 / sqrt|a|, and sqrt through rsq and rcp): a mod's pow of a negative dot
   product gives |x|^p on the game's machine, where the port's compilers give NaN or 0. The text is given the game's
   semantics by function-like macros at its top (a macro does not expand within its own expansion). */
static char *d3d9_semantics(char *text) {
    static const char k_head[] = "#define pow(a, b) pow(abs(a), b)\n#define log(a) log(abs(a))\n#define log2(a) log2(abs(a))\n"
                                 "#define log10(a) log10(abs(a))\n#define sqrt(a) sqrt(abs(a))\n#define rsqrt(a) rsqrt(abs(a))\n";
    size_t n;
    char *out;
    if (!text) return 0;
    n = strlen(text);
    out = xmalloc(sizeof(k_head) + n);
    memcpy(out, k_head, sizeof(k_head) - 1);
    memcpy(out + sizeof(k_head) - 1, text, n + 1);
    free(text);
    return out;
}

/* The vertex's colour reaches a shader as Direct3D's D3DCOLOR does: the file's word (bytes b g r a in memory) read as
   (r, g, b, a). The port's arrays give the bytes as they are; each COLOR input of the vertex entry is renamed rfv_colN
   in its signature and taken back in the game's order at the top of the entry's body. */
static char *color_inputs(char *text, const char *entry) {
    char *at = text, *sig = 0, *close = 0, *brace = 0, *out, *param;
    size_t elen = strlen(entry), tl = strlen(text), cap, n = 0;
    char decl[512];
    size_t dn = 0;
    int k = 0;
    while ((at = strstr(at, entry)) != 0) {
        char *q = at + elen, *semi;
        if ((at > text && hlsl_ident_char(at[-1])) || hlsl_ident_char(*q)) {
            at = q;
            continue;
        }
        while (*q == ' ' || *q == '\t' || *q == '\r' || *q == '\n') q++;
        if (*q != '(') {
            at = q;
            continue;
        }
        sig = q;
        close = strchr(sig, ')');
        if (!close) return text;
        brace = strchr(close, '{');
        semi = strchr(close, ';');
        if (!brace || (semi && semi < brace)) {
            at = close;
            sig = 0;
            continue;
        }
        break;
    }
    if (!sig) return text;
    cap = tl + 1024;
    out = xmalloc(cap);
    memcpy(out, text, (size_t)(sig + 1 - text));
    n = (size_t)(sig + 1 - text);
    decl[0] = 0;
    for (param = sig + 1; param < close;) {
        char *comma = param, *colon, *n0, *n1, *t0, *t1, *sp;
        char sem[24];
        size_t j = 0;
        int color = 0;
        while (comma < close && *comma != ',') comma++;
        colon = param;
        while (colon < comma && *colon != ':') colon++;
        if (colon < comma) {
            sp = colon + 1;
            while (sp < comma && (*sp == ' ' || *sp == '\t')) sp++;
            while (sp < comma && hlsl_ident_char(*sp) && j + 1 < sizeof(sem)) sem[j++] = (char)toupper((unsigned char)*sp++);
            sem[j] = 0;
            n1 = colon;
            while (n1 > param && !hlsl_ident_char(n1[-1])) n1--;
            n0 = n1;
            while (n0 > param && hlsl_ident_char(n0[-1])) n0--;
            t0 = n0;
            while (t0 > param && !hlsl_ident_char(t0[-1])) t0--;
            t1 = t0;
            while (t1 > param && hlsl_ident_char(t1[-1])) t1--;
            color = strncmp(sem, "COLOR", 5) == 0 && t0 > t1 && t0 - t1 < 24 && n1 > n0 && n1 - n0 < 48 && k < 4;
            if (color) {
                char type[24], name[48], newname[16];
                const char *swz;
                size_t w;
                for (w = 0; t1 + w < param + (t0 - param) && w + 1 < sizeof(type); w++) type[w] = t1[w];
                type[t0 - t1] = 0;
                memcpy(name, n0, (size_t)(n1 - n0));
                name[n1 - n0] = 0;
                if (strcmp(type, "out") == 0 || strcmp(type, "inout") == 0 || strcmp(type, "uniform") == 0) color = 0;
                if (color) {
                    swz = strchr(type, '4') ? "zyxw" : strchr(type, '3') ? "zyx" : strchr(type, '2') ? "zy" : "z";
                    snprintf(newname, sizeof(newname), "rfv_col%d", k);
                    dn += (size_t)snprintf(decl + dn, sizeof(decl) - dn, "\n  %s %s = %s.%s;", type, name, newname, swz);
                    /* the parameter with its new name */
                    memcpy(out + n, param, (size_t)(n0 - param));
                    n += (size_t)(n0 - param);
                    n += (size_t)snprintf(out + n, cap - n, "%s", newname);
                    memcpy(out + n, n1, (size_t)(comma - n1));
                    n += (size_t)(comma - n1);
                    k++;
                }
            }
        }
        if (!color) {
            memcpy(out + n, param, (size_t)(comma - param));
            n += (size_t)(comma - param);
        }
        if (comma < close) out[n++] = ',';
        param = comma + 1;
    }
    if (!k) {
        free(out);
        return text;
    }
    /* from the closing parenthesis to the body's brace, the new lines, then the rest */
    memcpy(out + n, close, (size_t)(brace + 1 - close));
    n += (size_t)(brace + 1 - close);
    memcpy(out + n, decl, dn);
    n += dn;
    memcpy(out + n, brace + 1, tl - (size_t)(brace + 1 - text) + 1);
    free(text);
    return out;
}

static int g_read_why;

int hlsl_read_why(void) {
    return g_read_why;
}

HlslShader *hlsl_read(const ShDef *def) {
    HlslShader *s;
    uint8_t *vs = 0, *ps = 0;
    size_t vs_size = 0, ps_size = 0;
    char line[240];
    const ShDef *vo, *po;
    g_read_why = HLSL_WHY_NONE;
    if (!def || !(def->vs_hlsl || def->vs_asm) || !(def->ps_hlsl || def->ps_asm) || !def->vs_file[0] || !def->ps_file[0]) return 0;
    g_read_why = HLSL_WHY_FILES;
    /* A vertex or pixel shader is made once per entry name: a later block that names an entry already made takes that one
       (its file and defines), whatever its own (spec_shaders_restes 2, point 2). */
    vo = shader_entry_owner(def->vs_entry, 0);
    po = shader_entry_owner(def->ps_entry, 1);
    if (!vo) vo = def;
    if (!po) po = def;
    if (!shaders_read_file(vo->vs_file, &vs, &vs_size) || !shaders_read_file(po->ps_file, &ps, &ps_size)) {
        snprintf(line, sizeof(line), "shaders: mod %s: %s or %s not found", def->name, vo->vs_file, po->ps_file);
        shaders_log(line);
        free(vs);
        free(ps);
        return 0;
    }
    s = xmalloc(sizeof(*s));
    memset(s, 0, sizeof(*s));
    s->def = def;
    s->vs = text_of(vs, vs_size);
    s->ps = text_of(ps, ps_size);
    free(vs);
    free(ps);
    str_copy(s->vs_entry, sizeof(s->vs_entry), def->vs_entry);
    str_copy(s->ps_entry, sizeof(s->ps_entry), def->ps_entry);
    {
        /* The text the game compiles: the branches its defines choose. Then the port's entries around the mod's. */
        char *v = pp_run(vo->vs_defs, s->vs), *p = pp_run(po->ps_defs, s->ps);
        if (v && p && (vo->vs_asm || po->ps_asm)) {
            /* A stage in Direct3D's assembler, turned into HLSL (asm.c); one the port cannot translate refuses the shader. */
            char err[160] = "";
            char *tv = vo->vs_asm ? asm_to_hlsl(v, def->vs_entry, def->stype, err, sizeof(err)) : v;
            char *tp = tv && po->ps_asm ? asm_to_hlsl(p, def->ps_entry, def->stype, err, sizeof(err)) : p;
            if (tv != v) free(v);
            if (tp != p) free(p);
            v = tv;
            p = tp;
            if (!v || !p) {
                g_read_why = HLSL_WHY_ASM;
                snprintf(line, sizeof(line), "shaders: mod %s: its assembler is not translated (%s)", def->name, err);
                shaders_log(line);
                free(v);
                free(p);
                hlsl_free(s);
                return 0;
            }
        }
        if (v && p) {
            HParse *vparse = xmalloc(sizeof(HParse));
            HEntry ventry;
            free(s->vs);
            free(s->ps);
            s->vs = color_inputs(d3d9_semantics(int_registers(v, 1)), def->vs_entry);
            s->ps = d3d9_semantics(int_registers(p, 0));
            h_structs(s->vs, vparse);
            if (h_entry(s->vs, def->vs_entry, &ventry)) {
                char sem[24] = "";
                int wrapped = wrap_pixel(s, vparse, &ventry);
                s->depth = pixel_depth(s->ps, def->ps_entry, sem, sizeof(sem));
                if (s->depth && port_on(PORT_MOD_DEPTH_VERTEX)) {
                    if (s->depth == 2 && wrap_vertex(s, vparse, &ventry, sem)) {
                        /* the entry was parsed in the text before it grew: nothing of it is read past this point */
                    } else {
                        s->depth = 1;
                    }
                } else if (s->depth) {
                    s->depth = 1;
                }
                snprintf(line, sizeof(line), "shaders: mod %s: Direct3D's alpha test and fixed fog %s%s%s", def->name,
                         wrapped ? (s->fog ? "after its pixel shader (it writes FOG)" : "after its pixel shader (alpha test only: no FOG written)")
                                 : "not applied (its pixel entry's colour not found)",
                         s->depth == 2 ? "; its depth, passed on from the vertex shader, given to the vertices (~Mod Depth Per Vertex)" : "",
                         s->depth == 1 ? "; it writes a depth" : "");
            } else {
                snprintf(line, sizeof(line), "shaders: mod %s: vertex entry %s not found in %s", def->name, def->vs_entry, def->vs_file);
            }
            shaders_log(line);
            free(vparse);
        } else {
            free(v);
            free(p);
            snprintf(line, sizeof(line), "shaders: mod %s: a conditional of its text is not understood: compiled as read, without Direct3D's alpha test and fog",
                     def->name);
            shaders_log(line);
        }
    }
    s->vs_size = strlen(s->vs);
    s->ps_size = strlen(s->ps);
    {
        /* The vertex inputs on a copy (the analysis leaves the text as read). */
        char *copy = text_of((const uint8_t *)s->vs, s->vs_size);
        hlsl_inputs(copy, s->vs_entry, record_input, s);
        free(copy);
    }
    record_constants(s, s->vs, 0);
    record_constants(s, s->ps, 1);
    g_read_why = 0;
    return s;
}

void hlsl_free(HlslShader *s) {
    if (!s) return;
    free(s->vs);
    free(s->ps);
    free(s);
}

/* ---- the registers of a draw (spec_shaders 13.2) ----
   A register takes a row of the matrix the shader sees (the backends read them so): the game sends Direct3D's
   matrices as they are, which HLSL's column packing shows the shader transposed, that is OpenGL's. */

/* m = a x b, GL column-major. */
static void mat_mul(const float *a, const float *b, float *m) {
    int r, c, k;
    for (c = 0; c < 4; c++) {
        for (r = 0; r < 4; r++) {
            float s = 0;
            for (k = 0; k < 4; k++) s += a[k * 4 + r] * b[c * 4 + k];
            m[c * 4 + r] = s;
        }
    }
}

/* Inverse of a view: orthogonal 3x3 (a mirror allowed) and a translation. */
static void view_inverse(const float *v, float *out) {
    int r, c;
    memset(out, 0, 16 * sizeof(float));
    for (r = 0; r < 3; r++) {
        for (c = 0; c < 3; c++) out[c * 4 + r] = v[r * 4 + c];
    }
    for (r = 0; r < 3; r++) out[12 + r] = -(out[r] * v[12] + out[4 + r] * v[13] + out[8 + r] * v[14]);
    out[15] = 1;
}

/* Rows of a GL column-major matrix: row r = (m[r], m[4 + r], m[8 + r], m[12 + r]). */
static void rows_of(const float *m, float *rows) {
    int r, c;
    for (r = 0; r < 4; r++) {
        for (c = 0; c < 4; c++) rows[r * 4 + c] = m[c * 4 + r];
    }
}

void hlsl_modelview(GfxProg *p, const float mv[16], const struct RFrame *f) {
    float inv[16], world[16], wvp[16], rows[16];
    view_inverse(f->view, inv);
    mat_mul(inv, mv, world);
    /* c0-c3: world x view x projection (the game: of the object; the track's world is the identity there, and the
       port's lots have a world of their own, their origin). The shaders give the screen position as c0 x the file's
       position. */
    mat_mul(f->proj, mv, wvp);
    rows_of(wvp, rows);
    gfx_prog_reg(p, 0, 0, rows, 4);
    /* c4-c7: the world. */
    rows_of(world, rows);
    gfx_prog_reg(p, 0, 4, rows, 4);
    /* c16-c19 the view, c20-c23 the transpose of the camera's own transform (the view's inverse): its fourth row is
       the eye. The game fills them for a shader of the BumpMap set; another that reads c16 (the mod's light flare)
       finds what the bodies drawn before it left there: the view. */
    rows_of(f->view, rows);
    gfx_prog_reg(p, 0, 16, rows, 4);
    gfx_prog_reg(p, 0, 20, inv, 4);
    {
        /* c8: minus the eye in world space, so that world position + c8 runs from the eye; w is never written: 0. */
        float eye[4] = {-inv[12], -inv[13], -inv[14], 0.0f};
        gfx_prog_reg(p, 0, 8, eye, 1);
    }
}

void hlsl_material(GfxProg *p, const struct RMat *r, const struct RFrame *f, int bright, int fog_on, float ref) {
    float amb[4], dif[4], spc[4], fog[4], k[4], sun[4], fogc[4], test[4] = {0, 0, 0, 0}, zero[4] = {0, 0, 0, 0};
    float span = f->fog[1] - f->fog[0];
    int j;
    shader_light_block(r, f, bright, amb, dif, spc);
    for (j = 0; j < 3; j++) sun[j] = f->sun_dir[j];
    sun[3] = 0;
    /* c9: (1 / (out - in), out / (out - in), 0, 0): the shaders write FOG = c9.y - c9.x x the distance from the eye. */
    if (fabsf(span) < 1e-6f) span = 1e-6f;
    fog[0] = 1.0f / span;
    fog[1] = f->fog[1] / span;
    fog[2] = fog[3] = 0;
    /* Pixel c4 (sub_5F6F30, spec_shaders_restes 4.7): .w the percentage of the blend stage (CubeMapBlend), .z the bump
       stage's own float (BumpScale, 1 when its file has 0), .y the reflection stage's next float (RefEnhance: 0 in every
       file), .x 0. */
    k[0] = 0;
    k[1] = 0;
    k[2] = r->kz;
    k[3] = r->k;
    gfx_prog_reg(p, 0, 9, fog, 1);
    gfx_prog_reg(p, 0, 11, zero, 1);
    /* c12-c15 and pixel c0-c3, the material's block of light: ambient, diffuse, the direction to the sun (world),
       specular with the power in .a. */
    gfx_prog_reg(p, 0, 12, amb, 1);
    gfx_prog_reg(p, 0, 13, dif, 1);
    gfx_prog_reg(p, 0, 14, sun, 1);
    gfx_prog_reg(p, 0, 15, spc, 1);
    gfx_prog_reg(p, 1, 0, amb, 1);
    gfx_prog_reg(p, 1, 1, dif, 1);
    gfx_prog_reg(p, 1, 2, sun, 1);
    gfx_prog_reg(p, 1, 3, spc, 1);
    gfx_prog_reg(p, 1, 4, k, 1);
    /* The port's two: the fixed fog's colour (.a 1 when the view's fog is on) and the alpha reference. */
    for (j = 0; j < 3; j++) fogc[j] = f->fog_color[j];
    fogc[3] = fog_on && f->fog[3] > 0 ? 1.0f : 0.0f;
    test[0] = ref;
    gfx_prog_reg(p, 1, HLSL_PS_FOG, fogc, 1);
    gfx_prog_reg(p, 1, HLSL_PS_TEST, test, 1);
}

/* The omni registers of a draw (spec_eclairage 3): only for a shader whose vertex constants have OmniLight, and only
   while the scene has an omni light on (scene_omni); the object's list (0: a mesh without the flag 0x4000000, "no
   light"): c72 + i = (position, range^2), c(B + i) = (colour x Intensity^2, 1 / range), B = 136 for a DX9 shader, 84 for
   a DX8 or DX7 one; DX9: i0 = (n, 0, 1, 0) and the registers past n left as they were; DX8 / DX7: no integer, the
   registers 72 + n .. 79 and B + n .. B + 7 set to zero. Without an omni light on, a DX9 shader's i0 is (0, 0, 1, 0)
   (the engine sets it at the start of each view). */
void hlsl_omni(GfxProg *p, const ShDef *def, int scene_omni, const struct OmniList *list) {
    float pos[8][4], col[8][4], i0[4] = {0, 0, 1, 0};
    int dx9 = def && def->level == 2, n = 0, i, base = dx9 ? 136 : 84;
    if (!p || !def) return;
    if (!scene_omni) {
        if (dx9) gfx_prog_reg(p, 0, HLSL_VS_I0, i0, 1);
        return;
    }
    if (!def->vs_omni) return;
    memset(pos, 0, sizeof(pos));
    memset(col, 0, sizeof(col));
    if (list) n = omni_registers(list, pos, col);
    if (dx9) {
        i0[0] = (float)n;
        gfx_prog_reg(p, 0, HLSL_VS_I0, i0, 1);
        for (i = 0; i < n; i++) {
            gfx_prog_reg(p, 0, 72 + i, pos[i], 1);
            gfx_prog_reg(p, 0, base + i, col[i], 1);
        }
    } else {
        for (i = 0; i < 8; i++) {
            gfx_prog_reg(p, 0, 72 + i, pos[i], 1);
            gfx_prog_reg(p, 0, base + i, col[i], 1);
        }
    }
}

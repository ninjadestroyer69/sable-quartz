/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * The mods' HLSL shaders on the PC (docs/PORTING.md "Rendering interface" §4; docs/PORTING_PC.md
 * "Rendering (step C)"):
 * a mod's .VSH / .PSH, read and analysed by the common code (hlsl.c) as the game reads them, are compiled by glslang's
 * HLSL front end in its Direct3D 9 mode (sampler2D and tex2D, DX9 semantics), as written, with only what Vulkan needs:
 *   - the GFX's Define lines and #if resolved by glslang's preprocessor first;
 *   - the registers the game fills by number (c0.. of each stage) read as rows, the convention hlsl.c fills them in
 *     (#pragma pack_matrix(row_major)): mul(matrix, vector) as the mods write it; the integer and boolean registers
 *     (the omni lights' counts) are not filled by the port: they read 0; the float registers past those the port
 *     fills read 0 too, each global given registers of its own (Direct3D lets two share them, a SPIR-V block cannot);
 *   - the outputs named for Vulkan: POSITION of the vertex shader's output, COLOR / DEPTH of the pixel shader's;
 *   - once compiled, the SPIR-V's inputs and outputs placed by their semantics (vertex inputs on the port's arrays,
 *     TEXCOORDn, COLORn, FOG between the stages), the registers in two uniform blocks (vertex, pixel), the samplers sN
 *     at bindings 2 + N; a vertex output no pixel input reads (FOG, for Direct3D's fixed fog) taken out.
 * A shader glslang refuses gives no program: the common code applies the game's downgrade (ShaderDowngrade, lower
 * levels, then L0BumpT0 / L0DiffuseT0). What Direct3D does after the pixel shader (the alpha test, the fixed fog of the
 * FOG output) is in the text hlsl.c gives: an entry of its own around the mod's (HlslShader.vs_entry / ps_entry), whose
 * two registers (HLSL_PS_FOG, HLSL_PS_TEST, past those a ps_2_0 shader can name) are placed with the others.
 * ~Mod Shader Shadows (a function of the port: PORTING "Dynamic sun shadows, cloud shadows and raindrops (the
 * port's own)"): the pixel shader of a mod is wrapped once more, by an entry that finds its pixel's point in the view
 * from its depth, reads its share of the sun in the port's cascades and clouds' map as the port's programs do, and
 * gives the mod's shader the sun's light (its pixel registers c1 and c3, the game's diffuse and specular of the sun,
 * spec_shaders 13.2) times that share: the globals bound to them become statics the wrapper sets. Its rows are the
 * port's own pixel registers from HLSL_PS_SUN; the maps are read through the bindless table, the mod's set 1.
 */
#include "vk_int.h"

#include "hlsl.h"
#include "shaders.h"

#include "port.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* The port's sun rows of a mod's pixel shader (~Mod Shader Shadows): past the port's two (HLSL_PS_FOG, HLSL_PS_TEST). */
#define HLSL_PS_SUN 34

/* ---- the descriptor sets of the mods' programs ---- */

static VkDescriptorSetLayout g_set_layout;
static VkPipelineLayout g_layout;
enum { POOL_SETS = 2048 };
typedef struct SlotPools {
    VkDescriptorPool pools[16];
    int n, cur;
    unsigned epoch;
} SlotPools;
static SlotPools g_pools[VK_FRAMES];
static unsigned g_epoch = 1;

VkPipelineLayout vk_hlsl_layout(void) {
    return g_layout;
}

static VkDescriptorPool pool_new(void) {
    VkDescriptorPoolSize ps[2];
    VkDescriptorPoolCreateInfo pi;
    VkDescriptorPool pool = 0;
    ps[0].type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
    ps[0].descriptorCount = 2 * POOL_SETS;
    ps[1].type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    ps[1].descriptorCount = 8 * POOL_SETS;
    memset(&pi, 0, sizeof(pi));
    pi.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    pi.maxSets = POOL_SETS;
    pi.poolSizeCount = 2;
    pi.pPoolSizes = ps;
    if (vkCreateDescriptorPool(VC.device, &pi, 0, &pool) != VK_SUCCESS) return 0;
    return pool;
}

int vk_hlsl_init(void) {
    VkDescriptorSetLayoutBinding b[10];
    VkDescriptorSetLayoutCreateInfo li;
    VkPipelineLayoutCreateInfo pli;
    int i;
    memset(b, 0, sizeof(b));
    for (i = 0; i < 10; i++) {
        b[i].binding = (uint32_t)i;
        b[i].descriptorType = i < 2 ? VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        b[i].descriptorCount = 1;
        b[i].stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    }
    memset(&li, 0, sizeof(li));
    li.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    li.bindingCount = 10;
    li.pBindings = b;
    if (vkCreateDescriptorSetLayout(VC.device, &li, 0, &g_set_layout) != VK_SUCCESS) return 0;
    memset(&pli, 0, sizeof(pli));
    pli.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    {
        /* set 1: the bindless table (the port's cascades, its comparing sampler, the clouds' map: ~Mod Shader Shadows) */
        static VkDescriptorSetLayout two[2];
        two[0] = g_set_layout;
        two[1] = vk_tex_set_layout();
        pli.setLayoutCount = 2;
        pli.pSetLayouts = two;
    }
    if (vkCreatePipelineLayout(VC.device, &pli, 0, &g_layout) != VK_SUCCESS) return 0;
    memset(g_pools, 0, sizeof(g_pools));
    return 1;
}

void vk_hlsl_shutdown(void) {
    int s, k;
    for (s = 0; s < VK_FRAMES; s++) {
        for (k = 0; k < g_pools[s].n; k++) vkDestroyDescriptorPool(VC.device, g_pools[s].pools[k], 0);
        g_pools[s].n = 0;
    }
    if (g_layout) vkDestroyPipelineLayout(VC.device, g_layout, 0);
    if (g_set_layout) vkDestroyDescriptorSetLayout(VC.device, g_set_layout, 0);
    g_layout = 0;
    g_set_layout = 0;
}

void vk_hlsl_drop(void) {
    int i;
    if (VC.device) vk_hlsl_shutdown();
    memset(g_pools, 0, sizeof(g_pools));
    g_layout = 0;
    g_set_layout = 0;
    /* every mod's set and register blocks forgotten: made again at its next draw */
    for (i = 0; i < vk_prog_count(); i++) {
        GfxProg *p = vk_prog_at(i);
        if (!p || !p->mod) continue;
        p->set = 0;
        p->set_buffer = 0;
        p->set_epoch = 0;
        p->regs_buffer = 0;
        p->regs_epoch = 0;
        p->vdirty = p->pdirty = 1;
    }
}

void vk_hlsl_frame(int slot) {
    int k;
    for (k = 0; k < g_pools[slot].n; k++) vkResetDescriptorPool(VC.device, g_pools[slot].pools[k], 0);
    g_pools[slot].cur = 0;
    g_pools[slot].epoch = ++g_epoch;
}

static VkDescriptorSet set_alloc(void) {
    SlotPools *sp = &g_pools[vk_frame_slot()];
    VkDescriptorSetAllocateInfo ai;
    VkDescriptorSet set = 0;
    for (;;) {
        if (sp->cur >= sp->n) {
            if (sp->n >= 16) return 0;
            sp->pools[sp->n] = pool_new();
            if (!sp->pools[sp->n]) return 0;
            sp->n++;
        }
        memset(&ai, 0, sizeof(ai));
        ai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
        ai.descriptorPool = sp->pools[sp->cur];
        ai.descriptorSetCount = 1;
        ai.pSetLayouts = &g_set_layout;
        if (vkAllocateDescriptorSets(VC.device, &ai, &set) == VK_SUCCESS) return set;
        sp->cur++;
    }
}

VkDescriptorSet vk_hlsl_set(GfxProg *p, const unsigned *unit, const float *unit_bias, const uint8_t *unit_addr) {
    VkDeviceSize al = VC.props.limits.minUniformBufferOffsetAlignment;
    uint32_t offs[2];
    unsigned words[8];
    int s, same = 1, slot = vk_frame_slot();
    VkSpan v, f;
    if (al < 16) al = 16;
    if (p->port_reg[2] >= 0 && p->port_reg[2] + RFV_SUN_ROWS <= p->npregs) {
        /* ~Mod Shader Shadows: the view's sun rows, when they changed (another view, another viewport) */
        float rows[RFV_SUN_ROWS * 4];
        vk_sun_rows(rows, &p->sun_epoch);
        if (memcmp(p->pregs + (size_t)p->port_reg[2] * 4, rows, sizeof(rows)) != 0) {
            memcpy(p->pregs + (size_t)p->port_reg[2] * 4, rows, sizeof(rows));
            p->pdirty = 1;
        }
    }
    if (p->vdirty || p->pdirty || p->regs_epoch != vk_arena_epoch) {
        v = vk_arena((VkDeviceSize)p->nvregs * 16u, al);
        f = vk_arena((VkDeviceSize)p->npregs * 16u, al);
        if (!v.map || !f.map) return 0;
        memcpy(v.map, p->vregs, (size_t)p->nvregs * 16u);
        memcpy(f.map, p->pregs, (size_t)p->npregs * 16u);
        p->vregs_off = v.offset;
        p->pregs_off = f.offset;
        if (v.buffer != f.buffer) {
            /* both blocks in one buffer (a new chunk took the second): again, both in the new one */
            v = vk_arena((VkDeviceSize)p->nvregs * 16u, al);
            if (!v.map || v.buffer != f.buffer) return 0;
            memcpy(v.map, p->vregs, (size_t)p->nvregs * 16u);
            p->vregs_off = v.offset;
        }
        p->regs_buffer = f.buffer;
        p->regs_epoch = vk_arena_epoch;
        p->vdirty = p->pdirty = 0;
    }
    for (s = 0; s < 8; s++) {
        words[s] = unit[s];
        if (words[s] != p->set_tex[s] || unit_bias[s] != p->set_bias[s] || unit_addr[s] != p->set_addr[s]) same = 0;
    }
    if (!p->set || p->set_buffer != p->regs_buffer || p->set_epoch != g_pools[slot].epoch || !same) {
        VkWriteDescriptorSet w[10];
        VkDescriptorBufferInfo bi[2];
        VkDescriptorImageInfo ii[8];
        VkDescriptorSet set = set_alloc();
        if (!set) return 0;
        memset(w, 0, sizeof(w));
        bi[0].buffer = p->regs_buffer;
        bi[0].offset = 0;
        bi[0].range = (VkDeviceSize)p->nvregs * 16u;
        bi[1].buffer = p->regs_buffer;
        bi[1].offset = 0;
        bi[1].range = (VkDeviceSize)p->npregs * 16u;
        for (s = 0; s < 8; s++) {
            int i = vk_tex_index(unit[s]), cube = p->cube_sampler[s];
            if (i < 0 || vk_tex[i].cube != cube) i = vk_tex_index(cube ? vk_tex_black_cube() : vk_tex_default(GFX_MAP_WHITE));
            ii[s].imageView = i >= 0 ? vk_tex[i].view : 0;
            ii[s].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            /* With the level bias of the material's stage N on sampler sN (spec_materiaux_textures 5) and the
               addressing of the block's SamplerState for sN (spec_shaders 1.3, point 5). */
            ii[s].sampler = vk_tex_sampler(vk_tex_sampler_addr(i >= 0 && !vk_tex[i].cube ? VK_SAMPLER(vk_tex[i].repeat, vk_tex[i].mode) : 14,
                                                               unit_bias[s], unit_addr[s]));
        }
        for (s = 0; s < 10; s++) {
            w[s].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            w[s].dstSet = set;
            w[s].dstBinding = (uint32_t)s;
            w[s].descriptorCount = 1;
            if (s < 2) {
                w[s].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
                w[s].pBufferInfo = &bi[s];
            } else {
                w[s].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
                w[s].pImageInfo = &ii[s - 2];
            }
        }
        vkUpdateDescriptorSets(VC.device, 10, w, 0, 0);
        p->set = set;
        p->set_buffer = p->regs_buffer;
        p->set_epoch = g_pools[slot].epoch;
        memcpy(p->set_tex, words, sizeof(words));
        memcpy(p->set_bias, unit_bias, sizeof(p->set_bias));
        memcpy(p->set_addr, unit_addr, sizeof(p->set_addr));
    }
    offs[0] = (uint32_t)p->vregs_off;
    offs[1] = (uint32_t)p->pregs_off;
    vk_frame_bind_mod_set(p->set, offs, 2);
    return p->set;
}

/* ---- reading the preprocessed HLSL: structs, the entry's signature ---- */

typedef struct Member {
    char name[48], sem[24];
} Member;
typedef struct Struct {
    char name[48];
    Member m[48];
    int n;
    size_t body0, body1; /* the text between its braces */
} Struct;
typedef struct Param {
    char name[48], type[48], sem[24];
    int out;
} Param;
typedef struct Entry {
    char ret[48], ret_sem[24];
    Param p[24];
    int np;
    size_t sig0, sig1; /* from the return type to the brace that opens the body */
    int found;
} Entry;

typedef struct Parsed {
    Struct st[24];
    int nst;
    Entry e;
} Parsed;

static int ident_char(char c) {
    return isalnum((unsigned char)c) || c == '_';
}

static const char *skip_ws(const char *p) {
    for (;;) {
        while (*p && isspace((unsigned char)*p)) p++;
        if (p[0] == '/' && p[1] == '/') {
            while (*p && *p != '\n') p++;
        } else if (p[0] == '/' && p[1] == '*') {
            const char *e = strstr(p + 2, "*/");
            p = e ? e + 2 : p + strlen(p);
        } else if (p[0] == '#') {
            /* #line and #pragma lines left by the preprocessor */
            while (*p && *p != '\n') p++;
        } else {
            return p;
        }
    }
}

static const char *read_ident(const char *p, char *out, size_t cap) {
    size_t k = 0;
    while (ident_char(*p)) {
        if (k + 1 < cap) out[k++] = *p;
        p++;
    }
    out[k] = 0;
    return p;
}

/* "type name [n] : SEM" from [a, b): name, type, semantic, out-ness. */
static void parse_decl(const char *a, const char *b, char *type, char *name, char *sem, int *out) {
    char tok[16][48];
    int n = 0, i, colon = -1;
    const char *p = a;
    type[0] = name[0] = sem[0] = 0;
    if (out) *out = 0;
    while (p < b && n < 16) {
        p = skip_ws(p);
        if (p >= b) break;
        if (ident_char(*p)) {
            p = read_ident(p, tok[n], sizeof(tok[0]));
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
    if (colon >= 0 && colon < n) str_copy(sem, 24, tok[colon]);
    {
        int end = colon >= 0 ? colon : n;
        int first = 0;
        for (i = 0; i < end; i++) {
            if (strcmp(tok[i], "in") == 0 || strcmp(tok[i], "uniform") == 0 || strcmp(tok[i], "const") == 0 || strcmp(tok[i], "linear") == 0 ||
                strcmp(tok[i], "centroid") == 0 || strcmp(tok[i], "nointerpolation") == 0) {
                first = i + 1;
            } else if (strcmp(tok[i], "out") == 0 || strcmp(tok[i], "inout") == 0) {
                if (out) *out = 1;
                first = i + 1;
            }
        }
        if (end - first >= 2) {
            str_copy(type, 48, tok[first]);
            str_copy(name, 48, tok[end - 1]);
        }
    }
}

static void parse_structs(const char *text, Parsed *ps) {
    const char *p = text;
    while ((p = strstr(p, "struct")) != 0) {
        const char *q;
        Struct *s;
        if ((p > text && ident_char(p[-1])) || ident_char(p[6])) {
            p += 6;
            continue;
        }
        q = skip_ws(p + 6);
        if (!ident_char(*q) || ps->nst >= 24) {
            p += 6;
            continue;
        }
        s = &ps->st[ps->nst];
        memset(s, 0, sizeof(*s));
        q = read_ident(q, s->name, sizeof(s->name));
        q = skip_ws(q);
        if (*q != '{') {
            p = q;
            continue;
        }
        q++;
        s->body0 = (size_t)(q - text);
        while (*q && *q != '}') {
            const char *e = strchr(q, ';'), *close = strchr(q, '}');
            if (!e || (close && close < e)) {
                q = close ? close : q + strlen(q);
                break;
            }
            if (s->n < 48) {
                char type[48];
                parse_decl(q, e, type, s->m[s->n].name, s->m[s->n].sem, 0);
                if (s->m[s->n].name[0]) s->n++;
            }
            q = e + 1;
            q = skip_ws(q);
        }
        s->body1 = (size_t)(q - text);
        ps->nst++;
        p = q;
    }
}

static const Struct *struct_of(const Parsed *ps, const char *name) {
    int i;
    for (i = 0; i < ps->nst; i++) {
        if (strcmp(ps->st[i].name, name) == 0) return &ps->st[i];
    }
    return 0;
}

/* The entry's definition: its return type, parameters and their semantics, where its signature lies. */
static void parse_entry(const char *text, const char *entry, Parsed *ps) {
    const char *p = text;
    size_t el = strlen(entry);
    Entry *e = &ps->e;
    memset(e, 0, sizeof(*e));
    while ((p = strstr(p, entry)) != 0) {
        const char *open, *close, *q, *r;
        int depth = 0;
        if ((p > text && ident_char(p[-1])) || ident_char(p[el])) {
            p += el;
            continue;
        }
        open = skip_ws(p + el);
        if (*open != '(') {
            p += el;
            continue;
        }
        for (close = open; *close; close++) {
            if (*close == '(') depth++;
            else if (*close == ')' && --depth == 0) break;
        }
        if (!*close) return;
        q = skip_ws(close + 1);
        e->ret_sem[0] = 0;
        if (*q == ':') {
            q = skip_ws(q + 1);
            q = read_ident(q, e->ret_sem, sizeof(e->ret_sem));
            q = skip_ws(q);
        }
        if (*q != '{') {
            p = close;
            continue;
        }
        /* the return type: the word before the name */
        r = p;
        while (r > text && isspace((unsigned char)r[-1])) r--;
        {
            const char *t1 = r;
            while (r > text && ident_char(r[-1])) r--;
            if (t1 - r > 0 && (size_t)(t1 - r) < sizeof(e->ret)) {
                memcpy(e->ret, r, (size_t)(t1 - r));
                e->ret[t1 - r] = 0;
            }
        }
        e->sig0 = (size_t)(r - text);
        e->sig1 = (size_t)(q - text);
        {
            const char *a = open + 1;
            while (a < close && e->np < 24) {
                const char *c = a;
                int d = 0;
                while (c < close && !(*c == ',' && d == 0)) {
                    if (*c == '(') d++;
                    else if (*c == ')') d--;
                    c++;
                }
                parse_decl(a, c, e->p[e->np].type, e->p[e->np].name, e->p[e->np].sem, &e->p[e->np].out);
                if (e->p[e->np].name[0]) e->np++;
                a = c + 1;
            }
        }
        e->found = 1;
        return;
    }
}

/* The semantic of an input or output as glslang names it: a parameter, "param.member", "@entryPointOutput[.member]". */
static const char *semantic_of(const Parsed *ps, const char *name) {
    const char *dot = strchr(name, '.');
    int i;
    if (strncmp(name, "@entryPointOutput", 17) == 0) {
        const Struct *s;
        if (!dot) return ps->e.ret_sem;
        s = struct_of(ps, ps->e.ret);
        for (i = 0; s && i < s->n; i++) {
            if (strcmp(s->m[i].name, dot + 1) == 0) return s->m[i].sem;
        }
        return "";
    }
    for (i = 0; i < ps->e.np; i++) {
        const Param *pa = &ps->e.p[i];
        size_t n = strlen(pa->name);
        if (!dot && strcmp(pa->name, name) == 0) return pa->sem;
        if (dot && (size_t)(dot - name) == n && strncmp(name, pa->name, n) == 0) {
            const Struct *s = struct_of(ps, pa->type);
            int k;
            for (k = 0; s && k < s->n; k++) {
                if (strcmp(s->m[k].name, dot + 1) == 0) return s->m[k].sem;
            }
        }
    }
    return "";
}

static int sem_is(const char *sem, const char *base, int *index) {
    size_t n = strlen(base);
    if (strncasecmp(sem, base, n) != 0) return 0;
    if (!sem[n]) {
        *index = 0;
        return 1;
    }
    if (!isdigit((unsigned char)sem[n])) return 0;
    *index = atoi(sem + n);
    return 1;
}

/* The port's array a vertex input of this semantic reads (hlsl.c's table), -1 none. */
static int input_array(const char *sem) {
    int i;
    if (sem_is(sem, "POSITION", &i)) return i == 0 ? 0 : -1;
    if (sem_is(sem, "NORMAL", &i)) return i == 0 ? 1 : -1;
    if (sem_is(sem, "COLOR", &i)) return i == 0 ? 2 : -1;
    if (sem_is(sem, "TEXCOORD", &i)) return i < 4 ? 3 + i : -1;
    if (sem_is(sem, "TANGENT", &i)) return 7;
    if (sem_is(sem, "BINORMAL", &i)) return 8;
    return -1;
}

/* Where a value between the stages goes: TEXCOORDn at n, COLORn at 16 + n, FOG at 20, the others after. */
static int varying_location(const char *sem, int *other) {
    int i;
    if (sem_is(sem, "TEXCOORD", &i) && i < 16) return i;
    if (sem_is(sem, "COLOR", &i) && i < 4) return 16 + i;
    if (sem_is(sem, "FOG", &i)) return 20;
    if (sem_is(sem, "PSIZE", &i)) return 21;
    return 22 + ((*other)++ & 7);
}

/* ---- edits of the text before it is compiled ---- */

typedef struct Edit {
    size_t at, len;
    char with[160];
} Edit;

typedef struct Edits {
    Edit e[256];
    int n;
} Edits;

static void edit_add(Edits *ed, size_t at, size_t len, const char *with) {
    if (ed->n >= 256) return;
    ed->e[ed->n].at = at;
    ed->e[ed->n].len = len;
    str_copy(ed->e[ed->n].with, sizeof(ed->e[0].with), with);
    ed->n++;
}

static int edit_cmp(const void *a, const void *b) {
    const Edit *x = a, *y = b;
    return x->at < y->at ? -1 : x->at > y->at;
}

static char *edits_apply(const char *text, Edits *ed, const char *head) {
    size_t n = strlen(text), cap = n + strlen(head) + (size_t)ed->n * 160 + 16, at = 0, o = 0;
    char *out = malloc(cap);
    int i;
    if (!out) return 0;
    qsort(ed->e, (size_t)ed->n, sizeof(Edit), edit_cmp);
    o = (size_t)snprintf(out, cap, "%s", head);
    for (i = 0; i < ed->n; i++) {
        if (ed->e[i].at < at) continue; /* overlapping: the first wins */
        memcpy(out + o, text + at, ed->e[i].at - at);
        o += ed->e[i].at - at;
        o += (size_t)snprintf(out + o, cap - o, "%s", ed->e[i].with);
        at = ed->e[i].at + ed->e[i].len;
    }
    memcpy(out + o, text + at, n - at);
    o += n - at;
    out[o] = 0;
    return out;
}

/* Semantic words after a ':' in [a, b) renamed for Vulkan by `rename`. */
static void rename_semantics(const char *text, size_t a, size_t b, int pixel, Edits *ed) {
    size_t i;
    for (i = a; i < b; i++) {
        const char *p;
        char word[24];
        size_t w0;
        int idx;
        if (text[i] != ':') continue;
        p = skip_ws(text + i + 1);
        if ((size_t)(p - text) >= b || !ident_char(*p)) continue;
        w0 = (size_t)(p - text);
        p = read_ident(p, word, sizeof(word));
        if (!pixel && sem_is(word, "POSITION", &idx) && idx == 0) edit_add(ed, w0, strlen(word), "SV_Position");
        if (pixel && sem_is(word, "COLOR", &idx) && idx < 4) {
            char t[16];
            snprintf(t, sizeof(t), "SV_Target%d", idx);
            edit_add(ed, w0, strlen(word), t);
        }
        if (pixel && sem_is(word, "DEPTH", &idx) && idx == 0) edit_add(ed, w0, strlen(word), "SV_Depth");
    }
}

/* Integer and boolean registers (i, b: the omni lights' counts), which the port does not fill: plain statics set to 0
   (an array keeps no initialiser). */
static void quiet_registers(const char *text, Edits *ed) {
    const char *p = text;
    int depth = 0;
    const char *line = text;
    for (; *p; p++) {
        if (*p == '{') depth++;
        else if (*p == '}') depth--;
        else if (*p == '\n') line = p + 1;
        else if (depth == 0 && strncmp(p, "register", 8) == 0 && (p == text || !ident_char(p[-1]))) {
            const char *q = skip_ws(p + 8), *colon = p, *before;
            if (*q != '(') continue;
            q = skip_ws(q + 1);
            if (*q != 'i' && *q != 'b' && *q != 'I' && *q != 'B') continue;
            while (colon > line && *colon != ':') colon--;
            if (*colon != ':') continue;
            before = colon;
            while (before > line && isspace((unsigned char)before[-1])) before--;
            {
                const char *close = strchr(q, ')');
                if (!close) continue;
                edit_add(ed, (size_t)(colon - text), (size_t)(close + 1 - colon), before > line && before[-1] == ']' ? "" : " = 0");
                edit_add(ed, (size_t)(line - text), 0, "static ");
                p = close;
            }
        }
    }
}

/* The float registers. What the port fills (vertex c0-c23, pixel c0-c4) keeps its place; the rest reads 0, as on the
   Vita, and Direct3D lets two globals share those registers (the omni and spot lights' arrays) where a SPIR-V block
   cannot: each such global gets registers of its own past the filled ones. port[0], port[1]: where the port's own
   pixel registers went (HLSL_PS_FOG, HLSL_PS_TEST), -1 without. Returns the size of the register file. */
static int place_registers(const char *text, const HlslShader *s, int pixel, Edits *ed, int port[3]) {
    const int filled = pixel ? 5 : 24;
    int next = filled, size = filled;
    const char *p = text;
    int depth = 0;
    const char *line = text;
    for (; *p; p++) {
        if (*p == '{') depth++;
        else if (*p == '}') depth--;
        else if (*p == '\n') line = p + 1;
        else if (depth == 0 && strncmp(p, "register", 8) == 0 && (p == text || !ident_char(p[-1]))) {
            const char *q = skip_ws(p + 8), *colon = p, *e, *num;
            char name[48];
            int reg, regs = 1, i, k;
            if (*q != '(') continue;
            q = skip_ws(q + 1);
            if (*q != 'c' && *q != 'C') continue;
            num = q + 1;
            if (!isdigit((unsigned char)*num)) continue;
            reg = atoi(num);
            while (colon > line && *colon != ':') colon--;
            if (*colon != ':') continue;
            /* the global's name: the identifier before the ':' (and before its [n]) */
            e = colon;
            while (e > line && isspace((unsigned char)e[-1])) e--;
            if (e > line && e[-1] == ']') {
                while (e > line && e[-1] != '[') e--;
                if (e > line) e--;
                while (e > line && isspace((unsigned char)e[-1])) e--;
            }
            k = 0;
            while (e - k > line && ident_char(e[-k - 1])) k++;
            if (k <= 0 || k >= (int)sizeof(name)) continue;
            memcpy(name, e - k, (size_t)k);
            name[k] = 0;
            for (i = 0; i < s->count; i++) {
                const HlslConst *c = &s->c[i];
                if (!c->sampler && c->pixel == pixel && strcmp(c->name, name) == 0) {
                    regs = c->regs > 0 ? c->regs : 1;
                    break;
                }
            }
            if (pixel && strcmp(name, "rfv_sun") == 0) regs = RFV_SUN_ROWS;
            if (reg >= filled) {
                char t[16];
                size_t digits = 0;
                int asked = reg;
                while (isdigit((unsigned char)num[digits])) digits++;
                snprintf(t, sizeof(t), "%d", next);
                edit_add(ed, (size_t)(num - text), digits, t);
                reg = next;
                next += regs;
                if (pixel && asked == HLSL_PS_FOG) port[0] = reg;
                if (pixel && asked == HLSL_PS_TEST) port[1] = reg;
                if (pixel && asked == HLSL_PS_SUN) port[2] = reg;
            }
            if (reg + regs > size) size = reg + regs;
            p = num;
        }
    }
    return size;
}

/* Samplers sN declared as cube maps (samplerCUBE). */
static void cube_samplers(const char *text, int cube[8]) {
    const char *p = text;
    while ((p = strstr(p, "register")) != 0) {
        const char *line = p, *q = skip_ws(p + 8);
        p += 8;
        while (line > text && line[-1] != '\n') line--;
        if (*q != '(') continue;
        q = skip_ws(q + 1);
        if (*q != 's' && *q != 'S') continue;
        {
            int n = atoi(q + 1);
            const char *c = line;
            int is_cube = 0;
            for (; c < p; c++) {
                if (strncmp(c, "samplerCUBE", 11) == 0 || strncmp(c, "samplerCube", 11) == 0 || strncmp(c, "TextureCube", 11) == 0) is_cube = 1;
            }
            if (n >= 0 && n < 8 && is_cube) cube[n] = 1;
        }
    }
}

/* ---- the SPIR-V: inputs, outputs and bindings placed ---- */

enum { OP_NAME = 5, OP_DECORATE = 71, OP_VARIABLE = 59, DEC_LOCATION = 30, DEC_BINDING = 33 };
enum { OP_ENTRY_POINT = 15, OP_FUNCTION_CALL = 57, OP_LOAD = 61, OP_STORE = 62, OP_COPY_MEMORY = 63, OP_ACCESS_CHAIN = 65, OP_IN_BOUNDS_ACCESS_CHAIN = 66,
       OP_PTR_ACCESS_CHAIN = 67, OP_DECORATE_STRING = 5632 };
enum { SC_UNIFORM_CONSTANT = 0, SC_INPUT = 1, SC_UNIFORM = 2, SC_OUTPUT = 3 };

typedef struct SpvVar {
    uint32_t id;
    int storage;
    char name[64];
    size_t loc_word, bind_word; /* word holding the decoration's number, 0 none */
} SpvVar;

static int spv_vars(uint32_t *code, size_t words, SpvVar *v, int cap) {
    size_t at = 5;
    int n = 0, i;
    /* the variables first */
    while (at < words) {
        uint32_t wc = code[at] >> 16, op = code[at] & 0xFFFFu;
        if (!wc) break;
        if (op == OP_VARIABLE && wc >= 4 && n < cap) {
            memset(&v[n], 0, sizeof(v[n]));
            v[n].id = code[at + 2];
            v[n].storage = (int)code[at + 3];
            n++;
        }
        at += wc;
    }
    at = 5;
    while (at < words) {
        uint32_t wc = code[at] >> 16, op = code[at] & 0xFFFFu;
        if (!wc) break;
        if (op == OP_NAME && wc >= 3) {
            for (i = 0; i < n; i++) {
                if (v[i].id == code[at + 1]) {
                    size_t bytes = (wc - 2) * 4;
                    const char *s = (const char *)&code[at + 2];
                    size_t k = 0;
                    while (k < bytes && s[k] && k + 1 < sizeof(v[i].name)) {
                        v[i].name[k] = s[k];
                        k++;
                    }
                    v[i].name[k] = 0;
                }
            }
        } else if (op == OP_DECORATE && wc >= 4) {
            for (i = 0; i < n; i++) {
                if (v[i].id != code[at + 1]) continue;
                if (code[at + 2] == DEC_LOCATION) v[i].loc_word = at + 3;
                if (code[at + 2] == DEC_BINDING) v[i].bind_word = at + 3;
            }
        }
        at += wc;
    }
    return n;
}

/* An output taken out of a module: the variable, its stores, its name and decorations, its place in the entry point's
   interface. 0, nothing changed, when anything reads it or points into it. */
static int spv_drop_output(uint32_t *code, size_t *words, uint32_t id) {
    size_t at = 5, o = 5;
    while (at < *words) {
        uint32_t wc = code[at] >> 16, op = code[at] & 0xFFFFu, k;
        if (!wc || at + wc > *words) return 0;
        if ((op == OP_LOAD || op == OP_ACCESS_CHAIN || op == OP_IN_BOUNDS_ACCESS_CHAIN || op == OP_PTR_ACCESS_CHAIN) && wc >= 4 && code[at + 3] == id)
            return 0;
        if (op == OP_COPY_MEMORY && wc >= 3 && (code[at + 1] == id || code[at + 2] == id)) return 0;
        if (op == OP_FUNCTION_CALL) {
            for (k = 4; k < wc; k++) {
                if (code[at + k] == id) return 0;
            }
        }
        at += wc;
    }
    at = 5;
    while (at < *words) {
        uint32_t wc = code[at] >> 16, op = code[at] & 0xFFFFu, k, n;
        int drop = ((op == OP_NAME || op == OP_DECORATE || op == OP_DECORATE_STRING || op == OP_STORE) && wc >= 2 && code[at + 1] == id) ||
                   (op == OP_VARIABLE && wc >= 3 && code[at + 2] == id);
        if (drop) {
            at += wc;
            continue;
        }
        if (op == OP_ENTRY_POINT && wc > 3) {
            /* the model, the function, the name (a string: up to the word holding its terminating 0), the interface */
            uint32_t first = 3;
            while (first < wc) {
                uint32_t w = code[at + first++];
                if (!(w & 0xFFu) || !(w & 0xFF00u) || !(w & 0xFF0000u) || !(w & 0xFF000000u)) break;
            }
            for (k = 0, n = 0; k < wc; k++) {
                if (k >= first && code[at + k] == id) continue;
                code[o + n++] = code[at + k];
            }
            code[o] = (n << 16) | op;
            o += n;
            at += wc;
            continue;
        }
        memmove(code + o, code + at, (size_t)wc * 4u);
        o += wc;
        at += wc;
    }
    *words = o;
    return 1;
}

/* ---- ~Mod Shader Shadows ---- */

/* A mod's pixel shader reads the port's sun (made while the shadows or the clouds' shadows are on). */
static int mod_sun_on(void) {
    return port_on(PORT_MOD_SHADER_SHADOWS) && (port_on(PORT_DYNAMIC_SHADOWS) || port_on(PORT_CLOUD_SHADOWS));
}

/* What the wrapper reads: the table's cascades (binding 3), comparing sampler (4), maps (0) and samplers (2) as set 1,
   the sun's rows (vk_frame.c vk_sun_rows), the sun's light of the game (c1, c3). rfv_share: the share of the sun at the
   pixel (fc: its SV_Position) as the port's programs find it (vk_prog.c sun_term, the same readings): the point from
   the depth through the projection's inverse, the triangle's own normal, the cascade by the distance, its blockers
   along the receiver's plane and its penumbra, the compared readings in the cascade the penumbra calls for, faded at
   the range's end; times the clouds' map (its place and sampler bounded to the table, as the port's programs bound
   theirs: vk_prog.c K_TABLE_INDEX). */
static void sun_text(char *out, size_t cap) {
    snprintf(out, cap,
             "[[vk::binding(3, 1)]] Texture2DArray<float4> rfv_sm;\n"
             "[[vk::binding(4, 1)]] SamplerComparisonState rfv_cmp;\n"
             "[[vk::binding(0, 1)]] Texture2D<float4> rfv_t2d[%d];\n"
             "[[vk::binding(2, 1)]] SamplerState rfv_smp[%d];\n"
             "float4 rfv_sun[%d] : register(c%d);\n"
             "float4 rfv_mul(int k, float3 p) { return rfv_sun[k] * p.x + rfv_sun[k + 1] * p.y + rfv_sun[k + 2] * p.z + rfv_sun[k + 3]; }\n"
             "float rfv_rad(int c) { return c < 4 ? rfv_sun[25][c] : rfv_sun[27].x; }\n"
             "float rfv_dep(int c) { return c < 4 ? rfv_sun[26][c] : rfv_sun[27].y; }\n"
             "struct RfvC { float3 q; float2 dz; float t; };\n"
             "RfvC rfv_at(int c, float3 pe, float3 ng, float off) {\n"
             " RfvC a;\n"
             " float R = rfv_rad(c), D = rfv_dep(c);\n"
             " a.t = 2.0 * R / rfv_sun[34].w;\n"
             " int k = 5 + 4 * c;\n"
             " float3 v = (rfv_sun[k] * ng.x + rfv_sun[k + 1] * ng.y + rfv_sun[k + 2] * ng.z).xyz;\n"
             " float3 n = float3(v.xy * (2.0 * R * (rfv_sun[27].z / rfv_sun[34].w)), v.z * D);\n"
             " a.q = rfv_mul(k, pe + ng * off).xyz;\n"
             " a.q.z -= 0.1 * a.t / D;\n"
             " a.dz = -n.xy / (n.z < 0.0 ? min(n.z, -0.1) : max(n.z, 0.1)) * (a.t / D);\n"
             " return a;\n"
             "}\n"
             "float rfv_blockers(int c, RfvC a, float sr, out float hb, out float nc) {\n"
             " float side = rfv_sun[27].z, sum = 0.0, nb = 0.0;\n"
             " float eps = 0.75 * (abs(a.dz.x) + abs(a.dz.y)) + 0.5 * a.t / rfv_dep(c);\n"
             " for (int i = 0; i < 16; i++) {\n"
             "  float2 o;\n"
             "  if (i < 4) o = float2(i == 0 || i == 3 ? -1.0 : 1.0, i < 2 ? -1.0 : 1.0);\n"
             "  else { float g = float(i - 4) * 2.3999632; o = float2(cos(g), sin(g)) * (sqrt((float(i - 4) + 0.5) / 12.0) * sr); }\n"
             "  float4 d = rfv_sm.Gather(rfv_smp[0], float3(a.q.xy + o / side, float(c)));\n"
             "  float zp = a.q.z + dot(a.dz, o) - eps;\n"
             "  float4 b = 1.0 - step(zp, d);\n"
             "  sum += dot(b, zp - d);\n"
             "  nb += dot(b, 1.0);\n"
             "  if (i == 3) nc = nb;\n"
             " }\n"
             " hb = nb > 0.0 ? sum / nb * rfv_dep(c) : 0.0;\n"
             " return nb;\n"
             "}\n"
             "float rfv_pcf(int c, RfvC a, float rho) {\n"
             " float side = rfv_sun[27].z, lit = 0.0;\n"
             " for (int i = 0; i < 24; i++) {\n"
             "  float g = float(i) * 2.3999632;\n"
             "  float2 o = float2(cos(g), sin(g)) * (sqrt((float(i) + 0.5) / 24.0) * rho);\n"
             "  lit += rfv_sm.SampleCmpLevelZero(rfv_cmp, float3(a.q.xy + o / side, float(c)), a.q.z + dot(a.dz, o));\n"
             " }\n"
             " return lit / 24.0;\n"
             "}\n"
             "float rfv_part(int c, int n, float d, float3 pe, float3 ng) {\n"
             " float side = rfv_sun[34].w, off = 0.8 * rfv_rad(c) / side;\n"
             " RfvC a = rfv_at(c, pe, ng, off);\n"
             " if (a.q.x <= 0.0 || a.q.x >= 1.0 || a.q.y <= 0.0 || a.q.y >= 1.0) return 1.0;\n"
             " float hb, nc, sr = max(4.0, 0.3 / a.t);\n"
             " if (rfv_blockers(c, a, sr, hb, nc) < 0.5) return 1.0;\n"
             " float pm = min(hb * 0.5 * rfv_sun[28].y, 0.8 * sr * a.t);\n"
             " int cp = c;\n"
             " while (cp < n - 1 && pm > 0.6 * rfv_sun[34].z * 2.0 * rfv_rad(cp + 1) / side) cp++;\n"
             " int lo = c, hi = c + 1;\n"
             " float w = c < n - 1 ? smoothstep(0.8 * rfv_rad(c), 0.9 * rfv_rad(c), d) : 0.0;\n"
             " if (cp > c) {\n"
             "  lo = cp - 1;\n"
             "  hi = cp;\n"
             "  float wp = smoothstep(0.6, 1.0, pm / (rfv_sun[34].z * 2.0 * rfv_rad(cp) / side));\n"
             "  w = cp == c + 1 ? max(w, wp) : wp;\n"
             " }\n"
             " if (w <= 0.0 && max(pm / a.t, rfv_sun[34].z) <= 1.0) {\n"
             "  if (nc < 0.5) return 1.0;\n"
             "  if (nc > 15.5) return 0.0;\n"
             " }\n"
             " float v = 1.0;\n"
             " if (w < 1.0) {\n"
             "  RfvC b = lo == c ? a : rfv_at(lo, pe, ng, off);\n"
             "  v = rfv_pcf(lo, b, max(pm / b.t, rfv_sun[34].z));\n"
             " }\n"
             " if (w > 0.0) {\n"
             "  RfvC b = rfv_at(hi, pe, ng, off);\n"
             "  v = lerp(v, rfv_pcf(hi, b, max(pm / b.t, rfv_sun[34].z)), w);\n"
             " }\n"
             " return v;\n"
             "}\n"
             "float rfv_share(float4 fc) {\n"
             " if (rfv_sun[28].x < 0.5 && rfv_sun[33].x < 0.5) return 1.0;\n"
             " float2 nd = (fc.xy - rfv_sun[4].xy) / rfv_sun[4].zw * 2.0 - 1.0;\n"
             " float4 h = rfv_mul(0, float3(nd, fc.z * 2.0 - 1.0));\n"
             " float3 pe = h.xyz / h.w;\n"
             " float3 ng = cross(ddx(pe), ddy(pe));\n"
             " float nl = length(ng);\n"
             " ng = nl > 1e-12 ? ng / nl : float3(0.0, 0.0, 1.0);\n"
             " if (dot(ng, pe) > 0.0) ng = -ng;\n"
             " float v = 1.0;\n"
             " if (rfv_sun[28].x > 0.5) {\n"
             "  int n = int(rfv_sun[27].w);\n"
             "  float d = length(pe), e = rfv_rad(n - 1);\n"
             "  if (d < e) {\n"
             "   int c = 0;\n"
             "   while (c < n - 1 && d > 0.9 * rfv_rad(c)) c++;\n"
             "   v = rfv_part(c, n, d, pe, ng);\n"
             "   v = lerp(v, 1.0, smoothstep(rfv_sun[28].w * e, 0.98 * e, d));\n"
             "  }\n"
             "  v = lerp(1.0, v, rfv_sun[28].z);\n"
             " }\n"
             " if (rfv_sun[33].x > 0.5) {\n"
             "  float4 cu = rfv_mul(29, pe);\n"
             "  v *= rfv_t2d[min(uint(rfv_sun[34].x), %uu)].SampleLevel(rfv_smp[min(uint(rfv_sun[34].y), %uu)], cu.xy, 0.0).r;\n"
             " }\n"
             " return v;\n"
             "}\n",
             VK_TEX_MAX, VK_SAMPLERS, RFV_SUN_ROWS, HLSL_PS_SUN, (unsigned)VK_TEX_MAX - 1u, (unsigned)VK_SAMPLERS - 1u);
}

/* The mod's globals bound to its pixel registers c1 and c3 (the sun's light): made statics the wrapper sets, the
   registers read by the port's rfv_c1 and rfv_c3 in their place. Their names go to c1n, c3n (empty: none, or the
   register inside an array: the shader then keeps its own, without the sun's share). */
static void sun_globals(const char *text, Edits *ed, char *c1n, char *c3n) {
    const char *p = text, *line = text;
    int depth = 0;
    c1n[0] = c3n[0] = 0;
    for (; *p; p++) {
        if (*p == '{') depth++;
        else if (*p == '}') depth--;
        else if (*p == '\n') line = p + 1;
        else if (depth == 0 && strncmp(p, "register", 8) == 0 && (p == text || !ident_char(p[-1]))) {
            const char *q = skip_ws(p + 8), *colon = p, *end;
            char type[48], name[48], sem[24];
            int reg;
            if (*q != '(') continue;
            q = skip_ws(q + 1);
            if ((*q != 'c' && *q != 'C') || !isdigit((unsigned char)q[1])) continue;
            reg = atoi(q + 1);
            if (reg != 1 && reg != 3) continue;
            while (colon > line && *colon != ':') colon--;
            if (*colon != ':') continue;
            end = strchr(p, ';');
            if (!end) continue;
            parse_decl(line, colon, type, name, sem, 0);
            if (!name[0] || strncmp(name, "rfv_", 4) == 0 || (strchr(line, '[') && strchr(line, '[') < colon)) continue;
            {
                char with[160];
                const char *t0 = skip_ws(line);
                /* c1's uses that are the day's light read rfv_day_c1 (day_uses) */
                if (reg == 1)
                    snprintf(with, sizeof(with), "static %s %s; static %s rfv_day_c1; static float rfv_sunv; float4 rfv_c1 : register(c1)", type, name,
                             type);
                else snprintf(with, sizeof(with), "static %s %s; float4 rfv_c%d : register(c%d)", type, name, reg, reg);
                edit_add(ed, (size_t)(t0 - text), (size_t)(end - t0), with);
                str_copy(reg == 1 ? c1n : c3n, 48, name);
            }
            p = end;
        }
    }
}

/* ---- the light of the day in a mod's c1 (30 November 2026) ----
   The game gives a mod's pixel shader the sun's diffuse colour of the hour in c1 (the material's diffuse times the
   directional light, hlsl.c hlsl_material). The mods read it two ways: as the sun's light on the surface (times N.L,
   beside the ambient c0: "saturate(dot(worldLight, normal)) * diffuseColor + ambientColor") and as their measure of the
   day: SSTR's cars light the reflection of their environment map by it ("cubeDiffuse = diffuseColor + ..."), its
   tracks' windows and lamps glow as it falls ("day = (diffuseColor.r + diffuseColor.g + diffuseColor.b) / 3"), its
   wet roads mirror by it. The port's sun share (shadows and clouds) belongs to the first only: a car under a closed
   deck lost its reflection with the sun (the user's report, the Shift Street's 360 Modena, 30 November 2026). The
   second reads the scene's light instead: c1 times sky_day_scale (the light the weather leaves the scene on level
   ground, of the clear sky's at that hour; 1 under a clear sky, as the game). A use of c1 is the sun's when its product
   holds a dot product with the light (the light's register c2, a name holding "light", or a value made from them) or a
   value made from one, or when its sum holds the ambient c0; any other use is the day's. A highlight the day scales (a
   value made from a dot product with the light and from none of c0, c1, c3, met in a product with a value of the day:
   ANT's "specular * day", its "(cube + specular2) * fresnel") takes the share itself (rfv_sunv), so that the sun's
   highlights stay in the shadow while the reflection keeps the day's light. A shader that writes c1 keeps one c1. */

/* The name of the global bound to pixel register c<reg> (outside any brace), 0 when none. */
static int reg_global_name(const char *text, int reg, char *name, size_t cap) {
    const char *p = text, *line = text;
    int depth = 0;
    name[0] = 0;
    for (; *p; p++) {
        if (*p == '{') depth++;
        else if (*p == '}') depth--;
        else if (*p == '\n') line = p + 1;
        else if (depth == 0 && strncmp(p, "register", 8) == 0 && (p == text || !ident_char(p[-1]))) {
            const char *q = skip_ws(p + 8), *colon = p;
            char type[48], nm[48], sem[24];
            if (*q != '(') continue;
            q = skip_ws(q + 1);
            if ((*q != 'c' && *q != 'C') || !isdigit((unsigned char)q[1]) || atoi(q + 1) != reg) continue;
            while (colon > line && *colon != ':') colon--;
            if (*colon != ':') continue;
            parse_decl(line, colon, type, nm, sem, 0);
            if (!nm[0]) continue;
            str_copy(name, cap, nm);
            return 1;
        }
    }
    return 0;
}

#define DAY_NAMES 96
typedef struct DayNames {
    char n[DAY_NAMES][48];
    int count;
} DayNames;

static int names_has(const DayNames *s, const char *a, size_t len) {
    int i;
    for (i = 0; i < s->count; i++) {
        if (strlen(s->n[i]) == len && strncmp(s->n[i], a, len) == 0) return 1;
    }
    return 0;
}

static void names_add(DayNames *s, const char *a, size_t len) {
    if (!len || len >= sizeof(s->n[0]) || names_has(s, a, len) || s->count >= DAY_NAMES) return;
    memcpy(s->n[s->count], a, len);
    s->n[s->count][len] = 0;
    s->count++;
}

static int id_lighty(const char *id, size_t len) {
    size_t i;
    for (i = 0; i + 5 <= len; i++) {
        if (strncasecmp(id + i, "light", 5) == 0) return 1;
    }
    return 0;
}

/* [a, b) holds an identifier of the set (not a member), or, with lighty, any name holding "light". */
static int ids_hold(const char *a, const char *b, const DayNames *set, int lighty) {
    const char *p = a;
    while (p < b) {
        if ((isalpha((unsigned char)*p) || *p == '_') && (p == a || !ident_char(p[-1]))) {
            const char *e = p;
            int member = p > a && p[-1] == '.';
            while (e < b && ident_char(*e)) e++;
            if (lighty && id_lighty(p, (size_t)(e - p))) return 1;
            if (set && !member && names_has(set, p, (size_t)(e - p))) return 1;
            p = e;
        } else {
            p++;
        }
    }
    return 0;
}

/* [a, b) holds a dot product with the light: dot( whose arguments hold an identifier of L or a name with "light". */
static int has_light_dot(const char *a, const char *b, const DayNames *L) {
    const char *p;
    for (p = a; p + 3 <= b; p++) {
        if (strncmp(p, "dot", 3) == 0 && (p == a || !ident_char(p[-1])) && (p + 3 >= b || !ident_char(p[3]))) {
            const char *q = p + 3, *e;
            int depth = 0;
            while (q < b && isspace((unsigned char)*q)) q++;
            if (q >= b || *q != '(') continue;
            for (e = q; e < b; e++) {
                if (*e == '(') depth++;
                else if (*e == ')' && --depth == 0) break;
            }
            if (ids_hold(q + 1, e, L, 1)) return 1;
        }
    }
    return 0;
}

/* A statement [s0, s1) as an assignment: its operator's '=', its kind ('=' or the compound's '*', '+', '-', '/'), the
   base name of its target (the first identifier of the chain before the operator). 0 when it is none. */
static int stmt_assign(const char *s0, const char *s1, const char **eq, char *op, const char **base, size_t *blen) {
    const char *p;
    int depth = 0;
    for (p = s0; p < s1; p++) {
        if (*p == '(' || *p == '[') depth++;
        else if (*p == ')' || *p == ']') depth--;
        else if (*p == '=' && depth == 0) {
            const char *e, *b;
            if (p + 1 < s1 && p[1] == '=') return 0;
            if (p > s0 && (p[-1] == '=' || p[-1] == '!' || p[-1] == '<' || p[-1] == '>')) return 0;
            *op = p > s0 && strchr("*+-/", p[-1]) ? p[-1] : '=';
            e = p - (*op != '=' ? 1 : 0);
            while (e > s0 && isspace((unsigned char)e[-1])) e--;
            b = e;
            while (b > s0 && (ident_char(b[-1]) || b[-1] == '.' || b[-1] == '[' || b[-1] == ']')) b--;
            while (b < e && !(isalpha((unsigned char)*b) || *b == '_')) b++;
            if (b >= e) return 0;
            *base = b;
            *blen = 0;
            while (b + *blen < e && ident_char(b[*blen])) (*blen)++;
            *eq = p;
            return 1;
        }
    }
    return 0;
}

/* The product about [lo, hi) in [s0, s1), out through the parentheses that hold only it (a group, saturate, a
   constructor). */
static void day_term(const char *s0, const char *s1, const char **lo, const char **hi) {
    const char *a = *lo, *b = *hi;
    for (;;) {
        const char *i = a - 1, *j = b;
        int depth = 0;
        for (; i >= s0; i--) {
            if (*i == ')') depth++;
            else if (*i == '(') {
                if (!depth) break;
                depth--;
            } else if (!depth && strchr("+-,=?:<>;", *i)) break;
        }
        depth = 0;
        for (; j < s1; j++) {
            if (*j == '(') depth++;
            else if (*j == ')') {
                if (!depth) break;
                depth--;
            } else if (!depth && strchr("+-,=?:<>;", *j)) break;
        }
        if (i >= s0 && j < s1 && *i == '(' && *j == ')') {
            const char *f = i;
            size_t fl = 0;
            while (f > s0 && isspace((unsigned char)f[-1])) f--;
            while (f - fl > s0 && ident_char(*(f - fl - 1))) fl++;
            if (fl == 0 || (fl == 8 && strncmp(f - 8, "saturate", 8) == 0) ||
                (fl == 5 && (strncmp(f - 5, "half4", 5) == 0 || strncmp(f - 5, "half3", 5) == 0)) ||
                (fl == 6 && (strncmp(f - 6, "float4", 6) == 0 || strncmp(f - 6, "float3", 6) == 0))) {
                a = f - fl;
                b = j + 1;
                continue;
            }
        }
        *lo = i + 1;
        *hi = j;
        return;
    }
}

/* The innermost group about p in [s0, s1): from an opening parenthesis, a ',' or '=' (or the start) to its closing
   one, a ',' (or the end). */
static void day_sum(const char *s0, const char *s1, const char *p, const char **lo, const char **hi) {
    const char *i = p, *j = p;
    int depth = 0;
    for (; i >= s0; i--) {
        if (*i == ')') depth++;
        else if (*i == '(') {
            if (!depth) break;
            depth--;
        } else if (!depth && (*i == ',' || *i == '=' || *i == ';')) break;
    }
    depth = 0;
    for (; j < s1; j++) {
        if (*j == '(') depth++;
        else if (*j == ')') {
            if (!depth) break;
            depth--;
        } else if (!depth && (*j == ',' || *j == ';')) break;
    }
    *lo = i + 1;
    *hi = j;
}

/* Whether a product about the use at [q, q + n) of a statement [s0, s1), or one about a group holding it (out through
   the parentheses, a call's own among them), holds a name of the set. */
static int products_hold(const char *s0, const char *s1, const char *q, size_t n, const DayNames *set) {
    const char *lo = q, *hi = q + n;
    for (;;) {
        const char *i, *j;
        int depth = 0;
        day_term(s0, s1, &lo, &hi);
        if (ids_hold(lo, hi, set, 0)) return 1;
        /* the group about it: its opening parenthesis (and the call's name), its closing one */
        for (i = lo - 1; i >= s0; i--) {
            if (*i == ')') depth++;
            else if (*i == '(') {
                if (!depth) break;
                depth--;
            }
        }
        if (i < s0) return 0;
        depth = 0;
        for (j = hi; j < s1; j++) {
            if (*j == '(') depth++;
            else if (*j == ')') {
                if (!depth) break;
                depth--;
            }
        }
        if (j >= s1) return 0;
        while (i > s0 && isspace((unsigned char)i[-1])) i--;
        while (i > s0 && ident_char(i[-1])) i--;
        lo = i;
        hi = j + 1;
    }
}

/* Each statement inside a function: fn(ctx, its start, its end). */
static void each_stmt(const char *text, void (*fn)(void *ctx, const char *s0, const char *s1), void *ctx) {
    const char *p, *s0;
    int depth = 0;
    for (p = s0 = text;; p++) {
        if (!*p || *p == ';' || *p == '{' || *p == '}') {
            if (depth > 0) fn(ctx, s0, p);
            if (!*p) break;
            if (*p == '{') depth++;
            else if (*p == '}') depth--;
            s0 = p + 1;
        }
    }
}

typedef struct DayScan {
    const char *text, *c1n, *c3n;
    size_t n1;
    DayNames *L, *S, *A, *D, *own;
    Edits *ed;
    size_t at[64];
    int nday, sun, writes, changed;
    const char *name; /* the name a pass looks at */
    size_t nlen;
    int hit;
} DayScan;

/* L and S through the assignments. */
static void scan_ls(void *ctx, const char *s0, const char *s1) {
    DayScan *d = ctx;
    const char *eq, *base;
    size_t bl;
    char op;
    if (!stmt_assign(s0, s1, &eq, &op, &base, &bl)) return;
    if (ids_hold(eq + 1, s1, d->L, 1)) names_add(d->L, base, bl);
    if (has_light_dot(eq + 1, s1, d->L) || ids_hold(eq + 1, s1, d->S, 0)) names_add(d->S, base, bl);
}

static int at_name(const char *s0, const char *s1, const char *q, const char *nm, size_t nl) {
    return strncmp(q, nm, nl) == 0 && !(q > s0 && (ident_char(q[-1]) || q[-1] == '.')) && !(q + nl < s1 && ident_char(q[nl]));
}

/* The uses of c1: the sun's or the day's; the day's renamed, their values (D) gathered. */
static void scan_c1(void *ctx, const char *s0, const char *s1) {
    DayScan *d = ctx;
    const char *q, *eq = 0, *base = 0;
    size_t bl = 0;
    char op = 0;
    int assign = stmt_assign(s0, s1, &eq, &op, &base, &bl);
    if (d->writes) return;
    if (assign && bl == d->n1 && strncmp(base, d->c1n, d->n1) == 0) {
        d->writes = 1;
        return;
    }
    for (q = s0; q + d->n1 <= s1; q++) {
        const char *lo = q, *hi = q + d->n1, *sl, *sh;
        int is_sun;
        if (!at_name(s0, s1, q, d->c1n, d->n1)) continue;
        day_term(s0, s1, &lo, &hi);
        day_sum(s0, s1, q, &sl, &sh);
        is_sun = has_light_dot(lo, hi, d->L) || ids_hold(lo, hi, d->S, 0) || ids_hold(sl, sh, d->A, 0);
        /* a compound product into a value of the sun (specular *= ... c1), a compound sum into the ambient */
        if (assign && op == '*' && names_has(d->S, base, bl)) is_sun = 1;
        if (assign && op != '=' && names_has(d->A, base, bl)) is_sun = 1;
        if (is_sun) d->sun++;
        else {
            if (d->nday < (int)(sizeof(d->at) / sizeof(d->at[0]))) d->at[d->nday++] = (size_t)(q - d->text);
            if (assign) names_add(d->D, base, bl);
        }
        q += d->n1 - 1;
    }
}

/* D through the assignments: a value made from a value of the day is one. */
static void scan_d(void *ctx, const char *s0, const char *s1) {
    DayScan *d = ctx;
    const char *eq, *base;
    size_t bl;
    char op;
    int n0 = d->D->count;
    if (stmt_assign(s0, s1, &eq, &op, &base, &bl) && ids_hold(eq + 1, s1, d->D, 0)) names_add(d->D, base, bl);
    if (d->D->count != n0) d->changed = 1;
}

/* For the name looked at (a value of the sun): an assignment of it that holds a light of the game (c0, c1, c3: it has
   its share already) or itself; a use of it in a product with a value of the day. */
static void scan_name(void *ctx, const char *s0, const char *s1) {
    DayScan *d = ctx;
    const char *q, *eq = 0, *base = 0;
    size_t bl = 0;
    char op = 0;
    int assign = stmt_assign(s0, s1, &eq, &op, &base, &bl);
    if (assign && bl == d->nlen && strncmp(base, d->name, bl) == 0) {
        DayNames self;
        self.count = 0;
        names_add(&self, d->name, d->nlen);
        if (ids_hold(eq + 1, s1, d->own, 0) || (op == '=' && ids_hold(eq + 1, s1, &self, 0))) d->hit = -1;
        return;
    }
    for (q = assign ? eq + 1 : s0; d->hit >= 0 && q + d->nlen <= s1; q++) {
        if (!at_name(s0, s1, q, d->name, d->nlen)) continue;
        if (products_hold(s0, s1, q, d->nlen, d->D)) d->hit = d->hit < 0 ? -1 : 1;
        q += d->nlen - 1;
    }
}

/* Its plain assignments take the share: "name... = (X) * rfv_sunv;". */
static void scan_share(void *ctx, const char *s0, const char *s1) {
    DayScan *d = ctx;
    const char *eq, *base;
    size_t bl;
    char op;
    if (!stmt_assign(s0, s1, &eq, &op, &base, &bl) || op != '=' || bl != d->nlen || strncmp(base, d->name, bl) != 0) return;
    edit_add(d->ed, (size_t)(eq + 1 - d->text), 0, " (");
    edit_add(d->ed, (size_t)(s1 - d->text), 0, ") * rfv_sunv");
    d->changed++;
}

/* The uses of c1 (its global named c1n) that are the day's, renamed rfv_day_c1 by edits; the values of the sun's shape
   that meet a value of the day (a highlight scaled by the mod's day) given the share themselves. Returns the day's uses
   (0: none, or a shader that writes c1); *sun the uses kept as the sun's (-1: c1 written), *hl the values given the
   share. */
static int day_uses(const char *text, Edits *ed, const char *c1n, int *sun, int *hl) {
    char c0n[48], c2n[48], c3n[48];
    DayScan d;
    int pass, i, k;
    memset(&d, 0, sizeof(d));
    *sun = *hl = 0;
    d.text = text;
    d.c1n = c1n;
    d.n1 = strlen(c1n);
    d.ed = ed;
    d.L = calloc(1, sizeof(DayNames));
    d.S = calloc(1, sizeof(DayNames));
    d.A = calloc(1, sizeof(DayNames));
    d.D = calloc(1, sizeof(DayNames));
    d.own = calloc(1, sizeof(DayNames));
    if (!d.L || !d.S || !d.A || !d.D || !d.own || !d.n1) goto out;
    if (reg_global_name(text, 0, c0n, sizeof(c0n))) {
        names_add(d.A, c0n, strlen(c0n));
        names_add(d.own, c0n, strlen(c0n));
    }
    if (reg_global_name(text, 2, c2n, sizeof(c2n))) names_add(d.L, c2n, strlen(c2n));
    if (reg_global_name(text, 3, c3n, sizeof(c3n))) names_add(d.own, c3n, strlen(c3n));
    names_add(d.own, c1n, d.n1);
    for (pass = 0; pass < 3; pass++) each_stmt(text, scan_ls, &d);
    each_stmt(text, scan_c1, &d);
    if (d.writes) {
        *sun = -1;
        d.nday = 0;
        goto out;
    }
    for (pass = 0; pass < 8; pass++) {
        d.changed = 0;
        each_stmt(text, scan_d, &d);
        if (!d.changed) break;
    }
    /* the highlights the day scales: their own share (the share left on c1 no longer reaches them) */
    if (d.nday > 0) {
        for (i = 0; i < d.S->count; i++) {
            if (names_has(d.D, d.S->n[i], strlen(d.S->n[i]))) continue;
            d.name = d.S->n[i];
            d.nlen = strlen(d.name);
            d.hit = 0;
            each_stmt(text, scan_name, &d);
            if (d.hit > 0) {
                d.changed = 0;
                each_stmt(text, scan_share, &d);
                if (d.changed) (*hl)++;
            }
        }
    }
    for (k = 0; k < d.nday; k++) edit_add(ed, d.at[k], d.n1, "rfv_day_c1");
    *sun = d.sun;
out:
    free(d.L);
    free(d.S);
    free(d.A);
    free(d.D);
    free(d.own);
    return d.nday;
}

/* The wrapper around the entry of the edited text: the same parameters and the pixel's position, the sun's light of
   the game set times the share, the entry called. Appended to text (reallocated); 0 when the entry is not found. */
static char *sun_wrap(char *text, const char *entry, const char *c1n, const char *c3n) {
    Parsed *ps = calloc(1, sizeof(Parsed));
    const char *open, *close, *t;
    char *out = 0, names[512];
    size_t n, cap, k = 0;
    int i, depth = 0, np;
    if (!ps) return 0;
    parse_entry(text, entry, ps);
    if (!ps->e.found) {
        free(ps);
        return 0;
    }
    t = text + ps->e.sig0;
    open = strchr(t, '(');
    if (!open || open >= text + ps->e.sig1) {
        free(ps);
        return 0;
    }
    for (close = open; *close; close++) {
        if (*close == '(') depth++;
        else if (*close == ')' && --depth == 0) break;
    }
    names[0] = 0;
    np = ps->e.np;
    for (i = 0; i < np; i++) k += (size_t)snprintf(names + k, sizeof(names) - k, "%s%s", i ? ", " : "", ps->e.p[i].name);
    n = strlen(text);
    cap = n + (size_t)(close - open) + strlen(ps->e.ret) + (text + ps->e.sig1 - close) + 1024;
    out = malloc(cap);
    if (!out) {
        free(ps);
        return 0;
    }
    k = (size_t)snprintf(out, cap, "%s\n%s rfv_sun_ps(%.*s%sfloat4 rfv_fc : SV_Position)%.*s\n{\n float rfv_v = rfv_share(rfv_fc);\n", text, ps->e.ret,
                         (int)(close - open - 1), open + 1, np ? ", " : "", (int)(text + ps->e.sig1 - close - 1), close + 1);
    if (c1n[0]) {
        k += (size_t)snprintf(out + k, cap - k, " %s = rfv_c1 * rfv_v;\n", c1n);
        /* the day's light (day_uses): c1 times the scene's (row 33's z, sky_day_scale; 0 when the rows are not set) */
        k += (size_t)snprintf(out + k, cap - k, " rfv_day_c1 = rfv_c1 * (rfv_sun[33].z > 0.0 ? rfv_sun[33].z : 1.0);\n rfv_sunv = rfv_v;\n");
    }
    if (c3n[0]) k += (size_t)snprintf(out + k, cap - k, " %s = float4(rfv_c3.rgb * rfv_v, rfv_c3.a);\n", c3n);
    snprintf(out + k, cap - k, " return %s(%s);\n}\n", entry, names);
    free(ps);
    free(text);
    return out;
}

/* ---- the program ---- */

static char *prepare(const HlslShader *s, int pixel, Parsed *ps, int *regs, int port[3], char *err, size_t cap, const char **entry_out,
                     int day[3]) {
    const ShDef *def = s->def;
    const char *src = pixel ? s->ps : s->vs, *defs = pixel ? def->ps_defs : def->vs_defs, *entry = pixel ? s->ps_entry : s->vs_entry;
    int sun = pixel && mod_sun_on();
    char sun_src[12288], c1n[48], c3n[48];
    size_t n;
    char *joined, *pp, *out;
    Edits *ed = calloc(1, sizeof(Edits));
    sun_src[0] = 0;
    if (sun) sun_text(sun_src, sizeof(sun_src));
    n = strlen(defs) + strlen(sun_src) + strlen(src) + 2;
    joined = malloc(n);
    *entry_out = entry;
    if (!joined || !ed) {
        free(joined);
        free(ed);
        return 0;
    }
    snprintf(joined, n, "%s%s%s", defs, sun_src, src);
    pp = vk_hlsl_preprocess(joined, pixel, err, cap);
    free(joined);
    if (!pp) {
        free(ed);
        return 0;
    }
    memset(ps, 0, sizeof(*ps));
    parse_structs(pp, ps);
    parse_entry(pp, entry, ps);
    if (!ps->e.found) {
        snprintf(err, cap, "entry %s not found", entry);
        free(pp);
        free(ed);
        return 0;
    }
    /* the outputs named for Vulkan: the entry's signature, and the struct it returns */
    rename_semantics(pp, ps->e.sig0, ps->e.sig1, pixel, ed);
    {
        const Struct *r = struct_of(ps, ps->e.ret);
        int i;
        if (r) rename_semantics(pp, r->body0, r->body1, pixel, ed);
        /* out parameters of a struct type too */
        for (i = 0; i < ps->e.np; i++) {
            const Struct *o = ps->e.p[i].out ? struct_of(ps, ps->e.p[i].type) : 0;
            if (o && o != r) rename_semantics(pp, o->body0, o->body1, pixel, ed);
        }
        if (!pixel) {
            /* input parameters keep POSITION: undo a rename inside an input struct's body (shared with the output) */
        }
    }
    quiet_registers(pp, ed);
    port[0] = port[1] = port[2] = -1;
    day[0] = day[1] = day[2] = 0;
    if (sun) {
        sun_globals(pp, ed, c1n, c3n);
        if (c1n[0]) day[0] = day_uses(pp, ed, c1n, &day[1], &day[2]);
    }
    *regs = place_registers(pp, s, pixel, ed, port);
    out = edits_apply(pp, ed, "#pragma pack_matrix(row_major)\n");
    free(pp);
    free(ed);
    if (sun && out) {
        /* the port's entry around the mod's: its parameters, and the inputs' semantics read from it */
        char *w = sun_wrap(out, entry, c1n, c3n);
        if (w) {
            out = w;
            memset(ps, 0, sizeof(*ps));
            parse_structs(out, ps);
            parse_entry(out, "rfv_sun_ps", ps);
            *entry_out = "rfv_sun_ps";
        } else {
            port[2] = -1;
        }
    }
    return out;
}

static void log_refusal(const ShDef *def, int pixel, const char *err) {
    char line[900];
    snprintf(line, sizeof(line), "shaders: mod %s does not compile on the PC (%s, glslang): %s", def->name, pixel ? "pixel" : "vertex", err);
    shaders_log(line);
    pc_log("%s", line);
}

GfxProg *vk_hlsl_make(const HlslShader *s) {
    const ShDef *def = s->def;
    Parsed *pv = calloc(1, sizeof(Parsed)), *pp = calloc(1, sizeof(Parsed));
    char err[800], *vtext = 0, *ptext = 0;
    uint32_t *vcode = 0, *pcode = 0;
    size_t vwords = 0, pwords = 0;
    SpvVar vars[64];
    int nv, i, other = 0, vregs = 24, pregs = 5, vport[3], pport[3] = {-1, -1, -1}, day[3] = {0, 0, 0};
    const char *ventry = s->vs_entry, *pentry = s->ps_entry;
    GfxProg *p = 0;
    if (!pv || !pp) goto done;
    vtext = prepare(s, 0, pv, &vregs, vport, err, sizeof(err), &ventry, day);
    if (!vtext) {
        log_refusal(def, 0, err);
        goto done;
    }
    ptext = prepare(s, 1, pp, &pregs, pport, err, sizeof(err), &pentry, day);
    if (!ptext) {
        log_refusal(def, 1, err);
        goto done;
    }
    vcode = vk_spirv(vtext, 0, 1, ventry, &vwords, err, sizeof(err));
    if (!vcode) {
        log_refusal(def, 0, err);
        goto done;
    }
    pcode = vk_spirv(ptext, 1, 1, pentry, &pwords, err, sizeof(err));
    if (!pcode) {
        log_refusal(def, 1, err);
        goto done;
    }
    p = calloc(1, sizeof(*p));
    if (!p) goto done;
    p->mod = 1;
    p->hs = s;
    p->key.mod = 1;
    p->cube_unit = -1;
    p->port_reg[0] = pport[0];
    p->port_reg[1] = pport[1];
    p->port_reg[2] = pport[2];
    for (i = 0; i < 9; i++) p->vs_loc[i] = -1;
    /* the vertex shader: inputs on the port's arrays, outputs placed by their semantics, its registers block */
    nv = spv_vars(vcode, vwords, vars, 64);
    for (i = 0; i < nv; i++) {
        const char *sem = semantic_of(pv, vars[i].name);
        if (vars[i].storage == SC_INPUT && vars[i].loc_word) {
            int a = input_array(sem);
            if (a >= 0 && p->vs_loc[a] < 0) p->vs_loc[a] = (int)vcode[vars[i].loc_word];
            else if (p->n_extra < 8) p->vs_extra[p->n_extra++] = (int)vcode[vars[i].loc_word];
        } else if (vars[i].storage == SC_OUTPUT && vars[i].loc_word) {
            int k;
            if (sem_is(sem, "FOG", &k)) p->writes_fog = 1;
            vcode[vars[i].loc_word] = (uint32_t)varying_location(sem, &other);
        } else if (vars[i].storage == SC_UNIFORM && vars[i].bind_word) {
            vcode[vars[i].bind_word] = 0;
        } else if (vars[i].storage == SC_UNIFORM_CONSTANT && vars[i].bind_word) {
            vcode[vars[i].bind_word] += 2;
        }
    }
    other = 0;
    nv = spv_vars(pcode, pwords, vars, 64);
    for (i = 0; i < nv; i++) {
        const char *sem = semantic_of(pp, vars[i].name);
        if (vars[i].storage == SC_INPUT && vars[i].loc_word) pcode[vars[i].loc_word] = (uint32_t)varying_location(sem, &other);
        else if (vars[i].storage == SC_UNIFORM && vars[i].bind_word) pcode[vars[i].bind_word] = 1;
        else if (vars[i].storage == SC_UNIFORM_CONSTANT && vars[i].bind_word && strncmp(vars[i].name, "rfv_", 4) != 0) pcode[vars[i].bind_word] += 2;
    }
    /* the vertex outputs no pixel input reads (Direct3D's fixed fog, a coordinate left over) taken out, as the Vita does
       with FOG: Vulkan would warn about each */
    {
        uint32_t in[64], drop[64];
        int nin = 0, ndrop = 0, k;
        nv = spv_vars(pcode, pwords, vars, 64);
        for (i = 0; i < nv; i++) {
            if (vars[i].storage == SC_INPUT && vars[i].loc_word) in[nin++] = pcode[vars[i].loc_word];
        }
        nv = spv_vars(vcode, vwords, vars, 64);
        for (i = 0; i < nv; i++) {
            int read = 0;
            if (vars[i].storage != SC_OUTPUT || !vars[i].loc_word) continue;
            for (k = 0; k < nin; k++) read |= in[k] == vcode[vars[i].loc_word];
            if (!read) drop[ndrop++] = vars[i].id;
        }
        for (k = 0; k < ndrop; k++) spv_drop_output(vcode, &vwords, drop[k]);
    }
    cube_samplers(ptext, p->cube_sampler);
    /* the register files, as placed in the text */
    p->nvregs = vregs;
    p->npregs = pregs;
    if (p->nvregs > 1024) p->nvregs = 1024;
    if (p->npregs > 256) p->npregs = 256;
    p->vregs = calloc((size_t)p->nvregs, 16);
    p->pregs = calloc((size_t)p->npregs, 16);
    /* the modules (not while the device is lost: made with it) and their SPIR-V, kept for a device made again */
    p->vs = vk_live() ? vk_shader_module(vcode, vwords) : 0;
    p->fs = vk_live() ? vk_shader_module(pcode, pwords) : 0;
    if (!p->vregs || !p->pregs || (vk_live() && (!p->vs || !p->fs)) || !vk_prog_register(p)) {
        if (p->vs) vkDestroyShaderModule(VC.device, p->vs, 0);
        if (p->fs) vkDestroyShaderModule(VC.device, p->fs, 0);
        free(p->vregs);
        free(p->pregs);
        free(p);
        p = 0;
        goto done;
    }
    p->vs_code = vcode;
    p->vs_words = vwords;
    p->fs_code = pcode;
    p->fs_words = pwords;
    vcode = pcode = 0;
    vk_pipeline_prewarm(p);
    {
        char line[400], dayl[120];
        dayl[0] = 0;
        if (p->port_reg[2] >= 0 && (day[0] > 0 || day[1] < 0))
            {
                if (day[1] < 0) snprintf(dayl, sizeof(dayl), "; c1 written by the shader: one c1");
                else snprintf(dayl, sizeof(dayl), "; c1 read %d times as the sun's light, %d as the day's, %d highlights given the share", day[1], day[0], day[2]);
            }
        snprintf(line, sizeof(line), "shaders: mod %s compiled on the PC (glslang, HLSL DX9): %d vertex and %d pixel registers, inputs at %d/%d/%d/%d/%d/%d/%d/%d/%d%s%s%s",
                 def->name, p->nvregs, p->npregs, p->vs_loc[0], p->vs_loc[1], p->vs_loc[2], p->vs_loc[3], p->vs_loc[4], p->vs_loc[5], p->vs_loc[6],
                 p->vs_loc[7], p->vs_loc[8],
                 s->fog ? ", Direct3D's alpha test and fixed fog after its pixel shader" : p->writes_fog ? ", writes FOG (Direct3D's fixed fog not applied)" : "",
                 p->port_reg[2] >= 0 ? ", the port's sun shadows (~Mod Shader Shadows)" : "", dayl);
        shaders_log(line);
    }
done:
    free(vtext);
    free(ptext);
    free(vcode);
    free(pcode);
    free(pv);
    free(pp);
    return p;
}

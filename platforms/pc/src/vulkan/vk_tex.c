/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * Textures of the Vulkan renderer (gfx.h "textures"; docs/PORTING_PC.md "Rendering (step C)"), in the formats of the
 * game's files, as the game keeps them:
 *   - a DDS keeps its blocks: DXT1 as BC1 (one-bit alpha), DXT2 / DXT3 as BC2, DXT4 / DXT5 as BC3, its stored levels
 *     (mip_mode 1 and more), the detail skip taking the file's own smaller level (image_dds_level); an uncompressed DDS
 *     becomes RGBA8, level by level from the file;
 *   - a BMP / TGA / JPEG is decoded (the colour key of the base maps, none for the other stages) at its level, its
 *     levels made by halving (2 x 2 boxes, as the console's port does);
 *   - cube maps are real cube maps, sampled by the reflection's direction (no longitude / latitude resample);
 *   - no recompression, no size cap (port.h, PC column);
 *   - the sampling follows mip_mode: one level, the nearest level (Texture Filter "Bilinear"), two levels blended
 *     ("Trilinear"), blended with the anisotropy X2 to X16 (the anisotropic filters).
 * Every texture has a place in one bindless table (sampled images and cube maps by the same index, the samplers
 * apart); the programs read the place and the sampler pushed with each draw.
 */
#include "vk_int.h"

#include "glview.h"
#include "image.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

VkTex vk_tex[VK_TEX_MAX];
static int g_free_slots[VK_TEX_MAX], g_nfree, g_next = 0;
static VkDescriptorSetLayout g_layout;
static VkDescriptorPool g_pool;
static VkDescriptorSet g_set;
static VkSampler g_samplers[VK_SAMPLERS];
/* The port's sun cascades (game/gfx.h gfx_sun_*): their maps' view (binding 3, set by vk_frame.c) and the comparing
   sampler that reads them (binding 4: linear, the depth "<=", white beyond the edges). */
static VkSampler g_cmp;
static VkImageView g_sun_view;
/* Samplers past the VK_SAMPLER_BASE first: a base sampler with a level bias (spec_materiaux_textures 5: the
   game's D3DSAMP_MIPMAPLODBIAS, the stage's bias), made when a draw first asks for it and written into the table. */
static int g_sampler_n;
static int g_bias_base[VK_SAMPLERS];
static float g_bias_value[VK_SAMPLERS];
static unsigned g_bias_addr[VK_SAMPLERS]; /* the addressing asked with it (gfx.h GFX_ADDR_SET ...), 0 the base's own */
static unsigned g_default[3], g_black_cube;
static unsigned g_count;
static uint64_t g_bytes;

VkDescriptorSetLayout vk_tex_set_layout(void) {
    return g_layout;
}

VkDescriptorSet vk_tex_set(void) {
    return g_set;
}

VkSampler vk_tex_sampler(int index) {
    return g_samplers[index >= 0 && index < VK_SAMPLERS ? index : 0];
}

int vk_tex_index(unsigned tex) {
    int i = (int)tex - 1;
    /* a place whose image is not made (the device lost and not made again yet) reads as no texture */
    return tex && i >= 0 && i < VK_TEX_MAX && vk_tex[i].used && vk_tex[i].view ? i : -1;
}

/* The place of a handle, made or not. */
static int tex_slot(unsigned tex) {
    int i = (int)tex - 1;
    return tex && i >= 0 && i < VK_TEX_MAX && vk_tex[i].used ? i : -1;
}

void vk_tex_figures(unsigned *count, uint64_t *bytes) {
    *count = g_count;
    *bytes = g_bytes;
}

/* ---- the table ---- */

static int slot_take(void) {
    if (g_nfree) return g_free_slots[--g_nfree];
    if (g_next < VK_TEX_MAX) return g_next++;
    return -1;
}

/* The diagnostic option Checkpoints (vk_frame.c): the name each place's texture was made from (its file, a render
   target's role), for the journal at a device's loss. Kept only with the option. */
static char (*g_names)[32];
/* Each place's writes (its descriptor written, the place given back): a draw's places compared at its submission and
   once its frame is done tell a place written over while a frame in flight could read it. */
static uint32_t g_gen[VK_TEX_MAX];

uint32_t vk_tex_gen(int slot) {
    return slot >= 0 && slot < VK_TEX_MAX ? g_gen[slot] : 0;
}

int vk_tex_live(int slot, int cube) {
    /* it holds a texture of that kind (a texture let go of keeps its view until its place is given back, two frames
       later; a place without one holds the defaults, table_fill) */
    return slot >= 0 && slot < VK_TEX_MAX && vk_tex[slot].view && vk_tex[slot].cube == cube;
}

int vk_tex_samplers(void) {
    return g_sampler_n;
}

void vk_tex_note(unsigned tex, const char *name) {
    int i = (int)tex - 1;
    if (!VC.checkpoints || i < 0 || i >= VK_TEX_MAX) return;
    if (!g_names) g_names = calloc(VK_TEX_MAX, sizeof(*g_names));
    if (g_names) snprintf(g_names[i], sizeof(g_names[i]), "%s", name ? name : "");
}

const char *vk_tex_name(int slot) {
    return g_names && slot >= 0 && slot < VK_TEX_MAX ? g_names[slot] : 0;
}

static void table_fill(int first, int count);

void vk_tex_slot_release(int slot) {
    if (slot < 0 || slot >= VK_TEX_MAX) return;
    memset(&vk_tex[slot], 0, sizeof(VkTex));
    if (g_names) g_names[slot][0] = 0;
    g_gen[slot]++;
    g_free_slots[g_nfree++] = slot;
    /* the place given back holds the defaults again, not the destroyed view (its frames are done) */
    if (vk_live()) table_fill(slot, 1);
}

static void write_descriptor(int slot) {
    VkDescriptorImageInfo ii;
    VkWriteDescriptorSet w;
    if (!vk_tex[slot].view || !g_set || !vk_live()) return;
    g_gen[slot]++;
    memset(&ii, 0, sizeof(ii));
    ii.imageView = vk_tex[slot].view;
    ii.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    memset(&w, 0, sizeof(w));
    w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w.dstSet = g_set;
    w.dstBinding = vk_tex[slot].cube ? 1 : 0;
    w.dstArrayElement = (uint32_t)slot;
    w.descriptorCount = 1;
    w.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
    w.pImageInfo = &ii;
    vkUpdateDescriptorSets(VC.device, 1, &w, 0, 0);
}

unsigned vk_tex_register(VkImage image, VkImageView view, int w, int h, int cube, int target) {
    int s = slot_take();
    if (s < 0) {
        pc_log("vulkan: the texture table is full (%d)", VK_TEX_MAX);
        return 0;
    }
    memset(&vk_tex[s], 0, sizeof(VkTex));
    vk_tex[s].image = image;
    vk_tex[s].view = view;
    vk_tex[s].w = w;
    vk_tex[s].h = h;
    vk_tex[s].levels = 1;
    vk_tex[s].cube = cube;
    vk_tex[s].used = 1;
    vk_tex[s].target = target;
    vk_tex[s].layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    write_descriptor(s);
    vk_tex_note((unsigned)s + 1u, "(a render target)");
    return (unsigned)s + 1u;
}

void vk_tex_unregister(unsigned tex) {
    int i = tex_slot(tex);
    if (i < 0) return;
    vk_tex[i].used = 0;
    vk_later_slot(i);
}

void vk_tex_target_view(unsigned tex, VkImage image, VkImageView view) {
    int i = tex_slot(tex);
    if (i < 0) return;
    vk_tex[i].image = image;
    vk_tex[i].view = view;
    vk_tex[i].layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    if (view) write_descriptor(i);
}

/* ---- making and filling an image ---- */

typedef struct Level {
    const uint8_t *data;
    size_t bytes;
    int w, h, layer, level;
} Level;

static VkFormat format_of(int fourcc) {
    switch (fourcc) {
    case DDS_DXT1: return VK_FORMAT_BC1_RGBA_UNORM_BLOCK;
    case DDS_DXT2:
    case DDS_DXT3: return VK_FORMAT_BC2_UNORM_BLOCK;
    case DDS_DXT4:
    case DDS_DXT5: return VK_FORMAT_BC3_UNORM_BLOCK;
    default: return VK_FORMAT_R8G8B8A8_UNORM;
    }
}

/* The CPU's copy of `nlv` pieces of data (each level's bytes, 16-byte aligned one after the other). */
static VkTexCopy *copy_make(VkFormat fmt, const Level *lv, int nlv) {
    VkTexCopy *c;
    size_t total = 0, at = 0;
    int i;
    for (i = 0; i < nlv; i++) total += (lv[i].bytes + 15) & ~(size_t)15;
    c = calloc(1, sizeof(*c) + (size_t)nlv * sizeof(VkTexLevel));
    if (!c) return 0;
    c->data = malloc(total ? total : 16);
    if (!c->data) {
        free(c);
        return 0;
    }
    c->lv = (VkTexLevel *)(c + 1);
    c->format = fmt;
    c->nlv = nlv;
    c->bytes = total;
    for (i = 0; i < nlv; i++) {
        memcpy(c->data + at, lv[i].data, lv[i].bytes);
        c->lv[i].off = at;
        c->lv[i].bytes = lv[i].bytes;
        c->lv[i].w = lv[i].w;
        c->lv[i].h = lv[i].h;
        c->lv[i].layer = lv[i].layer;
        c->lv[i].level = lv[i].level;
        at += (lv[i].bytes + 15) & ~(size_t)15;
    }
    return c;
}

static void copy_free(VkTexCopy *c) {
    if (!c) return;
    free(c->data);
    free(c);
}

/* The image of place s made on the GPU from its copy (levels, six layers for a cube map), filled through staging, its
   descriptor written; 0 when the GPU has no room (quiet: the caller says it). */
static int tex_gpu(int s) {
    VkTex *t = &vk_tex[s];
    const VkTexCopy *c = t->copy;
    VkImageCreateInfo ci;
    VkImageViewCreateInfo vi;
    VkMemoryRequirements req;
    VkImage image = 0;
    VkImageView view = 0;
    VkAlloc mem;
    VkBufferImageCopy regions[16 * 6];
    VkCommandBuffer cb;
    VkSpan st;
    int i, layers = t->cube ? 6 : 1;
    if (!c || !vk_live() || c->nlv <= 0 || c->nlv > 16 * 6) return 0;
    memset(&ci, 0, sizeof(ci));
    ci.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    ci.flags = t->cube ? VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT : 0;
    ci.imageType = VK_IMAGE_TYPE_2D;
    ci.format = c->format;
    ci.extent.width = (uint32_t)t->w;
    ci.extent.height = (uint32_t)t->h;
    ci.extent.depth = 1;
    ci.mipLevels = (uint32_t)t->levels;
    ci.arrayLayers = (uint32_t)layers;
    ci.samples = VK_SAMPLE_COUNT_1_BIT;
    ci.tiling = VK_IMAGE_TILING_OPTIMAL;
    ci.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    ci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ci.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (vkCreateImage(VC.device, &ci, 0, &image) != VK_SUCCESS) return 0;
    if (VC.addr_report) {
        /* (its name: the one noted, or the upload's when made the first time; diagnostic option Checkpoints) */
        const char *n = vk_tex_name(s);
        if (!n || !n[0]) n = glview_upload_name_get();
        vk_core_name(VK_OBJECT_TYPE_IMAGE, (uint64_t)(uintptr_t)image, "texture #%d %s", s + 1, n ? n : "");
    }
    vkGetImageMemoryRequirements(VC.device, image, &req);
    if (!vk_mem_image(&req, &mem)) {
        vkDestroyImage(VC.device, image, 0);
        return 0;
    }
    vkBindImageMemory(VC.device, image, mem.memory, mem.offset);
    memset(&vi, 0, sizeof(vi));
    vi.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    vi.image = image;
    vi.viewType = t->cube ? VK_IMAGE_VIEW_TYPE_CUBE : VK_IMAGE_VIEW_TYPE_2D;
    vi.format = c->format;
    vi.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    vi.subresourceRange.levelCount = (uint32_t)t->levels;
    vi.subresourceRange.layerCount = (uint32_t)layers;
    if (vkCreateImageView(VC.device, &vi, 0, &view) != VK_SUCCESS) {
        vkDestroyImage(VC.device, image, 0);
        vk_mem_free_now(&mem);
        return 0;
    }
    st = vk_staging(c->bytes);
    if (!st.map) {
        vkDestroyImageView(VC.device, view, 0);
        vkDestroyImage(VC.device, image, 0);
        vk_mem_free_now(&mem);
        return 0;
    }
    cb = vk_cmd_upload();
    if (!cb) {
        /* the device lost by the staging's flush: the image is let go of with the device and made again from the copy */
        t->image = image;
        t->view = view;
        t->mem = mem;
        return 1;
    }
    memcpy(st.map, c->data, c->bytes);
    memset(regions, 0, sizeof(regions));
    for (i = 0; i < c->nlv; i++) {
        regions[i].bufferOffset = st.offset + c->lv[i].off;
        regions[i].imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        regions[i].imageSubresource.mipLevel = (uint32_t)c->lv[i].level;
        regions[i].imageSubresource.baseArrayLayer = (uint32_t)c->lv[i].layer;
        regions[i].imageSubresource.layerCount = 1;
        regions[i].imageExtent.width = (uint32_t)c->lv[i].w;
        regions[i].imageExtent.height = (uint32_t)c->lv[i].h;
        regions[i].imageExtent.depth = 1;
    }
    vk_barrier(cb, image, VK_IMAGE_ASPECT_COLOR_BIT, (uint32_t)t->levels, (uint32_t)layers, VK_IMAGE_LAYOUT_UNDEFINED,
               VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_NONE, 0, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
    vkCmdCopyBufferToImage(cb, st.buffer, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, (uint32_t)c->nlv, regions);
    vk_barrier(cb, image, VK_IMAGE_ASPECT_COLOR_BIT, (uint32_t)t->levels, (uint32_t)layers, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
               VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
               VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    vk_stats.uploads++;
    vk_stats.upload_bytes += c->bytes;
    t->image = image;
    t->view = view;
    t->mem = mem;
    t->layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    g_bytes += mem.size;
    write_descriptor(s);
    return 1;
}

/* An image of w x h (levels, six layers for a cube map) filled from `levels` pieces of data, kept on the CPU too (the
   copy Direct3D 9's managed pool keeps of the game's textures), its place in the table; 0 when the GPU has no room.
   The device lost: the copy and the place only, the image made with the device (vk_tex_remake). */
static unsigned tex_make(VkFormat fmt, int w, int h, int nlevels, int cube, const Level *lv, int nlv, int repeat, int mode) {
    VkTexCopy *c;
    unsigned tex;
    int s;
    if (w <= 0 || h <= 0 || nlv <= 0 || nlv > 16 * 6) return 0;
    c = copy_make(fmt, lv, nlv);
    if (!c) return 0;
    s = slot_take();
    if (s < 0) {
        pc_log("vulkan: the texture table is full (%d)", VK_TEX_MAX);
        copy_free(c);
        return 0;
    }
    memset(&vk_tex[s], 0, sizeof(VkTex));
    vk_tex[s].w = w;
    vk_tex[s].h = h;
    vk_tex[s].levels = nlevels;
    vk_tex[s].cube = cube;
    vk_tex[s].used = 1;
    vk_tex[s].target = -1;
    vk_tex[s].repeat = (uint8_t)(repeat != 0);
    vk_tex[s].mode = (uint8_t)(mode < 0 ? 0 : mode > 6 ? 6 : mode);
    vk_tex[s].copy = c;
    if (vk_live() && !tex_gpu(s)) {
        const char *name = glview_upload_name_get();
        pc_log("vulkan: texture %s %dx%d: no GPU memory", name ? name : "?", w, h);
        copy_free(c);
        memset(&vk_tex[s], 0, sizeof(VkTex));
        g_free_slots[g_nfree++] = s;
        return 0;
    }
    tex = (unsigned)s + 1u;
    vk_tex_note(tex, glview_upload_name_get());
    g_count++;
    glview_acct_add(1, tex, (size_t)(vk_tex[s].mem.size ? vk_tex[s].mem.size : c->bytes));
    return tex;
}

/* An RGBA picture halved (2x2 box, edges clamped), as the console's port makes its levels. */
static uint8_t *halve_rgba(const uint8_t *src, int w, int h, int *ow, int *oh) {
    int nw = w > 1 ? w / 2 : 1, nh = h > 1 ? h / 2 : 1, x, y, k;
    uint8_t *dst = malloc((size_t)nw * (size_t)nh * 4);
    if (!dst) return 0;
    for (y = 0; y < nh; y++) {
        for (x = 0; x < nw; x++) {
            int x0 = x * 2 < w ? x * 2 : w - 1, x1 = x * 2 + 1 < w ? x * 2 + 1 : w - 1;
            int y0 = y * 2 < h ? y * 2 : h - 1, y1 = y * 2 + 1 < h ? y * 2 + 1 : h - 1;
            for (k = 0; k < 4; k++) {
                int s = src[((size_t)y0 * (size_t)w + (size_t)x0) * 4 + (size_t)k] + src[((size_t)y0 * (size_t)w + (size_t)x1) * 4 + (size_t)k] +
                        src[((size_t)y1 * (size_t)w + (size_t)x0) * 4 + (size_t)k] + src[((size_t)y1 * (size_t)w + (size_t)x1) * 4 + (size_t)k];
                dst[((size_t)y * (size_t)nw + (size_t)x) * 4 + (size_t)k] = (uint8_t)((s + 2) / 4);
            }
        }
    }
    *ow = nw;
    *oh = nh;
    return dst;
}

static int is_pow2(int v) {
    return v > 0 && (v & (v - 1)) == 0;
}

/* RGBA8 with its levels made by halving (all of them down to 1 x 1) or one level. */
static unsigned rgba_make(const uint8_t *rgba, int w, int h, int with_mips, int repeat, int mode) {
    Level lv[16];
    uint8_t *own[16];
    int n = 0, cw = w, ch = h, k;
    unsigned tex;
    if (!rgba || w <= 0 || h <= 0) return 0;
    memset(own, 0, sizeof(own));
    lv[0].data = rgba;
    lv[0].bytes = (size_t)w * (size_t)h * 4;
    lv[0].w = w;
    lv[0].h = h;
    lv[0].layer = 0;
    lv[0].level = 0;
    n = 1;
    while (with_mips && (cw > 1 || ch > 1) && n < 16) {
        int nw, nh;
        uint8_t *half = halve_rgba(lv[n - 1].data, cw, ch, &nw, &nh);
        if (!half) break;
        own[n] = half;
        lv[n].data = half;
        lv[n].bytes = (size_t)nw * (size_t)nh * 4;
        lv[n].w = nw;
        lv[n].h = nh;
        lv[n].layer = 0;
        lv[n].level = n;
        cw = nw;
        ch = nh;
        n++;
    }
    tex = tex_make(VK_FORMAT_R8G8B8A8_UNORM, w, h, n, 0, lv, n, repeat, n > 1 ? mode : 0);
    for (k = 0; k < 16; k++) free(own[k]);
    return tex;
}

GlTex vk_tex_rgba_mips(const uint8_t *rgba, int w, int h, int repeat, int mips) {
    GlTex out = {0, w, h};
    /* As OpenGL's glGenerateMipmap on the console: the levels of a power-of-two picture, read trilinear. */
    out.tex = rgba_make(rgba, w, h, mips && is_pow2(w) && is_pow2(h) && (w > 1 || h > 1), repeat, 2);
    return out;
}

/* One level of an uncompressed DDS as RGBA8: the level's bytes behind a one-level copy of the header, decoded. */
static uint8_t *raw_level(const uint8_t *file, const uint8_t *level, int w, int h, int bits) {
    size_t n = gfx_pc_level_bytes(w, h, 0, bits);
    uint8_t *one = malloc(128 + n);
    Image img;
    if (!one) return 0;
    memcpy(one, file, 128);
    one[12] = (uint8_t)h;
    one[13] = (uint8_t)(h >> 8);
    one[14] = (uint8_t)(h >> 16);
    one[15] = (uint8_t)(h >> 24);
    one[16] = (uint8_t)w;
    one[17] = (uint8_t)(w >> 8);
    one[18] = (uint8_t)(w >> 16);
    one[19] = (uint8_t)(w >> 24);
    memset(one + 28, 0, 4);
    one[8] &= (uint8_t)~0u;
    one[10] = (uint8_t)(one[10] & ~0x02u); /* DDSD_MIPMAPCOUNT off */
    memset(one + 112, 0, 4);              /* not a cube map */
    memcpy(one + 128, level, n);
    memset(&img, 0, sizeof(img));
    if (!image_dds_decode(one, 128 + n, 0, &img)) {
        free(one);
        return 0;
    }
    free(one);
    return img.rgba;
}

/* A DDS (2D, or cube with all six faces) as the game keeps it: its blocks, its stored levels (keep_levels 0: the first
   only), RGBA8 for an uncompressed one. */
static unsigned dds_make(const uint8_t *data, size_t size, int want_cube, int keep_levels, int repeat, int mode) {
    GfxDds d;
    Level lv[16 * 6];
    uint8_t *own[16 * 6];
    int block, bits, layers, faces, nlevels, f, k, nlv = 0;
    size_t at = 0, face_bytes = 0;
    unsigned tex;
    if (!gfx_pc_dds(data, size, &d)) return 0;
    if (want_cube && (!d.cube || d.w != d.h)) return 0;
    block = d.fourcc == DDS_DXT1 ? 8 : d.fourcc == DDS_RAW ? 0 : 16;
    bits = block ? 0 : data[88];
    if (!block && (bits < 8 || bits > 32)) return 0;
    layers = want_cube ? 6 : 1;
    faces = d.cube ? 6 : 1;
    nlevels = d.levels > 16 ? 16 : d.levels;
    /* the levels the file really holds */
    {
        int n = 0, cw = d.w, ch = d.h;
        for (k = 0; k < nlevels; k++) {
            size_t b = gfx_pc_level_bytes(cw, ch, block, bits);
            if (face_bytes + b > d.size / (size_t)faces) break;
            face_bytes += b;
            n++;
            cw = cw > 1 ? cw / 2 : 1;
            ch = ch > 1 ? ch / 2 : 1;
        }
        nlevels = n;
        /* the remaining levels of a face's chain still count in the face's stride */
        for (; k < d.levels; k++) {
            face_bytes += gfx_pc_level_bytes(cw, ch, block, bits);
            cw = cw > 1 ? cw / 2 : 1;
            ch = ch > 1 ? ch / 2 : 1;
        }
    }
    if (nlevels < 1) return 0;
    if (faces == 6 && face_bytes * 6 > d.size) return 0;
    if (!keep_levels) nlevels = 1;
    memset(own, 0, sizeof(own));
    for (f = 0; f < layers; f++) {
        int cw = d.w, ch = d.h;
        at = (size_t)f * face_bytes;
        for (k = 0; k < nlevels; k++) {
            size_t b = gfx_pc_level_bytes(cw, ch, block, bits);
            Level *l = &lv[nlv];
            l->w = cw;
            l->h = ch;
            l->layer = f;
            l->level = k;
            if (block) {
                l->data = d.data + at;
                l->bytes = b;
            } else {
                own[nlv] = raw_level(data, d.data + at, cw, ch, bits);
                if (!own[nlv]) {
                    for (k = 0; k < nlv; k++) free(own[k]);
                    return 0;
                }
                l->data = own[nlv];
                l->bytes = (size_t)cw * (size_t)ch * 4;
            }
            nlv++;
            at += b;
            cw = cw > 1 ? cw / 2 : 1;
            ch = ch > 1 ? ch / 2 : 1;
        }
    }
    tex = tex_make(format_of(d.fourcc), d.w, d.h, nlevels, want_cube, lv, nlv, repeat, nlevels > 1 ? mode : 0);
    for (k = 0; k < nlv; k++) free(own[k]);
    return tex;
}

/* A picture file of the game at `skip` levels down; a picture decoded by glview_decode_fit with plain and key (plain 0
   image_decode's magenta, plain 1 a material stage's map with the game's colour keys `key`, image.h). */
static GlTex file_make(const char *name, const uint8_t *data, size_t size, int repeat, int mip_mode, int skip, int plain, uint32_t key) {
    GlTex out = {0, 0, 0};
    const char *was = glview_upload_name_get();
    if (name) glview_upload_name(name);
    if (size >= 4 && memcmp(data, "DDS ", 4) == 0) {
        size_t cut_size = 0;
        uint8_t *cut = skip > 0 ? image_dds_level(data, size, skip, 0, &cut_size) : 0;
        const uint8_t *use = cut ? cut : data;
        size_t use_size = cut ? cut_size : size;
        GfxDds d;
        if (gfx_pc_dds(use, use_size, &d)) {
            out.tex = dds_make(use, use_size, 0, mip_mode > 0, repeat, mip_mode);
            out.w = d.w;
            out.h = d.h;
        }
        free(cut);
    } else {
        Image img;
        if (glview_decode_fit(name ? name : "x.tga", data, size, plain, key, skip, 0, &img)) {
            out.tex = rgba_make(img.rgba, img.width, img.height, mip_mode > 0 && (img.width > 1 || img.height > 1), repeat, mip_mode);
            out.w = img.width;
            out.h = img.height;
            image_free(&img);
        }
    }
    if (!out.tex) out.w = out.h = 0;
    glview_upload_name(was);
    return out;
}

GlTex vk_tex_file(const char *name, const uint8_t *data, size_t size, int repeat, int mip_mode, int skip, int plain, uint32_t key) {
    return file_make(name, data, size, repeat, mip_mode, skip, plain, key);
}

GlTex vk_tex_stage(const char *name, const uint8_t *data, size_t size, int skip, int mip_mode, uint32_t key) {
    /* The other stages' maps: repeated, the game's colour keys of their stage, kept as their files (no recompression). */
    return file_make(name, data, size, 1, mip_mode, skip, 1, key);
}

GlTex vk_tex_stage_rgba(const char *name, uint8_t **rgba, int w, int h, int skip) {
    GlTex out = {0, 0, 0};
    Image img;
    const char *was = glview_upload_name_get();
    if (name) glview_upload_name(name);
    img.width = w;
    img.height = h;
    img.rgba = *rgba;
    *rgba = 0;
    if (image_reduce(&img, skip, 0)) {
        out.tex = rgba_make(img.rgba, img.width, img.height, img.width > 1 || img.height > 1, 1, 2);
        out.w = img.width;
        out.h = img.height;
        image_free(&img);
    }
    glview_upload_name(was);
    return out;
}

unsigned vk_tex_cube_blank(int n) {
    Level lv[6];
    uint8_t *zero;
    unsigned tex;
    int i;
    if (n < 1 || n > 4096) return 0;
    zero = calloc((size_t)n * (size_t)n, 4);
    if (!zero) return 0;
    for (i = 0; i < 6; i++) {
        lv[i].data = zero;
        lv[i].bytes = (size_t)n * (size_t)n * 4;
        lv[i].w = n;
        lv[i].h = n;
        lv[i].layer = i;
        lv[i].level = 0;
    }
    /* Clamped at the faces' edges, sampled bilinear (the reflection's lookup). */
    tex = tex_make(VK_FORMAT_R8G8B8A8_UNORM, n, n, 1, 1, lv, 6, 0, 2);
    free(zero);
    return tex;
}

unsigned vk_tex_cube(const uint8_t *data, size_t size) {
    GfxDds d;
    if (!gfx_pc_dds(data, size, &d) || !d.cube) return 0;
    /* Its stored levels, blended (the reflection's lookup); clamped at the faces' edges. */
    return dds_make(data, size, 1, 1, 0, 2);
}

GlTex vk_tex_face(const uint8_t *rgba, int w, int h) {
    /* A face of the cockpit written in place (spec_aiguilles 1.1: one level), repeated as every material's map. */
    GlTex out = {0, w, h};
    out.tex = rgba_make(rgba, w, h, 0, 1, 0);
    return out;
}

int vk_tex_write_rect(unsigned tex, int w, int h, const uint8_t *rgba, int x0, int y0, int x1, int y1) {
    int i = tex_slot(tex), y;
    VkSpan st;
    VkBufferImageCopy r;
    VkCommandBuffer cb;
    size_t row;
    VkTexCopy *c;
    if (i < 0 || vk_tex[i].cube || x1 <= x0 || y1 <= y0) return 0;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > w) x1 = w;
    if (y1 > h) y1 = h;
    if (x1 > vk_tex[i].w) x1 = vk_tex[i].w;
    if (y1 > vk_tex[i].h) y1 = vk_tex[i].h;
    if (x1 <= x0 || y1 <= y0) return 0;
    row = (size_t)(x1 - x0) * 4;
    /* the CPU's copy follows (a video's frame, a face): the texture made again after a loss shows the last picture */
    c = vk_tex[i].copy;
    if (c && c->format == VK_FORMAT_R8G8B8A8_UNORM && c->nlv >= 1 && c->lv[0].level == 0 && c->lv[0].w == vk_tex[i].w) {
        for (y = y0; y < y1; y++)
            memcpy(c->data + c->lv[0].off + ((size_t)y * (size_t)c->lv[0].w + (size_t)x0) * 4, rgba + ((size_t)y * (size_t)w + (size_t)x0) * 4, row);
    }
    if (!vk_tex[i].view || !vk_live()) return 1;
    st = vk_staging(row * (size_t)(y1 - y0));
    if (!st.map) return 0;
    for (y = y0; y < y1; y++) memcpy(st.map + (size_t)(y - y0) * row, rgba + ((size_t)y * (size_t)w + (size_t)x0) * 4, row);
    memset(&r, 0, sizeof(r));
    r.bufferOffset = st.offset;
    r.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    r.imageSubresource.layerCount = 1;
    r.imageOffset.x = x0;
    r.imageOffset.y = y0;
    r.imageExtent.width = (uint32_t)(x1 - x0);
    r.imageExtent.height = (uint32_t)(y1 - y0);
    r.imageExtent.depth = 1;
    /* Recorded with the uploads, which run before the frame's draws (only the cockpit faces composed by the CPU write
       in place: off on the PC, ~Cockpit Faces CPU 0). */
    cb = vk_cmd_upload();
    if (!cb) return 1; /* the device lost meanwhile: the copy holds the picture */
    vk_barrier(cb, vk_tex[i].image, VK_IMAGE_ASPECT_COLOR_BIT, 1, 1, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
               VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, 0, VK_PIPELINE_STAGE_2_COPY_BIT,
               VK_ACCESS_2_TRANSFER_WRITE_BIT);
    vkCmdCopyBufferToImage(cb, st.buffer, vk_tex[i].image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &r);
    vk_barrier(cb, vk_tex[i].image, VK_IMAGE_ASPECT_COLOR_BIT, 1, 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
               VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
               VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    return 1;
}

void vk_tex_repeat(unsigned tex, int repeat) {
    int i = tex_slot(tex);
    if (i >= 0) vk_tex[i].repeat = (uint8_t)(repeat != 0);
}

void vk_tex_free(unsigned tex) {
    int i = tex_slot(tex);
    if (i < 0 || vk_tex[i].target >= 0) return;
    if (tex == g_default[0] || tex == g_default[1] || tex == g_default[2] || tex == g_black_cube) return;
    if (vk_tex[i].image) vk_later_image(vk_tex[i].image, vk_tex[i].view);
    vk_mem_free_later(&vk_tex[i].mem);
    g_count--;
    g_bytes -= vk_tex[i].mem.size;
    copy_free(vk_tex[i].copy);
    vk_tex[i].copy = 0;
    vk_tex[i].used = 0;
    vk_later_slot(i);
}

unsigned vk_tex_default(int which) {
    return g_default[which >= 0 && which < 3 ? which : 0];
}

unsigned vk_tex_black_cube(void) {
    return g_black_cube;
}

/* ---- the table, the samplers, the defaults ---- */

/* The create info of base sampler i (VK_SAMPLER: wrap and mode; 14 and 15 the cube maps'). */
static void sampler_info(int i, VkSamplerCreateInfo *si) {
    int repeat = i >= 7, mode = i % 7;
    float max_aniso = VC.props.limits.maxSamplerAnisotropy;
    memset(si, 0, sizeof(*si));
    si->sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    si->magFilter = VK_FILTER_LINEAR;
    si->minFilter = VK_FILTER_LINEAR;
    si->mipmapMode = mode >= 2 ? VK_SAMPLER_MIPMAP_MODE_LINEAR : VK_SAMPLER_MIPMAP_MODE_NEAREST;
    si->addressModeU = si->addressModeV = si->addressModeW = repeat ? VK_SAMPLER_ADDRESS_MODE_REPEAT : VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    si->minLod = 0.0f;
    si->maxLod = mode == 0 ? 0.0f : VK_LOD_CLAMP_NONE;
    if (mode >= 3 && i < 14) {
        float a = (float)(1 << (mode - 2));
        si->anisotropyEnable = VK_TRUE;
        si->maxAnisotropy = a < max_aniso ? a : max_aniso;
    }
    if (i >= 14) {
        /* spare: the cube maps' (clamped, blended) */
        si->mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
        si->addressModeU = si->addressModeV = si->addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        si->maxLod = VK_LOD_CLAMP_NONE;
    }
}

/* Sampler `index` of the table written into its place of the set. */
static void sampler_write(int index) {
    VkDescriptorImageInfo ii;
    VkWriteDescriptorSet w;
    memset(&ii, 0, sizeof(ii));
    ii.sampler = g_samplers[index];
    memset(&w, 0, sizeof(w));
    w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w.dstSet = g_set;
    w.dstBinding = 2;
    w.dstArrayElement = (uint32_t)index;
    w.descriptorCount = 1;
    w.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER;
    w.pImageInfo = &ii;
    vkUpdateDescriptorSets(VC.device, 1, &w, 0, 0);
}

/* A GFX block's addressing (gfx.h) over a sampler's own. */
static void sampler_addr(VkSamplerCreateInfo *si, unsigned addr) {
    static const VkSamplerAddressMode k[4] = {VK_SAMPLER_ADDRESS_MODE_REPEAT, VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
                                              VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT, VK_SAMPLER_ADDRESS_MODE_REPEAT};
    if (!(addr & GFX_ADDR_SET)) return;
    si->addressModeU = k[GFX_ADDR_U(addr)];
    si->addressModeV = k[GFX_ADDR_V(addr)];
    si->addressModeW = k[GFX_ADDR_W(addr)];
}

int vk_tex_sampler_bias(int base, float bias) {
    return vk_tex_sampler_addr(base, bias, 0);
}

int vk_tex_sampler_addr(int base, float bias, unsigned addr) {
    static int said_full, said_clamp;
    float most = VC.props.limits.maxSamplerLodBias;
    VkSamplerCreateInfo si;
    int i;
    if (!(bias == bias)) bias = 0.0f;
    if (!(addr & GFX_ADDR_SET)) addr = 0;
    if ((bias == 0.0f && !addr) || base < 0 || base >= VK_SAMPLER_BASE || !vk_live()) return base;
    if (bias > most || bias < -most) {
        /* What the GPU takes (Direct3D's cards bounded it too); said once. */
        if (!said_clamp) {
            pc_log("vulkan: level bias %.2f bounded to the GPU's %.2f", bias, most);
            said_clamp = 1;
        }
        bias = bias > 0.0f ? most : -most;
    }
    for (i = VK_SAMPLER_BASE; i < g_sampler_n; i++) {
        if (g_bias_base[i] == base && g_bias_value[i] == bias && g_bias_addr[i] == addr) return i;
    }
    if (g_sampler_n >= VK_SAMPLERS) {
        if (!said_full) {
            pc_log("vulkan: %d samplers with a level bias already, bias %.2f sampled without it", VK_SAMPLERS - VK_SAMPLER_BASE, bias);
            said_full = 1;
        }
        return base;
    }
    sampler_info(base, &si);
    si.mipLodBias = bias;
    sampler_addr(&si, addr);
    i = g_sampler_n;
    if (vkCreateSampler(VC.device, &si, 0, &g_samplers[i]) != VK_SUCCESS) return base;
    g_bias_base[i] = base;
    g_bias_value[i] = bias;
    g_bias_addr[i] = addr;
    g_sampler_n++;
    sampler_write(i);
    return i;
}

/* The samplers (the base ones, and those with a level bias asked so far: n) and the bindless table, its samplers
   written. */
static int table_make(int n) {
    VkSamplerCreateInfo si;
    VkDescriptorSetLayoutBinding b[5];
    VkDescriptorBindingFlags bf[5];
    VkDescriptorSetLayoutBindingFlagsCreateInfo bfi;
    VkDescriptorSetLayoutCreateInfo li;
    VkDescriptorPoolSize ps[2];
    VkDescriptorPoolCreateInfo pi;
    VkDescriptorSetAllocateInfo ai;
    int i;
    for (i = 0; i < n; i++) {
        sampler_info(i < VK_SAMPLER_BASE ? i : g_bias_base[i], &si);
        if (i >= VK_SAMPLER_BASE) {
            si.mipLodBias = g_bias_value[i];
            sampler_addr(&si, g_bias_addr[i]);
        }
        if (vkCreateSampler(VC.device, &si, 0, &g_samplers[i]) != VK_SUCCESS) return 0;
    }
    g_sampler_n = n;
    memset(b, 0, sizeof(b));
    b[0].binding = 0;
    b[0].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
    b[0].descriptorCount = VK_TEX_MAX;
    b[0].stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    b[1] = b[0];
    b[1].binding = 1;
    b[2].binding = 2;
    b[2].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER;
    b[2].descriptorCount = VK_SAMPLERS;
    b[2].stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    /* Written, not immutable: the samplers with a level bias join the table while frames are drawn. */
    b[2].pImmutableSamplers = 0;
    /* The sun's cascades (an array of depth maps) and their comparing sampler. */
    b[3].binding = 3;
    b[3].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
    b[3].descriptorCount = 1;
    b[3].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    b[4].binding = 4;
    b[4].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER;
    b[4].descriptorCount = 1;
    b[4].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    bf[0] = bf[1] = bf[2] = bf[3] = bf[4] = VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT | VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT |
                                            VK_DESCRIPTOR_BINDING_UPDATE_UNUSED_WHILE_PENDING_BIT;
    memset(&bfi, 0, sizeof(bfi));
    bfi.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO;
    bfi.bindingCount = 5;
    bfi.pBindingFlags = bf;
    memset(&li, 0, sizeof(li));
    li.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    li.pNext = &bfi;
    li.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT;
    li.bindingCount = 5;
    li.pBindings = b;
    if (vkCreateDescriptorSetLayout(VC.device, &li, 0, &g_layout) != VK_SUCCESS) return 0;
    ps[0].type = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
    ps[0].descriptorCount = 2 * VK_TEX_MAX + 1;
    ps[1].type = VK_DESCRIPTOR_TYPE_SAMPLER;
    ps[1].descriptorCount = VK_SAMPLERS + 1;
    memset(&pi, 0, sizeof(pi));
    pi.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    pi.flags = VK_DESCRIPTOR_POOL_CREATE_UPDATE_AFTER_BIND_BIT;
    pi.maxSets = 1;
    pi.poolSizeCount = 2;
    pi.pPoolSizes = ps;
    if (vkCreateDescriptorPool(VC.device, &pi, 0, &g_pool) != VK_SUCCESS) return 0;
    memset(&ai, 0, sizeof(ai));
    ai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    ai.descriptorPool = g_pool;
    ai.descriptorSetCount = 1;
    ai.pSetLayouts = &g_layout;
    if (vkAllocateDescriptorSets(VC.device, &ai, &g_set) != VK_SUCCESS) return 0;
    for (i = 0; i < n; i++) sampler_write(i);
    {
        /* the places of the samplers with a bias not made yet: the first base sampler (a word never names an unwritten
           one; a sampler made later writes its own place) */
        VkDescriptorImageInfo si0[VK_SAMPLERS];
        VkWriteDescriptorSet w;
        if (n < VK_SAMPLERS) {
            memset(si0, 0, sizeof(si0));
            for (i = n; i < VK_SAMPLERS; i++) si0[i].sampler = g_samplers[0];
            memset(&w, 0, sizeof(w));
            w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            w.dstSet = g_set;
            w.dstBinding = 2;
            w.dstArrayElement = (uint32_t)n;
            w.descriptorCount = (uint32_t)(VK_SAMPLERS - n);
            w.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER;
            w.pImageInfo = &si0[n];
            vkUpdateDescriptorSets(VC.device, 1, &w, 0, 0);
        }
    }
    {
        /* The sun cascades' comparing sampler, and their maps when they were made before (a device made again). */
        VkSamplerCreateInfo ci;
        VkDescriptorImageInfo ii;
        VkWriteDescriptorSet w;
        memset(&ci, 0, sizeof(ci));
        ci.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
        ci.magFilter = ci.minFilter = VK_FILTER_LINEAR;
        ci.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
        ci.addressModeU = ci.addressModeV = ci.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
        ci.borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE;
        ci.compareEnable = VK_TRUE;
        ci.compareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
        ci.maxLod = 0.0f;
        if (vkCreateSampler(VC.device, &ci, 0, &g_cmp) != VK_SUCCESS) return 0;
        memset(&ii, 0, sizeof(ii));
        ii.sampler = g_cmp;
        memset(&w, 0, sizeof(w));
        w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        w.dstSet = g_set;
        w.dstBinding = 4;
        w.descriptorCount = 1;
        w.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER;
        w.pImageInfo = &ii;
        vkUpdateDescriptorSets(VC.device, 1, &w, 0, 0);
    }
    if (g_sun_view) vk_tex_sun_view(g_sun_view);
    return 1;
}

/* Places first .. first + count - 1 of the table's two bindings: the place's own view where it holds a texture of that
   kind, else the default (white 2D, black cube). Every place a draw could name, a word gone wrong included (the
   programs bound the index to the table, vk_prog.c TIX), so holds a live view: never a destroyed one, never an
   unwritten descriptor (the 25 November loss: a map's place read outside the written table gives the driver a
   handle that is not one, and the GPU reads at an address no memory has). */
static void table_fill(int first, int count) {
    VkDescriptorImageInfo *ii;
    VkWriteDescriptorSet w[2];
    int b, k, white = vk_tex_index(g_default[GFX_MAP_WHITE]), cube = vk_tex_index(g_black_cube);
    if (!g_set || white < 0 || cube < 0 || count <= 0 || first < 0 || first + count > VK_TEX_MAX) return;
    ii = calloc((size_t)count * 2, sizeof(*ii));
    if (!ii) return;
    for (b = 0; b < 2; b++) {
        for (k = 0; k < count; k++) {
            const VkTex *t = &vk_tex[first + k];
            VkDescriptorImageInfo *d = &ii[(size_t)b * (size_t)count + (size_t)k];
            /* (a place let go of waits for its frames with its view, not a texture's any more: at a remake that view
               belongs to the lost device, destroyed with it) */
            d->imageView = t->used && t->view && t->cube == b ? t->view : vk_tex[b ? cube : white].view;
            d->imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        }
        memset(&w[b], 0, sizeof(w[b]));
        w[b].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        w[b].dstSet = g_set;
        w[b].dstBinding = (uint32_t)b;
        w[b].dstArrayElement = (uint32_t)first;
        w[b].descriptorCount = (uint32_t)count;
        w[b].descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
        w[b].pImageInfo = &ii[(size_t)b * (size_t)count];
    }
    vkUpdateDescriptorSets(VC.device, 2, w, 0, 0);
    free(ii);
}

void vk_tex_sun_view(VkImageView view) {
    VkDescriptorImageInfo ii;
    VkWriteDescriptorSet w;
    g_sun_view = view;
    if (!g_set || !view) return;
    memset(&ii, 0, sizeof(ii));
    ii.imageView = view;
    ii.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    memset(&w, 0, sizeof(w));
    w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w.dstSet = g_set;
    w.dstBinding = 3;
    w.descriptorCount = 1;
    w.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
    w.pImageInfo = &ii;
    vkUpdateDescriptorSets(VC.device, 1, &w, 0, 0);
}

int vk_tex_init(void) {
    if (!table_make(VK_SAMPLER_BASE)) return 0;
    {
        /* The maps a program reads where a material has none (white, a flat bump, a black reflection). */
        static const uint8_t white[4] = {255, 255, 255, 255}, flat[4] = {128, 128, 255, 255}, black[4] = {0, 0, 0, 255};
        Level lv[6];
        int f;
        g_default[GFX_MAP_WHITE] = rgba_make(white, 1, 1, 0, 1, 0);
        g_default[GFX_MAP_FLAT] = rgba_make(flat, 1, 1, 0, 1, 0);
        g_default[GFX_MAP_BLACK] = rgba_make(black, 1, 1, 0, 1, 0);
        for (f = 0; f < 6; f++) {
            lv[f].data = black;
            lv[f].bytes = 4;
            lv[f].w = lv[f].h = 1;
            lv[f].layer = f;
            lv[f].level = 0;
        }
        g_black_cube = tex_make(VK_FORMAT_R8G8B8A8_UNORM, 1, 1, 1, 1, lv, 6, 0, 0);
    }
    /* every other place of the table: the defaults */
    table_fill(0, VK_TEX_MAX);
    return g_default[0] && g_default[1] && g_default[2] && g_black_cube;
}

/* The table's GPU objects let go of: samplers, pool, layout (the samplers with a bias stay listed). */
static void table_free(void) {
    int i;
    if (VC.device) {
        if (g_pool) vkDestroyDescriptorPool(VC.device, g_pool, 0);
        if (g_layout) vkDestroyDescriptorSetLayout(VC.device, g_layout, 0);
        for (i = 0; i < VK_SAMPLERS; i++) {
            if (g_samplers[i]) vkDestroySampler(VC.device, g_samplers[i], 0);
        }
        if (g_cmp) vkDestroySampler(VC.device, g_cmp, 0);
    }
    g_cmp = 0;
    memset(g_samplers, 0, sizeof(g_samplers));
    g_pool = 0;
    g_layout = 0;
    g_set = 0;
}

void vk_tex_shutdown(void) {
    int i;
    for (i = 0; i < VK_TEX_MAX; i++) {
        if (!vk_tex[i].used || vk_tex[i].target >= 0) continue;
        if (vk_tex[i].view) vkDestroyImageView(VC.device, vk_tex[i].view, 0);
        if (vk_tex[i].image) vkDestroyImage(VC.device, vk_tex[i].image, 0);
        copy_free(vk_tex[i].copy);
        memset(&vk_tex[i], 0, sizeof(VkTex));
    }
    table_free();
    g_sampler_n = 0;
    g_nfree = 0;
    g_next = 0;
    memset(g_default, 0, sizeof(g_default));
    g_black_cube = 0;
}

void vk_tex_drop(void) {
    int i;
    for (i = 0; i < VK_TEX_MAX; i++) {
        VkTex *t = &vk_tex[i];
        if (!t->used) {
            /* a place let go of, waiting for its frames: its image and view went with what waited (vk_mem_release) or
               with their owner (the screen's copies, copies_drop); the device's handles are not kept */
            t->image = 0;
            t->view = 0;
            continue;
        }
        if (t->target >= 0) {
            /* a render target's images are vk_frame.c's: only the table forgets them */
            t->image = 0;
            t->view = 0;
            continue;
        }
        if (VC.device) {
            if (t->view) vkDestroyImageView(VC.device, t->view, 0);
            if (t->image) vkDestroyImage(VC.device, t->image, 0);
        }
        vk_mem_free_now(&t->mem);
        t->image = 0;
        t->view = 0;
    }
    table_free();
    g_bytes = 0;
}

int vk_tex_remake(void) {
    int i, made = 0, failed = 0;
    if (!table_make(g_sampler_n > VK_SAMPLER_BASE ? g_sampler_n : VK_SAMPLER_BASE)) return 0;
    for (i = 0; i < VK_TEX_MAX; i++) {
        if (!vk_tex[i].used || vk_tex[i].target >= 0 || !vk_tex[i].copy) continue;
        if (tex_gpu(i)) made++;
        else failed++;
    }
    if (failed) pc_log("vulkan: %d textures not made again (no GPU memory): read as white", failed);
    /* the places without a texture again (the render targets' are written when their views are made again) */
    table_fill(0, VK_TEX_MAX);
    return made >= 0;
}

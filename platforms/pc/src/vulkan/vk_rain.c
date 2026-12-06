/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * The port's rain on the cars: the tiled maps the cars' programs read (game/gfx.h gfx_rain_maps, port choice ~Rain Car
 * Drops; docs/PORTING_PC.md "Rain on the cars"). Not the game's: rFactor 1.255 draws no water on its cars.
 *
 *   - The drops' map, 1024 x 1024, repeated over the cars: its state in two pictures of 16-bit floats taken in turn (R a
 *     drop just landed, G the film it spreads into, B the spread's speed), moved on at 60 Hz: each texel the mean of
 *     itself and its four neighbours 2 texels away (a cross); a drop just landed becomes film (G at least (2 R)^2, R
 *     cleared); the film evaporates by 0.02 a step; B ten times the film's rise at the texel this step (the mean
 *     less what the texel held: the spreading front, 0 inside a film at rest). New drops are drawn into it as
 *     ellipses with a ragged edge (R 0.6 + 0.4 times their value), each nine times (offsets of a map's width around it,
 *     so that a drop over an edge comes back on the other side), keeping the larger value. Its picture for the programs
 *     (RGBA8 with its levels): the normal (RG) from the height h = 2 R + 0.5 (0.1 G + B) at three scales (flattened
 *     where the film lies), the cover (B: ten times the water about the texel), A sat(4 h).
 *   - The streaks' map, 2048 x 2048: its state in two 8-bit pictures, faded by 0.04 a step of 0.02 of an accumulator
 *     moving at 0.3 a second (0.6 a second) and held under 0.8; the runs (rainfx_maps.c) drawn into it as small
 *     stretched discs where they pass, keeping the larger. Its picture: the normal from the height at two scales (RG),
 *     the cover (B), the height (A), with its levels.
 *   - The fixed drops (the game's side made them: a texture of the port's own, rainfx_maps.c) only named here.
 *
 * Everything on the frame's draw command buffer, before the views, in the zone GFX_ZONE_RAIN; nothing at all on a
 * frame without a 60 Hz step; the passes stop a few seconds after the last drop (the maps faded out).
 */
#include "vk_int.h"

#include "port.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RM_DROPS 1024
#define RM_STREAKS 2048
#define RM_SPLATS_MAX 8192

typedef struct RmImg {
    VkImage image;
    VkImageView view;   /* every level (read) */
    VkImageView view0;  /* level 0 (drawn into) */
    VkAlloc mem;
    unsigned tex;
    int side, levels;
    VkFormat format;
    VkImageLayout layout;
} RmImg;

static struct {
    int failed, cleared;
    VkShaderModule tri_vs, splat_vs, drops_upd_fs, drops_fin_fs, streak_upd_fs, streak_fin_fs, drop_fs, run_fs;
    VkPipeline drops_upd, drops_fin, streak_upd, streak_fin, drop, run;
    RmImg ds[2], dfin, ss[2], sfin;
    int dcur, scur;
    unsigned passes;
} R;

/* ---- the programs ---- */

static const char k_head[] =
    "#version 460\n"
    "#extension GL_EXT_nonuniform_qualifier : require\n"
    "layout(push_constant) uniform PC { mat4 mv; uvec2 a; uvec2 b; uint tex[8]; } pc;\n"
    "layout(set = 0, binding = 0) uniform texture2D T2D[];\n"
    "layout(set = 0, binding = 2) uniform sampler SMP[%d];\n"
    "#define TIX(t) min((t) & 0xFFFFFu, 32767u)\n#define SIX(t) min((t) >> 20, 511u)\n"
    "layout(location = 0) out vec4 o;\n"
    "vec4 at(ivec2 p, int n) { uint t = pc.tex[0]; return texelFetch(sampler2D(T2D[TIX(t)], SMP[SIX(t)]), p & (n - 1), 0); }\n";

static const char k_tri_vs[] =
    "#version 460\nvoid main() {\n vec2 p = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);\n"
    " gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);\n}\n";

/* the drops' state moved on one step */
static const char k_drops_upd[] =
    "void main() {\n"
    " ivec2 p = ivec2(gl_FragCoord.xy);\n"
    " vec4 c = at(p, 1024);\n"
    " float m = (c.g + at(p + ivec2(2, 0), 1024).g + at(p - ivec2(2, 0), 1024).g + at(p + ivec2(0, 2), 1024).g + at(p - ivec2(0, 2), 1024).g) * 0.2;\n"
    " float g = c.r > 0.0 ? max(m, 4.0 * c.r * c.r) : m;\n"
    " g = max(g - 0.02, 0.0);\n"
    " o = vec4(0.0, g, max((m - c.g) * 10.0, 0.0), 0.0);\n"
    "}\n";

/* the drops' picture: normal, cover, alpha */
static const char k_drops_fin[] =
    "float H(ivec2 p) { vec4 c = at(p, 1024); return 2.0 * c.r + 0.5 * (0.1 * c.g + c.b); }\n"
    "void main() {\n"
    " ivec2 p = ivec2(gl_FragCoord.xy);\n"
    " vec4 c = at(p, 1024);\n"
    " float h = H(p);\n"
    " vec2 n = vec2(H(p - ivec2(1, 0)) - H(p + ivec2(1, 0)), H(p - ivec2(0, 1)) - H(p + ivec2(0, 1))) * 4.0\n"
    "        + vec2(H(p - ivec2(3, 0)) - H(p + ivec2(3, 0)), H(p - ivec2(0, 3)) - H(p + ivec2(0, 3))) * 1.5\n"
    "        + vec2(H(p - ivec2(8, 0)) - H(p + ivec2(8, 0)), H(p - ivec2(0, 8)) - H(p + ivec2(0, 8))) * 0.6;\n"
    " n *= 1.0 - clamp(10.0 * c.g, 0.0, 1.0);\n"
    " float cov = 0.0;\n"
    " for (int y = -1; y <= 1; y++)\n"
    "  for (int x = -1; x <= 1; x++) { vec4 q = at(p + ivec2(x, y) * 3, 1024); cov += q.r + q.g; }\n"
    " o = vec4(clamp(n * 0.5 + 0.5, 0.0, 1.0), clamp(cov * (10.0 / 9.0), 0.0, 1.0), clamp(4.0 * h, 0.0, 1.0));\n"
    "}\n";

/* the streaks faded: pc.mv[0][0] steps of 0.02 */
static const char k_streak_upd[] =
    "void main() {\n"
    " float v = at(ivec2(gl_FragCoord.xy), 2048).r;\n"
    " o = vec4(max(min(v, 0.8) - 0.04 * pc.mv[0][0], 0.0));\n"
    "}\n";

static const char k_streak_fin[] =
    "float S(ivec2 p) { return at(p, 2048).r; }\n"
    "void main() {\n"
    " ivec2 p = ivec2(gl_FragCoord.xy);\n"
    " float h = S(p);\n"
    " vec2 n = vec2(S(p - ivec2(1, 0)) - S(p + ivec2(1, 0)), S(p - ivec2(0, 1)) - S(p + ivec2(0, 1))) * 2.0\n"
    "        + vec2(S(p - ivec2(6, 0)) - S(p + ivec2(6, 0)), S(p - ivec2(0, 6)) - S(p + ivec2(0, 6))) * 0.5;\n"
    " o = vec4(clamp(n * 0.5 + 0.5, 0.0, 1.0), clamp(4.0 * h, 0.0, 1.0), h);\n"
    "}\n";

/* a splat: two vec4 an object (x, y in -1..1, size, turn; seed, value, aspect x, aspect y), nine copies of it */
static const char k_splat_vs[] =
    "#version 460\n"
    "#extension GL_EXT_buffer_reference : require\n"
    "layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer Sp { vec4 s[]; };\n"
    "layout(push_constant) uniform PC { mat4 mv; Sp sp; uvec2 b; uint tex[8]; } pc;\n"
    "layout(location = 0) out vec2 vQ;\n"
    "layout(location = 1) flat out vec2 vA;\n"
    "const vec2 K[6] = vec2[6](vec2(-1.0, -1.0), vec2(1.0, -1.0), vec2(1.0, 1.0), vec2(-1.0, -1.0), vec2(1.0, 1.0), vec2(-1.0, 1.0));\n"
    "void main() {\n"
    " int i = gl_InstanceIndex / 9, c = gl_InstanceIndex % 9;\n"
    " vec4 a = pc.sp.s[i * 2], b = pc.sp.s[i * 2 + 1];\n"
    " vec2 q = K[gl_VertexIndex];\n"
    " vec2 e = q * a.z * b.zw;\n"
    " float cs = cos(a.w), sn = sin(a.w);\n"
    " vec2 off = vec2(float(c % 3 - 1), float(c / 3 - 1)) * 2.0;\n"
    " vQ = q;\n"
    " vA = b.xy;\n"
    " gl_Position = vec4(a.xy + off + vec2(cs * e.x - sn * e.y, sn * e.x + cs * e.y), 0.0, 1.0);\n"
    "}\n";

/* a drop landing: an ellipse with a ragged edge (a value noise of 16 texels), R 0.6 + 0.4 value */
static const char k_drop_fs[] =
    "#version 460\n"
    "layout(location = 0) in vec2 vQ;\n"
    "layout(location = 1) flat in vec2 vA;\n"
    "layout(location = 0) out vec4 o;\n"
    "float hs(vec2 p) { return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453); }\n"
    "float vn(vec2 p) { vec2 i = floor(p), f = fract(p); f = f * f * (3.0 - 2.0 * f);\n"
    " return mix(mix(hs(i), hs(i + vec2(1.0, 0.0)), f.x), mix(hs(i + vec2(0.0, 1.0)), hs(i + vec2(1.0, 1.0)), f.x), f.y); }\n"
    "void main() {\n"
    " if (length(vQ) > 1.0 - 0.3 * vn(gl_FragCoord.xy / 16.0 + vA.x * 97.0)) discard;\n"
    " o = vec4(0.6 + 0.4 * vA.y, 0.0, 0.0, 0.0);\n"
    "}\n";

/* a run passing: a small stretched disc */
static const char k_run_fs[] =
    "#version 460\n"
    "layout(location = 0) in vec2 vQ;\n"
    "layout(location = 1) flat in vec2 vA;\n"
    "layout(location = 0) out vec4 o;\n"
    "void main() {\n"
    " float d = dot(vQ, vQ);\n"
    " if (d > 1.0) discard;\n"
    " o = vec4(vA.y * (1.0 - d));\n"
    "}\n";

static VkShaderModule module_of(const char *body, int stage, int head, const char *what) {
    char err[1024], *text;
    size_t words = 0, cap = sizeof(k_head) + strlen(body) + 64;
    uint32_t *code;
    VkShaderModule m;
    text = malloc(cap);
    if (!text) return 0;
    if (head) {
        int n = snprintf(text, cap, k_head, VK_SAMPLERS);
        snprintf(text + n, cap - (size_t)n, "%s", body);
    } else {
        snprintf(text, cap, "%s", body);
    }
    code = vk_spirv(text, stage, 0, "main", &words, err, sizeof(err));
    free(text);
    if (!code) {
        pc_log("rain on the cars: %s does not compile: %s", what, err);
        return 0;
    }
    m = vk_shader_module(code, words);
    free(code);
    return m;
}

/* A pipeline of the maps: vs and fs into `format`, the larger value kept (max: the splats) or written. */
static VkPipeline rm_pipeline(VkShaderModule vs, VkShaderModule fs, VkFormat format, int max) {
    VkPipelineShaderStageCreateInfo st[2];
    VkPipelineVertexInputStateCreateInfo vi;
    VkPipelineInputAssemblyStateCreateInfo ia;
    VkPipelineViewportStateCreateInfo vp;
    VkPipelineRasterizationStateCreateInfo rs;
    VkPipelineMultisampleStateCreateInfo ms;
    VkPipelineDepthStencilStateCreateInfo ds;
    VkPipelineColorBlendAttachmentState cba;
    VkPipelineColorBlendStateCreateInfo cb;
    VkDynamicState dyn[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dy;
    VkPipelineRenderingCreateInfo ri;
    VkGraphicsPipelineCreateInfo ci;
    VkPipeline pipe = 0;
    memset(st, 0, sizeof(st));
    st[0].sType = st[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    st[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    st[0].module = vs;
    st[0].pName = "main";
    st[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    st[1].module = fs;
    st[1].pName = "main";
    memset(&vi, 0, sizeof(vi));
    vi.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    memset(&ia, 0, sizeof(ia));
    ia.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    memset(&vp, 0, sizeof(vp));
    vp.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    vp.viewportCount = vp.scissorCount = 1;
    memset(&rs, 0, sizeof(rs));
    rs.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.cullMode = VK_CULL_MODE_NONE;
    rs.lineWidth = 1.0f;
    memset(&ms, 0, sizeof(ms));
    ms.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    memset(&ds, 0, sizeof(ds));
    ds.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    memset(&cba, 0, sizeof(cba));
    cba.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    if (max) {
        cba.blendEnable = VK_TRUE;
        cba.srcColorBlendFactor = cba.dstColorBlendFactor = VK_BLEND_FACTOR_ONE;
        cba.srcAlphaBlendFactor = cba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        cba.colorBlendOp = cba.alphaBlendOp = VK_BLEND_OP_MAX;
    }
    memset(&cb, 0, sizeof(cb));
    cb.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    cb.attachmentCount = 1;
    cb.pAttachments = &cba;
    memset(&dy, 0, sizeof(dy));
    dy.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dy.dynamicStateCount = 2;
    dy.pDynamicStates = dyn;
    memset(&ri, 0, sizeof(ri));
    ri.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
    ri.colorAttachmentCount = 1;
    ri.pColorAttachmentFormats = &format;
    memset(&ci, 0, sizeof(ci));
    ci.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    ci.pNext = &ri;
    ci.stageCount = 2;
    ci.pStages = st;
    ci.pVertexInputState = &vi;
    ci.pInputAssemblyState = &ia;
    ci.pViewportState = &vp;
    ci.pRasterizationState = &rs;
    ci.pMultisampleState = &ms;
    ci.pDepthStencilState = &ds;
    ci.pColorBlendState = &cb;
    ci.pDynamicState = &dy;
    ci.layout = vk_prog_layout();
    if (vkCreateGraphicsPipelines(VC.device, 0, 1, &ci, 0, &pipe) != VK_SUCCESS) pipe = 0;
    return pipe;
}

/* ---- the pictures ---- */

static void img_free(RmImg *m) {
    if (m->tex) vk_tex_unregister(m->tex);
    if (VC.device) {
        if (m->view0 && m->view0 != m->view) vkDestroyImageView(VC.device, m->view0, 0);
        if (m->view) vkDestroyImageView(VC.device, m->view, 0);
        if (m->image) vkDestroyImage(VC.device, m->image, 0);
    }
    vk_mem_free_now(&m->mem);
    memset(m, 0, sizeof(*m));
}

static int img_make(RmImg *m, int side, int levels, VkFormat format, const char *name) {
    VkImageCreateInfo ci;
    VkImageViewCreateInfo vi;
    VkMemoryRequirements req;
    memset(m, 0, sizeof(*m));
    memset(&ci, 0, sizeof(ci));
    ci.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    ci.imageType = VK_IMAGE_TYPE_2D;
    ci.format = format;
    ci.extent.width = ci.extent.height = (uint32_t)side;
    ci.extent.depth = 1;
    ci.mipLevels = (uint32_t)levels;
    ci.arrayLayers = 1;
    ci.samples = VK_SAMPLE_COUNT_1_BIT;
    ci.tiling = VK_IMAGE_TILING_OPTIMAL;
    ci.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    if (vkCreateImage(VC.device, &ci, 0, &m->image) != VK_SUCCESS) {
        m->image = 0;
        return 0;
    }
    vk_core_name(VK_OBJECT_TYPE_IMAGE, (uint64_t)(uintptr_t)m->image, "rain on the cars: %s %dx%d", name, side, side);
    vkGetImageMemoryRequirements(VC.device, m->image, &req);
    if (!vk_mem_image(&req, &m->mem)) {
        img_free(m);
        return 0;
    }
    vkBindImageMemory(VC.device, m->image, m->mem.memory, m->mem.offset);
    memset(&vi, 0, sizeof(vi));
    vi.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    vi.image = m->image;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.format = format;
    vi.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    vi.subresourceRange.levelCount = (uint32_t)levels;
    vi.subresourceRange.layerCount = 1;
    if (vkCreateImageView(VC.device, &vi, 0, &m->view) != VK_SUCCESS) {
        m->view = 0;
        img_free(m);
        return 0;
    }
    if (levels > 1) {
        vi.subresourceRange.levelCount = 1;
        if (vkCreateImageView(VC.device, &vi, 0, &m->view0) != VK_SUCCESS) {
            m->view0 = 0;
            img_free(m);
            return 0;
        }
    } else {
        m->view0 = m->view;
    }
    m->side = side;
    m->levels = levels;
    m->format = format;
    m->layout = VK_IMAGE_LAYOUT_UNDEFINED;
    m->tex = vk_tex_register(m->image, m->view, side, side, 0, 1);
    if (!m->tex) {
        img_free(m);
        return 0;
    }
    vk_tex_note(m->tex, "(rain on the cars)");
    return 1;
}

static int levels_of(int side) {
    int n = 1;
    while (side > 1) {
        side >>= 1;
        n++;
    }
    return n;
}

static void barrier_lv(VkCommandBuffer cb, VkImage im, uint32_t base, uint32_t count, VkImageLayout from, VkImageLayout to,
                       VkPipelineStageFlags2 ss, VkAccessFlags2 sa, VkPipelineStageFlags2 dst, VkAccessFlags2 da) {
    VkImageMemoryBarrier2 b;
    VkDependencyInfo di;
    memset(&b, 0, sizeof(b));
    b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
    b.srcStageMask = ss;
    b.srcAccessMask = sa;
    b.dstStageMask = dst;
    b.dstAccessMask = da;
    b.oldLayout = from;
    b.newLayout = to;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = im;
    b.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    b.subresourceRange.baseMipLevel = base;
    b.subresourceRange.levelCount = count;
    b.subresourceRange.layerCount = 1;
    memset(&di, 0, sizeof(di));
    di.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
    di.imageMemoryBarrierCount = 1;
    di.pImageMemoryBarriers = &b;
    vkCmdPipelineBarrier2(cb, &di);
}

/* Every level cleared to 0, then readable (the first frame). */
static void img_clear(VkCommandBuffer cb, RmImg *m) {
    VkClearColorValue c;
    VkImageSubresourceRange r;
    memset(&c, 0, sizeof(c));
    memset(&r, 0, sizeof(r));
    r.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    r.levelCount = (uint32_t)m->levels;
    r.layerCount = 1;
    barrier_lv(cb, m->image, 0, (uint32_t)m->levels, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_NONE, 0,
               VK_PIPELINE_STAGE_2_CLEAR_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
    vkCmdClearColorImage(cb, m->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &c, 1, &r);
    barrier_lv(cb, m->image, 0, (uint32_t)m->levels, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
               VK_PIPELINE_STAGE_2_CLEAR_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
               VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    m->layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
}

/* Level 0 of m drawn into (its contents kept: load); the pipeline and the table bound, push constants pc. */
static void target_begin(VkCommandBuffer cb, RmImg *m, VkPipeline pipe, const VkPush *pc) {
    VkRenderingInfo ri;
    VkRenderingAttachmentInfo ca;
    VkViewport v;
    VkRect2D r;
    VkDescriptorSet set;
    barrier_lv(cb, m->image, 0, 1, m->layout, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
               VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
               VK_ACCESS_2_SHADER_SAMPLED_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
               VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
    memset(&ca, 0, sizeof(ca));
    ca.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    ca.imageView = m->view0;
    ca.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    ca.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
    ca.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    memset(&ri, 0, sizeof(ri));
    ri.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
    ri.renderArea.extent.width = ri.renderArea.extent.height = (uint32_t)m->side;
    ri.layerCount = 1;
    ri.colorAttachmentCount = 1;
    ri.pColorAttachments = &ca;
    vkCmdBeginRendering(cb, &ri);
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
    set = vk_tex_set();
    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, vk_prog_layout(), 0, 1, &set, 0, 0);
    memset(&v, 0, sizeof(v));
    v.width = v.height = (float)m->side;
    v.maxDepth = 1.0f;
    vkCmdSetViewport(cb, 0, 1, &v);
    r.offset.x = r.offset.y = 0;
    r.extent.width = r.extent.height = (uint32_t)m->side;
    vkCmdSetScissor(cb, 0, 1, &r);
    vkCmdPushConstants(cb, vk_prog_layout(), VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(*pc), pc);
}

/* Done drawing: level 0 readable, or (mips) its levels made by halving and all readable. */
static void target_end(VkCommandBuffer cb, RmImg *m) {
    int k;
    vkCmdEndRendering(cb);
    if (m->levels <= 1) {
        barrier_lv(cb, m->image, 0, 1, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                   VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                   VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
        m->layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        return;
    }
    barrier_lv(cb, m->image, 0, 1, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
               VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_BLIT_BIT,
               VK_ACCESS_2_TRANSFER_READ_BIT);
    barrier_lv(cb, m->image, 1, (uint32_t)m->levels - 1, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
               VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT, VK_PIPELINE_STAGE_2_BLIT_BIT,
               VK_ACCESS_2_TRANSFER_WRITE_BIT);
    for (k = 1; k < m->levels; k++) {
        VkImageBlit b;
        int s0 = m->side >> (k - 1), s1 = m->side >> k;
        memset(&b, 0, sizeof(b));
        b.srcSubresource.aspectMask = b.dstSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        b.srcSubresource.mipLevel = (uint32_t)(k - 1);
        b.dstSubresource.mipLevel = (uint32_t)k;
        b.srcSubresource.layerCount = b.dstSubresource.layerCount = 1;
        b.srcOffsets[1].x = b.srcOffsets[1].y = s0 > 0 ? s0 : 1;
        b.srcOffsets[1].z = 1;
        b.dstOffsets[1].x = b.dstOffsets[1].y = s1 > 0 ? s1 : 1;
        b.dstOffsets[1].z = 1;
        vkCmdBlitImage(cb, m->image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, m->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &b, VK_FILTER_LINEAR);
        barrier_lv(cb, m->image, (uint32_t)k, 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                   VK_PIPELINE_STAGE_2_BLIT_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_BLIT_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
    }
    barrier_lv(cb, m->image, 0, (uint32_t)m->levels, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
               VK_PIPELINE_STAGE_2_BLIT_BIT, VK_ACCESS_2_TRANSFER_READ_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT,
               VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    m->layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
}

/* A full pass: src (its level 0 read at each texel) into dst; mv0 the program's number. */
static void pass_tri(VkCommandBuffer cb, VkPipeline pipe, const RmImg *src, RmImg *dst, float mv0) {
    VkPush pc;
    memset(&pc, 0, sizeof(pc));
    pc.mv[0] = mv0;
    pc.tex[0] = VK_TEX_WORD(vk_tex_index(src->tex), VK_SAMPLER(0, 0));
    target_begin(cb, dst, pipe, &pc);
    vkCmdDraw(cb, 3, 1, 0, 0);
    target_end(cb, dst);
    R.passes++;
}

/* The splats (n objects of 8 floats) drawn into dst, the larger value kept. */
static void pass_splats(VkCommandBuffer cb, VkPipeline pipe, RmImg *dst, const float *obj, int n) {
    VkPush pc;
    VkSpan sp;
    if (n <= 0) return;
    if (n > RM_SPLATS_MAX) n = RM_SPLATS_MAX;
    sp = vk_arena((VkDeviceSize)n * 32, 16);
    if (!sp.map) return;
    memcpy(sp.map, obj, (size_t)n * 32);
    memset(&pc, 0, sizeof(pc));
    pc.p0 = sp.addr;
    target_begin(cb, dst, pipe, &pc);
    vkCmdDraw(cb, 6, (uint32_t)n * 9u, 0, 0);
    vkCmdEndRendering(cb);
    barrier_lv(cb, dst->image, 0, 1, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
               VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
               VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    dst->layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    R.passes++;
}

static int make_all(void) {
    if (R.drops_upd && R.dfin.image && R.sfin.image) return 1;
    if (R.failed) return 0;
    R.tri_vs = module_of(k_tri_vs, 0, 0, "the triangle");
    R.splat_vs = module_of(k_splat_vs, 0, 0, "the splats");
    R.drops_upd_fs = module_of(k_drops_upd, 1, 1, "the drops' step");
    R.drops_fin_fs = module_of(k_drops_fin, 1, 1, "the drops' picture");
    R.streak_upd_fs = module_of(k_streak_upd, 1, 1, "the streaks' step");
    R.streak_fin_fs = module_of(k_streak_fin, 1, 1, "the streaks' picture");
    R.drop_fs = module_of(k_drop_fs, 1, 0, "a drop");
    R.run_fs = module_of(k_run_fs, 1, 0, "a run");
    if (R.tri_vs && R.splat_vs && R.drops_upd_fs && R.drops_fin_fs && R.streak_upd_fs && R.streak_fin_fs && R.drop_fs && R.run_fs) {
        R.drops_upd = rm_pipeline(R.tri_vs, R.drops_upd_fs, VK_FORMAT_R16G16B16A16_SFLOAT, 0);
        R.drops_fin = rm_pipeline(R.tri_vs, R.drops_fin_fs, VK_FORMAT_R8G8B8A8_UNORM, 0);
        R.streak_upd = rm_pipeline(R.tri_vs, R.streak_upd_fs, VK_FORMAT_R8_UNORM, 0);
        R.streak_fin = rm_pipeline(R.tri_vs, R.streak_fin_fs, VK_FORMAT_R8G8B8A8_UNORM, 0);
        R.drop = rm_pipeline(R.splat_vs, R.drop_fs, VK_FORMAT_R16G16B16A16_SFLOAT, 1);
        R.run = rm_pipeline(R.splat_vs, R.run_fs, VK_FORMAT_R8_UNORM, 1);
    }
    if (R.drops_upd && R.drops_fin && R.streak_upd && R.streak_fin && R.drop && R.run &&
        img_make(&R.ds[0], RM_DROPS, 1, VK_FORMAT_R16G16B16A16_SFLOAT, "the drops' state") &&
        img_make(&R.ds[1], RM_DROPS, 1, VK_FORMAT_R16G16B16A16_SFLOAT, "the drops' state") &&
        img_make(&R.dfin, RM_DROPS, levels_of(RM_DROPS), VK_FORMAT_R8G8B8A8_UNORM, "the drops' map") &&
        img_make(&R.ss[0], RM_STREAKS, 1, VK_FORMAT_R8_UNORM, "the streaks' state") &&
        img_make(&R.ss[1], RM_STREAKS, 1, VK_FORMAT_R8_UNORM, "the streaks' state") &&
        img_make(&R.sfin, RM_STREAKS, levels_of(RM_STREAKS), VK_FORMAT_R8G8B8A8_UNORM, "the streaks' map")) {
        pc_log("rain on the cars: the drops' map %d x %d and the streaks' %d x %d made (%.0f MiB)", RM_DROPS, RM_DROPS, RM_STREAKS, RM_STREAKS,
               (2.0 * RM_DROPS * RM_DROPS * 8 + RM_DROPS * RM_DROPS * 4 * 4.0 / 3.0 + 2.0 * RM_STREAKS * RM_STREAKS + RM_STREAKS * RM_STREAKS * 4 * 4.0 / 3.0) /
                   1048576.0);
        R.cleared = 0;
        return 1;
    }
    R.failed = 1;
    pc_log("rain on the cars: its maps cannot be made: the cars take no drops");
    return 0;
}

int vk_rain_maps(VkCommandBuffer cb, const GfxRainMaps *m, uint32_t words[3]) {
    int u;
    words[0] = words[1] = 0;
    if (!cb || !m || !vk_live() || !make_all()) return 0;
    if (!R.cleared) {
        img_clear(cb, &R.ds[0]);
        img_clear(cb, &R.ds[1]);
        img_clear(cb, &R.dfin);
        img_clear(cb, &R.ss[0]);
        img_clear(cb, &R.ss[1]);
        img_clear(cb, &R.sfin);
        R.cleared = 1;
    }
    if (m->updates > 0) {
        for (u = 0; u < m->updates; u++) {
            pass_tri(cb, R.drops_upd, &R.ds[R.dcur], &R.ds[R.dcur ^ 1], 0.0f);
            R.dcur ^= 1;
        }
        pass_tri(cb, R.streak_upd, &R.ss[R.scur], &R.ss[R.scur ^ 1], m->streak_steps);
        R.scur ^= 1;
        pass_splats(cb, R.drop, &R.ds[R.dcur], m->drops, m->ndrops);
        pass_splats(cb, R.run, &R.ss[R.scur], m->runs, m->nruns);
        pass_tri(cb, R.drops_fin, &R.ds[R.dcur], &R.dfin, 0.0f);
        pass_tri(cb, R.streak_fin, &R.ss[R.scur], &R.sfin, 0.0f);
    }
    words[0] = VK_TEX_WORD(vk_tex_index(R.dfin.tex), VK_SAMPLER(1, 2));
    words[1] = VK_TEX_WORD(vk_tex_index(R.sfin.tex), VK_SAMPLER(1, 2));
    return 1;
}

unsigned vk_rain_passes(void) {
    return R.passes;
}

static void gpu_free(void) {
    int k;
    for (k = 0; k < 2; k++) {
        img_free(&R.ds[k]);
        img_free(&R.ss[k]);
    }
    img_free(&R.dfin);
    img_free(&R.sfin);
    if (VC.device) {
        VkPipeline p[6] = {R.drops_upd, R.drops_fin, R.streak_upd, R.streak_fin, R.drop, R.run};
        VkShaderModule s[8] = {R.tri_vs, R.splat_vs, R.drops_upd_fs, R.drops_fin_fs, R.streak_upd_fs, R.streak_fin_fs, R.drop_fs, R.run_fs};
        for (k = 0; k < 6; k++)
            if (p[k]) vkDestroyPipeline(VC.device, p[k], 0);
        for (k = 0; k < 8; k++)
            if (s[k]) vkDestroyShaderModule(VC.device, s[k], 0);
    }
    R.drops_upd = R.drops_fin = R.streak_upd = R.streak_fin = R.drop = R.run = 0;
    R.tri_vs = R.splat_vs = R.drops_upd_fs = R.drops_fin_fs = R.streak_upd_fs = R.streak_fin_fs = R.drop_fs = R.run_fs = 0;
    R.cleared = 0;
    R.dcur = R.scur = 0;
}

void vk_rain_drop(void) {
    /* (made again at the next frame with drops) */
    gpu_free();
}

void vk_rain_shutdown(void) {
    gpu_free();
}

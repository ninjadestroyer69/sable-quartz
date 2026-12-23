/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * The Vulkan renderer's frames, passes and draws (gfx.h; docs/PORTING_PC.md "Rendering (step C)"):
 *
 *   - Frames: two in flight. A frame's recording opens at its first command (the cockpit's faces and the rear view are
 *     drawn before glview_begin): its slot's fence is waited, what that slot's frame had given back is freed, its
 *     command pool, arena and staging are reset. Each frame has an upload command buffer (copies into new textures and
 *     buffers, layout changes) submitted before its draw command buffer. Too much staging between two frames (a load)
 *     runs and waits for what was recorded so far. Per thread one command pool per slot is made (step E records on
 *     several cores); only the main thread records today.
 *   - The screen: an image of the surface's size in pixels (the window's client area, plat_surface_size), RGBA8 with
 *     a depth buffer (the game's D24X8), multisampled when FSAA asks it (spec_pc_video 1.5, 7.2: resolved at the
 *     frame's end), copied (blit) into the swapchain's picture. Its size is gfx_screen_size: the common code lays the
 *     game's 2D out on it (display.c: the interface's zone, the menus' 800 x 600, the HUD) and the 3D takes all of it;
 *     it is made again when the surface changes, only between two frames (after a frame's presentation), never inside
 *     one. Presentation: VSync (FIFO, else MAILBOX or IMMEDIATE), Delay Video Swap (FIFO: a frame is dropped while the
 *     card still waits to show the one before, as the game's presentation "without waiting").
 *   - OpenGL's conventions of the interface are kept: viewports and scissors from the bottom of the screen, a target's
 *     row 0 at v = 0, depth from -1 to 1 (the programs map it to Vulkan's 0..1), the faces' winding as OpenGL sees it.
 *   - Render targets: an RGBA8 colour image sampled as a texture (the rear view, the cockpit's faces), a depth buffer
 *     when asked; at the game's size (no limit: ~Rearview Target Limit 0).
 *   - States: the pipelines hold the blend and the vertex layout; faces, depth test, write, comparison, bias, viewport,
 *     scissor and the vertex stride are Vulkan 1.3's dynamic states.
 *   - The basic program (the fixed function of old: a map times a colour, the sun on the normal, the fog, the alpha
 *     test) is a GLSL program of its own, its state kept here as OpenGL kept it.
 */
#include "vk_int.h"

#include "common.h"
#include "display.h"
#include "glview.h"
#include "hlsl.h"
#include "jobs.h"
#include "plat.h"
#include "port.h"
#include "shaders.h"

#include "../platform/pc.h"

#include <SDL3/SDL.h>

#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

VkStats vk_stats;

/* ---- render targets (index 0: the screen) ---- */

enum { TARGETS_MAX = 512 };

typedef struct Target {
    int used, w, h;
    int has_depth;   /* made with a depth buffer (kept to make it again after a loss) */
    VkImage color, depth;
    VkImageView cview, dview;
    VkAlloc cmem, dmem;
    unsigned tex;
    VkImageLayout clayout;
    int depth_ready; /* its depth has been written once (cleared at creation) */
    int samples;     /* 1, or the screen's MSAA */
    VkImage resolve; /* the screen multisampled: its single-sample picture, resolved at the frame's end */
    VkAlloc rmem;
    int fmt;         /* its colour (vk_int.h VK_COLOR_*): the screen's picture in place, a render target's own */
    VkImageView rview; /* the resolved picture's view (the world's HDR picture's: the curve's pass reads it), 0 none */
    VkImageLayout rlayout;
    unsigned ptex;   /* the HDR picture as the curve's pass reads it, in the table (its one-sample image), 0 none */
    /* The screen with ~Tone Mapping (vkg_world, vk_tone.c): its other picture, parked while this one is in place (the
       world's HDR picture while the interface draws; the interface's RGBA8 picture while the world draws), swapped in
       whole by pic_swap: everything that draws, copies or reads "the screen" reads the picture in place. */
    struct TargetPic {
        VkImage color, resolve;
        VkImageView cview, rview;
        VkAlloc cmem, rmem;
        VkImageLayout clayout, rlayout;
        int fmt;
        unsigned ptex;
    } alt;
} Target;

static Target g_t[TARGETS_MAX];

/* ---- buffers ---- */

typedef struct Buf {
    int used;
    VkAlloc a;          /* its own storage */
    const void *block;  /* or a block the CPU writes (gfx_buf_block) */
    /* its data kept on the CPU (as the game's engine keeps the geometry it fills its buffers from again after a Reset,
       spec_finitions_pc 6.3): the buffer made again after a loss of the device */
    void *cpu;
    size_t cpu_bytes;
    int stored;         /* it holds data (cpu_bytes of it, cpu 0: allocated without data) */
} Buf;

static Buf *g_buf;
static int g_nbuf, g_capbuf;
static unsigned *g_free_buf;
static int g_nfree_buf, g_capfree_buf;

/* Blocks the CPU writes: the pointer given out and its storage. */
typedef struct Block {
    void *ptr;
    VkAlloc a;
} Block;
static Block *g_blocks;
static int g_nblocks, g_capblocks;

/* ---- frames ---- */

enum { RC_SEC_MAX = 512 }; /* secondary command buffers a thread records in a frame, at most */
/* The timestamps of a frame's slot (the GPU's time of "prof vk:" and of the "perf" lines, gfx_gpu_take): its start, its
   end, then, on a frame of the zones' sample, one where the zone of its commands changes (gfx_gpu_zone), TS_MARKS at
   most. A frame of the sample comes TS_ZONE_US at least after the one before: a mark waits for the work before it
   (ALL_COMMANDS), measured at 0.1 to 0.2 ms of a GPU-bound frame at several hundred frames a second when every frame
   had its marks. */
enum { TS_MARKS = 126, TS_SLOT = 2 + TS_MARKS, TS_ZONE_US = 250000 };

typedef struct ThreadCtx {
    VkCommandPool pool;
    VkCommandBuffer cbs[64];
    int n, used;
    VkCommandBuffer sec[RC_SEC_MAX]; /* the passes' pieces this thread records (rc_record) */
    int nsec, usedsec;
} ThreadCtx;

static struct {
    int ready;
    int open;
    unsigned frame;
    int slot;
    ThreadCtx ctx[VK_FRAMES][VK_THREADS_MAX];
    int threads;
    VkCommandBuffer upload, draw;
    VkFence fence[VK_FRAMES], flush_fence;
    VkSemaphore acquired[VK_FRAMES];
    int submitted[VK_FRAMES];
    unsigned presented; /* the last frame presented, + 1 (0: none yet) */
    VkQueryPool qp;
    int ts[VK_FRAMES];
    double ts_period;
    int zone;                                    /* the zone of the commands being recorded (gfx_gpu_zone) */
    int ts_n[VK_FRAMES];                         /* the slot's marks */
    int ts_zoned[VK_FRAMES];                     /* the slot's frame is of the zones' sample */
    uint64_t ts_zone_at;                         /* when the sample's last frame opened (us) */
    uint8_t ts_zone0[VK_FRAMES];                 /* the zone at the slot's start */
    uint8_t ts_zone[VK_FRAMES][TS_MARKS];        /* the zone from each mark on */
    unsigned ts_full;                            /* frames whose marks ran out (the last zone kept to their end) */
    int zone_every;                              /* the test option ZoneEveryFrame: every frame of the zones' sample */
    int ts_probe[VK_FRAMES];                     /* the slot's frame has the probe of the shadows' reading (PROBE) */
    GfxGpuTimes gpu;                             /* the "perf" lines' totals since gfx_gpu_take */
    int rendering, cur, clear_next;
    uint64_t t_open;
    unsigned surface_n; /* the surface's change number the screen was made at */
    char report[400];
    int capture_wait;
    char capture_name[96];
    /* the device lost: dropped (everything let go of, nothing made again yet), the next try (ms, plat_tick_ms) */
    int dropped;
    uint64_t retry_at;
    int remake_refused; /* the blocks the CPU writes cannot outlive the device: it is not made again */
} F;

/* The OpenGL-like state of the interface. */
static struct {
    int vp[4];
    int sc_on, sc[4];
    GfxState st;
    int front_ccw;
    int front_flip; /* gfx_front_flip */
    /* the basic program */
    unsigned arrays;
    int stride, pos_dims;
    size_t pos_off;
    long nrm_off, uv_off;
    const float *cl_xyz, *cl_uv;
    int client;
    int tex_on, lighting, alpha_func;
    float color[4], alpha_ref, light_eye[3], ambient[3], light_col[3];
    int fog_mode;
    float fog[3], fog_col[3];
    float mv[16], proj[16];
    int bdirty;
    unsigned bepoch;
    VkDeviceAddress baddr;
    /* bindings */
    unsigned vbuf, ibuf;
    GfxProg *prog;
    unsigned unit[8];
    float bias[8]; /* the level bias of each unit's texture (unit 0: the basic program's too) */
    uint8_t addr[8]; /* each unit's addressing (gfx.h GFX_ADDR_SET ...; 0 its texture's own) */
} S;

/* The world's part of the frame (~Tone Mapping: gfx_world, vk_tone.c): while on, the screen's draws go to its HDR
   picture; the rectangle it covered is brought to the interface's picture by the curve (world_pass) before the next
   draw of the interface, a read-back or the frame's end. */
static struct {
    int on;      /* the HDR picture in place on the screen (g_t[0]) */
    int pending; /* drawn since the curve's last pass: the pass is owed */
    int clear;   /* the HDR picture not yet drawn this frame: cleared at its first pass */
    int mode;    /* the pending part's: 1 its views own the rectangle, 2 drawn over the page (gfx.h gfx_world) */
    int page;    /* the page brought into the HDR picture under it (vk_tone_import) */
    int has, x0, y0, x1, y1; /* the rectangle the world covers (Vulkan's, from the top) */
    unsigned passes, failed;
} W;

/* The page under a view drawn over it (gfx_world 2, the showroom): the screen's picture copied (one sample), brought
   into the HDR picture before the view (vk_tone_import). */
static struct {
    VkImage image;
    VkImageView view;
    VkAlloc mem;
    unsigned tex;
    int w, h;
    VkImageLayout layout;
} PAGE;

/* What the command buffer has been given, so that each draw sets only what changed. */
static struct {
    VkPipeline pipe;
    VkPipelineLayout layout;
    int set_bound;
    VkViewport vp;
    VkRect2D sc;
    int vp_set, sc_set;
    int cull, front, dtest, dwrite, dfunc, bias_on, bias;
    VkBuffer vb, ib;
    VkDeviceSize vb_off, ib_off, vb_stride;
    VkDescriptorSet mod_set;
} C;

static void cmd_forget(void) {
    memset(&C, 0, sizeof(C));
    C.cull = C.front = C.dtest = C.dwrite = C.dfunc = C.bias_on = C.bias = -1;
}

/* ---- the port's dynamic sun shadows (game/gfx.h gfx_sun_*; ~Dynamic Shadows, ~Cloud Shadows) ----
   The cascades: one 32-bit float depth image of n layers, each layer drawn in a pass of its own (depth only, cleared,
   both faces, the depth clamped, a slope-scaled bias), then read by the lit programs through the table's binding 3 with
   the comparing sampler of binding 4. A draw in a cascade's pass takes the depth programs (vk_prog.c): the bound
   program's model-view and vertex position (and its palette, its base map's alpha when tested), the cascade's projection.
   The views' block (GfxSunShadow, SUN_BLOCK bytes in the frame's arena) is pointed to by the frame's block of every program
   (FrameP.sh); without one, a block that reads nothing. */

static struct {
    int side, n;                                     /* asked (kept through a device made again) */
    VkImage image;
    VkAlloc mem;
    VkImageView array_view, layer_view[GFX_SUN_CASCADES];
    VkImageLayout layout[GFX_SUN_CASCADES];
    int held[GFX_SUN_CASCADES];                      /* the layer holds what its last pass drew (its pass may keep it) */
    int pass;                                        /* the cascade being drawn + 1, 0 none */
    int saved_cur;
    VkDeviceAddress fp;                              /* the cascade's frame block (its projection) */
    VkDeviceAddress addr, off_addr;                  /* the views' block, the block of no shadow */
    unsigned epoch, off_epoch;
    const void *map, *off_map;                       /* their bytes as written (~Ambient Occlusion's copies, ao_block) */
    unsigned draws, passes;
    int zone_was;                                    /* the zone before a cascade's or a cover map's pass (gfx_gpu_zone) */
    GfxSunShadow cpu;                                /* the views' block as given, for the mods' shaders (~Mod Shader
                                                        Shadows), and its count of changes; cpu_on 0: none */
    int cpu_on;
    unsigned cpu_epoch;
    /* the diagnostic option Checkpoints: the texture words the views' block at addr has the programs read (the clouds'
       map, the last frame's copies, the water's maps), as written there: a draw's marks take them without reading the
       arena (the GPU's memory, slow for the CPU to read) */
    uint32_t words[14];
    int nwords;
    /* ~Directional Light (game/gfx.h GfxSceneLight): every view's, in every block (the block of no shadow too): dl
       (on, the sun's factor) and dc[6] (the sky's cube) at 1520; its count of changes (the block of no shadow made
       again) */
    float light[28];
    unsigned light_serial, off_light;
} SUN;

/* The views' block (SunP of vk_prog.c): its bytes (the wet look's probe's address and word at 1504 and 1512, the
   directional light's at 1520, the ambient occlusion's word at 1632, the wet ground's own view at 1648). It and the
   mods' rows (vk_sun_rows) hold five cascades. */
#define SUN_BLOCK 1744
#define SUN_LIGHT_AT 380
#define SUN_AO_AT 408
_Static_assert(GFX_SUN_CASCADES == 5, "the views' block and the mods' rows hold five cascades");

static void sun_images_free(void) {
    int k;
    if (VC.device) {
        if (SUN.array_view) vkDestroyImageView(VC.device, SUN.array_view, 0);
        for (k = 0; k < GFX_SUN_CASCADES; k++) {
            if (SUN.layer_view[k]) vkDestroyImageView(VC.device, SUN.layer_view[k], 0);
        }
        if (SUN.image) vkDestroyImage(VC.device, SUN.image, 0);
    }
    vk_mem_free_now(&SUN.mem);
    SUN.image = 0;
    SUN.array_view = 0;
    memset(SUN.layer_view, 0, sizeof(SUN.layer_view));
    /* the table forgets the view too: a table made again (a device made again) wrote the destroyed view, the dead
       device's, into its binding 3 before the cascades were made again (the programs read it only with SUN.image) */
    vk_tex_sun_view(0);
}

/* An image barrier on one layer of the cascades. */
static void sun_barrier(VkCommandBuffer cb, int layer, int count, VkImageLayout from, VkImageLayout to, VkPipelineStageFlags2 src_stage,
                        VkAccessFlags2 src_access, VkPipelineStageFlags2 dst_stage, VkAccessFlags2 dst_access) {
    VkImageMemoryBarrier2 b;
    VkDependencyInfo di;
    memset(&b, 0, sizeof(b));
    b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
    b.srcStageMask = src_stage;
    b.srcAccessMask = src_access;
    b.dstStageMask = dst_stage;
    b.dstAccessMask = dst_access;
    b.oldLayout = from;
    b.newLayout = to;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = SUN.image;
    b.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
    b.subresourceRange.levelCount = 1;
    b.subresourceRange.baseArrayLayer = (uint32_t)layer;
    b.subresourceRange.layerCount = (uint32_t)count;
    memset(&di, 0, sizeof(di));
    di.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
    di.imageMemoryBarrierCount = 1;
    di.pImageMemoryBarriers = &b;
    vkCmdPipelineBarrier2(cb, &di);
}

/* The cascades' image and views made at SUN.side x SUN.n, cleared to the far depth (read before any is drawn: lit). */
static int sun_images(void) {
    VkImageCreateInfo ci;
    VkImageViewCreateInfo vi;
    VkMemoryRequirements req;
    VkCommandBuffer cb;
    VkClearDepthStencilValue dc;
    VkImageSubresourceRange r;
    int k;
    memset(&ci, 0, sizeof(ci));
    ci.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    ci.imageType = VK_IMAGE_TYPE_2D;
    ci.format = VK_SUN_DEPTH_FORMAT;
    ci.extent.width = ci.extent.height = (uint32_t)SUN.side;
    ci.extent.depth = 1;
    ci.mipLevels = 1;
    ci.arrayLayers = (uint32_t)SUN.n;
    ci.samples = VK_SAMPLE_COUNT_1_BIT;
    ci.tiling = VK_IMAGE_TILING_OPTIMAL;
    ci.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    if (vkCreateImage(VC.device, &ci, 0, &SUN.image) != VK_SUCCESS) {
        SUN.image = 0;
        return 0;
    }
    vk_core_name(VK_OBJECT_TYPE_IMAGE, (uint64_t)(uintptr_t)SUN.image, "sun cascades %d of %dx%d", SUN.n, SUN.side, SUN.side);
    vkGetImageMemoryRequirements(VC.device, SUN.image, &req);
    if (!vk_mem_image(&req, &SUN.mem)) {
        vkDestroyImage(VC.device, SUN.image, 0);
        SUN.image = 0;
        return 0;
    }
    vkBindImageMemory(VC.device, SUN.image, SUN.mem.memory, SUN.mem.offset);
    memset(&vi, 0, sizeof(vi));
    vi.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    vi.image = SUN.image;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
    vi.format = VK_SUN_DEPTH_FORMAT;
    vi.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
    vi.subresourceRange.levelCount = 1;
    vi.subresourceRange.layerCount = (uint32_t)SUN.n;
    if (vkCreateImageView(VC.device, &vi, 0, &SUN.array_view) != VK_SUCCESS) {
        sun_images_free();
        return 0;
    }
    for (k = 0; k < SUN.n; k++) {
        vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vi.subresourceRange.baseArrayLayer = (uint32_t)k;
        vi.subresourceRange.layerCount = 1;
        if (vkCreateImageView(VC.device, &vi, 0, &SUN.layer_view[k]) != VK_SUCCESS) {
            sun_images_free();
            return 0;
        }
    }
    cb = vk_cmd_upload();
    if (cb) {
        memset(&r, 0, sizeof(r));
        r.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
        r.levelCount = 1;
        r.layerCount = (uint32_t)SUN.n;
        dc.depth = 1.0f;
        dc.stencil = 0;
        sun_barrier(cb, 0, SUN.n, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_NONE, 0,
                    VK_PIPELINE_STAGE_2_CLEAR_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
        vkCmdClearDepthStencilImage(cb, SUN.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &dc, 1, &r);
        sun_barrier(cb, 0, SUN.n, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_CLEAR_BIT,
                    VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    }
    for (k = 0; k < GFX_SUN_CASCADES; k++) {
        SUN.layout[k] = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        SUN.held[k] = 0;
    }
    vk_tex_sun_view(SUN.array_view);
    return 1;
}

/* ---- the screen's depth copy (game/gfx.h gfx_screen_depth_copy: ~Wet Reflections) ----
   An image of the depth's format, one sample: the screen's depth resolved into it by an empty pass (its depth
   attachment's resolve, sample 0) or copied (one sample); two views: both aspects (the resolve's attachment) and the
   depth's (registered in the table, read by the programs). */
static struct {
    VkImage image;
    VkImageView view, att;
    VkAlloc mem;
    unsigned tex;
    int w, h;
    VkImageLayout layout;
} DCOPY;

/* ---- a render target's depth copy (game/gfx.h gfx_target_depth_copy: ~Wet Mirror View) ----
   An image of the depth's format, one sample, the target's size: the bound target's depth copied into it (a target has
   one sample); its depth view registered in the table, read by the programs. */
static struct {
    VkImage image;
    VkImageView view;
    VkAlloc mem;
    unsigned tex;
    int w, h;
    VkImageLayout layout;
} TDCOPY;

/* ---- the screen's copy (game/gfx.h gfx_screen_copy: the drops on the screen), the glass's (gfx_rain_glass_copy), a
   render target's (gfx_target_copy: the drops on the mirrors) ---- */

typedef struct ScopyImg {
    VkImage image;
    VkImageView view;
    VkAlloc mem;
    unsigned tex;
    int w, h, fmt; /* fmt: the picture it copies (the world's HDR one with ~Tone Mapping) */
    VkImageLayout layout;
} ScopyImg;
static ScopyImg SCOPY, GCOPY, TCOPY;

/* Both copies let go of now, their places in the table given back (the device lost, the end): made again when the
   common code asks for them. The depth's copy was kept through a device made again (25 November 2026): its image,
   views and memory, the dead device's, were used again as they were (the resolve wrote to the old device's address:
   the second loss two frames later, then the driver's crash; docs/PORTING_PC.md "The crashes of 25 November"). */
static void pre_free(int now);
static void probe_free_images(int now);
static void ao_free(int now);

static void page_free(int now);

static void copies_drop(void) {
    pre_free(1);
    ao_free(1);
    page_free(1);
    probe_free_images(1);
    if (SCOPY.tex) vk_tex_unregister(SCOPY.tex);
    if (GCOPY.tex) vk_tex_unregister(GCOPY.tex);
    if (TCOPY.tex) vk_tex_unregister(TCOPY.tex);
    if (DCOPY.tex) vk_tex_unregister(DCOPY.tex);
    if (TDCOPY.tex) vk_tex_unregister(TDCOPY.tex);
    if (VC.device) {
        if (SCOPY.view) vkDestroyImageView(VC.device, SCOPY.view, 0);
        if (SCOPY.image) vkDestroyImage(VC.device, SCOPY.image, 0);
        if (GCOPY.view) vkDestroyImageView(VC.device, GCOPY.view, 0);
        if (GCOPY.image) vkDestroyImage(VC.device, GCOPY.image, 0);
        if (TCOPY.view) vkDestroyImageView(VC.device, TCOPY.view, 0);
        if (TCOPY.image) vkDestroyImage(VC.device, TCOPY.image, 0);
        if (DCOPY.view) vkDestroyImageView(VC.device, DCOPY.view, 0);
        if (DCOPY.att) vkDestroyImageView(VC.device, DCOPY.att, 0);
        if (DCOPY.image) vkDestroyImage(VC.device, DCOPY.image, 0);
        if (TDCOPY.view) vkDestroyImageView(VC.device, TDCOPY.view, 0);
        if (TDCOPY.image) vkDestroyImage(VC.device, TDCOPY.image, 0);
    }
    vk_mem_free_now(&SCOPY.mem);
    memset(&SCOPY, 0, sizeof(SCOPY));
    vk_mem_free_now(&GCOPY.mem);
    memset(&GCOPY, 0, sizeof(GCOPY));
    vk_mem_free_now(&TCOPY.mem);
    memset(&TCOPY, 0, sizeof(TCOPY));
    vk_mem_free_now(&DCOPY.mem);
    memset(&DCOPY, 0, sizeof(DCOPY));
    vk_mem_free_now(&TDCOPY.mem);
    memset(&TDCOPY, 0, sizeof(TDCOPY));
}


/* ---- a pass's commands recorded by several threads (docs/PORTING_PC.md §32) ----
   With RecordThreads (rfpc.ini; -1 by default, the useful count), a pass's commands are kept in a list on the main
   thread, already resolved (the pipelines made, the parameter blocks written to the frame's arena, the descriptor sets
   made: everything the draw functions do, the same way), and cut every RecordChunk draws; each piece is recorded by a
   worker into a secondary command buffer of its own pool (one per thread and frame slot) while the main thread goes on
   with the pass, each piece first setting again the state the pass had where it starts (a secondary inherits none).
   The pass's last piece is recorded by the main thread itself. At the pass's end the primary begins the pass for
   secondaries and executes them in their order: every draw is given the same state, pipeline, buffers, push and
   parameters as the one thread gave it, in the same order: the same picture. A pass of one piece is played by the main
   thread into the primary. Nothing of a piece is shared but read: the pieces' buffers, the pipelines and sets. */

enum { RC_PIPE, RC_SET, RC_VP, RC_SC, RC_CULL, RC_FRONT, RC_DTEST, RC_DWRITE, RC_DFUNC, RC_BIASON, RC_BIAS, RC_VB, RC_IB, RC_PUSH, RC_DRAW,
       RC_DRAWI, RC_CLEAR, RC_CHECK, RC_TS };

/* The diagnostic option Checkpoints: what a mark stands for (checkpoint, below). */
enum { CK_RING = 16384, CK_DRAW = 0, CK_CASCADE, CK_2D, CK_COPY, CK_DEPTH_COPY, CK_FRAME_END, CK_MOD };
static void checkpoint(int kind, unsigned prog, const GfxProg *p, const VkPush *pc, VkCommandBuffer direct);
/* At a slot's submission (opening 0) and once its fence is waited (opening 1): its marks' addresses checked; 2, the
   end: the counts to the log. */
static void checkpoints_slot(int opening, int slot);

typedef struct RcSet {
    VkPipelineLayout layout;
    VkDescriptorSet set, set1; /* set1: a mod's set 1, the bindless table (~Mod Shader Shadows), 0 none */
    uint32_t n, offs[4];
} RcSet;
typedef struct RcBuf {
    VkBuffer buf;
    VkDeviceSize off, stride;
} RcBuf;
typedef struct RcPush {
    VkPipelineLayout layout;
    VkPush pc;
} RcPush;
typedef struct RcDraw {
    uint32_t count, first;
} RcDraw;
typedef struct RcClear {
    uint32_t n;
    VkClearAttachment a[2];
    VkClearRect r;
} RcClear;

/* What the pass has set so far (where a piece starts); -1 or 0: not set. */
typedef struct RcState {
    VkPipeline pipe;
    RcSet set;
    VkViewport vp;
    VkRect2D sc;
    int vp_set, sc_set, cull, front, dtest, dwrite, dfunc, bias_on, bias_set;
    float bias;
    RcBuf vb, ib;
} RcState;

typedef struct RcChunk {
    RcState start;
    uint8_t *buf; /* the commands: a type and a size (4 bytes each), the arguments (8-byte steps) */
    size_t n, cap;
    int draws, slot, depth, stencil, samples, fmt;
    VkCommandBuffer cb; /* the secondary it was recorded into */
} RcChunk;

static struct {
    Jobs *jobs;
    int workers, chunk_draws;
    int defer;          /* this pass's commands go to the list */
    int target, clear;  /* the pass's target and its clears at the start (begin_rendering) */
    RcState cur;
    RcChunk **chunk;    /* the pieces (made once, kept with their buffers) */
    int nchunk, capchunk, used;
    int given, busy;    /* pieces of this pass given to the workers; some not yet waited for */
    unsigned seq;       /* pieces given this frame (the worker of each: seq modulo the workers) */
    int want;           /* the test command "recthreads N": the workers used from the next frame (-1 none asked) */
    uint64_t acc_us, acc_wait; /* since the last "recthreads": the main thread's recording, its waits, frames, pieces */
    unsigned acc_frames, acc_chunks;
    /* which passes are cut: the n-th pass of a frame is when the n-th pass of the frame before drew twice a piece or more
       (a small pass, an interface's or a gauge's, costs more as a list than straight) */
    int ord;
    unsigned ord_draws0, ndraws;
    unsigned prev_draws[64], this_draws[64];
    int lane_given[VK_THREADS_MAX];
    VkCommandBuffer *cbs;
    int capcbs;
} R;

static void rc_state_reset(RcState *s) {
    memset(s, 0, sizeof(*s));
    s->cull = s->front = s->dtest = s->dwrite = s->dfunc = s->bias_on = -1;
}

/* One command on a command buffer. */
static void rc_emit(VkCommandBuffer cb, int type, const void *p) {
    switch (type) {
    case RC_PIPE: vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, *(const VkPipeline *)p); break;
    case RC_SET: {
        const RcSet *s = p;
        VkDescriptorSet two[2];
        two[0] = s->set;
        two[1] = s->set1;
        vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, s->layout, 0, s->set1 ? 2 : 1, two, s->n, s->n ? s->offs : 0);
        break;
    }
    case RC_VP: vkCmdSetViewport(cb, 0, 1, (const VkViewport *)p); break;
    case RC_SC: vkCmdSetScissor(cb, 0, 1, (const VkRect2D *)p); break;
    case RC_CULL: vkCmdSetCullMode(cb, *(const int *)p ? VK_CULL_MODE_BACK_BIT : VK_CULL_MODE_NONE); break;
    case RC_FRONT: vkCmdSetFrontFace(cb, *(const int *)p ? VK_FRONT_FACE_COUNTER_CLOCKWISE : VK_FRONT_FACE_CLOCKWISE); break;
    case RC_DTEST: vkCmdSetDepthTestEnable(cb, (VkBool32)*(const int *)p); break;
    case RC_DWRITE: vkCmdSetDepthWriteEnable(cb, (VkBool32)*(const int *)p); break;
    case RC_DFUNC: vkCmdSetDepthCompareOp(cb, (VkCompareOp)*(const int *)p); break;
    case RC_BIASON: vkCmdSetDepthBiasEnable(cb, (VkBool32)*(const int *)p); break;
    case RC_BIAS: vkCmdSetDepthBias(cb, *(const float *)p, 0.0f, *(const float *)p); break;
    case RC_VB: {
        const RcBuf *b = p;
        vkCmdBindVertexBuffers2(cb, 0, 1, &b->buf, &b->off, 0, &b->stride);
        break;
    }
    case RC_IB: {
        const RcBuf *b = p;
        vkCmdBindIndexBuffer(cb, b->buf, b->off, VK_INDEX_TYPE_UINT16);
        break;
    }
    case RC_PUSH: {
        const RcPush *q = p;
        vkCmdPushConstants(cb, q->layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(q->pc), &q->pc);
        break;
    }
    case RC_DRAW: vkCmdDraw(cb, ((const RcDraw *)p)->count, 1, ((const RcDraw *)p)->first, 0); break;
    case RC_DRAWI: vkCmdDrawIndexed(cb, ((const RcDraw *)p)->count, 1, ((const RcDraw *)p)->first, 0, 0); break;
    case RC_CHECK: vk_cmd_checkpoint(cb, (const void *)(uintptr_t)*(const uint64_t *)p); break;
    case RC_TS: vkCmdWriteTimestamp2(cb, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, F.qp, *(const uint32_t *)p); break;
    case RC_CLEAR: {
        const RcClear *c = p;
        vkCmdClearAttachments(cb, c->n, c->a, 1, &c->r);
        break;
    }
    default: break;
    }
}

static void rc_track(RcState *s, int type, const void *p) {
    switch (type) {
    case RC_PIPE: s->pipe = *(const VkPipeline *)p; break;
    case RC_SET: s->set = *(const RcSet *)p; break;
    case RC_VP: s->vp = *(const VkViewport *)p, s->vp_set = 1; break;
    case RC_SC: s->sc = *(const VkRect2D *)p, s->sc_set = 1; break;
    case RC_CULL: s->cull = *(const int *)p; break;
    case RC_FRONT: s->front = *(const int *)p; break;
    case RC_DTEST: s->dtest = *(const int *)p; break;
    case RC_DWRITE: s->dwrite = *(const int *)p; break;
    case RC_DFUNC: s->dfunc = *(const int *)p; break;
    case RC_BIASON: s->bias_on = *(const int *)p; break;
    case RC_BIAS: s->bias = *(const float *)p, s->bias_set = 1; break;
    case RC_VB: s->vb = *(const RcBuf *)p; break;
    case RC_IB: s->ib = *(const RcBuf *)p; break;
    default: break;
    }
}

/* The state where a piece starts, set again on its command buffer. */
static void rc_prologue(VkCommandBuffer cb, const RcState *s) {
    if (s->pipe) rc_emit(cb, RC_PIPE, &s->pipe);
    if (s->set.set) rc_emit(cb, RC_SET, &s->set);
    if (s->vp_set) rc_emit(cb, RC_VP, &s->vp);
    if (s->sc_set) rc_emit(cb, RC_SC, &s->sc);
    if (s->cull >= 0) rc_emit(cb, RC_CULL, &s->cull);
    if (s->front >= 0) rc_emit(cb, RC_FRONT, &s->front);
    if (s->dtest >= 0) rc_emit(cb, RC_DTEST, &s->dtest);
    if (s->dwrite >= 0) rc_emit(cb, RC_DWRITE, &s->dwrite);
    if (s->dfunc >= 0) rc_emit(cb, RC_DFUNC, &s->dfunc);
    if (s->bias_on >= 0) rc_emit(cb, RC_BIASON, &s->bias_on);
    if (s->bias_set) rc_emit(cb, RC_BIAS, &s->bias);
    if (s->vb.buf) rc_emit(cb, RC_VB, &s->vb);
    if (s->ib.buf) rc_emit(cb, RC_IB, &s->ib);
}

static void rc_play(VkCommandBuffer cb, const uint8_t *b, size_t n) {
    size_t at = 0;
    while (at < n) {
        uint32_t type, size;
        memcpy(&type, b + at, 4);
        memcpy(&size, b + at + 4, 4);
        rc_emit(cb, (int)type, b + at + 8);
        at += 8u + size;
    }
}

/* A secondary command buffer of a thread's pool for a piece of the pass, begun inside it. */
static VkCommandBuffer rc_secondary(ThreadCtx *t, const RcChunk *c) {
    VkCommandBufferInheritanceRenderingInfo ir;
    VkCommandBufferInheritanceInfo ii;
    VkCommandBufferBeginInfo bi;
    VkFormat color = vk_color_format(c->fmt);
    VkCommandBuffer cb;
    if (t->usedsec >= t->nsec) {
        VkCommandBufferAllocateInfo ai;
        if (t->nsec >= RC_SEC_MAX) return 0;
        memset(&ai, 0, sizeof(ai));
        ai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        ai.commandPool = t->pool;
        ai.level = VK_COMMAND_BUFFER_LEVEL_SECONDARY;
        ai.commandBufferCount = 1;
        if (vkAllocateCommandBuffers(VC.device, &ai, &t->sec[t->nsec]) != VK_SUCCESS) return 0;
        t->nsec++;
    }
    cb = t->sec[t->usedsec++];
    memset(&ir, 0, sizeof(ir));
    ir.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_INHERITANCE_RENDERING_INFO;
    ir.colorAttachmentCount = 1;
    ir.pColorAttachmentFormats = &color;
    ir.depthAttachmentFormat = c->depth ? VC.depth_format : VK_FORMAT_UNDEFINED;
    ir.stencilAttachmentFormat = c->stencil ? VC.depth_format : VK_FORMAT_UNDEFINED;
    ir.rasterizationSamples = c->samples > 1 ? (VkSampleCountFlagBits)c->samples : VK_SAMPLE_COUNT_1_BIT;
    memset(&ii, 0, sizeof(ii));
    ii.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_INHERITANCE_INFO;
    ii.pNext = &ir;
    memset(&bi, 0, sizeof(bi));
    bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT | VK_COMMAND_BUFFER_USAGE_RENDER_PASS_CONTINUE_BIT;
    bi.pInheritanceInfo = &ii;
    if (vkBeginCommandBuffer(cb, &bi) != VK_SUCCESS) return 0;
    return cb;
}

/* A worker (lane 1..) or the main thread (lane 0) records a piece. */
static void rc_record(void *arg, int item, int lane) {
    RcChunk *c = arg;
    (void)item;
    c->cb = rc_secondary(&F.ctx[c->slot][lane], c);
    if (!c->cb) return;
    rc_prologue(c->cb, &c->start);
    rc_play(c->cb, c->buf, c->n);
    vkEndCommandBuffer(c->cb);
}

static void rc_chunk_new(void) {
    RcChunk *c;
    if (R.used >= R.nchunk) {
        if (R.nchunk >= R.capchunk) {
            R.capchunk = R.capchunk ? R.capchunk * 2 : 32;
            R.chunk = xrealloc(R.chunk, (size_t)R.capchunk * sizeof(RcChunk *));
        }
        R.chunk[R.nchunk] = xmalloc(sizeof(RcChunk));
        memset(R.chunk[R.nchunk], 0, sizeof(RcChunk));
        R.nchunk++;
    }
    c = R.chunk[R.used++];
    c->n = 0;
    c->draws = 0;
    c->cb = 0;
    c->start = R.cur;
    c->slot = F.slot;
    c->depth = g_t[R.target].depth != 0;
    c->stencil = c->depth && vk_depth_has_stencil();
    c->samples = g_t[R.target].samples;
    c->fmt = g_t[R.target].fmt;
}

/* The piece being filled, given to its worker when its lane has room this frame (else it goes on growing). */
static void rc_give(RcChunk *c) {
    int lane = (int)(R.seq % (unsigned)R.workers) + 1;
    if (R.lane_given[lane] >= RC_SEC_MAX) return;
    R.lane_given[lane]++;
    jobs_push(R.jobs, (int)R.seq, rc_record, c, 0);
    R.seq++;
    R.given++;
    R.busy = 1;
    rc_chunk_new();
}

static void rc_put(int type, const void *p, size_t size) {
    RcChunk *c = R.chunk[R.used - 1];
    uint32_t t = (uint32_t)type, z = (uint32_t)((size + 7u) & ~(size_t)7u);
    if (c->n + 8u + z > c->cap) {
        size_t cap = c->cap ? c->cap : 4096;
        while (cap < c->n + 8u + z) cap *= 2;
        c->buf = xrealloc(c->buf, cap);
        c->cap = cap;
    }
    memcpy(c->buf + c->n, &t, 4);
    memcpy(c->buf + c->n + 4, &z, 4);
    memcpy(c->buf + c->n + 8, p, size);
    c->n += 8u + z;
    rc_track(&R.cur, type, p);
    /* (a pass kept in the list for its depth prepass alone, without workers: one piece, played at its end) */
    if ((type == RC_DRAW || type == RC_DRAWI) && ++c->draws >= R.chunk_draws && R.workers > 0) rc_give(c);
}

/* ---- the main view's depth prepass (the sun shadows' reading once a visible pixel; docs/PORTING_PC.md 36) ----
   The lit programs read the sun's cascades at every fragment they draw, also the fragments a nearer surface covers
   later (the order of a scene's lots is the game's, by material). The screen's pass of a 3D view (gfx_view_3d) is kept
   in the list, and the depth of its plain opaque draws is drawn first into an image of its own (PRE): the same
   triangles through the depth programs (vk_prog.c, a pipeline of key.depth 3), the same viewport, scissors, faces,
   depth test, function and bias, the same clears; a draw that cuts by its alpha, a mod's program, a projector, a
   shadow or the sky's is left out (its depth is not the depth programs'). That depth is final at the pass's end: no
   fragment nearer than it but those of the draws left out. A lit program whose draw tests the depth with "<", "<=" or
   "==" and no bias then reads its pixel there (SunP w.w, the image's word) and leaves the cascades unread when its
   fragment is farther than it by more than 2^-20: such a fragment is covered by the end of the pass (by the draw that
   wrote that depth, or by an opaque draw nearer still), its colour never seen; the visible one reads them as before,
   the same function, the same result. What would break that is stopped: from a blended draw that writes the depth
   (a window seen through), no draw goes into the prepass, and no draw skips after a depth clear or a draw that writes
   the depth with another function (the depth would no longer only come nearer). Option DepthPrepass (rfpc.ini, 1 by
   default): 0 none. With the screen multisampled (FSAA) no draw skips; the pass is made for ~Ambient Occlusion only
   (its depth at the pixels' centres, one sample a pixel). */
static struct {
    int on;             /* the option */
    int armed;          /* the pass being recorded has a prepass */
    int stopped;        /* a blended draw wrote the depth: nothing more into the prepass */
    int barrier;        /* a depth clear after the stop, or a draw writing the depth with another function: no skip */
    int used, draws;    /* draws that took the skipping block, draws of the prepass */
    int draw_in;        /* the draw being prepared goes into the prepass (pipe, pc) */
    VkPipeline pipe;
    VkPush pc;
    RcState start;      /* the pass's state when the prepass began */
    uint8_t *buf;       /* its commands (rc_play's format) */
    size_t n, cap;
    VkImage image;
    VkImageView view, att; /* the depth's view (read), both aspects' (drawn) */
    VkAlloc mem;
    unsigned tex;
    int w, h;
    VkImageLayout layout;
    VkDeviceAddress addr; /* the views' block with the prepass's word, this frame (0 none) */
    const void *map;      /* its bytes as written */
    unsigned epoch;
    VkDeviceAddress probe_sh; /* the views' block of the pass's view, for the probe (its epoch: probe_epoch) */
    unsigned probe_epoch;
    uint64_t frames, runs, sum_draws, skips_draws, all_draws, stops; /* the "prof vk" line's counts */
} PRE;

static void pre_put(int type, const void *p, size_t size) {
    uint32_t t = (uint32_t)type, z = (uint32_t)((size + 7u) & ~(size_t)7u);
    if (PRE.n + 8u + z > PRE.cap) {
        size_t cap = PRE.cap ? PRE.cap : 16384;
        while (cap < PRE.n + 8u + z) cap *= 2;
        PRE.buf = xrealloc(PRE.buf, cap);
        PRE.cap = cap;
    }
    memcpy(PRE.buf + PRE.n, &t, 4);
    memcpy(PRE.buf + PRE.n + 4, &z, 4);
    memcpy(PRE.buf + PRE.n + 8, p, size);
    PRE.n += 8u + z;
}

/* A command of the pass mirrored into its prepass: the state, the buffers, the depth clears, the draws that go there
   with their depth pipeline and push block. */
static void pre_mirror(int type, const void *p, size_t size) {
    switch (type) {
    case RC_VP: case RC_SC: case RC_CULL: case RC_FRONT: case RC_DTEST: case RC_DWRITE: case RC_DFUNC: case RC_BIASON: case RC_BIAS:
    case RC_VB: case RC_IB:
        if (!PRE.stopped) pre_put(type, p, size);
        break;
    case RC_CLEAR: {
        const RcClear *c = p;
        uint32_t i;
        for (i = 0; i < c->n; i++) {
            if (!(c->a[i].aspectMask & VK_IMAGE_ASPECT_DEPTH_BIT)) continue;
            if (PRE.stopped) {
                PRE.barrier = 1;
            } else {
                RcClear d;
                memset(&d, 0, sizeof(d));
                d.n = 1;
                d.a[0] = c->a[i];
                d.r = c->r;
                pre_put(RC_CLEAR, &d, sizeof(d));
            }
        }
        break;
    }
    case RC_DRAW: case RC_DRAWI:
        if (PRE.draw_in && !PRE.stopped) {
            RcPush q;
            q.layout = vk_prog_layout();
            q.pc = PRE.pc;
            pre_put(RC_PIPE, &PRE.pipe, sizeof(PRE.pipe));
            pre_put(RC_PUSH, &q, sizeof(q));
            pre_put(type, p, size);
            PRE.draws++;
        }
        PRE.draw_in = 0;
        break;
    default: break;
    }
}

/* A command of the pass being recorded: to the list, or straight to the frame's command buffer. */
static void rc_cmd(int type, const void *p, size_t size) {
    if (type == RC_DRAW || type == RC_DRAWI) R.ndraws++;
    if (R.defer) {
        rc_put(type, p, size);
        if (PRE.armed) pre_mirror(type, p, size);
    } else {
        rc_emit(F.draw, type, p);
    }
}

/* The pass's pieces given up (the device lost): the workers' work waited for, the list emptied. */
static void rc_abandon(void) {
    if (R.busy) jobs_drain(R.jobs);
    R.busy = 0;
    R.given = 0;
    R.used = 0;
    R.defer = 0;
}

/* The pool of recording threads: RecordThreads (rfpc.ini or --RecordThreads; -1 the useful count, 0 none: every
   command straight to the frame's command buffer, as before), pieces of RecordChunk draws. */
static void rc_setup(void) {
    int want = pc_setting_int("RecordThreads", -1);
    R.chunk_draws = pc_setting_int("RecordChunk", 64);
    if (R.chunk_draws < 8) R.chunk_draws = 8;
    if (want < 0) want = F.threads > 1 ? 1 : 0; /* measured: one worker gains as much as two or three (§32) */
    if (want > F.threads - 1) want = F.threads - 1;
    if (want > 0) {
        R.jobs = jobs_create("rfpc_record", want, THREAD_CORE_ANY, 256 * 1024);
        if (R.jobs && jobs_workers(R.jobs) == 0) {
            jobs_free(R.jobs);
            R.jobs = 0;
        }
    }
    R.workers = R.jobs ? jobs_workers(R.jobs) : 0;
    R.want = -1;
    pc_log("vulkan: passes recorded by %d thread(s) beside the main one (RecordThreads %d), pieces of %d draws", R.workers,
           pc_setting_int("RecordThreads", -1), R.chunk_draws);
}

static void begin_rendering(VkCommandBuffer cb, int target, int clear, VkRenderingFlags flags);
static void rc_pass_end(void);
static int pre_wanted(void);
static void pre_pass(void);

int vk_frame_slot(void) {
    return F.slot;
}

unsigned vk_frame_now(void) {
    return F.frame;
}

/* ---- barriers ---- */

void vk_barrier(VkCommandBuffer cb, VkImage image, VkImageAspectFlags aspect, uint32_t levels, uint32_t layers, VkImageLayout from,
                VkImageLayout to, VkPipelineStageFlags2 src_stage, VkAccessFlags2 src_access, VkPipelineStageFlags2 dst_stage,
                VkAccessFlags2 dst_access) {
    VkImageMemoryBarrier2 b;
    VkDependencyInfo di;
    memset(&b, 0, sizeof(b));
    b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
    b.srcStageMask = src_stage;
    b.srcAccessMask = src_access;
    b.dstStageMask = dst_stage;
    b.dstAccessMask = dst_access;
    b.oldLayout = from;
    b.newLayout = to;
    b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = image;
    b.subresourceRange.aspectMask = aspect;
    b.subresourceRange.levelCount = levels;
    b.subresourceRange.layerCount = layers;
    memset(&di, 0, sizeof(di));
    di.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
    di.imageMemoryBarrierCount = 1;
    di.pImageMemoryBarriers = &b;
    vkCmdPipelineBarrier2(cb, &di);
}

static VkImageAspectFlags depth_aspect(void) {
    return vk_depth_has_stencil() ? VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT : VK_IMAGE_ASPECT_DEPTH_BIT;
}

static int depth_has_stencil(void) {
    return vk_depth_has_stencil();
}

/* ---- command buffers ---- */

static VkCommandBuffer cb_new(void) {
    ThreadCtx *t = &F.ctx[F.slot][0];
    VkCommandBufferBeginInfo bi;
    VkCommandBuffer cb;
    if (t->used >= t->n) {
        VkCommandBufferAllocateInfo ai;
        if (t->n >= 64) return 0;
        memset(&ai, 0, sizeof(ai));
        ai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        ai.commandPool = t->pool;
        ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        ai.commandBufferCount = 1;
        if (vkAllocateCommandBuffers(VC.device, &ai, &t->cbs[t->n]) != VK_SUCCESS) return 0;
        t->n++;
    }
    cb = t->cbs[t->used++];
    memset(&bi, 0, sizeof(bi));
    bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(cb, &bi);
    return cb;
}

static void read_timestamps(int slot);

/* ---- the wet look's probe (game/gfx.h gfx_wet_stats; vk_prog.c sun_wet, wst_put) ----
   Every WETP_US while the main view reads the wet look, the frame's views' block points to three words for every
   2^k-th pixel of every 2^k-th row (k from 4, WETP_POINTS of them at most) in that frame's arena: the nearest depth its
   fragments brought (all ones first: an atomic minimum), what the fragment that lowered it found (0 first: nothing
   with the wet look drew there) and how its marches ended (0 first: none traced; the last picture's in bits 0-3, the
   wet ground's own view's in bits 4-7). They are read when the frame's slot comes back (frame_open, its fence reached:
   nothing waits), in one copy out of the GPU's memory, and summed until gfx_wet_stats takes them. */
#define WETP_US 2000000u
#define WETP_POINTS 4096
static struct {
    uint64_t at;                              /* when the last probe was laid (us) */
    const volatile uint32_t *map[VK_FRAMES];  /* the words of the probe of the frame recorded in the slot, 0 none */
    int points[VK_FRAMES];
    VkDeviceAddress addr;                     /* this frame's (its views share them), 0 none */
    uint32_t shift, cols;
    unsigned frame;
    GfxWetStats acc;
    uint32_t *copy;                           /* the words read out */
} WETP;

static void wetp_read(int slot) {
    const volatile uint32_t *px = WETP.map[slot];
    GfxWetStats *a = &WETP.acc;
    int i, n = WETP.points[slot];
    WETP.map[slot] = 0;
    if (!px || n <= 0 || n > WETP_POINTS) return;
    if (!WETP.copy) WETP.copy = malloc(WETP_POINTS * 3 * sizeof(uint32_t));
    if (!WETP.copy) return;
    memcpy(WETP.copy, (const void *)px, (size_t)n * 3 * sizeof(uint32_t));
    a->frames++;
    for (i = 0; i < n; i++) {
        uint32_t w = WETP.copy[3 * i + 1], k = w & 15u, x = WETP.copy[3 * i + 2], xm = x & 15u, xv = (x >> 4) & 15u;
        a->samples++;
        if (!(w & 0x80000000u)) {
            a->unread++;
        } else if (k == 6) {
            a->vertical++;
        } else if (k == 7) {
            a->dry++;
        } else if (k <= 5 || k == 8) {
            /* k 8: the wet ground's own view's hit (found[6]) */
            a->pixels++;
            a->found[k == 8 ? 6 : k]++;
            a->march[xm <= 4u ? xm : 0u]++;
            a->mirror[xv <= 6u ? xv : 0u]++;
            if (w & 16u) a->puddle++;
            if (w & 32u) a->road++;
            a->lum_surface += (double)((w >> 6) & 511u) / 128.0;
            a->lum_mirror += (double)((w >> 15) & 511u) / 128.0;
            a->lum_reflected += (double)((w >> 24) & 127u) / 1024.0;
            if (k >= 2 && k <= 5) {
                a->fallback++;
                a->lum_fallback += (double)((w >> 15) & 511u) / 128.0;
            }
        }
    }
}

static void vkg_wet_stats(GfxWetStats *out) {
    *out = WETP.acc;
    memset(&WETP.acc, 0, sizeof(WETP.acc));
}

static int vkg_prog_reads_wet(const GfxProgDesc *k) {
    return vk_prog_reads_wet(k);
}

static int vkg_prog_reads_rain(const GfxProgDesc *k) {
    return vk_prog_reads_rain(k);
}

/* The frame's recording, opened at its first command. */
static void frame_open(void) {
    int s;
    /* the device lost: nothing is recorded until it is made again (the frame's end) */
    if (F.open || !F.ready || !vk_live()) return;
    s = F.slot;
    if (F.submitted[s]) {
        /* the processor waits for the card here when the card sets the pace (the "perf" lines' wait) */
        uint64_t t0 = thread_now_us();
        vk_core_lost(vkWaitForFences(VC.device, 1, &F.fence[s], VK_TRUE, UINT64_MAX), "a frame's fence", F.frame);
        F.gpu.wait_us += thread_now_us() - t0;
        read_timestamps(s);
        wetp_read(s);
        F.submitted[s] = 0;
    }
    /* a probe of a frame never submitted goes with the arena */
    WETP.map[s] = 0;
    checkpoints_slot(1, s);
    vk_mem_release(F.frame, 0);
    vk_arena_reset(s);
    vk_staging_reset(s);
    vk_hlsl_frame(s);
    {
        int k;
        for (k = 0; k < F.threads; k++) {
            vkResetCommandPool(VC.device, F.ctx[s][k].pool, 0);
            F.ctx[s][k].used = 0;
            F.ctx[s][k].usedsec = 0;
        }
        memset(R.lane_given, 0, sizeof(R.lane_given));
        R.seq = 0;
        memcpy(R.prev_draws, R.this_draws, sizeof(R.prev_draws));
        memset(R.this_draws, 0, sizeof(R.this_draws));
        R.ord = 0;
        if (R.want >= 0) {
            /* the test command "recthreads N", between two frames: 0 every command straight to the frame's buffer */
            int max = R.jobs ? jobs_workers(R.jobs) : 0;
            unsigned nf = R.acc_frames;
            if (nf)
                pc_log("vulkan: with %d recording thread(s): %u frames, recording %.3f ms a frame (main thread), its wait at the passes' "
                       "ends %.3f ms, %.1f secondaries a frame",
                       R.workers, nf, (double)R.acc_us / 1000.0 / nf, (double)R.acc_wait / 1000.0 / nf, (double)R.acc_chunks / nf);
            R.acc_us = R.acc_wait = 0;
            R.acc_frames = R.acc_chunks = 0;
            R.workers = R.want < max ? R.want : max;
            pc_log("vulkan: passes recorded by %d thread(s) beside the main one from frame %u (test command)", R.workers, F.frame);
            R.want = -1;
        }
    }
    F.open = 1;
    F.t_open = thread_now_us();
    F.upload = cb_new();
    vkCmdResetQueryPool(F.upload, F.qp, (uint32_t)s * TS_SLOT, TS_SLOT);
    vkCmdWriteTimestamp2(F.upload, VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT, F.qp, (uint32_t)s * TS_SLOT);
    F.ts[s] = 1;
    F.ts_n[s] = 0;
    F.ts_probe[s] = 0;
    F.ts_zone0[s] = (uint8_t)F.zone;
    F.ts_zoned[s] = F.zone_every || !F.ts_zone_at || F.t_open - F.ts_zone_at >= TS_ZONE_US;
    if (F.ts_zoned[s]) F.ts_zone_at = F.t_open;
    S.bdirty = 1;
}

void vk_frame_open(void) {
    frame_open();
}

VkCommandBuffer vk_cmd_upload(void) {
    frame_open();
    if (!F.open || !vk_live()) return 0;
    if (!F.upload) F.upload = cb_new();
    return F.upload;
}

static VkCommandBuffer cmd_draw(void) {
    frame_open();
    if (!F.open || !vk_live()) return 0;
    if (!F.draw) {
        F.draw = cb_new();
        cmd_forget();
    }
    return F.draw;
}

static void rendering_end(void);

/* Submits what was recorded (uploads first), with the fence given (0: a fence of its own, waited for). */
static void submit(int final, uint32_t image) {
    VkSubmitInfo si;
    VkCommandBuffer cbs[2];
    uint32_t n = 0;
    VkPipelineStageFlags wait = VK_PIPELINE_STAGE_TRANSFER_BIT;
    uint64_t t0 = thread_now_us();
    if (!vk_live()) {
        /* lost since the recording opened: nothing is submitted (the command buffers go with their pools) */
        rc_abandon();
        F.rendering = 0;
        F.upload = F.draw = 0;
        return;
    }
    rendering_end();
    if (F.upload) {
        vkEndCommandBuffer(F.upload);
        cbs[n++] = F.upload;
    }
    if (F.draw) {
        vkEndCommandBuffer(F.draw);
        cbs[n++] = F.draw;
    }
    memset(&si, 0, sizeof(si));
    si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    si.commandBufferCount = n;
    si.pCommandBuffers = cbs;
    if (final) {
        if (image != UINT32_MAX) {
            si.waitSemaphoreCount = 1;
            si.pWaitSemaphores = &F.acquired[F.slot];
            si.pWaitDstStageMask = &wait;
            si.signalSemaphoreCount = 1;
            si.pSignalSemaphores = &VC.rendered[image];
        }
        checkpoints_slot(0, F.slot);
        vkResetFences(VC.device, 1, &F.fence[F.slot]);
        vk_core_lost(vkQueueSubmit(VC.queue, 1, &si, F.fence[F.slot]), "the frame's submission", F.frame);
        F.submitted[F.slot] = 1;
    } else {
        uint64_t tw;
        vk_core_lost(vkQueueSubmit(VC.queue, 1, &si, F.flush_fence), "a flush's submission", F.frame);
        tw = thread_now_us();
        vk_core_lost(vkWaitForFences(VC.device, 1, &F.flush_fence, VK_TRUE, UINT64_MAX), "a flush's fence", F.frame);
        F.gpu.wait_us += thread_now_us() - tw;
        vkResetFences(VC.device, 1, &F.flush_fence);
        vk_staging_reset(F.slot);
        vk_stats.flushes++;
    }
    F.upload = F.draw = 0;
    vk_stats.submit_us += thread_now_us() - t0;
}

/* Runs what the frame recorded so far and waits for it (the frame stays open). Never inside a sun cascade's pass: that
   pass is begun on the frame's command buffer itself (vkg_sun_cascade_begin, not rendering_begin) and its draws go on
   recording into it, so a flush there would end the command buffer inside the pass and leave the pass's next draws
   without one (25 November: the F1 2000 series' cars loaded at their first draw into the cascades filled the staging
   past its bound; the next draw's vkCmdBindVertexBuffers2 on no command buffer ended the process in the driver). The
   staging then grows until the pass ends; the next staging after it flushes. */
static void flush_now(void) {
    if (!F.open || !vk_live() || SUN.pass) return;
    submit(0, UINT32_MAX);
}

VkDeviceSize vk_staging_used(int slot); /* vk_mem.c */

void vk_staging_check(VkDeviceSize more) {
    if (F.open && !SUN.pass && vk_staging_used(F.slot) + more > (256ull << 20) && vk_staging_used(F.slot) > 0) flush_now();
}

/* The slot's timestamps, its fence reached (frame_open waits for it before it records the slot again): nothing waits
   here. The time between two marks is the zone's the first one opened (from the start: the slot's first zone; to the
   end: its last). */
static void read_timestamps(int slot) {
    uint64_t t[TS_SLOT];
    int n = F.ts_n[slot] < TS_MARKS ? F.ts_n[slot] : TS_MARKS, zone = F.ts_zone0[slot], i;
    if (!F.ts[slot]) return;
    F.ts[slot] = 0;
    if (vkGetQueryPoolResults(VC.device, F.qp, (uint32_t)slot * TS_SLOT, (uint32_t)(2 + n), sizeof(uint64_t) * (size_t)(2 + n), t, sizeof(uint64_t),
                              VK_QUERY_RESULT_64_BIT) == VK_SUCCESS &&
        t[1] > t[0]) {
        uint64_t ns = (uint64_t)((double)(t[1] - t[0]) * F.ts_period), prev = t[0];
        vk_stats.gpu_ns += ns;
        if (ns > vk_stats.gpu_ns_max) vk_stats.gpu_ns_max = ns;
        vk_stats.frames_timed++;
        F.gpu.frames++;
        F.gpu.ns += ns;
        if (ns > F.gpu.ns_max) F.gpu.ns_max = ns;
        if (!F.ts_zoned[slot]) return;
        F.gpu.zone_frames++;
        for (i = 0; i < n; i++) {
            uint64_t m = t[2 + i];
            if (m < prev) m = prev;
            if (m > t[1]) m = t[1];
            F.gpu.zone_ns[zone] += (uint64_t)((double)(m - prev) * F.ts_period);
            if (zone == GFX_ZONE_SUN_READ && F.ts_probe[slot]) F.gpu.read_ns += (uint64_t)((double)(m - prev) * F.ts_period);
            prev = m;
            zone = F.ts_zone[slot][i];
        }
        if (F.ts_probe[slot]) F.gpu.reads++;
        F.gpu.zone_ns[zone] += (uint64_t)((double)(t[1] - prev) * F.ts_period);
    }
}

/* gfx_gpu_zone: on a frame of the zones' sample, a mark where the zone changes, on the frame's command buffer between
   passes and in a cascade's pass, in the pass's list when its commands are recorded by several threads (rc_cmd: the
   mark keeps its place among them). Before the frame's first command, the frame starts in the zone (frame_open). */
static int vkg_gpu_zone(int zone) {
    int was = F.zone, s = F.slot;
    uint32_t q;
    if (zone < 0 || zone >= GFX_ZONES || zone == was) return was;
    F.zone = zone;
    if (!F.open || !vk_live() || !F.ts[s] || !F.ts_zoned[s]) return was;
    if (F.ts_n[s] >= TS_MARKS) {
        /* no mark left: the last zone keeps the rest of the frame (said once) */
        if (F.ts_n[s] == TS_MARKS) {
            if (!F.ts_full++)
                pc_log("vulkan: frame %u changed zone more than %d times: its last zone keeps the rest of it (the perf lines)", F.frame,
                       TS_MARKS);
            F.ts_n[s]++;
        }
        return was;
    }
    q = (uint32_t)s * TS_SLOT + 2u + (uint32_t)F.ts_n[s];
    if (F.rendering && !SUN.pass) {
        rc_cmd(RC_TS, &q, sizeof(q));
    } else {
        VkCommandBuffer cb = cmd_draw();
        if (!cb) return was;
        vkCmdWriteTimestamp2(cb, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, F.qp, q);
    }
    F.ts_zone[s][F.ts_n[s]++] = (uint8_t)zone;
    return was;
}

static void vkg_gpu_take(GfxGpuTimes *t) {
    *t = F.gpu;
    memset(&F.gpu, 0, sizeof(F.gpu));
}

/* ---- the screen and its mapping ---- */

static int image_make(int w, int h, VkFormat fmt, VkImageUsageFlags usage, VkImageAspectFlags aspect, int samples, VkImage *image,
                      VkImageView *view, VkAlloc *mem, const char *name) {
    VkImageCreateInfo ci;
    VkImageViewCreateInfo vi;
    VkMemoryRequirements req;
    memset(&ci, 0, sizeof(ci));
    ci.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    ci.imageType = VK_IMAGE_TYPE_2D;
    ci.format = fmt;
    ci.extent.width = (uint32_t)w;
    ci.extent.height = (uint32_t)h;
    ci.extent.depth = 1;
    ci.mipLevels = 1;
    ci.arrayLayers = 1;
    ci.samples = samples > 1 ? (VkSampleCountFlagBits)samples : VK_SAMPLE_COUNT_1_BIT;
    ci.tiling = VK_IMAGE_TILING_OPTIMAL;
    ci.usage = usage;
    ci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    if (vkCreateImage(VC.device, &ci, 0, image) != VK_SUCCESS) return 0;
    /* (named before its memory is bound: the driver's report of the binding carries the name, diagnostic option
       Checkpoints) */
    vk_core_name(VK_OBJECT_TYPE_IMAGE, (uint64_t)(uintptr_t)*image, "%s %dx%d", name, w, h);
    vkGetImageMemoryRequirements(VC.device, *image, &req);
    if (!vk_mem_image(&req, mem)) {
        vkDestroyImage(VC.device, *image, 0);
        *image = 0;
        return 0;
    }
    vkBindImageMemory(VC.device, *image, mem->memory, mem->offset);
    if (!view) return 1; /* only copied to and from (the screen's resolved picture): no view */
    memset(&vi, 0, sizeof(vi));
    vi.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    vi.image = *image;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.format = fmt;
    vi.subresourceRange.aspectMask = aspect;
    vi.subresourceRange.levelCount = 1;
    vi.subresourceRange.layerCount = 1;
    if (vkCreateImageView(VC.device, &vi, 0, view) != VK_SUCCESS) {
        vkDestroyImage(VC.device, *image, 0);
        vk_mem_free_now(mem);
        *image = 0;
        return 0;
    }
    return 1;
}

/* A target's images let go of now (its size and kind kept). */
static void target_images_free(Target *t) {
    if (VC.device) {
        if (t->cview) vkDestroyImageView(VC.device, t->cview, 0);
        if (t->color) vkDestroyImage(VC.device, t->color, 0);
        if (t->dview) vkDestroyImageView(VC.device, t->dview, 0);
        if (t->depth) vkDestroyImage(VC.device, t->depth, 0);
        if (t->rview) vkDestroyImageView(VC.device, t->rview, 0);
        if (t->resolve) vkDestroyImage(VC.device, t->resolve, 0);
        if (t->alt.cview) vkDestroyImageView(VC.device, t->alt.cview, 0);
        if (t->alt.color) vkDestroyImage(VC.device, t->alt.color, 0);
        if (t->alt.rview) vkDestroyImageView(VC.device, t->alt.rview, 0);
        if (t->alt.resolve) vkDestroyImage(VC.device, t->alt.resolve, 0);
    }
    if (t->ptex) vk_tex_unregister(t->ptex);
    if (t->alt.ptex) vk_tex_unregister(t->alt.ptex);
    vk_mem_free_now(&t->cmem);
    vk_mem_free_now(&t->dmem);
    vk_mem_free_now(&t->rmem);
    vk_mem_free_now(&t->alt.cmem);
    vk_mem_free_now(&t->alt.rmem);
    t->color = t->depth = t->resolve = 0;
    t->cview = t->dview = t->rview = 0;
    t->clayout = t->rlayout = VK_IMAGE_LAYOUT_UNDEFINED;
    t->ptex = 0;
    t->depth_ready = 0;
    if (t == &g_t[0]) t->fmt = VK_COLOR_LDR; /* (the interface's picture is made in place again) */
    memset(&t->alt, 0, sizeof(t->alt));
}

/* The screen's two pictures exchanged (~Tone Mapping): the one parked comes in place, the other is parked. */
static void pic_swap(Target *t) {
    struct TargetPic in;
    in.color = t->color;
    in.resolve = t->resolve;
    in.cview = t->cview;
    in.rview = t->rview;
    in.cmem = t->cmem;
    in.rmem = t->rmem;
    in.clayout = t->clayout;
    in.rlayout = t->rlayout;
    in.fmt = t->fmt;
    in.ptex = t->ptex;
    t->color = t->alt.color;
    t->resolve = t->alt.resolve;
    t->cview = t->alt.cview;
    t->rview = t->alt.rview;
    t->cmem = t->alt.cmem;
    t->rmem = t->alt.rmem;
    t->clayout = t->alt.clayout;
    t->rlayout = t->alt.rlayout;
    t->fmt = t->alt.fmt;
    t->ptex = t->alt.ptex;
    t->alt = in;
}

static void target_destroy_now(Target *t) {
    target_images_free(t);
    memset(t, 0, sizeof(*t));
}

/* Clears a new target's images (colour 0, depth 1) with the uploads, and leaves them in their first layouts. */
static void target_init_images(Target *t, int color_to_attachment) {
    VkCommandBuffer cb = vk_cmd_upload();
    VkClearColorValue cc;
    VkClearDepthStencilValue dc;
    VkImageSubresourceRange r;
    if (!cb) return; /* the device lost meanwhile: made again (and cleared) with it */
    memset(&cc, 0, sizeof(cc));
    memset(&r, 0, sizeof(r));
    r.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    r.levelCount = 1;
    r.layerCount = 1;
    vk_barrier(cb, t->color, VK_IMAGE_ASPECT_COLOR_BIT, 1, 1, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_NONE, 0,
               VK_PIPELINE_STAGE_2_CLEAR_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
    vkCmdClearColorImage(cb, t->color, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &cc, 1, &r);
    t->clayout = color_to_attachment ? VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    vk_barrier(cb, t->color, VK_IMAGE_ASPECT_COLOR_BIT, 1, 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, t->clayout, VK_PIPELINE_STAGE_2_CLEAR_BIT,
               VK_ACCESS_2_TRANSFER_WRITE_BIT,
               color_to_attachment ? VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT : VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT,
               color_to_attachment ? VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT : VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    if (t->depth) {
        dc.depth = 1.0f;
        dc.stencil = 0;
        r.aspectMask = depth_aspect();
        vk_barrier(cb, t->depth, depth_aspect(), 1, 1, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_NONE, 0,
                   VK_PIPELINE_STAGE_2_CLEAR_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
        vkCmdClearDepthStencilImage(cb, t->depth, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &dc, 1, &r);
        vk_barrier(cb, t->depth, depth_aspect(), 1, 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                   VK_PIPELINE_STAGE_2_CLEAR_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                   VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                   VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);
    }
}

/* The world's HDR picture of the screen (~Tone Mapping, vk_tone.c), parked beside the interface's: at the screen's
   samples (FSAA: the world's edges resolved in floating point, then brought by the curve), its one-sample picture (the
   multisampled one's resolve) in the table for the curve's pass. Cleared at its first pass of each frame. 0 without
   the GPU memory (the world then drawn on the screen as before). */
static int hdr_pic_make(Target *t) {
    VkFormat f = vk_color_format(VK_COLOR_HDR);
    int ms = t->samples > 1;
    struct TargetPic *a = &t->alt;
    memset(a, 0, sizeof(*a));
    if (!image_make(t->w, t->h, f, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT |
                                       (ms ? 0 : VK_IMAGE_USAGE_SAMPLED_BIT),
                    VK_IMAGE_ASPECT_COLOR_BIT, t->samples, &a->color, &a->cview, &a->cmem, "the world's HDR picture") ||
        (ms && !image_make(t->w, t->h, f, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                           VK_IMAGE_ASPECT_COLOR_BIT, 1, &a->resolve, &a->rview, &a->rmem, "the world's HDR picture resolved"))) {
        if (VC.device) {
            if (a->cview) vkDestroyImageView(VC.device, a->cview, 0);
            if (a->color) vkDestroyImage(VC.device, a->color, 0);
        }
        vk_mem_free_now(&a->cmem);
        memset(a, 0, sizeof(*a));
        return 0;
    }
    a->fmt = VK_COLOR_HDR;
    a->clayout = a->rlayout = VK_IMAGE_LAYOUT_UNDEFINED;
    a->ptex = vk_tex_register(ms ? a->resolve : a->color, ms ? a->rview : a->cview, t->w, t->h, 0, 1);
    vk_tex_note(a->ptex, "(the world's HDR picture)");
    return a->ptex != 0;
}

/* The screen at the surface's size (w x h pixels), multisampled as FSAA asks (VC.samples): its colour and depth, and
   then its single-sample picture the frame's end resolves into; with ~Tone Mapping its HDR picture too (hdr_pic_make).
   0 without the GPU memory. */
static int screen_make(int w, int h) {
    Target *t = &g_t[0];
    int ms = VC.samples > 1;
    if (w <= 0 || h <= 0) return 0;
    if (t->used) target_destroy_now(t);
    t->used = 1;
    t->w = w;
    t->h = h;
    t->samples = ms ? VC.samples : 1;
    t->fmt = VK_COLOR_LDR;
    if (!image_make(w, h, VK_FORMAT_R8G8B8A8_UNORM,
                    VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_ASPECT_COLOR_BIT,
                    t->samples, &t->color, &t->cview, &t->cmem, "screen colour") ||
        !image_make(w, h, VC.depth_format, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, depth_aspect(), t->samples,
                    &t->depth, &t->dview, &t->dmem, "screen depth") ||
        (ms && !image_make(w, h, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_ASPECT_COLOR_BIT, 1,
                           &t->resolve, 0, &t->rmem, "screen resolved"))) {
        pc_log("vulkan: no memory for the screen's images (%dx%d, %d samples)", w, h, t->samples);
        target_destroy_now(t);
        return 0;
    }
    target_init_images(t, 1);
    if (vk_tone_on() && !hdr_pic_make(t))
        pc_log("vulkan: no memory for the world's HDR picture (%dx%d): the world is drawn on the screen as without ~Tone Mapping", w, h);
    pc_log("vulkan: screen %dx%d pixels%s (the surface's: the interface's zone and the 3D views are laid out on it)%s", w, h,
           ms ? (VC.samples == 2 ? ", 2 samples" : VC.samples == 4 ? ", 4 samples" : VC.samples == 8 ? ", 8 samples" : ", 16 samples") : "",
           t->alt.color ? (vk_color_format(VK_COLOR_HDR) == VK_FORMAT_B10G11R11_UFLOAT_PACK32 ? "; the world's picture R11G11B10F"
                                                                                               : "; the world's picture RGBA16F")
                        : "");
    return 1;
}

/* Between two frames: the screen follows the surface (plat_surface_size: the window's client area in pixels, 0 x 0
   minimised, which keeps the screen as it is); the swapchain is made again with it. */
static void screen_follow_surface(void) {
    int w = 0, h = 0;
    unsigned n;
    if (!vk_live()) return; /* the device made again takes the surface's size then */
    n = plat_surface_size(&w, &h);
    if (n == F.surface_n) return;
    F.surface_n = n;
    if (w <= 0 || h <= 0 || (w == g_t[0].w && h == g_t[0].h)) return;
    vkDeviceWaitIdle(VC.device);
    /* the swapchain too, unless the presentation already made it again at this size (out of date) */
    if (screen_make(w, h) && (VC.extent.width != (uint32_t)w || VC.extent.height != (uint32_t)h)) VC.stale = 1;
}

/* A rectangle of the bound target in OpenGL's terms (from its bottom row for the screen) as Vulkan's (from its top). */
static void map_rect(int x, int y, int w, int h, float out[4]) {
    if (F.cur == 0) {
        out[0] = (float)x;
        out[1] = (float)(g_t[0].h - (y + h));
        out[2] = (float)w;
        out[3] = (float)h;
    } else {
        out[0] = (float)x;
        out[1] = (float)y;
        out[2] = (float)w;
        out[3] = (float)h;
    }
}

static VkRect2D rect_clip(const float r[4]) {
    VkRect2D o;
    int tw = g_t[F.cur].w, th = g_t[F.cur].h;
    int x0 = (int)floorf(r[0] + 0.5f), y0 = (int)floorf(r[1] + 0.5f), x1 = (int)floorf(r[0] + r[2] + 0.5f), y1 = (int)floorf(r[1] + r[3] + 0.5f);
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > tw) x1 = tw;
    if (y1 > th) y1 = th;
    if (x1 < x0) x1 = x0;
    if (y1 < y0) y1 = y0;
    o.offset.x = x0;
    o.offset.y = y0;
    o.extent.width = (uint32_t)(x1 - x0);
    o.extent.height = (uint32_t)(y1 - y0);
    return o;
}

/* ---- passes ---- */

static void rendering_end(void) {
    Target *t;
    if (!F.rendering) return;
    if (!vk_live()) {
        /* lost since the pass began: its command buffer goes with its pool */
        rc_abandon();
        F.rendering = 0;
        return;
    }
    if (R.defer) rc_pass_end();
    vkCmdEndRendering(F.draw);
    R.defer = 0;
    if (R.ord < 64) R.this_draws[R.ord] = R.ndraws - R.ord_draws0;
    R.ord++;
    F.rendering = 0;
    t = &g_t[F.cur];
    if (F.cur != 0 && t->used) {
        /* the target is sampled from now on (the rear view in the cockpit, a face on its gauge) */
        vk_barrier(F.draw, t->color, VK_IMAGE_ASPECT_COLOR_BIT, 1, 1, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                   VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                   VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
        t->clayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    }
}

static void world_pass(void);

static void rendering_begin(void) {
    VkCommandBuffer cb;
    Target *t;
    int clear;
    if (F.rendering) return;
    /* the world's picture brought to the screen before the interface draws over it (~Tone Mapping) */
    if (F.cur == 0 && W.pending && !W.on) world_pass();
    cb = cmd_draw();
    if (!cb) return; /* the device lost: nothing drawn */
    t = &g_t[F.cur];
    if (!t->used || !t->color) {
        F.cur = 0;
        t = &g_t[0];
        if (!t->used || !t->color) return;
    }
    if (t->clayout != VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL) {
        VkPipelineStageFlags2 src = t->clayout == VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL ? VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT
                                                                                      : VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT;
        vk_barrier(cb, t->color, VK_IMAGE_ASPECT_COLOR_BIT, 1, 1, t->clayout, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, src, 0,
                   VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT);
        t->clayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    } else {
        /* a new pass on the same attachment: its writes before are seen */
        vk_barrier(cb, t->color, VK_IMAGE_ASPECT_COLOR_BIT, 1, 1, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                   VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                   VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT);
    }
    if (t->depth) {
        vk_barrier(cb, t->depth, depth_aspect(), 1, 1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                   VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                   VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                   VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                   VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);
    }
    R.ord_draws0 = R.ndraws;
    /* the screen's first pass of the frame clears its colour and depth (the frame's start: the interface's picture);
       the world's HDR picture is cleared at its own first pass (W.clear) */
    clear = 0;
    if (F.cur == 0) {
        if (F.clear_next) clear = 3;
        if (W.on && W.clear) clear |= 1;
        F.clear_next = 0;
        if (W.on) W.clear = 0;
    }
    if ((R.workers > 0 && R.ord < 64 && R.prev_draws[R.ord] >= 2u * (unsigned)R.chunk_draws) || pre_wanted()) {
        /* the pass's commands to the list (rc_put), its beginning recorded at its end with its pieces */
        R.defer = 1;
        R.target = F.cur;
        R.clear = clear;
        rc_state_reset(&R.cur);
        R.used = 0;
        R.given = 0;
        rc_chunk_new();
        cmd_forget();
        F.rendering = 1;
        return;
    }
    begin_rendering(cb, F.cur, clear, 0);
    F.rendering = 1;
    C.vp_set = C.sc_set = 0;
}

/* The pass's vkCmdBeginRendering on its target, cleared at its start (clear: 1 its colour, 2 its depth) or loaded;
   flags: its contents in secondaries. */
static void begin_rendering(VkCommandBuffer cb, int target, int clear, VkRenderingFlags flags) {
    VkRenderingInfo ri;
    VkRenderingAttachmentInfo ca, da;
    Target *t = &g_t[target];
    memset(&ca, 0, sizeof(ca));
    ca.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    ca.imageView = t->cview;
    ca.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    ca.loadOp = (clear & 1) ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
    ca.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    ca.clearValue.color.float32[3] = 1.0f;
    memset(&da, 0, sizeof(da));
    da.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    da.imageView = t->dview;
    da.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    da.loadOp = (clear & 2) ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD;
    da.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    da.clearValue.depthStencil.depth = 1.0f;
    memset(&ri, 0, sizeof(ri));
    ri.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
    ri.renderArea.extent.width = (uint32_t)t->w;
    ri.renderArea.extent.height = (uint32_t)t->h;
    ri.layerCount = 1;
    ri.colorAttachmentCount = 1;
    ri.pColorAttachments = &ca;
    ri.pDepthAttachment = t->depth ? &da : 0;
    ri.pStencilAttachment = t->depth && depth_has_stencil() ? &da : 0;
    ri.flags = flags;
    vkCmdBeginRendering(cb, &ri);
}

/* The end of a pass kept in the list: begun on the primary, then its one piece played there, or its last piece
   recorded here while the workers end theirs, all waited for and executed in their order. */
static void rc_pass_end(void) {
    RcChunk *last = R.chunk[R.used - 1];
    int i, k = 0;
    uint64_t t0;
    /* the main view's depth prepass first (PRE), when it has one */
    pre_pass();
    if (!R.given) {
        begin_rendering(F.draw, R.target, R.clear, 0);
        rc_play(F.draw, last->buf, last->n);
        R.used = 0;
        return;
    }
    if (last->n) rc_record(last, 0, 0);
    t0 = thread_now_us();
    jobs_drain(R.jobs);
    R.busy = 0;
    vk_stats.rec_wait_us += thread_now_us() - t0;
    R.acc_wait += thread_now_us() - t0;
    if (R.capcbs < R.used) {
        R.capcbs = R.used * 2;
        R.cbs = xrealloc(R.cbs, (size_t)R.capcbs * sizeof(VkCommandBuffer));
    }
    for (i = 0; i < R.used; i++) {
        RcChunk *c = R.chunk[i];
        if (!c->n) continue;
        if (!c->cb) {
            /* no secondary could be had by its worker: recorded here (its commands are never left out) */
            rc_record(c, 0, 0);
            if (!c->cb) {
                pc_log("vulkan: a piece of a pass could not be recorded (no command buffer): %d draws left out", c->draws);
                continue;
            }
        }
        R.cbs[k++] = c->cb;
    }
    begin_rendering(F.draw, R.target, R.clear, VK_RENDERING_CONTENTS_SECONDARY_COMMAND_BUFFERS_BIT);
    if (k) vkCmdExecuteCommands(F.draw, (uint32_t)k, R.cbs);
    /* the primary's state is undefined after secondaries: the next commands straight to it set everything again */
    cmd_forget();
    vk_stats.rec_passes++;
    vk_stats.rec_chunks += (unsigned)k;
    R.acc_chunks += (unsigned)k;
    R.used = 0;
    R.given = 0;
}

/* ---- the machine and the frame ---- */

static void on_exit_shutdown(void);

/* The frames' objects: a command pool per thread and frame, the semaphores, the fences, the timestamps' pool. */
static int frame_objects_make(void) {
    int s, k;
    VkSemaphoreCreateInfo si;
    VkFenceCreateInfo fi;
    VkQueryPoolCreateInfo qi;
    for (s = 0; s < VK_FRAMES; s++) {
        for (k = 0; k < F.threads; k++) {
            /* One pool per thread and frame (step E records on several cores; the main thread only, today). */
            VkCommandPoolCreateInfo pci;
            memset(&pci, 0, sizeof(pci));
            pci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
            pci.flags = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;
            pci.queueFamilyIndex = VC.family;
            if (vkCreateCommandPool(VC.device, &pci, 0, &F.ctx[s][k].pool) != VK_SUCCESS) return 0;
            F.ctx[s][k].n = F.ctx[s][k].used = 0;
        }
    }
    memset(&si, 0, sizeof(si));
    si.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    memset(&fi, 0, sizeof(fi));
    fi.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    for (s = 0; s < VK_FRAMES; s++) {
        if (vkCreateSemaphore(VC.device, &si, 0, &F.acquired[s]) != VK_SUCCESS || vkCreateFence(VC.device, &fi, 0, &F.fence[s]) != VK_SUCCESS) return 0;
    }
    if (vkCreateFence(VC.device, &fi, 0, &F.flush_fence) != VK_SUCCESS) return 0;
    memset(&qi, 0, sizeof(qi));
    qi.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO;
    qi.queryType = VK_QUERY_TYPE_TIMESTAMP;
    qi.queryCount = TS_SLOT * VK_FRAMES;
    if (vkCreateQueryPool(VC.device, &qi, 0, &F.qp) != VK_SUCCESS) return 0;
    F.ts_period = (double)VC.props.limits.timestampPeriod;
    return 1;
}

static void frame_objects_free(void) {
    int s, k;
    rc_abandon();
    for (s = 0; s < VK_FRAMES; s++) {
        for (k = 0; k < F.threads; k++) {
            if (F.ctx[s][k].pool && VC.device) vkDestroyCommandPool(VC.device, F.ctx[s][k].pool, 0);
            memset(&F.ctx[s][k], 0, sizeof(F.ctx[s][k]));
        }
        if (F.acquired[s] && VC.device) vkDestroySemaphore(VC.device, F.acquired[s], 0);
        if (F.fence[s] && VC.device) vkDestroyFence(VC.device, F.fence[s], 0);
        F.acquired[s] = 0;
        F.fence[s] = 0;
        F.submitted[s] = 0;
        F.ts[s] = 0;
    }
    if (F.flush_fence && VC.device) vkDestroyFence(VC.device, F.flush_fence, 0);
    if (F.qp && VC.device) vkDestroyQueryPool(VC.device, F.qp, 0);
    F.flush_fence = 0;
    F.qp = 0;
    F.open = 0;
    F.upload = F.draw = 0;
    F.rendering = 0;
    F.cur = 0;
    F.presented = 0;
}

static int vkg_init(void) {
    SDL_Window *w;
    const DisplayKeys *keys = display_keys();
    int sw = 0, sh = 0;
    /* Validation=1: the Khronos layer with its synchronisation checks; 2: with its GPU-assisted checks (the bindless
       table's reads and the buffer addresses checked by the shaders themselves; slow, for a search). */
#ifdef RFPC_DEBUG
    int validation = pc_setting_int("Validation", 1);
#else
    int validation = pc_setting_int("Validation", 0);
#endif
    if (!SDL_InitSubSystem(SDL_INIT_VIDEO)) {
        pc_log("rfpc: SDL video: %s", SDL_GetError());
        return 0;
    }
    /* The window of rfpc.ini (pc_window_open), Vulkan with the game's display keys: FSAA, VSync (Config.ini, read over
       by rfpc.ini in gfx_init) and the option Tearing. */
    w = pc_window_open();
    if (!w) return 0;
    if (!vk_core_init(w, validation, keys->vsync != 0, pc_setting_int("Tearing", 0) != 0, keys->fsaa)) return 0;
    memset(&F, 0, sizeof(F));
    memset(&S, 0, sizeof(S));
    memset(g_t, 0, sizeof(g_t));
    F.threads = thread_core_count() < VK_THREADS_MAX ? thread_core_count() : VK_THREADS_MAX;
    if (F.threads < 1) F.threads = 1;
    if (!frame_objects_make()) return 0;
    if (!vk_mem_init()) return 0;
    rc_setup();
    /* Tests (the measures of a span of frames, the test word "perfspan="): ZoneEveryFrame=1 (rfpc.ini or
       --ZoneEveryFrame 1) puts every frame in the zones' sample (its marks then cost every frame what they cost one
       in 250 ms: docs/PORTING_PC.md 43). */
    F.zone_every = pc_setting_int("ZoneEveryFrame", 0) != 0;
    /* the main view's depth prepass (PRE): DepthPrepass=0 none (a test) */
    PRE.on = pc_setting_int("DepthPrepass", 1) != 0;
    if (F.zone_every) pc_log("vulkan: ZoneEveryFrame 1: every frame timed by zone (a test)");
    F.ready = 1;
    /* ~Tone Mapping read before the screen is made (its HDR picture, vk_tone.c) */
    if (!vk_tone_init() || !vk_tex_init() || !vk_prog_init() || !vk_hlsl_init()) return 0;
    /* the screen's images, at the surface's size (a window shown minimised: its asked size until it has one) */
    F.surface_n = plat_surface_size(&sw, &sh);
    if (sw <= 0 || sh <= 0) pc_surface_default(&sw, &sh);
    if (!screen_make(sw, sh)) return 0;
    frame_open();
    /* OpenGL's first state */
    S.color[0] = S.color[1] = S.color[2] = S.color[3] = 1.0f;
    gfx_mat_identity(S.mv);
    gfx_mat_identity(S.proj);
    S.st.depth_func = GFX_LESS;
    S.st.depth_write = 1;
    S.st.src = GFX_ONE;
    S.st.dst = GFX_ZERO;
    S.front_ccw = 1;
    S.vp[2] = g_t[0].w;
    S.vp[3] = g_t[0].h;
    S.bdirty = 1;
    snprintf(F.report, sizeof(F.report),
             "render: PC, Vulkan %u.%u (%s), screen %dx%d pixels (the surface's)%s, FSAA %d: %d samples, VSync %d%s, %s%s; cockpit faces and rear "
             "view on the GPU at the game's size",
             VK_API_VERSION_MAJOR(VC.api), VK_API_VERSION_MINOR(VC.api), VC.device_name, g_t[0].w, g_t[0].h,
             (SDL_GetWindowFlags(w) & SDL_WINDOW_FULLSCREEN) ? ", full screen" : "", VC.fsaa, VC.samples, VC.vsync,
             VC.tearing ? " (option Tearing)" : "", VC.present_fifo ? "vertical sync" : "no vertical sync", VC.validation ? ", validation layer" : "");
    if (vk_tone_on()) {
        size_t n = strlen(F.report);
        snprintf(F.report + n, sizeof(F.report) - n, "; ~Tone Mapping: the world in %s, GT7's curve", vk_color_format(VK_COLOR_HDR) == VK_FORMAT_B10G11R11_UFLOAT_PACK32 ? "R11G11B10F" : "RGBA16F");
    }
    pc_on_exit(on_exit_shutdown);
    return 1;
}

static void readback_free(void);
static void cover_free(int now);

static void vkg_shutdown(void) {
    int k;
    if (!F.ready) return;
    checkpoints_slot(2, 0);
    if (VC.device) {
        vkDeviceWaitIdle(VC.device);
        vk_tone_shutdown();
        vk_post_shutdown();
        vk_rain_shutdown();
        vk_glass_shutdown();
        vk_hlsl_shutdown();
        vk_prog_shutdown();
    } else {
        /* the device lost and not made again: only the CPU's side is left */
        vk_prog_shutdown();
    }
    for (k = 0; k < TARGETS_MAX; k++) {
        if (g_t[k].used) target_destroy_now(&g_t[k]);
    }
    sun_images_free();
    readback_free();
    copies_drop();
    cover_free(1);
    for (k = 0; k < g_nblocks; k++) vk_mem_free_now(&g_blocks[k].a);
    for (k = 0; k < g_nbuf; k++) {
        free(g_buf[k].cpu);
        g_buf[k].cpu = 0;
    }
    vk_tex_shutdown();
    vk_mem_shutdown();
    frame_objects_free();
    F.ready = 0;
    vk_core_shutdown();
}

static void on_exit_shutdown(void) {
    vkg_shutdown();
}

static const char *vkg_report(void) {
    return F.report;
}

static void vkg_screen_size(int *w, int *h) {
    if (w) *w = g_t[0].w;
    if (h) *h = g_t[0].h;
}

static void vkg_frame_begin(void) {
    /* The screen, cleared black (colour and depth), all of it. */
    rendering_end();
    /* the interface's picture in place (the world's HDR picture cleared at its first pass) */
    if (W.on && g_t[0].used) pic_swap(&g_t[0]);
    memset(&W, 0, sizeof(W));
    W.clear = 1;
    F.cur = 0;
    frame_open();
    F.clear_next = 1;
    S.vp[0] = S.vp[1] = 0;
    S.vp[2] = g_t[0].w;
    S.vp[3] = g_t[0].h;
    rendering_begin();
}

/* A capture asked: capture.txt in the run folder (its text names the picture, written to captures/NAME.png there),
   checked every 30 frames. */
static void capture_poll(void) {
    FILE *f;
    char path[1024];
    if (pc_capture_take(F.capture_name, sizeof(F.capture_name))) {
        if (!F.capture_name[0]) snprintf(F.capture_name, sizeof(F.capture_name), "frame_%u", F.frame);
        F.capture_wait = 1;
        return;
    }
    if (F.frame % 30u != 0u) return;
    snprintf(path, sizeof(path), "%s/capture.txt", plat_port_dir());
    f = fopen(path, "rb");
    if (!f) return;
    {
        size_t n = fread(F.capture_name, 1, sizeof(F.capture_name) - 1, f);
        F.capture_name[n] = 0;
        while (n > 0 && (F.capture_name[n - 1] == '\n' || F.capture_name[n - 1] == '\r' || F.capture_name[n - 1] == ' ')) F.capture_name[--n] = 0;
    }
    fclose(f);
    remove(path);
    if (!F.capture_name[0]) snprintf(F.capture_name, sizeof(F.capture_name), "frame_%u", F.frame);
    F.capture_wait = 1;
}

/* The screen's single-sample picture, left as a transfer's source: its colour, or (multisampled) resolved into its
   picture. */
static VkImage screen_final(VkCommandBuffer cb) {
    Target *s = &g_t[0];
    VkImageResolve rr;
    vk_barrier(cb, s->color, VK_IMAGE_ASPECT_COLOR_BIT, 1, 1, s->clayout, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
               VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
    s->clayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    if (s->samples <= 1) return s->color;
    vk_barrier(cb, s->resolve, VK_IMAGE_ASPECT_COLOR_BIT, 1, 1, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
               VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, 0, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
    memset(&rr, 0, sizeof(rr));
    rr.srcSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    rr.srcSubresource.layerCount = 1;
    rr.dstSubresource = rr.srcSubresource;
    rr.extent.width = (uint32_t)s->w;
    rr.extent.height = (uint32_t)s->h;
    rr.extent.depth = 1;
    vkCmdResolveImage(cb, s->color, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, s->resolve, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &rr);
    vk_barrier(cb, s->resolve, VK_IMAGE_ASPECT_COLOR_BIT, 1, 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
               VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
    vk_stats.resolves++;
    return s->resolve;
}

static void device_after_frame(void);
static void world_finish(void);

/* The frame done: the next one's number and slot. */
static void frame_advance(void) {
    rc_abandon();
    F.capture_wait = 0;
    F.open = 0;
    F.rendering = 0;
    F.cur = 0;
    F.upload = F.draw = 0;
    F.frame++;
    F.slot = (int)(F.frame % VK_FRAMES);
    vk_stats.frames++;
}

static void vkg_frame_end(int system_dialog) {
    uint32_t image = UINT32_MAX;
    Target *s = &g_t[0];
    VkCommandBuffer cb;
    VkResult r;
    uint64_t t0;
    VkSpan shot;
    VkImage final;
    int no_wait, minimised = 0;
    (void)system_dialog;
    if (!F.ready) return;
    capture_poll();
    if (!vk_live()) {
        /* The device lost (during this frame or before): nothing is shown, the screen keeps its last picture and the
           game goes on, as the game's presentation while its device is lost (spec_finitions_pc 6.3); the device is made
           again here, at the frame's end. */
        frame_advance();
        device_after_frame();
        return;
    }
    cb = cmd_draw();
    rendering_end();
    /* the world's picture brought to the screen (~Tone Mapping), the interface's in place */
    world_finish();
    cb = cmd_draw();
    if (!cb) {
        frame_advance();
        device_after_frame();
        return;
    }
    memset(&shot, 0, sizeof(shot));
    /* the screen's picture (resolved when multisampled) to the swapchain's */
    final = screen_final(cb);
    if (F.capture_wait) {
        VkBufferImageCopy rg;
        shot = vk_arena((VkDeviceSize)s->w * (VkDeviceSize)s->h * 4u, 16);
        if (shot.map) {
            memset(&rg, 0, sizeof(rg));
            rg.bufferOffset = shot.offset;
            rg.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            rg.imageSubresource.layerCount = 1;
            rg.imageExtent.width = (uint32_t)s->w;
            rg.imageExtent.height = (uint32_t)s->h;
            rg.imageExtent.depth = 1;
            vkCmdCopyImageToBuffer(cb, final, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, shot.buffer, 1, &rg);
        }
    }
    t0 = thread_now_us();
    /* Delay Video Swap (player file, spec_pc_video 1.6, 7.2): with the vertical sync, the presentation does not wait.
       While the card is still busy with the frame presented before (its fence not reached: with FIFO it waits for the
       display) or no picture of the swapchain is free, this frame is dropped and the next one shows, as the game's
       presentation "without waiting" (Direct3D's "still drawing"). MAILBOX and IMMEDIATE never wait: nothing to do.
       Only a main loop's frame: the game presents its other pictures (loading screens, still pictures) waiting
       (display_swap_may_drop, spec_pc_video 9.9). */
    no_wait = VC.present_fifo && display_swap_may_drop();
    if (no_wait && F.presented == F.frame && vkGetFenceStatus(VC.device, F.fence[(F.frame - 1u) % VK_FRAMES]) == VK_NOT_READY) {
        vk_stats.dropped++;
    } else if (VC.test_surface_lost) {
        /* test command "surfacelost": this acquisition answers VK_ERROR_SURFACE_LOST_KHR */
        VC.test_surface_lost = 0;
        pc_log("vulkan: VK_ERROR_SURFACE_LOST_KHR at the acquisition (test command surfacelost), frame %u", F.frame);
        VC.surface_lost = 1;
    } else if (vk_core_swapchain_ready()) {
        r = vkAcquireNextImageKHR(VC.device, VC.swapchain, no_wait ? 0 : UINT64_MAX, F.acquired[F.slot], 0, &image);
        if (r == VK_ERROR_SURFACE_LOST_KHR) {
            /* the window's surface gone: it and the swapchain are made again at the frame's end */
            pc_log("vulkan: VK_ERROR_SURFACE_LOST_KHR at the acquisition, frame %u", F.frame);
            VC.surface_lost = 1;
            image = UINT32_MAX;
        } else if (r == VK_ERROR_OUT_OF_DATE_KHR || r == VK_ERROR_FULL_SCREEN_EXCLUSIVE_MODE_LOST_EXT) {
            /* The exclusive full screen lost (Alt-Tab): the swapchain made again, the mode asked again with the focus. */
            if (r == VK_ERROR_FULL_SCREEN_EXCLUSIVE_MODE_LOST_EXT) vk_core_fse_lost();
            VC.stale = 1;
            image = UINT32_MAX;
        } else if (r == VK_NOT_READY || r == VK_TIMEOUT) {
            image = UINT32_MAX;
            vk_stats.dropped++;
        } else if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR) {
            vk_core_lost(r, "the acquisition", F.frame);
            image = UINT32_MAX;
        }
    } else {
        minimised = !VC.surface_lost && vk_live();
    }
    vk_stats.acquire_us += thread_now_us() - t0;
    if (image != UINT32_MAX) {
        VkImageBlit b;
        VkImage dst = VC.images[image];
        vk_barrier(cb, dst, VK_IMAGE_ASPECT_COLOR_BIT, 1, 1, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                   VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, 0, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
        memset(&b, 0, sizeof(b));
        b.srcSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        b.srcSubresource.layerCount = 1;
        b.srcOffsets[1].x = s->w;
        b.srcOffsets[1].y = s->h;
        b.srcOffsets[1].z = 1;
        b.dstSubresource = b.srcSubresource;
        b.dstOffsets[1].x = (int32_t)VC.extent.width;
        b.dstOffsets[1].y = (int32_t)VC.extent.height;
        b.dstOffsets[1].z = 1;
        vkCmdBlitImage(cb, final, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, dst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &b, VK_FILTER_NEAREST);
        vk_barrier(cb, dst, VK_IMAGE_ASPECT_COLOR_BIT, 1, 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                   VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_NONE, 0);
    }
    checkpoint(CK_FRAME_END, 0, 0, 0, cb);
    vkCmdWriteTimestamp2(cb, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, F.qp, (uint32_t)F.slot * TS_SLOT + 1u);
    vk_stats.record_us += thread_now_us() - F.t_open;
    R.acc_us += thread_now_us() - F.t_open;
    R.acc_frames++;
    submit(1, image);
    if (image != UINT32_MAX) {
        VkPresentInfoKHR pi;
        t0 = thread_now_us();
        memset(&pi, 0, sizeof(pi));
        pi.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
        pi.waitSemaphoreCount = 1;
        pi.pWaitSemaphores = &VC.rendered[image];
        pi.swapchainCount = 1;
        pi.pSwapchains = &VC.swapchain;
        pi.pImageIndices = &image;
        r = vkQueuePresentKHR(VC.queue, &pi);
        if (VC.test_lost && r == VK_SUCCESS) {
            /* test command "devicelost": the presentation answers VK_ERROR_DEVICE_LOST (the frame itself went through),
               and everything follows as after a reset by the driver */
            VC.test_lost = 0;
            VC.simulated = 1;
            vk_core_lost(VK_ERROR_DEVICE_LOST, "the presentation (test command devicelost)", F.frame);
            VC.simulated = 0;
        }
        vk_core_lost(r, "the presentation", F.frame);
        if (r == VK_ERROR_SURFACE_LOST_KHR) {
            pc_log("vulkan: VK_ERROR_SURFACE_LOST_KHR at the presentation, frame %u", F.frame);
            VC.surface_lost = 1;
        }
        if (r == VK_ERROR_FULL_SCREEN_EXCLUSIVE_MODE_LOST_EXT) vk_core_fse_lost();
        if (r == VK_ERROR_OUT_OF_DATE_KHR || r == VK_SUBOPTIMAL_KHR || r == VK_ERROR_FULL_SCREEN_EXCLUSIVE_MODE_LOST_EXT) VC.stale = 1;
        vk_stats.present_us += thread_now_us() - t0;
        F.presented = F.frame + 1u;
    } else if (minimised) {
        /* minimised: no picture to show, a frame's time instead */
        SDL_Delay(16);
    }
    if (F.capture_wait && shot.map) {
        char path[1024];
        int y;
        uint8_t *rgba = malloc((size_t)s->w * (size_t)s->h * 4);
        if (vk_live()) vk_core_lost(vkWaitForFences(VC.device, 1, &F.fence[F.slot], VK_TRUE, UINT64_MAX), "a capture's fence", F.frame);
        if (rgba && vk_live()) {
            for (y = 0; y < s->h; y++) {
                uint8_t *row = rgba + (size_t)y * (size_t)s->w * 4;
                int x;
                memcpy(row, shot.map + (size_t)y * (size_t)s->w * 4, (size_t)s->w * 4);
                for (x = 0; x < s->w; x++) row[x * 4 + 3] = 255;
            }
            snprintf(path, sizeof(path), "%s/captures", plat_port_dir());
            plat_mkdir(path);
            snprintf(path, sizeof(path), "%s/captures/%s.png", plat_port_dir(), F.capture_name);
            pc_log("rfpc: capture %s (%dx%d) %s", path, s->w, s->h, gfx_pc_write_png(path, rgba, s->w, s->h) ? "written" : "NOT written");
        }
        free(rgba);
    }
    frame_advance();
    /* between this frame and the next: the screen follows the surface; a surface or a device lost is made again */
    screen_follow_surface();
    device_after_frame();
}

static unsigned vkg_frame_number(void) {
    return F.frame;
}

static void vkg_finish(void) {
    if (!vk_live()) return;
    if (F.open) flush_now();
    else vkQueueWaitIdle(VC.queue);
}

/* ---- passes and views ---- */

static void vkg_target_bind(const GlTarget *t) {
    int idx = t ? (int)t->fbo : 0;
    rendering_end();
    if (idx < 0 || idx >= TARGETS_MAX || !g_t[idx].used) idx = 0;
    F.cur = idx;
    S.vp[0] = S.vp[1] = 0;
    S.vp[2] = g_t[idx].w;
    S.vp[3] = g_t[idx].h;
}

/* A render target's images made (colour sampled as a texture, depth when asked) and cleared, as the game's restoration
   of its render targets clears them (spec_finitions_pc 6.3). 0 without the GPU memory (logged). */
static int target_images_make(Target *t) {
    char name[2][32];
    snprintf(name[0], sizeof(name[0]), "target %d colour", (int)(t - g_t));
    snprintf(name[1], sizeof(name[1]), "target %d depth", (int)(t - g_t));
    /* Copied from as well (a reflection mapper's faces into its cube, vkg_cube_from_targets). */
    if (!image_make(t->w, t->h, vk_color_format(t->fmt),
                    VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                    VK_IMAGE_ASPECT_COLOR_BIT, 1, &t->color, &t->cview, &t->cmem, name[0])) {
        pc_log("render target %dx%d: no GPU memory, not made", t->w, t->h);
        return 0;
    }
    /* its depth copied from too (the wet ground's own view, vkg_target_depth_copy) */
    if (t->has_depth && !image_make(t->w, t->h, VC.depth_format,
                                    VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                                    depth_aspect(), 1, &t->depth, &t->dview, &t->dmem, name[1])) {
        target_images_free(t);
        pc_log("render target %dx%d: no GPU memory for its depth, not made", t->w, t->h);
        return 0;
    }
    t->samples = 1;
    target_init_images(t, 0);
    return 1;
}

static int vkg_target_create(GlTarget *gt, int w, int h, int with_depth) {
    int i;
    Target *t;
    memset(gt, 0, sizeof(*gt));
    if (w < 1 || h < 1 || w > 16384 || h > 16384) return 0;
    for (i = 1; i < TARGETS_MAX && g_t[i].used; i++) {
    }
    if (i >= TARGETS_MAX) return 0;
    t = &g_t[i];
    memset(t, 0, sizeof(*t));
    t->w = w;
    t->h = h;
    t->has_depth = (with_depth & GFX_TARGET_DEPTH) != 0;
    /* a view of the world shown in the world (the rear view) with ~Tone Mapping: floating point, its alpha kept */
    t->fmt = (with_depth & GFX_TARGET_WORLD) && vk_tone_on() ? VK_COLOR_HDR_ALPHA : VK_COLOR_LDR;
    t->samples = 1;
    /* the device lost: its place and size only, the images made with the device (device_remake) */
    if (vk_live() && !target_images_make(t)) {
        memset(t, 0, sizeof(*t));
        return 0;
    }
    t->used = 1;
    t->tex = vk_tex_register(t->color, t->cview, w, h, 0, i);
    if (!t->tex) {
        target_destroy_now(t);
        return 0;
    }
    gt->fbo = (unsigned)i;
    gt->tex = t->tex;
    gt->depth = t->has_depth ? 1u : 0u;
    gt->w = w;
    gt->h = h;
    glview_acct_add(1, gt->tex, (size_t)w * (size_t)h * ((t->fmt == VK_COLOR_HDR_ALPHA ? 8u : 4u) + (t->has_depth ? 4u : 0u)));
    return 1;
}

static void vkg_target_free(GlTarget *gt) {
    int i = gt ? (int)gt->fbo : 0;
    if (i > 0 && i < TARGETS_MAX && g_t[i].used) {
        Target *t = &g_t[i];
        if (F.cur == i) {
            rendering_end();
            F.cur = 0;
        }
        glview_acct_del(1, t->tex);
        vk_tex_unregister(t->tex);
        vk_later_image(t->color, t->cview);
        if (t->depth) vk_later_image(t->depth, t->dview);
        vk_mem_free_later(&t->cmem);
        if (t->depth) vk_mem_free_later(&t->dmem);
        memset(t, 0, sizeof(*t));
    }
    if (gt) memset(gt, 0, sizeof(*gt));
}

/* ---- the world's part of the frame (~Tone Mapping; game/gfx.h gfx_world, vk_tone.c) ---- */

static void world_pass(void);
static unsigned vkg_screen_depth_copy(void);

static void page_free(int now) {
    if (PAGE.tex) vk_tex_unregister(PAGE.tex);
    if (now) {
        if (VC.device) {
            if (PAGE.view) vkDestroyImageView(VC.device, PAGE.view, 0);
            if (PAGE.image) vkDestroyImage(VC.device, PAGE.image, 0);
        }
        vk_mem_free_now(&PAGE.mem);
    } else {
        if (PAGE.image) vk_later_image(PAGE.image, PAGE.view);
        if (PAGE.mem.page) vk_mem_free_later(&PAGE.mem);
    }
    memset(&PAGE, 0, sizeof(PAGE));
}

/* The page under a view drawn over it, rect of the screen's picture in place (the interface's: before the swap)
   copied into PAGE (resolved when multisampled). 0 when it cannot (the view then drawn over black). */
static int page_copy(VkCommandBuffer cb, const VkRect2D *r) {
    Target *t = &g_t[0];
    VkImageSubresourceLayers l;
    if (PAGE.w != t->w || PAGE.h != t->h || !PAGE.image) {
        page_free(0);
        if (!image_make(t->w, t->h, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_ASPECT_COLOR_BIT, 1,
                        &PAGE.image, &PAGE.view, &PAGE.mem, "the page under the world (PAGE)"))
            return 0;
        PAGE.w = t->w;
        PAGE.h = t->h;
        PAGE.layout = VK_IMAGE_LAYOUT_UNDEFINED;
        PAGE.tex = vk_tex_register(PAGE.image, PAGE.view, t->w, t->h, 0, 1);
        vk_tex_note(PAGE.tex, "(the page under the world)");
        if (!PAGE.tex) {
            page_free(0);
            return 0;
        }
    }
    vk_barrier(cb, t->color, VK_IMAGE_ASPECT_COLOR_BIT, 1, 1, t->clayout, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
               VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
               VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
    t->clayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    vk_barrier(cb, PAGE.image, VK_IMAGE_ASPECT_COLOR_BIT, 1, 1, PAGE.layout, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, 0,
               VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
    memset(&l, 0, sizeof(l));
    l.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    l.layerCount = 1;
    if (t->samples > 1) {
        VkImageResolve rr;
        memset(&rr, 0, sizeof(rr));
        rr.srcSubresource = rr.dstSubresource = l;
        rr.srcOffset.x = rr.dstOffset.x = r->offset.x;
        rr.srcOffset.y = rr.dstOffset.y = r->offset.y;
        rr.extent.width = r->extent.width;
        rr.extent.height = r->extent.height;
        rr.extent.depth = 1;
        vkCmdResolveImage(cb, t->color, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, PAGE.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &rr);
    } else {
        VkImageCopy c;
        memset(&c, 0, sizeof(c));
        c.srcSubresource = c.dstSubresource = l;
        c.srcOffset.x = c.dstOffset.x = r->offset.x;
        c.srcOffset.y = c.dstOffset.y = r->offset.y;
        c.extent.width = r->extent.width;
        c.extent.height = r->extent.height;
        c.extent.depth = 1;
        vkCmdCopyImage(cb, t->color, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, PAGE.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &c);
    }
    vk_barrier(cb, PAGE.image, VK_IMAGE_ASPECT_COLOR_BIT, 1, 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
               VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
               VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    PAGE.layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    return 1;
}

/* The sky's effects of the frame (game/gfx.h gfx_post): kept by vk_post.c for the frame's world pass. */
static void vkg_post(const GfxPost *p) {
    if (vk_tone_on()) vk_post_set(p, F.frame);
}

static void vkg_world(int on, int x, int y, int w, int h) {
    Target *t = &g_t[0];
    int x0, y0, x1, y1, page = 0;
    VkRect2D r;
    if (!vk_tone_on() || !vk_live() || !t->used) return;
    if (!on) {
        if (!W.on) return;
        if (F.cur == 0) rendering_end();
        pic_swap(t);
        W.on = 0;
        return;
    }
    if (!W.on && !t->alt.color) return; /* no HDR picture (no memory): the world on the screen as before */
    if (on != 2) on = 1;
    /* a part of the other kind still owed: brought to the screen first (one kind a pass) */
    if (W.pending && W.mode != on) {
        if (W.on) {
            if (F.cur == 0) rendering_end();
            pic_swap(t);
            W.on = 0;
        }
        world_pass();
    }
    /* the rectangle from the screen's bottom row (OpenGL's) as Vulkan's from its top, held to the screen */
    x0 = x < 0 ? 0 : x;
    x1 = x + w > t->w ? t->w : x + w;
    y0 = t->h - (y + h);
    y1 = t->h - y;
    if (y0 < 0) y0 = 0;
    if (y1 > t->h) y1 = t->h;
    if (x1 <= x0 || y1 <= y0) return;
    r.offset.x = x0;
    r.offset.y = y0;
    r.extent.width = (uint32_t)(x1 - x0);
    r.extent.height = (uint32_t)(y1 - y0);
    if (!W.on) {
        if (F.cur == 0) rendering_end();
        /* drawn over the page: the page copied (the interface's picture, still in place) */
        if (on == 2 && !W.pending) {
            VkCommandBuffer cb = cmd_draw();
            page = cb && page_copy(cb, &r);
        }
        pic_swap(t);
        W.on = 1;
        if (page) {
            /* the page brought into the HDR picture under the view (its first pass of the frame clears it first) */
            VkCommandBuffer cb = cmd_draw();
            if (t->clayout != VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL) {
                vk_barrier(cb, t->color, VK_IMAGE_ASPECT_COLOR_BIT, 1, 1, t->clayout, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                           VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, 0,
                           VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT);
                t->clayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            }
            if (vk_tone_import(cb, t->cview, t->samples, PAGE.tex, &r, t->w, t->h, W.clear)) {
                W.clear = 0;
                W.page = 1;
            }
            cmd_forget();
        }
    }
    W.mode = on;
    if (!W.has) {
        W.x0 = x0, W.y0 = y0, W.x1 = x1, W.y1 = y1;
        W.has = 1;
    } else {
        if (x0 < W.x0) W.x0 = x0;
        if (y0 < W.y0) W.y0 = y0;
        if (x1 > W.x1) W.x1 = x1;
        if (y1 > W.y1) W.y1 = y1;
    }
    W.pending = 1;
}

/* The world's picture (parked: the interface's is in place) brought to the screen by the curve over the rectangle the
   world covered: its samples resolved in floating point first (FSAA), then vk_tone.c's pass into the screen's picture.
   With the sky's effects of the frame (gfx_post, vk_post.c): the depth's copy (the air's zone), the air's picture, the
   measure (the exposure's zone), then vk_tone.c's pass of the effects. Outside any pass; the draw state is set again by
   the next draws. */
static void world_pass(void) {
    Target *t = &g_t[0];
    VkCommandBuffer cb;
    VkRect2D r;
    int was, wants, done;
    unsigned depth = 0;
    VkDeviceAddress post = 0;
    W.pending = 0;
    if (W.on || !W.has || !t->used || !t->alt.color || !t->alt.ptex) {
        W.page = 0;
        W.has = 0;
        return;
    }
    r.offset.x = W.x0;
    r.offset.y = W.y0;
    r.extent.width = (uint32_t)(W.x1 - W.x0);
    r.extent.height = (uint32_t)(W.y1 - W.y0);
    W.has = 0;
    rendering_end();
    cb = cmd_draw();
    if (!cb) {
        W.page = 0;
        return;
    }
    wants = vk_post_wants(F.frame, W.mode);
    was = vkg_gpu_zone(wants & VK_POST_DEPTH ? GFX_ZONE_AIR : GFX_ZONE_TONE);
    if (wants & VK_POST_DEPTH) {
        depth = vkg_screen_depth_copy();
        cb = cmd_draw();
        if (!cb) {
            W.page = 0;
            vkg_gpu_zone(was);
            return;
        }
        vkg_gpu_zone(GFX_ZONE_TONE);
    }
    if (t->samples > 1) {
        VkImageResolve rr;
        vk_barrier(cb, t->alt.color, VK_IMAGE_ASPECT_COLOR_BIT, 1, 1, t->alt.clayout, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                   VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                   VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
        t->alt.clayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        vk_barrier(cb, t->alt.resolve, VK_IMAGE_ASPECT_COLOR_BIT, 1, 1, t->alt.rlayout, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                   VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, 0, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
        memset(&rr, 0, sizeof(rr));
        rr.srcSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        rr.srcSubresource.layerCount = 1;
        rr.dstSubresource = rr.srcSubresource;
        rr.srcOffset.x = rr.dstOffset.x = r.offset.x;
        rr.srcOffset.y = rr.dstOffset.y = r.offset.y;
        rr.extent.width = r.extent.width;
        rr.extent.height = r.extent.height;
        rr.extent.depth = 1;
        vkCmdResolveImage(cb, t->alt.color, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, t->alt.resolve, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &rr);
        vk_barrier(cb, t->alt.resolve, VK_IMAGE_ASPECT_COLOR_BIT, 1, 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                   VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                   VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
        t->alt.rlayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        vk_stats.resolves++;
    } else {
        vk_barrier(cb, t->alt.color, VK_IMAGE_ASPECT_COLOR_BIT, 1, 1, t->alt.clayout, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                   VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                   VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
        t->alt.clayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    }
    /* the sky's effects: the air, the measure (each in its zone) */
    if (wants) post = vk_post_begin(wants, t->w, t->h, &r, t->alt.ptex, depth);
    if (post && (wants & VK_POST_AIR)) {
        vkg_gpu_zone(GFX_ZONE_AIR);
        vk_post_air(cb);
    }
    if (post && (wants & VK_POST_MEASURE)) {
        vkg_gpu_zone(GFX_ZONE_EXPOSURE);
        vk_post_measure(cb);
    }
    if (post && (wants & VK_POST_BLOOM)) {
        vkg_gpu_zone(GFX_ZONE_BLOOM);
        vk_post_bloom(cb);
    }
    if (post && (wants & (VK_POST_AIR | VK_POST_MEASURE | VK_POST_BLOOM))) vkg_gpu_zone(GFX_ZONE_TONE);
    /* the interface's picture in place, drawn into */
    vk_barrier(cb, t->color, VK_IMAGE_ASPECT_COLOR_BIT, 1, 1, t->clayout, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
               VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
               VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
               VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT);
    t->clayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    /* drawn over the page: the pixels the world left as the page was keep the page */
    done = post && vk_tone_post_pass(cb, t->cview, t->samples, t->alt.ptex, &r, t->w, t->h, post);
    if (!done) done = vk_tone_pass(cb, t->cview, t->samples, t->alt.ptex, &r, t->w, t->h, W.mode == 2 && W.page ? PAGE.tex : 0);
    if (done) W.passes++;
    else if (!W.failed++) pc_log("vulkan: the tone curve's pass could not be recorded: the world's picture is not shown (frame %u)", F.frame);
    W.page = 0;
    cmd_forget();
    vkg_gpu_zone(was);
}

/* The world's part over: the interface's picture in place, the curve's pass made (the frame's end, a read-back). */
static void world_finish(void) {
    if (W.on) vkg_world(0, 0, 0, 0, 0);
    if (W.pending) world_pass();
}

static void vkg_viewport(int x, int y, int w, int h) {
    S.vp[0] = x;
    S.vp[1] = y;
    S.vp[2] = w;
    S.vp[3] = h;
}

static void vkg_scissor(int on, int x, int y, int w, int h) {
    S.sc_on = on;
    if (on) {
        S.sc[0] = x;
        S.sc[1] = y;
        S.sc[2] = w;
        S.sc[3] = h;
    }
}

/* The scissored part of the bound target, Vulkan's rectangle. */
static VkRect2D scissor_rect(void) {
    float r[4];
    if (S.sc_on) map_rect(S.sc[0], S.sc[1], S.sc[2], S.sc[3], r);
    else map_rect(0, 0, g_t[F.cur].w, g_t[F.cur].h, r);
    return rect_clip(r);
}

static void vkg_clear(unsigned what, const float rgba[4]) {
    VkClearAttachment a[2];
    VkClearRect cr;
    uint32_t n = 0;
    rendering_begin();
    if (!F.rendering) return;
    cr.rect = scissor_rect();
    cr.baseArrayLayer = 0;
    cr.layerCount = 1;
    if (!cr.rect.extent.width || !cr.rect.extent.height) return;
    if (what & GFX_CLEAR_COLOR) {
        memset(&a[n], 0, sizeof(a[n]));
        a[n].aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        if (rgba) memcpy(a[n].clearValue.color.float32, rgba, 4 * sizeof(float));
        n++;
    }
    if ((what & GFX_CLEAR_DEPTH) && g_t[F.cur].depth) {
        memset(&a[n], 0, sizeof(a[n]));
        a[n].aspectMask = depth_aspect();
        a[n].clearValue.depthStencil.depth = 1.0f;
        n++;
    }
    if (n) {
        RcClear c;
        memset(&c, 0, sizeof(c));
        c.n = n;
        memcpy(c.a, a, sizeof(VkClearAttachment) * n);
        c.r = cr;
        rc_cmd(RC_CLEAR, &c, sizeof(c));
    }
}

static void frustum_matrix(const float f[6], float m[16]) {
    float l = f[0], r = f[1], b = f[2], t = f[3], n = f[4], fa = f[5];
    memset(m, 0, 16 * sizeof(float));
    m[0] = 2.0f * n / (r - l);
    m[5] = 2.0f * n / (t - b);
    m[8] = (r + l) / (r - l);
    m[9] = (t + b) / (t - b);
    m[10] = -(fa + n) / (fa - n);
    m[11] = -1.0f;
    m[14] = -2.0f * fa * n / (fa - n);
}

static void pre_arm(void);
static void ao_arm(const GfxView3D *v);

static void vkg_view_3d(const GfxView3D *v) {
    static const float depth_only[4] = {0, 0, 0, 0};
    vkg_viewport(v->x, v->y, v->w, v->h);
    vkg_scissor(1, v->x, v->y, v->w, v->h);
    /* a 3D view on the screen: its pass kept in the list with a depth prepass (PRE), from its clear on */
    if (pre_wanted()) {
        rendering_begin();
        if (F.rendering && R.defer) pre_arm();
        ao_arm(v);
    }
    vkg_clear(GFX_CLEAR_DEPTH, depth_only);
    S.st.depth_test = 1;
    S.st.depth_func = GFX_LEQUAL;
    S.st.cull = 0;
    S.st.blend = 0;
    S.lighting = 1;
    memcpy(S.ambient, v->ambient, sizeof(S.ambient));
    memcpy(S.light_col, v->light_color, sizeof(S.light_col));
    S.color[0] = S.color[1] = S.color[2] = S.color[3] = 1.0f;
    frustum_matrix(v->frustum, S.proj);
    S.front_ccw = v->front_ccw;
    S.front_flip = 0;
    gfx_mat_identity(S.mv);
    S.bdirty = 1;
}

static void vkg_view_frustum(const float frustum[6]) {
    frustum_matrix(frustum, S.proj);
    S.bdirty = 1;
}

static void vkg_view_2d(int w, int h, float left, float right, float bottom, float top) {
    float *m = S.proj;
    S.sc_on = 0;
    vkg_viewport(0, 0, w, h);
    S.st.depth_test = 0;
    S.lighting = 0;
    S.st.cull = 0;
    S.arrays &= ~(unsigned)(GFX_ARR_POS | GFX_ARR_NRM | GFX_ARR_UV);
    S.st.blend = 1;
    S.st.src = GFX_SRC_ALPHA;
    S.st.dst = GFX_INV_SRC_ALPHA;
    memset(m, 0, 16 * sizeof(float));
    m[0] = 2.0f / (right - left);
    m[5] = 2.0f / (top - bottom);
    m[10] = -1.0f;
    m[12] = -(right + left) / (right - left);
    m[13] = -(top + bottom) / (top - bottom);
    m[15] = 1.0f;
    gfx_mat_identity(S.mv);
    S.color[0] = S.color[1] = S.color[2] = S.color[3] = 1.0f;
    S.bdirty = 1;
}

/* ---- states ---- */

static void vkg_state(const GfxState *s) {
    S.st = *s;
}
static void vkg_blend(int on) {
    S.st.blend = (uint8_t)(on != 0);
}
static void vkg_blend_func(int src, int dst) {
    S.st.src = (uint8_t)src;
    S.st.dst = (uint8_t)dst;
}
static void vkg_depth_test(int on) {
    S.st.depth_test = (uint8_t)(on != 0);
}
static void vkg_depth_write(int on) {
    S.st.depth_write = (uint8_t)(on != 0);
}
static void vkg_depth_func(int func) {
    S.st.depth_func = (uint8_t)func;
}
static void vkg_cull(int on) {
    S.st.cull = (uint8_t)(on != 0);
}
static void vkg_front_flip(int on) {
    /* a reflected copy (gfx.h gfx_front_flip): the other winding is front */
    S.front_flip = on != 0;
}
static void vkg_depth_bias(int bias) {
    S.st.bias = (uint8_t)(bias > 0 ? (bias > 255 ? 255 : bias) : 0);
}

/* ---- buffers ---- */

static Buf *buf_of(unsigned id) {
    return id && (int)id <= g_nbuf && g_buf[id - 1].used ? &g_buf[id - 1] : 0;
}

static unsigned vkg_buf_new(void) {
    unsigned id;
    if (g_nfree_buf) {
        id = g_free_buf[--g_nfree_buf];
    } else {
        if (g_nbuf >= g_capbuf) {
            int cap = g_capbuf ? g_capbuf * 2 : 1024;
            Buf *n = realloc(g_buf, (size_t)cap * sizeof(Buf));
            if (!n) return 0;
            g_buf = n;
            g_capbuf = cap;
        }
        id = (unsigned)++g_nbuf;
    }
    memset(&g_buf[id - 1], 0, sizeof(Buf));
    g_buf[id - 1].used = 1;
    return id;
}

/* A buffer's GPU storage: a new piece of the device's pages, filled from data (copied through staging) when there is
   some. 0 without the GPU memory. */
static int buf_upload(Buf *b, size_t bytes, const void *data) {
    VkAlloc a;
    VkSpan st;
    VkBufferCopy c;
    VkMemoryBarrier2 mb;
    VkDependencyInfo di;
    VkCommandBuffer cb;
    if (!vk_mem_buffer(VK_POOL_DEVICE_BUF, bytes, &a)) return 0;
    b->a = a;
    if (data) {
        st = vk_staging(bytes);
        cb = st.map ? vk_cmd_upload() : 0;
        if (!cb) return 1; /* stored, its bytes not written (the device lost meanwhile: written when made again) */
        memcpy(st.map, data, bytes);
        c.srcOffset = st.offset;
        c.dstOffset = a.offset;
        c.size = bytes;
        vkCmdCopyBuffer(cb, st.buffer, a.buffer, 1, &c);
        memset(&mb, 0, sizeof(mb));
        mb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
        mb.srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
        mb.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
        mb.dstStageMask = VK_PIPELINE_STAGE_2_VERTEX_INPUT_BIT | VK_PIPELINE_STAGE_2_INDEX_INPUT_BIT;
        mb.dstAccessMask = VK_ACCESS_2_VERTEX_ATTRIBUTE_READ_BIT | VK_ACCESS_2_INDEX_READ_BIT;
        memset(&di, 0, sizeof(di));
        di.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
        di.memoryBarrierCount = 1;
        di.pMemoryBarriers = &mb;
        vkCmdPipelineBarrier2(cb, &di);
        vk_stats.upload_bytes += bytes;
    }
    return 1;
}

static int vkg_buf_data(unsigned id, int kind, size_t bytes, const void *data, int dynamic, const char *what) {
    Buf *b = buf_of(id);
    (void)dynamic;
    /* As OpenGL's glBindBuffer then glBufferData: the buffer is bound for the next draws (vitaGL's way). */
    if (kind == GFX_INDICES) S.ibuf = id;
    else S.vbuf = id;
    if (!b) return 0;
    if (!bytes) bytes = 4;
    /* The CPU's copy first (a device made again after a loss fills the buffer from it). */
    if (data) {
        if (!b->cpu || b->cpu_bytes != bytes) {
            void *n = realloc(b->cpu, bytes);
            if (!n) {
                pc_log("buffer %s: no memory for its copy, %u KiB not stored (not drawn)", what ? what : "?", (unsigned)((bytes + 1023) / 1024));
                return 0;
            }
            b->cpu = n;
        }
        memcpy(b->cpu, data, bytes);
    } else {
        free(b->cpu);
        b->cpu = 0;
    }
    b->cpu_bytes = bytes;
    /* New storage each time (the frames in flight may still read the old one: given back two frames later). */
    if (b->a.page || b->stored) {
        glview_acct_del(2, id);
        if (b->a.page) vk_mem_free_later(&b->a);
        memset(&b->a, 0, sizeof(b->a));
    }
    b->block = 0;
    b->stored = 1;
    if (vk_live() && !buf_upload(b, bytes, data)) {
        pc_log("buffer %s: no GPU memory, %u KiB not stored (not drawn)", what ? what : "?", (unsigned)((bytes + 1023) / 1024));
        b->stored = 0;
        free(b->cpu);
        b->cpu = 0;
        b->cpu_bytes = 0;
        return 0;
    }
    glview_acct_add(2, id, bytes);
    return 1;
}

static void vkg_buf_free(unsigned *id) {
    Buf *b;
    if (!id || !*id) return;
    b = buf_of(*id);
    if (b) {
        glview_acct_del(2, *id);
        if (b->a.page) vk_mem_free_later(&b->a);
        free(b->cpu);
        memset(b, 0, sizeof(*b));
        if (g_nfree_buf >= g_capfree_buf) {
            int cap = g_capfree_buf ? g_capfree_buf * 2 : 1024;
            unsigned *n = realloc(g_free_buf, (size_t)cap * sizeof(unsigned));
            if (n) {
                g_free_buf = n;
                g_capfree_buf = cap;
            }
        }
        if (g_nfree_buf < g_capfree_buf) g_free_buf[g_nfree_buf++] = *id;
        if (S.vbuf == *id) S.vbuf = 0;
        if (S.ibuf == *id) S.ibuf = 0;
    }
    *id = 0;
}

static const void *vkg_buf_peek(int kind, unsigned id) {
    /* The occlusion test's reference picture (Vita3K only) reads buffers back: the PC's live in the GPU's memory. The
       buffer is bound all the same, as glBindBuffer before the map. */
    if (id && kind == GFX_INDICES) S.ibuf = id;
    else if (id) S.vbuf = id;
    return 0;
}

static Block *block_find(const void *p) {
    int i;
    for (i = g_nblocks - 1; i >= 0; i--) {
        if (g_blocks[i].ptr == p) return &g_blocks[i];
    }
    return 0;
}

static void *vkg_block_new(size_t bytes) {
    VkAlloc a;
    if (!vk_mem_buffer(VK_POOL_HOST_BUF, bytes, &a) || !a.map) return 0;
    if (g_nblocks >= g_capblocks) {
        int cap = g_capblocks ? g_capblocks * 2 : 64;
        Block *n = realloc(g_blocks, (size_t)cap * sizeof(Block));
        if (!n) {
            vk_mem_free_now(&a);
            return 0;
        }
        g_blocks = n;
        g_capblocks = cap;
    }
    memset(a.map, 0, bytes);
    g_blocks[g_nblocks].ptr = a.map;
    g_blocks[g_nblocks].a = a;
    g_nblocks++;
    return a.map;
}

static void vkg_block_free(void *p) {
    Block *b = block_find(p);
    int i;
    if (!b) return;
    vk_mem_free_later(&b->a);
    for (i = 0; i < g_nbuf; i++) {
        if (g_buf[i].used && g_buf[i].block == p) g_buf[i].block = 0;
    }
    *b = g_blocks[--g_nblocks];
}

/* As OpenGL's glBindBuffer then the data: the buffer named is bound for the next draws (0: the one bound now). */
static void vkg_buf_block(int kind, unsigned id, const void *block) {
    Buf *b;
    if (id && kind == GFX_INDICES) S.ibuf = id;
    else if (id) S.vbuf = id;
    if (!id) id = kind == GFX_INDICES ? S.ibuf : S.vbuf;
    b = buf_of(id);
    if (!b) return;
    if (b->a.page || b->stored) {
        glview_acct_del(2, id);
        if (b->a.page) vk_mem_free_later(&b->a);
        memset(&b->a, 0, sizeof(b->a));
    }
    free(b->cpu);
    b->cpu = 0;
    b->cpu_bytes = 0;
    b->stored = 0;
    b->block = block;
}

static void vkg_bind_vertices(unsigned id) {
    S.vbuf = id;
}

static void vkg_bind_indices(unsigned id) {
    S.ibuf = id;
}

/* A buffer's storage for a draw: its own, or the block it reads in place. */
static int buf_storage(unsigned id, VkBuffer *buf, VkDeviceSize *off) {
    Buf *b = buf_of(id);
    if (!b) return 0;
    if (b->block) {
        Block *k = block_find(b->block);
        /* the page's buffer: made again with the device (the block's memory and address stay) */
        if (!k || !vk_alloc_buffer(&k->a)) return 0;
        *buf = vk_alloc_buffer(&k->a);
        *off = k->a.offset;
        return 1;
    }
    if (!b->a.page) return 0;
    *buf = b->a.buffer;
    *off = b->a.offset;
    return 1;
}

/* ---- the basic program's state ---- */

static void vkg_basic_arrays_on(unsigned a) {
    S.arrays |= a;
}
static void vkg_basic_arrays_off(unsigned a) {
    S.arrays &= ~a;
}
static void vkg_basic_pointers(int stride, size_t pos, int pos_dims, long nrm, long uv) {
    S.client = 0;
    S.stride = stride;
    S.pos_off = pos;
    S.pos_dims = pos_dims;
    if (nrm >= 0) S.nrm_off = nrm;
    if (uv >= 0) S.uv_off = uv;
}
static void vkg_basic_client(const float *xyz, const float *uv) {
    S.client = 1;
    S.cl_xyz = xyz;
    S.cl_uv = uv;
    S.pos_dims = 3;
}
static void vkg_basic_texture(int on) {
    if (S.tex_on != on) S.bdirty = 1;
    S.tex_on = on;
}
static void vkg_basic_bind(unsigned tex) {
    S.unit[0] = tex;
    S.bias[0] = 0.0f;
    S.addr[0] = 0;
}
static void vkg_basic_bias(float bias) {
    S.bias[0] = bias;
}
static void vkg_basic_color(float r, float g, float b, float a) {
    S.color[0] = r;
    S.color[1] = g;
    S.color[2] = b;
    S.color[3] = a;
    S.bdirty = 1;
}
static void vkg_basic_alpha_test(int func, float ref) {
    S.alpha_func = func == GFX_ALWAYS ? 0 : func;
    S.alpha_ref = ref;
    S.bdirty = 1;
}
static void vkg_basic_lighting(int on) {
    S.lighting = on;
    S.bdirty = 1;
}
static int vkg_basic_lit(void) {
    return S.lighting;
}
static void vkg_basic_light(const float dir[3], const float view[16]) {
    /* As OpenGL: the model-view becomes `view`, and the light's direction (towards it) is turned by it, normalised. */
    float v[3], l;
    if (view) memcpy(S.mv, view, sizeof(S.mv));
    v[0] = -(S.mv[0] * dir[0] + S.mv[4] * dir[1] + S.mv[8] * dir[2]);
    v[1] = -(S.mv[1] * dir[0] + S.mv[5] * dir[1] + S.mv[9] * dir[2]);
    v[2] = -(S.mv[2] * dir[0] + S.mv[6] * dir[1] + S.mv[10] * dir[2]);
    l = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (l > 0.0f) {
        v[0] /= l;
        v[1] /= l;
        v[2] /= l;
    }
    memcpy(S.light_eye, v, sizeof(v));
    S.bdirty = 1;
}
static void vkg_basic_fog(int mode, float start, float end, float density, const float color[3]) {
    S.fog_mode = mode;
    S.fog[0] = start;
    S.fog[1] = end;
    S.fog[2] = density;
    if (color) memcpy(S.fog_col, color, sizeof(S.fog_col));
    S.bdirty = 1;
}
static void vkg_basic_modelview(const float mv[16]) {
    memcpy(S.mv, mv, sizeof(S.mv));
}

/* The basic program's parameters in the frame's arena. */
static VkDeviceAddress basic_params(void) {
    if (S.bdirty || S.bepoch != vk_arena_epoch || !S.baddr) {
        VkSpan sp = vk_arena(160, 16);
        float *p = (float *)sp.map;
        if (!p) return 0;
        memcpy(p, S.proj, 64);
        memcpy(p + 16, S.color, 16);
        p[20] = S.light_eye[0];
        p[21] = S.light_eye[1];
        p[22] = S.light_eye[2];
        p[23] = S.lighting ? 1.0f : 0.0f;
        p[24] = S.ambient[0];
        p[25] = S.ambient[1];
        p[26] = S.ambient[2];
        p[27] = S.tex_on ? 1.0f : 0.0f;
        p[28] = S.light_col[0];
        p[29] = S.light_col[1];
        p[30] = S.light_col[2];
        p[31] = (float)S.alpha_func;
        p[32] = S.fog[0];
        p[33] = S.fog[1];
        p[34] = S.fog[2];
        p[35] = (float)S.fog_mode;
        p[36] = S.fog_col[0];
        p[37] = S.fog_col[1];
        p[38] = S.fog_col[2];
        p[39] = S.alpha_ref;
        S.baddr = sp.addr;
        S.bepoch = vk_arena_epoch;
        S.bdirty = 0;
    }
    return S.baddr;
}

/* ---- programs' state ---- */

static void vkg_prog_use(GfxProg *p) {
    S.prog = p;
}

static void vkg_prog_frame(GfxProg *p, const GfxFrameParams *f) {
    /* (a mod's program takes it too, under ~Rain Car Wetness: the view's frame of the rain drawn over its draws, RO;
       its own shader reads its registers) */
    if (!p) return;
    memcpy(p->fp, f->proj, 64);
    memcpy(p->fp + 16, f->fog, 16);
    memcpy(p->fp + 20, f->sun, 16);
    memcpy(p->fp + 24, f->fog_color, 16);
    memcpy(p->fp + 28, f->w, 48);
    p->fp_set = 1;
    p->fp_epoch = 0;
}

static void vkg_prog_material(GfxProg *p, const GfxMatParams *m) {
    if (!p || p->mod) return;
    memcpy(p->mp, m->amb, 16);
    memcpy(p->mp + 4, m->dif, 16);
    memcpy(p->mp + 8, m->spc, 16);
    memcpy(p->mp + 12, m->tint, 16);
    p->mp[16] = m->kk;
    p->mp[17] = m->ref;
    p->mp[18] = m->kz;
    /* a car's draw (~Rain Car Shelter: MatP.kr.w 1), else a road of the track (~Wet Track Look: 2) */
    p->mp[19] = m->car > 0.5f ? m->car : m->road > 0.5f ? 2.0f : 0.0f;
    if (p->key.f.omni) {
        /* the object's omni lights (gfx.h GfxMatParams.op, oc, on) */
        memcpy(p->mp + 20, m->op, sizeof(m->op));
        memcpy(p->mp + 44, m->oc, sizeof(m->oc));
        p->mp[68] = m->on;
        p->mp[69] = p->mp[70] = p->mp[71] = 0.0f;
    }
    /* the scene ambient's part (~Directional Light, MatP la: after the omni lights, else in op[0]'s place) */
    memcpy(p->mp + (p->key.f.omni ? 72 : 20), m->la, 16);
    p->mp_set = 1;
    p->mp_epoch = 0;
}

/* The headlights' projection (gfx.h GfxProjParams): its block in place of the material's (k: alpha, reference, a car's
   receiver); the beam as a light's (GfxProgFeat.proj 2) after it: the first lamp, the car's up and forward axes, a
   lamp's light, the receiver's diffuse, the second lamp. */
static void vkg_prog_projector(GfxProg *p, const GfxProjParams *pp) {
    if (!p || p->mod) return;
    memcpy(p->mp, pp->tex, 64);
    memcpy(p->mp + 16, pp->dir, 16);
    p->mp[20] = pp->alpha;
    p->mp[21] = pp->ref;
    p->mp[22] = pp->car;
    p->mp[23] = 0.0f;
    memcpy(p->mp + 24, pp->lamp, 16);
    memcpy(p->mp + 28, pp->up, 16);
    memcpy(p->mp + 32, pp->fwd, 16);
    memcpy(p->mp + 36, pp->col, 16);
    memcpy(p->mp + 40, pp->dif, 16);
    memcpy(p->mp + 44, pp->lamp2, 16);
    /* the beam as a light's gloss: the receiver's specular colour and power, its specular map's uv pair (k.w) */
    memcpy(p->mp + 48, pp->spc, 16);
    p->mp[23] = pp->spec_uv;
    p->mp_set = 1;
    p->mp_epoch = 0;
}

/* A shadow's projection (gfx.h GfxShadowParams): its block in place of the material's. */
static void vkg_prog_shadow(GfxProg *p, const GfxShadowParams *sp) {
    if (!p || p->mod) return;
    memcpy(p->mp, sp->tex, 64);
    memcpy(p->mp + 16, sp->amb, 64);
    memcpy(p->mp + 32, sp->rect, 16);
    memcpy(p->mp + 36, sp->k, 16);
    memcpy(p->mp + 40, sp->dir, 16);
    memcpy(p->mp + 44, sp->centre, 16);
    p->mp_set = 1;
    p->mp_epoch = 0;
}

/* The dynamic sky (gfx.h GfxSkyParams): its rows in place of the material's block. */
static void vkg_prog_sky(GfxProg *p, const GfxSkyParams *sp) {
    if (!p || p->mod) return;
    memcpy(p->mp, sp->v, sizeof(sp->v));
    p->mp_set = 1;
    p->mp_epoch = 0;
}

static void vkg_prog_modelview(GfxProg *p, const float mv[16]) {
    if (p) memcpy(p->mv, mv, sizeof(p->mv));
}

static void reg_store(GfxProg *p, int pixel, int reg, const float *v, int regs) {
    float *dst = pixel ? p->pregs : p->vregs;
    int n = pixel ? p->npregs : p->nvregs;
    if (!dst || reg < 0 || reg >= n || regs <= 0) return;
    if (reg + regs > n) regs = n - reg;
    if (memcmp(dst + reg * 4, v, (size_t)regs * 16) == 0) return;
    memcpy(dst + reg * 4, v, (size_t)regs * 16);
    if (pixel) p->pdirty = 1;
    else p->vdirty = 1;
}

static void vkg_prog_reg(GfxProg *p, int pixel, int reg, const float *v, int regs) {
    float vp[16];
    int i;
    if (!p || !p->mod || reg < 0 || regs <= 0) return;
    if (!pixel && reg == 0 && regs >= 4) {
        /* c0-c3, view x projection by rows: OpenGL's clip depth (-w..w) made Direct3D's, which is Vulkan's (0..w);
           the depth a shader writes from it is then Direct3D's too */
        memcpy(vp, v, sizeof(vp));
        for (i = 0; i < 4; i++) vp[8 + i] = 0.5f * v[8 + i] + 0.5f * v[12 + i];
        reg_store(p, 0, 0, vp, 4);
        if (regs > 4) reg_store(p, 0, 4, v + 16, regs - 4);
        return;
    }
    if (pixel && (reg == HLSL_PS_FOG || reg == HLSL_PS_TEST)) {
        /* the port's own registers (Direct3D's fixed fog and alpha test, hlsl.h), where the mod's text placed them */
        reg = p->port_reg[reg == HLSL_PS_TEST];
        if (reg < 0) return;
    }
    reg_store(p, pixel, reg, v, regs);
}

static void vkg_prog_maps(const int *unit, const unsigned *tex, const float *bias, const uint8_t *addr, int n) {
    int i;
    for (i = 0; i < n; i++) {
        if (unit[i] >= 0 && unit[i] < 8) {
            S.unit[unit[i]] = tex[i];
            S.bias[unit[i]] = bias ? bias[i] : 0.0f;
            S.addr[unit[i]] = addr ? addr[i] : 0;
        }
    }
}

static unsigned vkg_prog_default_map(int which) {
    return vk_tex_default(which);
}

static void vkg_prog_arrays(GfxProg *p, const GfxLayout *l) {
    if (!p) return;
    p->layout = *l;
    p->layout_set = 1;
}

/* A program with skin (the animated pit crew): its palette for the next draws, copied into the frame's arena now
   (each draw of a man takes its own); the vertex program reads it by its address (VkPush.p2). */
static void vkg_prog_bones(GfxProg *p, const float *rows, int n) {
    VkSpan sp;
    if (!p || p->mod || !p->key.skin || !rows || n <= 0) return;
    if (n > GFX_SKIN_BONES) n = GFX_SKIN_BONES;
    sp = vk_arena((VkDeviceSize)n * 48u, 16);
    if (!sp.map) {
        p->bones_addr = 0;
        return;
    }
    memcpy(sp.map, rows, (size_t)n * 48u);
    p->bones_addr = sp.addr;
    p->bones_epoch = vk_arena_epoch;
}

static void vkg_prog_unbind(int was_used) {
    (void)was_used;
    S.prog = 0;
    memset(S.unit, 0, sizeof(S.unit));
    memset(S.bias, 0, sizeof(S.bias));
    memset(S.addr, 0, sizeof(S.addr));
}

/* ---- draws ---- */

/* A texture handle as the word a draw pushes: its place, its sampler (with the level bias of the stage it is read
   for, spec_materiaux_textures 5, and the addressing of its GFX block's SamplerState, addr: gfx.h). cube: the unit
   reads a cube map. */
static uint32_t tex_word_addr(unsigned tex, int cube, float bias, unsigned addr) {
    int i = vk_tex_index(tex);
    if (i < 0 || vk_tex[i].cube != cube) {
        i = vk_tex_index(cube ? vk_tex_black_cube() : vk_tex_default(GFX_MAP_WHITE));
        if (i < 0) return 0;
    }
    if (vk_tex[i].cube) return VK_TEX_WORD(i, vk_tex_sampler_addr(14, bias, addr));
    return VK_TEX_WORD(i, vk_tex_sampler_addr(VK_SAMPLER(vk_tex[i].repeat, vk_tex[i].mode), bias, addr));
}

static uint32_t tex_word(unsigned tex, int cube, float bias) {
    return tex_word_addr(tex, cube, bias, 0);
}

static VkCompareOp cmp_op(int f) {
    static const VkCompareOp k[8] = {VK_COMPARE_OP_NEVER, VK_COMPARE_OP_LESS, VK_COMPARE_OP_EQUAL, VK_COMPARE_OP_LESS_OR_EQUAL,
                                     VK_COMPARE_OP_GREATER, VK_COMPARE_OP_NOT_EQUAL, VK_COMPARE_OP_GREATER_OR_EQUAL, VK_COMPARE_OP_ALWAYS};
    return k[(unsigned)f & 7u];
}

static void set_dynamic(void) {
    float r[4];
    VkViewport vp;
    VkRect2D sc;
    int has_depth = g_t[F.cur].depth != 0;
    int dtest = has_depth && S.st.depth_test, dwrite = has_depth && S.st.depth_test && S.st.depth_write;
    int front = (F.cur == 0 ? S.front_ccw : !S.front_ccw) ^ S.front_flip;
    map_rect(S.vp[0], S.vp[1], S.vp[2], S.vp[3], r);
    vp.x = r[0];
    vp.width = r[2];
    if (F.cur == 0) {
        /* the screen: OpenGL's y upwards (a negative height) */
        vp.y = r[1] + r[3];
        vp.height = -r[3];
    } else {
        vp.y = r[1];
        vp.height = r[3];
    }
    vp.minDepth = 0.0f;
    vp.maxDepth = 1.0f;
    if (vp.width < 1.0f) vp.width = 1.0f;
    if (vp.height == 0.0f) vp.height = 1.0f;
    if (!C.vp_set || memcmp(&vp, &C.vp, sizeof(vp)) != 0) {
        rc_cmd(RC_VP, &vp, sizeof(vp));
        C.vp = vp;
        C.vp_set = 1;
    }
    sc = scissor_rect();
    if (!C.sc_set || memcmp(&sc, &C.sc, sizeof(sc)) != 0) {
        rc_cmd(RC_SC, &sc, sizeof(sc));
        C.sc = sc;
        C.sc_set = 1;
    }
    if (C.cull != S.st.cull) {
        int v = S.st.cull != 0;
        rc_cmd(RC_CULL, &v, sizeof(v));
        C.cull = S.st.cull;
    }
    if (C.front != front) {
        int v = front != 0;
        rc_cmd(RC_FRONT, &v, sizeof(v));
        C.front = front;
    }
    if (C.dtest != dtest) {
        rc_cmd(RC_DTEST, &dtest, sizeof(dtest));
        C.dtest = dtest;
    }
    if (C.dwrite != dwrite) {
        rc_cmd(RC_DWRITE, &dwrite, sizeof(dwrite));
        C.dwrite = dwrite;
    }
    if (C.dfunc != S.st.depth_func) {
        int v = (int)cmp_op(S.st.depth_func);
        rc_cmd(RC_DFUNC, &v, sizeof(v));
        C.dfunc = S.st.depth_func;
    }
    if (C.bias_on != (S.st.bias > 0)) {
        int v = S.st.bias > 0;
        rc_cmd(RC_BIASON, &v, sizeof(v));
        C.bias_on = S.st.bias > 0;
    }
    if (S.st.bias > 0 && C.bias != S.st.bias) {
        /* glPolygonOffset(-bias, -bias): towards the eye */
        float v = -(float)S.st.bias;
        rc_cmd(RC_BIAS, &v, sizeof(v));
        C.bias = S.st.bias;
    }
}

static void push(const VkPush *pc) {
    RcPush q;
    q.layout = vk_prog_layout();
    q.pc = *pc;
    rc_cmd(RC_PUSH, &q, sizeof(q));
}

/* ---- the diagnostic option Checkpoints (rfpc.ini, off by default; VK_NV_device_diagnostic_checkpoints) ----
   Each draw, copy of the screen and frame's end gets a mark in its command buffer, and the CPU keeps what the last
   CK_RING marks stand for (the frame, the pass, its target, the pipeline's program, the push block). At a loss the
   marks the GPU reached last (at the top and the bottom of its pipeline) name the work it was doing (vk_core_lost). A
   tool of the port to find the cause of a loss; without the option nothing of it is made or recorded. */
typedef struct CkMark {
    unsigned frame;
    uint16_t pass, target, prog;
    uint8_t kind, mod, skin, sky, proj, shadow, light;
    int id;
    VkPush pc;
    /* the common code's label (gfx_mark): the object, its car (gfx.h's value + 3: 0 never labelled); the session's
       clock of the frame (gfx_mark_clock) */
    char what[24];
    int car;
    float clock;
    /* the places of the table the draw reads (its push block's maps, its views' block's: the clouds' map, the last
       frame's copies, the water's maps): their writes' count at the draw (gen), compared at the submission and once
       done; badmap: a word that named a place without a texture of its kind, or a sampler not made, at the draw */
    int8_t cube_unit;
    uint8_t badmap, mod_cube; /* mod_cube: a mod's draw, the units of its set that hold a cube map */
    uint8_t nview;            /* the views' block's words it reads (view[], as written there) */
    uint32_t view[8];
    uint32_t gen;
} CkMark;
static struct {
    CkMark *ring;
    uint64_t seq;
    char what[24];
    int car;
    float clock;
    /* each slot's last frame: its first and last marks (the addresses it pushed checked again once its fence is
       waited), the counts of the checks */
    uint64_t first[VK_FRAMES], last[VK_FRAMES];
    unsigned frame[VK_FRAMES];
    uint64_t checked, bad;
} CK;

static void checkpoint_line(const char *what, uint64_t seq);

/* The texture words a mark's draw reads (n of them in w, cube[] whether each names a cube map): its push block's (a
   program's eight, a mod's set's eight; the basic program's and a 2D draw's first; a cascade's first when its material
   is tested, else none) and those of the views' block its frame's block points to (taken at the draw: the clouds' map
   when read, the last frame's copies when the reflections are on, the water's maps when the puddles or the roofs
   are). */
static int mark_words(const CkMark *m, uint32_t w[16], uint8_t cube[16]) {
    int n = 0, k, basic = (m->prog & 0x8000) != 0, depth = (m->prog & VK_DEPTH_PROG) != 0 && !basic;
    int units = m->kind == CK_MOD || (m->kind == CK_DRAW && !basic && !depth) ? 8 : depth && !(m->prog & VK_DEPTH_TESTED) ? 0 : 1;
    for (k = 0; k < units; k++) {
        w[n] = m->pc.tex[k];
        cube[n++] = (uint8_t)(m->kind == CK_MOD ? (m->mod_cube >> k) & 1u : k == m->cube_unit);
    }
    for (k = 0; k < m->nview && k < 8; k++) w[n] = m->view[k], cube[n++] = 0;
    return n;
}

/* Their places' writes, as one number; *bad: a word naming a place without a texture of its kind or a sampler not
   made (the table's defaults read in their place). */
static uint32_t mark_gen(const CkMark *m, int *bad) {
    uint32_t w[16], h = 2166136261u;
    uint8_t cube[16];
    int n = mark_words(m, w, cube), k;
    for (k = 0; k < n; k++) {
        int place = (int)(w[k] & 0xFFFFFu), smp = (int)(w[k] >> 20);
        if (bad && (!vk_tex_live(place, cube[k]) || smp >= vk_tex_samplers())) *bad = 1;
        h = (h ^ (uint32_t)place) * 16777619u;
        h = (h ^ vk_tex_gen(place)) * 16777619u;
    }
    return h;
}

/* The addresses a mark's draw pushed, and the views' block its frame's block points to, inside this slot's arena
   (when: "recorded", at the frame's submission; "done", once the slot's fence is waited, before its arena is reset: a
   block written over while the GPU could read it). Writes each address that is not, 20 at most a run. */
static void checkpoints_verify(const char *when, int slot, uint64_t first, uint64_t last, unsigned frame) {
    uint64_t seq;
    if (!CK.ring || !first || last < first || CK.seq - first >= CK_RING) return;
    for (seq = first; seq <= last; seq++) {
        CkMark *m = &CK.ring[seq % CK_RING];
        const uint8_t *fp;
        int basic, depth, bad = 0;
        if (m->frame != frame || (m->kind != CK_DRAW && m->kind != CK_CASCADE && m->kind != CK_2D && m->kind != CK_MOD)) continue;
        basic = (m->prog & 0x8000) != 0;
        depth = (m->prog & VK_DEPTH_PROG) != 0 && !basic;
        if (m->kind != CK_MOD) {
            /* a mod's draw pushes nothing: its set holds its registers' block and its maps (their places checked below) */
            fp = vk_arena_find(slot, m->pc.p0, basic ? 160 : 176);
            if (!fp) bad |= 1;
            if (!basic && !depth) {
                uint64_t sh;
                if (!vk_arena_find(slot, m->pc.p1, 80)) bad |= 2;
                if (fp) {
                    memcpy(&sh, fp + 160, 8);
                    if (!vk_arena_find(slot, (VkDeviceAddress)sh, SUN_BLOCK)) bad |= 4;
                }
            }
            if (m->skin && !vk_arena_find(slot, m->pc.p2, 48)) bad |= 8;
        }
        /* the table's places it reads: named at the draw, not written again since (given back, written for another
           texture) while the frame could read them */
        if (m->badmap) bad |= 16;
        if (mark_gen(m, 0) != m->gen) bad |= 32;
        m->badmap = 0; /* said once */
        CK.checked++;
        if (bad) {
            CK.bad++;
            if (CK.bad <= 40) {
                char what[160];
                snprintf(what, sizeof(what), "%s: %s%s%s%s%s%s", when, bad & 1 ? "p0 outside the arena " : "", bad & 2 ? "p1 outside the arena " : "",
                         bad & 4 ? "sh outside the arena " : "", bad & 8 ? "p2 outside the arena " : "",
                         bad & 16 ? "a map's place without its texture or a sampler not made, at the draw " : "",
                         bad & 32 ? "a map's place written again while the frame could read it" : "");
                checkpoint_line(what, seq);
            }
        }
    }
}

static void checkpoints_slot(int opening, int slot) {
    if (!VC.checkpoints || !CK.ring) return;
    if (opening == 2) {
        pc_log("vulkan: checkpoints: %llu marks; the draws' addresses and maps' places checked %llu times (at the submission and once done), "
               "wrong %llu (a block outside the arena, a place not written or written again)",
               (unsigned long long)CK.seq, (unsigned long long)CK.checked, (unsigned long long)CK.bad);
        return;
    }
    if (opening == 3) {
        /* at a loss: each slot's last frame as its arena holds it now (the GPU may not have ended it) */
        int s;
        for (s = 0; s < VK_FRAMES; s++) checkpoints_verify("at the loss", s, CK.first[s], CK.last[s], CK.frame[s]);
        return;
    }
    if (opening) {
        /* (after a loss its frames were checked at the loss) */
        if (!VC.lost) checkpoints_verify("done", slot, CK.first[slot], CK.last[slot], CK.frame[slot]);
        CK.first[slot] = CK.seq + 1;
        CK.last[slot] = 0;
        return;
    }
    CK.last[slot] = CK.seq;
    CK.frame[slot] = F.frame;
    checkpoints_verify("recorded", slot, CK.first[slot], CK.last[slot], F.frame);
}

static void checkpoint(int kind, unsigned prog, const GfxProg *p, const VkPush *pc, VkCommandBuffer direct) {
    CkMark *m;
    uint64_t seq;
    if (!VC.checkpoints) return;
    if (!CK.ring) {
        CK.ring = calloc(CK_RING, sizeof(CkMark));
        if (!CK.ring) return;
    }
    seq = ++CK.seq;
    m = &CK.ring[seq % CK_RING];
    memset(m, 0, sizeof(*m));
    m->frame = F.frame;
    m->pass = (uint16_t)R.ord;
    m->target = (uint16_t)F.cur;
    m->prog = (uint16_t)prog;
    m->kind = (uint8_t)kind;
    if (p) {
        m->id = p->id;
        m->mod = (uint8_t)p->mod;
        m->skin = p->key.skin;
        m->sky = p->key.f.sky;
        m->proj = p->key.f.proj;
        m->shadow = p->key.f.shadow;
        m->light = p->key.f.light;
    }
    m->cube_unit = (int8_t)(p ? p->cube_unit : -1);
    if (pc) m->pc = *pc;
    if (kind == CK_MOD && p) {
        /* a mod's draw: its set, its registers' places in the arena's buffer (vertex, pixel), the places of the maps its
           set holds (vk_hlsl_set: a unit with no texture of its kind holds the default) */
        int s;
        m->pc.p0 = (uint64_t)(uintptr_t)p->set;
        m->pc.p1 = (uint64_t)p->vregs_off | (uint64_t)p->pregs_off << 32;
        for (s = 0; s < 8; s++) {
            int i = vk_tex_index(p->set_tex[s]), cube = p->cube_sampler[s] != 0;
            if (i < 0 || vk_tex[i].cube != cube) i = vk_tex_index(cube ? vk_tex_black_cube() : vk_tex_default(GFX_MAP_WHITE));
            m->pc.tex[s] = i < 0 ? 0u : (uint32_t)i;
            if (cube) m->mod_cube |= (uint8_t)(1u << s);
        }
    }
    memcpy(m->what, CK.what, sizeof(m->what));
    m->car = CK.car;
    m->clock = CK.clock;
    if (kind == CK_DRAW && pc && p && !(prog & 0x8000) && !(prog & VK_DEPTH_PROG) && SUN.addr && SUN.epoch == vk_arena_epoch &&
        p->fp_sun == SUN.addr) {
        /* the views' block its frame's block points to (the block of no shadow names none) */
        m->nview = (uint8_t)SUN.nwords;
        memcpy(m->view, SUN.words, sizeof(m->view));
    }
    if (pc || (kind == CK_MOD && p)) {
        /* the table's places it reads, as they stand at the draw */
        int bad = 0;
        m->gen = mark_gen(m, &bad);
        m->badmap = (uint8_t)bad;
    }
    if (direct) vk_cmd_checkpoint(direct, (const void *)(uintptr_t)seq);
    else rc_cmd(RC_CHECK, &seq, sizeof(seq));
}

static void vkg_mark(const char *what, int car) {
    if (!VC.checkpoints) return;
    if (what) snprintf(CK.what, sizeof(CK.what), "%s", what);
    else CK.what[0] = 0;
    CK.car = car + 3;
}

static void vkg_mark_clock(float seconds) {
    if (VC.checkpoints) CK.clock = seconds;
}

/* The devices made again so far: each one cleared every render target (device_remake). */
static unsigned vkg_targets_epoch(void) {
    return VC.remade;
}

/* A texture word's file (the name it was made from, vk_tex_name), or its place. */
static void ck_tex(char *out, size_t cap, uint32_t w) {
    const char *n = vk_tex_name((int)(w & 0xFFFFFu));
    if (n && n[0]) snprintf(out, cap, "%s", n);
    else snprintf(out, cap, "#%u", (unsigned)(w & 0xFFFFFu));
}

static void checkpoint_line(const char *what, uint64_t seq) {
    static const char *const kinds[] = {"draw", "cascade draw", "2D draw", "screen copy", "depth copy", "frame end", "mod draw"};
    const CkMark *m;
    char car[24], t0[40], t1[40], t2[40];
    if (!seq || seq > CK.seq || CK.seq - seq >= CK_RING) {
        pc_log("vulkan: checkpoint %s #%llu (no longer kept)", what, (unsigned long long)seq);
        return;
    }
    m = &CK.ring[seq % CK_RING];
    if (m->car == 3) snprintf(car, sizeof(car), "the player's car");
    else if (m->car > 3) snprintf(car, sizeof(car), "AI car %d", m->car - 4);
    else if (m->car == 1) snprintf(car, sizeof(car), "the safety car");
    else snprintf(car, sizeof(car), "no car");
    ck_tex(t0, sizeof(t0), m->pc.tex[0]);
    ck_tex(t1, sizeof(t1), m->pc.tex[1]);
    ck_tex(t2, sizeof(t2), m->pc.tex[2]);
    pc_log("vulkan: checkpoint %s #%llu: session clock %.2f s, frame %u, pass %u, target %u, %s of \"%s\" (%s), pipeline's program 0x%04x "
           "(program %d%s%s, sky %u, proj %u, shadow %u, light %u), maps %s %s %s; %s p0 0x%llx p1 0x%llx p2 0x%llx tex %08x %08x %08x %08x "
           "%08x %08x %08x %08x",
           what, (unsigned long long)seq, (double)m->clock, m->frame, m->pass, m->target, m->kind < 7 ? kinds[m->kind] : "?", m->what, car, m->prog,
           m->id, m->mod ? ", a mod's" : "", m->skin ? ", skin" : "", m->sky, m->proj, m->shadow, m->light, t0, t1, t2,
           m->kind == CK_MOD ? "its set (p0), its registers' places (p1: the vertex's, the pixel's << 32), its maps' places" : "push",
           (unsigned long long)m->pc.p0, (unsigned long long)m->pc.p1, (unsigned long long)m->pc.p2, m->pc.tex[0], m->pc.tex[1], m->pc.tex[2],
           m->pc.tex[3], m->pc.tex[4], m->pc.tex[5], m->pc.tex[6], m->pc.tex[7]);
}

void vk_frame_checkpoints(void) {
    VkCheckpointDataNV d[16];
    uint32_t n = 16, i;
    uint64_t lo = 0, hi = 0, k;
    if (!VC.checkpoints || !vk_checkpoint_data || !CK.ring || !VC.queue) return;
    for (i = 0; i < 16; i++) {
        memset(&d[i], 0, sizeof(d[i]));
        d[i].sType = VK_STRUCTURE_TYPE_CHECKPOINT_DATA_NV;
    }
    vk_checkpoint_data(VC.queue, &n, d);
    pc_log("vulkan: checkpoints: %u reached, %llu marks recorded; draws' addresses and maps' places checked %llu, wrong %llu", n,
           (unsigned long long)CK.seq, (unsigned long long)CK.checked, (unsigned long long)CK.bad);
    for (i = 0; i < n && i < 16; i++) {
        uint64_t seq = (uint64_t)(uintptr_t)d[i].pCheckpointMarker;
        /* a mark precedes its draw: at the top, its draw begun; at the bottom, the work before it done (its own draw may
           not be) */
        const char *stage = d[i].stage == VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT      ? "reached at the top (its draw begun)"
                            : d[i].stage == VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT ? "passed at the bottom (the work before it done)"
                                                                                 : "at a stage";
        checkpoint_line(stage, seq);
        if (!lo || seq < lo) lo = seq;
        if (seq > hi) hi = seq;
    }
    /* the work from the last mark passed at the bottom to the last reached at the top (in flight at the loss, their own
       draws included): all of it (2,048 marks at most between them, a frame's draws) */
    if (lo && hi > lo)
        pc_log("vulkan: checkpoints: %llu draws in flight (those of the marks #%llu to #%llu)", (unsigned long long)(hi - lo + 1),
               (unsigned long long)lo, (unsigned long long)hi);
    if (lo && CK.seq - lo < CK_RING) {
        /* the maps the views' block named for the draw of the last mark passed at the bottom (taken at that draw) */
        const CkMark *m = &CK.ring[lo % CK_RING];
        uint32_t w[16];
        uint8_t cube[16];
        char names[5][40];
        int n = mark_words(m, w, cube), k2;
        for (k2 = 8; k2 < n && k2 < 13; k2++) ck_tex(names[k2 - 8], sizeof(names[0]), w[k2]);
        if (n > 8)
            pc_log("vulkan: checkpoints: the views' block of #%llu names %d maps: %s %s %s %s %s (words %08x %08x %08x %08x %08x)",
                   (unsigned long long)lo, n - 8, names[0], n > 9 ? names[1] : "", n > 10 ? names[2] : "", n > 11 ? names[3] : "",
                   n > 12 ? names[4] : "", w[8], n > 9 ? w[9] : 0u, n > 10 ? w[10] : 0u, n > 11 ? w[11] : 0u, n > 12 ? w[12] : 0u);
    }
    for (k = lo + 1; lo && k < hi && k <= lo + 2048; k++) checkpoint_line("in flight", k);
    /* the frames in flight checked again as their arenas hold them at the loss */
    checkpoints_slot(3, 0);
}

static void bind_vertices(VkBuffer buf, VkDeviceSize off, VkDeviceSize stride) {
    if (C.vb != buf || C.vb_off != off || C.vb_stride != stride) {
        RcBuf b;
        b.buf = buf, b.off = off, b.stride = stride;
        rc_cmd(RC_VB, &b, sizeof(b));
        C.vb = buf;
        C.vb_off = off;
        C.vb_stride = stride;
    }
}

static void bind_indices(VkBuffer buf, VkDeviceSize off) {
    if (C.ib != buf || C.ib_off != off) {
        RcBuf b;
        b.buf = buf, b.off = off, b.stride = 0;
        rc_cmd(RC_IB, &b, sizeof(b));
        C.ib = buf;
        C.ib_off = off;
    }
}

/* The pipeline of a draw bound, and the bindless table with it (a mod's draw binds its own set 0 instead). 0 when the
   pipeline cannot be made: the draw is left out. */
static int bind_pipeline(const VkPipeKey *key, VkPipelineLayout layout) {
    VkPipeline pipe = vk_pipeline(key);
    if (!pipe) return 0;
    if (C.pipe != pipe) {
        rc_cmd(RC_PIPE, &pipe, sizeof(pipe));
        C.pipe = pipe;
        vk_stats.pipeline_binds++;
    }
    if (C.layout != layout) {
        C.layout = layout;
        C.set_bound = 0;
        C.mod_set = 0;
    }
    if (!C.set_bound && layout == vk_prog_layout()) {
        RcSet s;
        memset(&s, 0, sizeof(s));
        s.layout = layout;
        s.set = vk_tex_set();
        rc_cmd(RC_SET, &s, sizeof(s));
        C.set_bound = 1;
    }
    return 1;
}

static void key_init(VkPipeKey *k, int prog) {
    memset(k, 0, sizeof(*k));
    k->prog = (uint16_t)prog;
    k->blend = S.st.blend;
    k->src = S.st.blend ? S.st.src : 0;
    k->dst = S.st.blend ? S.st.dst : 0;
    k->depth = g_t[F.cur].depth != 0;
    k->samples = (uint8_t)(g_t[F.cur].samples > 1 ? g_t[F.cur].samples : 1);
    k->fmt = (uint8_t)g_t[F.cur].fmt;
}

static void key_attr(VkPipeKey *k, int loc, int fmt, size_t off) {
    VkAttr *a = &k->attr[k->nattr++];
    a->loc = (uint8_t)loc;
    a->fmt = (uint8_t)fmt;
    a->off = (uint16_t)(off > 4095 ? 4095 : off);
}

/* The vertex of a game's program from its layout: the attributes its vertex shader reads, from the bound buffer. */
static int prog_vertices(GfxProg *p, VkPipeKey *k, VkBuffer *buf, VkDeviceSize *off, VkDeviceSize *stride) {
    const GfxLayout *l = &p->layout;
    size_t base;
    int a;
    unsigned want = 0;
    if (!p->layout_set || !buf_storage(S.vbuf, buf, off)) return 0;
    base = l->off[0];
    *off += base;
    *stride = (VkDeviceSize)l->stride;
    if (p->mod) {
        for (a = 0; a < 9; a++) {
            if (p->vs_loc[a] >= 0) want |= 1u << a;
        }
        /* inputs the port has no array for: the position's bytes */
        for (a = 0; a < p->n_extra; a++) key_attr(k, p->vs_extra[a], VK_FMT_F3, 0);
    } else {
        want = 7u;
        for (a = 0; a < p->key.uv_sets && a < 4; a++) want |= 1u << (3 + a);
        if (p->key.tangents) want |= (1u << 7) | (1u << 8);
        /* a program with skin: the joints and their weights (locations 9 and 10, 4 bytes read normalized) */
        if (p->key.skin) want |= (1u << 9) | (1u << 10);
    }
    for (a = 0; a < GFX_LAYOUT_ARRAYS; a++) {
        int fmt, loc;
        size_t rel;
        if (!(want & (1u << a))) continue;
        loc = p->mod ? p->vs_loc[a] : a;
        if (a == 2 || a >= 9) fmt = VK_FMT_UNORM4;
        else if (a == 1 || a >= 7) fmt = l->packed ? VK_FMT_SNORM4 : VK_FMT_F3;
        else if (a == 0) fmt = VK_FMT_F3;
        else fmt = VK_FMT_F2;
        /* an array the mesh lacks reads the position's bytes (the program does not use it) */
        rel = (l->present & (1u << a)) && l->off[a] >= base ? l->off[a] - base : 0;
        if ((l->present & (1u << a)) == 0) fmt = a == 2 || a >= 9 ? VK_FMT_UNORM4 : a == 0 || a == 1 || a >= 7 ? VK_FMT_F3 : VK_FMT_F2;
        key_attr(k, loc, fmt, rel);
    }
    return 1;
}

/* The basic program's vertex: a pipeline variant and its attributes, from the bound buffer or client memory (count:
   the vertices the draw reaches). */
static int basic_vertices(VkPipeKey *k, int count, VkBuffer *buf, VkDeviceSize *off, VkDeviceSize *stride) {
    int variant = 0;
    if (S.arrays & GFX_ARR_NRM) variant |= VK_BASIC_NRM;
    if (S.arrays & GFX_ARR_UV) variant |= VK_BASIC_UV;
    if (!(S.arrays & GFX_ARR_POS)) return 0;
    if (S.client || !S.vbuf) {
        /* client memory (the shadow and headlight quads): position and uv copied into the frame's arena */
        VkSpan sp;
        int v;
        if (!S.client || !S.cl_xyz || count <= 0) return 0;
        sp = vk_arena((VkDeviceSize)count * 20u, 16);
        if (!sp.map) return 0;
        for (v = 0; v < count; v++) {
            float *d = (float *)(sp.map + (size_t)v * 20);
            d[0] = S.cl_xyz[v * 3];
            d[1] = S.cl_xyz[v * 3 + 1];
            d[2] = S.cl_xyz[v * 3 + 2];
            d[3] = S.cl_uv && (S.arrays & GFX_ARR_UV) ? S.cl_uv[v * 2] : 0.0f;
            d[4] = S.cl_uv && (S.arrays & GFX_ARR_UV) ? S.cl_uv[v * 2 + 1] : 0.0f;
        }
        variant &= ~VK_BASIC_NRM;
        key_init(k, 0x8000 | variant);
        key_attr(k, 0, VK_FMT_F3, 0);
        if (variant & VK_BASIC_UV) key_attr(k, 3, VK_FMT_F2, 12);
        *buf = sp.buffer;
        *off = sp.offset;
        *stride = 20;
        return 1;
    } else {
        size_t base = S.pos_off;
        if (!buf_storage(S.vbuf, buf, off)) return 0;
        if ((variant & VK_BASIC_NRM) && (size_t)S.nrm_off < base) base = (size_t)S.nrm_off;
        if ((variant & VK_BASIC_UV) && (size_t)S.uv_off < base) base = (size_t)S.uv_off;
        key_init(k, 0x8000 | variant);
        key_attr(k, 0, S.pos_dims == 2 ? VK_FMT_F2 : VK_FMT_F3, S.pos_off - base);
        if (variant & VK_BASIC_NRM) key_attr(k, 1, VK_FMT_F3, (size_t)S.nrm_off - base);
        if (variant & VK_BASIC_UV) key_attr(k, 3, VK_FMT_F2, (size_t)S.uv_off - base);
        *off += base;
        *stride = (VkDeviceSize)S.stride;
        return 1;
    }
}

static int vkg_sun_shadow_make(int side, int n) {
    if (n > GFX_SUN_CASCADES) n = GFX_SUN_CASCADES;
    if (n < 1 || side < 16 || !vk_live()) return 0;
    if (SUN.image && SUN.side == side && SUN.n == n) return 1;
    if (SUN.image) {
        vkDeviceWaitIdle(VC.device);
        sun_images_free();
    }
    SUN.side = side;
    SUN.n = n;
    if (!sun_images()) {
        pc_log("vulkan: no memory for the sun's cascades (%d of %d x %d)", n, side, side);
        SUN.side = SUN.n = 0;
        return 0;
    }
    pc_log("vulkan: the sun's cascades: %d of %d x %d, 32-bit depth (%.0f MiB), depth clamp %s", n, side, side,
           (double)side * side * 4.0 * n / 1048576.0, VC.depth_clamp ? "on" : "off");
    return 1;
}

static int vkg_sun_cascade_begin(int k, const float proj[16], int keep) {
    VkCommandBuffer cb;
    VkRenderingInfo ri;
    VkRenderingAttachmentInfo da;
    VkViewport vp;
    VkRect2D sc;
    VkSpan sp;
    if (!SUN.image || k < 0 || k >= SUN.n || SUN.pass || !vk_live()) return 0;
    rendering_end();
    cb = cmd_draw();
    if (!cb) return 0;
    /* What the layer holds is kept when asked and when its last pass drew it (not made again since). */
    keep = keep && SUN.held[k];
    SUN.held[k] = 0;
    /* The cascade's frame block: its projection (the depth programs read P only). */
    sp = vk_arena(176, 16);
    if (!sp.map) return 0;
    memset(sp.map, 0, 176);
    memcpy(sp.map, proj, 64);
    SUN.fp = sp.addr;
    /* The "perf" lines' zone of this cascade, to the pass's end. */
    SUN.zone_was = vkg_gpu_zone(GFX_ZONE_CASCADE0 + k);
    /* Its layer: from the reads of the frames before to the depth written. */
    sun_barrier(cb, k, 1, SUN.layout[k], VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                VK_ACCESS_2_SHADER_SAMPLED_READ_BIT, VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);
    SUN.layout[k] = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
    memset(&da, 0, sizeof(da));
    da.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    da.imageView = SUN.layer_view[k];
    da.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
    da.loadOp = keep ? VK_ATTACHMENT_LOAD_OP_LOAD : VK_ATTACHMENT_LOAD_OP_CLEAR;
    da.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    da.clearValue.depthStencil.depth = 1.0f;
    memset(&ri, 0, sizeof(ri));
    ri.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
    ri.renderArea.extent.width = ri.renderArea.extent.height = (uint32_t)SUN.side;
    ri.layerCount = 1;
    ri.pDepthAttachment = &da;
    vkCmdBeginRendering(cb, &ri);
    cmd_forget();
    /* The whole layer, both faces, the depth tested "<=" and written, a slope-scaled bias. */
    vp.x = vp.y = 0.0f;
    vp.width = vp.height = (float)SUN.side;
    vp.minDepth = 0.0f;
    vp.maxDepth = 1.0f;
    vkCmdSetViewport(cb, 0, 1, &vp);
    sc.offset.x = sc.offset.y = 0;
    sc.extent.width = sc.extent.height = (uint32_t)SUN.side;
    vkCmdSetScissor(cb, 0, 1, &sc);
    vkCmdSetCullMode(cb, VK_CULL_MODE_NONE);
    vkCmdSetFrontFace(cb, VK_FRONT_FACE_COUNTER_CLOCKWISE);
    vkCmdSetDepthTestEnable(cb, VK_TRUE);
    vkCmdSetDepthWriteEnable(cb, VK_TRUE);
    vkCmdSetDepthCompareOp(cb, VK_COMPARE_OP_LESS_OR_EQUAL);
    vkCmdSetDepthBiasEnable(cb, VK_TRUE);
    vkCmdSetDepthBias(cb, 1.0f, 0.0f, 1.75f);
    SUN.saved_cur = F.cur;
    SUN.pass = k + 1;
    SUN.passes++;
    return keep;
}

/* In a cascade's pass: rectangles of its layer cleared to the far depth (game/gfx.h gfx_sun_cascade_clear). */
static void vkg_sun_cascade_clear(const int *rects, int n) {
    VkClearAttachment a;
    VkClearRect cr[16];
    int i, m = 0;
    if (SUN.pass <= 0 || !vk_live() || !F.draw || n <= 0) return;
    memset(&a, 0, sizeof(a));
    a.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
    a.clearValue.depthStencil.depth = 1.0f;
    for (i = 0; i < n; i++) {
        const int *q = rects + 4 * i;
        int x0 = q[0] < 0 ? 0 : q[0], y0 = q[1] < 0 ? 0 : q[1], x1 = q[2] > SUN.side ? SUN.side : q[2], y1 = q[3] > SUN.side ? SUN.side : q[3];
        if (x1 <= x0 || y1 <= y0) continue;
        memset(&cr[m], 0, sizeof(cr[m]));
        cr[m].rect.offset.x = x0;
        cr[m].rect.offset.y = y0;
        cr[m].rect.extent.width = (uint32_t)(x1 - x0);
        cr[m].rect.extent.height = (uint32_t)(y1 - y0);
        cr[m].layerCount = 1;
        if (++m == 16) {
            vkCmdClearAttachments(F.draw, 1, &a, (uint32_t)m, cr);
            m = 0;
        }
    }
    if (m) vkCmdClearAttachments(F.draw, 1, &a, (uint32_t)m, cr);
}

/* In a cascade's pass: the draws that follow kept in a rectangle of its layer, or in all of it (rect 0). */
static void vkg_sun_cascade_scissor(const int *rect) {
    VkRect2D sc;
    if (SUN.pass <= 0 || !vk_live() || !F.draw) return;
    sc.offset.x = sc.offset.y = 0;
    sc.extent.width = sc.extent.height = (uint32_t)SUN.side;
    if (rect) {
        int x0 = rect[0] < 0 ? 0 : rect[0], y0 = rect[1] < 0 ? 0 : rect[1], x1 = rect[2] > SUN.side ? SUN.side : rect[2],
            y1 = rect[3] > SUN.side ? SUN.side : rect[3];
        sc.offset.x = x0;
        sc.offset.y = y0;
        sc.extent.width = (uint32_t)(x1 > x0 ? x1 - x0 : 0);
        sc.extent.height = (uint32_t)(y1 > y0 ? y1 - y0 : 0);
    }
    vkCmdSetScissor(F.draw, 0, 1, &sc);
}

static void vkg_sun_cascade_end(void) {
    int k = SUN.pass - 1;
    /* (not the cars' cover map's pass, SUN.pass -1: vkg_car_cover_end) */
    if (SUN.pass <= 0) return;
    SUN.pass = 0;
    if (!vk_live() || !F.draw) {
        vkg_gpu_zone(SUN.zone_was);
        return;
    }
    vkCmdEndRendering(F.draw);
    SUN.held[k] = 1;
    sun_barrier(F.draw, k, 1, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT, VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    SUN.layout[k] = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    F.cur = SUN.saved_cur;
    /* the state the next passes set again */
    cmd_forget();
    vkg_gpu_zone(SUN.zone_was);
}

/* ---- the cars' cover maps (game/gfx.h gfx_car_cover_*; ~Rain Car Shelter) ----
   GFX_COVER_MAPS 32-bit float depth images of the cascades' format (their depth programs draw into them), each drawn in
   a pass of its own as a cascade is (on the frame's command buffer, depth only, cleared, every face, the depth clamped;
   SUN.pass -1 while it is open, so that the draws take the depth programs and nothing flushes in it) but without a
   bias; registered in the table, the programs read their depth as a value (texelFetch). COV is the map COVK (the one
   being made, opened or let go of). */
static struct CovMap {
    int side;
    VkImage image;
    VkImageView view;
    VkAlloc mem;
    unsigned tex;
    VkImageLayout layout;
} COVS[GFX_COVER_MAPS];
static int COVK;
#define COV COVS[COVK]

/* Let go of now (the device idle or lost, the end) or once the frames in flight are done (made again at another size). */
static void cover_free_k(int k, int now) {
    COVK = k;
    if (COV.tex) vk_tex_unregister(COV.tex);
    if (now) {
        if (VC.device) {
            if (COV.view) vkDestroyImageView(VC.device, COV.view, 0);
            if (COV.image) vkDestroyImage(VC.device, COV.image, 0);
        }
        vk_mem_free_now(&COV.mem);
    } else {
        if (COV.image) vk_later_image(COV.image, COV.view);
        if (COV.mem.page) vk_mem_free_later(&COV.mem);
    }
    memset(&COV, 0, sizeof(COV));
}

static void cover_free(int now) {
    int k;
    for (k = 0; k < GFX_COVER_MAPS; k++) cover_free_k(k, now);
    COVK = 0;
}

static int vkg_car_cover_make(int k, int side) {
    VkCommandBuffer cb;
    if (k < 0 || k >= GFX_COVER_MAPS || side < 16 || !vk_live()) return 0;
    COVK = k;
    if (COV.image && COV.side == side) return 1;
    if (COV.image) cover_free_k(k, 0);
    if (!image_make(side, side, VK_SUN_DEPTH_FORMAT,
                    VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_ASPECT_DEPTH_BIT, 1,
                    &COV.image, &COV.view, &COV.mem, "cars' cover map (COV)")) {
        pc_log("vulkan: no memory for the cars' cover map (%d x %d)", side, side);
        memset(&COV, 0, sizeof(COV));
        return 0;
    }
    COV.side = side;
    COV.tex = vk_tex_register(COV.image, COV.view, side, side, 0, 1);
    vk_tex_note(COV.tex, "(the cars' cover map)");
    if (!COV.tex) {
        cover_free_k(k, 0);
        return 0;
    }
    /* cleared to the far depth (nothing over any point) before any pass draws it */
    COV.layout = VK_IMAGE_LAYOUT_UNDEFINED;
    cb = vk_cmd_upload();
    if (cb) {
        VkClearDepthStencilValue dc;
        VkImageSubresourceRange r;
        memset(&r, 0, sizeof(r));
        r.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
        r.levelCount = 1;
        r.layerCount = 1;
        dc.depth = 1.0f;
        dc.stencil = 0;
        vk_barrier(cb, COV.image, VK_IMAGE_ASPECT_DEPTH_BIT, 1, 1, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_NONE, 0,
                   VK_PIPELINE_STAGE_2_CLEAR_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
        vkCmdClearDepthStencilImage(cb, COV.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &dc, 1, &r);
        vk_barrier(cb, COV.image, VK_IMAGE_ASPECT_DEPTH_BIT, 1, 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                   VK_PIPELINE_STAGE_2_CLEAR_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
        COV.layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    }
    pc_log("vulkan: the cars' cover map %d: %d x %d, 32-bit depth (%.0f MiB)", k, side, side, (double)side * side * 4.0 / 1048576.0);
    return 1;
}

static void vkg_car_cover_begin(int k, const float proj[16]) {
    VkCommandBuffer cb;
    VkRenderingInfo ri;
    VkRenderingAttachmentInfo da;
    VkViewport vp;
    VkRect2D sc;
    VkSpan sp;
    if (k < 0 || k >= GFX_COVER_MAPS || SUN.pass) return;
    COVK = k;
    if (!COV.image || !vk_live()) return;
    rendering_end();
    cb = cmd_draw();
    if (!cb) return;
    /* its frame block: the projection (the depth programs read P only) */
    sp = vk_arena(176, 16);
    if (!sp.map) return;
    memset(sp.map, 0, 176);
    memcpy(sp.map, proj, 64);
    SUN.fp = sp.addr;
    SUN.zone_was = vkg_gpu_zone(GFX_ZONE_COVER);
    vk_barrier(cb, COV.image, VK_IMAGE_ASPECT_DEPTH_BIT, 1, 1, COV.layout, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
               VK_ACCESS_2_SHADER_SAMPLED_READ_BIT, VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
               VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);
    COV.layout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
    memset(&da, 0, sizeof(da));
    da.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    da.imageView = COV.view;
    da.imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL;
    da.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    da.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    da.clearValue.depthStencil.depth = 1.0f;
    memset(&ri, 0, sizeof(ri));
    ri.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
    ri.renderArea.extent.width = ri.renderArea.extent.height = (uint32_t)COV.side;
    ri.layerCount = 1;
    ri.pDepthAttachment = &da;
    vkCmdBeginRendering(cb, &ri);
    cmd_forget();
    /* the whole map, every face, the depth tested "<=" and written, no bias: the highest surface over each texel */
    vp.x = vp.y = 0.0f;
    vp.width = vp.height = (float)COV.side;
    vp.minDepth = 0.0f;
    vp.maxDepth = 1.0f;
    vkCmdSetViewport(cb, 0, 1, &vp);
    sc.offset.x = sc.offset.y = 0;
    sc.extent.width = sc.extent.height = (uint32_t)COV.side;
    vkCmdSetScissor(cb, 0, 1, &sc);
    vkCmdSetCullMode(cb, VK_CULL_MODE_NONE);
    vkCmdSetFrontFace(cb, VK_FRONT_FACE_COUNTER_CLOCKWISE);
    vkCmdSetDepthTestEnable(cb, VK_TRUE);
    vkCmdSetDepthWriteEnable(cb, VK_TRUE);
    vkCmdSetDepthCompareOp(cb, VK_COMPARE_OP_LESS_OR_EQUAL);
    vkCmdSetDepthBiasEnable(cb, VK_FALSE);
    SUN.saved_cur = F.cur;
    SUN.pass = -1;
}

static void vkg_car_cover_end(void) {
    if (SUN.pass != -1) return;
    SUN.pass = 0;
    if (!vk_live() || !F.draw) {
        vkg_gpu_zone(SUN.zone_was);
        return;
    }
    vkCmdEndRendering(F.draw);
    vk_barrier(F.draw, COV.image, VK_IMAGE_ASPECT_DEPTH_BIT, 1, 1, VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
               VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT, VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
               VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    COV.layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    F.cur = SUN.saved_cur;
    /* the state the next passes set again */
    cmd_forget();
    vkg_gpu_zone(SUN.zone_was);
}

static void vkg_car_wet_pass(int on) {
    (void)on;
}

static unsigned vkg_car_cover_tex(int k) {
    return k >= 0 && k < GFX_COVER_MAPS && COVS[k].image ? COVS[k].tex : 0;
}

/* The block of no shadow (in this frame's arena). */
static VkDeviceAddress sun_off_block(void) {
    if (SUN.off_epoch != vk_arena_epoch || !SUN.off_addr || SUN.off_light != SUN.light_serial) {
        VkSpan sp = vk_arena(SUN_BLOCK, 16);
        if (!sp.map) return 0;
        memset(sp.map, 0, SUN_BLOCK);
        memcpy((float *)sp.map + SUN_LIGHT_AT, SUN.light, sizeof(SUN.light));
        SUN.off_addr = sp.addr;
        SUN.off_map = sp.map;
        SUN.off_epoch = vk_arena_epoch;
        SUN.off_light = SUN.light_serial;
    }
    return SUN.off_addr;
}

static void vkg_scene_light_set(const GfxSceneLight *l) {
    float v[28];
    int a;
    memset(v, 0, sizeof(v));
    if (l && l->on > 0.0f) {
        v[0] = l->on;
        memcpy(v + 1, l->sun, 12);
        for (a = 0; a < 6; a++) memcpy(v + 4 + 4 * a, l->cube[a], 16);
    }
    if (memcmp(v, SUN.light, sizeof(v)) != 0) {
        memcpy(SUN.light, v, sizeof(v));
        SUN.light_serial++;
    }
}

/* The views' block the programs' frame blocks point to now. */
static VkDeviceAddress sun_block(void) {
    if (SUN.addr && SUN.epoch == vk_arena_epoch) return SUN.addr;
    return sun_off_block();
}

static uint32_t tex_word(unsigned tex, int cube, float bias);

static void vkg_sun_shadow_set(const GfxSunShadow *s) {
    VkSpan sp;
    float *f;
    uint32_t *w;
    SUN.addr = 0;
    PRE.addr = 0;
    SUN.nwords = 0;
    SUN.cpu_epoch++;
    SUN.cpu_on = s != 0;
    if (s) SUN.cpu = *s;
    if (!s || !vk_live()) return;
    sp = vk_arena(SUN_BLOCK, 16);
    if (!sp.map) return;
    f = (float *)sp.map;
    memset(f, 0, SUN_BLOCK);
    memcpy(f, s->m, sizeof(s->m));
    memcpy(f + 80, s->radius, sizeof(s->radius));
    memcpy(f + 88, s->depth, sizeof(s->depth));
    memcpy(f + 96, s->k, 16);
    memcpy(f + 100, s->cloud, 64);
    memcpy(f + 116, s->cl, 16);
    w = (uint32_t *)(f + 120);
    if (!SUN.image) f[96] = 0.0f;
    if (s->cl[0] > 0.5f && s->cloud_tex) w[0] = tex_word(s->cloud_tex, 0, 0.0f);
    else f[116] = 0.0f;
    w[1] = (uint32_t)(SUN.side > 0 ? SUN.side : 1);
    w[2] = (uint32_t)SUN.n;
    memcpy(f + 124, s->wet, 16);
    memcpy(f + SUN_LIGHT_AT, SUN.light, sizeof(SUN.light));
    memcpy(f + 128, s->cam, 16);
    memcpy(f + 132, s->sunc, 16);
    memcpy(f + 136, s->iproj, 64);
    /* ~Wet Reflections, ~Puddles, the lamps (game/gfx.h): rp, rf, rv, pd, hw (the copies' words, the lamps' count),
       lp, lc, ld */
    memcpy(f + 152, s->reproj, 64);
    memcpy(f + 168, s->refl, 16);
    memcpy(f + 172, s->rview, 16);
    memcpy(f + 176, s->puddle, 16);
    if (s->refl[0] > 0.5f && s->hist_color && s->hist_depth) {
        w[60] = tex_word(s->hist_color, 0, 0.0f);
        w[61] = tex_word(s->hist_depth, 0, 0.0f);
    } else {
        f[168] = 0.0f;
    }
    /* ~Wet Mirror View (game/gfx.h): mr, mf, mt (its picture's and its depth's words) */
    memcpy(f + 412, s->mirror, 64);
    memcpy(f + 428, s->mref, 16);
    if (s->mref[0] > 0.5f && s->mirror_color && s->mirror_depth) {
        w[312] = tex_word(s->mirror_color, 0, 0.0f);
        w[313] = tex_word(s->mirror_depth, 0, 0.0f);
    } else {
        f[428] = 0.0f;
    }
    w[62] = (uint32_t)(s->lamps < 0 ? 0 : s->lamps > GFX_LAMPS ? GFX_LAMPS : s->lamps);
    memcpy(f + 184, s->lamp, sizeof(s->lamp));
    memcpy(f + 216, s->lampc, sizeof(s->lampc));
    memcpy(f + 248, s->lampd, sizeof(s->lampd));
    /* ~Puddles and ~Rain Shelter with ~Standing Water's map (game/gfx.h): wm, wm2, wr, ww (the table's and the
       atlas's words) */
    memcpy(f + 280, s->wmap, 16);
    memcpy(f + 284, s->wmap2, 16);
    memcpy(f + 288, s->wroof, 16);
    /* the smallest filter (sf); the pairs' second lamps (lq) */
    memcpy(f + 296, s->filt, 16);
    memcpy(f + 300, s->lamp2, sizeof(s->lamp2));
    /* ~Rain Car Shelter: the cars' cover maps (cv, cy, cw: its word; cv1, cy1, cw1; cv2, cy2, cw2) */
    _Static_assert(GFX_COVER_MAPS == 3, "the views' block holds three cover maps");
    {
        static const int at[GFX_COVER_MAPS] = {332, 352, 364};
        int k;
        for (k = 0; k < GFX_COVER_MAPS; k++) {
            memcpy(f + at[k], s->cover[k], 16);
            memcpy(f + at[k] + 4, s->cover_y[k], 16);
            if (s->cover[k][2] > 0.0f && s->cover_tex[k]) w[at[k] + 8 - 120] = tex_word(s->cover_tex[k], 0, 0.0f);
            else f[at[k] + 2] = 0.0f;
        }
    }
    /* ~Dry Line: the surface's atlas (ds, dw: its word), through the water's table */
    memcpy(f + 344, s->dry, 16);
    if (s->dry[0] > 0.5f && s->dry_tex && s->water_tex[0] && s->water_tex[1]) w[228] = tex_word(s->dry_tex, 0, 0.0f);
    else f[344] = 0.0f;
    if ((s->puddle[0] > 0.5f || s->wroof[0] > 0.5f || f[344] > 0.5f) && s->water_tex[0] && s->water_tex[1]) {
        w[172] = tex_word(s->water_tex[0], 0, 0.0f);
        w[173] = tex_word(s->water_tex[1], 0, 0.0f);
    } else {
        f[176] = 0.0f;
        f[288] = 0.0f;
    }
    if (f[116] > 0.5f) SUN.words[SUN.nwords++] = w[0];
    if (f[168] > 0.5f) {
        SUN.words[SUN.nwords++] = w[60];
        SUN.words[SUN.nwords++] = w[61];
    }
    if (f[428] > 0.5f) {
        SUN.words[SUN.nwords++] = w[312];
        SUN.words[SUN.nwords++] = w[313];
    }
    if (f[176] > 0.0f || f[288] > 0.0f || f[344] > 0.0f) {
        SUN.words[SUN.nwords++] = w[172];
        SUN.words[SUN.nwords++] = w[173];
    }
    if (f[334] > 0.0f) SUN.words[SUN.nwords++] = w[220];
    if (f[354] > 0.0f) SUN.words[SUN.nwords++] = w[240];
    if (f[366] > 0.0f) SUN.words[SUN.nwords++] = w[252];
    if (f[344] > 0.0f) SUN.words[SUN.nwords++] = w[228];
    /* the wet look's probe (WETP): laid on a frame every WETP_US while the wet look is read, shared by its views */
    if (VC.frag_atomics && s->wet[3] > 0.5f) {
        uint64_t now = thread_now_us();
        if (WETP.frame != F.frame || !F.open) WETP.addr = 0;
        if (!WETP.addr && !WETP.map[F.slot] && (!WETP.at || now - WETP.at >= WETP_US) && g_t[0].w > 0 && g_t[0].h > 0) {
            uint32_t sh = 4, cols, rows;
            for (;;) {
                cols = ((uint32_t)g_t[0].w + (1u << sh) - 1u) >> sh;
                rows = ((uint32_t)g_t[0].h + (1u << sh) - 1u) >> sh;
                if (cols * rows <= WETP_POINTS || sh >= 10) break;
                sh++;
            }
            if (cols * rows <= WETP_POINTS) {
                VkSpan ws = vk_arena((VkDeviceSize)cols * rows * 12u, 16);
                if (ws.map && ws.addr) {
                    uint32_t *wd = (uint32_t *)ws.map, i;
                    for (i = 0; i < cols * rows; i++) {
                        wd[3 * i] = 0xFFFFFFFFu;
                        wd[3 * i + 1] = 0u;
                        wd[3 * i + 2] = 0u;
                    }
                    WETP.map[F.slot] = (const volatile uint32_t *)ws.map;
                    WETP.points[F.slot] = (int)(cols * rows);
                    WETP.addr = ws.addr;
                    WETP.shift = sh;
                    WETP.cols = cols;
                    WETP.frame = F.frame;
                    WETP.at = now;
                }
            }
        }
        if (WETP.addr && WETP.frame == F.frame) {
            memcpy(f + 376, &WETP.addr, 8);
            w[258] = WETP.shift;
            w[259] = WETP.cols;
        }
    }
    SUN.addr = sp.addr;
    SUN.map = sp.map;
    SUN.epoch = vk_arena_epoch;
    /* the sky's effects read the main views' (the centre's, drawn last) */
    if (F.cur == 0) vk_post_sun(sp.addr, vk_arena_epoch);
    /* its copy with the depth prepass's word (w.w), for the draws of the screen's pass that may skip (one sample a
       pixel); itself kept for the probe of the reading at the pass's end */
    PRE.addr = 0;
    if (PRE.armed && PRE.tex && f[96] > 0.5f && g_t[0].samples <= 1) {
        PRE.probe_sh = sp.addr;
        PRE.probe_epoch = vk_arena_epoch;
        VkSpan cp = vk_arena(SUN_BLOCK, 16);
        if (cp.map) {
            memcpy(cp.map, sp.map, SUN_BLOCK);
            ((uint32_t *)((float *)cp.map + 120))[3] = tex_word(PRE.tex, 0, 0.0f);
            PRE.addr = cp.addr;
            PRE.map = cp.map;
            PRE.epoch = vk_arena_epoch;
        }
    }
}

/* The draw's viewport as Vulkan takes it (set_dynamic's): x, y, width, height. */
static void draw_viewport(float out[4]) {
    float r[4];
    map_rect(S.vp[0], S.vp[1], S.vp[2], S.vp[3], r);
    out[0] = r[0];
    out[2] = r[2] < 1.0f ? 1.0f : r[2];
    if (F.cur == 0) {
        out[1] = r[1] + r[3];
        out[3] = -r[3];
    } else {
        out[1] = r[1];
        out[3] = r[3];
    }
    if (out[3] == 0.0f) out[3] = 1.0f;
}

int vk_sun_rows(float rows[RFV_SUN_ROWS * 4], unsigned *epoch) {
    const GfxSunShadow *s = &SUN.cpu;
    float *r = rows;
    unsigned w;
    int k;
    *epoch = SUN.cpu_epoch;
    memset(rows, 0, RFV_SUN_ROWS * 16);
    if (!SUN.cpu_on || !vk_live()) return 0;
    /* rows 0-3 the projection's inverse (columns), 4 the viewport, 5-24 the cascades' matrices (columns), 25 the first
       four reaches, 26 their depth ranges, 27 the fifth's reach and depth range, the cascades' side and count, 28 k
       (read, penumbra, strength, fade), 29-32 the clouds' map's matrix, 33 cl, 34 the clouds' map's place in the table,
       its sampler and the smallest filter */
    memcpy(r, s->iproj, 64);
    draw_viewport(r + 16);
    memcpy(r + 20, s->m, sizeof(s->m));
    memcpy(r + 100, s->radius, 16);
    memcpy(r + 104, s->depth, 16);
    r[108] = s->radius[4];
    r[109] = s->depth[4];
    r[110] = (float)(SUN.side > 0 ? SUN.side : 1);
    r[111] = (float)SUN.n;
    r[138] = s->filt[0];
    /* the texels a cascade's reach spans (its map's side less the margin: game/gfx.h GfxSunShadow filt) */
    r[139] = s->filt[1] > 0.0f ? s->filt[1] : r[110];
    memcpy(r + 112, s->k, 16);
    if (!SUN.image) r[112] = 0.0f;
    memcpy(r + 116, s->cloud, 64);
    memcpy(r + 132, s->cl, 16);
    if (s->cl[0] > 0.5f && s->cloud_tex) {
        w = tex_word(s->cloud_tex, 0, 0.0f);
        r[136] = (float)(w & 0xFFFFFu);
        r[137] = (float)(w >> 20);
    } else {
        r[132] = 0.0f;
    }
    for (k = 0; k < RFV_SUN_ROWS * 4; k++) {
        if (!(rows[k] == rows[k])) rows[k] = 0.0f;
    }
    return 1;
}

/* A draw into a cascade: the depth program of the bound program's vertex (or the basic program's), its model-view, the
   cascade's projection, the base map's alpha when its material is tested. Into the cars' cover map (SUN.pass -1), a
   blended draw is cut by its base map's alpha too, at COVER_ALPHA: its texels as good as clear (a lamp's glow switched
   off, the clear rim of a pane) cover nothing, the glass does. */
#define COVER_ALPHA (10.0f / 255.0f)
static int sun_draw_prepare(int vcount) {
    VkPipeKey key;
    VkBuffer vb = 0;
    VkDeviceSize voff = 0, vstride = 0;
    VkPush pc;
    GfxProg *p = S.prog;
    int v = 0;
    memset(&pc, 0, sizeof(pc));
    memset(&key, 0, sizeof(key));
    key.depth = 2;
    key.samples = 1;
    if (p) {
        const GfxLayout *l = &p->layout;
        size_t base;
        if (!p->layout_set || !buf_storage(S.vbuf, &vb, &voff)) return 0;
        base = l->off[0];
        voff += base;
        vstride = (VkDeviceSize)l->stride;
        key_attr(&key, 0, VK_FMT_F3, 0);
        if (!p->mod && p->key.skin) {
            if (!p->bones_addr || p->bones_epoch != vk_arena_epoch) return 0;
            v |= VK_DEPTH_SKIN;
            key_attr(&key, 1, l->packed ? VK_FMT_SNORM4 : VK_FMT_F3, l->off[1] >= base ? l->off[1] - base : 0);
            key_attr(&key, 9, VK_FMT_UNORM4, l->off[9] >= base ? l->off[9] - base : 0);
            key_attr(&key, 10, VK_FMT_UNORM4, l->off[10] >= base ? l->off[10] - base : 0);
            pc.p2 = p->bones_addr;
        }
        if (!p->mod && (p->key.test || (SUN.pass < 0 && S.st.blend)) && p->key.uv[RS_T0] >= 0 && p->key.uv[RS_T0] < 4 &&
            (l->present & (1u << (3 + p->key.uv[RS_T0])))) {
            int unit[RS_COUNT];
            size_t at = l->off[3 + p->key.uv[RS_T0]];
            shader_prog_units(&p->key, unit);
            if (!p->mp_set) return 0;
            if (!p->key.test) {
                /* a blended draw into the cars' cover map: its own reference (the block's [17]) */
                VkSpan sp = vk_arena(80, 16);
                if (!sp.map) return 0;
                memset(sp.map, 0, 80);
                ((float *)sp.map)[17] = COVER_ALPHA;
                pc.p1 = sp.addr;
            } else {
                if (p->mp_epoch != vk_arena_epoch) {
                    size_t mbytes = p->key.f.omni ? 304 : 96;
                    VkSpan sp = vk_arena(mbytes, 16);
                    if (!sp.map) return 0;
                    memcpy(sp.map, p->mp, mbytes);
                    p->mp_addr = sp.addr;
                    p->mp_epoch = vk_arena_epoch;
                }
                pc.p1 = p->mp_addr;
            }
            v |= VK_DEPTH_TESTED;
            key_attr(&key, 3, VK_FMT_F2, at >= base ? at - base : 0);
            pc.tex[0] = tex_word(S.unit[unit[RS_T0]], 0, S.bias[unit[RS_T0]]);
        }
        memcpy(pc.mv, p->mv, sizeof(pc.mv));
    } else {
        VkPipeKey bk;
        int cut = SUN.pass < 0 && S.st.blend && !(S.alpha_func == GFX_GEQUAL || S.alpha_func == GFX_GREATER);
        int tested = S.tex_on && (S.arrays & GFX_ARR_UV) && (cut || S.alpha_func == GFX_GEQUAL || S.alpha_func == GFX_GREATER), i;
        if (!basic_vertices(&bk, vcount, &vb, &voff, &vstride)) return 0;
        /* the basic program's position (location 0), its uv (location 3) when its alpha test cuts it */
        for (i = 0; i < bk.nattr; i++) {
            if (bk.attr[i].loc == 0 || (tested && bk.attr[i].loc == 3)) key.attr[key.nattr++] = bk.attr[i];
        }
        if (tested) {
            VkSpan sp = vk_arena(80, 16);
            if (!sp.map) return 0;
            memset(sp.map, 0, 80);
            ((float *)sp.map)[17] = cut ? COVER_ALPHA : S.alpha_ref + (S.alpha_func == GFX_GREATER ? 1e-6f : 0.0f);
            pc.p1 = sp.addr;
            pc.tex[0] = tex_word(S.unit[0], 0, S.bias[0]);
            v |= VK_DEPTH_TESTED;
        }
        memcpy(pc.mv, S.mv, sizeof(pc.mv));
    }
    key.prog = (uint16_t)(VK_DEPTH_PROG | v);
    pc.p0 = SUN.fp;
    if (!bind_pipeline(&key, vk_prog_layout())) return 0;
    bind_vertices(vb, voff, vstride);
    push(&pc);
    checkpoint(CK_CASCADE, key.prog, p, &pc, 0);
    SUN.draws++;
    return 1;
}


static void copy_img_free(ScopyImg *cp) {
    if (cp->tex) vk_tex_unregister(cp->tex);
    if (cp->image) vk_later_image(cp->image, cp->view);
    if (cp->mem.page) vk_mem_free_later(&cp->mem);
    memset(cp, 0, sizeof(*cp));
}

static unsigned copy_screen(ScopyImg *cp, const char *name) {
    Target *t = &g_t[0];
    VkCommandBuffer cb;
    if (!vk_live() || !t->used || !t->color || F.cur != 0 || SUN.pass) return 0;
    /* (the interface's picture: the world's owed to it first; the world's own copy is its HDR picture's, ~Tone Mapping) */
    if (!W.on && W.pending) {
        rendering_end();
        world_pass();
    }
    if (cp->w != t->w || cp->h != t->h || cp->fmt != t->fmt || !cp->image) {
        copy_img_free(cp);
        if (!image_make(t->w, t->h, vk_color_format(t->fmt), VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_ASPECT_COLOR_BIT, 1,
                        &cp->image, &cp->view, &cp->mem, name))
            return 0;
        cp->w = t->w;
        cp->h = t->h;
        cp->fmt = t->fmt;
        cp->layout = VK_IMAGE_LAYOUT_UNDEFINED;
        cp->tex = vk_tex_register(cp->image, cp->view, t->w, t->h, 0, 1);
        vk_tex_note(cp->tex, "(the screen's copy)");
        if (!cp->tex) {
            copy_img_free(cp);
            return 0;
        }
    }
    rendering_end();
    cb = cmd_draw();
    if (!cb) return 0;
    vk_barrier(cb, t->color, VK_IMAGE_ASPECT_COLOR_BIT, 1, 1, t->clayout, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
               VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
    t->clayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    vk_barrier(cb, cp->image, VK_IMAGE_ASPECT_COLOR_BIT, 1, 1, cp->layout, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
               0, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
    {
        VkImageSubresourceLayers l;
        memset(&l, 0, sizeof(l));
        l.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        l.layerCount = 1;
        if (t->samples > 1) {
            VkImageResolve r;
            memset(&r, 0, sizeof(r));
            r.srcSubresource = r.dstSubresource = l;
            r.extent.width = (uint32_t)t->w;
            r.extent.height = (uint32_t)t->h;
            r.extent.depth = 1;
            vkCmdResolveImage(cb, t->color, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, cp->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &r);
        } else {
            VkImageCopy c;
            memset(&c, 0, sizeof(c));
            c.srcSubresource = c.dstSubresource = l;
            c.extent.width = (uint32_t)t->w;
            c.extent.height = (uint32_t)t->h;
            c.extent.depth = 1;
            vkCmdCopyImage(cb, t->color, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, cp->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &c);
        }
    }
    vk_barrier(cb, cp->image, VK_IMAGE_ASPECT_COLOR_BIT, 1, 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
               VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    cp->layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    checkpoint(CK_COPY, 0, 0, 0, cb);
    return cp->tex;
}

static unsigned vkg_screen_copy(void) {
    return copy_screen(&SCOPY, "screen copy (SCOPY)");
}

/* ~Rain Glass Refraction: the copy the windscreen's water bends (its own image). */
static unsigned vkg_rain_glass_copy(void) {
    return copy_screen(&GCOPY, "the glass's copy (GCOPY)");
}

/* ~Rain Mirror Drops: the bound render target's copy (game/gfx.h gfx_target_copy; the rear view's), its own image of the
   target's size and colour. The target is left as its pass's end leaves it (sampled); its next pass opens it again. */
static unsigned vkg_target_copy(void) {
    Target *t = &g_t[F.cur];
    ScopyImg *cp = &TCOPY;
    VkCommandBuffer cb;
    VkImageSubresourceLayers l;
    VkImageCopy c;
    int attached;
    if (!vk_live() || F.cur == 0 || !t->used || !t->color || t->samples > 1 || SUN.pass) return 0;
    if (cp->w != t->w || cp->h != t->h || cp->fmt != t->fmt || !cp->image) {
        copy_img_free(cp);
        if (!image_make(t->w, t->h, vk_color_format(t->fmt), VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_ASPECT_COLOR_BIT, 1,
                        &cp->image, &cp->view, &cp->mem, "a render target's copy (TCOPY)"))
            return 0;
        cp->w = t->w;
        cp->h = t->h;
        cp->fmt = t->fmt;
        cp->layout = VK_IMAGE_LAYOUT_UNDEFINED;
        cp->tex = vk_tex_register(cp->image, cp->view, t->w, t->h, 0, 1);
        vk_tex_note(cp->tex, "(a render target's copy)");
        if (!cp->tex) {
            copy_img_free(cp);
            return 0;
        }
    }
    rendering_end();
    cb = cmd_draw();
    if (!cb) return 0;
    attached = t->clayout == VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    vk_barrier(cb, t->color, VK_IMAGE_ASPECT_COLOR_BIT, 1, 1, t->clayout, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
               attached ? VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT : VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT,
               attached ? VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT : 0, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
    vk_barrier(cb, cp->image, VK_IMAGE_ASPECT_COLOR_BIT, 1, 1, cp->layout, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
               0, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
    memset(&l, 0, sizeof(l));
    l.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    l.layerCount = 1;
    memset(&c, 0, sizeof(c));
    c.srcSubresource = c.dstSubresource = l;
    c.extent.width = (uint32_t)t->w;
    c.extent.height = (uint32_t)t->h;
    c.extent.depth = 1;
    vkCmdCopyImage(cb, t->color, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, cp->image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &c);
    vk_barrier(cb, cp->image, VK_IMAGE_ASPECT_COLOR_BIT, 1, 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
               VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    cp->layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    vk_barrier(cb, t->color, VK_IMAGE_ASPECT_COLOR_BIT, 1, 1, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
               VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, 0, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT,
               VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    t->clayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    checkpoint(CK_COPY, 0, 0, 0, cb);
    return cp->tex;
}

static void depth_copy_free(void) {
    if (DCOPY.tex) vk_tex_unregister(DCOPY.tex);
    if (DCOPY.image) {
        vk_later_image(DCOPY.image, DCOPY.view);
        if (DCOPY.att) vk_later_image(0, DCOPY.att);
    }
    if (DCOPY.mem.page) vk_mem_free_later(&DCOPY.mem);
    memset(&DCOPY, 0, sizeof(DCOPY));
}

static unsigned vkg_screen_depth_copy(void) {
    Target *t = &g_t[0];
    VkCommandBuffer cb;
    if (!vk_live() || !t->used || !t->depth || F.cur != 0 || SUN.pass) return 0;
    if (DCOPY.w != t->w || DCOPY.h != t->h || !DCOPY.image) {
        VkImageViewCreateInfo vi;
        depth_copy_free();
        if (!image_make(t->w, t->h, VC.depth_format,
                        VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_ASPECT_DEPTH_BIT, 1,
                        &DCOPY.image, &DCOPY.view, &DCOPY.mem, "depth copy (DCOPY)"))
            return 0;
        memset(&vi, 0, sizeof(vi));
        vi.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        vi.image = DCOPY.image;
        vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vi.format = VC.depth_format;
        vi.subresourceRange.aspectMask = depth_aspect();
        vi.subresourceRange.levelCount = 1;
        vi.subresourceRange.layerCount = 1;
        if (vkCreateImageView(VC.device, &vi, 0, &DCOPY.att) != VK_SUCCESS) {
            depth_copy_free();
            return 0;
        }
        DCOPY.w = t->w;
        DCOPY.h = t->h;
        DCOPY.layout = VK_IMAGE_LAYOUT_UNDEFINED;
        DCOPY.tex = vk_tex_register(DCOPY.image, DCOPY.view, t->w, t->h, 0, 1);
        vk_tex_note(DCOPY.tex, "(the depth's copy)");
        if (!DCOPY.tex) {
            depth_copy_free();
            return 0;
        }
    }
    rendering_end();
    cb = cmd_draw();
    if (!cb) return 0;
    if (t->samples > 1) {
        /* an empty pass on the screen whose depth resolves into the copy (sample 0) at its end */
        VkRenderingInfo ri;
        VkRenderingAttachmentInfo ca, da;
        if (t->clayout != VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL) {
            vk_barrier(cb, t->color, VK_IMAGE_ASPECT_COLOR_BIT, 1, 1, t->clayout, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                       t->clayout == VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL ? VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT : VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, 0,
                       VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT);
            t->clayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        }
        vk_barrier(cb, t->depth, depth_aspect(), 1, 1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                   VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT, VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                   VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                   VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);
        vk_barrier(cb, DCOPY.image, depth_aspect(), 1, 1, DCOPY.layout, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, 0,
                   VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                   VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
        memset(&ca, 0, sizeof(ca));
        ca.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
        ca.imageView = t->cview;
        ca.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        ca.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        ca.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        memset(&da, 0, sizeof(da));
        da.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
        da.imageView = t->dview;
        da.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        da.resolveMode = VK_RESOLVE_MODE_SAMPLE_ZERO_BIT;
        da.resolveImageView = DCOPY.att;
        da.resolveImageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        da.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        da.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        memset(&ri, 0, sizeof(ri));
        ri.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
        ri.renderArea.extent.width = (uint32_t)t->w;
        ri.renderArea.extent.height = (uint32_t)t->h;
        ri.layerCount = 1;
        ri.colorAttachmentCount = 1;
        ri.pColorAttachments = &ca;
        ri.pDepthAttachment = &da;
        vkCmdBeginRendering(cb, &ri);
        vkCmdEndRendering(cb);
        vk_barrier(cb, DCOPY.image, depth_aspect(), 1, 1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                   VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                   VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                   VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    } else {
        VkImageCopy c;
        vk_barrier(cb, t->depth, depth_aspect(), 1, 1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                   VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT, VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                   VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
        vk_barrier(cb, DCOPY.image, depth_aspect(), 1, 1, DCOPY.layout, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, 0,
                   VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
        memset(&c, 0, sizeof(c));
        c.srcSubresource.aspectMask = c.dstSubresource.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
        c.srcSubresource.layerCount = c.dstSubresource.layerCount = 1;
        c.extent.width = (uint32_t)t->w;
        c.extent.height = (uint32_t)t->h;
        c.extent.depth = 1;
        vkCmdCopyImage(cb, t->depth, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, DCOPY.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &c);
        vk_barrier(cb, t->depth, depth_aspect(), 1, 1, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                   VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, 0, VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                   VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);
        vk_barrier(cb, DCOPY.image, depth_aspect(), 1, 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                   VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    }
    DCOPY.layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    checkpoint(CK_DEPTH_COPY, 0, 0, 0, cb);
    return DCOPY.tex;
}

static void target_depth_copy_free(void) {
    if (TDCOPY.tex) vk_tex_unregister(TDCOPY.tex);
    if (TDCOPY.image) vk_later_image(TDCOPY.image, TDCOPY.view);
    if (TDCOPY.mem.page) vk_mem_free_later(&TDCOPY.mem);
    memset(&TDCOPY, 0, sizeof(TDCOPY));
}

/* ~Wet Mirror View: the bound render target's depth (game/gfx.h gfx_target_depth_copy), copied as the screen's of one
   sample is; the target's pass closed first (its picture sampled from then on), its depth left an attachment. */
static unsigned vkg_target_depth_copy(void) {
    Target *t = &g_t[F.cur];
    VkCommandBuffer cb;
    VkImageCopy c;
    if (!vk_live() || F.cur == 0 || !t->used || !t->depth || t->samples > 1 || SUN.pass) return 0;
    if (TDCOPY.w != t->w || TDCOPY.h != t->h || !TDCOPY.image) {
        target_depth_copy_free();
        if (!image_make(t->w, t->h, VC.depth_format, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_ASPECT_DEPTH_BIT, 1,
                        &TDCOPY.image, &TDCOPY.view, &TDCOPY.mem, "a render target's depth copy (TDCOPY)"))
            return 0;
        TDCOPY.w = t->w;
        TDCOPY.h = t->h;
        TDCOPY.layout = VK_IMAGE_LAYOUT_UNDEFINED;
        TDCOPY.tex = vk_tex_register(TDCOPY.image, TDCOPY.view, t->w, t->h, 0, 1);
        vk_tex_note(TDCOPY.tex, "(a render target's depth copy)");
        if (!TDCOPY.tex) {
            target_depth_copy_free();
            return 0;
        }
    }
    rendering_end();
    cb = cmd_draw();
    if (!cb) return 0;
    vk_barrier(cb, t->depth, depth_aspect(), 1, 1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
               VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT, VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
               VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
    vk_barrier(cb, TDCOPY.image, depth_aspect(), 1, 1, TDCOPY.layout, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, 0,
               VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
    memset(&c, 0, sizeof(c));
    c.srcSubresource.aspectMask = c.dstSubresource.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
    c.srcSubresource.layerCount = c.dstSubresource.layerCount = 1;
    c.extent.width = (uint32_t)t->w;
    c.extent.height = (uint32_t)t->h;
    c.extent.depth = 1;
    vkCmdCopyImage(cb, t->depth, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, TDCOPY.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &c);
    vk_barrier(cb, t->depth, depth_aspect(), 1, 1, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
               VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, 0, VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
               VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);
    vk_barrier(cb, TDCOPY.image, depth_aspect(), 1, 1, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
               VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    TDCOPY.layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    checkpoint(CK_DEPTH_COPY, 0, 0, 0, cb);
    return TDCOPY.tex;
}

/* ---- the depth prepass (PRE, above) ---- */

static void pre_free(int now) {
    if (PRE.tex) vk_tex_unregister(PRE.tex);
    if (now) {
        /* (the device let go: the pass's list goes with it) */
        PRE.armed = 0;
        if (VC.device) {
            if (PRE.view) vkDestroyImageView(VC.device, PRE.view, 0);
            if (PRE.att) vkDestroyImageView(VC.device, PRE.att, 0);
            if (PRE.image) vkDestroyImage(VC.device, PRE.image, 0);
        }
        vk_mem_free_now(&PRE.mem);
    } else {
        if (PRE.image) {
            vk_later_image(PRE.image, PRE.view);
            if (PRE.att) vk_later_image(0, PRE.att);
        }
        if (PRE.mem.page) vk_mem_free_later(&PRE.mem);
    }
    PRE.image = 0;
    PRE.view = PRE.att = 0;
    memset(&PRE.mem, 0, sizeof(PRE.mem));
    PRE.tex = 0;
    PRE.w = PRE.h = 0;
}

/* The screen's pass may have a prepass: the option on, and the sun's cascades made with one sample a pixel (the skips),
   or ~Ambient Occlusion (its depth). */
static int pre_wanted(void) {
    Target *t = &g_t[0];
    return PRE.on && F.cur == 0 && t->used && t->depth && vk_live() && ((SUN.image && t->samples <= 1) || port_on(PORT_AMBIENT_OCCLUSION));
}

/* The prepass's image at the screen's size, registered in the table (its depth read). */
static int pre_image(void) {
    Target *t = &g_t[0];
    VkImageViewCreateInfo vi;
    if (PRE.image && PRE.w == t->w && PRE.h == t->h) return 1;
    pre_free(0);
    if (!image_make(t->w, t->h, VC.depth_format, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, VK_IMAGE_ASPECT_DEPTH_BIT, 1,
                    &PRE.image, &PRE.view, &PRE.mem, "depth prepass (PRE)"))
        return 0;
    memset(&vi, 0, sizeof(vi));
    vi.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    vi.image = PRE.image;
    vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
    vi.format = VC.depth_format;
    vi.subresourceRange.aspectMask = depth_aspect();
    vi.subresourceRange.levelCount = 1;
    vi.subresourceRange.layerCount = 1;
    if (vkCreateImageView(VC.device, &vi, 0, &PRE.att) != VK_SUCCESS) {
        PRE.att = 0;
        pre_free(0);
        return 0;
    }
    PRE.w = t->w;
    PRE.h = t->h;
    PRE.layout = VK_IMAGE_LAYOUT_UNDEFINED;
    PRE.tex = vk_tex_register(PRE.image, PRE.view, t->w, t->h, 0, 1);
    vk_tex_note(PRE.tex, "(the depth prepass)");
    if (!PRE.tex) {
        pre_free(0);
        return 0;
    }
    pc_log("vulkan: the main view's depth prepass: %d x %d (option DepthPrepass)", t->w, t->h);
    return 1;
}

/* The zones' marks of the prepass, kept at its pass's start (the pass's own marks come after them on the card): its
   start (GFX_ZONE_PREPASS), the ambient occlusion's start (GFX_ZONE_AO), the probe's start (GFX_ZONE_SUN_READ) and its
   end (the zone the pass began in); -1 none. */
static int pre_mark[4] = {-1, -1, -1, -1};

/* The probe of the shadows' reading (the "perf" lines): every 2 s on a frame of the zones' sample, after the prepass, a
   pass over the screen (vk_prog.c vk_probe_pipeline) reads the cascades once for each pixel the prepass holds, into
   an R8 image never shown; its time (GFX_ZONE_SUN_READ) is what the lit programs' reading of the visible surfaces
   costs, without their covered fragments, their own shading or the draws the prepass leaves out. */
#define PROBE_US 2000000u
static struct {
    VkImage image;
    VkImageView view;
    VkAlloc mem;
    int w, h;
    uint64_t at;
} PROBE;

static void probe_free_images(int now) {
    if (now) {
        if (VC.device) {
            if (PROBE.view) vkDestroyImageView(VC.device, PROBE.view, 0);
            if (PROBE.image) vkDestroyImage(VC.device, PROBE.image, 0);
        }
        vk_mem_free_now(&PROBE.mem);
    } else {
        if (PROBE.image) vk_later_image(PROBE.image, PROBE.view);
        if (PROBE.mem.page) vk_mem_free_later(&PROBE.mem);
    }
    memset(&PROBE, 0, sizeof(PROBE));
}

/* The probe recorded on cb (after the prepass, outside any pass); 0 when it cannot be (its image, its pipeline). */
static int probe_pass(VkCommandBuffer cb) {
    Target *t = &g_t[0];
    VkPipeline pipe = vk_probe_pipeline();
    VkRenderingInfo ri;
    VkRenderingAttachmentInfo ca;
    VkViewport vp;
    VkRect2D sc;
    VkPush pc;
    VkSpan sp;
    VkDescriptorSet set = vk_tex_set();
    if (!pipe || !PRE.probe_sh || PRE.probe_epoch != vk_arena_epoch) return 0;
    if (!PROBE.image || PROBE.w != t->w || PROBE.h != t->h) {
        probe_free_images(0);
        if (!image_make(t->w, t->h, VK_FORMAT_R8_UNORM, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, VK_IMAGE_ASPECT_COLOR_BIT, 1, &PROBE.image, &PROBE.view,
                        &PROBE.mem, "the sun shadows' probe")) {
            memset(&PROBE, 0, sizeof(PROBE));
            return 0;
        }
        PROBE.w = t->w;
        PROBE.h = t->h;
    }
    /* its frame block: the views' block without the prepass's word (every pixel reads) */
    sp = vk_arena(176, 16);
    if (!sp.map) return 0;
    memset(sp.map, 0, 176);
    memcpy(sp.map + 160, &PRE.probe_sh, 8);
    memset(&pc, 0, sizeof(pc));
    pc.p0 = sp.addr;
    pc.tex[0] = tex_word(PRE.tex, 0, 0.0f);
    vk_barrier(cb, PROBE.image, VK_IMAGE_ASPECT_COLOR_BIT, 1, 1, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
               VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, 0, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
    memset(&ca, 0, sizeof(ca));
    ca.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    ca.imageView = PROBE.view;
    ca.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    ca.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    ca.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    memset(&ri, 0, sizeof(ri));
    ri.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
    ri.renderArea.extent.width = (uint32_t)t->w;
    ri.renderArea.extent.height = (uint32_t)t->h;
    ri.layerCount = 1;
    ri.colorAttachmentCount = 1;
    ri.pColorAttachments = &ca;
    vkCmdBeginRendering(cb, &ri);
    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, vk_prog_layout(), 0, 1, &set, 0, 0);
    vp.x = vp.y = 0.0f;
    vp.width = (float)t->w;
    vp.height = (float)t->h;
    vp.minDepth = 0.0f;
    vp.maxDepth = 1.0f;
    vkCmdSetViewport(cb, 0, 1, &vp);
    sc.offset.x = sc.offset.y = 0;
    sc.extent.width = (uint32_t)t->w;
    sc.extent.height = (uint32_t)t->h;
    vkCmdSetScissor(cb, 0, 1, &sc);
    vkCmdPushConstants(cb, vk_prog_layout(), VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(pc), &pc);
    vkCmdDraw(cb, 3, 1, 0, 0);
    vkCmdEndRendering(cb);
    return 1;
}

static void pre_arm(void) {
    int s = F.slot;
    if (PRE.armed) return;
    if (!pre_image()) return;
    PRE.armed = 1;
    PRE.stopped = PRE.barrier = PRE.used = PRE.draws = PRE.draw_in = 0;
    PRE.n = 0;
    PRE.start = R.cur;
    PRE.start.pipe = 0;
    memset(&PRE.start.set, 0, sizeof(PRE.start.set));
    pre_mark[0] = pre_mark[1] = pre_mark[2] = pre_mark[3] = -1;
    if (F.ts[s] && F.ts_zoned[s] && F.ts_n[s] + 4 <= TS_MARKS) {
        pre_mark[0] = F.ts_n[s];
        F.ts_zone[s][F.ts_n[s]++] = (uint8_t)GFX_ZONE_PREPASS;
        pre_mark[1] = F.ts_n[s];
        F.ts_zone[s][F.ts_n[s]++] = (uint8_t)GFX_ZONE_AO;
        pre_mark[2] = F.ts_n[s];
        F.ts_zone[s][F.ts_n[s]++] = (uint8_t)GFX_ZONE_SUN_READ;
        pre_mark[3] = F.ts_n[s];
        F.ts_zone[s][F.ts_n[s]++] = (uint8_t)F.zone;
    }
}

/* ---- ~Ambient Occlusion (game/port.h PORT_AMBIENT_OCCLUSION; docs/PORTING_PC.md "Ambient occlusion (port choice)")
   The main view's, from its depth prepass: after the prepass, at the screen pass's end and before it, two passes over
   the screen (vk_prog.c vk_ao_pipeline) make the share of the sky each pixel sees (the first) and blur it (the second)
   into R8 pictures of the screen's size; the screen pass's lit programs read the second at their pixel (SunP ao: the
   views' block copied with its word, ao_block, for that pass's draws alone: a mirror, a reflection, a cascade read
   none). It is armed with the prepass, when its pictures and programs are made. */
static struct {
    int armed;
    float frustum[6]; /* the view's (gfx_view_3d): left, right, bottom, top, near, far */
    float rect[4];    /* its rectangle on the screen: x, y from the top, width, height (pixels) */
    VkImage image[2];
    VkImageView view[2];
    VkAlloc mem[2];
    unsigned tex[2];
    VkImageLayout layout[2];
    int w, h;
    VkDeviceAddress src[4], dst[4]; /* the views' blocks and their copies with the word, this epoch */
    unsigned epoch;
    int n;
    uint64_t passes;
} AO;

static void ao_free(int now) {
    int k;
    for (k = 0; k < 2; k++) {
        if (AO.tex[k]) vk_tex_unregister(AO.tex[k]);
        if (now) {
            if (VC.device) {
                if (AO.view[k]) vkDestroyImageView(VC.device, AO.view[k], 0);
                if (AO.image[k]) vkDestroyImage(VC.device, AO.image[k], 0);
            }
            vk_mem_free_now(&AO.mem[k]);
        } else {
            if (AO.image[k]) vk_later_image(AO.image[k], AO.view[k]);
            if (AO.mem[k].page) vk_mem_free_later(&AO.mem[k]);
        }
        AO.image[k] = 0;
        AO.view[k] = 0;
        memset(&AO.mem[k], 0, sizeof(AO.mem[k]));
        AO.tex[k] = 0;
        AO.layout[k] = VK_IMAGE_LAYOUT_UNDEFINED;
    }
    AO.armed = 0;
    AO.w = AO.h = 0;
}

/* Its two pictures at the screen's size, registered in the table. */
static int ao_images(void) {
    static const char *const name[2] = {"ambient occlusion (AO, before its blur)", "ambient occlusion (AO)"};
    Target *t = &g_t[0];
    int k;
    if (AO.image[0] && AO.image[1] && AO.w == t->w && AO.h == t->h) return 1;
    ao_free(0);
    for (k = 0; k < 2; k++) {
        if (!image_make(t->w, t->h, VK_FORMAT_R8_UNORM, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, VK_IMAGE_ASPECT_COLOR_BIT, 1,
                        &AO.image[k], &AO.view[k], &AO.mem[k], name[k])) {
            AO.image[k] = 0;
            AO.view[k] = 0;
            ao_free(0);
            return 0;
        }
        AO.tex[k] = vk_tex_register(AO.image[k], AO.view[k], t->w, t->h, 0, 1);
        if (!AO.tex[k]) {
            ao_free(0);
            return 0;
        }
        vk_tex_note(AO.tex[k], k ? "(the ambient occlusion)" : "(the ambient occlusion before its blur)");
    }
    AO.w = t->w;
    AO.h = t->h;
    pc_log("vulkan: the main view's ambient occlusion: %d x %d (~Ambient Occlusion)", t->w, t->h);
    return 1;
}

/* The screen's 3D view with a prepass (vkg_view_3d): its frustum and rectangle kept, the occlusion armed. */
static void ao_arm(const GfxView3D *v) {
    AO.armed = 0;
    if (!PRE.armed || !port_on(PORT_AMBIENT_OCCLUSION) || !ao_images() || !vk_ao_pipeline(0) || !vk_ao_pipeline(1)) return;
    memcpy(AO.frustum, v->frustum, sizeof(AO.frustum));
    map_rect(v->x, v->y, v->w, v->h, AO.rect);
    AO.armed = 1;
}

/* The views' block sh with the occlusion's word (a copy, made once an epoch); sh itself when its bytes are not known. */
static VkDeviceAddress ao_block(VkDeviceAddress sh) {
    const void *src = 0;
    int i;
    if (AO.epoch != vk_arena_epoch) {
        AO.n = 0;
        AO.epoch = vk_arena_epoch;
    }
    for (i = 0; i < AO.n; i++)
        if (AO.src[i] == sh) return AO.dst[i];
    if (sh == SUN.addr && SUN.epoch == vk_arena_epoch) src = SUN.map;
    else if (sh == PRE.addr && PRE.epoch == vk_arena_epoch) src = PRE.map;
    else if (sh == SUN.off_addr && SUN.off_epoch == vk_arena_epoch) src = SUN.off_map;
    if (!src) return sh;
    {
        VkSpan cp = vk_arena(SUN_BLOCK, 16);
        if (!cp.map) return sh;
        memcpy(cp.map, src, SUN_BLOCK);
        ((uint32_t *)cp.map)[SUN_AO_AT] = tex_word(AO.tex[1], 0, 0.0f);
        ((uint32_t *)cp.map)[SUN_AO_AT + 1] = tex_word(PRE.tex, 0, 0.0f);
        memcpy((uint32_t *)cp.map + SUN_AO_AT + 2, &AO.frustum[4], 2 * sizeof(float));
        i = AO.n < 4 ? AO.n++ : 3;
        AO.src[i] = sh;
        AO.dst[i] = cp.addr;
        return cp.addr;
    }
}

/* Its two passes recorded on cb (after the prepass, outside any pass). */
static void ao_pass(VkCommandBuffer cb) {
    Target *t = &g_t[0];
    VkDescriptorSet set = vk_tex_set();
    int k;
    for (k = 0; k < 2; k++) {
        VkPipeline pipe = vk_ao_pipeline(k);
        VkRenderingInfo ri;
        VkRenderingAttachmentInfo ca;
        VkViewport vp;
        VkRect2D sc;
        VkPush pc;
        if (!pipe) return;
        vk_barrier(cb, AO.image[k], VK_IMAGE_ASPECT_COLOR_BIT, 1, 1, AO.layout[k], VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                   VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, 0, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
        memset(&ca, 0, sizeof(ca));
        ca.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
        ca.imageView = AO.view[k];
        ca.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        ca.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        ca.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        memset(&ri, 0, sizeof(ri));
        ri.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
        ri.renderArea.extent.width = (uint32_t)t->w;
        ri.renderArea.extent.height = (uint32_t)t->h;
        ri.layerCount = 1;
        ri.colorAttachmentCount = 1;
        ri.pColorAttachments = &ca;
        vkCmdBeginRendering(cb, &ri);
        vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipe);
        vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, vk_prog_layout(), 0, 1, &set, 0, 0);
        vp.x = vp.y = 0.0f;
        vp.width = (float)t->w;
        vp.height = (float)t->h;
        vp.minDepth = 0.0f;
        vp.maxDepth = 1.0f;
        vkCmdSetViewport(cb, 0, 1, &vp);
        sc.offset.x = sc.offset.y = 0;
        sc.extent.width = (uint32_t)t->w;
        sc.extent.height = (uint32_t)t->h;
        vkCmdSetScissor(cb, 0, 1, &sc);
        memset(&pc, 0, sizeof(pc));
        memcpy(pc.mv, AO.frustum, 6 * sizeof(float));
        pc.mv[6] = port_value(PORT_AO_RADIUS) > 0.05f ? port_value(PORT_AO_RADIUS) : 0.05f;
        pc.mv[7] = port_value(PORT_AO_STRENGTH) > 0.0f ? port_value(PORT_AO_STRENGTH) : 0.0f;
        memcpy(pc.mv + 8, AO.rect, sizeof(AO.rect));
        /* the farthest a pixel looks: an eighth of the view's height (the radius's cost bounded close to the eye) */
        pc.mv[12] = AO.rect[3] * 0.125f;
        pc.mv[13] = (float)t->w;
        pc.mv[14] = (float)t->h;
        pc.tex[0] = tex_word(PRE.tex, 0, 0.0f);
        pc.tex[1] = tex_word(AO.tex[0], 0, 0.0f);
        vkCmdPushConstants(cb, vk_prog_layout(), VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(pc), &pc);
        vkCmdDraw(cb, 3, 1, 0, 0);
        vkCmdEndRendering(cb);
        vk_barrier(cb, AO.image[k], VK_IMAGE_ASPECT_COLOR_BIT, 1, 1, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                   VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                   VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
        AO.layout[k] = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    }
    AO.passes++;
}

/* At the screen's pass's end, before it: its prepass recorded on the frame's command buffer (when a draw read it), its
   image then read by the pass's fragments. */
static void pre_pass(void) {
    VkCommandBuffer cb = F.draw;
    int s = F.slot, run;
    if (!PRE.armed) return;
    PRE.armed = 0;
    PRE.frames++;
    /* (with the ambient occlusion armed, always: its programs read what it makes of the depth, the cleared one too) */
    run = ((PRE.used && PRE.draws) || AO.armed) && PRE.image && cb && vk_live();
    PRE.runs += (unsigned)run;
    PRE.sum_draws += (unsigned)PRE.draws;
    PRE.stops += (unsigned)PRE.stopped;
    if (pre_mark[0] >= 0 && cb) vkCmdWriteTimestamp2(cb, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, F.qp, (uint32_t)s * TS_SLOT + 2u + (uint32_t)pre_mark[0]);
    if (run) {
        VkRenderingInfo ri;
        VkRenderingAttachmentInfo da;
        Target *t = &g_t[0];
        vk_barrier(cb, PRE.image, depth_aspect(), 1, 1, PRE.layout, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                   0, VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                   VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT);
        memset(&da, 0, sizeof(da));
        da.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
        da.imageView = PRE.att;
        da.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        da.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        da.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        da.clearValue.depthStencil.depth = 1.0f;
        memset(&ri, 0, sizeof(ri));
        ri.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
        ri.renderArea.extent.width = (uint32_t)t->w;
        ri.renderArea.extent.height = (uint32_t)t->h;
        ri.layerCount = 1;
        ri.pDepthAttachment = &da;
        ri.pStencilAttachment = depth_has_stencil() ? &da : 0;
        vkCmdBeginRendering(cb, &ri);
        rc_prologue(cb, &PRE.start);
        rc_play(cb, PRE.buf, PRE.n);
        vkCmdEndRendering(cb);
        vk_barrier(cb, PRE.image, depth_aspect(), 1, 1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                   VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT, VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                   VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
        PRE.layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        cmd_forget();
    }
    if (pre_mark[1] >= 0 && cb) vkCmdWriteTimestamp2(cb, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, F.qp, (uint32_t)s * TS_SLOT + 2u + (uint32_t)pre_mark[1]);
    /* the ambient occlusion */
    if (run && AO.armed) {
        ao_pass(cb);
        cmd_forget();
    }
    AO.armed = 0;
    if (pre_mark[2] >= 0 && cb) vkCmdWriteTimestamp2(cb, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, F.qp, (uint32_t)s * TS_SLOT + 2u + (uint32_t)pre_mark[2]);
    /* the probe of the reading, every PROBE_US on a frame of the zones' sample (its views' block: one sample a pixel) */
    if (run && PRE.used && pre_mark[3] >= 0 && (!PROBE.at || F.t_open - PROBE.at >= PROBE_US)) {
        if (probe_pass(cb)) {
            PROBE.at = F.t_open;
            F.ts_probe[s] = 1;
        }
        cmd_forget();
    }
    if (pre_mark[3] >= 0 && cb) vkCmdWriteTimestamp2(cb, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, F.qp, (uint32_t)s * TS_SLOT + 2u + (uint32_t)pre_mark[3]);
    pre_mark[0] = pre_mark[1] = pre_mark[2] = pre_mark[3] = -1;
    PRE.n = 0;
}

/* The depth functions under which the depth only comes nearer. */
static int pre_monotone(int func) {
    return func == GFX_LESS || func == GFX_LEQUAL || func == GFX_EQUAL;
}

/* A draw of the screen's pass with a prepass may leave the cascades unread where its fragment is covered: its depth
   tested with "<", "<=" or "==", no bias, before the prepass stopped or a barrier. */
static int pre_skip_ok(void) {
    return PRE.armed && R.defer && !PRE.stopped && !PRE.barrier && PRE.addr && PRE.epoch == vk_arena_epoch && S.st.depth_test &&
           pre_monotone(S.st.depth_func) && S.st.bias <= 0;
}

/* The draw being prepared (its pipeline's key and push block made): the prepass stopped or barred by it, or its depth
   drawn there too (a plain opaque draw writing the depth through the depth programs: the same position, the same
   model-view and frame block, the same buffer, the skin's palette). */
static void pre_draw(const GfxProg *p, const VkPipeKey *key, const VkPush *pc) {
    int dw = S.st.depth_test && S.st.depth_write, i;
    VkPipeKey dk;
    PRE.draw_in = 0;
    if (!PRE.armed || !R.defer || PRE.stopped) return;
    if (dw && !pre_monotone(S.st.depth_func)) {
        PRE.stopped = PRE.barrier = 1;
        return;
    }
    if (dw && S.st.blend) {
        PRE.stopped = 1;
        return;
    }
    if (!dw || S.st.blend) return;
    if (p) {
        if (p->mod || p->key.test || p->key.f.sky || p->key.f.proj || p->key.f.shadow) return;
    } else if (S.alpha_func != 0 && S.alpha_func != GFX_ALWAYS) {
        return;
    }
    memset(&dk, 0, sizeof(dk));
    dk.prog = (uint16_t)(VK_DEPTH_PROG | (p && p->key.skin ? VK_DEPTH_SKIN : 0));
    dk.depth = 3;
    dk.samples = 1;
    for (i = 0; i < key->nattr; i++) {
        int loc = key->attr[i].loc;
        if (loc == 0 || (p && p->key.skin && (loc == 1 || loc == 9 || loc == 10))) dk.attr[dk.nattr++] = key->attr[i];
    }
    PRE.pipe = vk_pipeline(&dk);
    if (!PRE.pipe) return;
    memset(&PRE.pc, 0, sizeof(PRE.pc));
    memcpy(PRE.pc.mv, pc->mv, sizeof(PRE.pc.mv));
    PRE.pc.p0 = pc->p0;
    PRE.pc.p2 = pc->p2;
    PRE.draw_in = 1;
}

/* ---- the port's rain on the cars (game/gfx.h gfx_rain_car, ~Rain Car Wetness) ----
   The car's block copied into the frame's arena once per car drawn; each part drawn with it a block of its own
   (vk_prog.c RainD: the car's block, the exposure texture's word, the part's first vertex in it, its class), whose
   address goes in VkPush.p2 (the palette's place in the animated men's programs, free in the others). */
static struct {
    VkDeviceAddress car;   /* the car's block (0: none) */
    VkDeviceAddress d;     /* the part's block (0: none: the part drawn as the game draws it) */
    uint32_t *dmap;        /* its words (the glass's added to them: vkg_rain_glass_part) */
    unsigned epoch;        /* the arena's frame they belong to */
    uint32_t maps[4];      /* the tiled maps' words for the car's block (GfxRainCar.tx) */
    float g[4];            /* ~Rain Windscreen: the car's block's g and gx (vk_glass.c) */
    uint32_t gx[4];
    int wet;               /* the car holds water or the rain falls on it (its mean, I or a cell of its map): the rain
                              drawn over its parts whose programs do not read it (RO) */
    int cover_uv;          /* the part's base map's uv pair (vkg_rain_part_cover), -1 none */
} RC;

static void vkg_rain_car(const GfxRainCar *car) {
    VkSpan sp;
    int i;
    RC.car = 0;
    RC.d = 0;
    RC.wet = 0;
    if (!car) return;
    RC.wet = car->k[0] > 0.0f || car->d[0] > 0.0f;
    for (i = 0; i < 256 && !RC.wet; i++) RC.wet = car->map[i] != 0;
    sp = vk_arena(sizeof(*car), 16);
    if (!sp.map) return;
    memcpy(sp.map, car, sizeof(*car));
    memcpy(sp.map + offsetof(GfxRainCar, tx), RC.maps, sizeof(RC.maps));
    memcpy(sp.map + offsetof(GfxRainCar, g), RC.g, sizeof(RC.g));
    memcpy(sp.map + offsetof(GfxRainCar, gx), RC.gx, sizeof(RC.gx));
    RC.car = sp.addr;
    RC.epoch = vk_arena_epoch;
}

static void vkg_rain_part(unsigned tex, int first, int cls) {
    VkSpan sp;
    uint32_t w[12];
    RC.d = 0;
    RC.dmap = 0;
    if (!RC.car || RC.epoch != vk_arena_epoch || !tex || first < 0 || vk_tex_index(tex) < 0) return;
    sp = vk_arena(sizeof(w), 16);
    if (!sp.map) return;
    memset(w, 0, sizeof(w));
    memcpy(w, &RC.car, 8);
    w[2] = tex_word(tex, 0, 0.0f);
    w[3] = (uint32_t)first;
    w[4] = (uint32_t)cls;
    memcpy(sp.map, w, sizeof(w));
    RC.d = sp.addr;
    RC.dmap = (uint32_t *)sp.map;
    RC.cover_uv = -1;
}

/* The share of the part's surface its material draws (game/gfx.h gfx_rain_part_cover), for the rain drawn over it
   (RO): the part's block takes its base map's word, the test's flag (bit 0) and its reference (vk_prog.c RainD ct, cf,
   cref); the alpha's weight (bit 1) is the draw's, set when it is armed. */
static void vkg_rain_part_cover(unsigned map, int uv, float ref) {
    if (!RC.d || !RC.dmap || RC.epoch != vk_arena_epoch) return;
    RC.dmap[9] = 0;
    RC.dmap[10] = 0;
    RC.cover_uv = -1;
    if (!map || vk_tex_index(map) < 0 || uv < 0 || uv > 3) return;
    RC.dmap[9] = tex_word(map, 0, 0.0f);
    RC.dmap[10] = ref >= 0.0f ? 1u : 0u;
    memcpy(&RC.dmap[11], &ref, 4);
    RC.cover_uv = uv;
}

/* ~Rain Windscreen: the part's block (vkg_rain_part, just made) takes the glass's words (vk_prog.c RainD: the atlas
   places' texture, the part's first vertex in it, the flags, the copy's word). Recorded before the draw that reads it:
   the arena's words are read when the frame runs. */
static void vkg_rain_glass_part(unsigned tex, int first, int flags, unsigned copy) {
    if (!RC.d || !RC.dmap || RC.epoch != vk_arena_epoch || !tex || first < 0 || vk_tex_index(tex) < 0 || !RC.gx[0]) return;
    RC.dmap[5] = tex_word(tex, 0, 0.0f);
    RC.dmap[6] = (uint32_t)first;
    RC.dmap[7] = (uint32_t)flags;
    RC.dmap[8] = 0;
    if ((flags & 2) && copy && vk_tex_index(copy) >= 0) RC.dmap[8] = VK_TEX_WORD(vk_tex_index(copy), VK_SAMPLER(0, 0));
    else RC.dmap[7] &= ~2u;
}

/* The windscreen's passes of the frame (vk_glass.c), outside the views, in the rain's zone; its words for the blocks. */
static void vkg_rain_glass(const GfxRainGlass *g) {
    VkCommandBuffer cb;
    uint32_t w[4];
    int was;
    if (!g || SUN.pass || !vk_live()) return;
    memset(RC.gx, 0, sizeof(RC.gx));
    if (!g->maps[0]) {
        vk_glass_frame(0, g, w);
        return;
    }
    rendering_end();
    cb = cmd_draw();
    if (!cb) return;
    was = vkg_gpu_zone(GFX_ZONE_RAIN);
    if (vk_glass_frame(cb, g, w)) {
        memcpy(RC.gx, w, sizeof(RC.gx));
        RC.g[0] = g->s;
        RC.g[1] = sqrtf(g->D < 1.0f ? 1.0f - g->D : 0.0f);
        RC.g[2] = g->I;
        RC.g[3] = 1.0f;
    }
    cmd_forget();
    vkg_gpu_zone(was);
}

/* ~Rain Car Drips: the open glass's drops read back (vk_glass.c). */
static int vkg_rain_glass_escaped(float *out, int cap) {
    return vk_glass_escaped(out, cap);
}

/* The tiled maps' steps of the frame (vk_rain.c), outside the views, in their zone; their words for the cars' blocks. */
static void vkg_rain_maps(const GfxRainMaps *m) {
    VkCommandBuffer cb;
    uint32_t w[3];
    int was, fi;
    if (!m || SUN.pass || !vk_live()) return;
    rendering_end();
    cb = cmd_draw();
    if (!cb) return;
    was = vkg_gpu_zone(GFX_ZONE_RAIN);
    if (vk_rain_maps(cb, m, w)) {
        RC.maps[0] = w[0];
        RC.maps[1] = w[1];
    } else {
        RC.maps[0] = RC.maps[1] = 0;
    }
    fi = m->fixed ? vk_tex_index(m->fixed) : -1;
    RC.maps[2] = fi >= 0 && RC.maps[0] ? VK_TEX_WORD(fi, VK_SAMPLER(1, 2)) : 0;
    cmd_forget();
    vkg_gpu_zone(was);
}

static int vkg_rain_able(void) {
    return 1;
}

/* ~Rain Windscreen: the water drawn over each draw of the active car's glass (vk_prog.c VK_GLASS_PROG), whatever the
   material's program (not a mod's own shader: its position's place in the vertex is its own): right after the draw,
   the same vertices and indices, the part's model-view and frame block (the basic program's draw: the last game
   program's frame block of the pass), premultiplied over, the depth tested as the glass's, not written, two steps
   nearer (the glass's own depth when it writes it: another program's sums). The glass's part block (RC.d) carries its
   places in the atlas and its flags (vkg_rain_glass_part). */
static struct {
    int on;                 /* the draw just prepared is a glass's: its water owed after it */
    VkPipeKey key;
    VkPush pc;
    VkDeviceAddress fp;     /* the last game program's frame block, of the pass fp_cur in the arena's frame fp_epoch */
    unsigned fp_epoch;
    int fp_cur;
    uint64_t draws;
} GO;

static void glass_over_arm(const VkPipeKey *key, const float *mv, VkDeviceAddress fp) {
    int i;
    GO.on = 0;
    if (!fp || !RC.d || !RC.dmap || RC.epoch != vk_arena_epoch || !(RC.dmap[7] & 1u) || !RC.gx[0] || !vk_glass_prog_ready()) return;
    memset(&GO.key, 0, sizeof(GO.key));
    GO.key.prog = VK_GLASS_PROG;
    GO.key.blend = 1;
    GO.key.src = GFX_ONE;
    GO.key.dst = GFX_INV_SRC_ALPHA;
    GO.key.depth = key->depth;
    GO.key.samples = key->samples;
    GO.key.fmt = key->fmt;
    for (i = 0; i < key->nattr; i++) {
        if (key->attr[i].loc == 0) GO.key.attr[GO.key.nattr++] = key->attr[i];
    }
    if (!GO.key.nattr) return;
    memset(&GO.pc, 0, sizeof(GO.pc));
    memcpy(GO.pc.mv, mv, sizeof(GO.pc.mv));
    GO.pc.p0 = fp;
    GO.pc.p2 = RC.d;
    GO.on = 1;
}

/* The same over a mod's draw of the glass: its vertex's arrays are placed by its own shader (prog_vertices), the
   position read here from the layout's first array, at the vertex's start. */
static void glass_over_mod_arm(const VkPipeKey *key, const float *mv, VkDeviceAddress fp) {
    VkPipeKey k = *key;
    k.nattr = 0;
    k.attr[k.nattr++] = (VkAttr){0, VK_FMT_F3, 0};
    glass_over_arm(&k, mv, fp);
}

/* The water's draw after the glass's (type RC_DRAWI, its indices still bound); the state it changes noted in C, which
   the next draw sets back. */
static void glass_over_draw(int type, const RcDraw *d) {
    int v;
    if (!GO.on) return;
    GO.on = 0;
    if (!bind_pipeline(&GO.key, vk_prog_layout())) return;
    if (C.dwrite) {
        v = 0;
        rc_cmd(RC_DWRITE, &v, sizeof(v));
        C.dwrite = 0;
    }
    if (!C.bias_on) {
        v = 1;
        rc_cmd(RC_BIASON, &v, sizeof(v));
        C.bias_on = 1;
    }
    if (C.bias != 2) {
        float b = -2.0f;
        rc_cmd(RC_BIAS, &b, sizeof(b));
        C.bias = 2;
    }
    push(&GO.pc);
    rc_cmd(type, d, sizeof(*d));
    GO.draws++;
}

/* ~Rain Car Wetness drawn over each draw of a car's part whose program does not read it (vk_prog.c VK_RAIN_OVER_PROG,
   vk_prog_reads_rain 2: a mod's own shader, a program of the port's lit by no light): right after the draw, the same
   vertices and indices, the part's model-view, the view's frame block (a mod's program takes it too: vkg_prog_frame),
   the part's block (RC.d: its exposure's texture, first vertex and class), premultiplied over, the depth tested as the
   part's, not written, two steps nearer (another program's sums: a mod's vertex shader makes its position from its
   own registers). Where the material draws (gfx_rain_part_cover): its base map's alpha cut by the material's test as
   its program cuts it, and, on a blended part, the water's share weighted by it as the blend weights the lit programs'
   own water. A lamp's glow or a part that adds its light (GFX_RAIN_LIGHT) takes none. Only while the weather leaves the
   cars wet or the drops fall (the car's block's k.x, its mean wetness, or its rain d.x): in the dry it costs no draw.
   Its state is noted in C as the glass's water's. */
static struct {
    int on;
    VkPipeKey key;
    VkPush pc;
    uint64_t draws, armed;
} RO;

static void rain_over_arm(const VkPipeKey *key, const GfxProg *p, const float *mv, VkDeviceAddress fp) {
    const GfxLayout *l = &p->layout;
    size_t uv_off = 0;
    RO.on = 0;
    if (!fp || !RC.d || !RC.dmap || !RC.car || !RC.wet || RC.epoch != vk_arena_epoch || !p->layout_set) return;
    if (RC.dmap[4] == GFX_RAIN_LIGHT || (key->blend && key->dst == GFX_ONE)) return;
    RO.armed++;
    if (!vk_rain_over_prog_ready()) return;
    /* the base map's uv pair at its place in the vertex (none: the cover not read) */
    if (RC.cover_uv >= 0 && (l->present & (1u << (3 + RC.cover_uv))) && l->off[3 + RC.cover_uv] >= l->off[0]) uv_off = l->off[3 + RC.cover_uv] - l->off[0];
    else RC.dmap[9] = 0;
    /* the water's share weighted by the alpha on a blended part */
    RC.dmap[10] = (RC.dmap[10] & 1u) | (key->blend && key->dst != GFX_ZERO ? 2u : 0u);
    memset(&RO.key, 0, sizeof(RO.key));
    RO.key.prog = VK_RAIN_OVER_PROG;
    RO.key.blend = 1;
    RO.key.src = GFX_ONE;
    RO.key.dst = GFX_INV_SRC_ALPHA;
    RO.key.depth = key->depth;
    RO.key.samples = key->samples;
    RO.key.fmt = key->fmt;
    RO.key.attr[RO.key.nattr++] = (VkAttr){0, VK_FMT_F3, 0};
    RO.key.attr[RO.key.nattr++] = (VkAttr){3, VK_FMT_F2, (uint16_t)(uv_off > 4095 ? 0 : uv_off)};
    memset(&RO.pc, 0, sizeof(RO.pc));
    memcpy(RO.pc.mv, mv, sizeof(RO.pc.mv));
    RO.pc.p0 = fp;
    RO.pc.p2 = RC.d;
    RO.on = 1;
}

static void rain_over_draw(int type, const RcDraw *d) {
    int v;
    if (!RO.on) return;
    RO.on = 0;
    if (!bind_pipeline(&RO.key, vk_prog_layout())) return;
    if (C.dwrite) {
        v = 0;
        rc_cmd(RC_DWRITE, &v, sizeof(v));
        C.dwrite = 0;
    }
    if (!C.bias_on) {
        v = 1;
        rc_cmd(RC_BIASON, &v, sizeof(v));
        C.bias_on = 1;
    }
    if (C.bias != 2) {
        float b = -2.0f;
        rc_cmd(RC_BIAS, &b, sizeof(b));
        C.bias = 2;
    }
    push(&RO.pc);
    rc_cmd(type, d, sizeof(*d));
    RO.draws++;
}

/* A program's frame block for this frame's arena (the sun shadows' block it points to: sh), made once a frame. */
static VkDeviceAddress prog_frame_block(GfxProg *p, VkDeviceAddress sh) {
    if (p->fp_epoch != vk_arena_epoch || p->fp_sun != sh) {
        VkSpan sp = vk_arena(176, 16);
        if (!sp.map) return 0;
        memcpy(sp.map, p->fp, 160);
        memcpy(sp.map + 160, &sh, 8);
        memset(sp.map + 168, 0, 8);
        p->fp_addr = sp.addr;
        p->fp_epoch = vk_arena_epoch;
        p->fp_sun = sh;
    }
    return p->fp_addr;
}

/* Everything a draw needs, recorded; 0 when it cannot be drawn. vcount: vertices reached (client draws). */
static int draw_prepare(int vcount) {
    VkPipeKey key;
    VkBuffer vb = 0;
    VkDeviceSize voff = 0, vstride = 0;
    VkPush pc;
    GfxProg *p = S.prog;
    int u;
    GO.on = 0;
    RO.on = 0;
    /* a sun cascade's pass: its depth only */
    if (SUN.pass) return sun_draw_prepare(vcount);
    rendering_begin();
    if (!F.rendering) return 0;
    memset(&pc, 0, sizeof(pc));
    if (p) {
        key_init(&key, p->id);
        if (!prog_vertices(p, &key, &vb, &voff, &vstride)) return 0;
        if (p->mod) {
            VkDescriptorSet set;
            if (!bind_pipeline(&key, vk_hlsl_layout())) return 0;
            set = vk_hlsl_set(p, S.unit, S.bias, S.addr);
            if (!set) return 0;
            bind_vertices(vb, voff, vstride);
            set_dynamic();
            /* never into the depth prepass (its own programs), but it may stop it */
            if (PRE.armed) pre_draw(p, &key, 0);
            checkpoint(CK_MOD, key.prog, p, 0, 0);
            if (RC.d && RC.dmap && p->fp_set) {
                /* a car's part: the rain over it (RO) and, on the active car's glass, the windscreen's water (GO), each
                   with the view's frame block (its position at the vertex's start: the layout's first array) */
                VkDeviceAddress fp = prog_frame_block(p, sun_block());
                rain_over_arm(&key, p, p->mv, fp);
                glass_over_mod_arm(&key, p->mv, fp);
            }
            return 1;
        }
        if (!p->fp_set || !p->mp_set) return 0;
        {
            /* the frame's block, and the sun shadows' block it points to (the view's: game/gfx.h gfx_sun_shadow_set; its
               copy with the depth prepass's word when the draw may leave a covered fragment's cascades unread) */
            int skip = pre_skip_ok();
            VkDeviceAddress sh = skip ? PRE.addr : sun_block();
            if (skip) PRE.used = 1;
            /* ~Ambient Occlusion: the screen pass's draws read its picture */
            if (AO.armed && PRE.armed && R.defer) sh = ao_block(sh);
            if (PRE.armed) {
                PRE.all_draws++;
                PRE.skips_draws += (unsigned)skip;
            }
            if (!prog_frame_block(p, sh)) return 0;
        }
        if (p->mp_epoch != vk_arena_epoch) {
            size_t mbytes = p->key.f.sky ? sizeof(((GfxSkyParams *)0)->v) : p->key.f.shadow ? 192 : p->key.f.proj == 2 ? 208 : p->key.f.proj ? 96 : p->key.f.omni ? 304 : 96;
            VkSpan sp = vk_arena(mbytes, 16);
            if (!sp.map) return 0;
            memcpy(sp.map, p->mp, mbytes);
            p->mp_addr = sp.addr;
            p->mp_epoch = vk_arena_epoch;
        }
        memcpy(pc.mv, p->mv, sizeof(pc.mv));
        pc.p0 = p->fp_addr;
        pc.p1 = p->mp_addr;
        if (p->key.skin) {
            /* the palette given for this draw (gfx_prog_bones), in this frame's arena */
            if (!p->bones_addr || p->bones_epoch != vk_arena_epoch) return 0;
            pc.p2 = p->bones_addr;
        } else if (RC.d && RC.epoch == vk_arena_epoch) {
            /* ~Rain Car Wetness: a car's part (vkg_rain_part) */
            pc.p2 = RC.d;
        }
        for (u = 0; u < 8; u++) pc.tex[u] = tex_word_addr(S.unit[u], u == p->cube_unit, S.bias[u], S.addr[u]);
        GO.fp = pc.p0;
        GO.fp_epoch = vk_arena_epoch;
        GO.fp_cur = F.cur;
    } else {
        if (!basic_vertices(&key, vcount, &vb, &voff, &vstride)) return 0;
        memcpy(pc.mv, S.mv, sizeof(pc.mv));
        pc.p0 = basic_params();
        if (!pc.p0) return 0;
        pc.tex[0] = tex_word(S.tex_on ? S.unit[0] : 0, 0, S.tex_on ? S.bias[0] : 0.0f);
    }
    if (!bind_pipeline(&key, vk_prog_layout())) return 0;
    bind_vertices(vb, voff, vstride);
    set_dynamic();
    push(&pc);
    if (PRE.armed) pre_draw(p, &key, &pc);
    checkpoint(CK_DRAW, key.prog, p, &pc, 0);
    /* ~Rain Windscreen: a glass of the active car, its water drawn after it (glass_over_draw) */
    if (RC.d && RC.dmap) glass_over_arm(&key, pc.mv, p ? pc.p0 : GO.fp_epoch == vk_arena_epoch && GO.fp_cur == F.cur ? GO.fp : 0);
    /* ~Rain Car Wetness: a car's part whose program of the port's does not read it, the rain drawn over it (RO) */
    if (p && RC.d && RC.dmap && vk_prog_reads_rain(&p->key) == 2) rain_over_arm(&key, p, pc.mv, pc.p0);
    return 1;
}

/* Bytes a buffer holds (its own storage, or its block). */
static VkDeviceSize buf_bytes(unsigned id) {
    Buf *b = buf_of(id);
    Block *k;
    if (!b) return 0;
    if (!b->block) return b->a.size;
    k = block_find(b->block);
    return k ? k->a.size : 0;
}

static unsigned g_index_past;

static void vkg_draw_indexed(int first, int count) {
    VkBuffer ib;
    VkDeviceSize ioff, have;
    if (count <= 0 || first < 0 || !buf_storage(S.ibuf, &ib, &ioff)) return;
    if (!S.prog && (S.client || !S.vbuf)) return; /* client vertices need client indices */
    /* Indices past the buffer's end: the GPU would read whatever follows in its page (the buffers are pieces of
       large pages) and fetch vertices at those values, possibly outside any memory (a fault: the driver resets the
       program's work). Never seen; written to the log and left out (a port's safety, the case being a fault). */
    have = buf_bytes(S.ibuf);
    if ((VkDeviceSize)((uint64_t)first + (uint64_t)count) * 2u > have) {
        if (g_index_past++ < 16u)
            pc_log("vulkan: a draw reads indices %d to %d of a buffer of %u indices (buffer %u): left out", first, first + count - 1,
                   (unsigned)(have / 2u), S.ibuf);
        return;
    }
    if (!draw_prepare(0)) return;
    bind_indices(ib, ioff);
    {
        RcDraw d;
        d.count = (uint32_t)count, d.first = (uint32_t)first;
        rc_cmd(RC_DRAWI, &d, sizeof(d));
        rain_over_draw(RC_DRAWI, &d);
        glass_over_draw(RC_DRAWI, &d);
    }
    vk_stats.draws++;
}

static void vkg_draw_indexed_client(const uint16_t *idx, int count) {
    int i, top = 0;
    VkSpan sp;
    if (count <= 0 || !idx) return;
    for (i = 0; i < count; i++) {
        if (idx[i] > top) top = idx[i];
    }
    if (!draw_prepare(top + 1)) return;
    sp = vk_arena((VkDeviceSize)count * 2u, 16);
    if (!sp.map) return;
    memcpy(sp.map, idx, (size_t)count * 2u);
    bind_indices(sp.buffer, sp.offset);
    {
        RcDraw d;
        d.count = (uint32_t)count, d.first = 0;
        rc_cmd(RC_DRAWI, &d, sizeof(d));
        rain_over_draw(RC_DRAWI, &d);
        glass_over_draw(RC_DRAWI, &d);
    }
    vk_stats.draws++;
}

static void vkg_draw_2d(unsigned tex, const Gfx2DVert *v, int count) {
    VkPipeKey key;
    VkSpan sp;
    VkPush pc;
    GfxProg *was = S.prog;
    if (count <= 0 || !v) return;
    /* As OpenGL: the vertex buffer unbound, position, uv and colour arrays from client memory, the map on unit 0 and
       texturing on; the arrays are switched off after. */
    S.vbuf = 0;
    S.unit[0] = tex;
    if (!S.tex_on) S.bdirty = 1;
    S.tex_on = 1;
    S.prog = 0;
    rendering_begin();
    if (!F.rendering) {
        S.prog = was;
        return;
    }
    sp = vk_arena((VkDeviceSize)count * sizeof(Gfx2DVert), 16);
    if (!sp.map) {
        S.prog = was;
        return;
    }
    memcpy(sp.map, v, (size_t)count * sizeof(Gfx2DVert));
    key_init(&key, 0x8000 | VK_BASIC_UV | VK_BASIC_COL);
    key_attr(&key, 0, VK_FMT_F2, 0);
    key_attr(&key, 3, VK_FMT_F2, 8);
    key_attr(&key, 2, VK_FMT_UNORM4, 16);
    memset(&pc, 0, sizeof(pc));
    memcpy(pc.mv, S.mv, sizeof(pc.mv));
    pc.p0 = basic_params();
    pc.tex[0] = tex_word(tex, 0, 0.0f);
    S.prog = was;
    if (!pc.p0) return;
    if (!bind_pipeline(&key, vk_prog_layout())) return;
    bind_vertices(sp.buffer, sp.offset, sizeof(Gfx2DVert));
    set_dynamic();
    push(&pc);
    checkpoint(CK_2D, key.prog, 0, &pc, 0);
    {
        RcDraw d;
        d.count = (uint32_t)count, d.first = 0;
        rc_cmd(RC_DRAW, &d, sizeof(d));
    }
    vk_stats.draws++;
    S.arrays &= ~(unsigned)(GFX_ARR_POS | GFX_ARR_UV | GFX_ARR_COL);
}

/* Draws of a mod's program, its descriptor set bound (vk_hlsl.c calls this once its set is made). */
void vk_frame_bind_mod_set(VkDescriptorSet set, const uint32_t *offsets, uint32_t n) {
    RcSet s;
    memset(&s, 0, sizeof(s));
    s.layout = vk_hlsl_layout();
    s.set = set;
    s.set1 = vk_tex_set();
    s.n = n > 4 ? 4 : n;
    if (s.n) memcpy(s.offs, offsets, s.n * sizeof(uint32_t));
    rc_cmd(RC_SET, &s, sizeof(s));
    /* set 0 now holds the mod's set: the next draw of a generated program binds the bindless table again */
    C.layout = vk_hlsl_layout();
    C.set_bound = 0;
    C.mod_set = set;
    vk_stats.sets++;
}

/* ---- the device lost, made again (spec_finitions_pc 6.3) ----
   The game under Direct3D 9: at each presentation while its device is lost, TestCooperativeLevel; once a Reset is
   possible, its video memory let go of, Reset with the same parameters, its render targets made again and cleared, its
   buffers filled again from its own copies, Direct3D 9 restoring its managed textures; the session never stops. rfpc:
   at the end of the frame that met VK_ERROR_DEVICE_LOST, everything of the device is let go of (device_drop) and made
   again (device_remake: the device and its swapchain on the same instance, surface and GPU, as Reset keeps the
   Direct3D 9 object; everything from the instance on when that device is refused; then every texture from its CPU copy,
   every buffer from its, the render targets cleared, the programs from their SPIR-V; the pipelines as draws ask for
   them). Every handle the common code holds (textures, buffers, targets, programs, the blocks it writes) stays valid.
   When the device cannot be made yet (the driver still resetting), the game goes on without pictures and it is tried
   again every second (port's choice: the game asks Direct3D at each presentation, cheaply; a device is made in tens
   of ms). */

static void device_drop(void) {
    int k;
    if (VC.device) vkDeviceWaitIdle(VC.device); /* lost: at once; else (a test) the work in flight ends first */
    readback_free();
    vk_mem_release(0, 1);
    vk_tone_drop();
    vk_post_drop();
    vk_rain_drop();
    vk_glass_drop();
    vk_hlsl_drop();
    vk_prog_drop();
    /* the sun's cascades (made again at their size) and the screen's copies, its picture's and its depth's (made again
       when asked) */
    sun_images_free();
    SUN.pass = 0;
    copies_drop();
    /* the cars' cover map (made again when asked) */
    cover_free(1);
    /* the diagnostic's marks of the frames in flight: their arenas go with the device, nothing left to check */
    memset(CK.first, 0, sizeof(CK.first));
    memset(CK.last, 0, sizeof(CK.last));
    for (k = 0; k < TARGETS_MAX; k++) {
        if (g_t[k].used) target_images_free(&g_t[k]);
    }
    for (k = 0; k < g_nbuf; k++) {
        if (g_buf[k].used && g_buf[k].a.page) vk_mem_free_now(&g_buf[k].a);
    }
    vk_tex_drop();
    frame_objects_free();
    /* the wet look's probes in flight: their counters go with the arenas */
    memset((void *)WETP.map, 0, sizeof(WETP.map));
    WETP.addr = 0;
    vk_mem_drop();
    vk_core_drop();
    cmd_forget();
    S.baddr = 0;
    S.bdirty = 1;
    /* (the screen made again with the interface's picture in place) */
    memset(&W, 0, sizeof(W));
}

/* Counts of what was made again, for the log line. */
typedef struct Remade {
    int targets, buffers, buffers_failed;
    uint64_t core_us, tex_us, prog_us, rest_us; /* the time of each part */
} Remade;

static int device_remake(Remade *n) {
    int k, sw = 0, sh = 0;
    uint64_t t0 = thread_now_us();
    memset(n, 0, sizeof(*n));
    if (!vk_core_remake()) return 0;
    n->core_us = thread_now_us() - t0;
    t0 = thread_now_us();
    if (!frame_objects_make() || !vk_mem_remake() || !vk_tex_remake()) return 0;
    n->tex_us = thread_now_us() - t0;
    t0 = thread_now_us();
    if (!vk_prog_remake() || !vk_hlsl_init()) return 0;
    n->prog_us = thread_now_us() - t0;
    t0 = thread_now_us();
    /* the screen at the surface's size, the render targets at theirs, cleared (as the game's restoration) */
    F.surface_n = plat_surface_size(&sw, &sh);
    if (sw <= 0 || sh <= 0) {
        sw = g_t[0].w;
        sh = g_t[0].h;
    }
    if (!screen_make(sw, sh)) return 0;
    if (SUN.side > 0 && SUN.n > 0 && !sun_images()) SUN.side = SUN.n = 0;
    for (k = 1; k < TARGETS_MAX; k++) {
        Target *t = &g_t[k];
        if (!t->used) continue;
        if (target_images_make(t)) {
            vk_tex_target_view(t->tex, t->color, t->cview);
            n->targets++;
        }
    }
    /* the buffers from their CPU copies */
    for (k = 0; k < g_nbuf; k++) {
        Buf *b = &g_buf[k];
        if (!b->used || b->block || !b->stored || b->a.page) continue;
        if (buf_upload(b, b->cpu_bytes, b->cpu)) n->buffers++;
        else n->buffers_failed++;
    }
    cmd_forget();
    S.baddr = 0;
    S.bdirty = 1;
    n->rest_us = thread_now_us() - t0;
    return 1;
}

static void device_after_frame(void) {
    uint64_t now = thread_now_us(), t0;
    Remade n;
    if (VC.surface_lost && vk_live() && !F.dropped) {
        if (!vk_core_surface_remake() && !VC.lost) return; /* tried again at the next frame */
    }
    if (!VC.lost && !F.dropped) return;
    if (F.remake_refused) return;
    if (!F.dropped) {
        if (!vk_mem_can_remake()) {
            /* without VK_EXT_external_memory_host the blocks the CPU writes die with the device, and the common code
               keeps their addresses: the device is not made again (the session goes on without pictures, as before) */
            pc_log("vulkan: the device is not made again: the GPU has no VK_EXT_external_memory_host (the CPU-written blocks would be lost)");
            F.remake_refused = 1;
            return;
        }
        t0 = thread_now_us();
        device_drop();
        F.dropped = 1;
        F.retry_at = 0;
        pc_log("vulkan: the lost device let go of in %.1f ms", (double)(thread_now_us() - t0) / 1000.0);
    }
    if (now < F.retry_at) return;
    t0 = thread_now_us();
    if (!device_remake(&n)) {
        static unsigned fails;
        device_drop();
        F.retry_at = thread_now_us() + 1000000u;
        if (fails++ % 10u == 0u) pc_log("vulkan: the device cannot be made again yet (try %u): tried again in 1 s, the session goes on", fails);
        return;
    }
    F.dropped = 0;
    VC.remade++;
    {
        unsigned tn;
        uint64_t tb, priv = 0, gpu = 0;
        vk_tex_figures(&tn, &tb);
        vk_mem_process(&priv, &gpu);
        pc_log("vulkan: the device made again (loss %u, %u made again) in %.1f ms at frame %u (device to swapchain %.1f, textures %.1f, programs "
               "%.1f, targets and buffers %.1f): %u textures (%u MiB) from their copies, %d buffers (%d failed), %d render targets cleared, %d "
               "programs; process memory %u MiB, GPU memory used %u MiB",
               VC.losses, VC.remade, (double)(thread_now_us() - t0) / 1000.0, F.frame, (double)n.core_us / 1000.0, (double)n.tex_us / 1000.0,
               (double)n.prog_us / 1000.0, (double)n.rest_us / 1000.0, tn, (unsigned)(tb >> 20), n.buffers, n.buffers_failed, n.targets + 1,
               vk_prog_count(), (unsigned)(priv >> 20), (unsigned)(gpu >> 20));
    }
}

/* Test command "gpuaddr" (window.txt, plat_pc_input.c): what held a GPU address, as at a loss; 0: the ranges bound
   now (with Checkpoints, vk_core.c). */
void pc_gfx_test_addr(unsigned long long addr) {
    if (addr) vk_core_addr_report((uint64_t)addr, 1, "test command");
    else vk_core_addr_list();
}

/* Test commands (window.txt, plat_pc_input.c): "devicelost" makes the next presentation answer VK_ERROR_DEVICE_LOST,
   "surfacelost" the next acquisition VK_ERROR_SURFACE_LOST_KHR; the port then does what it does after a real loss. */
void pc_gfx_test_lost(int surface) {
    if (surface) VC.test_surface_lost = 1;
    else VC.test_lost = 1;
}

/* Test command "recthreads N" (window.txt): the passes recorded by N workers from the next frame (0: none; at most
   those RecordThreads made), to compare the two ways on one frozen picture. */
void pc_gfx_test_record(int workers) {
    R.want = workers < 0 ? 0 : workers;
}

/* ---- read-back ---- */

/* The read-back's buffer: in the system's cached memory, kept from one read to the next (the frame's arena may be the
   GPU's own memory seen through the bus, which the CPU reads very slowly: a 4K picture took about a second). */
static struct {
    VkBuffer buffer;
    VkDeviceMemory memory;
    uint8_t *map;
    VkDeviceSize size;
    int coherent;
} RB;

/* The diagnostic option Checkpoints: the port's object at an offset of one of its memories (vk_core_addr_report): the
   page or chunk (vk_mem_addr_owner), then the texture, target, copy, cascades, buffer or block whose piece holds it. */
static int alloc_holds(const VkAlloc *a, VkDeviceMemory memory, VkDeviceSize offset) {
    return a->page && a->memory == memory && offset >= a->offset && offset < a->offset + a->size;
}

void vk_frame_addr_owner(VkDeviceMemory memory, VkDeviceSize offset, char *out, size_t cap) {
    char what[160];
    int i, found = 0;
    size_t len;
    what[0] = 0;
    if (memory == RB.memory && memory) {
        snprintf(out, cap, "the read-back's buffer (%u KiB)", (unsigned)(RB.size >> 10));
        return;
    }
    if (!vk_mem_addr_owner(memory, offset, out, cap)) snprintf(out, cap, "a memory not of the port's pages or chunks");
    for (i = 0; i < VK_TEX_MAX && !found; i++) {
        const char *n;
        if (!alloc_holds(&vk_tex[i].mem, memory, offset)) continue;
        n = vk_tex_name(i);
        snprintf(what, sizeof(what), "texture #%d %s (%dx%d%s%s)", i + 1, n && n[0] ? n : "", vk_tex[i].w, vk_tex[i].h, vk_tex[i].cube ? ", cube" : "",
                 vk_tex[i].used ? "" : ", let go of");
        found = 1;
    }
    for (i = 0; i < TARGETS_MAX && !found; i++) {
        const Target *t = &g_t[i];
        const char *part = alloc_holds(&t->cmem, memory, offset) ? "colour" : alloc_holds(&t->dmem, memory, offset) ? "depth"
                           : alloc_holds(&t->rmem, memory, offset)                                                 ? "resolved picture"
                                                                                                                  : 0;
        if (!part) continue;
        snprintf(what, sizeof(what), "%s %d's %s (%dx%d, %d samples%s)", i ? "render target" : "the screen, target", i, part, t->w, t->h, t->samples,
                 t->used ? "" : ", not in use");
        found = 1;
    }
    if (!found && alloc_holds(&SCOPY.mem, memory, offset)) snprintf(what, sizeof(what), "the screen's copy (%dx%d)", SCOPY.w, SCOPY.h), found = 1;
    if (!found && alloc_holds(&TCOPY.mem, memory, offset)) snprintf(what, sizeof(what), "a render target's copy (%dx%d)", TCOPY.w, TCOPY.h), found = 1;
    if (!found && alloc_holds(&DCOPY.mem, memory, offset)) snprintf(what, sizeof(what), "the depth's copy (%dx%d)", DCOPY.w, DCOPY.h), found = 1;
    if (!found && alloc_holds(&SUN.mem, memory, offset)) snprintf(what, sizeof(what), "the sun's cascades (%d of %d)", SUN.n, SUN.side), found = 1;
    for (i = 0; i < g_nbuf && !found; i++) {
        if (!g_buf[i].used || !alloc_holds(&g_buf[i].a, memory, offset)) continue;
        snprintf(what, sizeof(what), "buffer %d (%u KiB)", i + 1, (unsigned)(g_buf[i].a.size >> 10));
        found = 1;
    }
    for (i = 0; i < g_nblocks && !found; i++) {
        if (!alloc_holds(&g_blocks[i].a, memory, offset)) continue;
        snprintf(what, sizeof(what), "block %d the CPU writes (%u KiB)", i, (unsigned)(g_blocks[i].a.size >> 10));
        found = 1;
    }
    len = strlen(out);
    if (found) snprintf(out + len, cap - len, ": %s", what);
}

static void readback_free(void) {
    if (VC.device) {
        if (RB.map) vkUnmapMemory(VC.device, RB.memory);
        if (RB.buffer) vkDestroyBuffer(VC.device, RB.buffer, 0);
        if (RB.memory) vkFreeMemory(VC.device, RB.memory, 0);
    }
    memset(&RB, 0, sizeof(RB));
}

static int readback_buffer(VkDeviceSize size) {
    VkBufferCreateInfo bi;
    VkMemoryRequirements req;
    VkMemoryAllocateInfo ai;
    uint32_t type;
    void *m = 0;
    if (RB.buffer && RB.size >= size) return 1;
    readback_free();
    memset(&bi, 0, sizeof(bi));
    bi.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bi.size = size;
    bi.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    if (vkCreateBuffer(VC.device, &bi, 0, &RB.buffer) != VK_SUCCESS) return 0;
    vkGetBufferMemoryRequirements(VC.device, RB.buffer, &req);
    type = vk_core_memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_CACHED_BIT, 0);
    if (type == UINT32_MAX)
        type = vk_core_memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (type == UINT32_MAX) type = vk_core_memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT, 0);
    memset(&ai, 0, sizeof(ai));
    ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = type;
    if (type == UINT32_MAX || vkAllocateMemory(VC.device, &ai, 0, &RB.memory) != VK_SUCCESS) {
        readback_free();
        return 0;
    }
    vkBindBufferMemory(VC.device, RB.buffer, RB.memory, 0);
    vk_core_name(VK_OBJECT_TYPE_DEVICE_MEMORY, (uint64_t)(uintptr_t)RB.memory, "the read-back's buffer (%u KiB)", (unsigned)(req.size >> 10));
    if (vkMapMemory(VC.device, RB.memory, 0, VK_WHOLE_SIZE, 0, &m) != VK_SUCCESS) {
        readback_free();
        return 0;
    }
    RB.map = m;
    RB.size = size;
    RB.coherent = (VC.memprops.memoryTypes[type].propertyFlags & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) != 0;
    return 1;
}

static int vkg_read_pixels(int x, int y, int w, int h, uint8_t *rgba) {
    /* The screen's pixels (the window's, y from the bottom row) as drawn so far. */
    Target *s = &g_t[0];
    VkCommandBuffer cb;
    VkBufferImageCopy rg;
    int row;
    VkImage final;
    if (!F.ready || !vk_live() || w <= 0 || h <= 0 || x < 0 || y < 0 || x + w > s->w || y + h > s->h) return 0;
    if (!readback_buffer((VkDeviceSize)w * (VkDeviceSize)h * 4u)) return 0;
    cb = cmd_draw();
    if (!cb) return 0;
    rendering_end();
    world_finish();
    final = screen_final(cb);
    memset(&rg, 0, sizeof(rg));
    rg.bufferOffset = 0;
    rg.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    rg.imageSubresource.layerCount = 1;
    rg.imageOffset.x = x;
    rg.imageOffset.y = s->h - (y + h);
    rg.imageExtent.width = (uint32_t)w;
    rg.imageExtent.height = (uint32_t)h;
    rg.imageExtent.depth = 1;
    vkCmdCopyImageToBuffer(cb, final, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, RB.buffer, 1, &rg);
    flush_now();
    if (!RB.coherent) {
        VkMappedMemoryRange mr;
        memset(&mr, 0, sizeof(mr));
        mr.sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE;
        mr.memory = RB.memory;
        mr.size = VK_WHOLE_SIZE;
        vkInvalidateMappedMemoryRanges(VC.device, 1, &mr);
    }
    /* rows from the bottom, as OpenGL's glReadPixels */
    for (row = 0; row < h; row++) memcpy(rgba + (size_t)row * (size_t)w * 4, RB.map + (size_t)(h - 1 - row) * (size_t)w * 4, (size_t)w * 4);
    return 1;
}

/* ---- memory and counts ---- */

static uint64_t vkg_mem_free(void) {
    uint64_t used[VK_POOLS], pages[VK_POOLS], heap = 0;
    uint32_t i;
    for (i = 0; i < VC.memprops.memoryHeapCount; i++) {
        if ((VC.memprops.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) && VC.memprops.memoryHeaps[i].size > heap)
            heap = VC.memprops.memoryHeaps[i].size;
    }
    vk_mem_figures(used, pages);
    return heap > pages[0] + pages[2] ? heap - pages[0] - pages[2] : 0;
}

static void vkg_mem_heaps(char *out, size_t cap) {
    uint64_t used[VK_POOLS], pages[VK_POOLS], tb, priv = 0, gpu = 0;
    unsigned tn;
    vk_mem_figures(used, pages);
    vk_tex_figures(&tn, &tb);
    /* The process's private memory and the programs alive: what a change of series must leave as a start would
       (~Series Refresh, docs/PORTING.md "Change of series (port choice)"). */
    vk_mem_process(&priv, &gpu);
    snprintf(out, cap,
             "gpu: vertex and index buffers %u MiB in %u MiB of pages, CPU-written blocks %u KiB in %u MiB, images %u MiB in %u MiB (%u textures, "
             "%u MiB), %u MiB of the GPU free; programs %d; process %u MiB",
             (unsigned)(used[0] >> 20), (unsigned)(pages[0] >> 20), (unsigned)(used[1] >> 10), (unsigned)(pages[1] >> 20), (unsigned)(used[2] >> 20),
             (unsigned)(pages[2] >> 20), tn, (unsigned)(tb >> 20), (unsigned)(vkg_mem_free() >> 20), vk_prog_alive(), (unsigned)(priv >> 20));
}

static void vkg_stats_lines(void (*log)(const char *line)) {
    char line[600];
    unsigned n = vk_stats.frames ? vk_stats.frames : 1, nt = vk_stats.frames_timed ? (unsigned)vk_stats.frames_timed : 1;
    snprintf(line, sizeof(line),
             "prof vk: %u frames; CPU: recording %.2f ms a frame (from its first command to its submission), submit %.2f ms, acquire %.2f ms, present "
             "%.2f ms; GPU %.2f ms a frame (max %.2f); %.0f draws, %.0f pipeline binds a frame; pipelines made %u, mod descriptor sets %.0f a frame; "
             "uploads %u (%.1f MiB), staging %.1f MiB, flushes %u; arena %.0f KiB a frame; screen %dx%d, %d samples (%u resolves), frames dropped "
             "(Delay Video Swap) %u",
             vk_stats.frames, (double)vk_stats.record_us / 1000.0 / n, (double)vk_stats.submit_us / 1000.0 / n, (double)vk_stats.acquire_us / 1000.0 / n,
             (double)vk_stats.present_us / 1000.0 / n, (double)vk_stats.gpu_ns / 1e6 / nt, (double)vk_stats.gpu_ns_max / 1e6,
             (double)vk_stats.draws / n, (double)vk_stats.pipeline_binds / n, vk_stats.pipelines_made, (double)vk_stats.sets / n, vk_stats.uploads,
             (double)vk_stats.upload_bytes / 1048576.0, (double)vk_staging_total / 1048576.0, vk_stats.flushes,
             (double)vk_arena_used(F.slot ^ 1) / 1024.0, g_t[0].w, g_t[0].h, g_t[0].samples, vk_stats.resolves, vk_stats.dropped);
    if (log) log(line);
    if (VC.validation) {
        snprintf(line, sizeof(line), "prof vk: validation so far: %u errors, %u warnings", VC.errors, VC.warnings);
        if (log) log(line);
    }
    if (VC.lost) {
        /* The GPU timings stop with it (no fence reached, no timestamp read: "GPU 0.00 ms a frame (max 0.00)"). */
        snprintf(line, sizeof(line), "prof vk: the device is lost since frame %u (VK_ERROR_DEVICE_LOST): nothing is drawn%s", VC.lost_frame,
                 F.remake_refused ? " (not made again)" : ", made again as soon as it can be");
        if (log) log(line);
    }
    {
        char pl[300];
        vk_pipeline_stats(pl, sizeof(pl));
        snprintf(line, sizeof(line), "prof vk: %s; passes cut %u, secondaries %u, the main thread's wait %.2f ms (RecordThreads: %d workers)", pl,
                 vk_stats.rec_passes, vk_stats.rec_chunks, (double)vk_stats.rec_wait_us / 1000.0, R.workers);
        if (log) log(line);
    }
    if (VC.losses) {
        snprintf(line, sizeof(line), "prof vk: devices lost %u, made again %u", VC.losses, VC.remade);
        if (log) log(line);
    }
    if (g_index_past) {
        snprintf(line, sizeof(line), "prof vk: draws reading indices past their buffer (left out) %u so far", g_index_past);
        if (log) log(line);
    }
    if (PRE.frames) {
        /* the depth prepass (PRE): its passes, their draws, the lit draws that took its word */
        snprintf(line, sizeof(line),
                 "prof vk: the depth prepass: %llu screen passes with a 3D view, %llu drawn (%.0f draws each), %llu stopped by a blended draw writing "
                 "the depth; lit draws of those passes %llu, %llu of them reading it",
                 (unsigned long long)PRE.frames, (unsigned long long)PRE.runs, PRE.runs ? (double)PRE.sum_draws / (double)PRE.frames : 0.0,
                 (unsigned long long)PRE.stops, (unsigned long long)PRE.all_draws, (unsigned long long)PRE.skips_draws);
        if (log) log(line);
        PRE.frames = PRE.runs = PRE.sum_draws = PRE.stops = PRE.all_draws = PRE.skips_draws = 0;
    }
    if (RO.draws || GO.draws || RO.armed) {
        /* the rain on the cars drawn over the parts whose programs do not read it (RO), the windscreen's water (GO) */
        snprintf(line, sizeof(line), "prof vk: the rain over the cars' parts whose programs do not read it %.1f draws a frame (%.1f asked), the windscreen's water %.1f",
                 (double)RO.draws / n, (double)RO.armed / n, (double)GO.draws / n);
        if (log) log(line);
        RO.draws = GO.draws = RO.armed = 0;
    }
    {
        unsigned made = vk_stats.pipelines_made;
        memset(&vk_stats, 0, sizeof(vk_stats));
        vk_stats.pipelines_made = made;
        vk_staging_total = 0;
    }
}

static void vkg_stats_tail(char *out, size_t cap) {
    unsigned tn;
    uint64_t tb;
    vk_tex_figures(&tn, &tb);
    snprintf(out, cap, "Vulkan textures %u (%u MiB)", tn, (unsigned)(tb >> 20));
}

/* ---- programs (vk_prog.c) and textures (vk_tex.c) behind the table ---- */

GfxProg *vk_prog_make(const GfxProgDesc *d, const char *what); /* vk_prog.c */
void vk_prog_status(char *out, size_t cap);
int vk_prog_cache_hits(void);
void vk_prog_limits(char *out, size_t cap);

static GfxProg *vkg_prog_make(const GfxProgDesc *d, const char *what) {
    return vk_prog_make(d, what);
}
static GfxProg *vkg_prog_make_mod(const struct HlslShader *s) {
    return vk_hlsl_make(s);
}
static void vkg_prog_free(GfxProg *p) {
    /* no longer the program bound */
    if (p && S.prog == p) S.prog = 0;
    vk_prog_free(p);
}
static void vkg_prog_status(char *out, size_t cap) {
    vk_prog_status(out, cap);
}
static int vkg_prog_cache_hits(void) {
    return vk_prog_cache_hits();
}
static void vkg_prog_limits(char *out, size_t cap) {
    vk_prog_limits(out, cap);
}
static GlTex vkg_tex_rgba_mips(const uint8_t *rgba, int w, int h, int repeat, int mips) {
    return vk_tex_rgba_mips(rgba, w, h, repeat, mips);
}
static GlTex vkg_tex_file(const char *name, const uint8_t *data, size_t size, int repeat, int mip_mode, int skip, int plain, uint32_t key) {
    return vk_tex_file(name, data, size, repeat, mip_mode, skip, plain, key);
}
static GlTex vkg_tex_stage(const char *name, const uint8_t *data, size_t size, int skip, int mip_mode, uint32_t key) {
    return vk_tex_stage(name, data, size, skip, mip_mode, key);
}
static GlTex vkg_tex_stage_rgba(const char *name, uint8_t **rgba, int w, int h, int skip) {
    return vk_tex_stage_rgba(name, rgba, w, h, skip);
}
static unsigned vkg_tex_cube(const uint8_t *data, size_t size) {
    return vk_tex_cube(data, size);
}
/* A reflection mapper's cube (gfx.h): the six faces' pictures copied into the cube's layers by the GPU, in the frame's
   order (after the faces were drawn, before the views that read the cube). */
static unsigned vkg_cube_from_targets(unsigned cube, const GlTarget faces[6], int n) {
    VkCommandBuffer cb;
    VkImageCopy reg[6];
    VkImage dst;
    int i, ci;
    if (!cube) cube = vk_tex_cube_blank(n);
    /* the device lost: nothing copied (the cube is made again cleared with it, as the faces) */
    if (!cube || !faces || !vk_live()) return cube;
    ci = vk_tex_index(cube);
    if (ci < 0 || !vk_tex[ci].cube || vk_tex[ci].w != n || !vk_tex[ci].image) return cube;
    for (i = 0; i < 6; i++) {
        int t = (int)faces[i].fbo;
        if (t <= 0 || t >= TARGETS_MAX || !g_t[t].used || !g_t[t].color || g_t[t].w != n || g_t[t].h != n) return cube;
    }
    rendering_end();
    cb = F.open ? cmd_draw() : vk_cmd_upload();
    if (!cb) return cube;
    dst = vk_tex[ci].image;
    memset(reg, 0, sizeof(reg));
    for (i = 0; i < 6; i++) {
        Target *t = &g_t[faces[i].fbo];
        vk_barrier(cb, t->color, VK_IMAGE_ASPECT_COLOR_BIT, 1, 1, t->clayout, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                   VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                   VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
        t->clayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        reg[i].srcSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        reg[i].srcSubresource.layerCount = 1;
        reg[i].dstSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        reg[i].dstSubresource.baseArrayLayer = (uint32_t)i;
        reg[i].dstSubresource.layerCount = 1;
        reg[i].extent.width = (uint32_t)n;
        reg[i].extent.height = (uint32_t)n;
        reg[i].extent.depth = 1;
    }
    vk_barrier(cb, dst, VK_IMAGE_ASPECT_COLOR_BIT, 1, 6, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
               VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
               VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
    for (i = 0; i < 6; i++) {
        Target *t = &g_t[faces[i].fbo];
        vkCmdCopyImage(cb, t->color, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, dst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &reg[i]);
    }
    vk_barrier(cb, dst, VK_IMAGE_ASPECT_COLOR_BIT, 1, 6, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
               VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
               VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
    for (i = 0; i < 6; i++) {
        Target *t = &g_t[faces[i].fbo];
        vk_barrier(cb, t->color, VK_IMAGE_ASPECT_COLOR_BIT, 1, 1, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                   VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_READ_BIT,
                   VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
        t->clayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    }
    return cube;
}
static GlTex vkg_tex_face(const uint8_t *rgba, int w, int h) {
    return vk_tex_face(rgba, w, h);
}
static int vkg_tex_write_rect(unsigned tex, int w, int h, const uint8_t *rgba, int x0, int y0, int x1, int y1) {
    return vk_tex_write_rect(tex, w, h, rgba, x0, y0, x1, y1);
}
static void vkg_tex_repeat(unsigned tex, int repeat) {
    vk_tex_repeat(tex, repeat);
}
static void vkg_tex_free(unsigned tex) {
    int i;
    for (i = 0; i < 8; i++) {
        if (S.unit[i] == tex) S.unit[i] = 0;
    }
    vk_tex_free(tex);
}
static uint32_t vkg_tex_texel(unsigned tex, int w, int x, int y) {
    (void)tex, (void)w, (void)x, (void)y;
    return 0;
}

const GfxBackend gfx_vk_backend = {
    "vulkan",
#define GFX_ENTRY(ret, name, params, args) vkg_##name,
    GFX_BACKEND_API(GFX_ENTRY)
#undef GFX_ENTRY
};

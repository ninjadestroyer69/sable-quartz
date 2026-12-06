/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

/*
 * What the files of the Vulkan renderer share (platforms/pc/src/vulkan; docs/PORTING_PC.md "Rendering (step C)"):
 *   vk_core.c   the instance, the device, the swapchain, the functions loaded one by one;
 *   vk_mem.c    GPU memory in pages shared out, the per-frame arenas the CPU writes, the staging of uploads, the
 *               resources given back once the frames that used them are done;
 *   vk_frame.c  frames, command buffers, submissions, passes, render targets, states, the draws, read-back, captures;
 *   vk_tex.c    textures in the files' formats (BC1 to BC3 as stored, levels, skip, cube maps), the bindless table;
 *   vk_prog.c   the programs: GLSL written from each description, glslang loaded at run time, the SPIR-V cache, the
 *               pipelines and their cache;
 *   vk_hlsl.c   the mods' HLSL shaders compiled by glslang's HLSL front end;
 *   vk_tone.c   the port's tone mapping (~Tone Mapping): GT7's curve baked into a table, the pass that brings the
 *               world's HDR picture to the screen;
 *   vk_post.c   the sky's effects over the world's picture (~Sky Haze, ~Sun Shafts, ~Lens Flare, ~Auto Exposure):
 *               the air's picture, the measure and the eye's adaptation, read by vk_tone.c's pass of the effects.
 */

#include "gfx_pc.h"

#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>

#include <stddef.h>
#include <stdint.h>

/* ---- the functions, loaded from the loader SDL opens (no link to vulkan-1.lib) ---- */

#define VK_GLOBAL(X) X(vkCreateInstance) X(vkEnumerateInstanceLayerProperties) X(vkEnumerateInstanceExtensionProperties) \
    X(vkEnumerateInstanceVersion)
#define VK_INSTANCE(X) X(vkDestroyInstance) X(vkEnumeratePhysicalDevices) X(vkGetPhysicalDeviceProperties) \
    X(vkGetPhysicalDeviceProperties2) X(vkGetPhysicalDeviceFeatures2) X(vkGetPhysicalDeviceMemoryProperties) \
    X(vkGetPhysicalDeviceMemoryProperties2) X(vkGetPhysicalDeviceFormatProperties) X(vkGetPhysicalDeviceImageFormatProperties) \
    X(vkGetPhysicalDeviceQueueFamilyProperties) X(vkGetPhysicalDeviceSurfaceSupportKHR) \
    X(vkGetPhysicalDeviceSurfaceCapabilitiesKHR) X(vkGetPhysicalDeviceSurfaceFormatsKHR) \
    X(vkGetPhysicalDeviceSurfacePresentModesKHR) X(vkEnumerateDeviceExtensionProperties) X(vkCreateDevice) \
    X(vkGetDeviceProcAddr) X(vkDestroySurfaceKHR) X(vkCreateDebugUtilsMessengerEXT) X(vkDestroyDebugUtilsMessengerEXT)
#define VK_DEVICE(X) X(vkDestroyDevice) X(vkGetDeviceQueue) X(vkCreateSwapchainKHR) X(vkDestroySwapchainKHR) \
    X(vkGetSwapchainImagesKHR) X(vkAcquireNextImageKHR) X(vkQueuePresentKHR) X(vkCreateCommandPool) \
    X(vkDestroyCommandPool) X(vkResetCommandPool) X(vkAllocateCommandBuffers) X(vkBeginCommandBuffer) \
    X(vkEndCommandBuffer) X(vkCmdPipelineBarrier2) X(vkCmdClearColorImage) X(vkCmdClearDepthStencilImage) X(vkQueueSubmit) \
    X(vkQueueWaitIdle) X(vkCreateSemaphore) X(vkDestroySemaphore) X(vkCreateFence) X(vkDestroyFence) X(vkWaitForFences) \
    X(vkResetFences) X(vkGetFenceStatus) X(vkDeviceWaitIdle) X(vkAllocateMemory) X(vkFreeMemory) X(vkMapMemory) X(vkUnmapMemory) X(vkInvalidateMappedMemoryRanges) X(vkCreateBuffer) \
    X(vkDestroyBuffer) X(vkGetBufferMemoryRequirements) X(vkBindBufferMemory) X(vkGetBufferDeviceAddress) X(vkCreateImage) \
    X(vkDestroyImage) X(vkGetImageMemoryRequirements) X(vkBindImageMemory) X(vkCreateImageView) X(vkDestroyImageView) \
    X(vkCreateSampler) X(vkDestroySampler) X(vkCreateDescriptorSetLayout) X(vkDestroyDescriptorSetLayout) \
    X(vkCreateDescriptorPool) X(vkDestroyDescriptorPool) X(vkResetDescriptorPool) X(vkAllocateDescriptorSets) \
    X(vkUpdateDescriptorSets) X(vkCreatePipelineLayout) X(vkDestroyPipelineLayout) X(vkCreateShaderModule) \
    X(vkDestroyShaderModule) X(vkCreateGraphicsPipelines) X(vkDestroyPipeline) X(vkCreatePipelineCache) \
    X(vkDestroyPipelineCache) X(vkGetPipelineCacheData) X(vkCmdBeginRendering) X(vkCmdEndRendering) X(vkCmdBindPipeline) \
    X(vkCmdBindDescriptorSets) X(vkCmdBindVertexBuffers2) X(vkCmdBindIndexBuffer) X(vkCmdPushConstants) X(vkCmdSetViewport) \
    X(vkCmdSetScissor) X(vkCmdSetCullMode) X(vkCmdSetFrontFace) X(vkCmdSetDepthTestEnable) X(vkCmdSetDepthWriteEnable) \
    X(vkCmdSetDepthCompareOp) X(vkCmdSetDepthBiasEnable) X(vkCmdSetDepthBias) X(vkCmdDrawIndexed) X(vkCmdDraw) \
    X(vkCmdClearAttachments) X(vkCmdCopyBufferToImage) X(vkCmdCopyImage) X(vkCmdCopyImageToBuffer) X(vkCmdBlitImage) X(vkCmdCopyBuffer) X(vkCmdResolveImage) \
    X(vkCmdWriteTimestamp2) X(vkCmdExecuteCommands) X(vkCreateQueryPool) X(vkDestroyQueryPool) X(vkGetQueryPoolResults) X(vkCmdResetQueryPool)

#define VK_DECLARE(f) extern PFN_##f f;
VK_GLOBAL(VK_DECLARE)
VK_INSTANCE(VK_DECLARE)
VK_DEVICE(VK_DECLARE)
#undef VK_DECLARE
/* The diagnostic option Checkpoints: a name given to a Vulkan object for the address journal (vkSetDebugUtilsObjectNameEXT,
   nothing without VC.addr_report); what held a GPU address, written to the log (a fault's address: vk_core_fault; the
   test command "gpuaddr"). vk_frame_addr_owner: the port's object at that offset of a memory it allocated (vk_frame.c,
   vk_mem.c), "" if none. */
void vk_core_name(VkObjectType type, uint64_t handle, const char *fmt, ...);
void vk_core_addr_report(uint64_t addr, uint64_t prec, const char *what);
void vk_core_addr_list(void);
void vk_frame_addr_owner(VkDeviceMemory memory, VkDeviceSize offset, char *out, size_t cap);
int vk_mem_addr_owner(VkDeviceMemory memory, VkDeviceSize offset, char *out, size_t cap);
/* VK_EXT_external_memory_host's query, loaded when the device has the extension (VC.host_import). */
extern PFN_vkGetMemoryHostPointerPropertiesEXT vk_host_pointer_properties;
/* VK_NV_device_diagnostic_checkpoints' functions, loaded with the option Checkpoints (VC.checkpoints). */
extern PFN_vkCmdSetCheckpointNV vk_cmd_checkpoint;
extern PFN_vkGetQueueCheckpointDataNV vk_checkpoint_data;

/* ---- the device (vk_core.c) ---- */

enum { VK_FRAMES = 2, VK_IMAGES_MAX = 8, VK_THREADS_MAX = 8 };

typedef struct VkCore {
    struct SDL_Window *window;
    VkInstance instance;
    VkDebugUtilsMessengerEXT messenger, messenger_addr; /* the layer's; the address reports' (Checkpoints) */
    VkSurfaceKHR surface;
    VkPhysicalDevice gpu;
    VkPhysicalDeviceProperties props;
    VkPhysicalDeviceMemoryProperties memprops;
    VkDevice device;
    uint32_t family;
    VkQueue queue;
    int has_budget;           /* VK_EXT_memory_budget */
    int depth_clamp;          /* the depth clamp (the sun's cascades: the casters toward the sun kept at depth 0) */
    int frag_atomics;         /* the pixel programs' stores and atomics (the wet look's probe, vk_frame.c WETP) */
    VkFormat depth_format;    /* D24X8 (the game's), else D24S8, else D32 (float) */
    int samples;              /* the screen's samples: FSAA as MSAA (1: none), spec_pc_video 1.5, 7.2 */
    int fsaa;                 /* the FSAA it comes from */
    unsigned sample_counts;   /* the counts the GPU has for the screen's colour and depth together */
    /* the swapchain */
    VkSwapchainKHR swapchain;
    VkFormat format;
    VkExtent2D extent;
    uint32_t image_count;
    VkImage images[VK_IMAGES_MAX];
    VkSemaphore rendered[VK_IMAGES_MAX]; /* one per swapchain picture: presentation may still hold the one before */
    int vsync, tearing, stale, present_fifo;
    int fs_mode; /* the swapchain made for a window in full screen (its present mode follows the game's rule) */
    /* VK_EXT_full_screen_exclusive with the exclusive full screen (options ExclusiveFullscreen, UseConfigVideoMode):
       fse the extension on, fse_app the swapchain made application-controlled, fse_held the mode acquired. */
    int fse, fse_app, fse_held;
    int validation;           /* 1 the Khronos layer with its synchronisation checks; 2 with its GPU-assisted checks */
    unsigned errors, warnings;
    /* VK_ERROR_DEVICE_LOST met (the graphics driver reset the GPU, or the test command "devicelost"): lost, at the frame
       lost_frame (vk_core_lost); the device is made again at a frame's end (vk_frame.c, as the game's Reset). losses:
       the losses met so far, remade: the devices made again. */
    int lost;
    unsigned lost_frame, losses, remade;
    /* the test commands (window.txt "devicelost", "surfacelost"): the next submission is taken as lost, the next
       acquisition as VK_ERROR_SURFACE_LOST_KHR */
    int test_lost, test_surface_lost;
    int simulated; /* the loss being noted is the test command's (the device is not lost: no fault to ask about) */
    /* VK_ERROR_SURFACE_LOST_KHR met: the surface and its swapchain are made again at the frame's end */
    int surface_lost;
    /* VK_EXT_device_fault on: what the driver says of a loss is written (vk_core_fault) */
    int fault;
    /* VK_EXT_external_memory_host on: the blocks the CPU writes live in the program's own memory, imported (vk_mem.c),
       so that their addresses outlive a device made again */
    int host_import;
    VkDeviceSize host_align;
    /* VK_NV_device_diagnostic_checkpoints with the diagnostic option Checkpoints=1 (rfpc.ini, off by default): a mark
       before each draw and copy, the last ones the GPU reached written at a loss (vk_frame_checkpoints) */
    int checkpoints;
    /* The diagnostic option Robustness (rfpc.ini, 0 by default): what the device was made with, a mask: 1 the buffers'
       bounds (robustBufferAccess, and robustBufferAccess2 with VK_EXT_robustness2), 2 the images' (robustImageAccess, and
       robustImageAccess2), 4 null descriptors (nullDescriptor) */
    int robust;
    /* With Checkpoints: VK_EXT_device_address_binding_report on, every GPU address range the driver binds and lets go
       of kept in a ring (vk_core_addr_*), the port's memory named (vk_core_name); messenger_for_report: the instance's
       debug utils and messenger_addr made for it (also without the validation layer) */
    int addr_report, messenger_for_report;
    char device_name[256];
    unsigned api;
} VkCore;
extern VkCore VC;

/* A result of the queue, a fence, the acquisition or the presentation: VK_ERROR_DEVICE_LOST is written to log.txt once a
   loss (where, the frame), and kept (VC.lost, the "prof vk:" line) until the device is made again. */
void vk_core_lost(VkResult r, const char *where, unsigned frame);
/* 1 while the device can be given work (made, not lost). */
static inline int vk_live(void) {
    return VC.device && !VC.lost;
}
/* What VK_EXT_device_fault tells of the loss, to log.txt (before the device is let go of). */
void vk_core_fault(void);
/* With the option Checkpoints: the marks the GPU reached last and the draws they stand for, to log.txt (vk_frame.c). */
void vk_frame_checkpoints(void);
/* vsync: VSync (1 FIFO; 0 MAILBOX, else IMMEDIATE; with tearing, the option Tearing, IMMEDIATE first); fsaa: FSAA;
   validation 1 the Khronos layer, 2 with its GPU-assisted checks. */
int vk_core_init(struct SDL_Window *window, int validation, int vsync, int tearing, int fsaa);
/* The device lost: every object of the core let go of (swapchain, device, surface, instance), the counts kept. */
void vk_core_drop(void);
/* The core made again as vk_core_init made it (instance, surface, GPU, device, samples, swapchain): 0 when it cannot
   be yet (the driver still resetting), tried again later. */
int vk_core_remake(void);
/* VK_ERROR_SURFACE_LOST_KHR: the surface and the swapchain made again on the same device (0: not yet). */
int vk_core_surface_remake(void);
/* The depth format has a stencil (D24S8): its aspects. */
int vk_depth_has_stencil(void);
void vk_core_shutdown(void);
/* The swapchain at the window's drawable size, made again when stale or resized: 0 when the window has no area. */
int vk_core_swapchain_ready(void);
/* VK_EXT_full_screen_exclusive: the mode asked (with the focus), and noted lost (vk_core.c). */
void vk_core_fse_acquire(void);
void vk_core_fse_lost(void);
void vk_core_messages(unsigned *errors, unsigned *warnings);
uint32_t vk_core_memory_type(uint32_t bits, VkMemoryPropertyFlags want, VkMemoryPropertyFlags avoid);
const char *vk_result_name(VkResult r);

/* ---- memory (vk_mem.c) ---- */

enum { VK_POOL_DEVICE_BUF, VK_POOL_HOST_BUF, VK_POOL_IMAGE, VK_POOLS };

/* A piece of a page: its buffer (buffer pages), memory, offset, size, the CPU's view (host pages) and the GPU address
   of its first byte (buffers). */
typedef struct VkAlloc {
    struct VkPage *page;
    VkBuffer buffer;
    VkDeviceMemory memory;
    VkDeviceSize offset, size;
    uint8_t *map;
    VkDeviceAddress addr;
} VkAlloc;

int vk_mem_init(void);
void vk_mem_shutdown(void);
/* The device lost: everything let go of (what waited to be given back too); the pages of the blocks the CPU writes keep
   their memory and addresses (the program's own, VC.host_import), their GPU side is made again by vk_mem_remake. */
void vk_mem_drop(void);
int vk_mem_remake(void);
/* 0 when the blocks the CPU writes live in the device's memory (no VK_EXT_external_memory_host): their addresses would
   not outlive a device made again. */
int vk_mem_can_remake(void);
/* A piece of a pool's pages: buffers (device-local for vertices and indices, host-visible for the blocks the CPU
   writes), or memory for an image (its requirements). 0 when the GPU has no room. */
int vk_mem_buffer(int pool, VkDeviceSize size, VkAlloc *out);
int vk_mem_image(const VkMemoryRequirements *req, VkAlloc *out);
/* The buffer of a piece's page as it is now (a page of CPU-written blocks gets a new one with a device made again). */
VkBuffer vk_alloc_buffer(const VkAlloc *a);
/* Given back now (nothing uses it any more) or once the frames recorded so far are done. */
void vk_mem_free_now(VkAlloc *a);
void vk_mem_free_later(const VkAlloc *a);
/* Objects given back once the frames recorded so far are done. */
void vk_later_image(VkImage image, VkImageView view);
void vk_later_slot(int slot); /* a texture's place in the bindless table */
void vk_later_buffer(VkBuffer buffer);
void vk_later_pipeline(VkPipeline pipe);
void vk_later_module(VkShaderModule module);
void vk_later_memory(void *block); /* a block of the C heap a recorded frame may still read (free) */
/* Gives back what was let go of two frames or more before the frame opening now (all: everything, at the end). */
void vk_mem_release(unsigned opening, int all);
/* Bytes in use / reserved by each pool, for the "mem" lines. */
void vk_mem_figures(uint64_t used[VK_POOLS], uint64_t pages[VK_POOLS]);
/* The process's private memory and its use of the GPU's device-local heaps (VK_EXT_memory_budget; 0 without it). */
void vk_mem_process(uint64_t *private_bytes, uint64_t *gpu_used);

/* The frame's arena: host-visible memory the CPU writes for this frame (parameter blocks, client vertices and indices),
   reset when the frame's slot comes round again. */
typedef struct VkSpan {
    VkBuffer buffer;
    VkDeviceSize offset;
    uint8_t *map;
    VkDeviceAddress addr;
} VkSpan;
VkSpan vk_arena(VkDeviceSize size, VkDeviceSize align);
/* Staging memory for uploads (TRANSFER_SRC), valid until the uploads of this frame have run. */
VkSpan vk_staging(VkDeviceSize size);
/* Arena bytes taken in the slot's frame, its chunks; staging bytes since the last line. */
void vk_arena_reset(int slot);
void vk_staging_reset(int slot);
uint64_t vk_arena_used(int slot);
/* The diagnostic option Checkpoints: the CPU's view of bytes [a, a + n) when they lie in a chunk of the slot's arena as
   handed out so far (0 when they do not). */
const uint8_t *vk_arena_find(int slot, VkDeviceAddress a, VkDeviceSize n);
extern uint64_t vk_staging_total;
/* A counter moved at every arena reset: what was written into an arena under another epoch is gone. */
extern unsigned vk_arena_epoch;

/* ---- frames and command buffers (vk_frame.c) ---- */

/* The frame's command buffers, opened on first use: uploads (copies, layout changes), run before the frame's draws. */
VkCommandBuffer vk_cmd_upload(void);
/* The slot of the frame being recorded (its arena, staging), its number; the frame's recording opened (its slot's
   fence waited, its arena and staging reset): before anything is written into them. */
int vk_frame_slot(void);
unsigned vk_frame_now(void);
void vk_frame_open(void);
/* Staging past this many bytes between two frames: the uploads recorded so far are run and waited for. */
void vk_staging_check(VkDeviceSize more);

/* An image barrier (synchronization2) on a command buffer. */
void vk_barrier(VkCommandBuffer cb, VkImage image, VkImageAspectFlags aspect, uint32_t levels, uint32_t layers, VkImageLayout from,
                VkImageLayout to, VkPipelineStageFlags2 src_stage, VkAccessFlags2 src_access, VkPipelineStageFlags2 dst_stage,
                VkAccessFlags2 dst_access);

/* ---- textures (vk_tex.c) ---- */

/* The samplers' table: VK_SAMPLER_BASE base samplers (VK_SAMPLER), then the same with a level bias, made on demand. */
enum { VK_TEX_MAX = 32768, VK_SAMPLER_BASE = 16, VK_SAMPLERS = 512 };
/* Sampler of a texture: its wrap (0 clamped, 1 repeated) and how its levels are read (0 one level, 1 the nearest
   level, 2 two levels blended, 3..6 blended with the anisotropy X2..X16). */
#define VK_SAMPLER(repeat, mode) ((repeat) ? 7 + (mode) : (mode))

/* A texture's copy kept on the CPU, as Direct3D 9 keeps one of each texture of the game (its "managed" pool) and
   restores the texture from it after a Reset (spec_finitions_pc 6.3): the image's format and the levels as they were
   uploaded (bytes one after the other, each level's place). */
typedef struct VkTexLevel {
    size_t off, bytes;
    int w, h, layer, level;
} VkTexLevel;
typedef struct VkTexCopy {
    VkFormat format;
    int nlv;
    size_t bytes;
    VkTexLevel *lv;
    uint8_t *data;
} VkTexCopy;

typedef struct VkTex {
    VkImage image;
    VkImageView view;
    VkAlloc mem;
    int w, h, levels, cube, used, target;
    uint8_t repeat, mode;
    VkImageLayout layout;
    VkTexCopy *copy; /* the CPU's copy (textures of the files, the defaults, the videos' and faces' pictures) */
} VkTex;
extern VkTex vk_tex[VK_TEX_MAX];

int vk_tex_init(void);
void vk_tex_shutdown(void);
/* The device lost: the images, views, samplers and the table let go of (the copies and the places kept); made again
   from the copies (render targets: vk_tex_target_view, by vk_frame.c). */
void vk_tex_drop(void);
int vk_tex_remake(void);
/* A render target's place given its new image (made again after a loss). */
void vk_tex_target_view(unsigned tex, VkImage image, VkImageView view);
VkDescriptorSetLayout vk_tex_set_layout(void);
VkDescriptorSet vk_tex_set(void);
VkSampler vk_tex_sampler(int index);
/* The port's sun cascades' maps (game/gfx.h gfx_sun_*, vk_frame.c): their array's view written at binding 3 of the
   table (again after a device made again). */
void vk_tex_sun_view(VkImageView view);
/* The table's sampler of base sampler `base` with the level bias `bias` (base itself for 0): Direct3D's
   D3DSAMP_MIPMAPLODBIAS as the game sets it (a material stage's bias), bounded by the GPU's maxSamplerLodBias. */
int vk_tex_sampler_bias(int base, float bias);
/* The same with an addressing (gfx.h GFX_ADDR_SET ...: Direct3D's D3DSAMP_ADDRESSU, V, W of the GFX block's
   SamplerState; 0 the base sampler's own). */
int vk_tex_sampler_addr(int base, float bias, unsigned addr);
/* The table's index of a texture handle (gfx.h), -1 when it is not one. */
int vk_tex_index(unsigned tex);
/* The diagnostic option Checkpoints: a texture's name noted (its file, a target's role) and read back by its place
   (0 or "" without one). */
void vk_tex_note(unsigned tex, const char *name);
const char *vk_tex_name(int slot);
/* The same: a place's count of writes (its descriptor written, the place given back), whether it holds a texture of
   that kind (cube or not), the samplers made. */
uint32_t vk_tex_gen(int slot);
int vk_tex_live(int slot, int cube);
int vk_tex_samplers(void);
/* A new place in the table for an image made elsewhere (render targets), its handle. */
unsigned vk_tex_register(VkImage image, VkImageView view, int w, int h, int cube, int target);
void vk_tex_unregister(unsigned tex);
/* The defaults read where a material has no map: white, flat bump, black; and the black cube map. */
unsigned vk_tex_default(int which);
unsigned vk_tex_black_cube(void);
/* Texture counts for the stats line. */
void vk_tex_figures(unsigned *count, uint64_t *bytes);

GlTex vk_tex_rgba_mips(const uint8_t *rgba, int w, int h, int repeat, int mips);
GlTex vk_tex_file(const char *name, const uint8_t *data, size_t size, int repeat, int mip_mode, int skip, int plain, uint32_t key);
GlTex vk_tex_stage(const char *name, const uint8_t *data, size_t size, int skip, int mip_mode, uint32_t key);
GlTex vk_tex_stage_rgba(const char *name, uint8_t **rgba, int w, int h, int skip);
unsigned vk_tex_cube(const uint8_t *data, size_t size);
/* A blank cube map of side n (RGBA8, one level, black), written later by copies (a reflection mapper's, gfx.h
   gfx_cube_from_targets). */
unsigned vk_tex_cube_blank(int n);
GlTex vk_tex_face(const uint8_t *rgba, int w, int h);
int vk_tex_write_rect(unsigned tex, int w, int h, const uint8_t *rgba, int x0, int y0, int x1, int y1);
void vk_tex_repeat(unsigned tex, int repeat);
void vk_tex_free(unsigned tex);

/* ---- programs and pipelines (vk_prog.c, vk_hlsl.c) ---- */

/* What a draw pushes: the model-view, the addresses of its parameter blocks, its texture of each unit (index in the
   table, sampler in the high bits), and for a program with skin (the animated pit crew, gfx.h GfxProgDesc.skin)
   the address of its palette (gfx_prog_bones), after the rest so that no other program's block moves. */
typedef struct VkPush {
    float mv[16];
    VkDeviceAddress p0, p1;
    uint32_t tex[8];
    VkDeviceAddress p2;
} VkPush;
#define VK_TEX_WORD(index, sampler) ((uint32_t)(index) | ((uint32_t)(sampler) << 20))

/* A vertex attribute of a pipeline: location, format, offset from the binding's start. */
typedef struct VkAttr {
    uint8_t loc, fmt;
    uint16_t off;
} VkAttr;
enum { VK_FMT_NONE, VK_FMT_F2, VK_FMT_F3, VK_FMT_F4, VK_FMT_SNORM4, VK_FMT_UNORM4, VK_FMTS };

/* What a pipeline is made for. Compared whole: zeroed before it is filled. */
typedef struct VkPipeKey {
    uint16_t prog;      /* a program's number (1..), or 0x8000 | the basic program's variant */
    uint8_t blend, src, dst;
    uint8_t depth;      /* the pass has a depth attachment */
    uint8_t nattr, samples; /* samples: the pass's (1 for render targets, the screen's MSAA) */
    uint8_t fmt;        /* the pass's colour: VK_COLOR_LDR, VK_COLOR_HDR, VK_COLOR_HDR_ALPHA (~Tone Mapping, vk_tone.c) */
    VkAttr attr[9];
} VkPipeKey;

int vk_prog_init(void);
void vk_prog_shutdown(void);
/* The device lost: pipelines, modules, the pipeline cache and layout let go of; made again from the SPIR-V kept (the
   pipelines as draws ask for them, as at the start). */
void vk_prog_drop(void);
int vk_prog_remake(void);
/* Every program registered (the mods' too), for vk_hlsl.c. */
int vk_prog_count(void);
GfxProg *vk_prog_at(int i);
/* The programs registered now (vk_prog_count is the registry's length: a number given back leaves a hole). */
int vk_prog_alive(void);
VkPipelineLayout vk_prog_layout(void);
/* The GLSL of the sun's block (SunP: game/gfx.h GfxSunShadow as vk_frame.c writes it), for the programs of the sky's
   effects (vk_post.c). */
const char *vk_prog_sun_block(void);
VkPipeline vk_pipeline(const VkPipeKey *key);
/* The probe of the sun shadows' reading (vk_frame.c probe_pass), made at its first use; 0 when it cannot be. */
VkPipeline vk_probe_pipeline(void);
/* ~Ambient Occlusion's passes (vk_prog.c): 0 the occlusion, 1 its blur; 0 when it cannot be made. */
VkPipeline vk_ao_pipeline(int k);
int vk_prog_reads_wet(const GfxProgDesc *k);
/* The pipelines known for a program made (0: the basic program's variants) made ahead by a thread (vk_prog.c), and the
   counts of the "prof vk" lines. */
void vk_pipeline_prewarm(GfxProg *p);
void vk_pipeline_stats(char *out, size_t cap);
/* The basic program's variants: which arrays it reads. */
enum { VK_BASIC_NRM = 1, VK_BASIC_UV = 2, VK_BASIC_COL = 4, VK_BASIC_VARIANTS = 8 };
/* The depth programs of the sun's cascades (game/gfx.h gfx_sun_cascade_begin): a pipeline key's prog VK_DEPTH_PROG |
   its variant (cut by its base map's alpha: the uv at location 3 and the map on unit 0; skin: the palette's joints),
   depth 2 (the cascade's pass: a depth only, 32-bit float). */
enum { VK_DEPTH_TESTED = 1, VK_DEPTH_SKIN = 2, VK_DEPTH_VARIANTS = 4 };
#define VK_DEPTH_PROG 0x4000
/* ~Rain Windscreen: the water drawn over the active car's glass (vk_prog.c glass_vertex_glsl, vk_frame.c GO), a key's
   prog; its programs made at their first use (0: they cannot be). */
#define VK_GLASS_PROG 0x2000
int vk_glass_prog_ready(void);
/* ~Rain Car Wetness drawn over a car's part whose program does not read it (vk_prog.c rain_over_vertex_glsl, vk_frame.c
   RO), a key's prog; its programs made at their first use (0: they cannot be). */
#define VK_RAIN_OVER_PROG 0x2001
int vk_rain_over_prog_ready(void);
int vk_prog_reads_rain(const GfxProgDesc *k);
#define VK_SUN_DEPTH_FORMAT VK_FORMAT_D32_SFLOAT

/* The game's and the mods' programs. */
struct GfxProg {
    int id;          /* 1.. (pipeline keys) */
    int mod;         /* a mod's HLSL shader */
    GfxProgDesc key;
    VkShaderModule vs, fs;
    uint32_t *vs_code, *fs_code; /* their SPIR-V, kept: the modules made again after a loss */
    size_t vs_words, fs_words;
    /* ~Tone Mapping (vk_tone.c): the pixel program drawn into a picture of floating point (the pipelines of a key whose
       fmt is not VK_COLOR_LDR), where it lets the light past white (vk_prog.c fragment_glsl, game/sky.c); 0: fs */
    VkShaderModule fs_hdr;
    uint32_t *fs_hdr_code;
    size_t fs_hdr_words;
    uint64_t sig;    /* its SPIR-V's signature, the known pipelines' name for it (vk_prog.c), 0 until asked */
    int cube_unit;   /* the unit the reflection reads, -1 none */
    /* parameters (kept on the CPU, as OpenGL keeps a program's uniforms; written to the frame's arena when used) */
    float fp[40];    /* GfxFrameParams, the GPU's layout */
    float mp[GFX_SKY_ROWS * 4]; /* GfxMatParams: amb, dif, spc, tint, (kk, ref), with omni lights (key.f.omni) op[6],
                        oc[6], (on); a projection (key.f.proj): GfxProjParams tex (16), dir (4), (alpha, ref), and as a
                        light (2) lamp, up, fwd, col, dif, lamp2 (4 each); a shadow (key.f.shadow): GfxShadowParams tex
                        (16), amb (16), rect (4), k (4), dir (4), centre (4); the dynamic sky (key.f.sky): GfxSkyParams'
                        rows (GFX_SKY_ROWS x 4, the largest) */
    int fp_set, mp_set;
    unsigned fp_epoch, mp_epoch;
    VkDeviceAddress fp_addr, mp_addr;
    VkDeviceAddress fp_sun; /* the sun shadows' block the frame's block was written with (game/gfx.h gfx_sun_shadow_set) */
    float mv[16];
    GfxLayout layout;
    int layout_set;
    /* a program with skin: its palette's place in the frame's arena (gfx_prog_bones), 0 none, and the arena's epoch it
       was written in (an address of an arena reset since, or of a lost device's, is never pushed) */
    VkDeviceAddress bones_addr;
    unsigned bones_epoch;
    /* a mod's registers, its descriptor set layout and its own pipeline layout */
    const struct HlslShader *hs;
    float *vregs, *pregs;
    int nvregs, npregs;
    int vdirty, pdirty;
    VkDeviceSize vregs_off, pregs_off;
    VkBuffer regs_buffer;
    unsigned regs_epoch;
    int cube_sampler[8];   /* sN reads a cube map */
    int vs_loc[9];         /* the location of each of the port's arrays the vertex shader reads, -1 none */
    int vs_extra[8], n_extra; /* inputs of a semantic the port has no array for (fed the position's bytes) */
    int writes_fog;        /* the vertex shader writes FOG */
    int port_reg[3];       /* where the port's own pixel registers are in pregs (HLSL_PS_FOG, HLSL_PS_TEST, and the
                              sun's rows of ~Mod Shader Shadows: RFV_SUN_ROWS from HLSL_PS_SUN), -1 none */
    unsigned sun_epoch;    /* the views' block its sun rows were last taken from */
    VkDescriptorSet set;   /* the last descriptor set made for it, and what it holds */
    VkBuffer set_buffer;
    unsigned set_tex[8];
    float set_bias[8];
    uint8_t set_addr[8];
    unsigned set_epoch;
};

int vk_prog_register(GfxProg *p);
/* A program given back (game/gfx.h gfx_prog_free): out of the registry at once (its number may be given again), its
   pipelines out of the table, its modules, pipelines and memory let go of once the frames that may read them are done
   (vk_mem.c's list). */
void vk_prog_free(GfxProg *p);
char *vk_hlsl_preprocess(const char *text, int stage, char *err, size_t cap);
void vk_frame_bind_mod_set(VkDescriptorSet set, const uint32_t *offsets, uint32_t n);
/* ~Mod Shader Shadows (vk_hlsl.c): the rows a mod's pixel shader reads to find its pixel's share of the sun, from the
   views' block now set (vk_frame.c) and the draw's viewport: RFV_SUN_ROWS rows, 0 when the view reads no shadow; epoch
   changes with the block. */
#define RFV_SUN_ROWS 35
int vk_sun_rows(float rows[RFV_SUN_ROWS * 4], unsigned *epoch);
VkDeviceSize vk_staging_used(int slot);

const char *vk_prog_glslang_version(void);
/* SPIR-V of a GLSL (hlsl 0) or HLSL (hlsl 1) text for a stage (0 vertex, 1 fragment), from the cache or compiled:
   malloc'd words, 0 with the compiler's message in err. */
uint32_t *vk_spirv(const char *text, int stage, int hlsl, const char *entry, size_t *words, char *err, size_t cap);
VkShaderModule vk_shader_module(const uint32_t *code, size_t words);

GfxProg *vk_hlsl_make(const struct HlslShader *s);
VkPipelineLayout vk_hlsl_layout(void);
/* A mod's draw: its registers written to the frame's arena when they changed, its maps (sN on unit N), its descriptor
   set bound; 0 when it cannot be. */
VkDescriptorSet vk_hlsl_set(GfxProg *p, const unsigned *unit_tex, const float *unit_bias, const uint8_t *unit_addr);
void vk_hlsl_frame(int slot);
int vk_hlsl_init(void);
void vk_hlsl_shutdown(void);
/* The device lost: the mods' layouts and pools let go of, every mod's set forgotten; vk_hlsl_init makes them again. */
void vk_hlsl_drop(void);

/* ---- ~Tone Mapping (vk_tone.c; docs/PORTING_PC.md "Tone mapping (port choice)") ---- */

/* The colours a pass draws into: the game's RGBA8 (the screen, the interface, the render targets), the screen's HDR
   picture of the world (R11G11B10F, else RGBA16F when the GPU cannot draw that one at the screen's samples), a render
   target of the world (the rear view: RGBA16F, its alpha kept as the game's map keeps it). */
enum { VK_COLOR_LDR, VK_COLOR_HDR, VK_COLOR_HDR_ALPHA, VK_COLORS };
VkFormat vk_color_format(int kind);
/* The choice read (at the renderer's start, before the screen is made: rfpc.ini's line or the command line, which the
   launcher writes), the formats chosen; 0 only on a failure that stops the renderer. */
int vk_tone_init(void);
/* 1 while the world is drawn into the HDR picture (the choice on and the GPU able). */
int vk_tone_on(void);
/* The lines put after "#version" in the text of a program's HDR variant (RFV_HDR, RFV_HDR_KNEE), "" when off. */
const char *vk_tone_defines(void);
/* The HDR picture `hdr_tex` (its texture in the table: one sample, read at each pixel) brought by the curve into the
   view `ldr_view` (the screen's RGBA8 picture at `samples`, w x h) over rect, its table baked first when needed: on cb,
   outside any pass, the pipeline and the table's set bound (the caller forgets its own state). page_tex (a view drawn
   over the page, the showroom: the page's copy vk_tone_import brought in): a pixel the world did not change keeps the
   page; 0 all of rect. 0 when it cannot. */
int vk_tone_pass(VkCommandBuffer cb, VkImageView ldr_view, int samples, unsigned hdr_tex, const VkRect2D *rect, int w, int h,
                 unsigned page_tex);
/* The page (`page_tex`: the screen's picture copied, one sample) brought into the HDR picture `hdr_view` over rect as it
   is, before a view drawn over it (its edges blend with the page in floating point); clear: the HDR picture's first pass
   of the frame (cleared first, all of it). */
int vk_tone_import(VkCommandBuffer cb, VkImageView hdr_view, int samples, unsigned page_tex, const VkRect2D *rect, int w, int h, int clear);
unsigned vk_tone_passes(void);
/* vk_tone_pass with the sky's effects first (vk_post.c's block `post`: the air, the lens, the exposure on the HDR
   picture's value); the main views' rectangle, no page. 0 when it cannot. */
int vk_tone_post_pass(VkCommandBuffer cb, VkImageView ldr_view, int samples, unsigned hdr_tex, const VkRect2D *rect, int w, int h,
                      VkDeviceAddress post);
/* ~Sky Grading: the colourfulness's factor the curve's table is to hold (1 none), and the colour grading's part of it
   (game/gfx.h GfxGrade: ~Grade Curve's R; 0 none), baked again at a pass when they moved enough (the surfaces' white is
   vk_post.c's). */
void vk_tone_grade(float chroma, const GfxGrade *g);
/* The device lost: the table and the pipelines let go of (made again at the next pass); the end. */
void vk_tone_drop(void);
void vk_tone_shutdown(void);

/* ---- the sky's effects (vk_post.c; game/gfx.h gfx_post; docs/PORTING.md "The sky's effects (port choices)") ---- */
/* What a world pass of the frame takes: the air (the depth's copy for it), the measure, the frame's first pass (the
   main views'), the exposure alone (a later pass of the frame), the surfaces' white (~Sky Grading). */
enum { VK_POST_AIR = 1, VK_POST_MEASURE = 2, VK_POST_DEPTH = 4, VK_POST_FIRST = 8, VK_POST_EXPO = 16, VK_POST_GRADE = 32, VK_POST_BLOOM = 64 };
/* The frame's effects (gfx_post), the frame's number; its colourfulness given to vk_tone_grade. */
void vk_post_set(const GfxPost *p, unsigned frame);
/* The main views' block of the sun (vkg_sun_shadow_set: the centre picture's, drawn last), its arena's epoch. */
void vk_post_sun(VkDeviceAddress addr, unsigned epoch);
/* What the world's pass (mode: gfx_world's) of frame takes (VK_POST_ bits; 0 none: the plain pass); a frame without the
   effects sets the grade back to none. */
int vk_post_wants(unsigned frame, int mode);
/* The pass's block (in the frame's arena) for the screen w x h, the world's rectangle r (Vulkan's), the HDR picture and
   the depth's copy (0 none: no air, no sun's disc); its pictures made when needed; 0 when there is nothing to do. Then,
   on cb outside any pass, vk_post_air and vk_post_measure (each does nothing when not taken), then vk_tone_post_pass. */
VkDeviceAddress vk_post_begin(int wants, int w, int h, const VkRect2D *r, unsigned hdr_tex, unsigned depth_tex);
void vk_post_air(VkCommandBuffer cb);
void vk_post_measure(VkCommandBuffer cb);
/* ~Bloom, ~Glare (after the measure: the exposure of this frame): the pyramid of the light past the threshold and the
   glare's streaks, read by the pass of the effects. */
void vk_post_bloom(VkCommandBuffer cb);
unsigned vk_post_passes(void);
/* The head of vk_tone.c's pass of the effects: the blocks, the push block, the table, post_apply. */
const char *vk_post_tone_text(void);
/* The device lost: the pictures and the pipelines let go of (made again at the next frame with the effects); the end. */
void vk_post_drop(void);
void vk_post_shutdown(void);

/* ---- the rain on the cars' tiled maps (vk_rain.c; game/gfx.h gfx_rain_maps) ---- */
/* The frame's steps of the maps on cb (outside any pass; the caller forgets its own state), words[0..1] the drops' and
   the streaks' maps as a draw pushes them (repeated, levels blended); 0 when they cannot be made. */
int vk_rain_maps(VkCommandBuffer cb, const GfxRainMaps *m, uint32_t words[3]);
unsigned vk_rain_passes(void);
/* The device lost: everything let go of (made again at the next frame with drops); the end. */
void vk_rain_drop(void);
void vk_rain_shutdown(void);
/* ---- the windscreen's water (vk_glass.c; game/gfx.h gfx_rain_glass, ~Rain Windscreen) ----
   The frame's passes on cb (outside any pass); words: the final map, the film and fog, the traces (0 none), the
   glass's normals (its map 2, read by the water drawn over it). */
int vk_glass_frame(VkCommandBuffer cb, const GfxRainGlass *g, uint32_t words[4]);
/* ~Rain Car Drips: the drops that left the open glass, read back from the frames done (game/gfx.h
   gfx_rain_glass_escaped). */
int vk_glass_escaped(float *out, int cap);
unsigned vk_glass_passes(void);
void vk_glass_drop(void);
void vk_glass_shutdown(void);

/* ---- counts (the "prof vk:" line) ---- */
typedef struct VkStats {
    unsigned draws, pipelines_made, pipeline_binds, uploads, flushes, sets;
    uint64_t upload_bytes, record_us, submit_us, acquire_us, present_us, gpu_ns, frames_timed, gpu_ns_max;
    unsigned frames, dropped, resolves; /* dropped: Delay Video Swap found no free picture */
    /* the passes recorded by several threads: passes cut, secondary command buffers, the main thread's wait at a pass's
       end, the workers' time on them */
    unsigned rec_passes, rec_chunks;
    uint64_t rec_wait_us, rec_busy_us;
} VkStats;
extern VkStats vk_stats;

/* The PC's own log lines. */
void pc_log(const char *fmt, ...);

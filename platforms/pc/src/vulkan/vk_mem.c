/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * GPU memory of the Vulkan renderer (docs/PORTING_PC.md "Rendering (step C)", memory):
 *   - pages of 128 MiB (vertex and index buffers, device-local), 32 MiB (the blocks the CPU writes, host-visible) and
 *     256 MiB (images, by memory type), shared out first-fit, pieces given back and joined again; a piece larger than
 *     a page gets a page of its own. No budget: the PC's GPU holds the game's levels (port.h, ~GPU Memory Budget 0);
 *   - what a frame may still be reading (a freed texture, a buffer given new data) is given back two frames later,
 *     once both frames that could read it are done;
 *   - per frame in flight, an arena the CPU writes (parameter blocks, client vertices and indices; addressed by the
 *     GPU through buffer device addresses) and staging memory for the uploads, both reset when the slot comes round.
 */
#include "vk_int.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <psapi.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct Range {
    VkDeviceSize off, size;
} Range;

typedef struct VkPage {
    int pool;
    uint32_t type;
    VkDeviceMemory memory;
    VkBuffer buffer;
    VkDeviceSize size, used;
    uint8_t *map;
    VkDeviceAddress addr;
    Range *free;
    int nfree, capfree;
    /* A page of the blocks the CPU writes in the program's own memory (VC.host_import): reserved here, imported into
       the device; the common code keeps addresses into it, which a device made again after a loss keeps (the memory is
       imported again, its contents as they were). */
    void *host;
} VkPage;

static VkPage **g_pages;
static int g_npages, g_cappages;
static uint64_t g_pool_used[VK_POOLS], g_pool_pages[VK_POOLS];
static const VkDeviceSize k_page[VK_POOLS] = {128ull << 20, 32ull << 20, 256ull << 20};
static uint32_t g_host_type = UINT32_MAX, g_stage_type = UINT32_MAX;

uint64_t vk_staging_total;
unsigned vk_arena_epoch = 1;

/* ---- pages ---- */

static VkDeviceSize align_up(VkDeviceSize v, VkDeviceSize a) {
    return a > 1 ? (v + a - 1) / a * a : v;
}

static void range_insert(VkPage *p, VkDeviceSize off, VkDeviceSize size) {
    int i, at = 0;
    while (at < p->nfree && p->free[at].off < off) at++;
    /* joined with the range before and after it */
    if (at > 0 && p->free[at - 1].off + p->free[at - 1].size == off) {
        p->free[at - 1].size += size;
        if (at < p->nfree && p->free[at - 1].off + p->free[at - 1].size == p->free[at].off) {
            p->free[at - 1].size += p->free[at].size;
            for (i = at; i + 1 < p->nfree; i++) p->free[i] = p->free[i + 1];
            p->nfree--;
        }
        return;
    }
    if (at < p->nfree && off + size == p->free[at].off) {
        p->free[at].off = off;
        p->free[at].size += size;
        return;
    }
    if (p->nfree >= p->capfree) {
        int cap = p->capfree ? p->capfree * 2 : 32;
        Range *r = realloc(p->free, (size_t)cap * sizeof(Range));
        if (!r) return; /* the range is lost to this page, not to correctness */
        p->free = r;
        p->capfree = cap;
    }
    for (i = p->nfree; i > at; i--) p->free[i] = p->free[i - 1];
    p->free[at].off = off;
    p->free[at].size = size;
    p->nfree++;
}

/* A piece of the page, 0 when no free range holds it. */
static int page_take(VkPage *p, VkDeviceSize size, VkDeviceSize align, VkDeviceSize *off) {
    int i;
    for (i = 0; i < p->nfree; i++) {
        VkDeviceSize start = align_up(p->free[i].off, align), end = p->free[i].off + p->free[i].size;
        if (start + size > end) continue;
        {
            VkDeviceSize head = start - p->free[i].off, tail_off = start + size, tail = end - tail_off;
            if (head) {
                p->free[i].size = head;
                if (tail) range_insert(p, tail_off, tail);
            } else if (tail) {
                p->free[i].off = tail_off;
                p->free[i].size = tail;
            } else {
                int k;
                for (k = i; k + 1 < p->nfree; k++) p->free[k] = p->free[k + 1];
                p->nfree--;
            }
        }
        *off = start;
        p->used += size;
        return 1;
    }
    return 0;
}

static VkBufferUsageFlags pool_usage(int pool) {
    if (pool == VK_POOL_DEVICE_BUF)
        return VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT |
               VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    return VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
}

/* A host page's buffer and memory on the device: its memory imported (VK_EXT_external_memory_host), the buffer bound
   to it. 0 when the device refuses it. */
static int host_page_bind(VkPage *p) {
    VkExternalMemoryBufferCreateInfo eb;
    VkBufferCreateInfo bi;
    VkMemoryRequirements req;
    VkMemoryHostPointerPropertiesEXT hp;
    VkImportMemoryHostPointerInfoEXT imp;
    VkMemoryAllocateInfo ai;
    uint32_t bits, i, type = UINT32_MAX;
    VkResult r;
    if (!vk_live() || !vk_host_pointer_properties) return 0;
    memset(&eb, 0, sizeof(eb));
    eb.sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_BUFFER_CREATE_INFO;
    eb.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_HOST_ALLOCATION_BIT_EXT;
    memset(&bi, 0, sizeof(bi));
    bi.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bi.pNext = &eb;
    bi.size = p->size;
    bi.usage = pool_usage(p->pool);
    bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    if (vkCreateBuffer(VC.device, &bi, 0, &p->buffer) != VK_SUCCESS) {
        p->buffer = 0;
        return 0;
    }
    vkGetBufferMemoryRequirements(VC.device, p->buffer, &req);
    memset(&hp, 0, sizeof(hp));
    hp.sType = VK_STRUCTURE_TYPE_MEMORY_HOST_POINTER_PROPERTIES_EXT;
    r = vk_host_pointer_properties(VC.device, VK_EXTERNAL_MEMORY_HANDLE_TYPE_HOST_ALLOCATION_BIT_EXT, p->host, &hp);
    bits = r == VK_SUCCESS ? hp.memoryTypeBits & req.memoryTypeBits : 0;
    for (i = 0; i < VC.memprops.memoryTypeCount && type == UINT32_MAX; i++) {
        VkMemoryPropertyFlags f = VC.memprops.memoryTypes[i].propertyFlags;
        if ((bits & (1u << i)) && (f & (VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)) ==
                                      (VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT))
            type = i;
    }
    if (type == UINT32_MAX || req.size > p->size) {
        pc_log("vulkan: the CPU-written blocks' memory cannot be imported (%s, types 0x%x)", vk_result_name(r), bits);
        vkDestroyBuffer(VC.device, p->buffer, 0);
        p->buffer = 0;
        return 0;
    }
    memset(&imp, 0, sizeof(imp));
    imp.sType = VK_STRUCTURE_TYPE_IMPORT_MEMORY_HOST_POINTER_INFO_EXT;
    imp.handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_HOST_ALLOCATION_BIT_EXT;
    imp.pHostPointer = p->host;
    memset(&ai, 0, sizeof(ai));
    ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    ai.pNext = &imp;
    ai.allocationSize = p->size;
    ai.memoryTypeIndex = type;
    r = vkAllocateMemory(VC.device, &ai, 0, &p->memory);
    if (r != VK_SUCCESS) {
        pc_log("vulkan: the CPU-written blocks' memory cannot be imported (%s)", vk_result_name(r));
        vkDestroyBuffer(VC.device, p->buffer, 0);
        p->buffer = 0;
        p->memory = 0;
        return 0;
    }
    vkBindBufferMemory(VC.device, p->buffer, p->memory, 0);
    p->type = type;
    vk_core_name(VK_OBJECT_TYPE_DEVICE_MEMORY, (uint64_t)(uintptr_t)p->memory, "page of CPU-written blocks (%u MiB)", (unsigned)(p->size >> 20));
    return 1;
}

static void page_unbind(VkPage *p) {
    if (VC.device) {
        if (p->buffer) vkDestroyBuffer(VC.device, p->buffer, 0);
        if (p->memory) vkFreeMemory(VC.device, p->memory, 0);
    }
    p->buffer = 0;
    p->memory = 0;
}

static void page_list_add(VkPage *p) {
    if (g_npages >= g_cappages) {
        int cap = g_cappages ? g_cappages * 2 : 64;
        VkPage **n = realloc(g_pages, (size_t)cap * sizeof(VkPage *));
        if (!n) return;
        g_pages = n;
        g_cappages = cap;
    }
    g_pages[g_npages++] = p;
    g_pool_pages[p->pool] += p->size;
}

static VkPage *page_new(int pool, uint32_t type, VkDeviceSize size) {
    VkPage *p = calloc(1, sizeof(*p));
    VkMemoryAllocateInfo ai;
    VkResult r;
    if (!p) return 0;
    p->pool = pool;
    p->size = size;
    if (pool == VK_POOL_HOST_BUF && VC.host_import) {
        /* The program's own memory, at an address that stays (VirtualAlloc: 64 KiB aligned, the import's alignment
           at most that); imported now, or once the device is made again when it is lost. */
        p->size = (size + (64u << 10) - 1) & ~(VkDeviceSize)((64u << 10) - 1);
        p->host = VirtualAlloc(0, (SIZE_T)p->size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        if (!p->host) {
            pc_log("vulkan: no memory for a page of %u MiB of CPU-written blocks", (unsigned)(p->size >> 20));
            free(p);
            return 0;
        }
        p->map = p->host;
        if (vk_live() && !host_page_bind(p)) {
            VirtualFree(p->host, 0, MEM_RELEASE);
            free(p);
            return 0;
        }
        range_insert(p, 0, p->size);
        page_list_add(p);
        return p;
    }
    if (!vk_live()) {
        free(p);
        return 0;
    }
    if (pool != VK_POOL_IMAGE) {
        VkBufferCreateInfo bi;
        VkMemoryRequirements req;
        memset(&bi, 0, sizeof(bi));
        bi.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
        bi.size = size;
        bi.usage = pool_usage(pool);
        bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        if (vkCreateBuffer(VC.device, &bi, 0, &p->buffer) != VK_SUCCESS) {
            free(p);
            return 0;
        }
        vkGetBufferMemoryRequirements(VC.device, p->buffer, &req);
        type = pool == VK_POOL_DEVICE_BUF ? vk_core_memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT)
                                          : (g_host_type != UINT32_MAX && (req.memoryTypeBits & (1u << g_host_type)))
                                                ? g_host_type
                                                : vk_core_memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, 0);
        size = req.size;
    }
    if (type == UINT32_MAX) {
        if (p->buffer) vkDestroyBuffer(VC.device, p->buffer, 0);
        free(p);
        return 0;
    }
    p->type = type;
    memset(&ai, 0, sizeof(ai));
    ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    ai.allocationSize = size;
    ai.memoryTypeIndex = type;
    r = vkAllocateMemory(VC.device, &ai, 0, &p->memory);
    if (r != VK_SUCCESS) {
        pc_log("vulkan: no GPU memory for a page of %u MiB (%s)", (unsigned)(size >> 20), vk_result_name(r));
        if (p->buffer) vkDestroyBuffer(VC.device, p->buffer, 0);
        free(p);
        return 0;
    }
    if (p->buffer) vkBindBufferMemory(VC.device, p->buffer, p->memory, 0);
    vk_core_name(VK_OBJECT_TYPE_DEVICE_MEMORY, (uint64_t)(uintptr_t)p->memory, "page of %s (%u MiB)",
                 pool == VK_POOL_DEVICE_BUF ? "vertices and indices" : pool == VK_POOL_IMAGE ? "images" : "blocks", (unsigned)(size >> 20));
    if (VC.memprops.memoryTypes[type].propertyFlags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) {
        void *m = 0;
        vkMapMemory(VC.device, p->memory, 0, VK_WHOLE_SIZE, 0, &m);
        p->map = m;
    }
    range_insert(p, 0, p->size);
    page_list_add(p);
    return p;
}

static int pool_alloc(int pool, uint32_t type, VkDeviceSize size, VkDeviceSize align, VkAlloc *out) {
    int i;
    VkDeviceSize off = 0;
    VkPage *p = 0;
    memset(out, 0, sizeof(*out));
    if (!size) size = 1;
    for (i = 0; i < g_npages; i++) {
        VkPage *q = g_pages[i];
        if (q->pool != pool || (pool == VK_POOL_IMAGE && q->type != type)) continue;
        if (q->size - q->used >= size && page_take(q, size, align, &off)) {
            p = q;
            break;
        }
    }
    if (!p) {
        p = page_new(pool, type, size > k_page[pool] ? align_up(size, 1ull << 20) : k_page[pool]);
        if (!p || !page_take(p, size, align, &off)) return 0;
    }
    out->page = p;
    out->buffer = p->buffer;
    out->memory = p->memory;
    out->offset = off;
    out->size = size;
    out->map = p->map ? p->map + off : 0;
    g_pool_used[pool] += size;
    return 1;
}

int vk_mem_buffer(int pool, VkDeviceSize size, VkAlloc *out) {
    /* 256 bytes: any vertex, index or uniform use of the piece is aligned. */
    return pool_alloc(pool, 0, size, 256, out);
}

int vk_mem_image(const VkMemoryRequirements *req, VkAlloc *out) {
    uint32_t type = vk_core_memory_type(req->memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT);
    if (type == UINT32_MAX) return 0;
    /* bufferImageGranularity does not matter: image pages hold only optimal images. */
    return pool_alloc(VK_POOL_IMAGE, type, req->size, req->alignment, out);
}

VkBuffer vk_alloc_buffer(const VkAlloc *a) {
    return a && a->page ? a->page->buffer : 0;
}

void vk_mem_free_now(VkAlloc *a) {
    VkPage *p = a ? a->page : 0;
    if (!p) return;
    range_insert(p, a->offset, a->size);
    p->used -= a->size;
    g_pool_used[p->pool] -= a->size;
    memset(a, 0, sizeof(*a));
}

/* The process's private memory (Windows) and what it uses of the GPU's device-local heaps (VK_EXT_memory_budget, 0
   without it): the figures a loss of the device must leave as they were. */
void vk_mem_process(uint64_t *private_bytes, uint64_t *gpu_used) {
    PROCESS_MEMORY_COUNTERS_EX pm;
    *private_bytes = *gpu_used = 0;
    memset(&pm, 0, sizeof(pm));
    pm.cb = sizeof(pm);
    if (K32GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS *)&pm, sizeof(pm))) *private_bytes = pm.PrivateUsage;
    if (VC.has_budget && VC.gpu && vkGetPhysicalDeviceMemoryProperties2) {
        VkPhysicalDeviceMemoryBudgetPropertiesEXT b;
        VkPhysicalDeviceMemoryProperties2 p;
        uint32_t i;
        memset(&b, 0, sizeof(b));
        b.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT;
        memset(&p, 0, sizeof(p));
        p.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2;
        p.pNext = &b;
        vkGetPhysicalDeviceMemoryProperties2(VC.gpu, &p);
        for (i = 0; i < p.memoryProperties.memoryHeapCount; i++) {
            if (p.memoryProperties.memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) *gpu_used += b.heapUsage[i];
        }
    }
}

void vk_mem_figures(uint64_t used[VK_POOLS], uint64_t pages[VK_POOLS]) {
    memcpy(used, g_pool_used, sizeof(g_pool_used));
    memcpy(pages, g_pool_pages, sizeof(g_pool_pages));
}

/* ---- what is given back once the frames that may read it are done ----
   Each thing is tagged with the frame being recorded (or the next one, between two frames) when it is let go of: the
   frames that may read it are that one and the one before (still in flight). It is given back when the frame two
   after it opens, once that frame's slot fence was waited (the frame one after it waited for the other slot's). */

typedef struct Later {
    int kind; /* 0 memory, 1 image (and view), 2 a texture's table place, 3 a buffer, 4 a pipeline, 5 a shader module,
                 6 a block of the C heap */
    VkAlloc a;
    VkImage image;
    VkImageView view;
    VkBuffer buffer;
    VkPipeline pipe;
    VkShaderModule module;
    void *block;
    int slot;
    unsigned frame;
} Later;

static Later *g_later;
static int g_nlater, g_caplater;

void vk_tex_slot_release(int slot); /* vk_tex.c */

static Later *later_add(void) {
    if (g_nlater >= g_caplater) {
        int cap = g_caplater ? g_caplater * 2 : 1024;
        Later *n = realloc(g_later, (size_t)cap * sizeof(Later));
        if (!n) return 0;
        g_later = n;
        g_caplater = cap;
    }
    memset(&g_later[g_nlater], 0, sizeof(Later));
    g_later[g_nlater].frame = vk_frame_now();
    return &g_later[g_nlater++];
}

void vk_mem_free_later(const VkAlloc *a) {
    Later *l;
    if (!a || !a->page) return;
    l = later_add();
    if (!l) return;
    l->kind = 0;
    l->a = *a;
}

void vk_later_image(VkImage image, VkImageView view) {
    Later *l = later_add();
    if (!l) return;
    l->kind = 1;
    l->image = image;
    l->view = view;
}

void vk_later_slot(int slot) {
    Later *l = later_add();
    if (!l) return;
    l->kind = 2;
    l->slot = slot;
}

void vk_later_buffer(VkBuffer buffer) {
    Later *l = later_add();
    if (!l) return;
    l->kind = 3;
    l->buffer = buffer;
}

void vk_later_pipeline(VkPipeline pipe) {
    Later *l;
    if (!pipe) return;
    l = later_add();
    if (!l) return;
    l->kind = 4;
    l->pipe = pipe;
}

void vk_later_module(VkShaderModule module) {
    Later *l;
    if (!module) return;
    l = later_add();
    if (!l) return;
    l->kind = 5;
    l->module = module;
}

void vk_later_memory(void *block) {
    Later *l;
    if (!block) return;
    l = later_add();
    if (!l) {
        free(block);
        return;
    }
    l->kind = 6;
    l->block = block;
}

void vk_mem_release(unsigned opening, int all) {
    int i, keep = 0;
    for (i = 0; i < g_nlater; i++) {
        Later *l = &g_later[i];
        if (!all && l->frame + 2u > opening) {
            g_later[keep++] = *l;
            continue;
        }
        switch (l->kind) {
        case 0: vk_mem_free_now(&l->a); break;
        case 1:
            if (l->view && VC.device) vkDestroyImageView(VC.device, l->view, 0);
            if (l->image && VC.device) vkDestroyImage(VC.device, l->image, 0);
            break;
        case 2: vk_tex_slot_release(l->slot); break;
        case 3:
            if (l->buffer && VC.device) vkDestroyBuffer(VC.device, l->buffer, 0);
            break;
        case 4:
            if (l->pipe && VC.device) vkDestroyPipeline(VC.device, l->pipe, 0);
            break;
        case 5:
            if (l->module && VC.device) vkDestroyShaderModule(VC.device, l->module, 0);
            break;
        case 6: free(l->block); break;
        default: break;
        }
    }
    g_nlater = keep;
}

/* ---- the frame's arena and the uploads' staging ---- */

typedef struct Chunk {
    VkBuffer buffer;
    VkDeviceMemory memory;
    VkDeviceSize size;
    uint8_t *map;
    VkDeviceAddress addr;
} Chunk;

typedef struct Arena {
    Chunk *chunks;
    int n, cap, cur;
    VkDeviceSize at, used, chunk_size;
    VkBufferUsageFlags usage;
    uint32_t type;
} Arena;

static Arena g_arena[VK_FRAMES], g_stage[VK_FRAMES];

static const char *arena_kind(const Arena *a) {
    return a >= g_arena && a < g_arena + VK_FRAMES ? "the arena's" : "the staging's";
}

static int arena_slot(const Arena *a) {
    return a >= g_arena && a < g_arena + VK_FRAMES ? (int)(a - g_arena) : (int)(a - g_stage);
}

static int chunk_new(Arena *a, VkDeviceSize size, Chunk *c) {
    VkBufferCreateInfo bi;
    VkMemoryRequirements req;
    VkMemoryAllocateInfo ai;
    VkMemoryAllocateFlagsInfo fi;
    void *m = 0;
    memset(c, 0, sizeof(*c));
    if (!vk_live()) return 0; /* the device lost: nothing is recorded until it is made again */
    memset(&bi, 0, sizeof(bi));
    bi.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bi.size = size;
    bi.usage = a->usage;
    bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    if (vkCreateBuffer(VC.device, &bi, 0, &c->buffer) != VK_SUCCESS) return 0;
    vkGetBufferMemoryRequirements(VC.device, c->buffer, &req);
    memset(&fi, 0, sizeof(fi));
    fi.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO;
    fi.flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT;
    memset(&ai, 0, sizeof(ai));
    ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    ai.pNext = (a->usage & VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT) ? &fi : 0;
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = (req.memoryTypeBits & (1u << a->type)) ? a->type
                                                                 : vk_core_memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, 0);
    if (vkAllocateMemory(VC.device, &ai, 0, &c->memory) != VK_SUCCESS) {
        vkDestroyBuffer(VC.device, c->buffer, 0);
        pc_log("vulkan: no memory for a frame's arena of %u MiB", (unsigned)(size >> 20));
        return 0;
    }
    vkBindBufferMemory(VC.device, c->buffer, c->memory, 0);
    vk_core_name(VK_OBJECT_TYPE_DEVICE_MEMORY, (uint64_t)(uintptr_t)c->memory, "%s chunk of slot %d (%u MiB)", arena_kind(a), arena_slot(a),
                 (unsigned)(size >> 20));
    vkMapMemory(VC.device, c->memory, 0, VK_WHOLE_SIZE, 0, &m);
    c->map = m;
    c->size = size;
    if (a->usage & VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT) {
        VkBufferDeviceAddressInfo di;
        memset(&di, 0, sizeof(di));
        di.sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO;
        di.buffer = c->buffer;
        c->addr = vkGetBufferDeviceAddress(VC.device, &di);
    }
    return 1;
}

static void chunk_free(Chunk *c) {
    if (c->buffer) vkDestroyBuffer(VC.device, c->buffer, 0);
    if (c->memory) vkFreeMemory(VC.device, c->memory, 0);
    memset(c, 0, sizeof(*c));
}

static VkSpan arena_take(Arena *a, VkDeviceSize size, VkDeviceSize align) {
    VkSpan s;
    memset(&s, 0, sizeof(s));
    if (!size) size = 4;
    for (;;) {
        if (a->cur < a->n) {
            Chunk *c = &a->chunks[a->cur];
            VkDeviceSize at = align_up(a->at, align);
            if (at + size <= c->size) {
                s.buffer = c->buffer;
                s.offset = at;
                s.map = c->map + at;
                s.addr = c->addr ? c->addr + at : 0;
                a->at = at + size;
                a->used += size;
                return s;
            }
            if (a->cur + 1 < a->n) {
                a->cur++;
                a->at = 0;
                continue;
            }
        }
        /* a new chunk, the arena's size or the request's */
        if (a->n >= a->cap) {
            int cap = a->cap ? a->cap * 2 : 8;
            Chunk *n = realloc(a->chunks, (size_t)cap * sizeof(Chunk));
            if (!n) return s;
            a->chunks = n;
            a->cap = cap;
        }
        if (!chunk_new(a, size > a->chunk_size ? align_up(size, 1ull << 20) : a->chunk_size, &a->chunks[a->n])) return s;
        a->n++;
        a->cur = a->n - 1;
        a->at = 0;
    }
}

static void arena_reset(Arena *a) {
    int i, keep = 0;
    /* Chunks larger than the arena's own size (one big upload) are given back; the others stay for the next frame. */
    for (i = 0; i < a->n; i++) {
        if (a->chunks[i].size > a->chunk_size) chunk_free(&a->chunks[i]);
        else a->chunks[keep++] = a->chunks[i];
    }
    a->n = keep;
    a->cur = 0;
    a->at = 0;
    a->used = 0;
}

VkSpan vk_arena(VkDeviceSize size, VkDeviceSize align) {
    /* the frame opened first: opening it resets the slot's arena */
    vk_frame_open();
    return arena_take(&g_arena[vk_frame_slot()], size, align < 16 ? 16 : align);
}

VkSpan vk_staging(VkDeviceSize size) {
    vk_frame_open();
    vk_staging_check(size);
    vk_staging_total += size;
    return arena_take(&g_stage[vk_frame_slot()], size, 16);
}

void vk_arena_reset(int slot) {
    arena_reset(&g_arena[slot]);
    vk_arena_epoch++;
}

void vk_staging_reset(int slot) {
    arena_reset(&g_stage[slot]);
}

uint64_t vk_arena_used(int slot) {
    return g_arena[slot].used;
}

const uint8_t *vk_arena_find(int slot, VkDeviceAddress a, VkDeviceSize n) {
    const Arena *ar = &g_arena[slot];
    int i;
    for (i = 0; i < ar->n; i++) {
        const Chunk *c = &ar->chunks[i];
        /* the chunks before the current one are handed out up to their end at most, the current one up to `at` */
        VkDeviceSize top = i < ar->cur ? c->size : i == ar->cur ? ar->at : 0;
        if (c->addr && a >= c->addr && a + n <= c->addr + top) return c->map + (a - c->addr);
    }
    return 0;
}

/* The diagnostic option Checkpoints: what of vk_mem.c a memory and an offset are (a page, its range free or taken; an
   arena's or the staging's chunk, how much of it this round used); 0 when the memory is none of them. */
int vk_mem_addr_owner(VkDeviceMemory memory, VkDeviceSize offset, char *out, size_t cap) {
    int i, s, k;
    for (i = 0; i < g_npages; i++) {
        VkPage *p = g_pages[i];
        int is_free = 0;
        if (p->memory != memory) continue;
        for (k = 0; k < p->nfree; k++) {
            if (offset >= p->free[k].off && offset < p->free[k].off + p->free[k].size) is_free = 1;
        }
        snprintf(out, cap, "page %d of %s (%u MiB, %u used), its range %s", i,
                 p->pool == VK_POOL_DEVICE_BUF ? "vertices and indices" : p->pool == VK_POOL_IMAGE ? "images" : "CPU-written blocks",
                 (unsigned)(p->size >> 20), (unsigned)(p->used >> 20), is_free ? "free" : "taken");
        for (k = 0; k < g_nlater; k++) {
            const Later *l = &g_later[k];
            if (l->kind == 0 && l->a.page == p && offset >= l->a.offset && offset < l->a.offset + l->a.size) {
                size_t len = strlen(out);
                snprintf(out + len, cap - len, ", let go of at frame %u (given back two frames later)", l->frame);
            }
        }
        return 1;
    }
    for (s = 0; s < VK_FRAMES; s++) {
        Arena *a[2] = {&g_arena[s], &g_stage[s]};
        for (k = 0; k < 2; k++) {
            for (i = 0; i < a[k]->n; i++) {
                if (a[k]->chunks[i].memory != memory) continue;
                snprintf(out, cap, "%s chunk %d of slot %d (%u KiB), %s", arena_kind(a[k]), i, s, (unsigned)(a[k]->chunks[i].size >> 10),
                         i < a[k]->cur ? "used whole this round" : i == a[k]->cur ? (offset < a[k]->at ? "below this round's top" : "above this round's top")
                                                                                  : "not used this round");
                return 1;
            }
        }
    }
    return 0;
}

VkDeviceSize vk_staging_used(int slot) {
    return g_stage[slot].used;
}

/* The memory types of the CPU-written arenas and of the staging, chosen on the device. */
static int choose_types(void) {
    uint32_t i;
    g_host_type = g_stage_type = UINT32_MAX;
    /* The CPU-written memory: device-local and host-visible when the whole of the GPU's memory is mapped (resizable
       BAR: the GPU reads it at full speed), else the system's coherent memory. */
    for (i = 0; i < VC.memprops.memoryTypeCount; i++) {
        VkMemoryPropertyFlags f = VC.memprops.memoryTypes[i].propertyFlags;
        VkDeviceSize heap = VC.memprops.memoryHeaps[VC.memprops.memoryTypes[i].heapIndex].size;
        if ((f & (VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT | VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)) ==
                (VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT | VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) &&
            heap >= (1ull << 30)) {
            g_host_type = i;
            break;
        }
    }
    if (g_host_type == UINT32_MAX) g_host_type = vk_core_memory_type(~0u, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, 0);
    g_stage_type = vk_core_memory_type(~0u, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    return g_host_type != UINT32_MAX && g_stage_type != UINT32_MAX;
}

int vk_mem_init(void) {
    int s;
    if (!choose_types()) return 0;
    for (s = 0; s < VK_FRAMES; s++) {
        memset(&g_arena[s], 0, sizeof(Arena));
        g_arena[s].chunk_size = 16ull << 20;
        g_arena[s].usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT |
                           VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT |
                           VK_BUFFER_USAGE_TRANSFER_DST_BIT; /* read-back and captures copy the screen into it */
        g_arena[s].type = g_host_type;
        memset(&g_stage[s], 0, sizeof(Arena));
        g_stage[s].chunk_size = 32ull << 20;
        g_stage[s].usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
        g_stage[s].type = g_stage_type;
    }
    pc_log("vulkan: memory types: CPU-written memory type %u (%s), staging type %u%s", g_host_type,
           (VC.memprops.memoryTypes[g_host_type].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) ? "device-local, resizable BAR" : "system memory",
           g_stage_type, VC.host_import ? "; the blocks the CPU writes in the program's memory, imported (they outlive a loss of the device)" : "");
    return 1;
}

/* The arenas' and the staging's chunks let go of (their sizes and uses kept). */
static void arenas_free(void) {
    int s, i;
    for (s = 0; s < VK_FRAMES; s++) {
        for (i = 0; i < g_arena[s].n; i++) chunk_free(&g_arena[s].chunks[i]);
        for (i = 0; i < g_stage[s].n; i++) chunk_free(&g_stage[s].chunks[i]);
        g_arena[s].n = g_arena[s].cur = 0;
        g_arena[s].at = g_arena[s].used = 0;
        g_stage[s].n = g_stage[s].cur = 0;
        g_stage[s].at = g_stage[s].used = 0;
    }
}

void vk_mem_drop(void) {
    int i, keep = 0;
    /* what waited for its frames: given back now, on the old device */
    vk_mem_release(0, 1);
    arenas_free();
    for (i = 0; i < g_npages; i++) {
        VkPage *p = g_pages[i];
        if (p->host) {
            /* the program's memory stays, with its pieces and contents; only the device's side goes */
            page_unbind(p);
            g_pages[keep++] = p;
            continue;
        }
        page_unbind(p);
        g_pool_pages[p->pool] -= p->size;
        g_pool_used[p->pool] -= p->used;
        free(p->free);
        free(p);
    }
    g_npages = keep;
    vk_staging_total = 0;
    vk_arena_epoch++;
}

int vk_mem_remake(void) {
    int i, ok = 1;
    if (!choose_types()) return 0;
    for (i = 0; i < VK_FRAMES; i++) {
        g_arena[i].type = g_host_type;
        g_stage[i].type = g_stage_type;
    }
    for (i = 0; i < g_npages; i++) {
        if (g_pages[i]->host && !g_pages[i]->buffer && !host_page_bind(g_pages[i])) ok = 0;
    }
    vk_arena_epoch++;
    return ok;
}

/* The device's pieces can all be made again: the blocks the CPU writes are in the program's own memory, or there are
   none (without VK_EXT_external_memory_host their addresses, which the common code keeps, die with the device). */
int vk_mem_can_remake(void) {
    int i;
    for (i = 0; i < g_npages; i++) {
        if (g_pages[i]->pool == VK_POOL_HOST_BUF && !g_pages[i]->host) return 0;
    }
    return 1;
}

void vk_mem_shutdown(void) {
    int s, i;
    vk_mem_release(0, 1);
    free(g_later);
    g_later = 0;
    g_nlater = g_caplater = 0;
    arenas_free();
    for (s = 0; s < VK_FRAMES; s++) {
        free(g_arena[s].chunks);
        free(g_stage[s].chunks);
        memset(&g_arena[s], 0, sizeof(Arena));
        memset(&g_stage[s], 0, sizeof(Arena));
    }
    for (i = 0; i < g_npages; i++) {
        VkPage *p = g_pages[i];
        page_unbind(p);
        if (p->host) VirtualFree(p->host, 0, MEM_RELEASE);
        free(p->free);
        free(p);
    }
    free(g_pages);
    g_pages = 0;
    g_npages = g_cappages = 0;
    memset(g_pool_used, 0, sizeof(g_pool_used));
    memset(g_pool_pages, 0, sizeof(g_pool_pages));
}
